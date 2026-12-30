#pragma once

static const struct {
	int id;
	const wchar_t *name, *shortcut;
} actions[] = {
	{cmd_open, L"Open File", L"Ctrl+P"},
	{cmd_switch_header_source, L"Switch Between Header and Source", L"Ctrl+I"},
	{cmd_find, L"Find", L"Ctrl+F"},
	{cmd_find_next, L"Find Next", L"F3"},
	{cmd_find_previous, L"Find Previous", L"Shift+F3"},
	{cmd_search, L"Global Search", L"Ctrl+Shift+F"},
	{cmd_symbols, L"Go to Symbol", L"Ctrl+Shift+O"},
	{cmd_definition, L"Go to Definition", L"Ctrl+U"},
	{cmd_back, L"Go Back", L"Alt+Left"},
	{cmd_forward, L"Go Forward", L"Alt+Right"},
	{cmd_font_larger, L"Increase Font Size", L"Ctrl+Numpad +"},
	{cmd_font_smaller, L"Decrease Font Size", L"Ctrl+Numpad -"},
	{cmd_line, L"Go to Line", L"Ctrl+G"},
	{cmd_bookmark, L"Toggle Line Bookmark", L"Ctrl+Shift+X"},
	{cmd_next_bookmark, L"Next Bookmark", L"Ctrl+Shift+C"},
	{cmd_snippet, L"Insert Snippet", L"Ctrl+O"},
	{cmd_python, L"Run Python Snippet", L""},
	{cmd_new, L"New File", L"Ctrl+N"},
	{cmd_save, L"Save", L"Ctrl+S"},
	{cmd_as, L"Save As", L""},
	{cmd_close, L"Close File", L"Ctrl+W"},
	{cmd_global_settings, L"Open Global Settings", L""},
	{cmd_local_settings, L"Open Local Settings", L""},
	{cmd_undo, L"Undo", L"Ctrl+Z"},
	{cmd_redo, L"Redo", L"Ctrl+Y"},
	{cmd_delete_line, L"Delete Line", L"Ctrl+X"},
	{cmd_move_up, L"Move Line Up", L"Alt+Up"},
	{cmd_move_down, L"Move Line Down", L"Alt+Down"},
	{cmd_duplicate_up, L"Duplicate Line Above", L"Alt+Shift+Up"},
	{cmd_duplicate_down, L"Duplicate Line Below", L"Alt+Shift+Down"},
	{cmd_line_cursors, L"Add Cursors to Line Ends", L"Ctrl+Shift+L"},
	{cmd_cursor_above, L"Add Cursor Above", L"Ctrl+Alt+Up"},
	{cmd_cursor_below, L"Add Cursor Below", L"Ctrl+Alt+Down"},
	{cmd_next_match, L"Add Next Occurrence", L"Ctrl+D"},
	{cmd_skip_match, L"Skip Current Occurrence", L"Ctrl+K"},
	{cmd_cut, L"Cut", L""},
	{cmd_copy, L"Copy", L"Ctrl+C"},
	{cmd_paste, L"Paste", L"Ctrl+V"},
	{cmd_all, L"Select All", L"Ctrl+A"},
	{cmd_exit, L"Exit", L"Alt+F4"}
};

typedef struct { int index, score; } Match;
static enum Palette { hidden, action_palette, file_palette, line_palette, snippet_palette, python_palette, search_palette, symbol_palette, find_palette } palette;
static const Snippet **choices;
static int choice_count;
static FileIndex files;
static Document query;
static int query_left, results, selected, first_result;
static Match *matches;

static BOOL snippet_picker(enum Palette mode)
{
	return mode == snippet_palette || mode == python_palette;
}

static void run_python(const Snippet *item);

static BOOL search_dialog(void)
{
	return palette == search_palette || palette == symbol_palette;
}

