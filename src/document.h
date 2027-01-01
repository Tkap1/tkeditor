#pragma once
#include <windows.h>
#include <assert.h>
#include <stdlib.h>
#include <wchar.h>

enum { max_units = 64 * 1024 * 1024, default_tab_width = 4 };
static int tab_width = default_tab_width;

typedef struct { int anchor, pos, goal; } Caret;
typedef struct Edit Edit;
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4200) // MSVC warns on C99 flexible arrays.
#endif
typedef struct {
	int before, after;
	int primary_before, primary_after;
	Caret items[]; // Before the edit, followed by the merged result.
} CaretHistory;

typedef struct { int first, last; } LineBlock;
typedef struct {
	int count, step;
	LineBlock blocks[]; // Each block includes the adjacent line being swapped.
} LineMoves;

struct Edit {
	Edit *next;
	int start, removed, added, anchor, cursor, cursor_after;
	unsigned long long before, after;
	CaretHistory *carets;
	int anchor_delta;
	LineMoves *moves;
	wchar_t data[]; // removed text followed by inserted text
};
#ifdef _MSC_VER
#pragma warning(pop)
#endif

typedef enum { slash_comments, hash_comments, dash_comments, sql_comments, plain_text } CommentStyle;

typedef struct { int row; unsigned long long fingerprint; } Bookmark;
typedef struct { Bookmark *items; int count; } Bookmarks;

typedef struct {
	wchar_t *text;
	int length, capacity;
	int *lines, count, line_capacity;
	BYTE *block_comments;
	CommentStyle comments;
	int scanned_lines, scan_capacity;
	int anchor, cursor;
	BOOL bom, crlf, cp1252, missing;
	Edit *undo, *redo;
	Bookmarks bookmarks;
	unsigned long long revision, saved, serial;
} Document;

static void clear_history(Edit **head)
{
	while (*head) {
		Edit *e = *head;
		*head = e->next;
		free(e->carets);
		free(e->moves);
		free(e);
	}
}

static void destroy_document(Document *d)
{
	free(d->text);
	free(d->lines);
	free(d->block_comments);
	free(d->bookmarks.items);
	clear_history(&d->undo);
	clear_history(&d->redo);
	*d = (Document){0};
}

static int row_of(const Document *d, int pos)
{
	int lo = 0, hi = d->count;
	while (lo + 1 < hi) {
		int mid = (lo + hi) / 2;
		if (d->lines[mid] <= pos) lo = mid;
		else hi = mid;
	}
	return lo;
}

static int line_end(const Document *d, int row)
{
	if (row + 1 == d->count) return d->length;
	int p = d->lines[row + 1] - 1;
	return p && d->text[p-1] == '\r' ? p-1 : p;
}

static void selected_rows(const Document *d, int a, int b, int *first, int *last)
{
	*first = row_of(d,a);
	*last = a == b ? *first : row_of(d,b-1);
}

static int first_nonblank(const Document *d, int row)
{
	int end = line_end(d, row);
	for (int p = d->lines[row]; p < end; ++p)
		if (d->text[p] != ' ' && d->text[p] != '\t') return p;
	return -1;
}

static BOOL blank_line(const Document *d, int row)
{
	return first_nonblank(d, row) < 0;
}

static BOOL paired(wchar_t a, wchar_t b)
{
	return (a == '\r' && b == '\n') || (IS_HIGH_SURROGATE(a) && IS_LOW_SURROGATE(b));
}

static int previous(const Document *d, int p)
{
	if (!p) return 0;
	return p - 1 - (p >= 2 && paired(d->text[p-2], d->text[p-1]));
}

static int following(const Document *d, int p)
{
	if (p == d->length) return p;
	return p + 1 + paired(d->text[p], d->text[p+1]);
}

static int next_column(int col, wchar_t c)
{
	return col + (c == '\t' ? tab_width : 1);
}

static int column_in_row(const Document *d, int row, int pos)
{
	int col = 0;
	for (int p = d->lines[row]; p < pos; p = following(d, p))
		col = next_column(col, d->text[p]);
	return col;
}

