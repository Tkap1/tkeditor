#pragma once

static struct {
	Child child;
	HANDLE thread;
	Diff result;
	BOOL stale;
} diff_job;

static int diff_follow_top = INT_MIN;

static void discard_diff(Diff *d)
{
	free(d->lines);
	destroy_document(&d->buffer);
	*d = (Diff){0};
}

static void mark_change(Diff *d, int old, int added)
{
	const wchar_t *a = d->buffer.text+d->buffer.lines[old];
	const wchar_t *b = d->buffer.text+d->buffer.lines[added];
	int n = (int)wcslen(a), m = (int)wcslen(b), p = 0, s = 0;
	while (p < min(n,m) && a[p] == b[p]) ++p;
	if (p && IS_HIGH_SURROGATE(a[p-1])) --p;
	while (s < min(n,m)-p && a[n-1-s] == b[m-1-s]) ++s;
	if (s && IS_LOW_SURROGATE(a[n-s])) --s;
	if (2*(p+s) < max(n,m)) return;
	d->lines[old].begin = d->lines[added].begin = p;
	d->lines[old].end = n-s;
	d->lines[added].end = m-s;
}

// Compact the zero-context patch in place into a read-only document.
// Keep signs and line numbers out of the searchable, copyable text.
static BOOL parse_diff(Diff *d)
{
	Document *b = &d->buffer;
	int row = -1, old = 0, hunk = 0, pair = 0, capacity = 0;
	wchar_t *next;
	for (wchar_t *p = b->text; p && *p; p = next) {
		next = wcschr(p,'\n');
		if (next) {
			if (next > p && next[-1] == '\r') next[-1] = 0;
			*next++ = 0;
		}
		if (!wcsncmp(p,L"@@ -",4)) {
			wchar_t *plus = wcsstr(p,L" +"), *end;
			if (!plus) return FALSE;
			old = wcstol(p+4,NULL,10);
			row = wcstol(plus+2,&end,10);
			if (old < 0 || old > max_units || row < 0 || row > max_units) return FALSE;
			// A zero-length range names the line before the deletion.
			if (wcsncmp(end,L",0 ",3)) --row;
			hunk = pair = d->count;
		} else if (row >= 0 && (*p == '-' || *p == '+')) {
			if (d->count == capacity) {
				capacity = max(32,capacity*2);
				DiffLine *lines = realloc(d->lines,capacity*sizeof(*lines));
				if (!lines) return FALSE;
				d->lines = lines;
				int *offsets = realloc(b->lines,capacity*sizeof(*offsets));
				if (!offsets) return FALSE;
				b->lines = offsets;
			}
			BOOL add = *p == '+';
			int i = d->count++, n = (int)wcslen(p+1);
			d->lines[i] = (DiffLine){row,add ? row+1 : -old++,hunk};
			d->max_number = max(d->max_number,abs(d->lines[i].number));
			b->lines[i] = b->length;
			wmemmove(b->text+b->length,p+1,n+1);
			b->length += n+1;
			if (add) {
				if (pair < i && d->lines[pair].number < 0) {
					d->lines[pair].row = row;
					mark_change(d,pair++,i);
				}
				++row;
			}
		}
	}
	if (!d->count) return FALSE;
	for (int i = 1; i < d->count; ++i) b->text[b->lines[i]-1] = '\n';
	--b->length;
	b->count = d->count;
	b->comments = plain_text;
	return TRUE;
}

static DWORD WINAPI read_diff(void *unused)
{
	(void)unused;
	Child *child = &diff_job.child;
	Diff *d = &diff_job.result;
	char *bytes = NULL;
	DWORD size = 0, capacity = 0, got, code;
	for (;;) {
		if (size == capacity) {
			if (capacity >= max_units) break;
			capacity = max(4096,capacity*2);
			char *more = realloc(bytes,capacity);
			if (!more) break;
			bytes = more;
		}
		if (!ReadFile(child->output,bytes+size,capacity-size,&got,NULL) || !got) break;
		size += got;
	}
	CloseHandle(child->output);
	child->output = NULL;
	if (WaitForSingleObject(child->process,INFINITE) == WAIT_OBJECT_0 &&
		GetExitCodeProcess(child->process,&code) && !code && size && size < capacity) {
		d->buffer.text = malloc((size+1)*sizeof(wchar_t));
		if (d->buffer.text) {
			int n = MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes,size,d->buffer.text,size);
			if (!n) n = MultiByteToWideChar(1252,0,bytes,size,d->buffer.text,size);
			d->buffer.text[n] = 0;
			if (!parse_diff(d)) discard_diff(d);
		}
	}
	free(bytes);
	close_child(child);
	PostMessageW(window,diff_finished,0,0);
	return 0;
}

