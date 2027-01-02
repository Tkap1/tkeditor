#include "render.h"
#include "files.h"
#include "index.h"
#include "recent.h"
#include "settings.h"
#include "child.h"
#include <windowsx.h>
#include <commdlg.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")

static HWND window;
static Document doc;
static UINT document_id;
static BOOL diff_mode, diff_active;
static int diff_top, diff_left, diff_goal = -1;
enum { diff_finished = WM_APP+4 };

typedef struct {
	int row, number, hunk, begin, end;
} DiffLine;

typedef struct {
	Document buffer;
	DiffLine *lines;
	int count, max_number;
} Diff;

static Diff diff;
static void reveal_diff(BOOL center);
static void focus_diff(BOOL active);

static Document *panel_document(void)
{
	return diff_active ? &diff.buffer : &doc;
}

static wchar_t path[MAX_PATH];
static FileVersion disk_version;
static wchar_t root[MAX_PATH];
static wchar_t session_file[MAX_PATH];
static int top, left, rows, client_width, goal = -1;
static double scroll_offset, cursor_smoothness, scroll_smoothness;
#define DEFAULT_TRAIL_DURATION 0.2
static double cursor_trail_duration = DEFAULT_TRAIL_DURATION;
static int first_slot, last_slot;
static BOOL blink, needs_redraw, animating, frame_ready, resizing;
enum { pad = 10, caret_width = 4 };

static BOOL report(DWORD error);
static void command(int id);
static void refresh_snippets(void);
static void refresh_search(void);
enum DocumentMode { new_buffer, open_existing, restore_tab };
static void change_document(enum DocumentMode mode, const wchar_t *file);
static void activate_tab(int index);

static void redraw(void)
{
	needs_redraw = TRUE;
}

static void settings_warning(int i, wchar_t *warning, size_t capacity)
{
	const Settings *s = &settings[i];
	int line = s->error_line;
	const wchar_t *scope = i ? L"local" : L"global";
	if (s->inherited_count) swprintf_s(warning,capacity,L"%s .tkeditor line %d. %s",
		scope,line,s->inherited[0].message);
	else if (s->conflicts) swprintf_s(warning,capacity,L"%s .tkeditor shortcut conflict on lines %d and %d",
		scope,line,s->conflicts[line-1]);
	else if (line > 0) swprintf_s(warning,capacity,L"%s .tkeditor error on line %d",scope,line);
	else swprintf_s(warning,capacity,L"Cannot read %s .tkeditor",scope);
}

static void title(void)
{
	wchar_t caption[2*MAX_PATH+320], warning[272] = {0}, size[16] = {0};
	wchar_t cwd[MAX_PATH];
	const wchar_t *directory = root;
	if (!*root) {
		DWORD length = GetCurrentDirectoryW(MAX_PATH,cwd);
		if (length && length < MAX_PATH) directory = cwd;
	}
	if (gpu.font_size != default_font_size)
		swprintf_s(size,_countof(size),L" [%d pt]",gpu.font_size);
	int layer = settings[1].inherited_count || !settings[0].error_line;
	if (settings[layer].error_line) settings_warning(layer,warning,_countof(warning));
	swprintf_s(caption, _countof(caption), L"%s%s \u2014 tkeditor%s%s%s%s%s%s%s",
		doc.saved == doc.revision ? L"" : L"*", *path ? path : L"Untitled", size, diff_mode ? L" [Git diff]" : L"",
		*directory ? L" \u2014 " : L"",directory,
		*warning ? L" [" : L"",warning,*warning ? L"]" : L"");
	SetWindowTextW(window, caption);
}

static void reset_blink(void)
{
	blink = TRUE;
	UINT interval = GetCaretBlinkTime();
	if (interval && interval != INFINITE) SetTimer(window, 1, interval, NULL);
	redraw();
}

static int line_number_cells(int count)
{
	if (!show_line_numbers) return 0;
	int cells = 3; // Two digits and a gap.
	for (; count >= 100; count /= 10) ++cells;
	return cells;
}

static int text_origin(void)
{
	int cells = line_number_cells(doc.count);
	return cells ? 4*pad + (cells-1)*gpu.cw : 3*pad;
}

static int visible_columns(void)
{
	int width = diff.count ? client_width/2 : client_width;
	return max(1, (width-text_origin()-pad)/gpu.cw);
}

static int pinned_header(int row, int first);

static void reveal_row(int row)
{
	top = max(row-last_slot, min(row-first_slot, top));
	if (row == top && pinned_header(row,top) >= 0) --top;
}

static void update_scroll_limits(void)
{
	// Both limits converge on the same row even with an even number of rows.
	int middle = rows/2;
	first_slot = (int)(middle*scroll_offset + 0.5);
	last_slot = rows-1 - (int)((rows-1-middle)*scroll_offset + 0.5);
	top = max(-first_slot, top);
	if (scroll_offset) reveal_row(row_of(&doc,doc.cursor));
}

static UINT selection_color = RGB(45,76,114);
static UINT occurrence_color = RGB(64,67,73);

// Keep line and selection highlights relative to the document background.
static UINT tint_background(UINT tint, int percent)
{
	int base = 100-percent;
	return RGB((GetRValue(background_color)*base + GetRValue(tint)*percent)/100,
		(GetGValue(background_color)*base + GetGValue(tint)*percent)/100,
		(GetBValue(background_color)*base + GetBValue(tint)*percent)/100);
}

static int brightness(UINT color)
{
	return 299*GetRValue(color) + 587*GetGValue(color) +
		114*GetBValue(color);
}

static UINT glyph_mask(UINT color)
{
	return brightness(color) >= 128000 ? light_background_mask : 0;
}

static void refresh_selection_colors(void)
{
	int bg = brightness(background_color), fg = brightness(foreground_color);
	UINT tint = foreground_color;
	if (abs(fg-bg) < 120000) tint = fg+bg < 255000 ? 0xffffff : 0;
	occurrence_color = tint_background(tint,22);
	selection_color = tint_background(RGB(71,130,200),50);
	if (abs(brightness(selection_color)-bg) < 30000 ||
		(abs((int)GetRValue(selection_color)-GetRValue(occurrence_color)) < 30 &&
		 abs((int)GetGValue(selection_color)-GetGValue(occurrence_color)) < 30 &&
		 abs((int)GetBValue(selection_color)-GetBValue(occurrence_color)) < 30))
		selection_color = tint_background(tint,42);
}

static void refresh_dialog_colors(void);

static void check_settings(void)
{
	Settings next[2] = {0};
	BOOL changed[2];
	for (int i = 0; i < 2; ++i) changed[i] = read_settings(i,&next[i]);
	if (!changed[0] && !changed[1]) return;
	// Retry a rejected pair together. Either side may have released the key.
	if (settings[0].inherited_count || settings[1].inherited_count) {
		for (int i = 0; i < 2; ++i) {
			if (changed[i] || !settings[i].error_line) continue;
			settings_files[i].dirty = TRUE;
			changed[i] = read_settings(i,&next[i]);
		}
	}
	BOOL global = changed[0] && !next[0].error_line;
	BOOL local = changed[1] && !next[1].error_line;
	if (global || local) {
		Settings *candidate = &next[local ? 1 : 0];
		candidate->error_line = inherited_conflicts(global ? &next[0] : &settings[0],
			local ? &next[1] : &settings[1],candidate);
		// At startup keep the valid global file. During a reload, never install
		// a global map that collides with the retained local settings.
		if (global && local && candidate->error_line && inherited_conflicts(&next[0],&settings[1],NULL))
			next[0].error_line = candidate->inherited_count ? candidate->inherited[0].line[0] : -1;
	}
	BOOL applied = FALSE;
	for (int i = 0; i < 2; ++i) {
		if (!changed[i]) continue;
		apply_settings(&settings[i],&next[i]);
		if (!settings[i].error_line) applied = TRUE;
	}
	if (!applied) {
		title();
		redraw();
		return;
	}
	refresh_bindings();
	refresh_snippets();
	const ColorSettings *g = &settings[0].colors, *l = &settings[1].colors;
	foreground_color = color_setting(g->foreground,l->foreground,default_ink);
	background_color = color_setting(g->background,l->background,default_background);
	cursor_color = color_setting(g->cursor,l->cursor,default_cursor);
	extend_comments = enabled_setting(settings[0].extend_comments,settings[1].extend_comments);
	BOOL numbers = enabled_setting(settings[0].show_line_numbers,settings[1].show_line_numbers);
	show_function_header = enabled_setting(settings[0].show_function_header,settings[1].show_function_header);
	closing_brace_min_lines = (int)number_setting(settings[0].closing_brace_min_lines,settings[1].closing_brace_min_lines,0);
	refresh_selection_colors();
	refresh_dialog_colors();
	double offset = number_setting(settings[0].scroll_offset,settings[1].scroll_offset,0);
	cursor_smoothness = number_setting(settings[0].cursor_smoothness,settings[1].cursor_smoothness,0);
	cursor_trail_duration = number_setting(settings[0].cursor_trail_duration,settings[1].cursor_trail_duration,
		DEFAULT_TRAIL_DURATION);
	scroll_smoothness = number_setting(settings[0].scroll_smoothness,settings[1].scroll_smoothness,0);
	if (offset != scroll_offset) {
		scroll_offset = offset;
		update_scroll_limits();
	}
	int width = settings[1].indentation_display_size;
	if (!width) width = settings[0].indentation_display_size;
	if (!width) width = default_tab_width;
	if (width != tab_width || numbers != show_line_numbers) {
		show_line_numbers = numbers;
		tab_width = width;
		goal = -1;
		int col = column_of(&doc, doc.cursor);
		left = max(0, col-visible_columns()+1);
	}
	refresh_search();
	title();
	redraw();
}

static void startup_settings(void)
{
	refresh_dialog_colors(); // Also cover missing or invalid settings at startup.
	check_settings();
	wchar_t message[1280] = {0};
	for (int i = 0; i < 2; ++i) {
		if (!settings[i].conflicts && !settings[i].inherited_count) continue;
		wchar_t warning[272];
		settings_warning(i,warning,_countof(warning));
		size_t used = wcslen(message);
		swprintf_s(message+used,_countof(message)-used,L"Skipped %s\n%s\n\n",settings_files[i].file,warning);
	}
	if (*message) {
		wcscat_s(message,_countof(message),L"Fix the conflicting shortcuts and save to reload settings.");
		MessageBoxW(window,message,L"tkeditor - Shortcut conflict",MB_ICONWARNING);
	}
}

static void reveal(void)
{
	int row = row_of(&doc,doc.cursor);
	int col = column_in_row(&doc,row,doc.cursor);
	int columns = visible_columns();
	reveal_row(row);
	left = max(col-columns+1, min(col, left));
	reset_blink();
}

#include "snippets.h"
#include "cursors.h"

typedef struct VisitFile {
	struct VisitFile *next;
	wchar_t name[MAX_PATH];
} VisitFile;
static VisitFile *visit_file, *visit_files;

// The active buffer lives in the editor globals. Only inactive slots own data.
typedef struct {
	Document buffer;
	FileVersion version;
	wchar_t name[MAX_PATH];
	int row, column, goal, count, primary, untitled;
	Caret *carets;
	SnippetState snippet;
	VisitFile *visit;
	UINT last_active;
} Tab;
static Tab *tabs;
static int tab_count = 1, active_tab, first_tab;
static int untitled = 1, next_untitled = 2;

static const wchar_t *tab_path(int i)
{
	return i == active_tab ? path : tabs[i].name;
}

static const wchar_t *tab_label(int i)
{
	const wchar_t *name = tab_path(i);
	if (*name) {
		const wchar_t *slash = wcsrchr(name,L'\\');
		return slash ? slash+1 : name;
	}
	static wchar_t blank[32];
	swprintf_s(blank,_countof(blank),L"Untitled-%d",i == active_tab ? untitled : tabs[i].untitled);
	return blank;
}

static Document *tab_document(int i)
{
	return i == active_tab ? &doc : &tabs[i].buffer;
}

static BOOL tab_dirty(int i)
{
	Document *d = tab_document(i);
	return d->saved != d->revision;
}

static int find_tab(const wchar_t *name)
{
	for (int i = 0; i < tab_count; ++i)
		if (!_wcsicmp(name,tab_path(i))) return i;
	return -1;
}

static void center_selection(int start, int end)
{
	focus_diff(FALSE);
	single_cursor();
	end_snippet();
	doc.anchor = start;
	doc.cursor = end;
	goal = -1;
	top = max(0,row_of(&doc,start)-rows/2);
	reveal();
}

