#pragma once
#include "files.h"
#include "commands.h"
#include "index.h"
#include <icu.h>
#include <float.h>
#pragma comment(lib, "icu.lib")

enum { default_ink = RGB(224,229,237), default_background = RGB(19,22,28), default_cursor = RGB(118,216,232) };
static UINT foreground_color = default_ink, background_color = default_background, cursor_color = default_cursor;

typedef struct {
	URegularExpression *regex;
	UINT color;
} ColorRule;

typedef struct {
	wchar_t *name, *body;
	wchar_t *shortcut;
	UINT hotkey;
	int hotkey_line;
	BOOL python, local;
} Snippet;

typedef struct {
	UINT value;
	BOOL set;
} TextColor;

typedef struct {
	TextColor foreground, background, cursor, string, comment;
} ColorSettings;

static UINT color_setting(TextColor global, TextColor local, UINT fallback)
{
	TextColor c = local.set ? local : global;
	return c.set && c.value != CLR_INVALID ? c.value : fallback;
}

typedef struct {
	double value;
	BOOL set;
} NumberSetting;

static double number_setting(NumberSetting global, NumberSetting local, double fallback)
{
	return local.set ? local.value : global.set ? global.value : fallback;
}

typedef struct {
	int line[2]; // global, local
	wchar_t message[224];
} InheritedConflict;

typedef enum { setting_inherit, setting_on, setting_off } BoolSetting;

static BOOL enabled_setting(BoolSetting global, BoolSetting local)
{
	return (local ? local : global) != setting_off;
}

typedef struct {
	wchar_t file[MAX_PATH];
	FILETIME modified;
	DWORD size;
	BOOL present, dirty;
	Keymap keys;
	int *conflicts, conflict_rows;
	InheritedConflict *inherited;
	int inherited_count;
	int error_line, count, indentation_display_size;
	BoolSetting extend_comments, show_line_numbers, show_function_header;
	NumberSetting scroll_offset, cursor_smoothness, cursor_trail_duration, scroll_smoothness, closing_brace_min_lines;
	ColorRule *rules;
	ColorSettings colors;
	URegularExpression **symbols;
	int symbol_count;
	Blacklist blacklist;
	wchar_t **swaps;
	int swap_count;
	Snippet *snippets;
	int snippet_count;
} Settings;

static Settings settings[2]; // executable, then launch directory
#include "settings_watch.h"

static BOOL has_later_snippet(const Settings *s, int start, const Snippet *item)
{
	for (int i = start; i < s->snippet_count; ++i) {
		const Snippet *next = &s->snippets[i];
		if (next->python == item->python && !wcscmp(next->name,item->name)) return TRUE;
	}
	return FALSE;
}

// Use the same winning definition for both the picker and its hotkey.
static BOOL overridden_snippet(int layer, int index)
{
	const Snippet *item = &settings[layer].snippets[index];
	for (int k = layer; k < 2; ++k) {
		if (has_later_snippet(&settings[k],k == layer ? index+1 : 0,item)) return TRUE;
	}
	return FALSE;
}

static BOOL shared_settings;
static BOOL extend_comments = TRUE;
static BOOL show_line_numbers = TRUE;
static BOOL show_function_header = TRUE;
static int closing_brace_min_lines;
static UINT *line_colors;
static int color_capacity;

static const Snippet *python_binding(UINT key)
{
	for (int layer = 1; layer >= 0; --layer) {
		for (int i = settings[layer].snippet_count-1; i >= 0; --i) {
			const Snippet *item = &settings[layer].snippets[i];
			if (item->hotkey == key && !overridden_snippet(layer,i)) return item;
		}
	}
	return NULL;
}

