#pragma once

// Keep closed files lightweight. Reopen them through the ordinary tab lookup.
typedef struct ClosedMarks {
	struct ClosedMarks *next;
	wchar_t name[MAX_PATH];
	Bookmarks marks;
} ClosedMarks;
static ClosedMarks *closed_marks;
static wchar_t bookmark_file[MAX_PATH];
static BOOL bookmarks_changed;
static void save_bookmarks(void);

static unsigned long long fingerprint(const wchar_t *s, int length)
{
	unsigned long long hash = 14695981039346656037ULL;
	for (int i = 0; i < length; ++i) hash = (hash ^ s[i])*1099511628211ULL;
	return hash;
}

static unsigned long long line_fingerprint(const Document *d, int row)
{
	return fingerprint(d->text+d->lines[row],line_end(d,row)-d->lines[row]);
}

static void refresh_bookmarks(Document *d)
{
	if (d->bookmarks.count) bookmarks_changed = TRUE;
	for (int i = 0; i < d->bookmarks.count; ++i) {
		Bookmark *mark = &d->bookmarks.items[i];
		mark->fingerprint = line_fingerprint(d,mark->row);
	}
}

static int compare_bookmarks(const void *a, const void *b)
{
	return ((const Bookmark*)a)->row - ((const Bookmark*)b)->row;
}

static void attach_bookmarks(Document *d, Bookmarks marks)
{
	assert(!d->bookmarks.items);
	// After external changes, prefer the nearest identical line. Fall back
	// to the saved row if the line itself was edited.
	for (int i = 0; i < marks.count; ++i) {
		Bookmark *mark = &marks.items[i];
		int row = min(mark->row,d->count-1);
		mark->row = row;
		for (int n = 0; row-n >= 0 || row+n < d->count; ++n) {
			if (row-n >= 0 && line_fingerprint(d,row-n) == mark->fingerprint) { mark->row = row-n; break; }
			if (n && row+n < d->count && line_fingerprint(d,row+n) == mark->fingerprint) { mark->row = row+n; break; }
		}
	}
	if (marks.count > 1) qsort(marks.items,marks.count,sizeof(Bookmark),compare_bookmarks);
	int count = 0;
	for (int i = 0; i < marks.count; ++i)
		if (!count || marks.items[i].row != marks.items[count-1].row) marks.items[count++] = marks.items[i];
	d->bookmarks = (Bookmarks){marks.items,count};
}

static void restore_bookmarks(Document *d, const wchar_t *name)
{
	for (ClosedMarks **link = &closed_marks; *link; link = &(*link)->next) {
		ClosedMarks *entry = *link;
		if (_wcsicmp(entry->name,name)) continue;
		*link = entry->next;
		if (d) attach_bookmarks(d,entry->marks);
		else free(entry->marks.items);
		free(entry);
		return;
	}
}

static void toggle_bookmark(void)
{
	Bookmarks *marks = &doc.bookmarks;
	int row = row_of(&doc,doc.cursor);
	int i = bookmark_index(*marks,row);
	if (i < marks->count && marks->items[i].row == row) {
		--marks->count;
		memmove(marks->items+i,marks->items+i+1,(marks->count-i)*sizeof(Bookmark));
	} else {
		Bookmark *items = realloc(marks->items,(marks->count+1)*sizeof(Bookmark));
		if (!items) { report(ERROR_OUTOFMEMORY); return; }
		marks->items = items;
		memmove(items+i+1,items+i,(marks->count-i)*sizeof(Bookmark));
		items[i] = (Bookmark){row,line_fingerprint(&doc,row)};
		++marks->count;
	}
	bookmarks_changed = TRUE;
	if (*path) save_bookmarks();
	redraw();
}

static BOOL next_bookmarked_file(void)
{
	// Closed files follow the last tab and reopen at the end of the strip.
	for (int step = 1; step <= tab_count; ++step) {
		int index = (active_tab+step)%tab_count;
		if (!index) {
			for (ClosedMarks *entry = closed_marks; entry; entry = entry->next) {
				DWORD attr = GetFileAttributesW(entry->name);
				if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) continue;
				UINT before = document_id;
				change_document(open_existing,entry->name);
				return before != document_id;
			}
		}
		if (index == active_tab) return doc.bookmarks.count != 0;
		if (!tabs[index].buffer.bookmarks.count) continue;
		activate_tab(index);
		return TRUE;
	}
	return FALSE;
}