static int column_of(const Document *d, int pos)
{
	return column_in_row(d,row_of(d,pos),pos);
}

static int position_at(const Document *d, int row, int col)
{
	if (row < 0) return 0;
	if (row >= d->count) return d->length;
	int p = d->lines[row], end = line_end(d, row);
	for (int x = 0; p < end; p = following(d, p)) {
		int next = next_column(x, d->text[p]);
		if (col < x + (next-x+1)/2) break;
		x = next;
	}
	return p;
}

// Bookmark rows stay sorted and unique, including when lines merge.
static int bookmark_index(Bookmarks marks, int row)
{
	int lo = 0, hi = marks.count;
	while (lo < hi) {
		int mid = lo+(hi-lo)/2;
		if (marks.items[mid].row < row) lo = mid+1;
		else hi = mid;
	}
	return lo;
}

static void shift_bookmarks(Bookmarks *marks, int start, int end, int inserted, BOOL at_start)
{
	int delta = inserted-(end-start);
	if (!delta || !marks->count) return;
	int out = bookmark_index(*marks,start);
	for (int i = out; i < marks->count; ++i) {
		Bookmark mark = marks->items[i];
		int row = mark.row;
		if (row > end || (row == end && (end > start || at_start))) row += delta;
		else row = min(row,start+inserted);
		mark.row = row;
		if (!out || marks->items[out-1].row != row) marks->items[out++] = mark;
	}
	marks->count = out;
}

// Reserve both arrays before changing any logical state. Input must be external.
static BOOL splice(Document *d, int a, int b, const wchar_t *s, int n)
{
	int length = d->length - (b-a);
	if (n > max_units - length) return FALSE;
	length += n;
	int first = row_of(d,a)+1, tail = a == b ? first : row_of(d,b)+1;
	int inserted = 0;
	for (int i = 0; i < n; ++i) inserted += s[i] == '\n';
	int count = first + inserted + d->count - tail;

	if (length + 1 > d->capacity) {
		int cap = length + 1 + min(length/2 + 64, 1024*1024);
		wchar_t *t = realloc(d->text, cap * sizeof(*t));
		if (!t) return FALSE;
		d->text = t;
		d->capacity = cap;
	}
	if (count > d->line_capacity) {
		int cap = count + count/2 + 16;
		int *lines = realloc(d->lines, cap * sizeof(*lines));
		if (!lines) return FALSE;
		d->lines = lines;
		d->line_capacity = cap;
	}
	int delta = length - d->length;
	if (d->bookmarks.count)
		shift_bookmarks(&d->bookmarks,first-1,tail-1,inserted,a == d->lines[first-1]);
	d->scanned_lines = min(d->scanned_lines,first-1);
	if (delta) wmemmove(d->text+a+n, d->text+b, d->length-b);
	if (n) wmemcpy(d->text+a, s, n);
	d->text[length] = 0;
	d->length = length;

	if (first + inserted != tail)
		memmove(d->lines+first+inserted, d->lines+tail, (d->count-tail)*sizeof(int));
	if (delta)
		for (int i = first + inserted; i < count; ++i) d->lines[i] += delta;
	d->lines[0] = 0;
	if (inserted)
		for (int i = 0; i < n; ++i)
			if (s[i] == '\n') d->lines[first++] = a+i+1;
	d->count = count;
	d->anchor = d->cursor = a+n;
	return TRUE;
}

static BOOL init_document(Document *d, const wchar_t *text, int length)
{
	*d = (Document){.count = 1, .crlf = TRUE};
	if (!splice(d, 0, 0, text, length)) {
		destroy_document(d);
		return FALSE;
	}
	d->anchor = d->cursor = 0;
	const wchar_t *lf = wcschr(d->text, '\n');
	if (lf) d->crlf = lf > d->text && lf[-1] == '\r';
	return TRUE;
}