static BOOL same_letter(wchar_t a, wchar_t b)
{
	if (a == b) return TRUE;
	if (a < 128 && b < 128)
		return (a|32) >= 'a' && (a|32) <= 'z' && (a|32) == (b|32);
	return CompareStringOrdinal(&a, 1, &b, 1, TRUE) == CSTR_EQUAL;
}

static void close_palette(void);
static void show_palette(enum Palette mode);
static void select_result(int i);
static void filter_palette(BOOL typing);
#include "search.h"
#include "find.h"

static const wchar_t *item_name(int index)
{
	if (palette == symbol_palette) return scan.names[index];
	if (snippet_picker(palette)) return choices[index]->name;
	return palette == file_palette ? files.names+files.entries[index].offset : actions[index].name;
}

static void refresh_search(void)
{
	if (palette == search_palette && results) remember_search();
	if (search_dialog()) queue_search(FALSE);
}

static BOOL path_letter(wchar_t a, wchar_t b)
{
	return (a == '\\' && b == '/') || same_letter(a,b);
}

typedef struct { BYTE letters[MAX_PATH]; int span; } Highlight;

// Try each possible start. Prefer consecutive letters and word boundaries.
// Only visible rows need the positions for highlighting.
static int match_score(const wchar_t *name, const wchar_t *q, Highlight *highlight)
{
	if (!*q) return 0;
	BOOL symbols = palette == symbol_palette;
	const wchar_t *slash = symbols ? NULL : wcsrchr(name, '\\');
	int base = slash ? (int)(slash-name)+1 : 0;
	int length = (int)wcslen(name), n = (int)wcslen(q), best = -1;
	for (int start = 0; start+n <= length; ++start) {
		if (!path_letter(name[start], q[0])) continue;
		int pos = start, boundaries = 0;
		for (int i = 0; i < n; ++i) {
			while (pos < length && !path_letter(name[pos], q[i])) ++pos;
			if (pos == length) return best;
			if (!pos || wcschr(L"\\ ._-", name[pos-1])) ++boundaries;
			++pos;
		}
		int gaps = pos-start-n;
		int tier = start >= base ? 2 : 1;
		if (!gaps) {
			if (symbols) tier = 4 + match_edges(name,length,start,pos);
			else if (start == base) tier = pos == length ? 7 : 5;
			else tier = start >= base ? 4 : 3;
			if (!start && pos == length) tier = 8;
		}
		int score = tier*10000 + boundaries*8 - gaps*12 - (start >= base ? start-base : start) - length;
		if (score <= best) continue;
		best = score;
		if (highlight) {
			highlight->span = pos-start;
			memset(highlight->letters, 0, MAX_PATH);
			for (int i = 0, j = start; i < n; ++i) {
				while (!path_letter(name[j], q[i])) ++j;
				highlight->letters[j++] = 1;
			}
		}
		if (tier >= (symbols ? 6 : 5)) break;
	}
	return best;
}

static int compare_matches(const void *a, const void *b)
{
	const Match *x = a, *y = b;
	return x->score == y->score ? x->index-y->index : y->score-x->score;
}

static void rank_recent(void)
{
	wchar_t *data = read_recent();
	if (!data) return;
	int rank = results;
	for (const wchar_t *p = data; *p && rank; p += wcslen(p)+1) {
		int file = indexed_path(&files,root,p);
		if (file >= 0) matches[file].score = rank--;
	}
	free(data);
	if (rank != results) qsort(matches, results, sizeof(Match), compare_matches);
}

static int item_count(enum Palette mode)
{
	if (mode == symbol_palette && matches) return scan.count;
	if (snippet_picker(mode)) return choice_count;
	if (mode == file_palette) return files.count;
	if (mode == action_palette) return (int)_countof(actions);
	return 0;
}

static int requested_line(void)
{
	int line = 0;
	for (const wchar_t *p = query.text; *p; ++p) {
		if (*p < '0' || *p > '9') return 0;
		int digit = *p-'0';
		if (line > (INT_MAX-digit)/10) return 0;
		line = line*10+digit;
		if (line > doc.count) return 0;
	}
	return line;
}

