#pragma once
#include <assert.h>
#include "definitions.h"

typedef struct {
	int file, row, offset, length, column, score;
} SearchHit;

static wchar_t last_query[MAX_PATH], last_symbol_query[MAX_PATH];
// Keep the previous ranking only through the selected hit. The worker
// reads this snapshot while the UI can still edit or dismiss the query.
typedef struct {
	FileIndex index;
	SearchHit *hits;
	wchar_t **names;
	int count;
	BOOL regex, local;
	wchar_t pattern[MAX_PATH], path[MAX_PATH];
} SearchHistory;
static SearchHistory previous_search, previous_symbols;
static struct {
	wchar_t name[MAX_PATH];
	UINT document;
	unsigned long long revision;
	int cursor;
} definition;

typedef struct {
	wchar_t path[MAX_PATH];
	Document buffer;
} SearchEdit;

// The worker owns this data until its thread handle signals. Only the
// cancellation flag changes from the UI thread during a scan.
static struct {
	FileIndex index;
	Blacklist blacklist;
	SearchHit *hits;
	int count, skipped, current, width, restored;
	wchar_t pattern[MAX_PATH], directory[MAX_PATH], open_path[MAX_PATH];
	Document buffer;
	SearchEdit *edits;
	int edit_count;
	BOOL symbols, local, replacing;
	UINT options;
	FindRanges *ranges;
	BOOL definition;
	BOOL hint_lookup;
	HintList hints;
	int definition_pos;
	wchar_t destination[MAX_PATH];
	URegularExpression **rules;
	int rule_count;
	wchar_t **names;
	BOOL regex;
	const wchar_t *error;
	volatile LONG cancel;
} scan;

static HANDLE worker;
static BOOL pending_search, regex_mode, open_selected;
static void open_hit(int index);
static Document uncached_preview;
static Document *preview;
static int preview_file = -1;

static SearchHit result_hit(int i)
{
	return scan.hits[scan.symbols ? matches[i].index : i];
}

static const wchar_t *search_path(int file)
{
	return scan.index.names+scan.index.entries[file].offset;
}

static int compare_locations(const void *a, const void *b)
{
	const SearchHit *x = a, *y = b;
	if (x->file != y->file) return x->file-y->file;
	if (x->row != y->row) return x->row-y->row;
	return x->offset-y->offset;
}

static int compare_hits(const void *a, const void *b)
{
	const SearchHit *x = a, *y = b;
	return x->score == y->score ? compare_locations(a,b) : y->score-x->score;
}

static void free_names(wchar_t **names, int count);

static void forget_results(SearchHistory *old)
{
	free_index(&old->index);
	free_names(old->names,old->count);
	free(old->hits);
	*old = (SearchHistory){0};
}

static void remember_search(void)
{
	BOOL symbols = palette == symbol_palette;
	wcscpy_s(symbols ? last_symbol_query : last_query,MAX_PATH,query.text);
	if (!results) return;
	assert(!worker && selected >= 0 && selected < results);
	SearchHistory *old = symbols ? &previous_symbols : &previous_search;
	forget_results(old);
	old->count = selected+1;
	if (symbols) {
		// Symbol filtering ranks an index into the source-ordered scan.
		old->hits = malloc(old->count*sizeof(*old->hits));
		old->names = calloc(old->count,sizeof(*old->names));
		if (!old->hits || !old->names) { forget_results(old); return; }
		for (int i = 0; i < old->count; ++i) {
			int index = matches[i].index;
			old->hits[i] = scan.hits[index];
			old->names[i] = scan.names[index];
			scan.names[index] = NULL;
		}
		old->local = scan.local;
		if (scan.local) wcscpy_s(old->path,MAX_PATH,scan.open_path);
	} else {
		SearchHit *prefix = realloc(scan.hits,old->count*sizeof(SearchHit));
		old->hits = prefix ? prefix : scan.hits;
		scan.hits = NULL;
		old->regex = regex_mode;
	}
	old->index = scan.index;
	scan.index = (FileIndex){0};
	wcscpy_s(old->pattern,MAX_PATH,query.text);
}

// The index and cache use the same path order. Only the search worker
// reconciles them, before assigning each file to exactly one thread.
typedef struct {
	IndexedFile stamp;
	Document doc;
	int edit; // One-based index into this scan's unsaved buffers.
	int definition_pos;
	BOOL binary, skipped, failed;
	SearchHit *hits;
	wchar_t **names;
	int count, capacity;
} SearchFile;