// Build replacements directly in the undo record. The original document stays
// available as a source until commit_edit, including for overlapping copies.
static Edit *begin_edit(Document *d, int a, int b, long long size)
{
	if (size > max_units - (d->length - (b-a))) return NULL;
	int n = (int)size;
	Edit *e = malloc(sizeof(*e) + (b-a+n)*sizeof(wchar_t));
	if (!e) return NULL;
	*e = (Edit){d->undo, a, b-a, n, d->anchor, d->cursor, a+n, d->revision, d->serial+1, NULL};
	wmemcpy(e->data, d->text+a, b-a);
	return e;
}

static BOOL commit_edit(Document *d, Edit *e)
{
	if (!splice(d,e->start,e->start+e->removed,e->data+e->removed,e->added)) {
		free(e);
		return FALSE;
	}
	clear_history(&d->redo);
	d->undo = e;
	d->revision = ++d->serial;
	return TRUE;
}

static BOOL replace_range(Document *d, int a, int b, const wchar_t *s, int n)
{
	if (a == b && !n) return TRUE;
	Edit *e = begin_edit(d,a,b,n);
	if (!e) return FALSE;
	if (n) wmemcpy(e->data+e->removed,s,n);
	return commit_edit(d,e);
}

typedef struct {
	int a, b;
	const wchar_t *text;
	int length, trailing, anchor_delta;
} Change;

// Apply ordered, disjoint edits as one undoable span. Return the new
// caret positions in a, accounting for the edits to their left.
static BOOL replace_many(Document *d, Change *changes, int count)
{
	int start = changes[0].a, end = changes[count-1].b;
	long long size = end-start;
	for (int i = 0; i < count; ++i) {
		Change c = changes[i];
		assert(c.a <= c.b && (!i || changes[i-1].b <= c.a));
		size += c.length-(c.b-c.a);
	}
	Edit *e = begin_edit(d,start,end,size);
	if (!e) return FALSE;
	wchar_t *text = e->data+e->removed;
	int from = start, out = 0;
	for (int i = 0; i < count; ++i) {
		Change c = changes[i];
		wmemcpy(text+out,d->text+from,c.a-from);
		out += c.a-from;
		if (c.length) wmemcpy(text+out,c.text,c.length);
		out += c.length;
		changes[i].a = start+out-c.trailing;
		from = c.b;
	}
	assert(out == size);
	if (!size && start == end) {
		free(e);
		return TRUE;
	}
	return commit_edit(d,e);
}

static int compare_bookmarks(const void *a, const void *b)
{
	return ((const Bookmark*)a)->row - ((const Bookmark*)b)->row;
}

static int rotated_row(LineBlock block, int row, int step)
{
	row += step;
	if (row < block.first) return block.last;
	if (row > block.last) return block.first;
	return row;
}

static void move_bookmarks(Bookmarks marks, const LineMoves *moves, BOOL undo)
{
	if (!moves || !marks.count) return;
	int step = undo ? -moves->step : moves->step;
	int i = 0;
	for (int j = 0; j < moves->count; ++j) {
		LineBlock block = moves->blocks[j];
		while (i < marks.count && marks.items[i].row < block.first) ++i;
		while (i < marks.count && marks.items[i].row <= block.last) {
			Bookmark *mark = marks.items+i++;
			mark->row = rotated_row(block,mark->row,step);
		}
	}
	if (marks.count > 1) qsort(marks.items,marks.count,sizeof(Bookmark),compare_bookmarks);
}

static void history(Document *d, BOOL redo)
{
	Edit **src = redo ? &d->redo : &d->undo;
	Edit **dst = redo ? &d->undo : &d->redo;
	Edit *e = *src;
	if (!e) return;
	// Neither array shrinks, so revisiting a previous state cannot allocate.
	if (redo) {
		splice(d, e->start, e->start+e->removed, e->data+e->removed, e->added);
		d->cursor = e->cursor_after;
		d->anchor = d->cursor+e->anchor_delta;
		d->revision = e->after;
	} else {
		splice(d, e->start, e->start+e->added, e->data, e->removed);
		d->anchor = e->anchor;
		d->cursor = e->cursor;
		d->revision = e->before;
	}
	move_bookmarks(d->bookmarks,e->moves,!redo);
	*src = e->next;
	e->next = *dst;
	*dst = e;
}