#include "hints.h"
static void draw_label(UINT mask, int x, int y, const wchar_t *s, int cells, UINT color, const BYTE *hits);
static int word_class(const Document *d, int pos);
typedef struct { int at, match; } BracePair;
static const BracePair no_braces = {-1,-1};

static UINT diff_ink(int number)
{
	if (glyph_mask(background_color)) return number < 0 ? RGB(154,22,32) : RGB(0,104,48);
	return number < 0 ? RGB(255,144,148) : RGB(119,232,159);
}

static void draw_number(int n, int right, int y, UINT ink)
{
	for (; n; n /= 10) {
		right -= gpu.cw;
		draw_quad(right,y,gpu.cw,gpu.ch,ink,('0'+n%10) | glyph_mask(background_color));
	}
}

static void draw_hyphens(int x, int right, int y, UINT color)
{
	UINT key = '-' | glyph_mask(background_color);
	for (; x < right; x += gpu.cw)
		draw_quad(x,y,gpu.cw,gpu.ch,color,key);
}

static int paint_line(Document *d, int row, int origin, int y, int scroll, int columns, int a, int b,
	BracePair pair, SelectionMatches *occurrences)
{
	int cw = gpu.cw, ch = gpu.ch;
	int end = line_end(d,row), col = 0;
	int begin = d->lines[row], p = begin, first = -1;
	int hint = d == &doc ? hint_index(begin) : hints.count;
	UINT mask = glyph_mask(background_color);
	const UINT *colors = NULL;
	UINT extension = CLR_INVALID;
	const DiffLine *change = d == &diff.buffer ? diff.lines+row : NULL;
	UINT base = change ? diff_ink(change->number) : foreground_color;
	for (; p <= end && col <= scroll+columns; p = following(d, p)) {
		while (hint < hints.count && hints.items[hint].pos == p) {
			ArgumentHint *h = &hints.items[hint++];
			if (col >= scroll) {
				draw_label(mask,origin+(col-scroll)*cw,y,h->label,scroll+columns-col+1,RGB(107,180,167),NULL);
				col += h->width;
			}
		}
		if (p == end || col > scroll+columns) break;
		wchar_t c = d->text[p];
		int next = next_column(col, c);
		if (next > scroll) {
			int x = origin + (max(col,scroll)-scroll)*cw;
			BOOL selected_cell = p >= a && p < b;
			BOOL match = !selected_cell && occurrences && matching_cell(occurrences,p);
			BOOL changed = change && p-begin >= change->begin && p-begin < change->end;
			if (selected_cell || match || changed)
				draw_quad(x,y,(min(next,scroll+columns+1)-max(col,scroll))*cw,ch,
					selected_cell ? selection_color : match ? occurrence_color : tint_background(base,38),0);
			if (c != ' ' && c != '\t') {
				if (!change && first < 0) {
					first = p;
					colors = highlight_line(d,row,first-begin,columns+1,&extension);
				}
				UINT cell_mask = match ? glyph_mask(occurrence_color) : mask;
				UINT key = c | cell_mask;
				if (IS_HIGH_SURROGATE(c)) key |= (UINT)d->text[p+1] << 16;
				UINT ink = colors ? colors[p-first] : base;
				if (match) {
					if (abs(brightness(ink)-brightness(occurrence_color)) < 60000)
						ink = cell_mask ? 0 : 0xffffff;
				} else if (p == pair.at || p == pair.match) {
					ink = mask ? RGB(119,59,0) : RGB(255,215,120);
					draw_quad(x,y,cw,ch,tint_background(ink,24),0);
				}
				draw_quad(x, y, cw, ch, ink, key);
			}
		}
		col = next;
	}
	if (!change && extend_comments && p == end && end > begin) {
		// The comment itself may be entirely left of the viewport.
		if (first < 0 && scroll) highlight_line(d,row,end-begin,0,&extension);
		if (extension != CLR_INVALID) {
			int last = d == &doc ? gpu.width : origin+(columns+1)*cw;
			draw_hyphens(origin+max(0,col-scroll+1)*cw,last,y,extension);
		}
	}
	if (p == end && col >= scroll && end < d->length) {
		BOOL selected_cell = end >= a && end < b;
		if (selected_cell || (occurrences && matching_cell(occurrences,end)))
			draw_quad(origin+(col-scroll)*cw,y,cw,ch,selected_cell ? selection_color : occurrence_color,0);
	}
	return p;
}

typedef struct { double from, target, start; } Motion;
typedef struct { double x, row, time; } TrailPoint;
typedef struct {
	Motion x, y;
	int pos, column, row, trail_count;
	TrailPoint trail[10]; // Include the fading tail and the final arrival sample.
} CaretMotion;

static void paint_cursor_point(double column, double y, int origin, int columns, BOOL moving)
{
	if ((blink || moving) && column >= 0 && column <= columns && y > -gpu.ch && y < gpu.height)
		draw_smooth_rect(origin+column*gpu.cw,y,caret_width,gpu.ch,cursor_color,255);
}

static void paint_cursor(CaretMotion *m, int column, int row, int origin, double baseline,
	int offset, int columns, double now, BOOL reset, BOOL visible, BOOL *moving);

#include "palette.h"

static int motion_count;

static void draw_caret(int row, int pos, int origin, int y, int columns)
{
	if (diff_active) {
		int col = display_column(row,pos)-left;
		if (col >= 0 && col <= columns) draw_quad(origin+col*gpu.cw,y,2,gpu.ch,ui.muted,0);
		return;
	}
	if (motion_count || palette || !blink || GetFocus() != window) return;
	int x = display_column(row,pos)-left;
	paint_cursor_point(x,y,origin,columns,FALSE);
}

static int paint_carets(int i, int row, int end, int origin, int y, int columns)
{
	int begin = doc.lines[row];
	while (i < caret_count) {
		Caret c = carets[i];
		int a = min(c.anchor,c.pos), b = max(c.anchor,c.pos);
		if (a > end) break;
		if (a < b && b > begin) {
			int lo = display_column(row,max(a,begin))-left;
			int hi = display_column(row,min(b,end))+(b > end)-left;
			lo = max(0,lo);
			hi = min(columns+1,hi);
			if (hi > lo) draw_quad(origin+lo*gpu.cw,y,(hi-lo)*gpu.cw,gpu.ch,selection_color,0);
		}
		if (c.pos >= begin && c.pos <= end) draw_caret(row,c.pos,origin,y,columns);
		if (b > end) break;
		++i;
	}
	return i;
}

static int tab_height(void) { return gpu.ch+14; }

static CaretMotion *cursor_motion;
static Motion scroll_motion;

static double interpolate(Motion *m, int target, double now, double seconds, BOOL reset, BOOL *moving)
{
	if (reset || !seconds) *m = (Motion){target,target,now};
	double value = m->target;
	double elapsed = now-m->start;
	if (m->from != m->target && elapsed < seconds)
		value = m->from + (m->target-m->from)*(elapsed/seconds);
	if (target != m->target) *m = (Motion){value,target,now};
	if (value != target) *moving = TRUE;
	else m->from = target;
	return value;
}

static double frame_time(void)
{
	LARGE_INTEGER frequency, now;
	QueryPerformanceFrequency(&frequency);
	QueryPerformanceCounter(&now);
	return (double)now.QuadPart/frequency.QuadPart;
}

static BOOL prepare_cursor_motion(void)
{
	int count = cursor_smoothness && !hints.count ? max(1,caret_count) : 0;
	if (count == motion_count) return FALSE;
	if (!count) {
		free(cursor_motion);
		cursor_motion = NULL;
	} else {
		CaretMotion *next = realloc(cursor_motion,count*sizeof(*next));
		if (!next) { motion_count = 0; return FALSE; }
		cursor_motion = next;
	}
	motion_count = count;
	return TRUE;
}

// Two passes of Chaikin corner cutting round turns while keeping both ends fixed.
static void draw_trail(TrailSection *points, int count, int capacity)
{
	assert(count >= 2 && count <= capacity/4);
	for (int pass = 0; count > 2 && pass < 2; ++pass) {
		points[2*count-1] = points[count-1];
		for (int i = count-1; i > 0; --i) {
			TrailSection a = points[i-1], b = points[i];
			for (int j = 0; j < 2; ++j) {
				double t = j ? 0.75 : 0.25;
				points[2*i-1+j] = (TrailSection){a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,
					0,0,a.fade+(b.fade-a.fade)*t};
			}
		}
		count *= 2;
	}
	for (int i = 0; i < count; ++i) {
		TrailSection a = points[max(0,i-1)], b = points[min(count-1,i+1)];
		double dx = b.x-a.x, dy = b.y-a.y;
		double length = sqrt(dx*dx+dy*dy);
		if (length < 0.0001) {
			// A reversal can put the neighboring points at the same position.
			dx = 1; dy = 0; length = 1;
		}
		double radius = 2.5+(gpu.ch*(i ? 0.42 : 0.5)-2.5)*fabs(dx)/length;
		points[i].nx = -dy*radius/length;
		points[i].ny = dx*radius/length;
	}
	// Extend the tip to the leading edge of the caret. Use the original
	// tangent so this doesn't change the normals at nearby bends.
	double dx = points[1].x-points[0].x, dy = points[1].y-points[0].y;
	double length = sqrt(dx*dx+dy*dy);
	if (length > 0) points[0].y -= gpu.ch*0.5*dy/length;
	for (int i = 1; i < count; ++i) {
		TrailSection a = points[i-1], b = points[i];
		if (max(a.y,b.y) < -gpu.ch || min(a.y,b.y) > gpu.height+gpu.ch) continue;
		draw_strip(a,b,i == 1,i == count-1,1.6,cursor_color == default_cursor ? RGB(45,180,255) : cursor_color,0.25);
		draw_strip(a,b,i == 1,i == count-1,1,cursor_color == default_cursor ? RGB(90,222,255) : cursor_color,0.85);
	}
}

static void paint_cursor_trail(CaretMotion *m, TrailPoint head, double now, double baseline,
	int origin, int offset, int columns)
{
	const double lifetime = cursor_trail_duration;
	assert(lifetime > 0);
	double fade = 1-(now-head.time)/lifetime;
	TrailSection points[4*(_countof(m->trail)+1)];
	// Keep samples in document columns. Clip their projected positions to the text area.
	head.x = max(0,min(columns,head.x-offset));
	points[0] = (TrailSection){origin+head.x*gpu.cw+caret_width*0.5,baseline+(head.row+0.5)*gpu.ch,0,0,fade};
	int count = 1;
	for (int i = 0; i < m->trail_count; ++i) {
		if (fade <= 0) { m->trail_count = i; break; }
		TrailPoint tail = m->trail[i];
		tail.x = max(0,min(columns,tail.x-offset));
		double next = 1-(now-tail.time)/lifetime;
		double dx = (tail.x-head.x)*gpu.cw, dy = (tail.row-head.row)*gpu.ch;
		if (next < 0) {
			double fraction = fade/(fade-next);
			dx *= fraction;
			dy *= fraction;
			m->trail_count = i+1;
			next = 0;
		}
		TrailSection prev = points[count-1];
		if (dx || dy) points[count++] = (TrailSection){prev.x+dx,prev.y+dy,0,0,next};
		head = tail;
		fade = next;
	}
	if (count > 1) draw_trail(points,count,_countof(points));
}

static void paint_cursor(CaretMotion *m, int column, int row, int origin, double baseline,
	int offset, int columns, double now, BOOL reset, BOOL visible, BOOL *moving)
{
	BOOL traveling = FALSE;
	double x = interpolate(&m->x,column,now,cursor_smoothness,reset,&traveling);
	double line = interpolate(&m->y,row,now,cursor_smoothness,reset,&traveling);
	if (traveling) *moving = TRUE;
	if (reset || !visible || !cursor_trail_duration) m->trail_count = 0;
	if (!visible) return;
	// Keep the final point's timestamp fixed so the entire trail fades at rest.
	TrailPoint head = {x,line,now};
	BOOL arrived = !traveling && m->trail_count && (m->trail[0].x != x || m->trail[0].row != line);
	// Reserve one sample for the fading tail and one for arrival.
	double interval = cursor_trail_duration/(_countof(m->trail)-2);
	if (arrived || (traveling && cursor_trail_duration && (!m->trail_count || now-m->trail[0].time >= interval))) {
		if (m->trail_count == (int)_countof(m->trail)) --m->trail_count;
		memmove(m->trail+1,m->trail,m->trail_count*sizeof(TrailPoint));
		m->trail[0] = head;
		++m->trail_count;
	}
	if (m->trail_count) {
		paint_cursor_trail(m,traveling ? head : m->trail[0],now,baseline,origin,offset,columns);
		if (m->trail_count) *moving = TRUE;
	}
	paint_cursor_point(x-offset,baseline+line*gpu.ch,origin,columns,traveling || m->trail_count);
}

