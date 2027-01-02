#pragma once

enum { find_case = 1, find_word = 2, find_regex = 4 };
typedef struct { int start, end; } FindRange;
typedef struct {
	int line_start, index;
	FindRange hit;
} FindStart;

// Keep the first match as a fallback until the count reaches the caret's line.
static void consider_start(FindStart *s, int index, int a, int b)
{
	if (!index || (s->hit.start < s->line_start && a >= s->line_start)) {
		s->index = index;
		s->hit = (FindRange){a,b};
	}
}

typedef struct {
	FindRange *items;
	int count, capacity, first, shift;
} FindRanges;

static void free_ranges(FindRanges *ranges)
{
	free(ranges->items);
	*ranges = (FindRanges){0};
}

static BOOL add_range(FindRanges *ranges, int start, int end)
{
	if (ranges->count == ranges->capacity) {
		if (ranges->capacity > INT_MAX/2) return FALSE;
		int capacity = max(16,ranges->capacity*2);
		FindRange *items = realloc(ranges->items,capacity*sizeof(*items));
		if (!items) return FALSE;
		ranges->items = items;
		ranges->capacity = capacity;
	}
	ranges->items[ranges->count++] = (FindRange){start,end};
	return TRUE;
}

static __declspec(thread) int find_steps;
static struct {
	wchar_t file[MAX_PATH];
	UINT options, active;
	wchar_t **terms;
	int count, index, matches;
	int current, total, start, end;
	UINT document;
	unsigned long long revision;
	FindRanges draft;
	FindStart initial;
	BOOL waiting, submit_pending;
	URegularExpression *pattern, *counter;
	const wchar_t *message;
} finder;

static void update_find_count(void);
static void begin_find(void);

static BOOL match_selected(void)
{
	Document *d = panel_document();
	return finder.current && document_id == finder.document && d->revision == finder.revision &&
		d->anchor == finder.start && d->cursor == finder.end && (diff_active || !caret_count);
}

static void select_match(int a, int b, int current, int total)
{
	assert(current > 0 && current <= total);
	finder.current = current;
	finder.total = total;
	finder.start = a;
	finder.end = b;
	finder.document = document_id;
	finder.revision = panel_document()->revision;
	if (diff_active) {
		diff.buffer.anchor = a;
		diff.buffer.cursor = b;
		diff_goal = -1;
		reveal_diff(TRUE);
	} else center_selection(a,b);
}

static void stop_find_count(void)
{
	if (!finder.counter) return;
	KillTimer(window,4);
	uregex_close(finder.counter);
	finder.counter = NULL;
}

static void load_find_options(void)
{
	symbols_all = *finder.file && GetPrivateProfileIntW(L"Symbols",L"AllFiles",0,finder.file) != 0;
	finder.options = *finder.file ? GetPrivateProfileIntW(L"Find",L"Options",0,finder.file) & 7 : 0;
}

static void toggle_find(UINT option)
{
	finder.options ^= option;
	wchar_t value[] = {(wchar_t)('0'+finder.options),0};
	update_find_count();
	if (!*finder.file || !WritePrivateProfileStringW(L"Find",L"Options",value,finder.file))
		finder.message = L"Could not save search options";
	redraw();
}

static void free_find(void)
{
	stop_find_count();
	if (finder.pattern) uregex_close(finder.pattern);
	free_names(finder.terms,finder.count);
	memset(&finder,0,sizeof(finder));
}

// Keep submitted searches in most-recent-first order, in memory only.
static BOOL remember_find(void)
{
	int i = 0;
	while (i < finder.count && wcscmp(finder.terms[i],query.text)) ++i;
	if (i == finder.count) {
		wchar_t **terms = realloc(finder.terms,(i+1)*sizeof(*terms));
		if (!terms) return FALSE;
		finder.terms = terms;
		terms[i] = _wcsdup(query.text);
		if (!terms[i]) return FALSE;
		++finder.count;
	}
	wchar_t *term = finder.terms[i];
	memmove(finder.terms+1,finder.terms,i*sizeof(term));
	finder.terms[0] = term;
	finder.index = 0;
	return TRUE;
}

