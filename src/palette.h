#pragma once

typedef struct { int index, score; } Match;
static enum Palette { hidden, action_palette, file_palette, line_palette, snippet_palette, python_palette, search_palette, symbol_palette, find_palette, replace_palette, tab_palette } palette;
static const Snippet **choices;
static int choice_count;
static FileIndex files;
static Document query, replace_input;
static BOOL symbols_all;
static BOOL replacement_focus, replace_all_files;
static int replacement_left;

static BOOL find_dialog(void)
{
	return palette == find_palette || palette == replace_palette;
}

static Document *active_document(void);
static void edit(const wchar_t *s, int n, int operation);
static void queue_search(BOOL typing);
static void begin_replace(void);

static CaretMotion query_motion;
static BOOL reset_query_motion;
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
#include "find.h"
#include "search.h"
#include "replace.h"

static const wchar_t *item_name(int index)
{
	if (palette == tab_palette) return tab_label(index);
	if (palette == symbol_palette) return scan.names[index];
	if (snippet_picker(palette)) return choices[index]->name;
	return palette == file_palette ? files.names+files.entries[index].offset : actions[index].name;
}

static void refresh_search(void)
{
	if (palette == search_palette && results) remember_search();
	if (search_dialog()) queue_search(FALSE);
	if (replace_all_files) update_find_count();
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
	if (mode == tab_palette) return tab_count;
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
		if (line > (diff_active ? diff.max_number : doc.count)) return 0;
	}
	if (diff_active && line) {
		int removed = 0;
		for (int i = 0; i < diff.count; ++i) {
			if (diff.lines[i].number == line) return i+1;
			if (diff.lines[i].number == -line) removed = i+1;
		}
		return removed;
	}
	return line;
}