static void paint_moving_carets(double now, double view, int origin, int columns, BOOL reset, BOOL *moving)
{
	static unsigned long long revision;
	static int width;
	BOOL changed = reset || revision != doc.revision || width != tab_width;
	revision = doc.revision;
	width = tab_width;
	BOOL visible = !palette && GetFocus() == window;
	for (int i = 0; i < motion_count; ++i) {
		int pos = caret_count ? carets[i].pos : doc.cursor;
		CaretMotion *m = &cursor_motion[i];
		if (changed || m->pos != pos) {
			m->pos = pos;
			m->row = row_of(&doc,pos);
			m->column = column_in_row(&doc,m->row,pos);
		}
		paint_cursor(m,m->column,m->row,origin,tab_height()+pad-view*gpu.ch,
			left,columns,now,reset,visible,moving);
	}
}

static int tab_size(void)
{
	int visible = max(1,min(tab_count,client_width/(14*gpu.cw)));
	first_tab = max(active_tab-visible+1,min(first_tab,min(active_tab,tab_count-visible)));
	return max(1,min(21*gpu.cw,client_width/visible));
}

static int find_banner(int width, BOOL draw)
{
	if (!match_selected()) return width;
	wchar_t count[24];
	int digits = swprintf_s(count,_countof(count),L"%d/%d",finder.current,finder.total);
	int available = max(0,(width-2*pad)/gpu.cw-digits-2);
	const wchar_t *help = L"";
	if (replacing.remaining) {
		help = L"Find & Replace   Up previous   Down next   Enter replace   Esc exit";
		if ((int)wcslen(help) > available) help = L"\x2191 Prev  \x2193 Next  Enter Apply  Esc Exit";
		if ((int)wcslen(help) > available) help = L"\x2191 \x2193  Enter Apply  Esc Exit";
		if ((int)wcslen(help) > available) help = L"";
	}
	int cells = (int)wcslen(help);
	int offset = cells ? cells+2 : 0;
	int x = max(0,width-(offset+digits)*gpu.cw-2*pad);
	if (draw) {
		draw_quad(x,0,width-x,tab_height(),ui.selection,0);
		if (cells) draw_label(ui.mask,x+pad,7,help,cells,ui.text,NULL);
		draw_label(ui.mask,x+pad+offset*gpu.cw,7,count,digits,ui.text,NULL);
	}
	return x;
}

static void paint_tabs(int width)
{
	int size = tab_size(), height = tab_height();
	draw_quad(0,0,width,height,RGB(14,17,22),0);
	for (int i = first_tab, x = 0; i < tab_count && x+size <= width; ++i, x += size) {
		BOOL active = i == active_tab;
		UINT ink = active ? RGB(255,255,255) : RGB(151,161,178);
		UINT background = active ? RGB(31,88,133) : RGB(32,36,44);
		if (tab_document(i)->missing) {
			background = active ? RGB(145,48,59) : RGB(75,34,41);
			ink = active ? RGB(255,221,221) : RGB(255,155,155);
		}
		draw_quad(x,0,size-1,height,background,0);
		if (active) draw_quad(x,0,size-1,4,RGB(118,216,232),0);
		const wchar_t *name = tab_label(i);
		int cells = (size-4*pad)/gpu.cw;
		if (cells >= 8 && (int)wcslen(name) > cells) {
			draw_label(0,x+pad,7,name,cells-5,ink,NULL);
			draw_label(0,x+pad+(cells-5)*gpu.cw,7,L"\x2026",1,ink,NULL);
			draw_label(0,x+pad+(cells-4)*gpu.cw,7,name+wcslen(name)-4,4,ink,NULL);
		} else draw_label(0,x+pad,7,name,cells,ink,NULL);
		if (tab_dirty(i)) draw_label(0,x+size-2*pad,7,L"\x25cf",1,ink,NULL);
	}
}

static const Settings *settings_errors(void)
{
	for (int i = 0; i < 2; ++i)
		if ((settings[i].error_line > 0 || settings[1-i].inherited_count) && !_wcsicmp(settings_files[i].file,path))
			return &settings[i];
	return NULL;
}

static const wchar_t *inherited_error(const Settings *s, int row)
{
	int layer = s == &settings[1];
	const Settings *failed = s->inherited_count ? s : &settings[1-layer];
	for (int i = 0; i < failed->inherited_count; ++i)
		if (failed->inherited[i].line[layer] == row+1) return failed->inherited[i].message;
	return NULL;
}

// Animation frames and scrolling reuse the last lookup. Store offsets only,
// since edits and tab switches can move the text buffer.
static FunctionHeader current_header;

static int function_start(int row)
{
	static UINT id;
	static unsigned long long revision;
	static int cached_row = -1, width;
	static CommentStyle style;
	if (doc.comments == plain_text) return -1;
	if (id != document_id || revision != doc.revision || row != cached_row ||
		width != tab_width || style != doc.comments) {
		current_header = enclosing_function(&doc,row);
		id = document_id;
		revision = doc.revision;
		cached_row = row;
		width = tab_width;
		style = doc.comments;
	}
	return current_header.end ? current_header.begin : -1;
}

static int pinned_header(int row, int first)
{
	if (!show_function_header || first <= 0 || first >= doc.count || rows < 2) return -1;
	int begin = function_start(row);
	return begin < doc.lines[first] ? begin : -1;
}

static BOOL scan_braces(const Document *d, int start, int length, BOOL block, BraceScan *b)
{
	return scan_syntax(d->text+start,length,d->comments,block,0,(TextColor){0},(TextColor){0},NULL,b);
}

// Scan the anchor line first, including its lexical context and any same-line pair.
static int matching_brace(Document *d, int pos)
{
	assert(d->text[pos] == '{' || d->text[pos] == '}');
	int row = row_of(d,pos), start = d->lines[row];
	BOOL block = in_block_comment(d,row);
	BraceScan b = {.anchor=d->text+pos};
	BOOL next = scan_braces(d,start,line_end(d,row)-start,block,&b);
	if (b.anchor) return -1;
	if (d->text[pos] == '{') {
		while (!b.closing && ++row < d->count) {
			start = d->lines[row];
			next = scan_braces(d,start,line_end(d,row)-start,next,&b);
		}
		return b.closing ? (int)(b.closing-d->text) : -1;
	}

	// Walk backwards by line, scanning each line forwards to skip quotes and comments.
	int pending = 0, anchor_row = row;
	for (; row >= 0; --row) {
		start = d->lines[row];
		int length = (row == anchor_row ? pos : line_end(d,row))-start;
		const wchar_t *s = d->text+start;
		if (row != anchor_row) {
			if (!wmemchr(s,'{',length) && !wmemchr(s,'}',length)) continue;
			block = in_block_comment(d,row);
			b = (BraceScan){0};
			scan_braces(d,start,length,block,&b);
		}
		int target = b.depth-pending-1;
		if (target >= b.minimum) {
			// Multiple levels on one line may require a different opening than depth zero.
			if (target) {
				b = (BraceScan){.target=target};
				scan_braces(d,start,length,block,&b);
			}
			assert(s[b.opening] == '{');
			return start+b.opening;
		}
		pending -= b.depth;
	}
	return -1;
}

// Keep recent matches across redraws without allocating an index for the file.
static int cached_brace(int pos)
{
	static struct { int key, match; } braces[64];
	static UINT id;
	static unsigned long long revision;
	static CommentStyle style;
	if (id != document_id || revision != doc.revision || style != doc.comments) {
		memset(braces,0,sizeof(braces));
		id = document_id;
		revision = doc.revision;
		style = doc.comments;
	}
	int slot = pos % _countof(braces);
	if (braces[slot].key != pos+1) {
		braces[slot].key = pos+1;
		braces[slot].match = matching_brace(&doc,pos);
	}
	return braces[slot].match;
}

static BracePair caret_braces(void)
{
	// Prefer the brace immediately before the caret when two pairs touch.
	for (int pos = max(0,doc.cursor-1); pos <= doc.cursor; ++pos) {
		if (doc.text[pos] != '{' && doc.text[pos] != '}') continue;
		int match = cached_brace(pos);
		if (match >= 0) return (BracePair){pos,match};
	}
	return no_braces;
}

static void draw_context(int begin, int end, int x, int y, int columns, UINT background, UINT color)
{
	UINT mask = glyph_mask(background);
	for (int p = begin; p < end && columns > 0; --columns, x += gpu.cw) {
		if (doc.text[p] <= ' ') {
			while (p < end && doc.text[p] <= ' ') ++p;
			continue;
		}
		draw_label(mask,x,y,doc.text+p,1,color,NULL);
		p = following(&doc,p);
	}
}

static void paint_brace_label(int row, int end, int origin, int y, int columns)
{
	if (!closing_brace_min_lines || row < closing_brace_min_lines || doc.comments == plain_text) return;
	int close = first_nonblank(&doc,row);
	if (close < 0 || doc.text[close] != '}') return;
	int p = close+1;
	if (doc.text[p] == ';' || doc.text[p] == ',') ++p;
	while (p < end && doc.text[p] <= ' ') ++p;
	if (p != end) return;
	int col = column_in_row(&doc,row,end)-left+2;
	if (col < 2 || col >= columns) return;
	int open = cached_brace(close);
	if (open < 0) return;
	int line = row_of(&doc,open);
	if (row-line < closing_brace_min_lines) return;
	int begin = first_nonblank(&doc,line);
	if (doc.text[begin] == '}') {
		++begin;
		while (begin < open && doc.text[begin] <= ' ') ++begin;
		if (begin == open) return;
	}
	if (begin == open) {
		do {
			if (!line) return;
			begin = first_nonblank(&doc,--line);
		} while (begin < 0);
		// A standalone scope may follow a comment or a complete statement.
		// Only use code from this line, excluding any trailing comment.
		if (in_block_comment(&doc,line)) return;
		int last = line_end(&doc,line), pos = begin;
		const wchar_t *marker = line_comment_marker(doc.comments);
		open = begin;
		while (pos < last) {
			pos = (int)(spaces(doc.text+pos)-doc.text);
			if (pos == last || !wcsncmp(doc.text+pos,marker,wcslen(marker))) break;
			CToken token = c_token(&doc,&pos);
			if (pos > last) break;
			if (open == begin) begin = (int)(token.s-doc.text);
			open = pos;
		}
		if (open == begin || wcschr(L";{}",doc.text[open-1])) return;
	}
	draw_context(begin,open,origin+col*gpu.cw,y,columns-col,background_color,ui.muted);
}

static void paint_function_header(int width, int origin, int columns)
{
	int y = tab_height()+pad;
	UINT background = tint_background(ui.accent,10);
	draw_quad(0,tab_height(),width,pad+gpu.ch,background,0);
	draw_quad(0,y+gpu.ch-1,width,1,tint_background(ui.accent,35),0);
	draw_context(current_header.begin,current_header.end,origin,y,columns,background,ui.accent);
}

#include "git_diff.h"