static void filter_palette(BOOL typing)
{
	int count = item_count(palette);
	results = selected = first_result = 0;
	if (palette == find_palette) {
		update_find_count();
		finder.index = typing || !finder.count ? -1 : 0;
	}
	if (palette == search_palette) queue_search(typing);
	for (int i = 0; i < count; ++i) {
		int score = match_score(item_name(i), query.text, NULL);
		if (score >= 0) matches[results++] = (Match){i, score};
	}
	if (*query.text && results > 1) qsort(matches, results, sizeof(Match), compare_matches);
	if (!*query.text && palette == file_palette && results > 1) rank_recent();
	if (palette == symbol_palette) {
		int restore = 0;
		if (!typing && results && !wcscmp(query.text,previous_symbols.pattern)) {
			SearchHit *hit = surviving_hit(&previous_symbols);
			if (hit) {
				int index = (int)(hit-scan.hits);
				for (int i = 0; i < results; ++i)
					if (matches[i].index == index) { restore = i; break; }
			}
		}
		select_result(restore);
	}
	reset_blink();
}

static void close_palette(void)
{
	hide_hints();
	if (*definition.name) cancel_search();
	if (palette == find_palette) stop_find_count();
	if (search_dialog()) {
		remember_search();
		cancel_search();
	}
	if (GetCapture() == window) ReleaseCapture();
	destroy_document(&query);
	free(choices);
	choices = NULL;
	choice_count = 0;
	free_index(&files);
	free(matches);
	matches = NULL;
	palette = hidden;
	redraw();
}

static void refresh_snippets(void)
{
	if (!snippet_picker(palette)) return;
	int total = settings[0].snippet_count + settings[1].snippet_count;
	free(choices);
	free(matches);
	choices = malloc(total*sizeof(*choices));
	matches = malloc(total*sizeof(*matches));
	if (total && (!choices || !matches)) {
		close_palette();
		report(ERROR_OUTOFMEMORY);
		return;
	}
	choice_count = 0;
	for (int layer = 0; layer < 2; ++layer) {
		for (int i = 0; i < settings[layer].snippet_count; ++i) {
			const Snippet *item = &settings[layer].snippets[i];
			if (item->python != (palette == python_palette)) continue;
			if (!overridden_snippet(layer,i)) choices[choice_count++] = item;
		}
	}
	filter_palette(FALSE);
}

static void show_palette(enum Palette mode)
{
	close_palette();
	if (mode == file_palette && !report(build_index(&files, root, NULL, NULL))) return;
	int count = item_count(mode);
	if (count) matches = malloc(count*sizeof(Match));
	const wchar_t *initial = mode == search_palette ? last_query :
		mode == symbol_palette ? last_symbol_query : L"";
	if (mode == find_palette && finder.count) initial = finder.terms[0];
	if ((count && !matches) || !init_document(&query, initial, (int)wcslen(initial))) {
		close_palette();
		report(ERROR_OUTOFMEMORY);
		return;
	}
	palette = mode;
	query.cursor = query.length;
	query_left = 0;
	if (snippet_picker(mode)) refresh_snippets();
	else if (mode == symbol_palette) { refresh_search(); reset_blink(); }
	else filter_palette(FALSE);
}

typedef struct { int x, y, w, h, row, list, visible, cells, context; } Layout;

static Layout palette_layout(void)
{
	RECT r;
	GetClientRect(window, &r);
	int row = gpu.ch+8;
	int w = max(1,min(80*gpu.cw,r.right-2*pad));
	int limit = max(1,min(12,(r.bottom-5*pad-row)/row));
	int context = 0, extra = 0;
	if (search_dialog()) {
		w = max(1,r.right-2*max(pad,r.right/20));
		int space = r.bottom-2*max(pad,r.bottom/20)-5*pad-2*row;
		// Split the space below the input evenly, keeping a center preview line.
		context = max(1,space/(2*gpu.ch));
		if (!(context%2)) --context;
		limit = max(1,(space-context*gpu.ch)/row);
		extra = row+pad+context*gpu.ch;
	}
	int visible = max(1,min(results,limit));
	if (palette == find_palette) visible = limit = 2;
	if (context) visible = limit;
	int full_height = 4*pad+row+limit*row+extra;
	int y = max(0,(r.bottom-full_height)/2);
	int h = full_height-(limit-visible)*row;
	return (Layout){(r.right-w)/2,y,w,h,row,y+3*pad+row+(context ? row : 0),
		visible,max(1,(w-4*pad)/gpu.cw),context};
}

