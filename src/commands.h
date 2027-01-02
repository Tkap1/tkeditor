#pragma once

enum { cmd_new = 1, cmd_open, cmd_save, cmd_as, cmd_close, cmd_reopen,
	cmd_undo, cmd_redo, cmd_cut, cmd_copy, cmd_paste, cmd_all, cmd_exit, cmd_line, cmd_snippet,
	cmd_delete_line, cmd_search, cmd_line_cursors, cmd_next_match, cmd_skip_match,
	cmd_find, cmd_find_replace, cmd_find_next, cmd_find_previous, cmd_global_settings, cmd_local_settings, cmd_symbols, cmd_python,
	cmd_switch_header_source, cmd_bookmark, cmd_next_bookmark, cmd_definition, cmd_function_start,
	cmd_duplicate_up, cmd_duplicate_down, cmd_move_up, cmd_move_down, cmd_cursor_above, cmd_cursor_below,
	cmd_back, cmd_forward, cmd_font_larger, cmd_font_smaller, cmd_scope_up, cmd_indent_up, cmd_indent_down,
	cmd_palette, cmd_prev_tab, cmd_next_tab, cmd_hints, cmd_toggle_comment, cmd_quick_swap, cmd_unindent,
	cmd_git_diff, cmd_focus_left, cmd_focus_right, cmd_count };

static const struct {
	int id;
	const wchar_t *name, *internal;
} actions[] = {
	{cmd_open, L"Open File", L"open_file"},
	{cmd_switch_header_source, L"Switch Between Header and Source", L"switch_between_header_and_source"},
	{cmd_find, L"Find", L"find"},
	{cmd_find_replace, L"Find and Replace", L"find_replace"},
	{cmd_find_next, L"Find Next", L"find_next"},
	{cmd_find_previous, L"Find Previous", L"find_previous"},
	{cmd_search, L"Global Search", L"global_search"},
	{cmd_symbols, L"Go to Symbol", L"go_to_symbol"},
	{cmd_definition, L"Go to Definition", L"go_to_definition"},
	{cmd_back, L"Go Back", L"go_back"},
	{cmd_forward, L"Go Forward", L"go_forward"},
	{cmd_font_larger, L"Increase Font Size", L"increase_font_size"},
	{cmd_font_smaller, L"Decrease Font Size", L"decrease_font_size"},
	{cmd_line, L"Go to Line", L"go_to_line"},
	{cmd_function_start, L"Go to Function Start", L"go_to_function_start"},
	{cmd_scope_up, L"Go Up One Scope", L"scope_up"},
	{cmd_indent_up, L"Same Indent Up", L"same_indent_up"},
	{cmd_indent_down, L"Same Indent Down", L"same_indent_down"},
	{cmd_bookmark, L"Toggle Line Bookmark", L"toggle_line_bookmark"},
	{cmd_next_bookmark, L"Next Bookmark", L"next_bookmark"},
	{cmd_snippet, L"Insert Snippet", L"insert_snippet"},
	{cmd_python, L"Run Python Snippet", L"run_python_snippet"},
	{cmd_new, L"New File", L"new_file"},
	{cmd_save, L"Save", L"save"},
	{cmd_as, L"Save As", L"save_as"},
	{cmd_close, L"Close File", L"close_file"},
	{cmd_reopen, L"Reopen Closed File", L"reopen_closed_file"},
	{cmd_global_settings, L"Open Global Settings", L"open_global_settings"},
	{cmd_local_settings, L"Open Local Settings", L"open_local_settings"},
	{cmd_undo, L"Undo", L"undo"},
	{cmd_redo, L"Redo", L"redo"},
	{cmd_delete_line, L"Delete Line", L"delete_line"},
	{cmd_quick_swap, L"Quick Swap", L"quick_swap"},
	{cmd_toggle_comment, L"Toggle Line Comment", L"toggle_line_comment"},
	{cmd_unindent, L"Unindent", L"unindent"},
	{cmd_move_up, L"Move Line Up", L"move_line_up"},
	{cmd_move_down, L"Move Line Down", L"move_line_down"},
	{cmd_duplicate_up, L"Duplicate Line Above", L"duplicate_line_above"},
	{cmd_duplicate_down, L"Duplicate Line Below", L"duplicate_line_below"},
	{cmd_line_cursors, L"Add Cursors to Line Ends", L"add_cursors_to_line_ends"},
	{cmd_cursor_above, L"Add Cursor Above", L"add_cursor_above"},
	{cmd_cursor_below, L"Add Cursor Below", L"add_cursor_below"},
	{cmd_next_match, L"Add Next Occurrence", L"add_next_occurrence"},
	{cmd_skip_match, L"Skip Current Occurrence", L"skip_current_occurrence"},
	{cmd_cut, L"Cut", L"cut"},
	{cmd_copy, L"Copy", L"copy"},
	{cmd_paste, L"Paste", L"paste"},
	{cmd_all, L"Select All", L"select_all"},
	{cmd_exit, L"Exit", L"exit"},
	{cmd_palette, L"Command Palette", L"command_palette"},
	{cmd_prev_tab, L"Previous Tab", L"previous_tab"},
	{cmd_next_tab, L"Next Tab", L"next_tab"},
	{cmd_hints, L"Show Function Hints", L"show_function_hints"},
	{cmd_git_diff, L"Toggle Git Diff", L"toggle_git_diff"},
	{cmd_focus_left, L"Focus Left Panel", L"focus_left_panel"},
	{cmd_focus_right, L"Focus Right Panel", L"focus_right_panel"},
};

