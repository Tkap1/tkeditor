#pragma once

static Caret *carets;
static int caret_count;
static int primary_index;

static void single_cursor(void)
{
	if (!caret_count) return;
	free(carets);
	carets = NULL;
	caret_count = 0;
	primary_index = 0;
}

static void sync_primary(void)
{
	assert(primary_index >= 0 && primary_index < caret_count);
	Caret c = carets[primary_index];
	doc.cursor = c.pos;
	doc.anchor = c.anchor;
	goal = c.goal;
	if (caret_count == 1) single_cursor();
}

static void line_cursors(void)
{
	if (caret_count) return;
	int first, last;
	selected_rows(&doc,min(doc.anchor,doc.cursor),max(doc.anchor,doc.cursor),&first,&last);
	int count = last-first+1;
	carets = malloc(count*sizeof(*carets));
	if (!carets) { report(ERROR_OUTOFMEMORY); return; }
	end_snippet();
	primary_index = doc.cursor < doc.anchor ? 0 : count-1;
	caret_count = count;
	for (int i = 0; i < count; ++i) {
		int p = line_end(&doc,first+i);
		carets[i] = (Caret){p,p,-1};
	}
	sync_primary();
	reveal();
}

static int find_occurrence(const Document *d, int a, int n, int start, int end)
{
	assert(n > 0 && start >= 0 && end <= d->length);
	while (start <= end-n) {
		const wchar_t *found = d->text+start;
		if (*found != d->text[a]) {
			if (start == end-n) break;
			found = wmemchr(found+1,d->text[a],end-n-start);
		}
		if (!found) break;
		int pos = (int)(found-d->text);
		start = pos+1;
		if (found[n-1] != d->text[a+n-1] || wmemcmp(found,d->text+a,n)) continue;
		if (*found == '\n' && pos && found[-1] == '\r') continue;
		return pos;
	}
	return -1;
}

// Visible cells arrive in document order. Include partial matches at viewport edges.
typedef struct {
	int start, length, next, end, caret;
	const Document *document;
} SelectionMatches;

static BOOL matching_cell(SelectionMatches *m, int p)
{
	const Document *d = m->document ? m->document : &doc;
	while (d == &doc && m->caret < caret_count) {
		Caret c = carets[m->caret];
		if (p < min(c.pos,c.anchor)) break;
		if (p < max(c.pos,c.anchor)) return FALSE;
		++m->caret;
	}
	if (p < m->end) return TRUE;
	int n = m->length;
	int start = max(m->next,p-n+1);
	// Prefer a match starting here so repeated text covers the next n cells.
	int hit = find_occurrence(d,m->start,n,p,min(d->length,p+n));
	if (hit < 0 && start < p)
		hit = find_occurrence(d,m->start,n,start,min(d->length,p+n-1));
	m->next = (hit < 0 ? p : hit)+1;
	if (hit < 0) return FALSE;
	m->end = hit+n;
	return TRUE;
}

// Search only the gaps between selections, starting after the active one.
// The gap index is also the insertion point in the ordered caret array.
static int next_occurrence(int a, int b, int *insertion)
{
	Caret single = {doc.anchor,doc.cursor,goal};
	const Caret *list = caret_count ? carets : &single;
	int count = max(1,caret_count), n = b-a;
	int gap = primary_index+1;
	for (int i = 0; i <= count; ++i) {
		if (gap > count) gap = 0;
		int start = gap ? max(list[gap-1].anchor,list[gap-1].pos) : 0;
		int end = gap < count ? min(list[gap].anchor,list[gap].pos) : doc.length;
		int pos = find_occurrence(&doc,a,n,start,end);
		if (pos >= 0) {
			*insertion = gap;
			return pos;
		}
		++gap;
	}
	return -1;
}