static void select_result(int i)
{
	int visible = palette_layout().visible;
	selected = max(0,min(i,results-1));
	first_result = min(max(0,results-visible), max(selected-visible+1,min(first_result,selected)));
	if (search_dialog()) update_preview();
	redraw();
}

static void accept_result(int i)
{
	if (palette == find_palette) {
		if (submit_find()) find_in_document(TRUE,FALSE);
		return;
	}
	if (palette == line_palette) {
		int line = requested_line();
		if (!line) return;
		close_palette();
		single_cursor();
		end_snippet();
		doc.anchor = doc.cursor = doc.lines[line-1];
		goal = -1;
		reveal();
		return;
	}
	if (search_dialog() && (pending_search || (worker && !scan.cancel))) {
		open_selected = TRUE;
		return;
	}
	if (i < 0 || i >= results) return;
	if (search_dialog()) { open_hit(i); return; }
	int index = matches[i].index;
	if (palette == file_palette) change_document(open_existing, item_name(index));
	else if (snippet_picker(palette)) {
		const Snippet *item = choices[index];
		close_palette();
		if (item->python) { run_python(item); return; }
		single_cursor();
		insert_snippet(item->body);
	}
	else {
		close_palette();
		command(actions[index].id);
	}
}

static void toggle_search_mode(void)
{
	if (palette == symbol_palette) {
		symbols_all = !symbols_all;
		if (!*finder.file || !WritePrivateProfileStringW(L"Symbols",L"AllFiles",symbols_all ? L"1" : L"0",finder.file))
			MessageBoxW(window,L"Could not save symbol scope.",L"tkeditor",MB_ICONWARNING);
		refresh_search();
		redraw();
		return;
	}
	regex_mode = !regex_mode;
	filter_palette(FALSE);
}

static BOOL palette_key(int key)
{
	if (palette == find_palette) {
		switch (key) {
		case VK_F2: toggle_find(find_case); return TRUE;
		case VK_F4: toggle_find(find_word); return TRUE;
		case VK_F5: toggle_find(find_regex); return TRUE;
		case VK_UP: case VK_DOWN: cycle_find(key == VK_UP); return TRUE;
		}
	}
	if (key == VK_F2 && search_dialog()) { toggle_search_mode(); return TRUE; }
	switch (key) {
	case VK_ESCAPE: close_palette(); break;
	case VK_HOME:
	case VK_END:
		if (!results || GetKeyState(VK_CONTROL) >= 0 || GetKeyState(VK_SHIFT) < 0) return FALSE;
		select_result(key == VK_HOME ? 0 : results-1);
		break;
	case VK_UP: select_result(selected-1); break;
	case VK_DOWN: select_result(selected+1); break;
	case VK_PRIOR: select_result(selected-palette_layout().visible); break;
	case VK_NEXT: select_result(selected+palette_layout().visible); break;
	default: return FALSE;
	}
	return TRUE;
}

static void scroll_query(int cells)
{
	int col = column_of(&query, query.cursor);
	query_left = max(col-cells+1, min(query_left, col));
	if (query_left) {
		int end = column_of(&query, query.length);
		query_left = min(query_left, max(0,end-cells+1));
	}
}