static SearchFile *cache;
static int cache_count;
static wchar_t *cache_names;
static wchar_t cache_root[MAX_PATH];
static volatile LONG64 cache_bytes;
static volatile LONG next_file;

static void free_cache(void)
{
	for (int i = 0; i < cache_count; ++i) {
		destroy_document(&cache[i].doc);
	}
	free(cache_names);
	cache_names = NULL;
	free(cache);
	cache = NULL;
	cache_count = 0;
}

static LONG64 document_bytes(const Document *d)
{
	return (LONG64)d->capacity*sizeof(wchar_t) + (LONG64)d->line_capacity*sizeof(int) + d->scan_capacity;
}

static BOOL prepare_cache(void)
{
	if (wcscmp(cache_root,scan.directory)) free_cache();
	SearchFile *next = calloc(scan.index.count,sizeof(*next));
	wchar_t *names = malloc(scan.index.used*sizeof(*names));
	if (scan.index.count && (!next || !names)) {
		free(next);
		free(names);
		return FALSE;
	}
	if (scan.index.used) wmemcpy(names,scan.index.names,scan.index.used);
	cache_bytes = 0;
	for (int i = 0, j = 0; i < scan.index.count; ++i) {
		const wchar_t *name = search_path(i);
		IndexedFile stamp = scan.index.entries[i];
		while (j < cache_count && _wcsicmp(cache_names+cache[j].stamp.offset,name) < 0) ++j;
		if (j < cache_count && !wcscmp(cache_names+cache[j].stamp.offset,name)) {
			SearchFile *old = &cache[j++];
			if (old->stamp.size == stamp.size && !CompareFileTime(&old->stamp.written,&stamp.written)) {
				next[i].doc = old->doc;
				old->doc = (Document){0};
				next[i].binary = old->binary;
				cache_bytes += document_bytes(&next[i].doc);
			}
		}
		next[i].stamp = stamp;
	}
	free_cache();
	cache = next;
	cache_names = names;
	cache_count = scan.index.count;
	wcscpy_s(cache_root,MAX_PATH,scan.directory);
	return TRUE;
}

// Before ranking, new hits are ordered by file, line and offset. File
// numbers can change between scans, so resolve the old relative path first.
static int compare_symbols(const void *a, const void *b);

static SearchHit *surviving_hit(const SearchHistory *old)
{
	if (old->local != scan.local || (scan.local && _wcsicmp(old->path,scan.open_path))) return NULL;
	for (int i = old->count-1; i >= 0 && !scan.cancel; --i) {
		SearchHit key = old->hits[i];
		if (!scan.local) {
			const wchar_t *name = old->index.names+old->index.entries[key.file].offset;
			key.file = file_number(&scan.index,name);
			if (key.file < 0) continue;
		}
		if (scan.symbols) {
			SearchHit *hit = bsearch(&key,scan.hits,scan.count,sizeof(SearchHit),compare_symbols);
			if (hit && !wcscmp(old->names[i],scan.names[hit-scan.hits])) return hit;
			continue;
		}
		SearchFile *file = &cache[key.file];
		if (!file->count) continue;
		SearchHit *hit = bsearch(&key,file->hits,file->count,sizeof(SearchHit),compare_locations);
		if (hit) return hit;
	}
	return NULL;
}

static BOOL add_hit(SearchFile *file, SearchHit hit)
{
	if (file->count == file->capacity) {
		int growth = max(16,file->capacity/2);
		if (file->capacity > INT_MAX-growth) return FALSE;
		int cap = file->capacity + growth;
		SearchHit *hits = realloc(file->hits, cap*sizeof(*hits));
		if (!hits) return FALSE;
		file->hits = hits;
		file->capacity = cap;
	}
	file->hits[file->count++] = hit;
	return TRUE;
}

static BOOL search_letter(const wchar_t *text, const wchar_t *pattern)
{
	if (IS_HIGH_SURROGATE(*pattern)) return text[0] == pattern[0] && text[1] == pattern[1];
	return same_letter(*text,*pattern);
}

static int match_edges(const wchar_t *text, int length, int start, int end)
{
	return (!start || !u_isalnum(text[start-1])) + (end == length || !u_isalnum(text[end]));
}

