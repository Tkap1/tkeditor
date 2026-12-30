#pragma once
#include "files.h"
#include "index.h"
#include <icu.h>
#include <float.h>
#pragma comment(lib, "icu.lib")

static const UINT default_ink = RGB(224,229,237);

typedef struct {
	URegularExpression *regex;
	UINT color;
} ColorRule;

typedef struct {
	wchar_t *name, *body;
	wchar_t *shortcut;
	UINT hotkey;
	BOOL python, local;
} Snippet;

typedef struct {
	UINT value;
	BOOL set;
} TextColor;

typedef struct {
	double value;
	BOOL set;
} NumberSetting;

static double number_setting(NumberSetting global, NumberSetting local)
{
	return local.set ? local.value : global.value;
}

typedef struct {
	wchar_t file[MAX_PATH];
	FILETIME modified;
	DWORD size;
	BOOL present, dirty;
	int error_line, count, indentation_display_size;
	NumberSetting scroll_offset, cursor_smoothness, scroll_smoothness;
	ColorRule *rules;
	TextColor string, comment;
	URegularExpression **symbols;
	int symbol_count;
	Blacklist blacklist;
	Snippet *snippets;
	int snippet_count;
} Settings;

static Settings settings[2]; // executable, then launch directory
#include "settings_watch.h"

// Use the same winning definition for both the picker and its hotkey.
static BOOL overridden_snippet(int layer, int index)
{
	const Snippet *item = &settings[layer].snippets[index];
	for (int k = layer; k < 2; ++k) {
		for (int i = k == layer ? index+1 : 0; i < settings[k].snippet_count; ++i) {
			const Snippet *next = &settings[k].snippets[i];
			if (next->python == item->python && !wcscmp(next->name,item->name)) return TRUE;
		}
	}
	return FALSE;
}

static BOOL shared_settings;
static UINT *line_colors;
static int color_capacity;