static BOOL paint(int width, int height)
{
	update_hints();
	if (!width || !height || !begin_frame(width, height, background_color)) return FALSE;
	static UINT last_document;
	static BOOL initialized;
	BOOL reset = !initialized || last_document != document_id;
	initialized = TRUE;
	last_document = document_id;
	BOOL moving = FALSE;
	double now = cursor_smoothness || scroll_smoothness ? frame_time() : 0;
	double view = interpolate(&scroll_motion,top,now,scroll_smoothness,reset,&moving);
	static BOOL reviewing;
	BOOL reset_cursors = prepare_cursor_motion() || reset || reviewing;
	reviewing = diff_active;
	int a = min(doc.anchor, doc.cursor), b = max(doc.anchor, doc.cursor);
	int cw = gpu.cw, ch = gpu.ch;
	int origin = text_origin(), columns = visible_columns();
	int caret_row = row_of(&doc,doc.cursor);
	int stop = 0, caret = 0;
	BracePair pair = palette || diff_active ? no_braces : caret_braces();
	const Settings *errors = settings_errors();
	SelectionMatches occurrences = {.start = a, .length = b-a};
	if (caret_count) a = b = 0;
	int first = (int)floor(view);
	int mark = bookmark_index(doc.bookmarks,first);
	int shift = (int)round((view-first)*ch);
	for (int row = max(0,first); row < doc.count && row <= first+rows+(shift != 0); ++row) {
		int y = tab_height()+pad + (row-first)*ch-shift;
		int end = line_end(&doc, row);
		int conflict = errors && row < errors->conflict_rows ? errors->conflicts[row] : 0;
		const wchar_t *message = errors ? inherited_error(errors,row) : NULL;
		BOOL invalid = conflict || message || (errors && row+1 == errors->error_line);
		if (invalid)
			draw_quad(0, y, width, ch, RGB(78,39,46), 0);
		else if (row == caret_row)
			draw_quad(0, y, width, ch, tint_background(RGB(109,132,168),10), 0);
		if (mark < doc.bookmarks.count && doc.bookmarks.items[mark].row == row) {
			int cy = y+(ch-12)/2;
			UINT gold = RGB(255,191,73);
			draw_quad(6,cy,9,9,gold,0);
			for (int i = 0; i < 3; ++i) {
				draw_quad(6,cy+9+i,3-i,1,gold,0);
				draw_quad(12+i,cy+9+i,3-i,1,gold,0);
			}
			++mark;
		}
		UINT ink = row == caret_row ? RGB(118,216,232) : RGB(128,142,163);
		if (invalid) ink = RGB(255,154,154);
		if (show_line_numbers) draw_number(row+1,origin-2*pad,y,ink);
		int begin = doc.lines[row];
		if (caret_count) caret = paint_carets(caret,row,end,origin,y,columns);
		int p = paint_line(&doc,row,origin,y,left,columns,a,b,pair,occurrences.length ? &occurrences : NULL);
		if ((conflict || message) && p == end) {
			wchar_t note[48];
			if (conflict) {
				swprintf_s(note,_countof(note),L"Shortcut conflicts with line %d",conflict);
				message = note;
			}
			int col = max(0,column_in_row(&doc,row,end)-left+2);
			if (col < columns) draw_label(0,origin+col*cw,y,message,columns-col,ink,NULL);
		} else if (p == end) paint_brace_label(row,end,origin,y,columns);
		while (stop < snippet.count && snippet.stops[stop].pos <= end) {
			Stop field = snippet.stops[stop++];
			if (field.pos < begin || field.pos > p) continue;
			int x = display_column(row,field.pos)-left;
			int right_pos = min(end,field.pos+field.length);
			int right_col = field.length ? display_column(row,right_pos)-left : x+1;
			int lo = max(0,x), hi = min(columns+1,right_col);
			UINT color = field.id == snippet.stops[snippet.active].id ? RGB(118,216,232) : RGB(100,125,155);
			if (hi > lo) draw_quad(origin+lo*cw, y+ch-2, (hi-lo)*cw, 2, color, 0);
		}
		if (!caret_count && row == caret_row) draw_caret(row,doc.cursor,origin,y,columns);
	}
	if (motion_count && !diff_active) paint_moving_carets(now,view,origin,columns,reset_cursors,&moving);
	draw_quad(origin-pad, 0, 1, height, RGB(43,50,62), 0);
	if (caret_row >= view+1 && pinned_header(caret_row,first) >= 0)
		paint_function_header(width,origin,columns);
	if (diff.count) paint_diff(width,height);
	paint_tabs(width);
	find_banner(width,TRUE);
	if (palette) paint_palette(now,&moving);
	animating = moving;
	flush_batch();
	return SUCCEEDED(gpu.frame_error);
}

static void render_frame(void)
{
	assert(frame_ready);
	needs_redraw = FALSE;
	RECT r;
	if (!GetClientRect(window,&r) || IsIconic(window) || !r.right || !r.bottom) {
		animating = FALSE;
		return;
	}
	HRESULT previous_error = gpu.frame_error;
	BOOL was_moving = animating;
	if (paint(r.right,r.bottom)) {
		frame_ready = FALSE;
		gpu.frame_error = IDXGISwapChain_Present(gpu.swap,was_moving || animating,0);
	}
	// A failed resize skips Present. Keep the acquired frame for the retry.
	if (gpu.frame_error != S_OK) animating = FALSE;
	if (FAILED(gpu.frame_error) && previous_error != gpu.frame_error) {
		wchar_t message[96];
		swprintf_s(message,_countof(message),L"tkeditor frame failed (0x%08lX) at %ld x %ld\n",
			(unsigned long)gpu.frame_error,r.right,r.bottom);
		OutputDebugStringW(message);
	}
}

// Native resize and confirmation dialogs run their own message loops.
static void render_before_blocking(void)
{
	if (!frame_ready) frame_ready = WaitForSingleObject(gpu.frame_event,50) == WAIT_OBJECT_0;
	if (frame_ready) render_frame();
}

static BOOL report(DWORD error)
{
	if (!error) return TRUE;
	wchar_t buffer[512];
	const wchar_t *message = buffer;
	if (error == ERROR_NO_UNICODE_TRANSLATION || error == ERROR_INVALID_DATA)
		message = L"Expected UTF-8 or Windows-1252 text with LF or CRLF line endings and no NUL characters.";
	else if (!FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
				NULL, error, 0, buffer, _countof(buffer), NULL))
		swprintf_s(buffer, _countof(buffer), L"Windows error %lu", error);
	MessageBoxW(window, message, L"tkeditor", MB_OK | MB_ICONERROR);
	return FALSE;
}

static BOOL choose_file(wchar_t *name, BOOL save)
{
	OPENFILENAMEW dialog = {
		.lStructSize = sizeof(dialog), .hwndOwner = window,
		.lpstrFilter = L"All files (*.*)\0*.*\0Text files (*.txt)\0*.txt\0",
		.lpstrFile = name, .nMaxFile = MAX_PATH,
		.lpstrInitialDir = *root ? root : NULL,
		.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST |
			(save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST)
	};
	if (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog)) return TRUE;
	if (CommDlgExtendedError()) MessageBoxW(window, L"File dialog failed.", L"tkeditor", MB_ICONERROR);
	return FALSE;
}

static int remap_position(const Document *next, int pos)
{
	int row = row_of(&doc,pos);
	return position_at(next,min(row,next->count-1),column_in_row(&doc,row,pos));
}

#include "bookmarks.h"
#include "navigation.h"

static DWORD reload_document(void)
{
	Document next = {0};
	FileVersion version;
	DWORD error = load_version(&next, path, &version);
	if (error) return error;
	disk_version = version;
	if (doc.saved == doc.revision && next.bom == doc.bom && next.cp1252 == doc.cp1252 && next.length == doc.length &&
		!wmemcmp(next.text, doc.text, doc.length)) {
		destroy_document(&next);
		return 0;
	}
	next.cursor = remap_position(&next, doc.cursor);
	next.anchor = doc.anchor == doc.cursor ? next.cursor : remap_position(&next, doc.anchor);
	int row = row_of(&doc, doc.cursor);
	BOOL visible = row >= top && row < top+rows;
	attach_bookmarks(&next,doc.bookmarks);
	doc.bookmarks = (Bookmarks){0};
	stop_find_count();
	single_cursor();
	end_snippet();
	destroy_document(&doc);
	doc = next;
	++document_id;
	if (diff_mode) refresh_diff();
	goal = -1;
	top = min(top, max(-first_slot, doc.count-1-last_slot));
	if (visible) reveal();
	else redraw();
	if (find_dialog()) update_find_count();
	if (search_dialog()) queue_search(FALSE);
	title();
	return 0;
}