// Find a subsequence, then walk back to trim loose starts before emitting
// this occurrence. The next search starts after this match.
static BOOL fuzzy_occurrence(const wchar_t *text, int length, int *a, int *b, int *score)
{
	int end = *b, n = 0;
	while (scan.pattern[n]) {
		while (end < length && !search_letter(text+end,scan.pattern+n)) ++end;
		if (end == length) return FALSE;
		int units = 1+IS_HIGH_SURROGATE(scan.pattern[n]);
		end += units;
		n += units;
	}
	int start = end;
	for (int i = n; i > 0;) {
		--i;
		if (IS_LOW_SURROGATE(scan.pattern[i])) --i;
		while (!search_letter(text+--start,scan.pattern+i)) {}
	}
	int gaps = end-start-n;
	int edge = match_edges(text,length,start,end);
	*score = (gaps ? 0 : 10000) + edge*100 + (!gaps && !wmemcmp(text+start,scan.pattern,n) ? 50 : 0)
		- min(gaps,1000000)*10;
	*a = start;
	*b = end;
	return TRUE;
}

static void scan_text(SearchFile *out, int file, const Document *d, URegularExpression *regex)
{
	for (int row = 0; row < d->count && !scan.cancel; ++row) {
		int begin = d->lines[row], length = line_end(d,row)-begin;
		const wchar_t *text = d->text+begin;
		int a = 0, b = 0, pos = 0, column = 0, score = 0;
		UErrorCode status = U_ZERO_ERROR;
		if (regex) uregex_setText(regex,text,length,&status);
		while (!scan.cancel) {
			if (regex) {
				if (!uregex_findNext(regex,&status)) break;
				a = uregex_start(regex,0,&status);
				b = uregex_end(regex,0,&status);
				if (U_FAILURE(status)) break;
				if (scan.symbols && a == b) continue;
				score = (!a && b == length) ? 1 : 0;
			} else if (!fuzzy_occurrence(text,length,&a,&b,&score)) break;
			while (pos < a) {
				if (!IS_LOW_SURROGATE(text[pos])) column += text[pos] == '\t' ? scan.width : 1;
				++pos;
			}
			if (!add_hit(out,(SearchHit){file,row,a,b-a,column,score})) {
				out->failed = TRUE;
				return;
			}
		}
		if (U_FAILURE(status)) { out->skipped = TRUE; return; }
	}
}

static void free_patterns(URegularExpression **rules, int count)
{
	for (int i = 0; i < count; ++i) uregex_close(rules[i]);
	free(rules);
}

// Each worker owns its ICU match state, independent of settings reloads.
static URegularExpression **copy_patterns(URegularExpression **src, int count)
{
	URegularExpression **rules = malloc(count*sizeof(*rules));
	if (!rules) return NULL;
	UErrorCode status = U_ZERO_ERROR;
	for (int i = 0; i < count; ++i) {
		URegularExpression *pattern;
		if (src) pattern = src[i];
		else if (i < settings[0].symbol_count) pattern = settings[0].symbols[i];
		else pattern = settings[1].symbols[i-settings[0].symbol_count];
		rules[i] = uregex_clone(pattern,&status);
		if (U_FAILURE(status)) { free_patterns(rules,i); return NULL; }
	}
	return rules;
}

static int compare_symbols(const void *a, const void *b)
{
	const SearchHit *x = a, *y = b;
	int order = compare_locations(a,b);
	return order ? order : x->length-y->length;
}

static void scan_document(SearchFile *file, int i, const Document *d, URegularExpression **rules)
{
	if (!rules) { scan_text(file,i,d,NULL); return; }
	for (int r = 0; r < scan.rule_count && !scan.cancel && !file->failed; ++r) {
		scan_text(file,i,d,rules[r]);
		UErrorCode status = U_ZERO_ERROR;
		uregex_setText(rules[r],L"",0,&status);
	}
	if (!scan.symbols || !file->count || scan.cancel || file->failed) return;
	// Retain just the matched strings, even for files too large to cache.
	if (scan.rule_count > 1) qsort(file->hits,file->count,sizeof(SearchHit),compare_symbols);
	file->names = calloc(file->count,sizeof(*file->names));
	if (!file->names) { file->failed = TRUE; return; }
	int n = 0;
	for (int j = 0; j < file->count && !scan.cancel; ++j) {
		SearchHit hit = file->hits[j];
		if (n && !compare_symbols(&file->hits[n-1],&hit)) continue;
		wchar_t *name = malloc((hit.length+1)*sizeof(*name));
		if (!name) { file->failed = TRUE; break; }
		wmemcpy(name,d->text+d->lines[hit.row]+hit.offset,hit.length);
		name[hit.length] = 0;
		for (int k = 0; k < hit.length; ++k)
			if (name[k] == '\t') name[k] = ' ';
		file->names[n] = name;
		file->hits[n++] = hit;
	}
	file->count = n;
}