// Replace a command's entire binding in the highest layer that mentions it.
// Each layer has already been checked for duplicate shortcuts.
static void refresh_bindings(void)
{
	const Keymap *maps[] = {&defaults,&settings[0].keys,&settings[1].keys};
	const Binding *chosen[cmd_count] = {0};
	int layer[cmd_count] = {0};
	memset(bound,0,sizeof(bound));
	memset(shortcuts,0,sizeof(shortcuts));
	for (int id = 1; id < cmd_count; ++id) {
		for (int i = 1; i <= 2; ++i)
			if (maps[i]->items[id].line) layer[id] = i;
		const Binding *b = chosen[id] = &maps[layer[id]]->items[id];
		for (int i = 0; i < 2 && b->key[i]; ++i) {
			UINT k = b->key[i];
			BYTE *slot = &bound[HIWORD(k)][LOWORD(k)];
			int old = *slot;
			if (!old || layer[id] > layer[old]) *slot = (BYTE)id;
		}
	}
	for (int id = 1; id < cmd_count; ++id) {
		const Binding *b = chosen[id];
		for (int i = 0; i < 2 && b->key[i]; ++i) {
			UINT k = b->key[i];
			if (bound[HIWORD(k)][LOWORD(k)] != id || python_binding(k)) continue;
			if (*shortcuts[id]) wcscat_s(shortcuts[id],_countof(shortcuts[id]),L", ");
			wcscat_s(shortcuts[id],_countof(shortcuts[id]),b->text[i]);
		}
	}
}

static void clear_conflicts(Settings *s)
{
	free(s->conflicts);
	s->conflicts = NULL;
	s->conflict_rows = 0;
	free(s->inherited);
	s->inherited = NULL;
	s->inherited_count = 0;
}

static void free_rules(Settings *s)
{
	clear_conflicts(s);
	for (int i = 0; i < s->snippet_count; ++i) {
		free(s->snippets[i].name);
		free(s->snippets[i].body);
		free(s->snippets[i].shortcut);
	}
	free(s->snippets);
	s->snippets = NULL;
	s->snippet_count = 0;
	for (int i = 0; i < s->count; ++i) uregex_close(s->rules[i].regex);
	free(s->rules);
	s->rules = NULL;
	s->count = 0;
	s->colors = (ColorSettings){0};
	for (int i = 0; i < s->symbol_count; ++i) uregex_close(s->symbols[i]);
	free(s->symbols);
	s->symbols = NULL;
	s->symbol_count = 0;
	free_blacklist(&s->blacklist);
	for (int i = 0; i < s->swap_count; ++i) free(s->swaps[i]);
	free(s->swaps);
	s->swaps = NULL;
	s->swap_count = 0;
	s->keys = (Keymap){0};
	s->indentation_display_size = 0;
	s->extend_comments = s->show_line_numbers = s->show_function_header = setting_inherit;
	s->scroll_offset = s->cursor_smoothness = s->cursor_trail_duration = s->scroll_smoothness = (NumberSetting){0};
	s->closing_brace_min_lines = (NumberSetting){0};
}

static wchar_t *spaces(wchar_t *p)
{
	while (*p == ' ' || *p == '\t') ++p;
	return p;
}

static URegularExpression *compile_regex(const wchar_t *pattern, int length, UINT flags)
{
	UErrorCode status = U_ZERO_ERROR;
	URegularExpression *regex = uregex_open(pattern, length, flags, NULL, &status);
	if (U_FAILURE(status)) return NULL;
	uregex_setTimeLimit(regex, 10, &status);
	uregex_setStackLimit(regex, 256*1024, &status);
	if (U_FAILURE(status)) { uregex_close(regex); return NULL; }
	return regex;
}

static URegularExpression *parse_pattern(wchar_t **line)
{
	wchar_t *p = *line;
	if (*p++ != '"') return NULL;
	wchar_t *end = wcsrchr(p, '"');
	if (!end || end == p) return NULL;
	*line = spaces(end+1);
	return compile_regex(p, (int)(end-p), 0);
}

