#pragma once
#include "definitions.h"

typedef struct {
	union {
		CToken name; // Points into the worker's snapshot until lookup completes.
		struct { unsigned long long fingerprint; int offset; } line;
	};
	int argument, count, pos, row, column;
	long long priority;
	int width;
	wchar_t *label;
	BOOL trailing_comma;
} ArgumentHint;

typedef struct {
	ArgumentHint *items;
	int count, capacity, first, last;
} HintList;

static HintList hints;
static BOOL hints_held, hints_pending;
static UINT hint_document;
static unsigned long long hint_revision;

static void free_hints(HintList *list)
{
	for (int i = 0; i < list->count; ++i) free(list->items[i].label);
	free(list->items);
	*list = (HintList){0};
}

// Split only on top-level commas. Quoted strings are single scanner tokens.
enum { max_arguments = 128 };
static int arguments(const Document *d, int *pos, CToken *args, BOOL parameters, BOOL *trailing)
{
	int count = 0, depth = 0, angles = 0, opening = *pos;
	const wchar_t *start = NULL, *end = NULL;
	BOOL default_value = FALSE;
	const wchar_t *limit = NULL;
	for (;;) {
		CToken t = c_token(d,pos);
		wchar_t c = *t.s;
		if (limit && t.s >= limit) {
			t.s = limit;
			depth = 0;
			c = ')';
		} else if (!c || (!depth && (c == ';' || c == '}'))) {
			if (parameters) return -1;
			// No closing parenthesis yet. Keep only the opening line.
			limit = d->text+line_end(d,row_of(d,opening));
			if (t.s > limit) {
				count = depth = 0;
				start = NULL;
				*pos = opening;
				continue;
			}
			depth = 0;
			c = ')';
		}
		if (!depth && (c == ')' || (c == ',' && !angles))) {
			if (start || c == ',') {
				if (count == max_arguments || (!start && parameters)) return -1;
				args[count++] = start ? (CToken){start,(int)(end-start)} : (CToken){t.s,0};
			}
			if (c == ')') {
				if (parameters && count && !start) return -1;
				// Reserve the closing position for any remaining parameters.
				args[count] = (CToken){t.s,0};
				*trailing = count && !start;
				return count;
			}
			start = NULL;
			default_value = FALSE;
			continue;
		}
		if (parameters && !depth && c == '=' && start) default_value = TRUE;
		if (!start) start = t.s;
		if (!default_value) end = t.s+t.length;
		if (c == '(' || c == '[' || c == '{') ++depth;
		else if (c == ')' || c == ']' || c == '}') { if (!depth) return -1; --depth; }
		else if (parameters && !depth && c == '<') ++angles;
		else if (angles && c == '>') --angles;
	}
}

static BOOL append_hint(HintList *list, ArgumentHint hint)
{
	if (list->count == list->capacity) {
		int cap = max(32,list->capacity*2);
		ArgumentHint *items = realloc(list->items,cap*sizeof(*items));
		if (!items) return FALSE;
		list->items = items;
		list->capacity = cap;
	}
	list->items[list->count++] = hint;
	return TRUE;
}

static BOOL add_arguments(HintList *list, const Document *d, CToken name, CToken *args, int count, BOOL trailing)
{
	for (int i = 0; i <= count; ++i) {
		int pos = (int)(args[i].s-d->text), row = row_of(d,pos);
		if (row < list->first || row > list->last) continue;
		ArgumentHint hint = {.name=name, .argument=i, .count=count,
			.pos=pos, .row=row, .column=column_of(d,pos), .priority=LLONG_MAX, .trailing_comma=trailing};
		if (!append_hint(list,hint)) return FALSE;
	}
	return TRUE;
}

static SRWLOCK hint_lock = SRWLOCK_INIT;

static void set_hint(ArgumentHint *hint, CToken *args, int count)
{
	int first = hint->argument;
	BOOL remaining = first == hint->count;
	int last = remaining ? count : first+1;
	free(hint->label);
	hint->label = NULL;
	if (first == last) return;
	int capacity = 3;
	for (int i = first; i < last; ++i) {
		if (args[i].length > 256 || token_is(args[i],L"...")) return;
		capacity += args[i].length+2;
	}
	wchar_t *label = malloc(capacity*sizeof(wchar_t));
	if (!label) return;
	int n = 0, pairs = 0;
	for (int i = first; i < last; ++i) {
		if (i != first || (remaining && first && !hint->trailing_comma)) {
			label[n++] = ',';
			label[n++] = ' ';
		}
		for (int j = 0; j < args[i].length; ++j) {
			wchar_t c = args[i].s[j];
			if (IS_LOW_SURROGATE(c)) ++pairs;
			if (c > ' ') label[n++] = c;
			else if (n && label[n-1] != ' ') label[n++] = ' ';
		}
	}
	if (!remaining) {
		label[n++] = ':';
		label[n++] = ' ';
	}
	label[n] = 0;
	hint->label = label;
	hint->width = n-pairs;
}