static void scan_find_matches(SearchFile *file, int i, const Document *d, URegularExpression *pattern)
{
	UErrorCode status = U_ZERO_ERROR;
	uregex_setText(pattern,d->text,d->length,&status);
	if (scan.options & find_regex) uregex_setMatchCallback(pattern,limit_find,NULL,&status);
	int a, b;
	while (!scan.cancel && advance_find(pattern,&status)) {
		if (read_find_match(d,pattern,scan.options,&a,&b,&status)) ++scan.ranges[i].count;
	}
	if (U_FAILURE(status)) file->failed = TRUE;
	status = U_ZERO_ERROR;
	uregex_setText(pattern,L"",0,&status);
}

static DWORD WINAPI scan_files(void *arg)
{
	URegularExpression **rules = arg;
	while (!scan.cancel) {
		int i = InterlockedIncrement(&next_file)-1;
		if (i >= cache_count) break;
		SearchFile *file = &cache[i];
		// Definition lookup already checked the live buffers before indexing.
		if ((scan.definition || scan.hint_lookup) && (i == scan.current || file->edit || !c_source(search_path(i)))) continue;
		const Document *d = &file->doc;
		BOOL discard = FALSE;
		if (i == scan.current) d = &scan.buffer;
		else if (file->edit) d = &scan.edits[file->edit-1].buffer;
		else if (!d->text) {
			DWORD error = file->binary ? ERROR_NO_UNICODE_TRANSLATION : load_file(&file->doc,search_path(i));
			if (error) {
				file->binary = error == ERROR_NO_UNICODE_TRANSLATION || error == ERROR_INVALID_DATA ||
					error == ERROR_FILE_TOO_LARGE;
				file->skipped = TRUE;
				continue;
			}
			LONG64 bytes = document_bytes(d);
			if (InterlockedAdd64(&cache_bytes,bytes) > 64*1024*1024) {
				InterlockedAdd64(&cache_bytes,-bytes);
				discard = TRUE;
			}
		}
		if (scan.hint_lookup) scan_functions(&scan.hints,d,FALSE,scan.edit_count+1+i,&scan.cancel);
		else if (scan.definition) file->definition_pos = 1+definition_position(d,scan.pattern,&scan.cancel);
		else if (scan.replacing) scan_find_matches(file,i,d,rules[0]);
		else scan_document(file,i,d,rules);
		if (discard) destroy_document(&file->doc);
	}
	if (rules != scan.rules) free_patterns(rules,scan.rule_count);
	return 0;
}

// Stable counting sort preserves path and position order within a score.
// Only unusually wide fuzzy matches need comparison sorting.
static void rank_hits(void)
{
	enum { floor_score = -1024, top_score = 10250 };
	int slots[top_score-floor_score+1] = {0};
	for (int i = 0; i < cache_count && !scan.cancel; ++i) {
		SearchFile *f = &cache[i];
		if (f->skipped) ++scan.skipped;
		if (f->failed || f->count > INT_MAX-scan.count) {
			scan.error = L"Too many matches for available memory";
			return;
		}
		scan.count += f->count;
		for (int j = 0; j < f->count; ++j) {
			assert(f->hits[j].score <= top_score);
			++slots[max(0,f->hits[j].score-floor_score)];
		}
	}
	if (!scan.count || scan.cancel) return;
	scan.hits = malloc(scan.count*sizeof(SearchHit));
	if (!scan.hits) { scan.error = L"Too many matches for available memory"; return; }
	SearchHit *target = surviving_hit(&previous_search);
	int start = 0;
	for (int i = top_score-floor_score; i >= 0; --i) {
		int n = slots[i];
		slots[i] = start;
		start += n;
	}
	int tail = slots[0];
	for (int i = 0; i < cache_count && !scan.cancel; ++i) {
		SearchFile *f = &cache[i];
		for (int j = 0; j < f->count; ++j) {
			SearchHit hit = f->hits[j];
			int dest = slots[max(0,hit.score-floor_score)]++;
			scan.hits[dest] = hit;
			if (target == f->hits+j) scan.restored = dest;
		}
	}
	if (!scan.cancel && scan.count-tail > 1) {
		qsort(scan.hits+tail,scan.count-tail,sizeof(SearchHit),compare_hits);
		if (target && scan.restored >= tail) {
			SearchHit *found = bsearch(target,scan.hits+tail,scan.count-tail,sizeof(SearchHit),compare_hits);
			assert(found);
			scan.restored = (int)(found-scan.hits);
		}
	}
}