static void update_missing(Document *d, DWORD error)
{
	if (error && error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return;
	BOOL missing = error != ERROR_SUCCESS;
	if (missing == d->missing) return;
	d->missing = missing;
	redraw();
}

static void check_document(void)
{
	if (!*path) return;
	FileVersion current;
	DWORD error = file_version(path, &current);
	update_missing(&doc,error);
	if (!error && doc.saved == doc.revision && !same_version(&current, &disk_version))
		reload_document(); // A writer may still have the file open. Retry on the next tick.
}

static const wchar_t conflict_message[] =
	L"This file has changed on disk. Keep your edits?\n\n"
	L"Yes: Overwrite the file with your edits.\n"
	L"No: Discard your edits and load the external changes.\n"
	L"Cancel: Keep both versions unchanged.";

static BOOL save_document(BOOL as)
{
	wchar_t name[MAX_PATH];
	wcscpy_s(name, MAX_PATH, path);
	if ((as || !*path) && !choose_file(name, TRUE)) return FALSE;
	BOOL same = !_wcsicmp(name, path);
	if (!same && find_tab(name) >= 0) {
		MessageBoxW(window,L"That file is already open in another tab.",L"tkeditor",MB_ICONWARNING);
		return FALSE;
	}
	FileVersion current;
	DWORD error = file_version(name, &current);
	if (same) update_missing(&doc,error);
	if (error == ERROR_FILE_NOT_FOUND) {
		if (same && MessageBoxW(window, L"The file was deleted on disk. Recreate it?",
			L"tkeditor", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES) return FALSE;
	} else if (error) return report(error);
	else if (same && !same_version(&current, &disk_version)) {
		if (doc.saved == doc.revision) return report(reload_document());
		int choice = MessageBoxW(window, conflict_message, L"File changed on disk",
			MB_YESNOCANCEL | MB_DEFBUTTON3 | MB_ICONWARNING);
		if (choice == IDNO) return report(reload_document());
		if (choice != IDYES) return FALSE;
	}
	const FileVersion *expected = error ? NULL : &current;
	if (enabled_setting(settings[0].trim_whitespace_on_save,settings[1].trim_whitespace_on_save) &&
		!edit_whitespace(trim_trailing)) return report(ERROR_OUTOFMEMORY);
	error = save_version(&doc, name, expected, &disk_version);
	if (doc.cp1252 && error == ERROR_NO_UNICODE_TRANSLATION) {
		if (MessageBoxW(window,L"Some characters cannot be saved in Windows-1252. Save as UTF-8 instead?",
			L"tkeditor",MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES) return FALSE;
		doc.cp1252 = FALSE;
		error = save_version(&doc, name, expected, &disk_version);
		if (error) doc.cp1252 = TRUE;
	}
	if (error == ERROR_REVISION_MISMATCH) {
		MessageBoxW(window, L"The file changed again while saving. Please save again to review the conflict.",
			L"tkeditor", MB_OK | MB_ICONWARNING);
		return FALSE;
	}
	if (error == ERROR_SHARING_VIOLATION) {
		MessageBoxW(window, L"Another program is blocking changes to the file or its folder. "
			L"Close that program and retry, or use Save As in another folder.",
			L"Could not save", MB_OK | MB_ICONWARNING);
		return FALSE;
	}
	if (!report(error)) return FALSE;
	doc.missing = FALSE;
	if (replacing.files && same) {
		IndexedFile *stamp = &replacing.index.entries[replacing.file];
		stamp->size = disk_version.nFileSizeLow;
		stamp->written = disk_version.ftLastWriteTime;
	}
	if (!same) {
		end_replace();
		restore_bookmarks(NULL,name);
		forget_closed(name);
		bookmarks_changed = TRUE;
	}
	refresh_bookmarks(&doc);
	wcscpy_s(path, MAX_PATH, name);
	if (diff_mode) refresh_diff();
	if (visit_file && !same) wcscpy_s(visit_file->name,MAX_PATH,path);
	save_bookmarks();
	title();
	redraw();
	return TRUE;
}

static BOOL can_close(void)
{
	if (doc.saved == doc.revision) return TRUE;
	wchar_t message[MAX_PATH+64];
	if (*path) swprintf_s(message,_countof(message),L"Save changes before closing %s?",path);
	else swprintf_s(message,_countof(message),L"Save changes before closing Untitled-%d?",untitled);
	int choice = MessageBoxW(window, message,
		L"tkeditor", MB_YESNOCANCEL | MB_ICONQUESTION);
	return choice == IDNO || (choice == IDYES && save_document(FALSE));
}

static void release_tab(Tab *t)
{
	destroy_document(&t->buffer);
	free(t->carets);
	free(t->snippet.stops);
}

static void free_tabs(void)
{
	free_navigation();
	while (closed_marks) restore_bookmarks(NULL,closed_marks->name);
	for (int i = 0; i < tab_count; ++i)
		if (i != active_tab) release_tab(&tabs[i]);
	free(tabs);
	single_cursor();
	end_snippet();
	destroy_document(&doc);
}

static void activate_tab(int index)
{
	assert(index >= 0 && index < tab_count);
	close_palette();
	if (index == active_tab) return;
	if (diff.count) clear_diff();
	Tab *old = &tabs[active_tab];
	*old = (Tab){doc,disk_version,{0},top,left,goal,caret_count,primary_index,untitled,carets,snippet,visit_file,document_id+1};
	wcscpy_s(old->name,MAX_PATH,path);
	active_tab = index;
	Tab *next = &tabs[index];
	doc = next->buffer;
	disk_version = next->version;
	wcscpy_s(path,MAX_PATH,next->name);
	top = next->row;
	left = next->column;
	goal = next->goal;
	caret_count = next->count;
	primary_index = next->primary;
	untitled = next->untitled;
	carets = next->carets;
	snippet = next->snippet;
	visit_file = next->visit;
	*next = (Tab){0};
	++document_id;
	check_document();
	if (diff_mode) refresh_diff();
	title();
	reset_blink();
}

static void cycle_tab(int delta)
{
	activate_tab((active_tab+delta%tab_count+tab_count)%tab_count);
}

static BOOL can_exit(void)
{
	for (int i = 0; i < tab_count; ++i) {
		if (!tab_dirty(i)) continue;
		activate_tab(i);
		render_before_blocking();
		if (!can_close()) return FALSE;
	}
	return TRUE;
}

static void close_tab(int index)
{
	close_palette();
	int previous = active_tab;
	if (tab_dirty(index)) {
		activate_tab(index);
		if (!can_close()) return;
	}
	Document blank = {0};
	if (tab_count == 1 && !init_document(&blank,NULL,0)) { report(ERROR_OUTOFMEMORY); return; }
	Document *closing = tab_document(index);
	if (*tab_path(index) && closing->bookmarks.count) {
		ClosedMarks *entry = malloc(sizeof(*entry));
		if (!entry) { destroy_document(&blank); report(ERROR_OUTOFMEMORY); return; }
		wcscpy_s(entry->name,MAX_PATH,tab_path(index));
		entry->marks = closing->bookmarks;
		closing->bookmarks = (Bookmarks){0};
		entry->next = closed_marks;
		closed_marks = entry;
	}
	remember_closed(tab_path(index));
	if (tab_count == 1) {
		single_cursor();
		end_snippet();
		destroy_document(&doc);
		doc = blank;
		visit_file = NULL;
		path[0] = 0;
		untitled = 1;
		next_untitled = 2;
		disk_version = (FileVersion){0};
		++document_id;
		if (diff_mode) refresh_diff();
		top = left = 0;
		goal = -1;
		title();
		reveal();
		return;
	}
	if (index == active_tab)
		activate_tab(previous != index ? previous : index+1 < tab_count ? index+1 : index-1);
	release_tab(&tabs[index]);
	--tab_count;
	memmove(tabs+index,tabs+index+1,(tab_count-index)*sizeof(Tab));
	if (active_tab > index) --active_tab;
	redraw();
}

static void change_document(enum DocumentMode mode, const wchar_t *file)
{
	Tab next = {.goal = -1};
	wchar_t *name = next.name;
	if (file) {
		DWORD length = GetFullPathNameW(file, MAX_PATH, name, NULL);
		if (!length || length >= MAX_PATH) { report(ERROR_BAD_PATHNAME); return; }
	} else if (mode == open_existing && !choose_file(name, FALSE)) return;
	if (!*name) {
		assert(mode != open_existing);
		if (!init_document(&next.buffer,NULL,0)) { report(ERROR_OUTOFMEMORY); return; }
		next.untitled = next_untitled++;
	} else {
		int index = find_tab(name);
		if (index >= 0) {
			if (mode == restore_tab) return;
			activate_tab(index);
			remember_open(name);
			return;
		}
		DWORD error = load_version(&next.buffer,name,&next.version);
		if (mode == restore_tab && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)) return;
		if (!report(error)) return;
	}
	BOOL reuse = mode == open_existing && tab_count == 1 && !*path && !doc.length && !doc.serial && !doc.bookmarks.count;
	Tab *space = realloc(tabs,(tab_count+1)*sizeof(Tab));
	if (!space) { release_tab(&next); report(ERROR_OUTOFMEMORY); return; }
	tabs = space;
	if (*name) {
		forget_closed(name);
		restore_bookmarks(&next.buffer,name);
	}
	tabs[tab_count++] = next;
	activate_tab(tab_count-1);
	if (reuse) close_tab(0);
	if (mode == open_existing) remember_open(path);
	reveal();
}

// Each tab stores its active marker, zero-based row, tab separator and path.
static void save_session(int selected_tab)
{
	if (!*session_file) return;
	assert(selected_tab >= 0 && selected_tab < tab_count);
	Document data;
	BOOL ok = init_document(&data,root,(int)wcslen(root));
	if (tab_count > 1 || *path) {
		for (int i = 0; ok && i < tab_count; ++i) {
			Document *d = tab_document(i);
			wchar_t line[MAX_PATH+16];
			int n = swprintf_s(line,_countof(line),L"\n%c%d\t%s",i == selected_tab ? '*' : '-',
				row_of(d,d->cursor),tab_path(i));
			ok = splice(&data,data.length,data.length,line,n);
		}
	}
	report(ok ? save_file(&data,session_file) : ERROR_OUTOFMEMORY);
	destroy_document(&data);
}

static void restore_session(void)
{
	if (!*session_file) return;
	assert(tab_count == 1 && !*path && !doc.length);
	Document data = {0};
	DWORD error = load_file(&data,session_file);
	if (error == ERROR_FILE_NOT_FOUND) return;
	if (error) { session_file[0] = 0; report(error); return; }
	data.text[line_end(&data,0)] = 0;
	if (_wcsicmp(data.text,root)) error = ERROR_INVALID_DATA;
	int target = 1;
	for (int i = 1; !error && i < data.count; ++i) {
		wchar_t *line = data.text+data.lines[i];
		data.text[line_end(&data,i)] = 0;
		if (*line != '*' && *line != '-') { error = ERROR_INVALID_DATA; break; }
		wchar_t *name = line+1, *sep = wcschr(name,'\t');
		unsigned long row = 0;
		if (sep) { // Older sessions store just the path after the marker.
			wchar_t *end;
			row = wcstoul(name,&end,10);
			if (end == name || end != sep || row > max_units) { error = ERROR_INVALID_DATA; break; }
			name = sep+1;
		}
		if (wcslen(name) >= MAX_PATH) {
			error = ERROR_INVALID_DATA;
			break;
		}
		int before = tab_count;
		change_document(restore_tab,*name ? name : NULL);
		if (tab_count == before) continue;
		if (*line == '*') target = active_tab;
		doc.anchor = doc.cursor = doc.lines[min((int)row,doc.count-1)];
		reveal();
	}
	destroy_document(&data);
	if (error) { session_file[0] = 0; report(error); }
	if (tab_count > 1) {
		activate_tab(target);
		close_tab(0); // Drop the startup buffer only after a tab has loaded.
	}
}

static void switch_header_source(void)
{
	static const wchar_t *const extensions[][3] = {
		{L".cpp", L".hpp", L".h"},
		{L".c",   L".h",   L".hpp"},
		{L".h",   L".c",   L".cpp"},
		{L".hpp", L".cpp", L".c"}
	};
	const wchar_t *ext = wcsrchr(path,L'.');
	if (!ext) return;
	for (int i = 0; i < (int)_countof(extensions); ++i) {
		if (_wcsicmp(ext,extensions[i][0])) continue;
		wchar_t name[MAX_PATH];
		size_t prefix = ext-path;
		wmemcpy(name,path,prefix);
		for (int j = 1; j <= 2; ++j) {
			const wchar_t *suffix = extensions[i][j];
			if (prefix+wcslen(suffix) >= MAX_PATH) continue;
			wcscpy_s(name+prefix,MAX_PATH-prefix,suffix);
			DWORD attr = GetFileAttributesW(name);
			if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) continue;
			change_document(open_existing,name);
			return;
		}
		return;
	}
}

static Document *active_document(void)
{
	return replacement_focus ? &replace_input : palette ? &query : panel_document();
}

static void move_caret(Document *d, int pos, BOOL extend)
{
	if (d == &doc) single_cursor();
	d->cursor = pos;
	if (!extend) d->anchor = pos;
	if (d == &doc && snippet.count && !inside_stop(min(pos,d->anchor), max(pos,d->anchor)))
		end_snippet();
	if (d == &diff.buffer) reveal_diff(FALSE);
	else if (d != &doc) reset_blink();
	else reveal();
}

static int function_jump_target(void)
{
	int row = row_of(&doc,doc.cursor);
	int begin = function_start(row);
	if (doc.comments == plain_text || doc.cursor != first_nonblank(&doc,row) || in_block_comment(&doc,row))
		return begin;
	BOOL bare;
	int body = signature_body(&doc,doc.cursor,line_end(&doc,row),&bare);
	// A bare call inside another function may be a loop macro.
	if (!body || (bare && begin >= 0)) return begin;
	return doc.text[body] == '{' ? cached_brace(body) : -1;
}

static void jump_to_function(int begin, BOOL extend)
{
	if (begin < 0) return;
	goal = -1;
	move_caret(&doc,begin,extend);
}

static void text_changed(Document *d)
{
	if (d == &query) filter_palette(TRUE);
	else if (d == &replace_input) reset_blink();
	else {
		goal = -1;
		reveal();
	}
}

static int word_class(const Document *d, int pos)
{
	UChar32 c;
	U16_NEXT(d->text, pos, d->length, c);
	if (c == ' ' || c == '\t') return 1;
	if (u_isalnum(c) || (U_GET_GC_MASK(c) & U_GC_M_MASK)) return 2;
	return 0; // Punctuation and line endings are individual steps.
}

static int word_boundary(const Document *d, int pos, BOOL backward)
{
	int limit = backward ? 0 : d->length;
	int group = 0;
	while (pos != limit) {
		int next = backward ? previous(d, pos) : following(d, pos);
		int kind = word_class(d, backward ? next : pos);
		if (group && kind != group) break;
		pos = next;
		if (!kind) break;
		group = kind;
	}
	return pos;
}

static BOOL word_at_caret(int p, int *a, int *b)
{
	if (p == doc.length || word_class(&doc,p) != 2) {
		if (!p) return FALSE;
		p = previous(&doc,p);
		if (word_class(&doc,p) != 2) return FALSE;
	}
	*a = word_boundary(&doc,following(&doc,p),TRUE);
	*b = word_boundary(&doc,p,FALSE);
	return TRUE;
}

static void select_occurrence(BOOL skip)
{
	int a = min(doc.anchor,doc.cursor), b = max(doc.anchor,doc.cursor);
	if (a == b) {
		if (skip || caret_count) return;
		if (!word_at_caret(a,&doc.anchor,&doc.cursor)) return;
		end_snippet();
		goal = -1;
		reveal();
		return;
	}

	int gap;
	int pos = next_occurrence(a,b,&gap);
	if (pos < 0) return;
	int end = pos+(b-a);
	Caret match = doc.cursor == b ? (Caret){pos,end,-1} : (Caret){end,pos,-1};
	if (skip && !caret_count) {
		doc.anchor = match.anchor;
		doc.cursor = match.pos;
		goal = -1;
	} else if (!insert_caret(match,gap,skip)) {
		report(ERROR_OUTOFMEMORY);
		return;
	}
	end_snippet();
	reveal();
}

enum { delete_word_left = -2, delete_word_right = 2, delete_line, newline, quick_swap };

static BOOL swap_change(Change *c, int anchor, int pos)
{
	int best = 0;
	for (int layer = 1; layer >= 0; --layer) {
		const Settings *s = &settings[layer];
		for (int i = s->swap_count-1; i >= 0; --i) {
			const wchar_t *group = s->swaps[i];
			for (const wchar_t *word = group; ; ) {
				int n = (int)wcscspn(word,L"|");
				const wchar_t *end = word+n;
				// Try matches ending at the caret first, then those under it.
				int first = max(0,pos-n), last = min(pos,doc.length-n);
				if (anchor != pos) {
					first = min(anchor,pos);
					last = abs(anchor-pos) == n ? first : -1;
				}
				for (int a = first; a <= last && n >= best; ++a) {
					if (n == best && a >= c->a) break;
					if (wmemcmp(doc.text+a,word,n)) continue;
					const wchar_t *next = *end ? end+1 : group;
					int length = (int)wcscspn(next,L"|");
					*c = (Change){a,a+n,next,length,anchor > pos ? length : 0,
						anchor == pos ? 0 : anchor > pos ? length : -length};
					if (anchor != pos) return TRUE;
					best = n;
					break;
				}
				if (!*end) break;
				word = end+1;
			}
		}
	}
	return best != 0;
}

static BOOL newline_change(Change *c)
{
	int pos = c->a, row = row_of(&doc,pos), start = doc.lines[row];
	int indent = indentation_at(&doc,row,pos), eol = doc.crlf ? 2 : 1;
	BOOL after_brace = pos == c->b && pos > start && doc.text[pos-1] == '{';
	int prefix = eol+indent;
	c->trailing = after_brace && doc.text[pos] == '}' ? prefix : 0;
	c->length = prefix+after_brace+c->trailing;
	wchar_t *text = malloc(c->length*sizeof(*text));
	if (!text) return FALSE;
	wmemcpy(text,doc.crlf ? L"\r\n" : L"\n",eol);
	wmemcpy(text+eol,doc.text+start,indent);
	if (after_brace) text[prefix] = '\t';
	if (c->trailing) wmemcpy(text+prefix+1,text,prefix);
	c->text = text;
	return TRUE;
}

static BOOL deletion_range(const Document *d, Change *c, int deletion)
{
	if (deletion == delete_line) {
		int first, last;
		selected_rows(d,c->a,c->b,&first,&last);
		c->a = d->lines[first];
		c->b = last+1 < d->count ? d->lines[last+1] : d->length;
		return last+1 == d->count;
	} else if (c->a == c->b) {
		if (deletion < 0) c->a = deletion == delete_word_left ? word_boundary(d,c->a,TRUE) : previous(d,c->a);
		if (deletion > 0) c->b = deletion == delete_word_right ? word_boundary(d,c->b,FALSE) : following(d,c->b);
	}
	return FALSE;
}

static void edit(const wchar_t *s, int n, int operation)
{
	Document *d = active_document();
	if (d == &diff.buffer) return;
	BOOL multi = d == &doc && caret_count;
	int total = multi ? caret_count : 1;
	if (d != &doc && n) {
		int limit = MAX_PATH-1-(d->length-abs(d->cursor-d->anchor));
		int size = 0;
		while (size < n && size < limit && s[size] >= 32 && s[size] != 0x85 &&
			s[size] != 0x2028 && s[size] != 0x2029) ++size;
		if (size && IS_HIGH_SURROGATE(s[size-1])) --size;
		if (!size) return;
		n = size;
	}
	BOOL clean = d->revision == d->saved, changed = FALSE, ok = TRUE;
	Change local = {0}, *changes = multi ? malloc(total*sizeof(*changes)) : &local;
	if (!changes) { report(ERROR_OUTOFMEMORY); return; }
	int count = 0, primary = primary_index;
	BOOL through_end = FALSE;
	for (int i = 0; i < total; ++i) {
		int anchor = multi ? carets[i].anchor : d->anchor;
		int pos = multi ? carets[i].pos : d->cursor;
		Change c = {min(anchor,pos),max(anchor,pos),s,n,0};
		if (operation == quick_swap) {
			BOOL matched = swap_change(&c,anchor,pos);
			if (count && c.a < changes[count-1].b) {
				// Multiple cursors on the same word only replace it once.
				if (count <= primary) --primary;
				continue;
			}
			if (!matched) {
				// Keep the full selection boundary for overlap checks.
				c.a = c.b;
				c.trailing = c.b-pos;
				c.anchor_delta = anchor-pos;
			}
		} else if (operation == newline) {
			if (!newline_change(&c)) { ok = FALSE; break; }
		} else if (operation) through_end = deletion_range(d,&c,operation);
		if (c.length || c.a != c.b) changed = TRUE;
		while (operation != quick_swap && count && !c.length && c.a <= changes[count-1].b) {
			Change prev = changes[--count];
			if (count < primary) --primary;
			c.a = min(prev.a,c.a);
			c.b = max(prev.b,c.b);
		}
		changes[count++] = c;
	}
	if (through_end) {
		Change *last = changes+count-1;
		if (last->a) last->a = line_end(d,row_of(d,last->a)-1);
		changed |= last->a != last->b;
	}
	if (ok && changed) {
		if (multi) {
			ok = edit_carets(changes,count,primary);
		} else {
			int a = local.a, b = local.b;
			if (d == &doc && snippet.count && !inside_stop(a,b)) end_snippet();
			ok = d == &doc && snippet.count ? edit_stop(a,b,local.text,local.length) :
				replace_range(d,a,b,local.text,local.length);
			if (ok && (local.trailing || local.anchor_delta)) {
				d->cursor -= local.trailing;
				d->anchor = d->cursor+local.anchor_delta;
				d->undo->cursor_after = d->cursor;
				d->undo->anchor_delta = local.anchor_delta;
			}
		}
	}
	if (operation == newline)
		for (int i = 0; i < count; ++i) free((void *)changes[i].text);
	if (multi) free(changes);
	if (!ok) {
		MessageBoxW(window,L"Not enough memory or document size limit reached.",L"tkeditor",MB_ICONERROR);
		return;
	}
	if (!changed) return;
	if (d == &doc && clean && d->saved != d->revision) title();
	text_changed(d);
}

static BOOL copy_selection(const Document *d)
{
	Caret single = {d->anchor,d->cursor,-1};
	BOOL multi = d == &doc && caret_count;
	const Caret *list = multi ? carets : &single;
	int count = multi ? caret_count : 1;
	size_t length = 0;
	for (int i = 0; i < count; ++i) length += abs(list[i].pos-list[i].anchor);
	if (!length) return FALSE;
	HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, (2*(length+count-1)+1)*sizeof(wchar_t));
	if (!data) return FALSE;
	wchar_t *s = GlobalLock(data);
	if (s) {
		for (int j = 0; j < count; ++j) {
			int a = min(list[j].anchor,list[j].pos), b = max(list[j].anchor,list[j].pos);
			if (j) { *s++ = '\r'; *s++ = '\n'; }
			for (int i = a; i < b; ++i) {
				if (d->text[i] == '\n' && (i == a || d->text[i-1] != '\r')) *s++ = '\r';
				*s++ = d->text[i];
			}
		}
		*s = 0;
		GlobalUnlock(data);
		if (OpenClipboard(window)) {
			BOOL ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, data);
			CloseClipboard();
			if (ok) return TRUE;
		}
	}
	GlobalFree(data);
	return FALSE;
}