static void cycle_find(BOOL older)
{
	if (!finder.count) return;
	int i = finder.index+(older ? 1 : -1);
	if (i < 0) i = finder.count-1;
	if (i >= finder.count) i = 0;
	const wchar_t *term = finder.terms[i];
	if (!replace_range(&query,0,query.length,term,(int)wcslen(term))) {
		report(ERROR_OUTOFMEMORY);
		return;
	}
	query.anchor = 0;
	query_left = 0;
	finder.index = i;
	update_find_count();
	reset_blink();
}

// ICU's built-in time limit accumulates across findNext calls. Limit work
// between matches instead, so many cheap matches can still be counted.
static UBool U_CALLCONV limit_find(const void *context, int32_t steps)
{
	(void)context;
	(void)steps;
	return ++find_steps < 10;
}

static BOOL advance_find(URegularExpression *pattern, UErrorCode *status)
{
	find_steps = 0;
	return uregex_findNext(pattern,status);
}

static URegularExpression *compile_find(void)
{
	if (!query.length) return NULL;
	UINT flags = finder.options & find_regex ? UREGEX_MULTILINE : UREGEX_LITERAL;
	if (!(finder.options & find_case)) flags |= UREGEX_CASE_INSENSITIVE;
	URegularExpression *pattern = compile_regex(query.text,query.length,flags);
	if (!pattern) { finder.message = L"Invalid regular expression"; return NULL; }
	UErrorCode status = U_ZERO_ERROR;
	if (finder.options & find_regex) uregex_setMatchCallback(pattern,limit_find,NULL,&status);
	uregex_setTimeLimit(pattern,0,&status);
	if (U_FAILURE(status)) {
		uregex_close(pattern);
		finder.message = L"Could not initialize search";
		return NULL;
	}
	return pattern;
}

static BOOL submit_find(void)
{
	URegularExpression *pattern = compile_find();
	if (!pattern) return FALSE;
	if (!remember_find()) {
		uregex_close(pattern);
		report(ERROR_OUTOFMEMORY);
		return FALSE;
	}
	if (finder.pattern) uregex_close(finder.pattern);
	finder.pattern = pattern;
	finder.active = finder.options;
	return TRUE;
}

static BOOL read_find_match(const Document *d, URegularExpression *pattern, UINT options, int *a, int *b, UErrorCode *status)
{
	int start = uregex_start(pattern,0,status);
	int end = uregex_end(pattern,0,status);
	if (U_FAILURE(*status)) return FALSE;
	// The caret cannot split CRLF or a UTF-16 surrogate pair.
	if ((start && paired(d->text[start-1],d->text[start])) ||
		(end && paired(d->text[end-1],d->text[end]))) return FALSE;
	if (options & find_word) {
		if (start && word_class(d,previous(d,start)) == 2) return FALSE;
		if (end < d->length && word_class(d,end) == 2) return FALSE;
	}
	*a = start;
	*b = end;
	return TRUE;
}

static BOOL next_find_match(int *a, int *b, UErrorCode *status)
{
	while (advance_find(finder.pattern,status))
		if (read_find_match(panel_document(),finder.pattern,finder.active,a,b,status)) return TRUE;
	return FALSE;
}

// Keep the draft independent of F3. Yield between batches on dense searches
// so the input can change or close without waiting for the entire count.
static void continue_find_count(void)
{
	if (!finder.counter) return;
	LARGE_INTEGER start, now, frequency;
	QueryPerformanceFrequency(&frequency);
	QueryPerformanceCounter(&start);
	UErrorCode status = U_ZERO_ERROR;
	int a, b, steps = 0;
	while (advance_find(finder.counter,&status)) {
		if (read_find_match(panel_document(),finder.counter,finder.options,&a,&b,&status)) {
			if (palette == replace_palette && !add_range(&finder.draft,a,b)) {
				finder.message = L"Too many matches for available memory";
				break;
			}
			consider_start(&finder.initial,finder.matches,a,b);
			++finder.matches;
		}
		if (++steps % 512) continue;
		QueryPerformanceCounter(&now);
		if (now.QuadPart-start.QuadPart >= frequency.QuadPart/250 && SetTimer(window,4,10,NULL)) return;
	}
	if (U_FAILURE(status)) finder.message = L"Search exceeded regex limits";
	stop_find_count();
	if (finder.submit_pending) {
		if (palette == replace_palette) begin_replace();
		else begin_find();
	}
	redraw();
}