static void free_rules(Settings *s)
{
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
	s->string = s->comment = (TextColor){0};
	for (int i = 0; i < s->symbol_count; ++i) uregex_close(s->symbols[i]);
	free(s->symbols);
	s->symbols = NULL;
	s->symbol_count = 0;
	free_blacklist(&s->blacklist);
	s->indentation_display_size = 0;
	s->scroll_offset = s->cursor_smoothness = s->scroll_smoothness = (NumberSetting){0};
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
	if (*value++ != ':') return FALSE;
	value = spaces(value);
	if (!wcsncmp(value, L"null", 4)) {
		*color = default_ink;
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

static BOOL parse_setting(Settings *s, wchar_t *p)
{
	if (*p == '"') {
		URegularExpression *regex = parse_pattern(&p);
		if (!regex) return FALSE;
		ColorRule *rule = &s->rules[s->count++];
		rule->regex = regex;
		return parse_color(p, &rule->color);
	}
	if (!wcsncmp(p,L"string",6) || !wcsncmp(p,L"comment",7)) {
		TextColor *color = *p == 's' ? &s->string : &s->comment;
		color->set = TRUE;
		return parse_color(spaces(p+(*p == 's' ? 6 : 7)), &color->value);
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
	p = spaces(p);
	BOOL folder = !wcscmp(key,L"add_blacklist_folder");
	if (folder || !wcscmp(key,L"add_blacklist_file")) {
		if (*p++ != '"') return FALSE;
		wchar_t *end = wcschr(p,'"');
		if (!end || end == p) return FALSE;
		*end = 0;
		end = spaces(end+1);
		if (*end++ != ';' || *spaces(end)) return FALSE;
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
	else if (!wcscmp(key,L"scroll_smoothness")) number = &s->scroll_smoothness;
	else if (wcscmp(key,L"indentation_display_size")) return FALSE;
	if (number) {
		wchar_t *end;
		double value = wcstod(p, &end);
		double limit = number == &s->scroll_offset ? 1 : DBL_MAX;
		if (end == p || !(value >= 0 && value <= limit)) return FALSE;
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
		if (*end || n > 24 || (n == 4 && mods == MOD_ALT)) return 0;
		key = VK_F1+n-1;
	} else if (!(mods & (MOD_CONTROL|MOD_ALT)) || !key || p[1] ||
		!((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9'))) return 0;
	return MAKELONG(key,mods);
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
			if (!item->hotkey) { *row = first; return FALSE; }
		}
		*row = i;
		return TRUE;
	}
	return FALSE;
}

// Keep the previous compiled rules until every line in this file is valid.
static BOOL reload_settings(Settings *s)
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
		free_rules(s);
		s->present = FALSE;
		s->error_line = 0;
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
	Settings next = {0};
	if (!error) next.rules = calloc(source.count, sizeof(ColorRule));
	s->error_line = next.rules ? 0 : -1;
	for (int row = 0; !s->error_line && row < source.count; ++row) {
		source.text[line_end(&source, row)] = 0;
		wchar_t *p = spaces(source.text+source.lines[row]);
		if (!*p || *p == '#') continue;
		BOOL python = !wcsncmp(p,L"\"python_",8);
		if ((python || !wcsncmp(p,L"\"snippet_",9)) && wcsstr(p, L"\"\"\"")) {
			if (!parse_snippet(&next,&source,&row,p+(python ? 8 : 9),python)) s->error_line = row+1;
			else next.snippets[next.snippet_count-1].local = s == &settings[1];
		} else if (!parse_setting(&next, p)) s->error_line = row+1;
	}
	destroy_document(&source);
	s->modified = attr.ftLastWriteTime;
	s->size = attr.nFileSizeLow;
	s->present = TRUE;
	if (s->error_line) free_rules(&next);
	else {
		free_rules(s);
		s->rules = next.rules;
		s->string = next.string;
		s->comment = next.comment;
		s->symbols = next.symbols;
		s->symbol_count = next.symbol_count;
		s->blacklist = next.blacklist;
		s->count = next.count;
		s->indentation_display_size = next.indentation_display_size;
		s->scroll_offset = next.scroll_offset;
		s->cursor_smoothness = next.cursor_smoothness;
		s->scroll_smoothness = next.scroll_smoothness;
		s->snippets = next.snippets;
		s->snippet_count = next.snippet_count;
	}
	return TRUE;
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

static DWORD ensure_global_settings(void)
{
	const wchar_t *file = settings[0].file;
	if (!*file) return ERROR_BAD_PATHNAME;
	if (GetFileAttributesW(file) != INVALID_FILE_ATTRIBUTES) return ERROR_SUCCESS;
	DWORD error = GetLastError();
	if (error != ERROR_FILE_NOT_FOUND) return error;

	HRSRC resource = FindResourceW(NULL,MAKEINTRESOURCEW(2),RT_RCDATA);
	if (!resource) return GetLastError();
	HGLOBAL data = LoadResource(NULL,resource);
	if (!data) return GetLastError();
	const void *bytes = LockResource(data);
	DWORD size = SizeofResource(NULL,resource);
	if (!bytes || !size) return ERROR_RESOURCE_DATA_NOT_FOUND;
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

// Consume one token at a time so delimiters inside a token have no effect.
// Only block comments carry over to the next physical line.
static BOOL scan_syntax(const wchar_t *text, int length, CommentStyle style, BOOL block, int start,
	TextColor string, TextColor comment)
{
	wchar_t marker = style == slash_comments ? '/' : style == hash_comments ? '#' : '-';
	BOOL blocks = style == slash_comments || style == sql_comments;
	for (int i = 0; i < length;) {
		int a = i;
		TextColor color = comment;
		if (block || (blocks && text[i] == '/' && text[i+1] == '*')) {
			if (!block) i = min(i+2,length);
			while (i < length && !(text[i] == '*' && text[i+1] == '/')) ++i;
			block = i >= length;
			if (!block) i = min(i+2,length);
		} else if (text[i] == marker && (marker == '#' || text[i+1] == marker)) {
			i = length;
		} else if (text[i] == '"' || text[i] == '\'') {
			color = string;
			i = skip_quoted(text,i,length);
		} else {
			++i;
			continue;
		}
		if (color.set)
			for (int j = max(a,start); j < i; ++j) line_colors[j-start] = color.value;
	}
	return block;
}

// Cache the outgoing state of each line lazily, including lines above the viewport.
static BOOL in_block_comment(Document *d, int row)
{
	if (d->comments == hash_comments || d->comments == dash_comments) return FALSE;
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
			d->comments,block,0,(TextColor){0},(TextColor){0});
	}
	return row && d->block_comments[row-1];
}

// Match the complete line for anchors and lookaround. Keep colors only for
// the visible slice, including space for two UTF-16 units per glyph.
static const UINT *highlight_line(Document *d, int row, int start, int columns)
{
	TextColor string = settings[1].string.set ? settings[1].string : settings[0].string;
	TextColor comment = settings[1].comment.set ? settings[1].comment : settings[0].comment;
	if (!string.set && !comment.set && !settings[0].count && !settings[1].count) return NULL;
	const wchar_t *text = d->text+d->lines[row];
	int length = line_end(d,row)-d->lines[row];
	int count = min(length-start, 2*columns);
	if (count > color_capacity) {
		UINT *colors = realloc(line_colors, 2*columns*sizeof(UINT));
		if (!colors) return NULL;
		line_colors = colors;
		color_capacity = 2*columns;
	}
	for (int i = 0; i < count; ++i) line_colors[i] = default_ink;
	for (int layer = 0; layer < 2; ++layer) {
		for (int i = 0; i < settings[layer].count; ++i) {
			ColorRule rule = settings[layer].rules[i];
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
	if (string.set || comment.set)
		scan_syntax(text,start+count,d->comments,in_block_comment(d,row),start,string,comment);
	return line_colors;
}