static BOOL parse_color(wchar_t *value, UINT *color)
{
	value = spaces(value);
	if (!wcsncmp(value, L"null", 4)) {
		*color = CLR_INVALID; // Resolve null after applying local overrides.
		value += 4;
	} else {
		if (*value++ != '0' || (*value != 'x' && *value != 'X')) return FALSE;
		++value;
		unsigned rgb = 0;
		for (int i = 0; i < 6; ++i) {
			wchar_t c = *value++;
			if (c >= '0' && c <= '9') rgb = rgb*16 + c-'0';
			else if ((c|32) >= 'a' && (c|32) <= 'f') rgb = rgb*16 + (c|32)-'a'+10;
			else return FALSE;
		}
		*color = RGB(rgb>>16, rgb>>8, rgb);
	}
	value = spaces(value);
	if (*value++ != ';' || *spaces(value)) return FALSE;
	return TRUE;
}

static BOOL parse_setting(Settings *s, wchar_t *p, int line)
{
	if (*p == '"') {
		URegularExpression *regex = parse_pattern(&p);
		if (!regex) return FALSE;
		ColorRule *rule = &s->rules[s->count++];
		rule->regex = regex;
		return *p == ':' && parse_color(p+1, &rule->color);
	}
	if (!wcsncmp(p,L"add_symbol",10)) {
		p = spaces(p+10);
		if (*p++ != ':') return FALSE;
		p = spaces(p);
		URegularExpression **rules = realloc(s->symbols,(s->symbol_count+1)*sizeof(*rules));
		if (!rules) return FALSE;
		s->symbols = rules;
		URegularExpression *regex = parse_pattern(&p);
		if (!regex) return FALSE;
		rules[s->symbol_count++] = regex;
		if (*p++ != ';' || *spaces(p)) return FALSE;
		return TRUE;
	}
	wchar_t *key = p;
	p += wcscspn(p,L" \t:");
	wchar_t *end_key = p;
	p = spaces(p);
	if (*p++ != ':') return FALSE;
	*end_key = 0;
	TextColor *color = NULL;
	if (!wcscmp(key,L"foreground_color")) color = &s->colors.foreground;
	else if (!wcscmp(key,L"background_color")) color = &s->colors.background;
	else if (!wcscmp(key,L"cursor_color")) color = &s->colors.cursor;
	else if (!wcscmp(key,L"string")) color = &s->colors.string;
	else if (!wcscmp(key,L"comment")) color = &s->colors.comment;
	if (color) {
		color->set = TRUE;
		return parse_color(p,&color->value);
	}
	p = spaces(p);
	BoolSetting *toggle = NULL;
	if (!wcscmp(key,L"extend_comments")) toggle = &s->extend_comments;
	else if (!wcscmp(key,L"show_line_numbers")) toggle = &s->show_line_numbers;
	else if (!wcscmp(key,L"show_function_header")) toggle = &s->show_function_header;
	if (toggle) {
		if (!wcsncmp(p,L"true",4)) { *toggle = setting_on; p += 4; }
		else if (!wcsncmp(p,L"false",5)) { *toggle = setting_off; p += 5; }
		else return FALSE;
		p = spaces(p);
		return *p == ';' && !*spaces(p+1);
	}
	int id = command_id(key);
	if (id) return bind_keys(&s->keys,id,p,line);
	BOOL folder = !wcscmp(key,L"add_blacklist_folder");
	BOOL swap = !wcscmp(key,L"add_swap");
	if (swap || folder || !wcscmp(key,L"add_blacklist_file")) {
		if (*p++ != '"') return FALSE;
		wchar_t *end = wcschr(p,'"');
		if (!end || end == p) return FALSE;
		*end = 0;
		end = spaces(end+1);
		if (*end++ != ';' || *spaces(end)) return FALSE;
		if (swap) {
			if (!wcschr(p,'|') || *p == '|' || p[wcslen(p)-1] == '|' || wcsstr(p,L"||")) return FALSE;
			wchar_t **groups = realloc(s->swaps,(s->swap_count+1)*sizeof(*groups));
			if (!groups) return FALSE;
			s->swaps = groups;
			groups[s->swap_count] = _wcsdup(p);
			if (!groups[s->swap_count]) return FALSE;
			++s->swap_count;
			return TRUE;
		}
		if (folder && (wcslen(p) >= MAX_PATH || wcspbrk(p,L"\\/"))) return FALSE;
		Blacklist *list = &s->blacklist;
		BlacklistEntry *items = realloc(list->items,(list->count+1)*sizeof(*items));
		if (!items) return FALSE;
		list->items = items;
		BlacklistEntry *item = items+list->count;
		*item = (BlacklistEntry){.folder=folder};
		if (!folder) {
			item->regex = compile_regex(p,-1,UREGEX_CASE_INSENSITIVE);
			if (!item->regex) return FALSE;
		} else wcscpy_s(item->name,MAX_PATH,p);
		++list->count;
		return TRUE;
	}
	NumberSetting *number = NULL;
	if (!wcscmp(key,L"scroll_offset")) number = &s->scroll_offset;
	else if (!wcscmp(key,L"cursor_smoothness")) number = &s->cursor_smoothness;
	else if (!wcscmp(key,L"cursor_trail_duration")) number = &s->cursor_trail_duration;
	else if (!wcscmp(key,L"scroll_smoothness")) number = &s->scroll_smoothness;
	else if (!wcscmp(key,L"closing_brace_min_lines")) number = &s->closing_brace_min_lines;
	else if (wcscmp(key,L"indentation_display_size")) return FALSE;
	if (number) {
		wchar_t *end;
		double value = wcstod(p, &end);
		double limit = number == &s->scroll_offset ? 1 : DBL_MAX;
		if (end == p || !(value >= 0 && value <= limit)) return FALSE;
		if (number == &s->closing_brace_min_lines && (value > INT_MAX || value != (int)value)) return FALSE;
		p = spaces(end);
		if (*p++ != ';' || *spaces(p)) return FALSE;
		*number = (NumberSetting){value,TRUE};
		return TRUE;
	}
	int width = 0;
	while (*p >= '0' && *p <= '9') {
		width = width*10 + (*p++ - '0');
		// Even a maximum-length line of tabs must fit in an int column.
		if (width > INT_MAX/max_units) return FALSE;
	}
	p = spaces(p);
	if (!width || *p++ != ';' || *spaces(p)) return FALSE;
	s->indentation_display_size = width;
	return TRUE;
}