static void paste(const Document *d)
{
	if (!OpenClipboard(window)) return;
	HANDLE h = GetClipboardData(CF_UNICODETEXT);
	const wchar_t *src = h ? GlobalLock(h) : NULL;
	wchar_t *text = NULL;
	int n = 0;
	if (src) {
		size_t limit = GlobalSize(h)/sizeof(*src);
		if (d != &doc && limit > MAX_PATH) limit = MAX_PATH;
		size_t len = wcsnlen(src, limit);
		if (len <= max_units) text = malloc((2*len+1)*sizeof(*text));
		if (text) {
			for (size_t i = 0; i < len; ++i) {
				wchar_t c = src[i];
				if (c == '\r' || c == '\n') {
					if (c == '\r' && i+1 < len && src[i+1] == '\n') ++i;
					if (d->crlf) text[n++] = '\r';
					text[n++] = '\n';
				} else if (IS_HIGH_SURROGATE(c) && i+1 < len && IS_LOW_SURROGATE(src[i+1])) {
					text[n++] = c;
					text[n++] = src[++i];
				} else text[n++] = (IS_HIGH_SURROGATE(c) || IS_LOW_SURROGATE(c)) ? 0xfffd : c;
			}
		}
		GlobalUnlock(h);
	}
	CloseClipboard();
	if (n) edit(text, n, 0);
	else if (src && !text) report(ERROR_OUTOFMEMORY);
	free(text);
}

#include "python_snippets.h"

static int hovered_identifier(void)
{
	POINT mouse;
	if (!GetCursorPos(&mouse) || WindowFromPoint(mouse) != window || !ScreenToClient(window,&mouse))
		return -1;
	int x = mouse.x-text_origin(), y = mouse.y-tab_height()-pad;
	if (diff.count && mouse.x >= client_width/2) return -1;
	if (x < 0 || y < 0) return -1;
	int row = top+y/gpu.ch;
	if (row < 0 || row >= doc.count) return -1;
	int pos = text_position(row,left+x/gpu.cw);
	return c_identifier(doc.text[pos]) ? pos : -1;
}

static void go_to_definition(int hover)
{
	cancel_search();
	if (!identifier_at(&doc,doc.cursor,definition.name) &&
		(hover < 0 || !identifier_at(&doc,hover,definition.name))) return;
	definition.document = document_id;
	definition.revision = doc.revision;
	definition.cursor = doc.cursor;
	pending_search = TRUE;
	poll_search();
}

static void update_layout(int width, int height)
{
	rows = max(1,(height-tab_height()-2*pad)/gpu.ch);
	client_width = width;
	update_scroll_limits();
	if (diff_active) reveal_diff(FALSE);
	else diff_follow_top = INT_MIN;
	if (palette) select_result(selected);
	redraw();
}

static UINT hint_key;

enum { scope_up = 256, same_indent_up, same_indent_down }; // Outside the Win32 virtual key range.
static void navigate_carets(int key, BOOL ctrl, BOOL shift);

static void command(int id)
{
	Document *d = active_document();
	if (diff_active) {
		switch (id) {
		case cmd_save: case cmd_as: case cmd_snippet: case cmd_python: case cmd_find_replace:
		case cmd_next_match: case cmd_skip_match: case cmd_line_cursors: case cmd_bookmark:
		case cmd_function_start: case cmd_definition: case cmd_hints: return;
		case cmd_cut: case cmd_paste: case cmd_delete_line: case cmd_undo: case cmd_redo:
			if (d == &diff.buffer) return;
			break;
		}
	}
	switch (id) {
	case cmd_palette: show_palette(action_palette); break;
	case cmd_focus_left:
		if (diff_active) {
			focus_diff(FALSE);
			reveal();
		}
		break;
	case cmd_focus_right:
		if (diff.count && !diff_active) {
			focus_diff(TRUE);
			reveal_diff(FALSE);
		}
		break;
	case cmd_git_diff:
		if (!diff_mode && !git_directory(path)) break;
		diff_mode = !diff_mode;
		refresh_diff();
		title();
		break;
	case cmd_prev_tab: case cmd_next_tab: cycle_tab(id == cmd_prev_tab ? -1 : 1); break;
	case cmd_hints:
		if (!hints_held && !*definition.name && (!*path || c_source(path))) {
			hints_held = TRUE;
			hints.last = -1;
			update_hints();
		}
		break;
	case cmd_font_larger: case cmd_font_smaller: {
		int size = gpu.font_size+(id == cmd_font_larger ? 1 : -1);
		if (size < min_font_size || size > max_font_size) return;
		RECT client;
		if (!GetClientRect(window,&client)) return;
		int row = row_of(&doc,doc.cursor);
		BOOL visible = row >= top && row < top+rows;
		if (!set_font_size(window,size)) {
			MessageBoxW(window,L"Could not change the font size.",L"tkeditor",MB_ICONERROR);
			return;
		}
		update_layout(client.right,client.bottom);
		title();
		if (visible && !diff_active) reveal();
		break;
	}
	case cmd_open:
		if (*root) show_palette(file_palette);
		else { close_palette(); change_document(open_existing, NULL); }
		break;
	case cmd_global_settings: case cmd_local_settings: {
		BOOL local = id == cmd_local_settings;
		const wchar_t *file = settings_files[local && !shared_settings].file;
		if (local && !*root)
			MessageBoxW(window, L"Launch the editor with a file or directory to use local settings.",
				L"Open Local Settings", MB_OK | MB_ICONINFORMATION);
		else if (!*file) report(ERROR_BAD_PATHNAME);
		else if (GetFileAttributesW(file) == INVALID_FILE_ATTRIBUTES) {
			DWORD error = GetLastError();
			if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
				MessageBoxW(window, local ? L"Local settings not found." : L"Global settings not found.",
					L"tkeditor", MB_OK | MB_ICONINFORMATION);
			else report(error);
		} else change_document(open_existing, file);
		break;
	}
	case cmd_line: show_palette(line_palette); break;
	case cmd_function_start: jump_to_function(function_jump_target(),FALSE); break;
	case cmd_scope_up:
		if (!palette) navigate_carets(scope_up,FALSE,FALSE);
		break;
	case cmd_indent_up: case cmd_indent_down:
		if (!palette) navigate_carets(id == cmd_indent_up ? same_indent_up : same_indent_down,FALSE,FALSE);
		break;
	case cmd_find: show_palette(find_palette); break;
	case cmd_find_replace: show_palette(replace_palette); break;
	case cmd_find_next: case cmd_find_previous:
		end_replace();
		if (finder.pattern) find_in_document(id == cmd_find_previous);
		else show_palette(find_palette);
		break;
	case cmd_search: show_palette(search_palette); break;
	case cmd_symbols: show_palette(symbol_palette); break;
	case cmd_switch_header_source: switch_header_source(); break;
	case cmd_definition: go_to_definition(hovered_identifier()); break;
	case cmd_back: case cmd_forward:
		if (d == &doc) navigate_history(id == cmd_back ? -1 : 1);
		break;
	case cmd_bookmark: toggle_bookmark(); break;
	case cmd_next_bookmark: next_bookmark(); break;
	case cmd_snippet: show_palette(snippet_palette); break;
	case cmd_python: show_palette(python_palette); break;
	case cmd_exit: SendMessageW(window, WM_CLOSE, 0, 0); break;
	case cmd_new: change_document(new_buffer, NULL); break;
	case cmd_close: close_tab(active_tab); break;
	case cmd_reopen: reopen_closed(); break;
	case cmd_save: case cmd_as: save_document(id == cmd_as); break;
	case cmd_line_cursors: line_cursors(); break;
	case cmd_cursor_above: case cmd_cursor_below:
		if (d == &doc) add_vertical_caret(id == cmd_cursor_above ? -1 : 1);
		break;
	case cmd_quick_swap: if (d == &doc) edit(NULL,0,quick_swap); break;
	case cmd_unindent:
		if (d == &doc) {
			if (!edit_whitespace(unindent_lines)) report(ERROR_OUTOFMEMORY);
			else reveal();
		}
		break;
	case cmd_toggle_comment:
	case cmd_move_up: case cmd_move_down: case cmd_duplicate_up: case cmd_duplicate_down:
		if (d == &doc) edit_lines(id);
		break;
	case cmd_next_match: case cmd_skip_match: select_occurrence(id == cmd_skip_match); break;
	case cmd_delete_line:
		end_snippet();
		edit(NULL, 0, delete_line);
		break;
	case cmd_cut: case cmd_copy:
		if (copy_selection(d) && id == cmd_cut) edit(NULL, 0, 0);
		break;
	case cmd_paste: paste(d); break;
	case cmd_all:
		d->anchor = 0;
		if (d == &diff.buffer) diff_goal = -1;
		if (d == &doc) goal = -1;
		move_caret(d, d->length, TRUE);
		break;
	case cmd_undo: case cmd_redo:
		if (d == &doc) document_history(id == cmd_redo);
		else {
			history(d, id == cmd_redo);
			text_changed(d);
		}
		break;
	}
}