static void match_parameters(HintList *list, CToken name, CToken *args, int count, int priority)
{
	if (count == 1 && token_is(args[0],L"void")) count = 0;
	for (int i = 0; i < list->count; ++i) {
		ArgumentHint *hint = &list->items[i];
		if (hint->count+hint->trailing_comma > count || hint->name.length != name.length ||
			wmemcmp(hint->name.s,name.s,name.length)) continue;
		// Prefer exact arity, then the fewest missing parameters, then source priority.
		long long rank = ((long long)(count-hint->count)<<32)+priority;
		AcquireSRWLockExclusive(&hint_lock);
		if (rank < hint->priority) {
			set_hint(hint,args,count);
			hint->priority = rank;
		}
		ReleaseSRWLockExclusive(&hint_lock);
	}
}

// First collect call sites, then resolve matching functions in source order.
static void scan_functions(HintList *list, const Document *d, BOOL calls, int priority, volatile LONG *cancel)
{
	CToken before = {L"",0}, name = before, args[max_arguments+1];
	int pos = 0, end = calls ? line_end(d,list->last) : d->length;
	while (pos < end && !*cancel) {
		CToken t = c_token(d,&pos);
		if (*t.s == '(' && c_identifier(*name.s) && !token_is(name,L"if") &&
			!token_is(name,L"while") && !token_is(name,L"switch") && !token_is(name,L"for") &&
			!token_is(name,L"sizeof") && !token_is(name,L"catch") && !token_is(name,L"return")) {
			int look = pos;
			BOOL typed = (c_identifier(*before.s) || *before.s == '*' || *before.s == '&') &&
				!token_is(before,L"return") && !token_is(before,L"throw") && !token_is(before,L"new");
			BOOL trailing = FALSE;
			int count = arguments(d,&look,args,!calls,&trailing);
			if (count >= 0) {
				BOOL closed = *args[count].s == ')';
				wchar_t suffix = closed ? function_suffix(d,look,0) : 0;
				BOOL body = suffix == '{';
				BOOL declaration = body || (typed && (suffix == ';' || !suffix));
				if (calls && !declaration) {
					if (!add_arguments(list,d,name,args,count,trailing)) return;
				} else if (!calls && declaration) {
					match_parameters(list,name,args,count,priority+(body ? 0 : INT_MAX/2));
				}
			}
		}
		before = name;
		name = t;
	}
}

static int compare_hints(const void *a, const void *b)
{
	return ((const ArgumentHint*)a)->pos-((const ArgumentHint*)b)->pos;
}

static unsigned long long line_fingerprint(const Document *d, int row);

static void publish_hints(HintList *result)
{
	free_hints(&hints);
	hints = *result;
	*result = (HintList){0};
	int count = 0;
	for (int i = 0; i < hints.count; ++i)
		if (hints.items[i].label) hints.items[count++] = hints.items[i];
	hints.count = count;
	if (count > 1) qsort(hints.items,count,sizeof(*hints.items),compare_hints);
	unsigned long long hash = 0;
	for (int i = 0; i < count; ++i) {
		ArgumentHint *h = hints.items+i;
		if (!i || h->row != h[-1].row) hash = line_fingerprint(&doc,h->row);
		h->line.fingerprint = hash;
		h->line.offset = h->pos-doc.lines[h->row];
	}
}

// Keep labels on unchanged, moved and copied lines until the worker resolves
// the new revision. Never draw using positions from the previous revision.
static void remap_hints(void)
{
	if (!hints.count) return;
	HintList next = {.first=max(0,top-rows), .last=min(doc.count-1,top+2*rows)};
	for (int row = next.first; row <= next.last; ++row) {
		unsigned long long hash = line_fingerprint(&doc,row);
		int best = -1;
		for (int i = 0; i < hints.count; ++i) {
			ArgumentHint *h = hints.items+i;
			if (h->line.fingerprint != hash) continue;
			if (best < 0 || abs(h->row-row) < abs(hints.items[best].row-row)) best = i;
			if (h->row >= row) break;
		}
		if (best < 0) continue;
		for (int i = best; i < hints.count && hints.items[i].row == hints.items[best].row; ++i) {
			ArgumentHint h = hints.items[i];
			h.row = row;
			h.pos = doc.lines[row]+h.line.offset;
			if (h.pos > line_end(&doc,row)) continue;
			h.label = _wcsdup(h.label);
			if (h.label && !append_hint(&next,h)) free(h.label);
		}
	}
	free_hints(&hints);
	hints = next;
}

static int hint_index(int pos)
{
	int lo = 0, hi = hints.count;
	while (lo < hi) {
		int mid = lo+(hi-lo)/2;
		if (hints.items[mid].pos < pos) lo = mid+1;
		else hi = mid;
	}
	return lo;
}

static int hint_offset(int pos)
{
	if (!hints.count) return 0;
	int row = row_of(&doc,pos), offset = 0;
	for (int i = hint_index(doc.lines[row]); i < hints.count && hints.items[i].pos <= pos; ++i)
		if (hints.items[i].column >= left && (hints.items[i].pos < pos || hints.items[i].argument < hints.items[i].count))
			offset += hints.items[i].width;
	return offset;
}

static int text_position(int row, int column)
{
	if (hints.count && hint_document == document_id && hint_revision == doc.revision && row >= 0 && row < doc.count) {
		for (int i = hint_index(doc.lines[row]); i < hints.count && hints.items[i].row == row; ++i) {
			ArgumentHint h = hints.items[i];
			if (h.column < left) continue;
			if (column < h.column) break;
			if (column < h.column+h.width) return h.pos;
			column -= h.width;
		}
	}
	return position_at(&doc,row,column);
}