static void free_names(wchar_t **names, int count)
{
	if (!names) return;
	for (int i = 0; i < count; ++i) free(names[i]);
	free(names);
}

static void collect_symbols(SearchFile *items, int count)
{
	for (int i = 0; i < count; ++i) {
		if (items[i].skipped) ++scan.skipped;
		if (items[i].failed || items[i].count > INT_MAX-scan.count) {
			scan.error = L"Too many symbols for available memory";
			return;
		}
		scan.count += items[i].count;
	}
	if (!scan.count) return;
	if (count == 1) {
		scan.hits = items->hits;
		scan.names = items->names;
		items->hits = NULL;
		items->names = NULL;
		return;
	}
	scan.hits = malloc(scan.count*sizeof(*scan.hits));
	scan.names = calloc(scan.count,sizeof(*scan.names));
	if (!scan.hits || !scan.names) { scan.error = L"Cannot allocate symbol list"; return; }
	int n = 0;
	for (int i = 0; i < count; ++i) {
		SearchFile *f = &items[i];
		if (!f->count) continue;
		memcpy(scan.hits+n,f->hits,f->count*sizeof(*f->hits));
		memcpy(scan.names+n,f->names,f->count*sizeof(*f->names));
		n += f->count;
		free(f->names);
		f->names = NULL;
	}
}