static int scope_indent(const Document *d, int row)
{
	int first = first_nonblank(d,row);
	if (first >= 0) return column_in_row(d,row,first);

	// A blank gap belongs to the deeper of its two neighbors.
	int level = 0;
	for (int step = -1; step <= 1; step += 2) {
		for (int i = row+step; i >= 0 && i < d->count; i += step) {
			first = first_nonblank(d,i);
			if (first < 0) continue;
			int indent = column_in_row(d,i,first);
			level = max(level,indent);
			break;
		}
	}
	return level;
}

static BOOL navigate(Document *d, Caret *caret, int key, BOOL ctrl, BOOL shift)
{
	int p = caret->pos, row = row_of(d,p);
	BOOL select = !shift && caret->anchor != p;
	int delta = 0;
	switch (key) {
	case VK_LEFT:
		if (select) p = min(p,caret->anchor);
		else p = ctrl ? word_boundary(d, p, TRUE) : previous(d,p);
		break;
	case VK_RIGHT:
		if (select) p = max(p,caret->anchor);
		else p = ctrl ? word_boundary(d, p, FALSE) : following(d,p);
		break;
	case VK_HOME: {
		if (ctrl || d != panel_document()) { p = 0; break; }
		int first = first_nonblank(d, row);
		p = first < 0 || p == first ? d->lines[row] : first;
		break;
	}
	case VK_END: p = ctrl ? d->length : line_end(d,row); break;
	case scope_up: case same_indent_up: case VK_UP: delta = -1; break;
	case same_indent_down: case VK_DOWN: delta = 1; break;
	case VK_PRIOR: delta = -rows; break;
	case VK_NEXT: delta = rows; break;
	default: return FALSE;
	}
	if (delta) {
		if (caret->goal < 0) caret->goal = column_in_row(d,row,p);
		int target = row+delta;
		if (key == scope_up || key == same_indent_up || key == same_indent_down) {
			assert(d == panel_document());
			int level = key == scope_up ? scope_indent(d,row) :
				column_in_row(d,row,d->lines[row]+indentation_at(d,row,p));
			if (key == scope_up && !level) return TRUE;
			for (; target >= 0 && target < d->count; target += delta) {
				int first = first_nonblank(d,target);
				if (first < 0) continue;
				int indent = column_in_row(d,target,first);
				if (key == scope_up ? indent < level : indent == level) break;
			}
			if (target < 0 || target >= d->count) return TRUE;
		} else if (d == &diff.buffer && ctrl && (key == VK_UP || key == VK_DOWN)) {
			int hunk = diff.lines[row].hunk;
			if (delta < 0) target = row == hunk && row ? diff.lines[row-1].hunk : hunk;
			else while (target < d->count && diff.lines[target].hunk == hunk) ++target;
		} else if (ctrl && (key == VK_UP || key == VK_DOWN) && target >= 0 && target < d->count) {
			BOOL blank = blank_line(d, target);
			do { target += delta; }
			while (target >= 0 && target < d->count && blank_line(d, target) == blank);
		}
		p = position_at(d, target, caret->goal);
	} else caret->goal = -1;
	caret->pos = p;
	if (!shift) caret->anchor = p;
	return TRUE;
}

static void key_down(int key)
{
	BOOL ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
	switch (key) {
	case VK_ESCAPE:
		if (finder.current) { finder.current = 0; redraw(); }
		if (!hint_key) hide_hints();
		if (!diff_active && (caret_count || snippet.count)) {
			single_cursor();
			end_snippet();
			redraw();
		}
		return;
	case VK_BACK: edit(NULL, 0, ctrl ? delete_word_left : -1); return;
	case VK_DELETE: edit(NULL, 0, ctrl ? delete_word_right : 1); return;
	}
	navigate_carets(key,ctrl,shift);
}

static void navigate_carets(int key, BOOL ctrl, BOOL shift)
{
	Document *d = active_document();
	if (d == &doc && caret_count) {
		for (int i = 0; i < caret_count; ++i)
			if (!navigate(d,carets+i,key,ctrl,shift)) return;
		merge_carets();
		reveal();
	} else {
		Caret c = {d->anchor,d->cursor,d == &diff.buffer ? diff_goal : goal};
		if (!navigate(d,&c,key,ctrl,shift)) return;
		if (d == &doc) goal = c.goal;
		if (d == &diff.buffer) diff_goal = c.goal;
		move_caret(d,c.pos,shift);
	}
}

static int bound_command(UINT hotkey)
{
	if (LOWORD(hotkey) >= 256) return 0;
	int id = bound[HIWORD(hotkey)][LOWORD(hotkey)];
	if (id == cmd_unindent && snippet.count && hotkey == MAKELONG(VK_TAB,MOD_SHIFT)) return 0;
	if (palette) {
		switch (id) {
		case cmd_delete_line: return cmd_cut;
		case cmd_unindent: case cmd_toggle_comment: case cmd_quick_swap: case cmd_function_start: return 0;
		case cmd_scope_up: case cmd_indent_up: case cmd_indent_down: return 0;
		case cmd_git_diff: case cmd_focus_left: case cmd_focus_right:
		case cmd_hints: case cmd_back: case cmd_forward: case cmd_prev_tab: case cmd_next_tab:
		case cmd_bookmark: case cmd_next_bookmark: case cmd_definition: case cmd_switch_header_source:
		case cmd_next_match: case cmd_skip_match: case cmd_cursor_above: case cmd_cursor_below:
		case cmd_move_up: case cmd_move_down: case cmd_duplicate_up: case cmd_duplicate_down:
		case cmd_find_next: case cmd_find_previous: return 0;
		}
	}
	return id;
}

static BOOL repeat_command(int id)
{
	switch (id) {
	case cmd_scope_up: case cmd_indent_up: case cmd_indent_down:
	case cmd_back: case cmd_forward: case cmd_prev_tab: case cmd_next_tab:
	case cmd_move_up: case cmd_move_down: case cmd_duplicate_up: case cmd_duplicate_down:
	case cmd_font_larger: case cmd_font_smaller: case cmd_cursor_above: case cmd_cursor_below:
	case cmd_find_next: case cmd_find_previous: case cmd_next_match: case cmd_skip_match:
	case cmd_unindent: case cmd_delete_line: case cmd_paste: case cmd_undo: case cmd_redo: return TRUE;
	}
	return FALSE;
}