static BOOL parse_snippet(Settings *s, Document *source, int *row, wchar_t *name, BOOL python)
{
	wchar_t *end = wcschr(name, '"');
	if (!end || end == name || end-name >= MAX_PATH) return FALSE;
	*end = 0;
	wchar_t *p = spaces(end+1);
	if (*p++ != ':' || wcscmp(spaces(p), L"\"\"\"")) return FALSE;
	int first = *row+1;
	for (int i = first; i < source->count; ++i) {
		int eol = line_end(source, i);
		p = spaces(source->text+source->lines[i]);
		if (wcsncmp(p, L"\"\"\"", 3)) continue;
		p = spaces(p+3);
		if (*p == ';') p = spaces(p+1);
		if (p != source->text+eol) continue;
		if (i == first) return FALSE;
		source->text[line_end(source, i-1)] = 0;
		Snippet *items = realloc(s->snippets, (s->snippet_count+1)*sizeof(*items));
		if (!items) return FALSE;
		s->snippets = items;
		Snippet *item = &items[s->snippet_count++];
		*item = (Snippet){.python = python};
		item->name = _wcsdup(name);
		item->body = _wcsdup(source->text+source->lines[first]);
		if (!item->name || !item->body) return FALSE;
		if (python && !wcsncmp(item->body,L"# hotkey:",9)) {
			wchar_t *key = spaces(source->text+source->lines[first]+9);
			key[wcscspn(key,L"\r\n")] = 0;
			item->shortcut = _wcsdup(key);
			if (!item->shortcut) return FALSE;
			item->hotkey = parse_hotkey(item->shortcut);
			item->hotkey_line = first+1;
			if (!item->hotkey) { *row = first; return FALSE; }
		}
		*row = i;
		return TRUE;
	}
	return FALSE;
}