static BOOL git_directory(const wchar_t *file)
{
	wchar_t name[MAX_PATH+5];
	wcscpy_s(name,_countof(name),file);
	for (wchar_t *p; (p = wcsrchr(name,'\\')) != NULL; *p = 0) {
		wcscpy_s(p+1,_countof(name)-(p+1-name),L".git");
		if (GetFileAttributesW(name) != INVALID_FILE_ATTRIBUTES) return TRUE;
	}
	return FALSE;
}

static int diff_origin(int width)
{
	int cells = 2;
	for (int n = max(doc.count,diff.max_number); n >= 100; n /= 10) ++cells;
	return width/2+2*pad+(cells+2)*gpu.cw;
}

static void center_change(int row, int column)
{
	int target = min(doc.count-1,diff.lines[row].row);
	doc.anchor = doc.cursor = position_at(&doc,target,column);
	goal = -1;
	top = target-rows/2;
}

// A deletion occupies no rows in the current file.
static BOOL diff_separator(int i)
{
	if (!i || diff.lines[i].hunk != i) return FALSE;
	DiffLine previous_line = diff.lines[i-1];
	int gap = diff.lines[i].row-previous_line.row-(previous_line.number > 0);
	return gap >= 5;
}

enum { separator_rows = 3 };

// Fit actual text rows around the separators without adding cursor stops.
static int diff_start(int row, int slot)
{
	while (row && slot > 0) {
		slot -= 1 + (diff_separator(row) ? separator_rows : 0);
		if (slot < 0) break;
		--row;
	}
	return row;
}

static int diff_row_at(int y)
{
	if (y < 0) return diff_top-1;
	int row = diff_top;
	while (row < diff.count && y >= gpu.ch) {
		y -= gpu.ch;
		++row;
		if (row < diff.count && diff_separator(row)) {
			if (y < separator_rows*gpu.ch/2) return row-1;
			y -= separator_rows*gpu.ch;
		}
	}
	return row;
}

static void reveal_diff(BOOL center)
{
	Document *d = &diff.buffer;
	int row = row_of(d,d->cursor), col = column_in_row(d,row,d->cursor);
	int columns = max(1,(client_width-diff_origin(client_width)-pad)/gpu.cw);
	left = diff_left = max(col-columns+1,min(col,diff_left));
	diff_top = center ? diff_start(row,rows/2) :
		max(diff_start(row,last_slot),min(row-first_slot,diff_top));
	diff_top = min(diff_top,diff_start(diff.count-1,rows-1));
	center_change(row,col);
	reset_blink();
}

static void focus_diff(BOOL active)
{
	if (diff_active == active) return;
	assert(!active || diff.count);
	end_replace();
	finder.current = 0;
	diff_active = active;
	diff_goal = -1;
	if (active) {
		single_cursor();
		end_snippet();
	} else {
		top = max(-first_slot,min(top,doc.count-1-last_slot));
		diff_follow_top = top;
	}
	reset_blink();
}

static void clear_diff(void)
{
	BOOL counting = diff_active && find_dialog();
	if (counting) stop_find_count();
	focus_diff(FALSE);
	discard_diff(&diff);
	diff_top = diff_left = 0;
	diff_follow_top = INT_MIN;
	left = max(0,column_of(&doc,doc.cursor)-visible_columns()+1);
	if (counting) update_find_count();
	redraw();
}

static BOOL git_executable(wchar_t *exe)
{
	const wchar_t *env = _wgetenv(L"PATH");
	if (!env || !*env) return FALSE;
	DWORD n = SearchPathW(env,L"git.exe",NULL,MAX_PATH,exe,NULL);
	return n && n < MAX_PATH;
}