static LRESULT handle_message(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
	static wchar_t high;
	static int wheel;
	if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
		UINT key = current_hotkey((UINT)w);
		int id = bound_command(key);
		BOOL ctrl = (HIWORD(key) & ~MOD_SHIFT) == MOD_CONTROL;
		BOOL backward = w == VK_TAB && (HIWORD(key) & MOD_SHIFT);
		if (palette == tab_palette) {
			if (w == VK_ESCAPE) close_palette();
			else if (ctrl && (w == VK_TAB || w == VK_UP || w == VK_DOWN))
				select_result((selected+(backward || w == VK_UP ? results-1 : 1))%results);
			return 0;
		}
		if (!id && ctrl && w == VK_TAB) {
			show_palette(tab_palette);
			if (palette == tab_palette && backward) select_result(results-2);
			return 0;
		}
		if (id) {
			if ((l & (1L<<30)) && !repeat_command(id)) return 0;
			if (id == cmd_line_cursors && palette) close_palette();
			if (id == cmd_hints) hint_key = (UINT)w;
			command(id);
			return 0;
		}
	}
	switch (msg) {
	case WM_SYSCOMMAND:
		// Block menu activation regardless of which key or mouse gesture requested it.
		if ((w & 0xfff0) == SC_KEYMENU || (w & 0xfff0) == SC_MOUSEMENU) return 0;
		break;
	case WM_NCLBUTTONDOWN:
		if (w == HTSYSMENU) return 0;
		break;
	case WM_CONTEXTMENU:
		return 0;
	case WM_SYSKEYDOWN:
		// Unbound Alt combinations must not trigger Windows menu or close commands.
		return 0;
	case WM_SYSKEYUP: case WM_KEYUP:
		if (w == VK_CONTROL && palette == tab_palette) { accept_result(selected); return 0; }
		if (w == hint_key) { hint_key = 0; hide_hints(); return 0; }
		break;
	case WM_KEYDOWN:
		if (replacing.remaining) {
			if (w == VK_ESCAPE) { end_replace(); return 0; }
			if (w == VK_UP || w == VK_DOWN) {
				select_replacement(w == VK_UP ? -1 : 1);
				return 0;
			}
		}
		if (!palette || !palette_key((int)w)) key_down((int)w);
		return 0;
	case WM_CHAR: {
		if (palette == tab_palette || (diff_active && !palette)) return 0;
		wchar_t c = (wchar_t)w;
		wchar_t pair[] = {high, c};
		high = 0;
		if (IS_HIGH_SURROGATE(c)) high = c;
		else if (IS_LOW_SURROGATE(c)) { if (pair[0]) edit(pair, 2, 0); }
		else if (c == '\r' && replacing.remaining) replace_current();
		else if (c == '\t' && palette == replace_palette) return 0;
		else if (c == '\r' && palette) accept_result(selected);
		else if (c == '\r') edit(NULL,0,newline);
		else if (c == '\t' && !palette && snippet.count) jump_stop(GetKeyState(VK_SHIFT) < 0);
		else if (c == '\t' && !palette && multiline_selection()) {
			if (!edit_whitespace(indent_lines)) report(ERROR_OUTOFMEMORY);
			else reveal();
		}
		else if (c == '\t' || (c >= 32 && c != 127)) edit(&c, 1, 0);
		return 0;
	}
	case WM_LBUTTONDOWN:
	case WM_MOUSEMOVE: {
		BOOL down = msg == WM_LBUTTONDOWN;
		if (!down && GetCapture() != hwnd) break;
		int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
		int row, offset;
		if (palette) {
			Layout p = palette_layout();
			if (down && (x < p.x || x >= p.x+p.w || y < p.y || y >= p.y+p.h)) {
				close_palette();
				return 0;
			}
			if (down && y >= p.list) {
				if (find_dialog()) {
					int width = find_button_width(p), dx = x-p.x-pad;
					if (y < p.list+p.row && dx >= 0 && width > 0) {
						int button = dx/width;
						if (button < 3) toggle_find(1u<<button);
						else if (button == 3 && palette == replace_palette) toggle_replace_scope();
					}
					return 0;
				}
				if (results > p.visible && x >= p.x+p.w-pad) return 0;
				if (y < p.list+p.visible*p.row) {
					int hit = first_result+(y-p.list)/p.row;
					if (hit >= results) return 0;
					if (search_dialog() || palette == tab_palette) select_result(hit);
					else accept_result(hit);
				}
				return 0;
			}
			if (palette == tab_palette) return 0;
			if (down && search_dialog() && y >= p.list-p.row) {
				toggle_search_mode();
				return 0;
			}
			if (down && palette == replace_palette) focus_replacement(y >= p.y+2*pad+p.row+pad/2);
			x -= p.x+2*pad;
			Document *input = active_document();
			offset = scroll_input(input,p.cells,column_of(input,input->cursor));
			row = 0;
		} else {
			if (down && y < tab_height()) {
				if (x >= find_banner(client_width,FALSE)) return 0;
				int size = tab_size(), index = first_tab+x/size;
				if (index < tab_count && (index-first_tab+1)*size <= client_width) activate_tab(index);
				return 0;
			}
			int view = top;
			if (down) focus_diff(diff.count && x >= client_width/2);
			if (!diff_active && diff.count) x = min(x,client_width/2-1);
			x -= diff_active ? diff_origin(client_width) : text_origin();
			y -= tab_height()+pad;
			if (!diff_active && down && y < gpu.ch) {
				int caret_row = row_of(&doc,doc.cursor);
				int begin = pinned_header(caret_row,top);
				if (caret_row > top && begin >= 0) {
					jump_to_function(begin,w & MK_SHIFT);
					return 0;
				}
			}
			offset = diff_active ? diff_left : left;
			row = diff_active ? diff_row_at(y) : view + (y < 0 ? -1 : y/gpu.ch);
			if (diff_active) diff_goal = -1;
			else goal = -1;
		}
		if (down) { SetFocus(hwnd); SetCapture(hwnd); }
		int col = offset + (x < 0 ? -1 : (x+gpu.cw/2)/gpu.cw);
		Document *d = active_document();
		move_caret(d,d == &doc ? text_position(row,col) : position_at(d,row,col),!down || (w & MK_SHIFT));
		return 0;
	}
	case WM_LBUTTONUP: if (GetCapture() == hwnd) ReleaseCapture(); return 0;
	case WM_MOUSEWHEEL: {
		wheel += GET_WHEEL_DELTA_WPARAM(w);
		if (palette) {
			select_result(selected-3*(wheel/WHEEL_DELTA));
			wheel %= WHEEL_DELTA;
			return 0;
		}
		POINT mouse = {GET_X_LPARAM(l),GET_Y_LPARAM(l)};
		ScreenToClient(hwnd,&mouse);
		if (mouse.y >= 0 && mouse.y < tab_height()) {
			if (wheel/WHEEL_DELTA) cycle_tab(-wheel/WHEEL_DELTA);
			wheel %= WHEEL_DELTA;
			return 0;
		}
		int step = -3*(wheel/WHEEL_DELTA);
		wheel %= WHEEL_DELTA;
		if (diff.count && mouse.x >= client_width/2) {
			int next = max(0,min(diff_top+step,diff_start(diff.count-1,rows-1)));
			if (next != diff_top) {
				diff_top = next;
				if (diff_active) center_change(min(diff.count-1,diff_row_at(rows*gpu.ch/2)),
					column_of(&diff.buffer,diff.buffer.cursor));
				diff_follow_top = top;
			}
		} else top = max(-first_slot,min(top+step,doc.count-1-last_slot));
		redraw();
		return 0;
	}
	case WM_ENTERSIZEMOVE: resizing = TRUE; return 0;
	case WM_EXITSIZEMOVE: resizing = FALSE; redraw(); return 0;
	case WM_SIZE:
		if (w == SIZE_MINIMIZED) animating = FALSE;
		if (gpu.cw && w != SIZE_MINIMIZED) {
			update_layout(LOWORD(l),HIWORD(l));
			if (resizing) render_before_blocking();
		}
		return 0;
	case diff_finished: finish_diff(); return 0;
	case WM_SETFOCUS:
		if (diff_mode) refresh_diff();
		if (gpu.cw) reset_blink();
		return 0;
	case WM_KILLFOCUS:
		if (palette == tab_palette) close_palette();
		hint_key = 0; hide_hints(); KillTimer(hwnd, 1); high = 0; redraw(); return 0;
	case search_finished: if (worker) poll_search(); return 0;
	case python_finished: finish_python(); return 0;
	case settings_changed:
		if (w == 1 || w == 2) settings_files[w-1].dirty = TRUE;
		check_settings();
		return 0;
	case WM_TIMER:
		if (w == 4) continue_find_count();
		else if (w == 3) poll_search();
		else if (w == 2) {
			check_document();
			for (int i = 0; i < tab_count; ++i) {
				if (i == active_tab || !*tabs[i].name) continue;
				DWORD attr = GetFileAttributesW(tabs[i].name);
				update_missing(&tabs[i].buffer,attr == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS);
			}
			if (FAILED(gpu.frame_error)) redraw();
		}
		else if (w == 1) { blink = !blink; redraw(); }
		return 0;
	case WM_PAINT:
		ValidateRect(hwnd,NULL);
		redraw();
		return 0;
	case WM_CLOSE: {
		int selected_tab = active_tab; // Save prompts can activate other tabs.
		if (can_exit()) { save_session(selected_tab); save_bookmarks(); DestroyWindow(hwnd); }
		return 0;
	}
	case WM_DESTROY: PostQuitMessage(0); return 0;
	}
	return DefWindowProcW(hwnd, msg, w, l);
}

// A single action can switch tabs and then jump to a search hit. Ignore
// synchronous messages sent along the way and record only the destination.
static LRESULT CALLBACK process(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
	static BOOL handling;
	if (handling || hwnd != window) return handle_message(hwnd,msg,w,l);
	handling = TRUE;
	UINT id = document_id;
	int cursor = doc.cursor;
	unsigned long long revision = doc.revision;
	LRESULT result = handle_message(hwnd,msg,w,l);
	if (finder.current && !match_selected()) {
		end_replace();
		finder.current = 0;
	}
	if (id != document_id || cursor != doc.cursor || revision != doc.revision)
		record_position();
	handling = FALSE;
	return result;
}

static DWORD resolve_launch(const wchar_t *argument, wchar_t *file)
{
	file[0] = root[0] = 0;
	if (!argument) return ERROR_SUCCESS;
	if (!*argument) return ERROR_BAD_PATHNAME;
	wchar_t directory[MAX_PATH], *leaf;
	DWORD length = GetFullPathNameW(argument, MAX_PATH, directory, &leaf);
	if (!length) return GetLastError();
	if (length >= MAX_PATH) return ERROR_FILENAME_EXCED_RANGE;
	DWORD attributes = GetFileAttributesW(directory);
	if (attributes == INVALID_FILE_ATTRIBUTES) return GetLastError();
	if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
		if (!leaf) return ERROR_BAD_PATHNAME;
		wcscpy_s(file,MAX_PATH,directory);
		*leaf = 0; // Keep the separator for files at a drive root.
	}
	if (!SetCurrentDirectoryW(directory)) return GetLastError();
	length = GetCurrentDirectoryW(MAX_PATH,root);
	if (!length) return GetLastError();
	if (length >= MAX_PATH) return ERROR_FILENAME_EXCED_RANGE;
	return ERROR_SUCCESS;
}

static DWORD parse_launch(const wchar_t *line, wchar_t *file)
{
	int argc;
	wchar_t **argv = CommandLineToArgvW(line, &argc);
	if (!argv) return GetLastError();
	DWORD error = argc > 2 ? ERROR_BAD_ARGUMENTS : resolve_launch(argc == 2 ? argv[1] : NULL,file);
	LocalFree(argv);
	return error;
}

static void dispatch_editor_message(MSG *msg)
{
	BOOL key = msg->hwnd == window && (msg->message == WM_KEYDOWN || msg->message == WM_SYSKEYDOWN);
	BOOL translate = TRUE;
	if (key) {
		UINT hotkey = current_hotkey((UINT)msg->wParam);
		const Snippet *script = palette || diff_active ? NULL : python_binding(hotkey);
		if (script) {
			if (!(msg->lParam & (1L<<30))) run_python(script);
			return;
		}
		// Unbound Ctrl+Alt combinations still need translation for AltGr.
		UINT mods = HIWORD(hotkey);
		translate = !bound_command(hotkey) && (!(mods & MOD_CONTROL) || (mods & MOD_ALT));
	}
	if (translate) TranslateMessage(msg);
	DispatchMessageW(msg);
}

static int editor_loop(void)
{
	for (;;) {
		// Bound message processing so continuous input cannot starve the renderer.
		MSG msg;
		for (int i = 0; i < 128 && PeekMessageW(&msg,NULL,0,0,PM_REMOVE); ++i) {
			if (msg.message == WM_QUIT) return (int)msg.wParam;
			dispatch_editor_message(&msg);
		}
		BOOL draw = needs_redraw || animating;
		if (draw && frame_ready) {
			render_frame();
			continue;
		}
		// While idle only input and background work wake us. Pump messages
		// again after DXGI signals so the frame includes the newest input.
		DWORD result = MsgWaitForMultipleObjectsEx(draw ? 1 : 0,&gpu.frame_event,
			INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
		if (result == WAIT_FAILED) { report(GetLastError()); return 1; }
		if (draw && result == WAIT_OBJECT_0) frame_ready = TRUE;
	}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE prev, PWSTR args, int show)
{
	(void)prev; (void)args;
	SetProcessDPIAware();
	wchar_t file[MAX_PATH];
	if (!report(parse_launch(GetCommandLineW(),file))) return 1;
	user_file(recent_path,L"recent.bin");
	user_file(finder.file,L"preferences.ini");
	load_find_options();
	WNDCLASSEXW cls = {.cbSize = sizeof(cls), .lpfnWndProc = process, .hInstance = instance,
		.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1)),
		.hIconSm = LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
			GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED),
		.hCursor = LoadCursorW(NULL, IDC_IBEAM), .lpszClassName = L"tkeditorWindow"};
	if (!RegisterClassExW(&cls) || !init_document(&doc, NULL, 0)) return 1;
	window = CreateWindowW(cls.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
		CW_USEDEFAULT, CW_USEDEFAULT, 1000, 720, NULL, NULL, instance, NULL);
	if (!window || !init_renderer(window)) {
		MessageBoxW(NULL, L"Could not initialize the window or Direct3D 11.", L"tkeditor", MB_ICONERROR);
		shutdown_renderer();
		destroy_document(&doc);
		return 1;
	}
	RECT r;
	GetClientRect(window, &r);
	SendMessageW(window, WM_SIZE, SIZE_RESTORED, MAKELPARAM(r.right,r.bottom));
	if (!load_default_keys()) { report(ERROR_INVALID_DATA); return 1; }
	refresh_bindings();
	init_settings(root);
	if (ensure_global_settings())
		MessageBoxW(window,L"Could not create .tkeditor beside tkeditor.exe. To save global settings, move the executable to a writable folder.",
			L"tkeditor",MB_ICONWARNING);
	if (*root) {
		wchar_t name[MAX_PATH];
		workspace_filename(name,root,L"bookmarks");
		user_file(bookmark_file,name);
		if (*bookmark_file) load_bookmarks();
		workspace_filename(name,root,L"session");
		user_file(session_file,name);
	}
	if (!start_settings_watch(window))
		MessageBoxW(window,L"Could not start settings hot reload.",L"tkeditor",MB_ICONWARNING);
	startup_settings();
	title();
	SetTimer(window, 2, 500, NULL);
	restore_session();
	if (*file) change_document(open_existing,file);
	else if (*root && tab_count == 1 && !*path) command(cmd_open);
	record_position();
	ShowWindow(window, show == SW_SHOWNORMAL || show == SW_SHOWDEFAULT ? SW_SHOWMAXIMIZED : show);
	reveal();
	// Warm up only the interpreter, never execute a snippet on startup.
	for (int i = 0; i < settings[0].snippet_count; ++i) {
		if (!settings[0].snippets[i].python) continue;
		start_python(TRUE);
		break;
	}
	int result = editor_loop();
	stop_settings_watch();
	shutdown_renderer();
	// On exit an active exchange owns the pipes until process teardown.
	if (!python_job.thread) close_python();
	free_rules(&settings[0]);
	free_rules(&settings[1]);
	free(line_colors);
	free(cursor_motion);
	close_palette();
	finish_search();
	end_replace();
	free_find();
	free_tabs();
	return result;
}