static BOOL claim_shortcut(Settings *s, int rows, int owners[8][256], UINT key, int line)
{
	int *owner = &owners[HIWORD(key)][LOWORD(key)];
	if (!*owner) {
		*owner = line;
		return TRUE;
	}
	if (!rows) return FALSE;
	if (!s->conflicts) {
		s->conflicts = calloc(rows,sizeof(int));
		if (!s->conflicts) return FALSE;
		s->conflict_rows = rows;
	}
	s->conflicts[line-1] = *owner;
	s->conflicts[*owner-1] = line;
	return TRUE;
}

// Validate the completed file so a later reassignment or null can free a key.
static int binding_conflicts(Settings *s, int rows, int owners[8][256])
{
	for (int id = 1; id < cmd_count; ++id) {
		const Binding *b = &s->keys.items[id];
		for (int j = 0; j < 2 && b->key[j]; ++j)
			if (!claim_shortcut(s,rows,owners,b->key[j],b->line)) return -1;
	}
	for (int i = 0; i < s->snippet_count; ++i) {
		const Snippet *item = &s->snippets[i];
		if (!item->hotkey || has_later_snippet(s,i+1,item)) continue;
		if (!claim_shortcut(s,rows,owners,item->hotkey,item->hotkey_line)) return -1;
	}
	for (int row = 0; row < min(rows,s->conflict_rows); ++row)
		if (s->conflicts[row]) return row+1;
	return 0;
}

// Local definitions replace the entire command or named script, including null
// bindings. Only the remaining global shortcuts can collide with local ones.
static BOOL report_inherited(Settings *failed, int global_line, int local_line,
	const wchar_t *key, const wchar_t *name, BOOL script)
{
	if (!failed) return FALSE; // Only testing whether the active local file can stay in use.
	InheritedConflict *items = realloc(failed->inherited,(failed->inherited_count+1)*sizeof(*items));
	if (!items) return FALSE;
	failed->inherited = items;
	InheritedConflict *c = &items[failed->inherited_count++];
	c->line[0] = global_line;
	c->line[1] = local_line;
	if (script)
		swprintf_s(c->message,_countof(c->message),
			L"%.32s is used by python_%.80s (global line %d). Change its hotkey or the binding on local line %d.",
			key,name,global_line,local_line);
	else
		swprintf_s(c->message,_countof(c->message),
			L"%s is used by %s (global line %d). Add %s: null; to local .tkeditor to free it for line %d.",
			key,name,global_line,name,local_line);
	return TRUE;
}

static int inherited_conflicts(Settings *global, Settings *local, Settings *failed)
{
	int lines[8][256] = {0};
	// Both files have already passed individual validation.
	if (binding_conflicts(local,0,lines)) return -1;
	for (int i = 0; i < (int)_countof(actions); ++i) {
		int id = actions[i].id;
		if (local->keys.items[id].line) continue;
		const Binding *b = &global->keys.items[id];
		for (int j = 0; j < 2 && b->key[j]; ++j) {
			UINT k = b->key[j];
			int line = lines[HIWORD(k)][LOWORD(k)];
			if (line && !report_inherited(failed,b->line,line,b->text[j],actions[i].internal,FALSE)) return -1;
		}
	}
	for (int i = 0; i < global->snippet_count; ++i) {
		const Snippet *item = &global->snippets[i];
		if (!item->hotkey || has_later_snippet(global,i+1,item) || has_later_snippet(local,0,item)) continue;
		int line = lines[HIWORD(item->hotkey)][LOWORD(item->hotkey)];
		if (line && !report_inherited(failed,item->hotkey_line,line,item->shortcut,item->name,TRUE)) return -1;
	}
	if (!failed || !failed->inherited_count) return 0;
	return failed->inherited[0].line[failed == local];
}

