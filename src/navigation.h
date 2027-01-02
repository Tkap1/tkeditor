#pragma once

// Keep one file identity across tab switches, Save As and reopening a path.
// Untitled buffers have their own identity even when their titles are reused.
typedef struct {
	VisitFile *file;
	int row, offset;
} Visit;

static Visit *visits;
static int visit_count, visit_capacity, visit_index = -1;

// Keep only paths. Opening a file by any route removes it from the stack.
static wchar_t **closed_files;
static int closed_count, closed_capacity;

static void remember_closed(const wchar_t *name)
{
	if (!*name) return;
	if (closed_count == closed_capacity) {
		int capacity = max(16,closed_capacity*2);
		wchar_t **next = realloc(closed_files,capacity*sizeof(*next));
		if (!next) { report(ERROR_OUTOFMEMORY); return; }
		closed_files = next;
		closed_capacity = capacity;
	}
	wchar_t *copy = _wcsdup(name);
	if (!copy) { report(ERROR_OUTOFMEMORY); return; }
	closed_files[closed_count++] = copy;
}

static void forget_closed(const wchar_t *name)
{
	for (int i = closed_count-1; i >= 0; --i) {
		if (_wcsicmp(closed_files[i],name)) continue;
		free(closed_files[i]);
		--closed_count;
		memmove(closed_files+i,closed_files+i+1,(closed_count-i)*sizeof(*closed_files));
		break;
	}
}

static void reopen_closed(void)
{
	while (closed_count) {
		const wchar_t *name = closed_files[closed_count-1];
		DWORD attr = GetFileAttributesW(name);
		if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
			change_document(open_existing,name);
			return;
		}
		free(closed_files[--closed_count]);
	}
}

static void free_navigation(void)
{
	while (visit_files) {
		VisitFile *next = visit_files->next;
		free(visit_files);
		visit_files = next;
	}
	free(visits);
	visits = NULL;
	visit_file = NULL;
	visit_count = visit_capacity = 0;
	visit_index = -1;
}

static void record_position(void)
{
	if (!visit_file && *path) {
		for (VisitFile *f = visit_files; f; f = f->next) {
			if (!_wcsicmp(f->name,path)) { visit_file = f; break; }
		}
	}
	if (!visit_file) {
		visit_file = malloc(sizeof(*visit_file));
		if (!visit_file) return;
		wcscpy_s(visit_file->name,MAX_PATH,path);
		visit_file->next = visit_files;
		visit_files = visit_file;
	}
	int row = row_of(&doc,doc.cursor);
	Visit here = {visit_file,row,doc.cursor-doc.lines[row]};
	if (visit_index >= 0 && visits[visit_index].file == visit_file && visits[visit_index].row == row) {
		visits[visit_index] = here;
		return;
	}
	if (visit_index+1 == visit_capacity) {
		int cap = max(64,visit_capacity*2);
		Visit *next = realloc(visits,cap*sizeof(*next));
		if (!next) return;
		visits = next;
		visit_capacity = cap;
	}
	visits[++visit_index] = here;
	visit_count = visit_index+1;
}

static BOOL visit_tab(VisitFile *file)
{
	if (file == visit_file) return TRUE;
	for (int i = 0; i < tab_count; ++i) {
		if (i != active_tab && tabs[i].visit == file) {
			activate_tab(i);
			return TRUE;
		}
	}
	if (!*file->name || GetFileAttributesW(file->name) == INVALID_FILE_ATTRIBUTES) return FALSE;
	change_document(open_existing,file->name);
	if (_wcsicmp(path,file->name)) return FALSE;
	visit_file = file;
	return TRUE;
}

static void navigate_history(int step)
{
	assert(step == -1 || step == 1);
	for (int i = visit_index+step; i >= 0 && i < visit_count; i += step) {
		Visit *v = visits+i;
		if (!visit_tab(v->file)) continue;
		// The file may have been shortened since this position was recorded.
		v->row = min(v->row,doc.count-1);
		int start = doc.lines[v->row];
		int pos = min(start+v->offset,line_end(&doc,v->row));
		if (pos > start && IS_LOW_SURROGATE(doc.text[pos])) --pos;
		visit_index = i;
		center_selection(pos,pos);
		return;
	}
}