static BOOL start_diff(void)
{
	if (diff_job.thread) {
		diff_job.stale = TRUE;
		return diff_mode && *path;
	}
	if (!diff_mode || !*path) return FALSE;
	wchar_t directory[MAX_PATH], *leaf, exe[MAX_PATH], cmd[MAX_PATH+256];
	DWORD n = GetFullPathNameW(path,MAX_PATH,directory,&leaf);
	if (!n || n >= MAX_PATH || !leaf || !git_directory(directory) || !git_executable(exe)) return FALSE;
	swprintf_s(cmd,_countof(cmd),L"git --no-optional-locks --no-pager --literal-pathspecs diff --no-color --no-ext-diff "
		L"--no-textconv --no-renames -U0 --inter-hunk-context=0 HEAD -- \"%s\"",leaf);
	*leaf = 0;
	if (start_child(&diff_job.child,exe,cmd,directory)) return FALSE;
	CloseHandle(diff_job.child.input);
	diff_job.child.input = NULL;
	diff_job.thread = CreateThread(NULL,0,read_diff,NULL,0,NULL);
	if (!diff_job.thread) close_child(&diff_job.child);
	return diff_job.thread != NULL;
}

static void refresh_diff(void)
{
	if (!start_diff() && diff.count) clear_diff();
}

static void finish_diff(void)
{
	if (!diff_job.thread) return;
	WaitForSingleObject(diff_job.thread,INFINITE);
	CloseHandle(diff_job.thread);
	diff_job.thread = NULL;
	if (diff_job.stale) {
		diff_job.stale = FALSE;
		discard_diff(&diff_job.result);
		refresh_diff();
		return;
	}
	if (!diff_job.result.count) {
		if (diff.count) clear_diff();
	} else {
		BOOL counting = diff_active && find_dialog();
		if (counting) stop_find_count();
		int cursor = diff.buffer.cursor, anchor = diff.buffer.anchor;
		discard_diff(&diff);
		diff = diff_job.result;
		diff_job.result = (Diff){0};
		diff_follow_top = INT_MIN;
		int col = column_of(&doc,doc.cursor);
		left = max(col-visible_columns()+1,min(col,left));
		if (diff_active) {
			Document *d = &diff.buffer;
			d->cursor = min(cursor,d->length);
			d->anchor = min(anchor,d->length);
			if (IS_LOW_SURROGATE(d->text[d->cursor])) --d->cursor;
			if (IS_LOW_SURROGATE(d->text[d->anchor])) --d->anchor;
			finder.current = 0;
			reveal_diff(FALSE);
		}
		if (counting) update_find_count();
		redraw();
	}
}

// For scrolling from the file, group removals at the start of their
// hunk so the lookup stays ordered even when replacements are paired.
static int first_change(void)
{
	int lo = 0, hi = diff.count;
	while (lo < hi) {
		int mid = lo+(hi-lo)/2;
		DiffLine line = diff.lines[mid];
		int row = line.number < 0 ? diff.lines[line.hunk].row : line.row;
		if (row < top) lo = mid+1;
		else hi = mid;
	}
	return min(lo,diff_start(diff.count-1,rows-1));
}

static void paint_diff(int width, int height)
{
	Document *d = &diff.buffer;
	int x = width/2, cw = gpu.cw, ch = gpu.ch, origin = diff_origin(width);
	int a = min(d->anchor,d->cursor), b = max(d->anchor,d->cursor);
	SelectionMatches occurrences = {.start = a, .length = b-a, .document = d};
	int caret = row_of(d,d->cursor), columns = max(0,(width-origin)/cw);
	draw_quad(x,0,width-x,height,background_color,0);
	draw_quad(x,0,1,height,diff_active ? ui.accent : tint_background(foreground_color,28),0);
	if (!diff_active && diff_follow_top != top) {
		diff_top = first_change();
		diff_follow_top = top;
	}
	int y = tab_height()+pad;
	for (int i = diff_top; i < diff.count && y < height; ++i, y += ch) {
		DiffLine line = diff.lines[i];
		if (i > diff_top && diff_separator(i)) {
			UINT color = tint_background(foreground_color,55);
			for (int j = 0; j < separator_rows; ++j, y += ch)
				draw_hyphens(x+1,width,y,color);
		}
		UINT ink = diff_ink(line.number);
		UINT bg = tint_background(ink,diff_active && i == caret ? 25 : 11);
		draw_quad(x+1,y,width-x-1,ch,bg,0);
		draw_number(abs(line.number),origin-2*cw-pad,y,ink);
		draw_quad(origin-2*cw,y,cw,ch,ink,(line.number < 0 ? '-' : '+') | glyph_mask(bg));
		paint_line(d,i,origin,y,diff_left,columns,a,b,no_braces,occurrences.length ? &occurrences : NULL);
		if (diff_active && i == caret && !palette && GetFocus() == window)
			paint_cursor_point(column_in_row(d,i,d->cursor)-diff_left,y,origin,columns,FALSE);
	}
}