static void rounded_box(int x, int y, int w, int h, int radius, UINT color)
{
	if (w <= 0 || h <= 0) return;
	radius = min(radius,min(w,h)/2);
	draw_quad(x,y+radius,w,h-2*radius,color,0);
	for (int i = 0, inset = radius; i < radius; ++i) {
		int dy = radius-i-1;
		while (inset && (radius-inset+1)*(radius-inset+1)+dy*dy <= radius*radius) --inset;
		draw_quad(x+inset,y+i,w-2*inset,1,color,0);
		draw_quad(x+inset,y+h-i-1,w-2*inset,1,color,0);
	}
}

static void label(int x, int y, const wchar_t *s, int cells, UINT color, const BYTE *hits)
{
	for (int i = 0; s[i] && cells > 0; ++i, --cells, x += gpu.cw) {
		UINT key = s[i], ink = hits && hits[i] ? RGB(87,193,255) : color;
		if (IS_HIGH_SURROGATE(key) && IS_LOW_SURROGATE(s[i+1])) key |= (UINT)s[++i] << 16;
		if (key != ' ') draw_quad(x,y,gpu.cw,gpu.ch,ink,key);
	}
}

static UINT result_color(int span)
{
	BOOL gaps = span > query.length && !(palette == search_palette && regex_mode);
	return gaps ? RGB(162,174,189) : RGB(235,239,245);
}

static void paint_search(Layout p, int x)
{
	UINT muted = RGB(162,174,189), accent = RGB(118,216,232);
	int cw = gpu.cw, ch = gpu.ch;
	int y = p.list-p.row+4;
	BOOL symbols = palette == symbol_palette;
	const wchar_t *mode = symbols ? (symbols_all ? L"[F2 All files]" : L"[F2 Current file]") :
		(regex_mode ? L"[F2 Regex]" : L"[F2 Fuzzy]");
	label(x,y,mode,p.cells,accent,NULL);
	wchar_t status[96];
	const wchar_t *message = status;
	if (!*root && (!symbols || symbols_all)) message = L"Launch with a directory to search files";
	else if (!symbols && !query.length) message = L"Type to search";
	else if (worker || pending_search) message = L"Searching…";
	else if (scan.error) message = scan.error;
	else if (scan.skipped) swprintf_s(status,_countof(status),L"%d matches   %d skipped",results,scan.skipped);
	else swprintf_s(status,_countof(status),L"%d matches",results);
	int prefix = (int)wcslen(mode)+2;
	label(x+prefix*cw,y,message,p.cells-prefix,muted,NULL);
	if (!results) return;
	for (int i = first_result; i < results && i < first_result+p.visible; ++i) {
		SearchHit hit = result_hit(i);
		y = p.list+(i-first_result)*p.row;
		if (i == selected) rounded_box(p.x+pad,y,p.w-2*pad,p.row,4,RGB(8,68,109));
		wchar_t location[48];
		int n = swprintf_s(location,_countof(location),L"%d:%d",hit.row+1,hit.column+1);
		int cells = max(0,p.cells-n-2);
		int start = x;
		if (symbols) {
			const wchar_t *symbol = item_name(matches[i].index);
			Highlight hits = {0};
			if (hit.length < MAX_PATH) match_score(symbol,query.text,&hits);
			int width = scan.local ? cells : min(cells*2/3,hit.length);
			label(x,y+4,symbol,width,result_color(hits.span),hit.length < MAX_PATH ? hits.letters : NULL);
			start += (width+2)*cw;
			cells = max(0,cells-width-2);
		}
		const wchar_t *name = scan.local ? L"" : search_path(hit.file);
		int skip = max(0,(int)wcslen(name)-cells);
		if (skip && cells) {
			label(start,y+4,L"…",1,muted,NULL);
			++skip;
			if (IS_LOW_SURROGATE(name[skip])) ++skip;
		}
		if (cells) label(start+(skip ? cw : 0),y+4,name+skip,cells-(skip != 0),
			symbols ? muted : result_color(hit.length),NULL);
		label(x+max(0,p.cells-n)*cw,y+4,location,p.cells,i == selected ? accent : muted,NULL);
	}
	y = p.list+p.visible*p.row+pad;
	rounded_box(p.x+pad,y,p.w-2*pad,p.context*ch,4,RGB(19,22,28));
	SearchHit hit = result_hit(selected);
	Document *d = preview;
	int pos = hit_position(d,hit);
	if (pos < 0) { label(x,y,L"Preview unavailable",p.cells,muted,NULL); return; }
	int gutter = 3;
	for (int n = d->count; n >= 100; n /= 10) ++gutter;
	int width = p.cells-gutter;
	if (width < 1) return;
	int scroll = max(0,column_of(d,pos)-width/3);
	for (int i = 0; i < p.context; ++i) {
		int row = hit.row+i-p.context/2;
		if (row < 0 || row >= d->count) continue;
		int line_y = y+i*ch;
		if (row == hit.row) draw_quad(p.x+pad,line_y,p.w-2*pad,ch,RGB(34,46,60),0);
		wchar_t number[16];
		swprintf_s(number,_countof(number),L"%*d",gutter-1,row+1);
		label(x,line_y,number,gutter,row == hit.row ? accent : muted,NULL);
		int origin = x+gutter*cw;
		paint_line(d,row,origin,line_y,scroll,width-1,pos,pos+hit.length);
		if (row == hit.row && !hit.length)
			draw_quad(origin+(column_of(d,pos)-scroll)*cw,line_y,2,ch,accent,0);
	}
}