static void run_search(void)
{
	if (scan.hint_lookup) {
		scan_functions(&scan.hints,&scan.buffer,TRUE,0,&scan.cancel);
		if (!scan.hints.count || scan.cancel) return;
		scan_functions(&scan.hints,&scan.buffer,FALSE,0,&scan.cancel);
		for (int i = 0; i < scan.edit_count && !scan.cancel; ++i)
			if (c_source(scan.edits[i].path))
				scan_functions(&scan.hints,&scan.edits[i].buffer,FALSE,i+1,&scan.cancel);
		if (!*scan.directory || scan.cancel) return;
		int i = 0;
		while (i < scan.hints.count && scan.hints.items[i].priority < INT_MAX/2) ++i;
		if (i == scan.hints.count) return;
	}
	if (scan.definition) {
		scan.definition_pos = definition_position(&scan.buffer,scan.pattern,&scan.cancel);
		if (scan.definition_pos >= 0 || scan.cancel) return;
		for (int i = 0; i < scan.edit_count && !scan.cancel; ++i) {
			SearchEdit *edit = &scan.edits[i];
			if (!c_source(edit->path)) continue;
			scan.definition_pos = definition_position(&edit->buffer,scan.pattern,&scan.cancel);
			if (scan.definition_pos >= 0) {
				wcscpy_s(scan.destination,MAX_PATH,edit->path);
				return;
			}
		}
		if (!*scan.directory || scan.cancel) return;
	}
	if (scan.local) {
		SearchFile file = {0};
		scan.current = 0;
		scan_document(&file,0,&scan.buffer,scan.rules);
		if (!scan.cancel) collect_symbols(&file,1);
		free_names(file.names,file.count);
		free(file.hits);
		destroy_document(&scan.buffer);
		return;
	}
	if (scan.regex) {
		scan.rules = malloc(sizeof(*scan.rules));
		if (!scan.rules) { scan.error = L"Cannot allocate pattern"; return; }
		scan.rules[0] = compile_regex(scan.pattern,-1,0);
		if (!scan.rules[0]) { scan.error = L"Invalid regular expression"; return; }
		scan.rule_count = 1;
	}
	if (build_index(&scan.index,scan.directory,&scan.blacklist,&scan.cancel) || !prepare_cache()) {
		scan.error = L"Cannot index the launch directory";
		return;
	}
	if (scan.replacing && cache_count) {
		scan.ranges = calloc(cache_count,sizeof(*scan.ranges));
		if (!scan.ranges) { scan.error = L"Cannot allocate search results"; return; }
	}
	scan.skipped = scan.index.skipped;
	scan.current = indexed_path(&scan.index,scan.directory,scan.open_path);
	for (int i = 0; i < scan.edit_count; ++i) {
		int file = indexed_path(&scan.index,scan.directory,scan.edits[i].path);
		if (file >= 0) cache[file].edit = i+1;
	}
	next_file = 0;
	HANDLE helpers[3];
	int count = 0;
	while (count < (int)_countof(helpers) && cache_count > (count+1)*8 && !scan.cancel) {
		URegularExpression **copy = scan.rules ? copy_patterns(scan.rules,scan.rule_count) : NULL;
		if (scan.rules && !copy) break;
		HANDLE thread = CreateThread(NULL,0,scan_files,copy,0,NULL);
		if (!thread) {
			free_patterns(copy,scan.rule_count);
			break;
		}
		helpers[count++] = thread;
	}
	scan_files(scan.rules);
	for (int i = 0; i < count; ++i) {
		WaitForSingleObject(helpers[i],INFINITE);
		CloseHandle(helpers[i]);
	}
	if (scan.hint_lookup) return;
	destroy_document(&scan.buffer);
	if (!scan.cancel) {
		if (scan.definition) {
			for (int i = 0; i < cache_count; ++i) {
				if (!cache[i].definition_pos) continue;
				scan.definition_pos = cache[i].definition_pos-1;
				wcscpy_s(scan.destination,MAX_PATH,search_path(i));
				break;
			}
		} else if (scan.replacing) {
			for (int i = 0; i < cache_count; ++i) {
				if (cache[i].skipped) ++scan.skipped;
				if (cache[i].failed || scan.ranges[i].count > INT_MAX-scan.count) {
					scan.error = L"Search exceeded regex or memory limits";
					break;
				}
				scan.count += scan.ranges[i].count;
			}
		} else if (scan.symbols) collect_symbols(cache,cache_count);
		else rank_hits();
	}
	for (int i = 0; i < cache_count; ++i) {
		free_names(cache[i].names,cache[i].count);
		cache[i].names = NULL;
		free(cache[i].hits);
		cache[i].hits = NULL;
	}
}

enum { search_finished = WM_APP+1 };

static DWORD WINAPI search_thread(void *unused)
{
	(void)unused;
	run_search();
	PostMessageW(window,search_finished,0,0);
	return 0;
}

static void free_replace_files(FindRanges *ranges, FileIndex *index)
{
	if (ranges) for (int i = 0; i < index->count; ++i) free_ranges(&ranges[i]);
	free(ranges);
	free_index(index);
}

static void clear_search(void)
{
	free_hints(&scan.hints);
	free_patterns(scan.rules,scan.rule_count);
	free_names(scan.names,scan.count);
	free_replace_files(scan.ranges,&scan.index);
	free_blacklist(&scan.blacklist);
	for (int i = 0; i < scan.edit_count; ++i) destroy_document(&scan.edits[i].buffer);
	free(scan.edits);
	destroy_document(&scan.buffer);
	free(scan.hits);
	memset(&scan,0,sizeof(scan));
}

static void cancel_search(void)
{
	hints_pending = FALSE;
	definition.name[0] = 0;
	pending_search = open_selected = FALSE;
	preview = NULL;
	destroy_document(&uncached_preview);
	preview_file = -1;
	if (worker) InterlockedExchange(&scan.cancel,1);
	else {
		KillTimer(window,3);
		clear_search();
	}
}

static void finish_search(void)
{
	if (worker) {
		WaitForSingleObject(worker,INFINITE);
		CloseHandle(worker);
		worker = NULL;
	}
	clear_search();
	forget_results(&previous_search);
	forget_results(&previous_symbols);
	free_cache();
}