static int parse_rules(Settings *next, Document *source, BOOL local)
{
	int error_line = next->rules ? 0 : -1;
	for (int row = 0; !error_line && row < source->count; ++row) {
		source->text[line_end(source, row)] = 0;
		wchar_t *p = spaces(source->text+source->lines[row]);
		if (!*p || *p == '#') continue;
		BOOL python = !wcsncmp(p,L"\"python_",8);
		if ((python || !wcsncmp(p,L"\"snippet_",9)) && wcsstr(p, L"\"\"\"")) {
			if (!parse_snippet(next,source,&row,p+(python ? 8 : 9),python)) error_line = row+1;
			else next->snippets[next->snippet_count-1].local = local;
		} else if (!parse_setting(next, p,row+1)) error_line = row+1;
	}
	int owners[8][256] = {0};
	return error_line ? error_line : binding_conflicts(next,source->count,owners);
}

// Keep the previous compiled rules until every line in this file is valid.
static BOOL read_settings(Settings *s, Settings *next)
{
	WIN32_FILE_ATTRIBUTE_DATA attr;
	if (!*s->file) return FALSE;
	if (!GetFileAttributesExW(s->file, GetFileExInfoStandard, &attr)) {
		DWORD error = GetLastError();
		if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION) {
			if (watch_retry) SetEvent(watch_retry);
			return FALSE;
		}
		if (!s->present || (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)) return FALSE;
		s->present = s->dirty = FALSE;
		return TRUE;
	}
	if (!s->dirty && s->present && !CompareFileTime(&attr.ftLastWriteTime, &s->modified) &&
		attr.nFileSizeLow == s->size) return FALSE;

	Document source = {0};
	DWORD error = load_file(&source, s->file);
	if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_FILE_NOT_FOUND) {
		if (watch_retry) SetEvent(watch_retry);
		return FALSE;
	}
	s->dirty = FALSE;
	if (!error) next->rules = calloc(source.count, sizeof(ColorRule));
	next->error_line = parse_rules(next,&source,s == &settings[1]);
	destroy_document(&source);
	s->modified = attr.ftLastWriteTime;
	s->size = attr.nFileSizeLow;
	s->present = TRUE;
	return TRUE;
}

static void apply_settings(Settings *s, Settings *next)
{
	s->error_line = next->error_line;
	if (s->error_line) {
		clear_conflicts(s);
		s->conflicts = next->conflicts;
		s->conflict_rows = next->conflict_rows;
		s->inherited = next->inherited;
		s->inherited_count = next->inherited_count;
		next->conflicts = NULL;
		next->inherited = NULL;
		free_rules(next);
		return;
	}
	free_rules(s);
	s->keys = next->keys;
	s->rules = next->rules;
	s->colors = next->colors;
	s->symbols = next->symbols;
	s->symbol_count = next->symbol_count;
	s->blacklist = next->blacklist;
	s->swaps = next->swaps;
	s->swap_count = next->swap_count;
	s->count = next->count;
	s->indentation_display_size = next->indentation_display_size;
	s->scroll_offset = next->scroll_offset;
	s->closing_brace_min_lines = next->closing_brace_min_lines;
	s->cursor_smoothness = next->cursor_smoothness;
	s->cursor_trail_duration = next->cursor_trail_duration;
	s->scroll_smoothness = next->scroll_smoothness;
	s->extend_comments = next->extend_comments;
	s->show_line_numbers = next->show_line_numbers;
	s->show_function_header = next->show_function_header;
	s->snippets = next->snippets;
	s->snippet_count = next->snippet_count;
}

static void init_settings(const wchar_t *directory)
{
	const wchar_t filename[] = L".tkeditor";
	wchar_t *global = settings[0].file, *local = settings[1].file;
	DWORD n = GetModuleFileNameW(NULL, global, MAX_PATH);
	wchar_t *leaf = n && n < MAX_PATH ? wcsrchr(global, '\\') : NULL;
	if (leaf && leaf+1-global+_countof(filename) <= MAX_PATH)
		wcscpy_s(leaf+1, MAX_PATH-(leaf+1-global), filename);
	else global[0] = 0;
	shared_settings = FALSE;
	local[0] = 0;
	if (*directory && wcslen(directory)+1+_countof(filename) <= MAX_PATH) {
		const wchar_t *sep = directory[wcslen(directory)-1] == '\\' ? L"" : L"\\";
		swprintf_s(local, MAX_PATH, L"%s%s%s", directory, sep, filename);
		shared_settings = !_wcsicmp(global, local);
		if (shared_settings) local[0] = 0;
	}
}