static void filter_palette(BOOL typing)
{
	int count = item_count(palette);
	results = selected = first_result = 0;
	if (find_dialog()) {
		update_find_count();
		finder.index = typing || !finder.count ? -1 : 0;
	}
	if (palette == search_palette) queue_search(typing);
	if (palette == tab_palette) {
		// Freeze visit order until Ctrl is released. The active slot sorts last.
		for (int i = 0; i < count; ++i)
			matches[results++] = (Match){i,i == active_tab ? 0 : (int)tabs[i].last_active};
		qsort(matches,results,sizeof(Match),compare_matches);
		assert(matches[results-1].index == active_tab);
		redraw();
		return;
	}
	for (int i = 0; i < count; ++i) {
		int score = match_score(item_name(i), query.text, NULL);
		if (palette == action_palette && score < 0)
			score = match_score(actions[i].internal,query.text,NULL);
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
	if (find_dialog()) {
		stop_find_count();
		finder.submit_pending = FALSE;
	}
	if (palette == replace_palette) {
		if (replace_all_files) cancel_search();
		finder.waiting = FALSE;
		free_ranges(&finder.draft);
		destroy_document(&replace_input);
		replacement_focus = replace_all_files = FALSE;
	}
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
	end_replace();
	close_palette();
	if (mode == file_palette && !report(build_index(&files, root, NULL, NULL))) return;
	int count = item_count(mode);
	if (count) matches = malloc(count*sizeof(Match));
	const wchar_t *initial = mode == search_palette ? last_query :
		mode == symbol_palette ? last_symbol_query : L"";
	if ((mode == find_palette || mode == replace_palette) && finder.count) initial = finder.terms[0];
	if ((count && !matches) || !init_document(&query, initial, (int)wcslen(initial))) {
		close_palette();
		report(ERROR_OUTOFMEMORY);
		return;
	}
	palette = mode;
	if (mode == replace_palette && !init_document(&replace_input,NULL,0)) {
		close_palette();
		report(ERROR_OUTOFMEMORY);
		return;
	}
	replacement_left = 0;
	query.cursor = query.length;
	query_left = 0;
	reset_query_motion = TRUE;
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
	int w = max(1,min((palette == action_palette ? 92 : 80)*gpu.cw,r.right-2*pad));
	int limit = max(1,min(12,(r.bottom-5*pad-row)/row));
	int context = 0, extra = 0;
	if (search_dialog() || palette == line_palette) {
		w = max(1,r.right-2*max(pad,r.right/20));
		int space = r.bottom-2*max(pad,r.bottom/20)-5*pad-2*row;
		// Keep an odd number of rows so the destination stays centered.
		context = max(1,space/(2*gpu.ch));
		if (!(context%2)) --context;
		limit = palette == line_palette ? 1 : max(1,(space-context*gpu.ch)/row);
		extra = pad+context*gpu.ch;
		if (search_dialog()) extra += row;
	}
	int visible = max(1,min(results,limit));
	if (find_dialog()) visible = limit = 2;
	if (palette == replace_palette) extra = row+2*pad;
	if (context) visible = limit;
	int full_height = 4*pad+row+limit*row+extra;
	int y = max(0,(r.bottom-full_height)/2);
	int h = full_height-(limit-visible)*row;
	if (palette == line_palette && !requested_line()) {
		h -= extra; // Keep the input fixed while the preview appears and disappears.
		context = 0;
	}
	return (Layout){(r.right-w)/2,y,w,h,row,y+3*pad+row+(search_dialog() ? row : 0)+(palette == replace_palette ? extra : 0),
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
	if (find_dialog()) {
		if (palette == replace_palette) begin_replace();
		else begin_find();
		return;
	}
	if (palette == line_palette) {
		int line = requested_line();
		if (!line) return;
		close_palette();
		if (diff_active) {
			diff.buffer.cursor = diff.buffer.anchor = diff.buffer.lines[line-1];
			diff_goal = -1;
			reveal_diff(TRUE);
			return;
		}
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
	if (palette == tab_palette) activate_tab(index);
	else if (palette == file_palette) change_document(open_existing, item_name(index));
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

static void focus_replacement(BOOL focus)
{
	replacement_focus = focus;
	reset_query_motion = TRUE;
	reset_blink();
}

static void toggle_replace_scope(void)
{
	if (replace_all_files) cancel_search();
	replace_all_files = !replace_all_files;
	update_find_count();
	redraw();
}

static BOOL palette_key(int key)
{
	if (palette == replace_palette) {
		if (key == VK_TAB) { focus_replacement(!replacement_focus); return TRUE; }
		if (key == VK_F6) { toggle_replace_scope(); return TRUE; }
	}
	if (find_dialog()) {
		switch (key) {
		case VK_F2: toggle_find(find_case); return TRUE;
		case VK_F4: toggle_find(find_word); return TRUE;
		case VK_F5: toggle_find(find_regex); return TRUE;
		case VK_UP: case VK_DOWN: if (!replacement_focus) cycle_find(key == VK_UP); return TRUE;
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

static int scroll_input(Document *d, int cells, int col)
{
	int *offset = d == &query ? &query_left : &replacement_left;
	*offset = max(col-cells+1,min(*offset,col));
	if (*offset) {
		int end = d->cursor == d->length ? col : column_of(d,d->length);
		*offset = min(*offset,max(0,end-cells+1));
	}
	return *offset;
}

static void rounded_box(int x, int y, int w, int h, int radius, UINT color)
{
	draw_rounded_rect(x,y,w,h,radius,color | 0xff000000u,0);
}

typedef struct {
	UINT panel, input, text, muted, option, thumb;
	UINT selection, border, accent, match, error, mask;
} DialogColors;

static DialogColors ui;

static void refresh_dialog_colors(void)
{
	if (foreground_color == default_ink && background_color == default_background) {
		ui = (DialogColors){
			.panel = RGB(38,41,46), .input = RGB(56,60,67), .text = RGB(235,239,245),
			.muted = RGB(162,174,189), .option = RGB(207,215,225), .thumb = RGB(149,164,183),
			.selection = RGB(8,68,109), .border = RGB(38,148,220), .accent = RGB(118,216,232),
			.match = RGB(87,193,255), .error = RGB(255,154,132)
		};
		return;
	}
	ui.panel = tint_background(foreground_color,7);
	ui.input = tint_background(foreground_color,13);
	ui.text = foreground_color;
	ui.muted = tint_background(foreground_color,72);
	ui.option = tint_background(foreground_color,90);
	ui.thumb = tint_background(foreground_color,55);
	ui.mask = glyph_mask(ui.panel);
	UINT blue = ui.mask ? RGB(0,93,163) : RGB(87,193,255);
	ui.selection = tint_background(blue,28);
	ui.border = tint_background(blue,78);
	ui.accent = tint_background(ui.mask ? RGB(0,78,100) : RGB(118,216,232),95);
	ui.match = tint_background(blue,95);
	ui.error = tint_background(ui.mask ? RGB(158,35,25) : RGB(255,154,132),95);
}

static void draw_label(UINT mask, int x, int y, const wchar_t *s, int cells, UINT color, const BYTE *hits)
{
	for (int i = 0; s[i] && cells > 0; ++i, --cells, x += gpu.cw) {
		UINT key = s[i], ink = hits && hits[i] ? ui.match : color;
		if (IS_HIGH_SURROGATE(key) && IS_LOW_SURROGATE(s[i+1])) key |= (UINT)s[++i] << 16;
		if (key != ' ') draw_quad(x,y,gpu.cw,gpu.ch,ink,key | mask);
	}
}

static void label(int x, int y, const wchar_t *s, int cells, UINT color, const BYTE *hits)
{
	draw_label(ui.mask,x,y,s,cells,color,hits);
}

static void label_tail(int x, int y, const wchar_t *s, int cells, UINT color, const BYTE *hits)
{
	if (cells <= 0) return;
	int length = (int)wcslen(s);
	if (length > cells) {
		int skip = length-cells+1;
		label(x,y,L"…",1,ui.muted,NULL);
		if (IS_LOW_SURROGATE(s[skip])) ++skip;
		label(x+gpu.cw,y,s+skip,cells-1,color,hits ? hits+skip : NULL);
	} else label(x,y,s,cells,color,hits);
}

static UINT result_color(int span)
{
	BOOL gaps = span > query.length && !(palette == search_palette && regex_mode);
	return gaps ? ui.muted : ui.text;
}

static void paint_preview(Layout p, int x, Document *d, SearchHit hit)
{
	UINT muted = ui.muted, accent = ui.accent;
	int cw = gpu.cw, ch = gpu.ch;
	int y = p.list+p.visible*p.row+pad;
	rounded_box(p.x+pad,y,p.w-2*pad,p.context*ch,4,background_color);
	int pos = hit_position(d,hit);
	if (pos < 0) { label(x,y,L"Preview unavailable",p.cells,muted,NULL); return; }
	int gutter = line_number_cells(d == &diff.buffer ? diff.max_number : d->count);
	int width = p.cells-gutter;
	if (width < 1) return;
	int column = column_in_row(d,hit.row,pos);
	int scroll = max(0,column-width/3);
	for (int i = 0; i < p.context; ++i) {
		int row = hit.row+i-p.context/2;
		if (row < 0 || row >= d->count) continue;
		int line_y = y+i*ch;
		if (row == hit.row) draw_quad(p.x+pad,line_y,p.w-2*pad,ch,tint_background(RGB(94,142,188),20),0);
		if (gutter) {
			wchar_t number[16];
			int n = d == &diff.buffer ? abs(diff.lines[row].number) : row+1;
			swprintf_s(number,_countof(number),L"%*d",gutter-1,n);
			label(x,line_y,number,gutter,row == hit.row ? accent : muted,NULL);
		}
		int origin = x+gutter*cw;
		paint_line(d,row,origin,line_y,scroll,width-1,pos,pos+hit.length,no_braces,NULL);
		if (row == hit.row && !hit.length)
			draw_quad(origin+(column-scroll)*cw,line_y,2,ch,accent,0);
	}
}

static void paint_search(Layout p, int x)
{
	UINT muted = ui.muted, accent = ui.accent;
	int cw = gpu.cw;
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
		if (i == selected) rounded_box(p.x+pad,y,p.w-2*pad,p.row,4,ui.selection);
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
		label_tail(start,y+4,name,cells,symbols ? muted : result_color(hit.length),NULL);
		label(x+max(0,p.cells-n)*cw,y+4,location,p.cells,i == selected ? accent : muted,NULL);
	}
	paint_preview(p,x,preview,result_hit(selected));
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
	return (p.w-2*pad)/(palette == replace_palette ? 4 : 3);
}

static void paint_find(Layout p, int x)
{
	static const wchar_t *labels[] = {L"F2 Match case",L"F4 Whole word",L"F5 Regex"};
	static const wchar_t *compact[] = {L"F2 Aa",L"F4 Word",L"F5 .*"};
	int width = find_button_width(p);
	int cells = (width-pad)/gpu.cw;
	for (int i = 0; i < (palette == replace_palette ? 4 : 3); ++i) {
		BOOL on = i == 3 ? replace_all_files : (finder.options & (1u<<i)) != 0;
		int button = p.x+pad+i*width;
		rounded_box(button+2,p.list,width-4,p.row,5,on ? ui.selection : ui.input);
		if (on && width > pad) draw_quad(button+pad/2,p.list+p.row-2,width-pad,2,ui.accent,0);
		const wchar_t *name = i == 3 ? (on ? L"F6 All files" : cells >= 12 ? L"F6 This file" : L"F6 File") :
			cells >= 13 ? labels[i] : compact[i];
		int offset = max(0,(width-(int)wcslen(name)*gpu.cw)/2);
		label(button+offset,p.list+4,name,cells,on ? ui.accent : ui.option,NULL);
	}
	int y = p.list+p.row+5, cells_left = p.cells;
	if (finder.message) {
		label(x,y,finder.message,p.cells,ui.error,NULL);
		return;
	}
	if (query.length) {
		wchar_t count[32];
		int n = finder.counter || finder.waiting ? swprintf_s(count,_countof(count),L"Counting...") :
			swprintf_s(count,_countof(count),L"%d %s",finder.matches,finder.matches == 1 ? L"match" : L"matches");
		label(x,y,count,p.cells,finder.matches || finder.counter || finder.waiting ? ui.accent : ui.error,NULL);
		x += (n+3)*gpu.cw;
		cells_left -= n+3;
	}
	if (palette == replace_palette)
		label(x,y,L"Tab switches fields   Enter starts review",cells_left,ui.muted,NULL);
	else if (cells_left >= 13)
		label(x,y,cells_left >= 35 ? L"Enter to find   Up/Down for history" : L"Enter to find",
			cells_left,ui.muted,NULL);
}

static void paint_input(Layout p, Document *d, const wchar_t *hint, int y, double now, BOOL *moving)
{
	BOOL active = d == active_document();
	int x = p.x+2*pad;
	rounded_box(p.x+pad,y,p.w-2*pad,p.row+pad,7,active ? ui.border : ui.thumb);
	rounded_box(p.x+pad+1,y+1,p.w-2*pad-2,p.row+pad-2,6,ui.input);
	y += (p.row+pad-gpu.ch)/2;
	int cursor = column_of(d,d->cursor);
	int offset = scroll_input(d,p.cells,cursor);
	int start = position_at(d, 0, offset);
	int col = cursor-offset;
	int anchor = d->anchor == d->cursor ? col : column_of(d,d->anchor)-offset;
	int a = max(0, min(anchor,col)), b = min(p.cells, max(anchor,col));
	if (a < b) draw_quad(x+a*gpu.cw,y,(b-a)*gpu.cw,gpu.ch,ui.selection,0);
	label(x,y,d->length ? d->text+start : hint,p.cells,d->length ? ui.text : ui.muted,NULL);
	if (!active) return;
	paint_cursor(&query_motion,cursor,0,x,y,offset,p.cells-1,now,
		reset_query_motion || !cursor_smoothness,GetFocus() == window,moving);
	reset_query_motion = FALSE;
}

static void paint_palette(double now, BOOL *moving)
{
	Layout p = palette_layout();
	if (p.w < 4*pad+gpu.cw) return;
	UINT text_color = ui.text, muted = ui.muted;
	int x = p.x+2*pad, y = p.y+pad;
	draw_rounded_rect(p.x,p.y+4,p.w,p.h,12,0x64000000u,10);
	rounded_box(p.x,p.y,p.w,p.h,12,ui.panel);
	const wchar_t *hint = palette == symbol_palette ? L"Search symbols" :
		palette == search_palette ? L"Search file contents" :
		palette == replace_palette ? L"Find" :
		palette == find_palette ? L"Find in current file" :
		palette == line_palette ? L"Go to line" :
		palette == snippet_palette ? L"Search snippets" :
		palette == python_palette ? L"Search Python snippets" :
		palette == action_palette ? L"Search commands" :
		files.skipped ? L"Search files (partial index)" : L"Search files";
	if (palette == tab_palette) label(x,y+4,L"Switch tab",p.cells,ui.accent,NULL);
	else paint_input(p,&query,hint,y,now,moving);
	if (palette == replace_palette)
		paint_input(p,&replace_input,L"Replace with",y+p.row+2*pad,now,moving);
	RECT thumb = scroll_thumb(p);
	if (thumb.bottom > thumb.top) {
		int width = thumb.right-thumb.left;
		rounded_box(thumb.left,p.list,width,p.visible*p.row,width/2,ui.input);
		rounded_box(thumb.left,thumb.top,width,thumb.bottom-thumb.top,width/2,ui.thumb);
	}
	if (search_dialog()) { paint_search(p,x); return; }
	if (find_dialog()) { paint_find(p,x); return; }
	if (palette == line_palette) {
		wchar_t range[64];
		if (diff_active) wcscpy_s(range,_countof(range),L"Enter a changed line number");
		else swprintf_s(range, _countof(range), L"Enter a line number from 1 to %d", doc.count);
		int line = requested_line();
		UINT ink = *query.text && !line ? ui.error : muted;
		label(x,p.list+4,range,p.cells,ink,NULL);
		if (line) paint_preview(p,x,panel_document(),(SearchHit){.row = line-1});
		return;
	}
	if (!results) label(x,p.list+4,*query.text ? L"No matches" :
		palette == python_palette ? L"No Python snippets in .tkeditor" :
		palette == snippet_palette ? L"No snippets in .tkeditor" : L"No files",p.cells,muted,NULL);
	for (int row = 0; row < p.visible && row+first_result < results; ++row) {
		int i = first_result+row, index = matches[i].index;
		y = p.list+row*p.row;
		if (i == selected) rounded_box(p.x+pad,y,p.w-2*pad,p.row,4,ui.selection);
		const wchar_t *name = item_name(index);
		if (palette == tab_palette) {
			label_tail(x,y+4,name,p.cells,text_color,NULL);
			const wchar_t *full = tab_path(index);
			int column = (int)wcslen(name)+2;
			if (*full && name != full && column < p.cells) {
				wchar_t folder[MAX_PATH];
				wcsncpy_s(folder,MAX_PATH,full,name-full-1);
				label_tail(x+column*gpu.cw,y+4,folder,p.cells-column,muted,NULL);
			}
			continue;
		}
		Highlight hits = {0};
		int score = match_score(name,query.text,&hits);
		if (palette == action_palette) {
			const wchar_t *internal = actions[index].internal;
			const wchar_t *shortcut = shortcuts[actions[index].id];
			int n = (int)wcslen(shortcut);
			if (n+6 > p.cells) n = 0;
			int space = p.cells-(n ? n+2 : 0);
			int column = min(34,space-(int)wcslen(internal));
			if (column < (int)wcslen(name)+2) column = 0;
			if (column) label(x,y+4,name,column,result_color(hits.span),hits.letters);
			if (score < 0) match_score(internal,query.text,&hits);
			label(x+column*gpu.cw,y+4,internal,space-column,column ? muted : text_color,
				score < 0 ? hits.letters : NULL);
			if (n && space > 0) label(x+(p.cells-n)*gpu.cw,y+4,shortcut,n,muted,NULL);
			continue;
		}
		label_tail(x,y+4,name,p.cells,result_color(hits.span),hits.letters);
		if (palette == python_palette && choices[index]->shortcut) {
			int length = (int)wcslen(name);
			const wchar_t *shortcut = choices[index]->shortcut;
			int n = (int)wcslen(shortcut);
			if (length+n+2 <= p.cells) label(x+(p.cells-n)*gpu.cw,y+4,shortcut,n,muted,NULL);
		}
	}
}