static void update_preview(void)
{
	if (!results) return;
	int file = result_hit(selected).file;
	if (file == preview_file) return;
	assert(!worker && file >= 0 && (scan.local || file < cache_count));
	destroy_document(&uncached_preview);
	preview_file = file;
	if (file == scan.current) preview = &doc;
	else if (cache[file].edit) preview = &scan.edits[cache[file].edit-1].buffer;
	else if (cache[file].doc.text) preview = &cache[file].doc;
	else {
		load_file(&uncached_preview,search_path(file));
		preview = &uncached_preview;
	}
}

static BOOL copy_search_buffers(void)
{
	BOOL code = scan.definition || scan.hint_lookup;
	if ((*path || scan.local || code) && !init_document(&scan.buffer,doc.text,doc.length)) return FALSE;
	if (scan.local) return TRUE;
	// Hot reload can replace either settings layer while the worker is running.
	if (!code) {
		Blacklist *list = &scan.blacklist;
		int total = settings[0].blacklist.count + settings[1].blacklist.count;
		if (total) {
			list->items = malloc(total*sizeof(*list->items));
			if (!list->items) return FALSE;
			for (int i = 0; i < 2; ++i) {
				Blacklist layer = settings[i].blacklist;
				for (int j = 0; j < layer.count; ++j) {
					BlacklistEntry item = layer.items[j];
					if (item.regex) {
						UErrorCode status = U_ZERO_ERROR;
						item.regex = uregex_clone(item.regex,&status);
						if (U_FAILURE(status)) return FALSE;
					}
					list->items[list->count++] = item;
				}
			}
		}
	}
	for (int i = 0; i < tab_count; ++i) {
		if (i == active_tab || !*tabs[i].name || (!tab_dirty(i) && !(code && !*root))) continue;
		if (!scan.edits) {
			scan.edits = calloc(tab_count-1,sizeof(SearchEdit));
			if (!scan.edits) return FALSE;
		}
		SearchEdit *edit = &scan.edits[scan.edit_count++];
		wcscpy_s(edit->path,MAX_PATH,tabs[i].name);
		Document *d = &tabs[i].buffer;
		if (!init_document(&edit->buffer,d->text,d->length)) return FALSE;
	}
	return TRUE;
}

static void finish_definition(void)
{
	int pos = scan.definition_pos;
	wchar_t file[MAX_PATH], name[MAX_PATH];
	wcscpy_s(file,MAX_PATH,scan.destination);
	wcscpy_s(name,MAX_PATH,definition.name);
	BOOL valid = !palette && IsWindowEnabled(window) && definition.document == document_id &&
		definition.revision == doc.revision && definition.cursor == doc.cursor;
	cancel_search();
	if (!valid || pos < 0) return;
	if (*file) {
		UINT before = document_id;
		change_document(open_existing,file);
		if (before == document_id) return;
	}
	if (pos < doc.length && !wcsncmp(doc.text+pos,name,wcslen(name))) center_selection(pos,pos);
}

