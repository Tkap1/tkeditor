#pragma once

static BOOL c_source(const wchar_t *name)
{
	static const wchar_t *extensions[] = {L".c",L".cc",L".cpp",L".cxx",L".h",L".hh",L".hpp",L".hxx",L".inl",L".ipp",L".inc"};
	const wchar_t *ext = wcsrchr(name,L'.');
	if (ext) for (int i = 0; i < (int)_countof(extensions); ++i)
		if (!_wcsicmp(ext,extensions[i])) return TRUE;
	return FALSE;
}

static BOOL c_identifier(wchar_t c)
{
	return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

static BOOL identifier_at(const Document *d, int pos, wchar_t *name)
{
	int start = pos, end = pos;
	while (start && c_identifier(d->text[start-1])) --start;
	while (c_identifier(d->text[end])) ++end;
	if (start == end || end-start >= MAX_PATH || (d->text[start] >= '0' && d->text[start] <= '9')) return FALSE;
	wmemcpy(name,d->text+start,end-start);
	name[end-start] = 0;
	return TRUE;
}

typedef struct { const wchar_t *s; int length; } CToken;

static BOOL token_is(CToken token, const wchar_t *word)
{
	return token.length == (int)wcslen(word) && !wmemcmp(token.s,word,token.length);
}

// Only names and single punctuation characters matter for definition lookup.
static CToken c_token(const Document *d, int *pos)
{
	const wchar_t *s = d->text;
	int i = *pos;
	while (i < d->length) {
		if (s[i] <= ' ') { ++i; continue; }
		if (s[i] == '#' || (s[i] == '/' && s[i+1] == '/')) {
			do {
				while (s[i] && s[i] != '\n') ++i;
				if (!s[i]) break;
				int end = i && s[i-1] == '\r' ? i-1 : i;
				++i;
				if (!end || s[end-1] != '\\') break;
			} while (s[i]);
		} else if (s[i] == '/' && s[i+1] == '*') {
			i += 2;
			while (s[i] && !(s[i] == '*' && s[i+1] == '/')) ++i;
			if (s[i]) i += 2;
		} else if (s[i] == '"' || s[i] == '\'') {
			*pos = skip_quoted(s,i,d->length);
			return (CToken){s+i,*pos-i};
		}
		else break;
	}
	int start = i;
	if (c_identifier(s[i])) while (c_identifier(s[i])) ++i;
	else if (s[i]) ++i;
	*pos = i;
	return (CToken){s+start,i-start};
}

static BOOL function_name(CToken name)
{
	return c_identifier(*name.s) && !token_is(name,L"if") && !token_is(name,L"while") &&
		!token_is(name,L"switch") && !token_is(name,L"for") && !token_is(name,L"sizeof") &&
		!token_is(name,L"catch") && !token_is(name,L"return");
}

static const wchar_t *function_suffix(const Document *d, int pos, int depth)
{
	// The opening parenthesis was already consumed. Allow nested parameter
	// lists, including function pointers, and common C++ method qualifiers.
	for (;;) {
		CToken t = c_token(d,&pos);
		wchar_t c = *t.s;
		if (!c || c == ';') return t.s;
		if (c == '(') ++depth;
		else if (depth) { if (c == ')') --depth; }
		else if (c != '&' && !token_is(t,L"const") && !token_is(t,L"noexcept") &&
			!token_is(t,L"override") && !token_is(t,L"final") && !token_is(t,L"volatile")) return t.s;
	}
}

typedef struct { int begin, end; } FunctionHeader;

static int signature_end(const Document *d, int start, int end, int before, BOOL *bare)
{
	int pos = start;
	CToken name = c_token(d,&pos);
	if (!function_name(name) || token_is(name,L"elif") || token_is(name,L"with")) return 0;
	while (pos < end) {
		CToken t = c_token(d,&pos);
		if (t.s >= d->text+end || *t.s == ';' || *t.s == '=') return 0;
		if (*t.s == '(') {
			if (!function_name(name)) return 0;
			const wchar_t *body = function_suffix(d,pos,1);
			if (*body == '-' && body[1] == '>') {
				while (*body && *body != '\n' && *body != ':' && *body != '{') ++body;
			}
			if (body >= d->text+before || (*body != '{' && *body != ':')) return 0;
			// A body that ends on the opening line cannot contain a later row.
			int stop = (int)(body-d->text);
			int last = line_end(d,row_of(d,stop));
			if (*body == '{' && wmemchr(body+1,'}',last-stop-1)) return 0;
			*bare = name.s == d->text+start;
			while (stop > start && d->text[stop-1] <= ' ') --stop;
			return stop;
		}
		name = t;
	}
	return 0;
}

// Walk out through successively smaller indentation levels. Only tokenize
// possible enclosing declarations, never every statement in the body.
static FunctionHeader enclosing_function(Document *d, int row)
{
	FunctionHeader fallback = {0};
	int limit = INT_MAX;
	for (int i = row; i >= 0; --i) {
		int start = first_nonblank(d,i);
		if (start < 0) continue;
		const wchar_t *s = d->text+start;
		if (*s == '#' || (*s == '/' && (s[1] == '/' || s[1] == '*'))) continue;
		int indent = 0;
		for (int p = d->lines[i]; p < start; ++p) indent = next_column(indent,d->text[p]);
		if (indent >= limit) continue;
		if (i == row && *s == '}') { limit = indent+1; continue; }
		if (*s == '{' || *s == ')') continue;
		if (in_block_comment(d,i)) continue;
		limit = indent;
		if (i != row) {
			BOOL bare;
			int end = signature_end(d,start,line_end(d,i),d->lines[row],&bare);
			if (end) {
				// A bare name(args) block may be a loop macro. Keep looking
				// for a declaration, retaining the outermost bare form for methods.
				fallback = (FunctionHeader){start,end};
				if (!bare) break;
			}
		}
		if (!limit) break;
	}
	return fallback;
}

static int definition_position(const Document *d, const wchar_t *name, volatile LONG *cancel)
{
	if (!wcsstr(d->text,name)) return -1;
	int pos = 0, braces = 0, parens = 0;
	BOOL external = FALSE, initializer = FALSE, alias = FALSE, namespace_open = FALSE;
	CToken prev = {L"",0};
	while (!*cancel) {
		CToken t = c_token(d,&pos);
		wchar_t c = *t.s;
		if (!c) break;
		if (!parens && token_is(t,name)) {
			int look = pos;
			CToken next = c_token(d,&look);
			wchar_t after = *next.s;
			BOOL tag = token_is(prev,L"struct") || token_is(prev,L"enum") ||
				token_is(prev,L"union") || token_is(prev,L"class");
			if (tag && token_is(next,L"final")) after = *c_token(d,&look).s;
			wchar_t before = *prev.s;
			BOOL typed = c_identifier(before) || before == '*' || before == '&' || before == '>' || before == '}';
			BOOL global = !braces && !initializer && !alias && !tag && typed;
			if ((after == '(' && *function_suffix(d,look,1) == '{') ||
				(tag && (after == '{' || after == ':')) ||
				(global &&
				(after == '=' || (!external && (after == ';' || after == '[' || after == '{' || after == ',')))))
				return (int)(t.s-d->text);
		}
		if (c == '(') ++parens;
		else if (c == ')' && parens) --parens;
		else if (c == '{' && namespace_open) namespace_open = FALSE;
		else if (c == '{') ++braces;
		else if (c == '}' && braces) --braces;
		if (!braces && !parens) {
			if (c == ';' || c == '}') external = initializer = alias = namespace_open = FALSE;
			else if (token_is(t,L"namespace")) namespace_open = TRUE;
			else if (c == '=') initializer = TRUE;
			else if (token_is(t,L"extern")) external = TRUE;
			else if (token_is(t,L"typedef") || token_is(t,L"using")) alias = TRUE;
		}
		prev = t;
	}
	return -1;
}