static RECT scroll_thumb(Layout p)
{
	if (results <= p.visible) return (RECT){0};
	int track = p.visible*p.row;
	int height = max(p.row/2,MulDiv(track,p.visible,results));
	int y = p.list+MulDiv(track-height,first_result,results-p.visible);
	return (RECT){p.x+p.w-pad+2,y,p.x+p.w-2,y+height};
}

static int find_button_width(Layout p)
{
	return (p.w-2*pad)/3;
}

static void paint_find(Layout p, int x)
{
	static const wchar_t *labels[] = {L"F2 Match case",L"F4 Whole word",L"F5 Regex"};
	static const wchar_t *compact[] = {L"F2 Aa",L"F4 Word",L"F5 .*"};
	int width = find_button_width(p);
	int cells = (width-pad)/gpu.cw;
	for (int i = 0; i < 3; ++i) {
		BOOL on = finder.options & (1u<<i);
		int button = p.x+pad+i*width;
		rounded_box(button+2,p.list,width-4,p.row,5,on ? RGB(8,68,109) : RGB(56,60,67));
		if (on && width > pad) draw_quad(button+pad/2,p.list+p.row-2,width-pad,2,RGB(118,216,232),0);
		const wchar_t *name = cells >= 13 ? labels[i] : compact[i];
		int offset = max(0,(width-(int)wcslen(name)*gpu.cw)/2);
		label(button+offset,p.list+4,name,cells,on ? RGB(118,216,232) : RGB(207,215,225),NULL);
	}
	int y = p.list+p.row+5, cells_left = p.cells;
	if (finder.message) {
		label(x,y,finder.message,p.cells,RGB(255,154,132),NULL);
		return;
	}
	if (query.length) {
		wchar_t count[32];
		int n = finder.counter ? swprintf_s(count,_countof(count),L"Counting...") :
			swprintf_s(count,_countof(count),L"%d %s",finder.matches,finder.matches == 1 ? L"match" : L"matches");
		label(x,y,count,p.cells,finder.matches || finder.counter ? RGB(118,216,232) : RGB(255,154,132),NULL);
		x += (n+3)*gpu.cw;
		cells_left -= n+3;
	}
	if (cells_left >= 13)
		label(x,y,cells_left >= 35 ? L"Enter to find   Up/Down for history" : L"Enter to find",
			cells_left,RGB(162,174,189),NULL);
}