static void poll_search(void)
{
	if (worker) {
		// The message can arrive just before the worker returns. Keep the
		// wait bounded in case this is a stale notification from a prior scan.
		if (WaitForSingleObject(worker,1) != WAIT_OBJECT_0) return;
		CloseHandle(worker);
		worker = NULL;
		if (scan.cancel) clear_search();
		else if (scan.hint_lookup) {
			if (hints_held && hint_document == document_id && hint_revision == doc.revision)
				publish_hints(&scan.hints);
			cancel_search();
			redraw();
			return;
		}
		else if (scan.definition) { finish_definition(); return; }
		else if (scan.replacing) {
			KillTimer(window,3);
			finder.waiting = FALSE;
			finder.matches = scan.count;
			finder.message = scan.error;
			if (finder.submit_pending) begin_replace();
			redraw();
			return;
		}
		else {
			KillTimer(window,3);
			if (scan.symbols) {
				if (!scan.error && scan.count) {
					matches = malloc(scan.count*sizeof(*matches));
					if (!matches) scan.error = L"Cannot allocate symbol list";
				}
				filter_palette(FALSE);
			} else {
				results = scan.error ? 0 : scan.count;
				forget_results(&previous_search);
				select_result(scan.restored);
			}
			if (open_selected && results && IsWindowEnabled(window)) {
				open_selected = FALSE;
				open_hit(selected);
			}
			return;
		}
	}
	KillTimer(window,3);
	if (!pending_search) return;
	pending_search = FALSE;
	scan.hint_lookup = hints_pending;
	scan.definition = *definition.name != 0;
	scan.symbols = palette == symbol_palette;
	scan.replacing = replace_all_files;
	scan.local = scan.symbols && !symbols_all;
	if (scan.hint_lookup) {
		scan.hints.first = max(0,top-rows);
		scan.hints.last = min(doc.count-1,top+2*rows);
	} else if (scan.replacing) {
		scan.options = finder.options;
		scan.rules = malloc(sizeof(*scan.rules));
		if (!scan.rules || !(scan.rules[0] = compile_find())) {
			if (!scan.rules) finder.message = L"Cannot allocate search pattern";
			finder.waiting = finder.submit_pending = FALSE;
			redraw();
			return;
		}
		scan.rule_count = 1;
	} else if (scan.symbols) {
		int count = settings[0].symbol_count + settings[1].symbol_count;
		if (!count) { scan.error = L"No add_symbol rules in .tkeditor"; redraw(); return; }
		scan.rules = copy_patterns(NULL,count);
		if (!scan.rules) { scan.error = L"Cannot copy symbol rules"; redraw(); return; }
		scan.rule_count = count;
	} else if (!scan.definition && (regex_mode != previous_search.regex || wcscmp(query.text,previous_search.pattern)))
		forget_results(&previous_search);
	scan.current = -1;
	scan.width = tab_width;
	scan.regex = !scan.replacing && !scan.hint_lookup && !scan.definition && !scan.symbols && regex_mode;
	if (!scan.hint_lookup) wcscpy_s(scan.pattern,MAX_PATH,scan.definition ? definition.name : query.text);
	wcscpy_s(scan.directory,MAX_PATH,root);
	wcscpy_s(scan.open_path,MAX_PATH,path);
	if (!copy_search_buffers()) scan.error = L"Cannot copy open buffers";
	else {
		worker = CreateThread(NULL,0,search_thread,NULL,0,NULL);
		if (worker) SetTimer(window,3,100,NULL); // Fallback for missed notifications.
		else scan.error = L"Cannot start search";
	}
	if (scan.replacing && !worker) {
		finder.waiting = finder.submit_pending = FALSE;
		finder.message = scan.error;
	}
	if ((scan.definition || scan.hint_lookup) && !worker) {
		free_hints(&hints);
		hints_held = FALSE;
		cancel_search();
		report(ERROR_OUTOFMEMORY);
	}
	redraw();
}

static void hide_hints(void)
{
	if (!hints_held) return;
	hints_held = FALSE;
	if (hints_pending) cancel_search();
	free_hints(&hints);
	redraw();
}

static void update_hints(void)
{
	if (!hints_held) return;
	BOOL same = hint_document == document_id && hint_revision == doc.revision;
	if (same && (hints_pending || (hints.first <= max(0,top) && hints.last >= min(doc.count-1,top+rows)))) return;
	cancel_search();
	if (hint_document != document_id) free_hints(&hints);
	else if (!same) remap_hints();
	hint_document = document_id;
	hint_revision = doc.revision;
	hints_pending = pending_search = TRUE;
	poll_search();
}

static void queue_search(BOOL typing)
{
	// A settings or document reload can rebuild an open symbol list.
	if (palette == symbol_palette && matches && results) remember_search();
	cancel_search();
	results = selected = first_result = 0;
	if (palette == symbol_palette) {
		free(matches);
		matches = NULL;
	}
	if (palette == symbol_palette ? (!symbols_all || *root) : (*root && query.length)) {
		pending_search = TRUE;
		if (typing) SetTimer(window,3,40,NULL);
		else poll_search();
	}
}

static int hit_position(const Document *d, SearchHit hit)
{
	if (hit.row >= d->count) return -1;
	int pos = d->lines[hit.row]+hit.offset;
	if (pos+hit.length > line_end(d,hit.row) || IS_LOW_SURROGATE(d->text[pos])) return -1;
	return pos;
}

static void open_hit(int index)
{
	SearchHit hit = result_hit(index);
	if (hit.file == scan.current) {
		close_palette();
	} else {
		change_document(open_existing,search_path(hit.file));
		if (palette) return; // failed load
	}
	int pos = hit_position(&doc,hit);
	if (pos < 0) { report(ERROR_FILE_INVALID); return; }
	center_selection(pos,pos);
}