static DWORD settings_template(const void **bytes, DWORD *size)
{
	HRSRC resource = FindResourceW(NULL,MAKEINTRESOURCEW(2),RT_RCDATA);
	if (!resource) return GetLastError();
	HGLOBAL data = LoadResource(NULL,resource);
	if (!data) return GetLastError();
	*bytes = LockResource(data);
	*size = SizeofResource(NULL,resource);
	if (!*bytes || !*size) return ERROR_RESOURCE_DATA_NOT_FOUND;
	return ERROR_SUCCESS;
}

static BOOL load_default_keys(void)
{
	const void *bytes;
	DWORD size;
	if (settings_template(&bytes,&size)) return FALSE;
	wchar_t *text = malloc(size*sizeof(*text));
	if (!text) return FALSE;
	int n = MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes,size,text,size);
	Document source = {0};
	BOOL loaded = n && init_document(&source,text,n);
	free(text);
	if (!loaded) return FALSE;
	Settings example = {0};
	example.rules = calloc(source.count,sizeof(ColorRule));
	int error = parse_rules(&example,&source,FALSE);
	destroy_document(&source);
	if (!error) defaults = example.keys;
	free_rules(&example);
	return !error;
}

static DWORD ensure_global_settings(void)
{
	const wchar_t *file = settings[0].file;
	if (!*file) return ERROR_BAD_PATHNAME;
	if (GetFileAttributesW(file) != INVALID_FILE_ATTRIBUTES) return ERROR_SUCCESS;
	DWORD error = GetLastError();
	if (error != ERROR_FILE_NOT_FOUND) return error;

	const void *bytes;
	DWORD size;
	error = settings_template(&bytes,&size);
	if (error) return error;
	// No expected version means another launch can win the race safely.
	FileVersion saved;
	error = write_version(file,bytes,size,NULL,&saved);
	return error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ? ERROR_SUCCESS : error;
}

static int skip_quoted(const wchar_t *text, int i, int length)
{
	wchar_t quote = text[i++];
	while (i < length) {
		wchar_t c = text[i++];
		if (c == quote) break;
		if (c == '\\' && i < length) ++i;
	}
	return i;
}

typedef struct {
	int depth, minimum, target, opening;
	const wchar_t *anchor, *closing;
} BraceScan;

// Consume one token at a time so delimiters inside a token have no effect.
// Only block comments carry over to the next physical line.
static BOOL scan_syntax(const wchar_t *text, int length, CommentStyle style, BOOL block, int start,
	TextColor string, TextColor comment, UINT *extension, BraceScan *braces)
{
	const wchar_t *marker = line_comment_marker(style);
	BOOL blocks = style == slash_comments || style == sql_comments;
	int comment_end = 0;
	for (int i = 0; i < length;) {
		int a = i;
		TextColor color = comment;
		if (block || (blocks && text[i] == '/' && text[i+1] == '*')) {
			if (!block) i = min(i+2,length);
			while (i < length && !(text[i] == '*' && text[i+1] == '/')) ++i;
			block = i >= length;
			if (!block) i = min(i+2,length);
			comment_end = i;
		} else if (style != plain_text && text[i] == marker[0] && (!marker[1] || text[i+1] == marker[1])) {
			comment_end = i = length;
		} else if (style != plain_text && (text[i] == '"' || text[i] == '\'')) {
			color = string;
			i = skip_quoted(text,i,length);
		} else {
			if (braces) {
				// Only a brace outside a comment or string can start a match.
				if (text+i == braces->anchor) {
					braces->anchor = NULL;
					if (text[i] == '}') break; // Match against the prefix of this line.
					braces->depth = 0;
					braces->closing = NULL;
				}
				if (text[i] == '{') {
					if (braces->depth++ == braces->target) braces->opening = i;
				} else if (text[i] == '}') {
					--braces->depth;
					if (!braces->depth && !braces->closing) braces->closing = text+i;
					braces->minimum = min(braces->minimum,braces->depth);
				}
			}
			++i;
			continue;
		}
		if (color.set)
			for (int j = max(a,start); j < i; ++j) line_colors[j-start] = color.value;
	}
	if (extension && comment_end) {
		while (comment_end < length && (text[comment_end] == ' ' || text[comment_end] == '\t')) ++comment_end;
		if (comment_end == length) *extension = comment.set ? comment.value : foreground_color;
	}
	return block;
}