static BOOL insert_caret(Caret match, int gap, BOOL skip)
{
	int count = max(1,caret_count);
	if (!skip) {
		Caret *next = realloc(carets,(count+1)*sizeof(*next));
		if (!next) return FALSE;
		if (!caret_count) next[0] = (Caret){doc.anchor,doc.cursor,goal};
		carets = next;
		caret_count = count+1;
		memmove(carets+gap+1,carets+gap,(count-gap)*sizeof(Caret));
	} else if (gap > primary_index) {
		--gap;
		memmove(carets+primary_index,carets+primary_index+1,(gap-primary_index)*sizeof(Caret));
	} else {
		memmove(carets+gap+1,carets+gap,(primary_index-gap)*sizeof(Caret));
	}
	carets[gap] = match;
	primary_index = gap;
	sync_primary();
	return TRUE;
}

static void add_vertical_caret(int step)
{
	Caret edge = {doc.anchor,doc.cursor,goal};
	if (caret_count) edge = carets[step < 0 ? 0 : caret_count-1];
	int outer = step < 0 ? min(edge.anchor,edge.pos) : max(edge.anchor,edge.pos);
	int row = row_of(&doc,outer)+step;
	if (row < 0 || row >= doc.count) return;
	int column = edge.goal < 0 ? column_of(&doc,edge.pos) : edge.goal;
	int pos = position_at(&doc,row,column);
	int gap = step < 0 ? 0 : max(1,caret_count);
	if (!insert_caret((Caret){pos,pos,column},gap,FALSE)) {
		report(ERROR_OUTOFMEMORY);
		return;
	}
	end_snippet();
	reveal();
}

static int compare_carets(const void *x, const void *y)
{
	const Caret *a = x, *b = y;
	return min(a->pos,a->anchor)-min(b->pos,b->anchor);
}

// Movement can put several cursors at the same position or create
// overlapping selections. Keep the ranges in document order.
static void merge_carets(void)
{
	Caret primary = carets[primary_index];
	for (int i = 1; i < caret_count; ++i) {
		if (compare_carets(carets+i-1,carets+i) > 0) {
			qsort(carets,caret_count,sizeof(*carets),compare_carets);
			break;
		}
	}
	int count = 1;
	primary_index = 0;
	for (int i = 1; i < caret_count; ++i) {
		Caret *prev = carets+count-1, c = carets[i];
		int a = min(prev->anchor,prev->pos), b = max(prev->anchor,prev->pos);
		int start = min(c.anchor,c.pos), end = max(c.anchor,c.pos);
		if (start > b || (start == b && a < b && start < end)) {
			carets[count++] = c;
		} else {
			int last = max(b,end);
			*prev = c.pos < c.anchor ? (Caret){last,a,-1} : (Caret){a,last,-1};
		}
		if (c.anchor == primary.anchor && c.pos == primary.pos) primary_index = count-1;
	}
	caret_count = count;
	sync_primary();
}

static CaretHistory *save_carets(int count)
{
	assert(count > 0 && count <= caret_count);
	// Reserve both snapshots before changing the document, even if the
	// edit will merge all cursors into one.
	CaretHistory *saved = malloc(sizeof(*saved)+(caret_count+count)*sizeof(Caret));
	if (!saved) return NULL;
	saved->before = caret_count;
	saved->primary_before = primary_index;
	memcpy(saved->items,carets,caret_count*sizeof(Caret));
	return saved;
}

static void finish_caret_edit(CaretHistory *saved)
{
	merge_carets();
	saved->after = caret_count;
	saved->primary_after = primary_index;
	if (caret_count) memcpy(saved->items+saved->before,carets,caret_count*sizeof(Caret));
	doc.undo->carets = saved;
	doc.undo->cursor_after = doc.cursor;
}

