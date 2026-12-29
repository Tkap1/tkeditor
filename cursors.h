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
		while (start <= end-n) {
			const wchar_t *found = wmemchr(doc.text+start,doc.text[a],end-n-start+1);
			if (!found) break;
			int pos = (int)(found-doc.text);
			start = pos+1;
			if (wmemcmp(found,doc.text+a,n)) continue;
			if (*found == '\n' && pos && found[-1] == '\r') continue;
			*insertion = gap;
			return pos;
		}
		++gap;
	}
	return -1;
}

static BOOL add_occurrence(Caret match, int gap, BOOL skip)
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

static BOOL edit_carets(Change *changes, int count, int primary)
{
	assert(count > 0 && count <= caret_count);
	// Reserve both snapshots before changing the document, even if the
	// edit will merge all cursors into one.
	CaretHistory *saved = malloc(sizeof(*saved)+(caret_count+count)*sizeof(Caret));
	if (!saved) return FALSE;
	saved->before = caret_count;
	saved->primary_before = primary_index;
	memcpy(saved->items,carets,caret_count*sizeof(Caret));
	if (!replace_many(&doc,changes,count)) {
		free(saved);
		return FALSE;
	}
	caret_count = count;
	primary_index = primary;
	for (int i = 0; i < count; ++i)
		carets[i] = (Caret){changes[i].a,changes[i].a,-1};
	merge_carets();
	saved->after = caret_count;
	saved->primary_after = primary_index;
	if (caret_count) memcpy(saved->items+saved->before,carets,caret_count*sizeof(Caret));
	doc.undo->carets = saved;
	doc.undo->cursor_after = doc.cursor;
	return TRUE;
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