// Cache the outgoing state of each line lazily, including lines above the viewport.
static BOOL in_block_comment(Document *d, int row)
{
	if (d->comments != slash_comments && d->comments != sql_comments) return FALSE;
	if (row > d->scan_capacity) {
		BYTE *states = realloc(d->block_comments,d->line_capacity);
		if (!states) return FALSE;
		d->block_comments = states;
		d->scan_capacity = d->line_capacity;
	}
	while (d->scanned_lines < row) {
		int i = d->scanned_lines++, begin = d->lines[i];
		BOOL block = i && d->block_comments[i-1];
		d->block_comments[i] = (BYTE)scan_syntax(d->text+begin,line_end(d,i)-begin,
			d->comments,block,0,(TextColor){0},(TextColor){0},NULL,NULL);
	}
	return row && d->block_comments[row-1];
}

// Match the complete line for anchors and lookaround. Keep colors only for
// the visible slice, including space for two UTF-16 units per glyph.
static const UINT *highlight_line(Document *d, int row, int start, int columns, UINT *extension)
{
	if (extension) *extension = CLR_INVALID;
	TextColor string = settings[1].colors.string.set ? settings[1].colors.string : settings[0].colors.string;
	TextColor comment = settings[1].colors.comment.set ? settings[1].colors.comment : settings[0].colors.comment;
	if (d->comments == plain_text) {
		string.set = comment.set = FALSE;
		extension = NULL;
	}
	if (string.value == CLR_INVALID) string.value = foreground_color;
	if (comment.value == CLR_INVALID) comment.value = foreground_color;
	const wchar_t *text = d->text+d->lines[row];
	int length = line_end(d,row)-d->lines[row];
	int count = min(length-start, 2*columns);
	if (!extend_comments || start+count < length) extension = NULL;
	if (!count || (!string.set && !comment.set && !settings[0].count && !settings[1].count)) {
		if (extension) scan_syntax(text,length,d->comments,in_block_comment(d,row),length,string,comment,extension,NULL);
		return NULL;
	}
	if (count > color_capacity) {
		UINT *colors = realloc(line_colors, 2*columns*sizeof(UINT));
		if (!colors) return NULL;
		line_colors = colors;
		color_capacity = 2*columns;
	}
	for (int i = 0; i < count; ++i) line_colors[i] = foreground_color;
	for (int layer = 0; layer < 2; ++layer) {
		for (int i = 0; i < settings[layer].count; ++i) {
			ColorRule rule = settings[layer].rules[i];
			if (rule.color == CLR_INVALID) rule.color = foreground_color;
			UErrorCode status = U_ZERO_ERROR;
			uregex_setText(rule.regex, text, length, &status);
			while (uregex_findNext(rule.regex, &status)) {
				int a = uregex_start(rule.regex, 0, &status)-start;
				if (a >= count) break;
				int b = uregex_end(rule.regex, 0, &status)-start;
				for (int j = max(a,0); j < min(b,count); ++j) line_colors[j] = rule.color;
			}
			// ICU borrows the subject. Edits can move the document buffer.
			status = U_ZERO_ERROR;
			uregex_setText(rule.regex, L"", 0, &status);
		}
	}
	if (string.set || comment.set || extension)
		scan_syntax(text,start+count,d->comments,in_block_comment(d,row),start,string,comment,extension,NULL);
	return line_colors;
}