static void next_bookmark(void)
{
	int i = bookmark_index(doc.bookmarks,row_of(&doc,doc.cursor)+1);
	if (i == doc.bookmarks.count) {
		if (!next_bookmarked_file()) return;
		i = 0;
	}
	if (i >= doc.bookmarks.count) return;
	int pos = doc.lines[doc.bookmarks.items[i].row];
	center_selection(pos,pos);
}

static void bookmark_filename(wchar_t *name, const wchar_t *directory)
{
	wchar_t key[MAX_PATH];
	wcscpy_s(key,MAX_PATH,directory);
	int length = (int)wcslen(key);
	CharUpperBuffW(key,length);
	swprintf_s(name,MAX_PATH,L"bookmarks-%016llx.txt",fingerprint(key,length));
}

static void load_bookmarks(void)
{
	Document data = {0};
	DWORD error = load_file(&data,bookmark_file);
	if (error == ERROR_FILE_NOT_FOUND) return;
	if (error) { bookmark_file[0] = 0; report(error); return; }
	data.text[line_end(&data,0)] = 0;
	if (_wcsicmp(data.text,root)) error = ERROR_INVALID_DATA;
	ClosedMarks **link = &closed_marks, *entry = NULL;
	for (int i = 1; !error && i < data.count; ++i) {
		wchar_t *p = data.text+data.lines[i];
		data.text[line_end(&data,i)] = 0;
		if (!*p) continue;
		wchar_t *end;
		unsigned long row = wcstoul(p,&end,10);
		if (end == p || *end != ' ' || row > max_units) { error = ERROR_INVALID_DATA; break; }
		p = end+1;
		unsigned long long hash = wcstoull(p,&end,16);
		if (end == p || *end != ' ' || !end[1] || wcslen(end+1) >= MAX_PATH) { error = ERROR_INVALID_DATA; break; }
		if (!entry || _wcsicmp(entry->name,end+1)) {
			entry = calloc(1,sizeof(*entry));
			if (!entry) { error = ERROR_OUTOFMEMORY; break; }
			wcscpy_s(entry->name,MAX_PATH,end+1);
			*link = entry;
			link = &entry->next;
		}
		Bookmarks *marks = &entry->marks;
		Bookmark *items = realloc(marks->items,(marks->count+1)*sizeof(Bookmark));
		if (!items) { error = ERROR_OUTOFMEMORY; break; }
		marks->items = items;
		items[marks->count++] = (Bookmark){(int)row,hash};
	}
	destroy_document(&data);
	if (error) {
		while (closed_marks) restore_bookmarks(NULL,closed_marks->name);
		bookmark_file[0] = 0;
		report(error);
	}
}

static BOOL append_bookmarks(Document *data, const wchar_t *name, Bookmarks marks)
{
	if (!*name) return TRUE;
	for (int i = 0; i < marks.count; ++i) {
		Bookmark mark = marks.items[i];
		wchar_t line[MAX_PATH+40];
		int n = swprintf_s(line,_countof(line),L"\n%d %016llx %s",mark.row,mark.fingerprint,name);
		if (!splice(data,data->length,data->length,line,n)) return FALSE;
	}
	return TRUE;
}

static void save_bookmarks(void)
{
	if (!bookmarks_changed || !*bookmark_file) return;
	Document data;
	BOOL ok = init_document(&data,root,(int)wcslen(root));
	for (int i = 0; ok && i < tab_count; ++i)
		ok = append_bookmarks(&data,tab_path(i),i == active_tab ? doc.bookmarks : tabs[i].buffer.bookmarks);
	for (ClosedMarks *entry = closed_marks; ok && entry; entry = entry->next)
		ok = append_bookmarks(&data,entry->name,entry->marks);
	if (report(ok ? save_file(&data,bookmark_file) : ERROR_OUTOFMEMORY)) bookmarks_changed = FALSE;
	destroy_document(&data);
}