static UINT parse_hotkey(const wchar_t *p)
{
	UINT mods = 0;
	while (*p) {
		UINT mod;
		if (!_wcsnicmp(p,L"Ctrl+",5)) { mod = MOD_CONTROL; p += 5; }
		else if (!_wcsnicmp(p,L"Shift+",6)) { mod = MOD_SHIFT; p += 6; }
		else if (!_wcsnicmp(p,L"Alt+",4)) { mod = MOD_ALT; p += 4; }
		else break;
		if (mods & mod) return 0;
		mods |= mod;
	}
	UINT key = *p;
	if (key >= 'a' && key <= 'z') key -= 'a'-'A';
	if (key == 'F' && p[1] >= '1' && p[1] <= '9') {
		wchar_t *end;
		long n = wcstol(p+1,&end,10);
		if (*end || n > 24) return 0;
		key = VK_F1+n-1;
	} else if (key && !p[1] && ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9'))) {
		if (!(mods & (MOD_CONTROL|MOD_ALT))) return 0;
	} else {
		static const struct { const wchar_t *name; UINT key; } names[] = {
			{L"Left",VK_LEFT}, {L"Right",VK_RIGHT}, {L"Up",VK_UP}, {L"Down",VK_DOWN},
			{L"PageUp",VK_PRIOR}, {L"PageDown",VK_NEXT}, {L"Home",VK_HOME}, {L"End",VK_END},
			{L"Insert",VK_INSERT}, {L"Delete",VK_DELETE}, {L"Backspace",VK_BACK},
			{L"Enter",VK_RETURN}, {L"Tab",VK_TAB}, {L"Escape",VK_ESCAPE}, {L"Space",VK_SPACE},
			{L"NumpadPlus",VK_ADD}, {L"NumpadMinus",VK_SUBTRACT}, {L"NumpadMultiply",VK_MULTIPLY},
			{L"NumpadDivide",VK_DIVIDE}, {L"Plus",VK_OEM_PLUS}, {L"Minus",VK_OEM_MINUS},
			{L"Comma",VK_OEM_COMMA}, {L"Period",VK_OEM_PERIOD}, {L"Slash",VK_OEM_2},
			{L"ç",VK_OEM_2}, {L"Ç",VK_OEM_2}
		};
		key = 0;
		for (int i = 0; i < (int)_countof(names); ++i)
			if (!_wcsicmp(p,names[i].name)) key = names[i].key;
		if (!key) return 0;
	}
	return MAKELONG(key,mods);
}

static UINT current_hotkey(UINT key)
{
	UINT mods = (GetKeyState(VK_CONTROL) < 0 ? MOD_CONTROL : 0) |
		(GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0) | (GetKeyState(VK_MENU) < 0 ? MOD_ALT : 0);
	return MAKELONG(key,mods);
}

typedef struct {
	UINT key[2];
	wchar_t text[2][32];
	int line;
} Binding;

typedef struct {
	Binding items[cmd_count];
} Keymap;

static Keymap defaults;
static BYTE bound[8][256];
static wchar_t shortcuts[cmd_count][66];

static int command_id(const wchar_t *name)
{
	for (int i = 0; i < (int)_countof(actions); ++i)
		if (!wcscmp(name,actions[i].internal)) return actions[i].id;
	return 0;
}

static wchar_t *spaces(wchar_t *p);

static BOOL bind_keys(Keymap *map, int id, wchar_t *p, int line)
{
	Binding *b = &map->items[id];
	*b = (Binding){.line = line};
	if (!wcsncmp(p,L"null",4)) p = spaces(p+4);
	else {
		if (*p++ != '"') return FALSE;
		wchar_t *end = wcschr(p,'"');
		if (!end) return FALSE;
		*end = 0;
		for (int i = 0;; ++i) {
			if (i >= 2) return FALSE;
			wchar_t *comma = wcschr(p,',');
			if (comma) *comma = 0;
			p = spaces(p);
			if (wcslen(p) >= _countof(b->text[i])) return FALSE;
			UINT key = id == cmd_hints && !_wcsicmp(p,L"Alt") ? MAKELONG(VK_MENU,MOD_ALT) : parse_hotkey(p);
			if (!key || (i && key == b->key[0])) return FALSE;
			b->key[i] = key;
			wcscpy_s(b->text[i],_countof(b->text[i]),p);
			if (!comma) break;
			p = comma+1;
		}
		p = spaces(end+1);
	}
	return *p++ == ';' && !*spaces(p);
}