static BOOL edit_carets(Change *changes, int count, int primary)
{
	CaretHistory *saved = save_carets(count);
	if (!saved || !replace_many(&doc,changes,count)) {
		free(saved);
		return FALSE;
	}
	caret_count = count;
	primary_index = primary;
	for (int i = 0; i < count; ++i)
		carets[i] = (Caret){changes[i].a+changes[i].anchor_delta,changes[i].a,-1};
	finish_caret_edit(saved);
	return TRUE;
}

static void finish_line_edit(CaretHistory *saved, Caret single)
{
	if (saved) finish_caret_edit(saved);
	else {
		doc.cursor = doc.undo->cursor_after = single.pos;
		doc.anchor = single.anchor;
		doc.undo->anchor_delta = doc.anchor-doc.cursor;
		goal = -1;
	}
	title();
}

// After replace_many, a is the new caret position and b is the original range end.
static int whitespace_position(const Change *changes, int count, int pos)
{
	int lo = 0, hi = count;
	while (lo < hi) {
		int mid = lo+(hi-lo)/2;
		if (changes[mid].b <= pos) lo = mid+1;
		else hi = mid;
	}
	if (lo) pos -= changes[lo-1].b-changes[lo-1].a;
	return lo < count ? min(pos,changes[lo].a) : pos;
}

static BOOL multiline_selection(void)
{
	for (int i = 0; i < max(1,caret_count); ++i) {
		int a = caret_count ? carets[i].anchor : doc.anchor;
		int b = caret_count ? carets[i].pos : doc.cursor;
		if (a != b && row_of(&doc,a) != row_of(&doc,b)) return TRUE;
	}
	return FALSE;
}

typedef enum { trim_trailing, indent_lines, unindent_lines } WhitespaceEdit;

static BOOL edit_whitespace(WhitespaceEdit action)
{
	Change *changes = NULL;
	int count = 0, capacity = 0;
	Caret single = {doc.anchor,doc.cursor,goal};
	Caret *list = caret_count ? carets : &single;
	int next_row = 0;
	for (int i = 0; i < (action == trim_trailing ? 1 : max(1,caret_count)); ++i) {
		int first = 0, last = doc.count-1;
		if (action != trim_trailing) {
			int a = list[i].anchor, b = list[i].pos;
			selected_rows(&doc,min(a,b),max(a,b),&first,&last);
		}
		for (int row = max(first,next_row); row <= last; ++row) {
			int start = doc.lines[row], end = start;
			if (action == unindent_lines) {
				if (doc.text[start] != '\t') continue;
				end = start+1;
			} else if (action == trim_trailing) {
				start = end = line_end(&doc,row);
				while (start > doc.lines[row] && (doc.text[start-1] == ' ' || doc.text[start-1] == '\t')) --start;
				if (start == end) continue;
			}
			if (count == capacity) {
				capacity = min(doc.count,capacity*2+16);
				Change *next = realloc(changes,capacity*sizeof(*changes));
				if (!next) { free(changes); return FALSE; }
				changes = next;
			}
			changes[count++] = (Change){start,end,L"\t",action == indent_lines};
		}
		next_row = last+1;
	}
	if (!count) return TRUE;
	CaretHistory *saved = caret_count ? save_carets(caret_count) : NULL;
	if ((caret_count && !saved) || !replace_many(&doc,changes,count)) {
		free(changes);
		free(saved);
		return FALSE;
	}
	end_snippet();
	for (int i = 0; i < max(1,caret_count); ++i) {
		list[i].anchor = whitespace_position(changes,count,list[i].anchor);
		list[i].pos = whitespace_position(changes,count,list[i].pos);
		list[i].goal = -1;
	}
	free(changes);
	finish_line_edit(saved,single);
	return TRUE;
}