static void update_find_count(void)
{
	stop_find_count();
	finder.waiting = finder.submit_pending = FALSE;
	free_ranges(&finder.draft);
	finder.matches = 0;
	Document *d = panel_document();
	finder.initial.line_start = d->lines[row_of(d,d->cursor)];
	finder.message = NULL;
	if (replace_all_files) {
		if (!*root) finder.message = L"Launch with a file or directory to search all files";
		finder.waiting = *root && query.length;
		queue_search(TRUE);
		return;
	}
	finder.counter = compile_find();
	if (!finder.counter) return;
	UErrorCode status = U_ZERO_ERROR;
	uregex_setText(finder.counter,d->text,d->length,&status);
	if (U_FAILURE(status)) {
		finder.message = L"Could not count matches";
		stop_find_count();
		return;
	}
	continue_find_count();
}

static void find_in_document(BOOL backward)
{
	assert(finder.pattern);
	UErrorCode status = U_ZERO_ERROR;
	Document *d = panel_document();
	uregex_setText(finder.pattern,d->text,d->length,&status);
	int lo = min(d->anchor,d->cursor), hi = max(d->anchor,d->cursor);
	int a = -1, b = -1;
	int current = 1, total = finder.total;
	if (!match_selected()) {
		// After edits or manual movement, recover the rank and total in one pass.
		FindRange wrap = {0};
		int start, end;
		current = total = 0;
		while (next_find_match(&start,&end,&status)) {
			++total;
			if (backward || total == 1) wrap = (FindRange){start,end};
			if (backward) {
				if (start >= lo || end > lo) continue;
			} else if (current || start < hi || (lo == hi && end == hi)) continue;
			a = start;
			b = end;
			current = total;
		}
		if (!current && total) {
			current = backward ? total : 1;
			a = wrap.start;
			b = wrap.end;
		}
	} else if (backward) {
		current = finder.current == 1 ? total : finder.current-1;
		for (int i = 0; i < current; ++i)
			if (!next_find_match(&a,&b,&status)) { a = -1; break; }
	} else {
		if (finder.current < total) current = finder.current+1;
		if (current != 1 && hi) uregex_reset(finder.pattern,hi,&status);
		BOOL found = next_find_match(&a,&b,&status);
		// Skip a zero-width match at the caret, but allow a nonempty
		// match there after typing over the previous selection.
		if (current != 1 && found && lo == hi && a == hi && b == hi)
			found = next_find_match(&a,&b,&status);
		if (!found && U_SUCCESS(status)) {
			current = 1;
			uregex_reset(finder.pattern,0,&status);
			next_find_match(&a,&b,&status);
		}
	}
	detach_text(finder.pattern);
	if (U_FAILURE(status) || a < 0) {
		finder.current = 0;
		if (!palette) show_palette(find_palette);
		finder.message = U_FAILURE(status) ? L"Search exceeded regex limits" : L"0 matches";
		redraw();
		return;
	}
	if (palette) close_palette();
	select_match(a,b,current,total);
}

static void begin_find(void)
{
	if (finder.counter) { finder.submit_pending = TRUE; return; }
	finder.submit_pending = FALSE;
	if (finder.message || !submit_find()) return;
	if (!finder.matches) { finder.current = 0; finder.message = L"0 matches"; redraw(); return; }
	close_palette();
	FindStart *s = &finder.initial;
	select_match(s->hit.start,s->hit.end,s->index+1,finder.matches);
}