static void paint_palette(void)
{
	Layout p = palette_layout();
	if (p.w < 4*pad+gpu.cw) return;
	UINT white = RGB(235,239,245), muted = RGB(162,174,189);
	int x = p.x+2*pad, y = p.y+pad;
	rounded_box(p.x-2,p.y+4,p.w+4,p.h+2,14,RGB(12,14,18));
	rounded_box(p.x,p.y,p.w,p.h,12,RGB(38,41,46));
	rounded_box(p.x+pad,y,p.w-2*pad,p.row+pad,7,RGB(38,148,220));
	rounded_box(p.x+pad+1,y+1,p.w-2*pad-2,p.row+pad-2,6,RGB(56,60,67));
	y += (p.row+pad-gpu.ch)/2;
	const wchar_t *hint = palette == symbol_palette ? L"Search symbols" :
		palette == search_palette ? L"Search file contents" :
		palette == find_palette ? L"Find in current file" :
		palette == line_palette ? L"Go to line" :
		palette == snippet_palette ? L"Search snippets" :
		palette == python_palette ? L"Search Python snippets" :
		palette == action_palette ? L"Search commands" :
		files.skipped ? L"Search files (partial index)" : L"Search files";
	scroll_query(p.cells);
	int start = position_at(&query, 0, query_left);
	int col = column_of(&query, query.cursor)-query_left;
	int anchor = column_of(&query, query.anchor)-query_left;
	int a = max(0, min(anchor,col)), b = min(p.cells, max(anchor,col));
	if (a < b) draw_quad(x+a*gpu.cw,y,(b-a)*gpu.cw,gpu.ch,RGB(8,68,109),0);
	label(x,y,query.length ? query.text+start : hint,p.cells,query.length ? white : muted,NULL);
	if (blink && GetFocus() == window) draw_quad(x+col*gpu.cw,y,caret_width-1,gpu.ch,white,0);
	RECT thumb = scroll_thumb(p);
	if (thumb.bottom > thumb.top) {
		int width = thumb.right-thumb.left;
		rounded_box(thumb.left,p.list,width,p.visible*p.row,width/2,RGB(56,60,67));
		rounded_box(thumb.left,thumb.top,width,thumb.bottom-thumb.top,width/2,RGB(149,164,183));
	}
	if (search_dialog()) { paint_search(p,x); return; }
	if (palette == find_palette) { paint_find(p,x); return; }
	if (palette == line_palette) {
		wchar_t range[64];
		swprintf_s(range, _countof(range), L"Enter a line number from 1 to %d", doc.count);
		UINT ink = *query.text && !requested_line() ? RGB(255,154,132) : muted;
		label(x,p.list+4,range,p.cells,ink,NULL);
		return;
	}
	if (!results) label(x,p.list+4,*query.text ? L"No matches" :
		palette == python_palette ? L"No Python snippets in .tkeditor" :
		palette == snippet_palette ? L"No snippets in .tkeditor" : L"No files",p.cells,muted,NULL);
	for (int row = 0; row < p.visible && row+first_result < results; ++row) {
		int i = first_result+row, index = matches[i].index;
		y = p.list+row*p.row;
		if (i == selected) rounded_box(p.x+pad,y,p.w-2*pad,p.row,4,RGB(8,68,109));
		const wchar_t *name = item_name(index);
		Highlight hits = {0};
		match_score(name, query.text, &hits);
		int length = (int)wcslen(name);
		int skip = length > p.cells ? length-p.cells+1 : 0;
		if (IS_LOW_SURROGATE(name[skip])) ++skip;
		if (skip) label(x,y+4,L"…",1,muted,NULL);
		label(x+(skip ? gpu.cw : 0),y+4,name+skip,p.cells,result_color(hits.span),hits.letters+skip);
		if (palette == action_palette || (palette == python_palette && choices[index]->shortcut)) {
			const wchar_t *shortcut = palette == action_palette ? actions[index].shortcut : choices[index]->shortcut;
			int n = (int)wcslen(shortcut);
			if (length+n+2 <= p.cells) label(x+(p.cells-n)*gpu.cw,y+4,shortcut,n,muted,NULL);
		}
	}
}
