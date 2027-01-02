#pragma once

// Stops stay in document order, even when their numbers are out of order.
typedef struct { int id, pos, length; } Stop;
typedef struct {
	Stop *stops;
	int count, active;
} SnippetState;
static SnippetState snippet;

static void end_snippet(void)
{
	free(snippet.stops);
	snippet.stops = NULL;
	snippet.count = 0;
	snippet.active = -1;
}

static BOOL inside_stop(int a, int b)
{
	Stop field = snippet.stops[snippet.active];
	return a >= field.pos && b <= field.pos+field.length;
}

static void jump_stop(BOOL backward)
{
	int current = snippet.active < 0 ? 0 : snippet.stops[snippet.active].id;
	int next = -1, final = -1;
	for (int i = 0; i < snippet.count; ++i) {
		int id = snippet.stops[i].id;
		if (!id) { final = i; continue; }
		if (backward ? id >= current : id <= current) continue;
		if (next < 0 || (backward ? id > snippet.stops[next].id : id < snippet.stops[next].id))
			next = i;
	}
	if (next < 0 && backward) return;
	if (next < 0) {
		doc.cursor = doc.anchor = snippet.stops[final].pos;
		end_snippet();
	} else {
		snippet.active = next;
		Stop field = snippet.stops[next];
		doc.anchor = field.pos;
		doc.cursor = field.pos+field.length;
	}
	goal = -1;
	reveal();
}

// Replace the span from the first edit through its last mirror in one undo step.
static BOOL edit_stop(int a, int b, const wchar_t *s, int n)
{
	Stop *fields = snippet.stops;
	Stop first = fields[snippet.active];
	int copies = 0, last = snippet.active;
	for (int i = snippet.active; i < snippet.count; ++i) {
		if (fields[i].id != first.id) continue;
		++copies;
		last = i;
	}
	int delta = n-(b-a);
	if (doc.length+(long long)copies*delta > max_units) return FALSE;
	if (copies == 1) {
		if (!replace_range(&doc, a, b, s, n)) return FALSE;
	} else {
		Change *changes = malloc(copies*sizeof(*changes));
		if (!changes) return FALSE;
		int j = 0;
		for (int i = snippet.active; i <= last; ++i) {
			if (fields[i].id != first.id) continue;
			int pos = fields[i].pos+(a-first.pos);
			changes[j++] = (Change){pos,pos+(b-a),s,n,0};
		}
		BOOL ok = replace_many(&doc,changes,copies);
		free(changes);
		if (!ok) return FALSE;
		doc.cursor = doc.anchor = doc.undo->cursor_after = a+n;
	}
	int shift = 0;
	for (int i = snippet.active; i < snippet.count; ++i) {
		fields[i].pos += shift;
		if (fields[i].id == first.id) {
			fields[i].length += delta;
			shift += delta;
		}
	}
	return TRUE;
}

static int indentation_at(const Document *d, int row, int pos)
{
	int first = first_nonblank(d, row);
	return (first < 0 ? pos : min(first, pos)) - d->lines[row];
}

static void insert_snippet(const wchar_t *body)
{
	int start = min(doc.anchor, doc.cursor), end = max(doc.anchor, doc.cursor);
	int row = row_of(&doc, start);
	int indent = indentation_at(&doc,row,start), markers = 0;
	long long size = wcslen(body);
	for (const wchar_t *p = body; *p; ++p) {
		if (*p == '\n') size += indent+doc.crlf;
		if (*p == '$') ++markers;
	}
	if (size > max_units) { report(ERROR_FILE_TOO_LARGE); return; }
	wchar_t *text = malloc((size+1)*sizeof(*text));
	Stop *fields = malloc((markers+1)*sizeof(*fields));
	if (!text || !fields) {
		free(text);
		free(fields);
		report(ERROR_OUTOFMEMORY);
		return;
	}
	int count = 0, n = 0;
	BOOL final = FALSE;
	for (const wchar_t *p = body; *p; ++p) {
		if (*p == '\r') continue;
		if (*p == '\n') {
			if (doc.crlf) text[n++] = '\r';
			text[n++] = '\n';
			wmemcpy(text+n, doc.text+doc.lines[row], indent);
			n += indent;
		} else if (*p == '$' && p[1] == '$') {
			text[n++] = *p++;
		} else if (*p == '$' && p[1] >= '0' && p[1] <= '9') {
			int id = 0;
			while (p[1] >= '0' && p[1] <= '9') {
				int digit = *++p-'0';
				if (id > (INT_MAX-digit)/10) {
					free(fields);
					free(text);
					report(ERROR_INVALID_PARAMETER);
					return;
				}
				id = id*10+digit;
			}
			fields[count++] = (Stop){id, start+n, 0};
			if (!id) final = TRUE;
		} else text[n++] = *p;
	}
	if (!final) fields[count++] = (Stop){0, start+n, 0};
	BOOL ok = replace_range(&doc, start, end, text, n);
	free(text);
	if (!ok) { free(fields); report(ERROR_OUTOFMEMORY); return; }
	end_snippet();
	snippet.stops = fields;
	snippet.count = count;
	jump_stop(FALSE);
	if (n || start != end) doc.undo->cursor_after = doc.cursor;
	title();
}