static BOOL move_blocks(LineMoves *moves)
{
	int start = doc.lines[moves->blocks[0].first];
	int end = line_end(&doc,moves->blocks[moves->count-1].last);
	Edit *e = begin_edit(&doc,start,end,end-start);
	if (!e) return FALSE;
	wchar_t *text = e->data+e->removed;
	int out = start;
	for (int i = 0; i < moves->count; ++i) {
		LineBlock block = moves->blocks[i];
		int first = doc.lines[block.first];
		assert(first >= out);
		wmemcpy(text+(out-start),doc.text+out,first-out);
		out = first;
		// Rotate line contents, keeping each LF or CRLF at its original row.
		for (int row = block.first; row <= block.last; ++row) {
			int source = rotated_row(block,row,-moves->step);
			int from = doc.lines[source], length = line_end(&doc,source)-from;
			wmemcpy(text+(out-start),doc.text+from,length);
			out += length;
			if (row < block.last) {
				int eol = line_end(&doc,row), size = doc.lines[row+1]-eol;
				wmemcpy(text+(out-start),doc.text+eol,size);
				out += size;
			}
		}
		assert(out == line_end(&doc,block.last));
	}
	return commit_edit(&doc,e);
}

static BOOL duplicate_blocks(const LineMoves *moves)
{
	BOOL up = moves->step < 0;
	int eol = doc.crlf ? 2 : 1;
	// Insert the block and its separator together without copying the source
	// into a separate allocation for every selection.
	Change *changes = malloc(2*moves->count*sizeof(*changes));
	if (!changes) return FALSE;
	for (int i = 0; i < moves->count; ++i) {
		LineBlock block = moves->blocks[i];
		int a = doc.lines[block.first], b = line_end(&doc,block.last);
		int pos = up ? a : b;
		changes[2*i+!up] = (Change){pos,pos,doc.text+a,b-a,0};
		changes[2*i+up] = (Change){pos,pos,doc.crlf ? L"\r\n" : L"\n",eol,0};
	}
	BOOL ok = replace_many(&doc,changes,2*moves->count);
	free(changes);
	return ok;
}

// Store endpoints relative to their lines so mixed line endings and reversed
// selections survive a move. A negative end includes the last line break.
typedef struct { int first, last, start, end; } LineSelection;

static BOOL comment_blocks(const LineMoves *moves, LineSelection *selections, int count)
{
	const wchar_t *marker = line_comment_marker(doc.comments);
	int length = (int)wcslen(marker);
	wchar_t prefix[4];
	assert(length <= 2);
	wmemcpy(prefix,marker,length);
	prefix[length] = ' ';
	int lines = 0;
	for (int i = 0; i < moves->count; ++i)
		lines += moves->blocks[i].last-moves->blocks[i].first+1;
	Change *changes = malloc(lines*sizeof(*changes));
	if (!changes) return FALSE;
	BOOL remove = TRUE;
	int n = 0;
	for (int i = 0; i < moves->count; ++i) {
		LineBlock block = moves->blocks[i];
		for (int row = block.first; row <= block.last; ++row) {
			int p = first_nonblank(&doc,row);
			if (p < 0) p = line_end(&doc,row);
			if (remove && wcsncmp(doc.text+p,marker,length)) remove = FALSE;
			changes[n++] = (Change){p,p,prefix,length+1,0};
		}
	}
	assert(n == lines);
	if (remove) {
		for (int i = 0; i < lines; ++i) {
			Change *c = changes+i;
			c->b += length;
			if (doc.text[c->b] == ' ') ++c->b;
			c->length = 0;
		}
	}
	// Both arrays are in document order. Keep endpoints attached to the code
	// and clamp those inside a removed marker to the indentation boundary.
	int j = 0;
	for (int i = 0; i < count; ++i) {
		LineSelection *s = selections+i;
		for (int end = 0; end < 2; ++end) {
			int start = doc.lines[end ? s->last : s->first];
			int *offset = end ? &s->end : &s->start;
			while (j < lines && changes[j].a < start) ++j;
			assert(j < lines);
			Change c = changes[j];
			if (*offset >= c.a-start)
				*offset = max(c.a-start,*offset-(c.b-c.a))+c.length;
		}
	}
	BOOL ok = replace_many(&doc,changes,lines);
	free(changes);
	return ok;
}

