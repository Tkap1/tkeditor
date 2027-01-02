#pragma once

// Keep the submitted ranges separate from the worker and the editable Find draft.
// A replacement never introduces another target, even for zero-width patterns.
static struct {
	FileIndex index;
	FindRanges local, *files;
	int file, item, remaining;
	wchar_t text[MAX_PATH];
} replacing;

static void end_replace(void)
{
	if (!replacing.remaining && !replacing.files && !replacing.local.items) return;
	free_ranges(&replacing.local);
	free_replace_files(replacing.files,&replacing.index);
	memset(&replacing,0,sizeof(replacing));
	finder.current = 0;
	redraw();
}

static FindRanges *replace_ranges(void)
{
	return replacing.files ? &replacing.files[replacing.file] : &replacing.local;
}

// The workspace worker counts only. Collect positions from the actual
// tab on first visit, so a common query costs no per-hit memory while typing.
static BOOL open_replace_file(FindRanges *r)
{
	IndexedFile *stamp = &replacing.index.entries[replacing.file];
	const wchar_t *relative = replacing.index.names+stamp->offset;
	wchar_t name[MAX_PATH];
	DWORD n = GetFullPathNameW(relative,MAX_PATH,name,NULL);
	if (!n || n >= MAX_PATH) return report(ERROR_BAD_PATHNAME);
	if (_wcsicmp(name,path)) change_document(open_existing,name);
	if (_wcsicmp(name,path)) return FALSE;
	if (r->items) {
		if (doc.revision != doc.saved || (stamp->size == disk_version.nFileSizeLow &&
			!CompareFileTime(&stamp->written,&disk_version.ftLastWriteTime))) return TRUE;
	} else {
		int expected = r->count, start, end;
		r->count = 0;
		UErrorCode status = U_ZERO_ERROR;
		uregex_setText(finder.pattern,doc.text,doc.length,&status);
		while (next_find_match(&start,&end,&status)) {
			if (!add_range(r,start,end)) { status = U_MEMORY_ALLOCATION_ERROR; break; }
		}
		detach_text(finder.pattern);
		if (status == U_MEMORY_ALLOCATION_ERROR) return report(ERROR_OUTOFMEMORY);
		if (U_FAILURE(status)) {
			MessageBoxW(window,L"Search exceeded regex limits.",L"tkeditor",MB_ICONWARNING);
			return FALSE;
		}
		if (expected == r->count) return TRUE;
	}
	MessageBoxW(window,L"Search results changed. Run Find and Replace again.",L"tkeditor",MB_ICONINFORMATION);
	return FALSE;
}

static void select_replacement(int direction)
{
	FindRanges *r = replace_ranges();
	replacing.item += direction;
	BOOL backward = direction < 0;
	BOOL entering = FALSE;
	while (replacing.item < r->first || replacing.item >= r->count) {
		if (replacing.files) {
			int count = replacing.index.count;
			replacing.file = (replacing.file+(backward ? count-1 : 1))%count;
			r = replace_ranges();
			entering = TRUE;
		}
		replacing.item = backward ? r->count-1 : r->first;
	}
	if (replacing.files && (entering || !r->items) && !open_replace_file(r)) {
		end_replace();
		return;
	}
	FindRange hit = r->items[replacing.item];
	int a = hit.start+r->shift, b = hit.end+r->shift;
	assert(a >= 0 && a <= b && b <= doc.length);
	// Removing a match leaves its successor at the same rank, even across files.
	int current = finder.current+direction;
	if (current < 1) current = replacing.remaining;
	if (current > replacing.remaining) current = 1;
	select_match(a,b,current,replacing.remaining);
}

static void begin_replace(void)
{
	if (finder.waiting || finder.counter) { finder.submit_pending = TRUE; return; }
	finder.submit_pending = FALSE;
	if (finder.message || !query.length) return;
	if (!finder.matches) { finder.message = L"0 matches"; redraw(); return; }
	if (!submit_find()) return;
	wcscpy_s(replacing.text,MAX_PATH,replace_input.text);
	replacing.remaining = finder.matches;
	int preceding = 0;
	if (replace_all_files) {
		replacing.index = scan.index;
		replacing.files = scan.ranges;
		if (scan.current >= 0 && scan.ranges[scan.current].count) {
			replacing.file = scan.current;
			replacing.item = scan.initial.index;
			for (int i = 0; i < scan.current; ++i) preceding += scan.ranges[i].count;
		}
		scan.index = (FileIndex){0};
		scan.ranges = NULL;
	} else {
		replacing.local = finder.draft;
		replacing.item = finder.initial.index;
		finder.draft = (FindRanges){0};
	}
	finder.current = preceding+replacing.item+1;
	close_palette();
	select_replacement(0);
}

static void replace_current(void)
{
	if (!match_selected()) { end_replace(); return; }
	int length = (int)wcslen(replacing.text);
	int delta = length-(finder.end-finder.start);
	if (length || delta) {
		edit(replacing.text,length,0);
		if (doc.revision == finder.revision) return;
	}
	if (!--replacing.remaining) { end_replace(); return; }
	FindRanges *r = replace_ranges();
	// Sequential Enter presses consume a prefix in constant time.
	if (replacing.item == r->first) {
		++r->first;
		++replacing.item;
		r->shift += delta;
	} else {
		--r->count;
		for (int i = replacing.item; i < r->count; ++i) {
			FindRange next = r->items[i+1];
			r->items[i] = (FindRange){next.start+delta,next.end+delta};
		}
	}
	select_replacement(0);
}