static void edit_lines(int id)
{
	BOOL duplicate = id == cmd_duplicate_up || id == cmd_duplicate_down;
	int step = id == cmd_toggle_comment ? 0 : (id == cmd_move_up || id == cmd_duplicate_up ? -1 : 1);
	int count = max(1,caret_count);
	Caret single = {doc.anchor,doc.cursor,goal};
	Caret *list = caret_count ? carets : &single;
	LineSelection *selections = malloc(count*sizeof(*selections));
	LineMoves *moves = malloc(sizeof(*moves)+count*sizeof(LineBlock));
	CaretHistory *saved = NULL;
	if (!moves || !selections) goto failed;
	for (int i = 0; i < count; ++i) {
		LineSelection *s = selections+i;
		int a = min(list[i].anchor,list[i].pos), b = max(list[i].anchor,list[i].pos);
		selected_rows(&doc,a,b,&s->first,&s->last);
		s->start = a-doc.lines[s->first];
		s->end = b > line_end(&doc,s->last) ? -1 : b-doc.lines[s->last];
	}
	moves->step = step;
	moves->count = 0;
	int added = 0;
	for (int i = 0; i < count;) {
		int first = selections[i].first, last = selections[i].last, j = i+1;
		// Copies merge overlapping rows only. Moves also group adjacent lines.
		while (j < count && selections[j].first <= last+!duplicate) {
			last = max(last,selections[j].last);
			++j;
		}
		int shift = step;
		if (duplicate) {
			int size = last-first+1;
			shift = added+(step > 0 ? size : 0);
			added += size;
		} else if (step) {
			if (first+step < 0 || last+step >= doc.count) { i = j; continue; }
			if (step < 0) --first;
			else ++last;
		}
		moves->blocks[moves->count++] = (LineBlock){first,last};
		for (; i < j; ++i) {
			selections[i].first += shift;
			selections[i].last += shift;
		}
	}
	if (!moves->count) { free(moves); free(selections); return; }
	if (caret_count && !(saved = save_carets(count))) goto failed;
	if (!step) {
		if (!comment_blocks(moves,selections,count)) goto failed;
	} else if (!(duplicate ? duplicate_blocks(moves) : move_blocks(moves))) goto failed;
	if (duplicate || !step) free(moves);
	else {
		doc.undo->moves = moves;
		move_bookmarks(doc.bookmarks,moves,FALSE);
	}
	end_snippet();
	for (int i = 0; i < count; ++i) {
		LineSelection s = selections[i];
		int a = doc.lines[s.first]+s.start;
		int b = s.end >= 0 ? doc.lines[s.last]+s.end :
			(s.last+1 < doc.count ? doc.lines[s.last+1] : doc.length);
		list[i] = list[i].anchor > list[i].pos ? (Caret){b,a,-1} : (Caret){a,b,-1};
	}
	free(selections);
	finish_line_edit(saved,single);
	reveal();
	return;
failed:
	free(saved);
	free(selections);
	free(moves);
	report(ERROR_OUTOFMEMORY);
}

static void document_history(BOOL redo)
{
	Edit *e = redo ? doc.redo : doc.undo;
	if (!e) return;
	const CaretHistory *saved = e->carets;
	int count = saved ? (redo ? saved->after : saved->before) : 0;
	if (count) {
		Caret *next = realloc(carets,count*sizeof(*next));
		if (!next) { report(ERROR_OUTOFMEMORY); return; }
		carets = next;
		caret_count = count;
		primary_index = redo ? saved->primary_after : saved->primary_before;
		memcpy(carets,saved->items+(redo ? saved->before : 0),count*sizeof(*carets));
	} else single_cursor();
	end_snippet();
	history(&doc,redo);
	if (count) sync_primary();
	else goal = -1;
	title();
	reveal();
}
