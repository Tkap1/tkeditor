#include "render.h"
// Count submissions while still presenting through the real swap chain.
static int submissions, synced_submissions;
static BOOL simulate_visible;
static HRESULT test_present(IDXGISwapChain *swap,UINT sync,UINT flags)
{
	++submissions;
	synced_submissions += !!sync;
	HRESULT hr = swap->lpVtbl->Present(swap,sync,flags);
	// A hidden test window reports occlusion. Simulate a visible display
	// for the loop test while still exercising the real frame event.
	if (simulate_visible && hr == DXGI_STATUS_OCCLUDED) {
		Sleep(8);
		return S_OK;
	}
	return hr;
}
#undef IDXGISwapChain_Present
#define IDXGISwapChain_Present test_present
// Exercise the real clipboard conversion and editing paths without replacing
// the user's Windows clipboard.
static HGLOBAL test_clipboard;
#define OpenClipboard(owner) TRUE
#define EmptyClipboard() ((test_clipboard = GlobalFree(test_clipboard)) == NULL)
#define SetClipboardData(format, data) (test_clipboard = (data))
#define GetClipboardData(format) test_clipboard
#define CloseClipboard() ((void)0)
#include <assert.h>
#include <stdio.h>
static const wchar_t *expected_message;
static const wchar_t *expected_detail;
static int message_reply = IDOK;
static int test_message(const wchar_t *message)
{
	if (expected_detail) {
		assert(wcsstr(message,expected_detail));
		expected_detail = NULL;
	} else {
		if (!expected_message) fwprintf(stderr,L"Unexpected dialog: %s\n",message);
		assert(expected_message && !wcscmp(message, expected_message));
	}
	expected_message = NULL;
	return message_reply;
}
#define MessageBoxW(owner, message, caption, flags) test_message(message)
// Release a real reader after the first failed rename, independent of thread timing.
static HANDLE transient_reader;
static BOOL test_move(const wchar_t *from, const wchar_t *to, DWORD flags)
{
	BOOL ok = MoveFileExW(from,to,flags);
	if (transient_reader) {
		DWORD error = GetLastError();
		assert(!ok && CloseHandle(transient_reader));
		transient_reader = NULL;
		SetLastError(error);
	}
	return ok;
}
#define MoveFileExW test_move
static int short_write_countdown;
static BOOL test_write(HANDLE file, const void *data, DWORD size, DWORD *written, OVERLAPPED *overlapped)
{
	if (short_write_countdown && !--short_write_countdown) size /= 2;
	return WriteFile(file,data,size,written,overlapped);
}
#define WriteFile test_write
#include "tkeditor.c"

static void editing(void)
{
	Document d;
	assert(init_document(&d, L"a\r\nb\tc\n", 7));
	assert(d.count == 3 && line_end(&d, 0) == 1 && d.lines[2] == 7);
	assert(previous(&d, 3) == 1 && following(&d, 1) == 3);
	assert(position_at(&d, 1, 5) == 5 && column_of(&d, 5) == 5);
	d.anchor = 5;
	d.cursor = 1;
	assert(replace_range(&d, 1, 5, L"\n\n", 2));
	assert(!wcscmp(d.text, L"a\n\nc\n") && d.count == 4 && d.lines[3] == 5);
	history(&d, FALSE);
	assert(d.cursor == 1 && d.anchor == 5 && d.revision == d.saved);
	assert(!wcscmp(d.text, L"a\r\nb\tc\n"));
	history(&d, TRUE);
	assert(!wcscmp(d.text, L"a\n\nc\n"));
	d.saved = d.revision;
	history(&d, FALSE);
	assert(replace_range(&d, 0, d.length, L"\U0001F600", 2));
	assert(!d.redo && d.revision != d.saved && d.count == 1);
	assert(previous(&d, 2) == 0 && following(&d, 0) == 2);
	for (int i = 0; i < 5000; ++i) {
		int a = rand() % (d.length+1), b = min(a+2,d.length);
		if (!i) { a = 0; b = 2; }
		assert(replace_range(&d, a, b, L"x\ny\n", rand()%5));
		int count = 1;
		for (int j = 0; j < d.length; ++j)
			if (d.text[j] == '\n') { assert(count < d.count && d.lines[count] == j+1); ++count; }
		assert(count == d.count);
	}
	destroy_document(&d);
	puts("Editing passed");
}

// Use binary CRT I/O as an independent reference. Never generate the expected
// bytes through the editor's encoder or read them through its decoder.
static void write_fixture(const wchar_t *name, const char *bytes, size_t size)
{
	FILE *f;
	assert(!_wfopen_s(&f,name,L"wb"));
	assert(fwrite(bytes,1,size,f) == size);
	assert(!fclose(f));
}

static void expect_bytes(const wchar_t *name, const char *bytes, size_t size)
{
	FILE *f;
	assert(!_wfopen_s(&f,name,L"rb"));
	for (size_t i = 0; i < size; ++i) {
		int got = fgetc(f);
		if (got != (BYTE)bytes[i]) {
			fprintf(stderr,"Byte %zu: expected %02x, got %d\n",i,(unsigned)(BYTE)bytes[i],got);
			assert(FALSE);
		}
	}
	assert(fgetc(f) == EOF && feof(f) && !ferror(f));
	assert(!fclose(f));
}

static void save_matrix(void)
{
	static const struct {
		const char *prefix, *body, *insert;
		const wchar_t *text;
		BOOL legacy;
	} encodings[] = {
		{"","","X",L"X",FALSE},
		{"\xef\xbb\xbf","","X",L"X",FALSE},
		{"","caf\xc3\xa9 e\xcc\x81 \xf0\x9f\x98\x80","\xe6\xb0\xb4",L"\u6c34",FALSE},
		{"\xef\xbb\xbf","\xe6\xb0\xb4\xef\xbb\xbf","\xf0\x9f\x98\x80",L"\U0001f600",FALSE},
		{"","\x93\x80\x94 \xa9 \x96 caf\xe9","\x99",L"\u2122",TRUE}
	};
	static const char *endings[] = {
		"", "  \t", "\n", "\r\n", "\n\n", "\r\n\r\n", "\nB\nC", "\r\nB\r\nC",
		"\nB\r\nC\n", "\r\nB\nC\r\n", "\n\r\n\nZ", "\r\n\n\r\nZ"
	};
	wchar_t name[MAX_PATH], copy[MAX_PATH];
	assert(GetTempFileNameW(L"build",L"enc",0,name));
	assert(GetTempFileNameW(L"build",L"cpy",0,copy));
	for (int i = 0; i < (int)_countof(encodings); ++i) {
		for (int j = 0; j < (int)_countof(endings); ++j) {
			char original[128], edited[128];
			const char *prefix = encodings[i].prefix, *body = encodings[i].body;
			int n = sprintf_s(original,sizeof(original),"%s%s%s",prefix,body,endings[j]);
			int m = sprintf_s(edited,sizeof(edited),"%s%s%s%s",prefix,encodings[i].insert,body,endings[j]);
			assert(n >= 0 && m > n);
			write_fixture(name,original,n);
			Document d = {0};
			assert(!load_file(&d,name));
			assert(d.bom == (*prefix != 0) && d.cp1252 == encodings[i].legacy);
			assert(d.crlf == (endings[j][0] != '\n'));
			assert(!save_file(&d,name));
			expect_bytes(name,original,n);
			assert(!load_file(&d,name));
			const wchar_t *insert = encodings[i].text;
			assert(replace_range(&d,0,0,insert,(int)wcslen(insert)));
			assert(!save_file(&d,name) && d.saved == d.revision);
			expect_bytes(name,edited,m);
			history(&d,FALSE);
			assert(!save_file(&d,name));
			expect_bytes(name,original,n);
			history(&d,TRUE);
			assert(DeleteFileW(copy));
			assert(!save_file(&d,copy));
			expect_bytes(copy,edited,m);
			expect_bytes(name,original,n);
			assert(!load_file(&d,copy) && !save_file(&d,copy));
			expect_bytes(copy,edited,m);
			destroy_document(&d);
		}
	}
	assert(DeleteFileW(name) && DeleteFileW(copy));
	printf("%zu encoding and line ending combinations passed byte-for-byte\n",
		_countof(encodings)*_countof(endings));
}

static void save_boundaries(void)
{
	wchar_t name[MAX_PATH];
	assert(GetTempFileNameW(L"build",L"raw",0,name));
	Document d = {0};
	char bytes[8192];
	// Split a CRLF or a multibyte character across the 4 KiB prefix read.
	const char *seams[] = {"\r\n", "\xc3\xa9", "\xe6\xb0\xb4", "\xf0\x9f\x98\x80"};
	for (int i = 0; i < (int)_countof(seams); ++i) {
		memset(bytes,'A',sizeof(bytes));
		memcpy(bytes+4095,seams[i],strlen(seams[i]));
		memcpy(bytes+8000,"\n\r\n",3);
		write_fixture(name,bytes,sizeof(bytes));
		assert(!load_file(&d,name) && !d.cp1252 && !d.bom);
		assert(replace_range(&d,d.length-1,d.length,L"Z",1));
		assert(!save_file(&d,name));
		bytes[sizeof(bytes)-1] = 'Z';
		expect_bytes(name,bytes,sizeof(bytes));
	}
	// A lone surrogate must never be silently encoded as a replacement character.
	const wchar_t bad[] = {0xd800};
	assert(replace_range(&d,0,1,bad,1));
	assert(save_file(&d,name) == ERROR_NO_UNICODE_TRANSLATION && d.saved != d.revision);
	expect_bytes(name,bytes,sizeof(bytes));
	history(&d,FALSE);
	static const struct { const char *bytes; size_t size; } invalid[] = {
		{"one\rtwo",7}, {"end\r",4}, {"\r\r\n",3}, {"a\0b",3},
		{"\xff\xfe" "A\0",4}, {"\xfe\xff\0A",4},
		{"\xef\xbb\xbf\xc0\xaf",5}, {"\xef\xbb\xbf\xf0\x9f",5},
		{"\xef\xbb\xbf\xed\xa0\x80",6}, {"\xef\xbb\xbf\xff",4}
	};
	for (int i = 0; i < (int)_countof(invalid); ++i) {
		write_fixture(name,invalid[i].bytes,invalid[i].size);
		wchar_t *previous = d.text;
		assert(load_file(&d,name) && d.text == previous && d.text[0] == 'A');
		expect_bytes(name,invalid[i].bytes,invalid[i].size);
	}
	destroy_document(&d);
	assert(DeleteFileW(name));
	puts("Read boundaries, malformed input and failed UTF-8 conversion passed");
}

static void check_last_write(const wchar_t *name, DWORD share, const char *text)
{
	HANDLE dir = CreateFileW(L"build",GENERIC_READ,share,NULL,OPEN_EXISTING,
		FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,NULL);
	assert(dir != INVALID_HANDLE_VALUE);
	DWORD buffer[2048], bytes;
	FileVersion version, saved;
	assert(!file_version(name,&version));
	for (int i = 0; ; ++i) {
		OVERLAPPED read = {0};
		assert(ReadDirectoryChangesW(dir,buffer,sizeof(buffer),TRUE,FILE_NOTIFY_CHANGE_LAST_WRITE,NULL,&read,NULL));
		if (!i) assert(!write_version(name,text,4,&version,&saved));
		assert(WaitForSingleObject(dir,1000) == WAIT_OBJECT_0);
		assert(GetOverlappedResult(dir,&read,&bytes,FALSE) && bytes);
		if (notification_contains(buffer,wcsrchr(name,L'\\')+1)) break;
		assert(i < 16);
	}
	assert(!file_version(name,&version) && same_version(&version,&saved));
	expect_bytes(name,text,4);
	CloseHandle(dir);
}

static void file_io(void)
{
	wchar_t name[MAX_PATH];
	assert(GetTempFileNameW(L"build", L"edt", 0, name));
	check_last_write(name,FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,"test");
	check_last_write(name,FILE_SHARE_READ,"same");
	HANDLE watch = CreateFileW(L"build", GENERIC_READ, FILE_SHARE_READ,
		NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
	assert(watch != INVALID_HANDLE_VALUE);
	FileVersion version, saved;
	assert(!file_version(name,&version));
	assert(!write_version(name,"edit",4,&version,&saved));
	expect_bytes(name,"edit",4);
	assert(!file_version(name,&version) && same_version(&version,&saved));
	assert(!write_version(name,"x",1,&version,&saved));
	expect_bytes(name,"x",1);
	assert(write_transacted(name,"bad",3,&version,&saved) == ERROR_REVISION_MISMATCH);
	expect_bytes(name,"x",1);
	assert(DeleteFileW(name));
	assert(!write_version(name,"",0,NULL,&saved));
	assert(CloseHandle(watch));
	Document d;
	assert(init_document(&d, NULL, 0));
	assert(!load_file(&d, name) && !d.length);
	assert(!save_file(&d, name));
	const wchar_t sample[] = L"España\n水\r\n\U0001F600";
	assert(replace_range(&d, 0, 0, sample, (int)wcslen(sample)));
	d.bom = TRUE;
	assert(!save_file(&d, name) && d.saved == d.revision);
	assert(!load_file(&d, name) && d.bom && !d.crlf && !wcscmp(sample, d.text));
	HANDLE lock = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	assert(lock != INVALID_HANDLE_VALUE);
	assert(replace_range(&d, 0, 0, L"x", 1));
	assert(save_file(&d, name) && d.saved != d.revision);
	CloseHandle(lock);
	const char locked[] = "\xef\xbb\xbf" "Espa\xc3\xb1" "a\n\xe6\xb0\xb4\r\n\xf0\x9f\x98\x80";
	expect_bytes(name,locked,sizeof(locked)-1);
	transient_reader = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	assert(transient_reader != INVALID_HANDLE_VALUE);
	assert(!save_file(&d,name) && !transient_reader && d.saved == d.revision);
	assert(!load_file(&d,name) && d.text[0] == L'x' && !wcscmp(sample,d.text+1));
	assert(replace_range(&d,0,1,L"",0) && !save_file(&d,name));
	lock = CreateFileW(name, DELETE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	assert(lock != INVALID_HANDLE_VALUE);
	assert(!load_file(&d, name) && !wcscmp(sample, d.text));
	CloseHandle(lock);
	write_fixture(name,"\xef\xbb\xbf\xff",4);
	assert(load_file(&d, name) && !wcscmp(sample, d.text));
	char binary[5001];
	memset(binary,'x',5000);
	binary[5000] = 0;
	write_fixture(name,binary,sizeof(binary));
	assert(load_file(&d,name) == ERROR_NO_UNICODE_TRANSLATION && !wcscmp(sample,d.text));
	const char legacy[] = "// Copyright \xa9 \x80\r\n";
	write_fixture(name,legacy,sizeof(legacy)-1);
	assert(!load_file(&d,name) && d.cp1252 && !d.bom && d.crlf);
	assert(!wcscmp(d.text,L"// Copyright \u00a9 \u20ac\r\n"));
	assert(!save_file(&d,name));
	assert(replace_range(&d,0,0,L"\u6c34",1));
	assert(save_file(&d,name) == ERROR_NO_UNICODE_TRANSLATION && d.saved != d.revision);
	expect_bytes(name,legacy,sizeof(legacy)-1);
	assert(DeleteFileW(name));
	destroy_document(&d);
	puts("File I/O passed");
}

static void press_modified(int key, BOOL ctrl, BOOL shift, BOOL alt)
{
	BYTE original[256], keys[256] = {0};
	assert(GetKeyboardState(original));
	keys[VK_CONTROL] = ctrl ? 128 : 0;
	keys[VK_SHIFT] = shift ? 128 : 0;
	keys[VK_MENU] = alt ? 128 : 0;
	assert(SetKeyboardState(keys));
	MSG msg = {.hwnd=window,.message=alt && !ctrl ? WM_SYSKEYDOWN : WM_KEYDOWN,.wParam=key,
		.lParam=MAKELPARAM(1,MapVirtualKeyW(key,MAPVK_VK_TO_VSC))};
	dispatch_editor_message(&msg);
	while (PeekMessageW(&msg,window,WM_CHAR,WM_CHAR,PM_REMOVE)) DispatchMessageW(&msg);
	assert(SetKeyboardState(original));
}

static void press_key(int key, BOOL ctrl, BOOL shift)
{
	press_modified(key,ctrl,shift,FALSE);
}

static void press_ctrl(int key, BOOL shift)
{
	press_key(key, TRUE, shift);
}

static void press_alt(int key)
{
	press_modified(key,FALSE,FALSE,TRUE);
}

static void control_characters(void)
{
	assert(!doc.length && !palette);
	press_key(VK_TAB,FALSE,FALSE);
	assert(!wcscmp(doc.text,L"\t"));
	press_ctrl('H',FALSE);
	assert(palette == replace_palette);
	press_key(VK_ESCAPE,FALSE,FALSE);
	press_ctrl('I',FALSE);
	press_ctrl('M',FALSE);
	press_ctrl('I',TRUE);
	press_ctrl('M',TRUE);
	assert(!wcscmp(doc.text,L"\t"));
	press_key(VK_RETURN,FALSE,FALSE);
	assert(doc.count == 2);
	press_ctrl('G',FALSE);
	SendMessageW(window,WM_CHAR,'1',0);
	press_ctrl('M',FALSE);
	assert(palette == line_palette && doc.count == 2 && !wcscmp(query.text,L"1"));
	press_key(VK_RETURN,FALSE,FALSE);
	assert(!palette && !doc.cursor);
	command(cmd_undo);
	command(cmd_undo);
	assert(!doc.length);
	puts("Ctrl shortcuts and physical Tab and Enter passed");
}

static void auto_indent(void)
{
	BOOL saved_crlf = doc.crlf;
	for (int crlf = 0; crlf <= 1; ++crlf) {
		doc.crlf = crlf;
		command(cmd_all);
		edit(L" \t foo", 6, 0);
		SendMessageW(window, WM_CHAR, '\r', 0);
		assert(!wcscmp(doc.text, crlf ? L" \t foo\r\n \t " : L" \t foo\n \t "));
		assert(doc.cursor == doc.lines[1]+3 && doc.anchor == doc.cursor);
		command(cmd_undo);
		assert(!wcscmp(doc.text, L" \t foo") && doc.cursor == 6);
		command(cmd_redo);
		SendMessageW(window, WM_CHAR, '\r', 0);
		assert(doc.count == 3 && doc.cursor == doc.lines[2]+3);
		command(cmd_all);
		edit(L"\t  foo", 6, 0);
		doc.cursor = doc.anchor = 1;
		SendMessageW(window, WM_CHAR, '\r', 0);
		assert(!wcscmp(doc.text+doc.lines[1], L"\t  foo"));
		assert(doc.cursor == doc.lines[1]+1);
		command(cmd_all);
		const wchar_t *body = crlf ? L"\t{\r\n\t\tfoo();" : L"\t{\n\t\tfoo();";
		edit(body,(int)wcslen(body),0);
		doc.anchor = doc.cursor = 2;
		press_key(VK_RETURN,FALSE,FALSE);
		assert(!wcscmp(doc.text,crlf ? L"\t{\r\n\t\t\r\n\t\tfoo();" : L"\t{\n\t\t\n\t\tfoo();"));
		assert(doc.cursor == doc.lines[1]+2 && doc.anchor == doc.cursor);
		command(cmd_undo);
		assert(!wcscmp(doc.text,body) && doc.cursor == 2);
		command(cmd_all);
		edit(L"\tif(1) {}", 9, 0);
		doc.anchor = doc.cursor = 8;
		SendMessageW(window, WM_CHAR, '\r', 0);
		const wchar_t *expanded = crlf ? L"\tif(1) {\r\n\t\t\r\n\t}" : L"\tif(1) {\n\t\t\n\t}";
		assert(!wcscmp(doc.text, expanded));
		assert(doc.cursor == doc.lines[1]+2 && doc.anchor == doc.cursor);
		command(cmd_undo);
		assert(!wcscmp(doc.text, L"\tif(1) {}") && doc.cursor == 8);
		command(cmd_redo);
		assert(!wcscmp(doc.text, expanded));
		assert(doc.cursor == doc.lines[1]+2 && doc.anchor == doc.cursor);
	}
	doc.crlf = saved_crlf;
	puts("Automatic indentation passed");
}

static void home_navigation(void)
{
	command(cmd_all);
	const wchar_t sample[] = L"one\r\n \t foo\r\n \t\n";
	edit(sample, _countof(sample)-1, 0);
	int start = doc.lines[1], end = line_end(&doc, 1);
	doc.anchor = doc.cursor = end;
	press_key(VK_HOME, FALSE, TRUE);
	assert(doc.cursor == start+3 && doc.anchor == end);
	press_key(VK_HOME, FALSE, TRUE);
	assert(doc.cursor == start && doc.anchor == end);
	press_key(VK_HOME, FALSE, FALSE);
	assert(doc.cursor == start+3 && doc.anchor == doc.cursor);
	press_ctrl(VK_HOME, FALSE);
	assert(doc.cursor == 0);
	doc.cursor = line_end(&doc, 2);
	press_key(VK_HOME, FALSE, FALSE);
	assert(doc.cursor == doc.lines[2]);
	puts("Home navigation passed");
}

static void press_palette(BOOL commands)
{
	if (commands) SendMessageW(window, WM_KEYDOWN, VK_F1, 0);
	else press_ctrl('P', FALSE);
}

static void word_navigation(void)
{
	command(cmd_all);
	const wchar_t sample[] = L"foo.bar_b2 \t\r\né";
	edit(sample, _countof(sample)-1, 0);
	const int stops[] = {0, 3, 4, 7, 8, 10, 12, 14, 15};
	press_ctrl(VK_HOME, FALSE);
	press_ctrl(VK_LEFT, FALSE);
	assert(!doc.cursor);
	for (int i = 1; i < (int)_countof(stops); ++i) {
		press_ctrl(VK_RIGHT, FALSE);
		assert(doc.cursor == stops[i] && doc.anchor == doc.cursor);
	}
	press_ctrl(VK_RIGHT, FALSE);
	assert(doc.cursor == doc.length);
	for (int i = (int)_countof(stops)-2; i >= 0; --i) {
		press_ctrl(VK_LEFT, FALSE);
		assert(doc.cursor == stops[i] && doc.anchor == doc.cursor);
	}
	press_ctrl(VK_RIGHT, TRUE);
	assert(doc.anchor == 0 && doc.cursor == 3);
	press_ctrl(VK_RIGHT, TRUE);
	assert(doc.anchor == 0 && doc.cursor == 4);
	press_ctrl(VK_LEFT, TRUE);
	assert(doc.anchor == 0 && doc.cursor == 3);
	press_ctrl(VK_END, FALSE);
	press_ctrl(VK_LEFT, TRUE);
	assert(doc.anchor == 15 && doc.cursor == 14 && !wcscmp(doc.text, sample));
	puts("Word navigation and selection passed");
}

static void line_deletion(void)
{
	command(cmd_all);
	const wchar_t sample[] = L"one\r\ntwo\n\nlast";
	edit(sample, _countof(sample)-1, 0);
	doc.anchor = 0;
	doc.cursor = 3;
	press_ctrl('C', FALSE);
	doc.anchor = 1;
	doc.cursor = 6;
	press_ctrl('X', FALSE);
	assert(!wcscmp(doc.text,L"\nlast") && !doc.cursor && !doc.anchor);
	command(cmd_undo);
	assert(!wcscmp(doc.text,sample) && doc.anchor == 1 && doc.cursor == 6);
	command(cmd_redo);
	assert(!wcscmp(doc.text,L"\nlast"));
	command(cmd_undo);
	doc.anchor = doc.length-1;
	doc.cursor = 6;
	command(cmd_delete_line);
	assert(!wcscmp(doc.text,L"one") && doc.cursor == 3);
	command(cmd_undo);
	assert(!wcscmp(doc.text,sample) && doc.anchor == doc.length-1 && doc.cursor == 6);
	doc.anchor = doc.lines[1];
	doc.cursor = doc.lines[2];
	press_ctrl('X', FALSE);
	assert(!wcscmp(doc.text,L"one\r\n\nlast") && doc.cursor == 5);
	press_ctrl('X', FALSE);
	assert(!wcscmp(doc.text,L"one\r\nlast"));
	press_ctrl('X', FALSE);
	assert(!wcscmp(doc.text,L"one") && doc.cursor == 3);
	press_ctrl('X', FALSE);
	assert(!doc.length && doc.count == 1);
	press_ctrl('V', FALSE);
	assert(!wcscmp(doc.text,L"one"));
	test_clipboard = GlobalFree(test_clipboard);
	command(cmd_all);
	edit(L"first\r\nsecond\n", 14, 0);
	press_ctrl('X', FALSE);
	assert(!wcscmp(doc.text,L"first\r\nsecond"));
	press_ctrl(VK_HOME, FALSE);
	press_ctrl('X', FALSE);
	assert(!wcscmp(doc.text,L"second") && !doc.cursor);
	puts("Delete line and clipboard preservation passed");
}

static void word_deletion(void)
{
	command(cmd_all);
	edit(L"foo.bar", 7, 0);
	press_ctrl(VK_BACK, FALSE);
	assert(!wcscmp(doc.text, L"foo.") && doc.cursor == 4);
	command(cmd_undo);
	assert(!wcscmp(doc.text, L"foo.bar") && doc.cursor == 7 && doc.anchor == 7);
	press_ctrl(VK_HOME, FALSE);
	press_ctrl(VK_DELETE, FALSE);
	assert(!wcscmp(doc.text, L".bar") && !doc.cursor);
	command(cmd_all);
	const wchar_t sample[] = L"foo_é2 \t\r\n\U0001F600";
	edit(sample, _countof(sample)-1, 0);
	press_ctrl(VK_BACK, FALSE);
	assert(!wcscmp(doc.text, L"foo_é2 \t\r\n"));
	press_ctrl(VK_BACK, FALSE);
	assert(!wcscmp(doc.text, L"foo_é2 \t"));
	press_ctrl(VK_BACK, FALSE);
	press_ctrl(VK_BACK, FALSE);
	assert(!wcscmp(doc.text, L"foo_"));
	command(cmd_undo);
	press_ctrl(VK_HOME, FALSE);
	press_ctrl(VK_DELETE, FALSE);
	assert(!wcscmp(doc.text, L"_é2"));
	press_ctrl(VK_DELETE, FALSE);
	assert(!wcscmp(doc.text, L"é2"));
	doc.anchor = 1;
	press_ctrl(VK_BACK, FALSE);
	assert(!wcscmp(doc.text, L"2"));
	press_ctrl(VK_DELETE, FALSE);
	press_ctrl(VK_BACK, FALSE);
	assert(!doc.length && !doc.cursor);
	puts("Word deletion passed");
}

static void indentation_jumps(void)
{
	const wchar_t sample[] = L"\n\na {\n\tb\n\tb {\n\t\tc\n\t\tc\n\t}\n}";
	command(cmd_all);
	edit(sample,_countof(sample)-1,0);
	static const int jumps[][3] = { // Source line, offset and target line.
		{7,3,6}, {8,2,5}, {9,1,3}, {7,1,5}, {7,0,3},
		{6,3,7}, {5,2,8}, {3,1,9}, {7,1,8}, {7,0,9}
	};
	for (int i = 0; i < (int)_countof(jumps); ++i) {
		int from = jumps[i][0]-1, offset = jumps[i][1], to = jumps[i][2]-1;
		goal = -1;
		move_caret(&doc,doc.lines[from]+offset,FALSE);
		press_ctrl(to < from ? '8' : '9',FALSE);
		assert(doc.cursor == doc.lines[to]+offset && doc.anchor == doc.cursor);
	}
	goal = -1;
	move_caret(&doc,doc.lines[6],FALSE);
	press_ctrl('7',FALSE);
	assert(doc.cursor == doc.lines[4] && doc.anchor == doc.cursor);
	press_ctrl('7',FALSE);
	assert(doc.cursor == doc.lines[2]);
	press_ctrl('7',FALSE);
	assert(doc.cursor == doc.lines[2]);
	int width = tab_width;
	tab_width = 4;
	const wchar_t mixed[] = L"\tabcd\r\n\t\nouter\n\t\tdeep\n    x\n\tabcd";
	command(cmd_all);
	edit(mixed,_countof(mixed)-1,0);
	move_caret(&doc,line_end(&doc,0),FALSE);
	press_ctrl('8',FALSE);
	assert(doc.cursor == line_end(&doc,0));
	press_ctrl('9',FALSE);
	assert(doc.cursor == line_end(&doc,4) && goal == 8);
	press_ctrl('9',FALSE);
	assert(doc.cursor == doc.length);
	press_ctrl('9',FALSE);
	assert(doc.cursor == doc.length);
	press_modified(VK_UP,TRUE,FALSE,TRUE);
	assert(caret_count == 2);
	press_ctrl('8',FALSE);
	assert(caret_count == 2 && carets[0].pos == line_end(&doc,0) && carets[1].pos == line_end(&doc,4));
	press_ctrl('7',FALSE);
	assert(caret_count == 2 && carets[0].pos == line_end(&doc,0) && carets[1].pos == line_end(&doc,2));
	press_key(VK_ESCAPE,FALSE,FALSE);
	move_caret(&doc,line_end(&doc,3),FALSE);
	press_ctrl('7',FALSE);
	assert(doc.cursor == line_end(&doc,2));
	const wchar_t blank[] = L"\nouter\n\t{\n\n\n\t\twork();\r\n\n \t\n\t\tnext();\n\n\t}";
	command(cmd_all);
	edit(blank,_countof(blank)-1,0);
	for (int row = 3; row < 10; ++row) {
		if (!blank_line(&doc,row)) continue;
		goal = -1;
		move_caret(&doc,doc.lines[row],FALSE);
		press_ctrl('7',FALSE);
		assert(doc.cursor == doc.lines[2] && doc.anchor == doc.cursor);
		press_ctrl('7',FALSE);
		assert(doc.cursor == doc.lines[1]);
	}
	move_caret(&doc,0,FALSE);
	press_ctrl('7',FALSE);
	assert(!doc.cursor);
	tab_width = width;
	puts("Exact indentation jumps, whitespace, mixed tabs and multiple cursors passed");
}

static void vertical_jumps(void)
{
	const wchar_t blocks[] = L"1\n2\n3\n4\n5\n6\n7\n\n9\n10\n11\n12\n13\n14\n15\n16\n\n18\n19\n20\n\n\n\n\n25";
	command(cmd_all);
	edit(blocks, _countof(blocks)-1, 0);
	doc.anchor = doc.cursor = doc.lines[7];
	press_ctrl(VK_DOWN, FALSE);
	assert(doc.cursor == doc.lines[16] && doc.anchor == doc.cursor);
	press_ctrl(VK_UP, TRUE);
	assert(doc.cursor == doc.lines[7] && doc.anchor == doc.lines[16]);
	press_ctrl(VK_DOWN, TRUE);
	assert(doc.cursor == doc.lines[16] && doc.anchor == doc.cursor);
	doc.anchor = doc.cursor = doc.lines[19];
	press_ctrl(VK_DOWN, FALSE);
	assert(doc.cursor == doc.lines[24] && doc.anchor == doc.cursor);
	press_ctrl(VK_UP, TRUE);
	assert(doc.cursor == doc.lines[19] && doc.anchor == doc.lines[24]);
	press_ctrl(VK_UP, FALSE);
	assert(doc.cursor == doc.lines[16]);
	doc.anchor = doc.cursor = doc.lines[17];
	press_ctrl(VK_UP, FALSE);
	assert(doc.cursor == doc.lines[15]);
	assert(replace_range(&doc, doc.lines[21], doc.lines[24], NULL, 0));
	doc.anchor = doc.cursor = doc.lines[19];
	press_ctrl(VK_DOWN, FALSE);
	assert(doc.cursor == doc.lines[21] && doc.anchor == doc.cursor);
	press_ctrl(VK_UP, TRUE);
	assert(doc.cursor == doc.lines[19] && doc.anchor == doc.lines[21]);
	command(cmd_all);
	const wchar_t sample[] = L"foo\r\nfoo\nfoo\n\n \t\n\nlast\nline";
	edit(sample, _countof(sample)-1, 0);
	doc.anchor = doc.cursor = 2;
	press_ctrl(VK_DOWN, FALSE);
	assert(doc.cursor == doc.lines[3] && doc.anchor == doc.cursor);
	press_ctrl(VK_DOWN, TRUE);
	assert(doc.cursor == doc.lines[6]+2 && doc.anchor == doc.lines[3]);
	press_ctrl(VK_UP, TRUE);
	assert(doc.cursor == doc.lines[2]+2 && doc.anchor == doc.lines[3]);
	press_ctrl(VK_UP, FALSE);
	assert(!doc.cursor && !doc.anchor);
	doc.anchor = doc.cursor = doc.lines[6];
	press_ctrl(VK_DOWN, FALSE);
	assert(doc.cursor == doc.length && doc.anchor == doc.length);
	puts("Vertical whitespace jumps passed");
}

static void type_query(const wchar_t *s)
{
	while (*s) {
		if (*s == '\b') press_key(VK_BACK,FALSE,FALSE);
		else SendMessageW(window, WM_CHAR, *s, 0);
		++s;
	}
}

static void find_tests(void)
{
	wchar_t temp[MAX_PATH], dir[MAX_PATH];
	assert(GetFullPathNameW(L"build",MAX_PATH,dir,NULL));
	assert(GetTempFileNameW(dir,L"fnd",0,temp));
	wcscpy_s(finder.file,MAX_PATH,temp);
	load_find_options();
	assert(!finder.options && !finder.count);
	command(cmd_all);
	const wchar_t sample[] = L"FOO foobar foo\r\nFoo foo\nfoo. \U0001F600foo\n";
	edit(sample,_countof(sample)-1,0);
	int cursor = doc.cursor, scroll = top;
	record_position();
	press_ctrl('F',FALSE);
	assert(palette == find_palette && !query.length);
	type_query(L"foo");
	assert(finder.matches == 7 && !finder.count && !finder.message);
	type_query(L"b");
	assert(finder.matches == 1 && doc.cursor == cursor && doc.anchor == cursor);
	type_query(L"z");
	assert(!finder.matches && !finder.message);
	type_query(L"\b\b");
	assert(finder.matches == 7 && !finder.count);
	assert(paint(400,200) && doc.cursor == cursor && top == scroll && !finder.pattern);
	type_query(L"\r");
	assert(!palette && doc.anchor == 0 && doc.cursor == 3);
	assert(match_selected() && finder.current == 1 && finder.total == 7 && find_banner(400,FALSE) < 400);
	press_alt(VK_LEFT);
	assert(doc.cursor == cursor && !match_selected());
	press_alt(VK_RIGHT);
	assert(doc.cursor == 3);
	press_key(VK_F3,FALSE,FALSE);
	assert(doc.anchor == 4 && doc.cursor == 7);
	assert(finder.current == 2 && finder.total == 7);
	press_key(VK_F3,FALSE,TRUE);
	assert(doc.anchor == 0 && finder.current == 1);
	press_key(VK_F3,FALSE,TRUE);
	assert(doc.cursor == line_end(&doc,2) && doc.anchor == doc.cursor-3);
	assert(finder.current == 7 && finder.total == 7);
	press_key(VK_F3,FALSE,FALSE);
	assert(!doc.anchor && doc.cursor == 3 && finder.current == 1);

	press_ctrl('F',FALSE);
	assert(!wcscmp(query.text,L"foo") && !query.anchor && query.cursor == 3);
	assert(finder.matches == 7);
	press_key(VK_F2,FALSE,FALSE);
	assert(finder.matches == 5 && !finder.active);
	Layout p = palette_layout();
	SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(p.x+p.w/2,p.list+5));
	assert(finder.options == (find_case|find_word) && !doc.anchor && doc.cursor == 3);
	assert(finder.matches == 4 && !finder.active);
	type_query(L"\r");
	assert(!palette && doc.anchor == 11 && doc.cursor == 14);
	press_key(VK_F3,FALSE,FALSE);
	assert(doc.anchor == doc.lines[1]+4);
	press_ctrl('F',FALSE);
	press_key(VK_F5,FALSE,FALSE);
	type_query(L"[");
	assert(finder.message && !finder.matches && doc.anchor == doc.lines[1]+4);
	type_query(L"\r");
	assert(palette == find_palette && finder.message && doc.anchor == doc.lines[1]+4);
	press_ctrl('A',FALSE);
	type_query(L"f[o]{2}\\.\r");
	assert(!palette && doc.anchor == doc.lines[2] && doc.cursor == doc.anchor+4);
	press_ctrl('F',FALSE);
	press_key(VK_UP,FALSE,FALSE);
	assert(!wcscmp(query.text,L"foo") && finder.matches == 4);
	press_key(VK_DOWN,FALSE,FALSE);
	assert(!wcscmp(query.text,L"f[o]{2}\\.") && finder.matches == 1);
	type_query(L"missing\r");
	assert(finder.message && palette == find_palette && doc.anchor == doc.lines[2]);
	press_key(VK_F4,FALSE,FALSE);
	press_ctrl('A',FALSE);
	type_query(L"(?=foo)");
	assert(finder.matches == 5 && doc.anchor == doc.lines[2]);
	type_query(L"\r");
	assert(!palette && doc.cursor == doc.lines[2] && doc.anchor == doc.cursor && finder.current == 4);
	press_key(VK_F3,FALSE,FALSE);
	assert(doc.cursor == line_end(&doc,2)-3 && doc.anchor == doc.cursor);
	assert(finder.current == 5 && finder.total == 5);
	press_ctrl('F',FALSE);
	press_key(VK_F4,FALSE,FALSE);
	type_query(L"discard");
	press_key(VK_ESCAPE,FALSE,FALSE);
	press_key(VK_F3,FALSE,TRUE);
	assert(doc.cursor == doc.lines[2] && doc.anchor == doc.cursor);
	assert(finder.options == 7 && finder.active == (find_case|find_regex));
	free_find();
	wcscpy_s(finder.file,MAX_PATH,temp);
	load_find_options();
	assert(finder.options == 7 && !finder.count && !finder.pattern);
	press_key(VK_F3,FALSE,FALSE);
	assert(palette == find_palette && !query.length);
	press_key(VK_F2,FALSE,FALSE);
	press_key(VK_F4,FALSE,FALSE);
	press_key(VK_F5,FALSE,FALSE);
	assert(!finder.options);
	close_palette();
	command(cmd_all);
	wchar_t lines[101];
	wmemset(lines,'\n',100);
	lines[50] = '.';
	edit(lines,100,0);
	press_palette(TRUE);
	type_query(L"find\r.\r");
	assert(!palette && doc.anchor == 50 && doc.cursor == 51 && top == 50-rows/2);
	type_query(L"x");
	press_key(VK_F3,FALSE,FALSE);
	assert(palette == find_palette && finder.message);
	close_palette();
	command(cmd_all);
	edit(L"aaaa",4,0);
	press_ctrl('F',FALSE);
	type_query(L"aa\r");
	assert(!doc.anchor && doc.cursor == 2);
	type_query(L"x");
	press_key(VK_F3,FALSE,FALSE);
	assert(doc.anchor == 1 && doc.cursor == 3);
	assert(finder.current == 1 && finder.total == 1);
	enum { dense = 250000 };
	wchar_t *many = malloc(dense*sizeof(*many));
	assert(many);
	command(cmd_all);
	wmemset(many,'a',dense);
	edit(many,dense,0);
	free(many);
	doc.anchor = 2;
	doc.cursor = 5;
	scroll = top;
	press_ctrl('F',FALSE);
	type_query(L"a");
	for (int i = 0; finder.counter && i < 1000; ++i) SendMessageW(window,WM_TIMER,4,0);
	assert(!finder.counter && !finder.message && finder.matches == dense);
	press_key(VK_F5,FALSE,FALSE);
	for (int i = 0; finder.counter && i < 1000; ++i) SendMessageW(window,WM_TIMER,4,0);
	assert(!finder.counter && !finder.message && finder.matches == dense);
	press_key(VK_F5,FALSE,FALSE);
	type_query(L"b");
	assert(!finder.matches && !finder.message);
	type_query(L"\b");
	close_palette();
	assert(!finder.counter && doc.anchor == 2 && doc.cursor == 5 && top == scroll);
	command(cmd_undo);
	free_find();
	assert(DeleteFileW(temp));
	puts("Find options, history, navigation, centering and persistence passed");
}

static void replace_tests(void)
{
	command(cmd_all);
	const wchar_t sample[] = L"x\r\ngap\r\nx x\r\nend";
	edit(sample,_countof(sample)-1,0);
	for (int mode = 0; mode < 2; ++mode) {
		for (int row = 1; row <= 3; ++row) {
			move_caret(&doc,line_end(&doc,row),FALSE);
			press_ctrl(mode ? 'H' : 'F',FALSE);
			type_query(L"x\r");
			assert(match_selected() && finder.total == 3);
			assert(doc.anchor == (row == 3 ? 0 : doc.lines[2]));
			assert(finder.current == (row == 3 ? 1 : 2));
			press_key(VK_ESCAPE,FALSE,FALSE);
		}
	}
	command(cmd_all);
	edit(L"aaaaaaaaaa",10,0);
	press_ctrl('F',FALSE);
	type_query(L"a\r");
	assert(match_selected() && finder.current == 1 && finder.total == 10);
	press_key(VK_F3,FALSE,FALSE);
	assert(doc.anchor == 1 && finder.current == 2 && finder.total == 10);
	press_key(VK_ESCAPE,FALSE,FALSE);
	assert(find_banner(400,FALSE) == 400);
	press_ctrl('H',FALSE);
	type_query(L"a\r");
	assert(finder.current == 1 && finder.total == 10);
	press_key(VK_DOWN,FALSE,FALSE);
	assert(finder.current == 2 && finder.total == 10);
	press_key(VK_UP,FALSE,FALSE);
	type_query(L"\r");
	assert(!doc.anchor && doc.length == 9 && finder.current == 1 && finder.total == 9);
	press_key(VK_ESCAPE,FALSE,FALSE);
	assert(!match_selected() && !replacing.remaining);
	command(cmd_all);
	edit(L"foo foo foo",11,0);
	press_ctrl('H',FALSE);
	assert(palette == replace_palette && !replace_all_files && active_document() == &query);
	type_query(L"foo");
	assert(finder.matches == 3 && doc.cursor == 11 && doc.anchor == 11);
	press_key(VK_TAB,FALSE,FALSE);
	assert(active_document() == &replace_input);
	type_query(L"longer");
	press_ctrl('Z',FALSE);
	assert(!wcscmp(replace_input.text,L"longe") && !wcscmp(query.text,L"foo"));
	press_ctrl('Z',TRUE);
	press_key(VK_TAB,FALSE,TRUE);
	assert(active_document() == &query && !wcscmp(replace_input.text,L"longer"));
	assert(paint(400,200) && finder.matches == 3 && doc.cursor == 11);
	press_key(VK_RETURN,FALSE,FALSE);
	assert(!palette && replacing.remaining == 3 && !doc.anchor && doc.cursor == 3 && paint(400,200));
	assert(finder.current == 1 && finder.total == 3);
	press_key(VK_UP,FALSE,FALSE);
	assert(doc.anchor == 8 && doc.cursor == 11 && finder.current == 3);
	press_key(VK_DOWN,FALSE,FALSE);
	press_key(VK_DOWN,FALSE,FALSE);
	assert(doc.anchor == 4 && doc.cursor == 7);
	assert(finder.current == 2 && finder.total == 3);
	type_query(L"\r");
	assert(!wcscmp(doc.text,L"foo longer foo") && doc.anchor == 11 && doc.cursor == 14);
	assert(finder.current == 2 && finder.total == 2);
	type_query(L"\r");
	assert(!doc.anchor && doc.cursor == 3 && replacing.remaining == 1);
	assert(finder.current == 1 && finder.total == 1);
	press_key(VK_ESCAPE,FALSE,FALSE);
	assert(!replacing.remaining && !wcscmp(doc.text,L"foo longer longer"));
	command(cmd_undo);
	command(cmd_undo);
	assert(!wcscmp(doc.text,L"foo foo foo"));
	press_ctrl('H',FALSE);
	type_query(L"nomatch\r");
	assert(palette == replace_palette && finder.message && !replacing.remaining);
	command(cmd_all);
	type_query(L"foo\r\r");
	assert(finder.current == 1 && finder.total == 2);
	type_query(L"\r\r");
	assert(!match_selected());
	assert(!palette && !replacing.remaining && !wcscmp(doc.text,L"  "));
	command(cmd_all);
	edit(L"abc",3,0);
	press_ctrl('H',FALSE);
	finder.options = find_regex;
	type_query(L"(?=.)");
	assert(finder.matches == 3);
	press_key(VK_TAB,FALSE,FALSE);
	type_query(L"x\r\r\r\r");
	assert(!replacing.remaining && !wcscmp(doc.text,L"xaxbxc"));
	press_ctrl('H',FALSE);
	type_query(L"[");
	assert(finder.message && !finder.matches);
	Layout layout = palette_layout();
	SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(layout.x+2*pad,layout.list-pad-4));
	SendMessageW(window,WM_LBUTTONUP,0,0);
	assert(replacement_focus && active_document() == &replace_input);
	type_query(L"text");
	assert(!wcscmp(query.text,L"[") && !wcscmp(replace_input.text,L"text"));
	press_key(VK_ESCAPE,FALSE,FALSE);
	assert(!palette && !replacing.remaining && !wcscmp(doc.text,L"xaxbxc"));
	press_ctrl('H',FALSE);
	type_query(L"a\r");
	assert(replacing.remaining);
	press_key(VK_RIGHT,FALSE,FALSE);
	assert(!replacing.remaining);
	free_find();
	puts("Find and Replace fields, navigation, deletion, undo and zero-width matches passed");
}

static void occurrence_cursors(void)
{
	command(cmd_all);
	const wchar_t source[] = L"foo\nfoobar Foo\nbar\nfoo";
	edit(source,_countof(source)-1,0);
	doc.anchor = doc.length;
	doc.cursor = doc.lines[3];
	assert(paint(400,200) && !gpu.used);
	SelectionMatches m = {.start = doc.cursor, .length = 3};
	for (int row = 0; row < 4; ++row) {
		paint_line(&doc,row,0,0,0,20,doc.cursor,doc.anchor,no_braces,&m);
		int highlights = 0;
		for (int i = 0; i < (int)gpu.used; ++i) {
			UINT color = gpu.batch[i].color & 0xffffff;
			if (color != selection_color && color != occurrence_color) continue;
			assert(color == (row == 3 ? selection_color : occurrence_color));
			assert(i == 2*highlights);
			++highlights;
		}
		assert(highlights == (row == 2 ? 0 : 3));
		flush_batch();
	}
	m = (SelectionMatches){.start = doc.cursor, .length = 3};
	assert(matching_cell(&m,doc.lines[1]+1) && matching_cell(&m,doc.lines[1]+2));
	assert(!matching_cell(&m,doc.lines[1]+3));
	command(cmd_all);
	const wchar_t repeated[] = L"aba\r\nx\n ababa\r\nx";
	edit(repeated,_countof(repeated)-1,0);
	m = (SelectionMatches){.start = 0, .length = 3};
	int offset = doc.lines[2]+1;
	for (int i = 0; i < 5; ++i) assert(matching_cell(&m,offset+i));
	assert(!matching_cell(&m,offset+5));
	m = (SelectionMatches){.start = 0, .length = 6};
	assert(matching_cell(&m,doc.lines[3])); // The match starts above the viewport.
	command(cmd_all);
	const wchar_t sample[] = L"one one ONE\r\none";
	edit(sample,_countof(sample)-1,0);
	doc.anchor = doc.cursor = 1;
	press_ctrl('D',FALSE);
	assert(!caret_count && doc.anchor == 0 && doc.cursor == 3);
	press_ctrl('D',FALSE);
	assert(caret_count == 2 && carets[0].anchor == 0 && doc.anchor == 4 && doc.cursor == 7);
	m = (SelectionMatches){.start = doc.anchor, .length = 3};
	assert(!matching_cell(&m,0) && !matching_cell(&m,4) && matching_cell(&m,doc.lines[1]));
	press_ctrl('K',FALSE);
	assert(caret_count == 2 && carets[0].anchor == 0 && doc.cursor == doc.length);
	type_query(L"hi");
	assert(!wcscmp(doc.text,L"hi one ONE\r\nhi"));
	command(cmd_undo);
	command(cmd_undo);
	assert(!wcscmp(doc.text,sample) && caret_count == 2 && doc.cursor == doc.length);
	press_ctrl('D',FALSE);
	assert(caret_count == 3 && primary_index == 1 && doc.cursor == 7);
	press_ctrl('D',FALSE);
	press_ctrl('K',FALSE);
	assert(caret_count == 3 && primary_index == 1 && doc.cursor == 7);
	type_query(L"!");
	assert(!wcscmp(doc.text,L"! ! ONE\r\n!") && doc.cursor == 3);
	command(cmd_undo);
	assert(primary_index == 1 && doc.cursor == 7);
	command(cmd_redo);
	assert(primary_index == 1 && doc.cursor == 3);
	press_key(VK_ESCAPE,FALSE,FALSE);
	assert(!caret_count && doc.cursor == 3);
	command(cmd_all);
	edit(L"aaaaaa",6,0);
	doc.anchor = 6;
	doc.cursor = 4;
	press_ctrl('K',FALSE);
	assert(!caret_count && doc.anchor == 2 && doc.cursor == 0);
	press_palette(TRUE);
	type_query(L"add next occurrence\r");
	assert(!palette && caret_count == 2 && doc.anchor == 4 && doc.cursor == 2);
	press_ctrl('K',FALSE);
	assert(caret_count == 2 && doc.anchor == 6 && doc.cursor == 4);
	press_ctrl('K',FALSE);
	assert(caret_count == 2 && doc.anchor == 4 && doc.cursor == 2);
	press_ctrl('D',FALSE);
	type_query(L"x");
	assert(!wcscmp(doc.text,L"xxx"));
	command(cmd_all);
	puts("Add and skip occurrences, wraparound and primary cursor history passed");
}

static void line_move_tests(void)
{
	command(cmd_all);
	const wchar_t sample[] = L"\tab\r\n\nlast";
	edit(sample,_countof(sample)-1,0);
	move_caret(&doc,2,FALSE);
	Edit *before = doc.undo;
	press_modified(VK_UP,FALSE,FALSE,TRUE);
	assert(doc.undo == before && doc.cursor == 2);
	assert(!doc.bookmarks.count);
	toggle_bookmark();
	press_modified(VK_DOWN,FALSE,FALSE,TRUE);
	assert(!wcscmp(doc.text,L"\r\n\tab\nlast") && doc.cursor == 4 && doc.anchor == 4);
	assert(doc.bookmarks.items[0].row == 1);
	press_modified(VK_DOWN,FALSE,FALSE,TRUE);
	assert(!wcscmp(doc.text,L"\r\nlast\n\tab") && doc.cursor == doc.length-1);
	assert(doc.bookmarks.items[0].row == 2);
	before = doc.undo;
	press_modified(VK_DOWN,FALSE,FALSE,TRUE);
	assert(doc.undo == before);
	command(cmd_undo);
	assert(doc.cursor == 4 && doc.bookmarks.items[0].row == 1);
	command(cmd_redo);
	assert(doc.cursor == doc.length-1 && doc.bookmarks.items[0].row == 2);
	toggle_bookmark();
	doc.anchor = doc.length;
	doc.cursor = doc.lines[1];
	command(cmd_line_cursors);
	press_modified(VK_UP,FALSE,FALSE,TRUE);
	assert(!wcscmp(doc.text,L"last\r\n\tab\n") && caret_count == 2 && !primary_index);
	assert(carets[0].pos == 4 && carets[1].pos == 9);
	command(cmd_undo);
	assert(caret_count == 2 && carets[0].pos == 6 && carets[1].pos == doc.length);
	command(cmd_redo);
	assert(caret_count == 2 && carets[0].pos == 4 && carets[1].pos == 9);
	press_modified(VK_DOWN,FALSE,FALSE,TRUE);
	assert(!wcscmp(doc.text,L"\r\nlast\n\tab") && caret_count == 2);
	press_key(VK_ESCAPE,FALSE,FALSE);

	command(cmd_all);
	const wchar_t repeated[] = L"x\nabc\nx x\nz\nx";
	edit(repeated,_countof(repeated)-1,0);
	doc.anchor = 0;
	doc.cursor = 1;
	for (int i = 0; i < 3; ++i) press_ctrl('D',FALSE);
	press_modified(VK_UP,FALSE,FALSE,TRUE);
	assert(!wcscmp(doc.text,L"x\nx x\nabc\nx\nz") && caret_count == 4);
	assert(carets[0].pos == 1 && carets[1].pos == 3 && carets[2].pos == 5 && carets[3].pos == 11);
	command(cmd_undo);
	assert(!wcscmp(doc.text,repeated) && caret_count == 4 && primary_index == 3);
	press_key(VK_ESCAPE,FALSE,FALSE);
	puts("Alt line moves, boundaries, adjacent and shared lines, bookmarks and history passed");
}

static void selected_line_tests(void)
{
	BOOL crlf = doc.crlf;
	doc.crlf = FALSE;
	command(cmd_all);
	const wchar_t sample[] = L"top\none\r\ntwo\nend";
	edit(sample,_countof(sample)-1,0);
	doc.anchor = doc.lines[1]+1;
	doc.cursor = doc.lines[2]+2;
	press_modified(VK_UP,FALSE,FALSE,TRUE);
	assert(!wcscmp(doc.text,L"one\ntwo\r\ntop\nend"));
	assert(doc.anchor == 1 && doc.cursor == doc.lines[1]+2);
	press_modified(VK_DOWN,FALSE,FALSE,TRUE);
	assert(!wcscmp(doc.text,sample));
	assert(doc.anchor == doc.lines[1]+1 && doc.cursor == doc.lines[2]+2);
	press_modified(VK_DOWN,FALSE,TRUE,TRUE);
	assert(!wcscmp(doc.text,L"top\none\r\ntwo\none\r\ntwo\nend"));
	assert(doc.anchor == doc.lines[3]+1 && doc.cursor == doc.lines[4]+2);
	command(cmd_undo);
	assert(!wcscmp(doc.text,sample));
	command(cmd_redo);
	assert(doc.anchor == doc.lines[3]+1 && doc.cursor == doc.lines[4]+2);
	command(cmd_undo);
	doc.anchor = doc.lines[3];
	doc.cursor = doc.lines[1];
	press_modified(VK_UP,FALSE,TRUE,TRUE);
	assert(!wcscmp(doc.text,L"top\none\r\ntwo\none\r\ntwo\nend"));
	assert(doc.anchor == doc.lines[3] && doc.cursor == doc.lines[1]);
	command(cmd_undo);
	press_modified(VK_DOWN,FALSE,FALSE,TRUE);
	assert(!wcscmp(doc.text,L"top\nend\r\none\ntwo"));
	assert(doc.anchor == doc.length && doc.cursor == doc.lines[2]);
	command(cmd_undo);
	assert(doc.anchor == doc.lines[3] && doc.cursor == doc.lines[1]);
	command(cmd_redo);
	assert(doc.anchor == doc.length && doc.cursor == doc.lines[2]);

	command(cmd_all);
	const wchar_t repeated[] = L"a\none\ntwo\nb\none\ntwo\nc";
	edit(repeated,_countof(repeated)-1,0);
	doc.anchor = doc.lines[1];
	doc.cursor = line_end(&doc,2);
	press_ctrl('D',FALSE);
	assert(caret_count == 2);
	press_modified(VK_DOWN,FALSE,TRUE,TRUE);
	assert(!wcscmp(doc.text,L"a\none\ntwo\none\ntwo\nb\none\ntwo\none\ntwo\nc"));
	assert(carets[0].anchor == doc.lines[3] && carets[0].pos == line_end(&doc,4));
	assert(carets[1].anchor == doc.lines[8] && carets[1].pos == line_end(&doc,9));
	command(cmd_undo);
	press_modified(VK_UP,FALSE,FALSE,TRUE);
	assert(!wcscmp(doc.text,L"one\ntwo\na\none\ntwo\nb\nc"));
	assert(carets[0].anchor == 0 && carets[0].pos == line_end(&doc,1));
	assert(carets[1].anchor == doc.lines[3] && carets[1].pos == line_end(&doc,4));
	press_key(VK_ESCAPE,FALSE,FALSE);
	doc.crlf = crlf;
	puts("Selected line moves and copies, reversed endpoints and multiple selections passed");
}

static void duplicate_lines(void)
{
	BOOL crlf = doc.crlf;
	doc.crlf = TRUE;
	command(cmd_all);
	edit(L"\tab\r\n\r\nlast",11,0);
	move_caret(&doc,2,FALSE);
	press_modified(VK_UP,FALSE,TRUE,TRUE);
	assert(!wcscmp(doc.text,L"\tab\r\n\tab\r\n\r\nlast") && doc.cursor == 2);
	command(cmd_undo);
	move_caret(&doc,doc.length-1,FALSE);
	press_modified(VK_DOWN,FALSE,TRUE,TRUE);
	assert(!wcscmp(doc.text,L"\tab\r\n\r\nlast\r\nlast") && doc.cursor == doc.length-1);
	command(cmd_undo);
	command(cmd_all);
	command(cmd_line_cursors);
	press_modified(VK_DOWN,FALSE,TRUE,TRUE);
	assert(!wcscmp(doc.text,L"\tab\r\n\tab\r\n\r\n\r\nlast\r\nlast"));
	assert(caret_count == 3 && primary_index == 2);
	for (int i = 0; i < 3; ++i) assert(carets[i].pos == line_end(&doc,2*i+1));
	command(cmd_undo);
	assert(caret_count == 3 && doc.count == 3);
	press_modified(VK_UP,FALSE,TRUE,TRUE);
	for (int i = 0; i < 3; ++i) assert(carets[i].pos == line_end(&doc,2*i));
	press_key(VK_ESCAPE,FALSE,FALSE);
	doc.crlf = FALSE;
	command(cmd_all);
	edit(L"ab ab\nend",9,0);
	doc.anchor = 0;
	doc.cursor = 2;
	press_ctrl('D',FALSE);
	press_modified(VK_DOWN,FALSE,TRUE,TRUE);
	assert(!wcscmp(doc.text,L"ab ab\nab ab\nend") && caret_count == 2);
	assert(carets[0].pos == 8 && carets[1].pos == 11);
	command(cmd_undo);
	assert(caret_count == 2 && carets[0].anchor == 0 && carets[1].anchor == 3);
	command(cmd_redo);
	assert(caret_count == 2 && carets[0].pos == 8 && carets[1].pos == 11);
	press_key(VK_ESCAPE,FALSE,FALSE);
	doc.crlf = crlf;
	puts("Duplicate line above and below, shared lines and multi-cursor history passed");
}

static void indentation_tests(void)
{
	command(cmd_all);
	const wchar_t sample[] = L"\t\tab ab\r\n  skip\n\tab\n\tlast";
	edit(sample,_countof(sample)-1,0);
	doc.anchor = doc.lines[3];
	doc.cursor = 1;
	press_key(VK_TAB,FALSE,FALSE);
	assert(!wcscmp(doc.text,L"\t\t\tab ab\r\n\t  skip\n\t\tab\n\tlast"));
	assert(doc.anchor == doc.lines[3] && doc.cursor == 2);
	command(cmd_undo);
	assert(!wcscmp(doc.text,sample) && doc.anchor == doc.lines[3] && doc.cursor == 1);
	command(cmd_redo);
	assert(doc.anchor == doc.lines[3] && doc.cursor == 2);
	press_key(VK_TAB,FALSE,TRUE);
	assert(!wcscmp(doc.text,sample) && doc.anchor == doc.lines[3] && doc.cursor == 1);
	press_key(VK_TAB,FALSE,TRUE);
	assert(!palette && !wcscmp(doc.text,L"\tab ab\r\n  skip\nab\n\tlast"));
	assert(doc.anchor == doc.lines[3] && !doc.cursor);
	command(cmd_undo);
	assert(!wcscmp(doc.text,sample) && doc.anchor == doc.lines[3] && doc.cursor == 1);
	doc.anchor = 2;
	doc.cursor = 4;
	press_ctrl('D',FALSE);
	press_ctrl('D',FALSE);
	press_key(VK_TAB,FALSE,TRUE);
	assert(!wcscmp(doc.text,L"\tab ab\r\n  skip\nab\n\tlast"));
	assert(caret_count == 3 && carets[0].pos == 3 && carets[1].pos == 6 && doc.cursor == doc.lines[2]+2);
	command(cmd_undo);
	assert(!wcscmp(doc.text,sample) && caret_count == 3 && carets[0].pos == 4);
	command(cmd_redo);
	assert(caret_count == 3 && carets[0].pos == 3);
	single_cursor();
	doc.anchor = doc.cursor = 0;
	press_key(VK_TAB,FALSE,TRUE);
	assert(!doc.cursor && !wcscmp(doc.text,L"ab ab\r\n  skip\nab\n\tlast"));
	Edit *undo = doc.undo;
	press_key(VK_TAB,FALSE,TRUE);
	assert(doc.undo == undo);
}

static void line_comment_tests(void)
{
	CommentStyle original = doc.comments;
	assert(parse_hotkey(L"CTRL+Ç") == parse_hotkey(L"Ctrl+ç"));
	assert(parse_hotkey(L"Ctrl+Slash") == parse_hotkey(L"Ctrl+ç"));
	assert(bound_command(parse_hotkey(L"Ctrl+ç")) == cmd_toggle_comment);
	doc.comments = comment_style(L"main.cpp");
	command(cmd_all);
	const wchar_t sample[] = L"\t  foo\r\n  // bar\nlast";
	edit(sample,_countof(sample)-1,0);
	doc.anchor = doc.lines[2];
	doc.cursor = 4;
	press_ctrl(VK_OEM_2,FALSE);
	assert(!wcscmp(doc.text,L"\t  // foo\r\n  // // bar\nlast"));
	assert(doc.anchor == doc.lines[2] && doc.cursor == 7);
	command(cmd_undo);
	assert(!wcscmp(doc.text,sample) && doc.anchor == doc.lines[2] && doc.cursor == 4);
	command(cmd_redo);
	assert(doc.anchor == doc.lines[2] && doc.cursor == 7);
	press_ctrl(VK_OEM_2,FALSE);
	assert(!wcscmp(doc.text,sample) && doc.cursor == 4);

	doc.comments = comment_style(L"notes.md");
	command(cmd_toggle_comment);
	assert(!wcscmp(doc.text,L"\t  // foo\r\n  // // bar\nlast"));
	command(cmd_toggle_comment);
	assert(!wcscmp(doc.text,sample));

	doc.comments = comment_style(L"main.py");
	command(cmd_all);
	const wchar_t repeated[] = L"ab ab\nskip\n\tab";
	edit(repeated,_countof(repeated)-1,0);
	doc.anchor = 0;
	doc.cursor = 2;
	press_ctrl('D',FALSE);
	press_ctrl('D',FALSE);
	assert(caret_count == 3);
	press_ctrl(VK_OEM_2,FALSE);
	assert(!wcscmp(doc.text,L"# ab ab\nskip\n\t# ab"));
	assert(caret_count == 3 && carets[0].pos == 4 && carets[1].pos == 7 && doc.cursor == doc.length);
	command(cmd_undo);
	assert(!wcscmp(doc.text,repeated) && caret_count == 3 && carets[0].pos == 2);
	command(cmd_redo);
	assert(caret_count == 3 && carets[0].pos == 4);
	command(cmd_toggle_comment);
	assert(!wcscmp(doc.text,repeated) && caret_count == 3);
	single_cursor();

	doc.comments = comment_style(L"data.sql");
	command(cmd_all);
	edit(L"--word\n\t",8,0);
	move_caret(&doc,1,FALSE);
	command(cmd_toggle_comment);
	assert(!wcscmp(doc.text,L"word\n\t") && !doc.cursor);
	move_caret(&doc,doc.length,FALSE);
	press_palette(TRUE);
	type_query(L"toggle_line_comment\r");
	assert(!wcscmp(doc.text,L"word\n\t-- ") && doc.cursor == doc.length);
	command(cmd_toggle_comment);
	assert(!wcscmp(doc.text,L"word\n\t") && doc.cursor == doc.length);
	doc.comments = original;
	puts("Toggle line comments, mixed indentation, selections and multiple cursors passed");
}

static void vertical_cursor_tests(void)
{
	int width = tab_width;
	tab_width = 4;
	const wchar_t sample[] = L"abcdef\r\nx\n\tab\n\n123456";
	command(cmd_all);
	edit(sample,_countof(sample)-1,0);
	move_caret(&doc,doc.lines[2]+2,FALSE);
	goal = -1;
	Edit *before = doc.undo;
	press_modified(VK_DOWN,TRUE,FALSE,TRUE);
	assert(caret_count == 2 && doc.cursor == doc.lines[3] && goal == 5);
	press_modified(VK_DOWN,TRUE,FALSE,TRUE);
	assert(caret_count == 3 && doc.cursor == doc.lines[4]+5 && primary_index == 2);
	press_modified(VK_DOWN,TRUE,FALSE,TRUE);
	assert(caret_count == 3 && primary_index == 2);
	press_modified(VK_UP,TRUE,FALSE,TRUE);
	assert(caret_count == 4 && doc.cursor == line_end(&doc,1) && goal == 5);
	press_modified(VK_UP,TRUE,FALSE,TRUE);
	press_modified(VK_UP,TRUE,FALSE,TRUE);
	assert(caret_count == 5 && !primary_index && doc.cursor == 5 && doc.undo == before);
	SendMessageW(window,WM_CHAR,'!',0);
	assert(!wcscmp(doc.text,L"abcde!f\r\nx!\n\ta!b\n!\n12345!6"));
	command(cmd_undo);
	assert(!wcscmp(doc.text,sample) && caret_count == 5 && !primary_index);
	press_key(VK_ESCAPE,FALSE,FALSE);
	assert(!caret_count && doc.cursor == 5);
	press_palette(TRUE);
	type_query(L"add cursor below\r");
	assert(!palette && caret_count == 2 && doc.cursor == line_end(&doc,1));
	press_key(VK_ESCAPE,FALSE,FALSE);
	tab_width = width;
	puts("Vertical cursor addition, preferred columns, boundaries and undo passed");
}

static void multiple_cursors(void)
{
	const wchar_t sample[] = L"one\r\n\n\t\U0001F600\nlast";
	command(cmd_all);
	edit(sample,_countof(sample)-1,0);
	doc.anchor = 1;
	doc.cursor = doc.lines[3];
	press_ctrl('L',TRUE);
	assert(caret_count == 3 && doc.cursor == doc.anchor && doc.cursor == line_end(&doc,2));
	for (int i = 0; i < caret_count; ++i) assert(carets[i].pos == line_end(&doc,i));
	assert(paint(400,200));
	SendMessageW(window,WM_CHAR,'!',0);
	assert(!wcscmp(doc.text,L"one!\r\n!\n\t\U0001F600!\nlast"));
	press_key(VK_LEFT,FALSE,TRUE);
	assert(paint(400,200));
	press_ctrl('C',FALSE);
	assert(!wcscmp(GlobalLock(test_clipboard),L"!\r\n!\r\n!"));
	GlobalUnlock(test_clipboard);
	test_clipboard = GlobalFree(test_clipboard);
	SendMessageW(window,WM_CHAR,'?',0);
	assert(!wcscmp(doc.text,L"one?\r\n?\n\t\U0001F600?\nlast"));
	press_key(VK_BACK,FALSE,FALSE);
	assert(!wcscmp(doc.text,sample));
	press_ctrl('Z',FALSE);
	assert(!wcscmp(doc.text,L"one?\r\n?\n\t\U0001F600?\nlast") && caret_count == 3);
	press_ctrl('Z',FALSE);
	assert(caret_count == 3 && !wcscmp(doc.text,L"one!\r\n!\n\t\U0001F600!\nlast"));
	for (int i = 0; i < caret_count; ++i) {
		assert(carets[i].anchor == line_end(&doc,i));
		assert(carets[i].pos == carets[i].anchor-1);
	}
	press_ctrl('Y',FALSE);
	assert(caret_count == 3 && carets[0].pos == carets[0].anchor);
	press_ctrl('Z',TRUE);
	assert(!wcscmp(doc.text,sample) && caret_count == 3);
	press_ctrl('Z',FALSE);
	SendMessageW(window,WM_CHAR,'+',0);
	assert(!doc.redo && !wcscmp(doc.text,L"one?+\r\n?+\n\t\U0001F600?+\nlast"));
	press_ctrl('Z',FALSE);
	press_key(VK_BACK,FALSE,FALSE);
	assert(!wcscmp(doc.text,sample) && caret_count == 3);
	press_key(VK_ESCAPE,FALSE,FALSE);

	doc.anchor = doc.length;
	doc.cursor = doc.lines[2]+1;
	press_palette(TRUE);
	type_query(L"add cursors\r");
	assert(!palette && caret_count == 2 && doc.cursor == line_end(&doc,2));
	press_key(VK_BACK,FALSE,FALSE);
	assert(!wcscmp(doc.text,L"one\r\n\n\t\nlas"));
	BOOL crlf = doc.crlf;
	doc.crlf = FALSE;
	SendMessageW(window,WM_CHAR,'\r',0);
	doc.crlf = crlf;
	assert(!wcscmp(doc.text,L"one\r\n\n\t\n\t\nlas\n") && caret_count == 2);
	press_ctrl('Z',FALSE);
	assert(caret_count == 2 && primary_index == 0 && doc.cursor == line_end(&doc,2));
	press_ctrl('Z',TRUE);
	assert(caret_count == 2 && primary_index == 0 && doc.cursor == line_end(&doc,3));
	press_key(VK_ESCAPE,FALSE,FALSE);
	assert(!caret_count && doc.cursor == line_end(&doc,3));
	doc.cursor = doc.anchor = 1;
	press_ctrl('L',TRUE);
	assert(!caret_count && doc.cursor == 3 && doc.anchor == 3);
	command(cmd_all);
	press_ctrl('L',TRUE);
	press_ctrl('X',FALSE);
	assert(!caret_count && !doc.length);
	command(cmd_undo);
	assert(caret_count == 5 && doc.length);
	command(cmd_redo);
	assert(!caret_count && !doc.length);
	enum { lines = 30000 };
	wchar_t *many = malloc(2*lines*sizeof(*many));
	assert(many);
	for (int i = 0; i < lines; ++i) {
		many[2*i] = 'a';
		many[2*i+1] = '\n';
	}
	edit(many,2*lines,0);
	free(many);
	command(cmd_all);
	press_ctrl('L',TRUE);
	SendMessageW(window,WM_CHAR,';',0);
	assert(caret_count == lines && doc.length == 3*lines);
	for (int i = 0; i < lines; ++i)
		assert(carets[i].pos == 3*i+2 && doc.text[3*i+1] == ';');
	assert(paint(400,200));
	command(cmd_undo);
	assert(caret_count == lines && doc.length == 2*lines);
	for (int i = 0; i < lines; ++i) assert(carets[i].pos == 2*i+1);
	command(cmd_undo);
	assert(!caret_count && !doc.length);
	puts("Multiple cursors, navigation, edits and undo passed");
}

static void input_editing(void)
{
	int cursor = doc.cursor, anchor = doc.anchor;
	Edit *undo = doc.undo;
	for (int mode = action_palette; mode <= line_palette; ++mode) {
		show_palette((enum Palette)mode);
		type_query(L"  text");
		press_key(VK_HOME, FALSE, FALSE);
		assert(query.cursor == 0);
		press_key(VK_END, FALSE, TRUE);
		assert(query.cursor == query.length && query.anchor == 0);
		press_ctrl('A', FALSE);
		type_query(L"foo.bar_b2");
		press_ctrl(VK_LEFT, FALSE);
		assert(query.cursor == 8 && query.anchor == 8);
		press_ctrl(VK_LEFT, TRUE);
		assert(query.cursor == 7 && query.anchor == 8);
		type_query(L".");
		assert(!wcscmp(query.text, L"foo.bar.b2"));
		press_ctrl(VK_DELETE, FALSE);
		assert(!wcscmp(query.text, L"foo.bar."));
		press_ctrl(VK_BACK, FALSE);
		press_ctrl(VK_BACK, FALSE);
		assert(!wcscmp(query.text, L"foo."));
		press_ctrl('Z', FALSE);
		assert(!wcscmp(query.text, L"foo.bar"));
		press_ctrl('Z', TRUE);
		assert(!wcscmp(query.text, L"foo."));
		press_key(VK_HOME, FALSE, FALSE);
		press_ctrl(VK_RIGHT, TRUE);
		assert(query.anchor == 0 && query.cursor == 3);
		paint(400,200);
		press_ctrl('A', FALSE);
		type_query(L"\t");
		assert(query.anchor == 0 && query.cursor == 4);
		edit(L"abc\r\nsecond", 11, 0);
		assert(!wcscmp(query.text, L"abc") && query.count == 1);
		Layout p = palette_layout();
		int x = p.x+2*pad, y = p.y+2*pad;
		SendMessageW(window, WM_LBUTTONDOWN, 0, MAKELPARAM(x,y));
		SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x+2*gpu.cw,y));
		SendMessageW(window, WM_LBUTTONUP, 0, 0);
		assert(query.anchor == 0 && query.cursor == 2);
		press_ctrl('C', FALSE);
		press_key(VK_END, FALSE, FALSE);
		press_ctrl('V', FALSE);
		SendMessageW(window, WM_CHAR, 22, 0);
		assert(!wcscmp(query.text, L"abcab"));
		press_ctrl('A', FALSE);
		press_ctrl('X', FALSE);
		assert(!query.length);
		press_ctrl('V', FALSE);
		assert(!wcscmp(query.text, L"abcab"));
		press_ctrl('A', FALSE);
		type_query(L"c");
		press_key(VK_HOME, FALSE, FALSE);
		type_query(L"\U0001F600\b");
		assert(!wcscmp(query.text, L"c"));
		SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0);
		assert(!palette && !query.text && !query.undo);
		assert(doc.cursor == cursor && doc.anchor == anchor && doc.undo == undo);
	}
	test_clipboard = GlobalFree(test_clipboard);
	puts("Shared single-line editing passed");
}

static void check_list_navigation(void)
{
	int cursor = query.cursor, anchor = query.anchor;
	assert(results > 1);
	press_ctrl(VK_END,FALSE);
	assert(selected == results-1 && first_result == max(0,results-palette_layout().visible));
	assert(query.cursor == cursor && query.anchor == anchor);
	if (palette == search_palette) assert(preview_file == scan.hits[selected].file);
	press_ctrl(VK_HOME,FALSE);
	assert(!selected && !first_result && query.cursor == cursor && query.anchor == anchor);
	press_key(VK_HOME,FALSE,FALSE);
	assert(!query.cursor && !selected);
	press_key(VK_END,FALSE,FALSE);
	assert(query.cursor == query.length && !selected);
	if (palette == search_palette) assert(preview_file == scan.hits[0].file);
}

static void wait_for_search(void)
{
	ULONGLONG deadline = GetTickCount64()+10000;
	while (pending_search || worker) {
		MSG message;
		if (!worker) SendMessageW(window, WM_TIMER, 3, 0);
		else if (PeekMessageW(&message,window,search_finished,search_finished,PM_REMOVE))
			DispatchMessageW(&message);
		else Sleep(1);
		assert(GetTickCount64() < deadline);
	}
}

static void parallel_search_tests(void)
{
	wchar_t names[32][32];
	for (int i = 0; i < 32; ++i) {
		swprintf_s(names[i],32,L"sample%02d.txt",i);
		FILE *f;
		assert(!_wfopen_s(&f,names[i],L"wb"));
		if (!i) fputc(0,f);
		else fprintf(f,"ab ab\na%*sb\nab",150+i,"");
		fclose(f);
	}
	press_ctrl('F',TRUE);
	type_query(L"ab");
	wait_for_search();
	assert(results == 31*4 && scan.skipped == 1 && cache[0].binary);
	assert(cache_bytes > 0 && cache_bytes <= 64*1024*1024);
	for (int i = 1; i < results; ++i)
		assert(compare_hits(scan.hits+i-1,scan.hits+i) < 0);
	const wchar_t *unchanged = cache[2].doc.text;
	select_result(results-1);
	close_palette();
	press_ctrl('F',TRUE);
	wait_for_search();
	assert(selected == results-1 && cache[2].doc.text == unchanged);
	close_palette();

	// Replace a binary with text and change another file without changing its size.
	write_fixture(names[0],"ab",2);
	HANDLE file = CreateFileW(names[1],GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL);
	assert(file != INVALID_HANDLE_VALUE);
	DWORD written;
	assert(WriteFile(file,"xx",2,&written,NULL) && written == 2);
	FILETIME stamp = cache[1].stamp.written;
	stamp.dwLowDateTime ^= 0x40000000;
	assert(SetFileTime(file,NULL,NULL,&stamp));
	CloseHandle(file);
	press_ctrl('F',TRUE);
	wait_for_search();
	assert(results == 31*4 && !scan.skipped && scan.hits[0].file == 0);
	assert(cache[1].doc.text[0] == 'x' && cache[2].doc.text == unchanged);
	SendMessageW(window,WM_KEYDOWN,VK_F2,0);
	wait_for_search();
	assert(results == 31*3 && scan.hits[0].file == 0);
	for (int i = 1; i < results; ++i)
		assert(compare_hits(scan.hits+i-1,scan.hits+i) < 0);
	close_palette();
	finish_search();
	for (int i = 0; i < 32; ++i) assert(DeleteFileW(names[i]));
	puts("Parallel search, ranking and cache refresh passed");
}

static void global_search_tests(void)
{
	Document sample;
	const wchar_t a[] = L"n_e_e_d_l_e\nneedle needle\nlast";
	const wchar_t b[] = L"before\r\n\t\U0001F600 needle\r\nafter";
	const wchar_t *nested = L"sub dir\\deep\\other.txt";
	assert(init_document(&sample,a,_countof(a)-1));
	assert(!save_file(&sample,L"a.txt"));
	destroy_document(&sample);
	assert(init_document(&sample,b,_countof(b)-1));
	assert(!save_file(&sample,nested));
	destroy_document(&sample);

	press_ctrl('F',TRUE);
	assert(palette == search_palette && !results && !regex_mode);
	Layout p = palette_layout();
	type_query(L"nee");
	poll_search();
	type_query(L"dle");
	wait_for_search();
	assert(results == 4 && palette_layout().y == p.y);
	assert(scan.hits[0].row == 1 && scan.hits[0].offset == 0 && scan.hits[1].offset == 7);
	assert(scan.hits[2].column == tab_width+2 && scan.hits[2].offset == 4);
	assert(scan.hits[3].row == 0 && scan.hits[3].length == 11);
	UINT exact = result_color(scan.hits[0].length);
	assert(result_color(scan.hits[3].length) != exact);
	assert(preview == &cache[preview_file].doc && !wcscmp(preview->text,a));
	SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(p.x+2*pad,p.list+p.row+4));
	assert(selected == 1 && palette == search_palette);
	SendMessageW(window,WM_KEYDOWN,VK_DOWN,0);
	assert(selected == 2 && !wcscmp(preview->text,b) && !doc.length);
	assert(paint(400,200));
	RECT original, client;
	assert(GetWindowRect(window,&original));
	UINT flags = SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE;
	assert(SetWindowPos(window,NULL,0,0,1440,960,flags));
	assert(GetClientRect(window,&client));
	Layout large = palette_layout();
	assert(large.w >= client.right*9/10 && large.x > 0);
	assert(large.h >= client.bottom*8/10 && large.y > 0);
	assert(large.visible > 8 && large.context > 7 && large.context%2);
	assert(selected == 2 && paint(client.right,client.bottom));
	assert(SetWindowPos(window,NULL,0,0,original.right-original.left,original.bottom-original.top,flags));
	assert(palette_layout().visible == p.visible && selected == 2);

	SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);
	assert(init_document(&sample,L"needle",6));
	assert(!save_file(&sample,L"0.txt"));
	destroy_document(&sample);
	press_ctrl('F',TRUE);
	assert(!wcscmp(query.text,L"needle") && query.anchor == 0 && query.cursor == query.length);
	assert(worker && !pending_search);
	wait_for_search();
	assert(results == 5 && selected == 3 && !wcscmp(preview->text,b));
	assert(first_result <= selected && selected < first_result+palette_layout().visible);
	close_palette();
	assert(DeleteFileW(nested));
	assert(init_document(&sample,L"first\nneedle",12));
	assert(!save_file(&sample,L"a.txt"));
	destroy_document(&sample);
	assert(init_document(&sample,L"needle",6));
	assert(!save_file(&sample,L"new.txt"));
	destroy_document(&sample);
	press_ctrl('F',TRUE);
	wait_for_search();
	assert(results == 3 && selected == 1 && !wcscmp(search_path(preview_file),L"a.txt"));
	assert(scan.hits[selected].offset == 0);
	close_palette();
	assert(DeleteFileW(L"0.txt") && DeleteFileW(L"new.txt"));
	assert(init_document(&sample,a,_countof(a)-1));
	assert(!save_file(&sample,L"a.txt"));
	destroy_document(&sample);
	assert(init_document(&sample,b,_countof(b)-1));
	assert(!save_file(&sample,nested));
	destroy_document(&sample);
	press_ctrl('F',TRUE);
	SendMessageW(window,WM_KEYDOWN,VK_F2,0);
	press_ctrl('A',FALSE);
	type_query(L"[");
	wait_for_search();
	assert(regex_mode && scan.error && !results);
	assert(result_color(12) == exact);
	press_ctrl('A',FALSE);
	type_query(L"(?=needle)");
	wait_for_search();
	assert(results == 3 && !scan.hits[0].length && paint(400,200));
	press_ctrl('A',FALSE);
	type_query(L"nee[d]le");
	wait_for_search();
	assert(results == 3 && !wcscmp(search_path(scan.hits[2].file),nested));
	check_list_navigation();
	press_ctrl(VK_END,FALSE);
	type_query(L"\r");
	assert(!palette && wcsstr(path,nested) && doc.cursor == doc.lines[1]+4 && doc.anchor == doc.cursor);

	press_ctrl('F',TRUE);
	assert(regex_mode && !wcscmp(query.text,L"nee[d]le"));
	type_query(L"\r");
	wait_for_search();
	assert(!palette && wcsstr(path,nested) && doc.cursor == doc.lines[1]+4);
	edit(L"UNSAVED",7,0);
	press_palette(TRUE);
	type_query(L"global search\r");
	SendMessageW(window,WM_KEYDOWN,VK_F2,0);
	type_query(L"unsaved");
	wait_for_search();
	assert(results == 1 && preview_file == scan.current);
	type_query(L"\r");
	assert(!palette && doc.cursor == doc.lines[1]+4 && doc.revision != doc.saved);
	command(cmd_new);
	int open_count = tab_count;
	record_position();
	int origin = visit_index;
	press_ctrl('F',TRUE);
	wait_for_search();
	assert(results == 1 && preview != &doc && wcsstr(preview->text,L"UNSAVED"));
	type_query(L"\r");
	assert(!palette && tab_count == open_count && wcsstr(path,nested));
	assert(visit_index == origin+1);
	press_alt(VK_LEFT);
	assert(!*path && !doc.length);
	press_alt(VK_RIGHT);
	assert(wcsstr(path,nested) && doc.cursor == doc.lines[1]+4);
	command(cmd_undo);
	assert(!wcscmp(doc.text,b) && doc.revision == doc.saved);
	press_ctrl('F',TRUE);
	type_query(L"needle");
	poll_search();
	SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);
	wait_for_search();
	assert(!palette && !scan.hits && !preview && !wcscmp(doc.text,b));
	press_ctrl('F',TRUE);
	type_query(L"last\r");
	wait_for_search();
	assert(!palette && !wcscmp(doc.text,a) && doc.cursor == doc.lines[2]);
	while (tab_count > 1) command(cmd_close);
	command(cmd_close);
	finish_search();
	press_ctrl('H',FALSE);
	type_query(L"needle");
	assert(!finder.matches);
	press_key(VK_F6,FALSE,FALSE);
	wait_for_search();
	assert(!finder.message && finder.matches == 3 && !doc.length && replace_all_files);
	for (int i = 0; i < scan.index.count; ++i) assert(!scan.ranges[i].items);
	press_key(VK_TAB,FALSE,FALSE);
	type_query(L"needle!\r");
	assert(!palette && replacing.remaining == 3 && doc.anchor == doc.lines[1]);
	press_key(VK_UP,FALSE,FALSE);
	assert(wcsstr(path,nested) && doc.anchor == doc.lines[1]+4);
	assert(finder.current == 3 && finder.total == 3);
	type_query(L"\r");
	assert(!wcscmp(doc.text,a) && replacing.remaining == 2);
	assert(finder.current == 1 && finder.total == 2);
	type_query(L"\r\r");
	assert(!replacing.remaining && wcsstr(doc.text,L"needle! needle!") && tab_count == 2);
	command(cmd_undo);
	command(cmd_undo);
	assert(!wcscmp(doc.text,a) && doc.saved == doc.revision);
	command(cmd_close);
	assert(wcsstr(doc.text,L"needle!") && doc.saved != doc.revision);
	press_ctrl('H',FALSE);
	assert(!replace_all_files);
	press_key(VK_F6,FALSE,FALSE);
	type_query(L"needle!\r");
	wait_for_search();
	assert(replacing.remaining == 1 && !palette && doc.cursor-doc.anchor == 7);
	press_key(VK_ESCAPE,FALSE,FALSE);
	command(cmd_undo);
	assert(!wcscmp(doc.text,b) && doc.saved == doc.revision);
	move_caret(&doc,doc.length,FALSE);
	press_ctrl('H',FALSE);
	press_key(VK_F6,FALSE,FALSE);
	type_query(L"needle\r");
	wait_for_search();
	assert(replacing.remaining == 3 && finder.current == 3 && wcsstr(path,nested));
	press_key(VK_ESCAPE,FALSE,FALSE);
	command(cmd_close);
	free_find();
	finish_search();
	assert(DeleteFileW(L"a.txt") && DeleteFileW(nested));
	parallel_search_tests();
	puts("Global search, previews, regex, cancellation and navigation passed");
}

static void write_rules(int layer, const wchar_t *text);

static void symbol_tests(void)
{
	wchar_t old[2][MAX_PATH];
	for (int i = 0; i < 2; ++i) {
		wcscpy_s(old[i], MAX_PATH, settings_files[i].file);
		assert(GetTempFileNameW(root,L"sym",0,settings_files[i].file));
	}
	assert(GetTempFileNameW(root,L"opt",0,finder.file));
	load_find_options();
	assert(!symbols_all);
	press_ctrl('O',TRUE);
	assert(palette == symbol_palette && !results && scan.error);
	int whole = match_score(L"func void end_profiler_block()",L"end",NULL);
	int suffix = match_score(L"blend",L"end",NULL);
	assert(whole > suffix && suffix > match_score(L"render",L"end",NULL));
	assert(whole > match_score(L"enum e_blend_mode",L"end",NULL));
	assert(whole > match_score(L"ending",L"end",NULL));
	Highlight highlight = {0};
	match_score(L"ending end()",L"end",&highlight);
	assert(!highlight.letters[0] && highlight.letters[7]);
	write_rules(0,L"add_symbol: \"\\bstruct\\s+\\w+\";\nadd_symbol: \"(?=struct)\";");
	write_rules(1,L"add_symbol: \"enum \\w+\";\nadd_symbol: \"struct \\w+\";");
	wait_for_search();
	assert(!scan.error && !results);
	close_palette();
	const wchar_t source[] = L"ordinary\n\tstruct Apple; enum Berry; struct Pear;";
	edit(source,_countof(source)-1,0);
	press_ctrl(VK_HOME,FALSE);
	press_ctrl('O',TRUE);
	wait_for_search();
	assert(scan.local && results == 3 && preview == &doc && paint(400,200));
	assert(!wcscmp(item_name(matches[0].index),L"struct Apple"));
	assert(result_hit(0).column == tab_width);
	select_result(2);
	write_rules(0,L"add_symbol: \"struct Apple\";");
	write_rules(1,L"add_symbol: \"enum \\w+\";");
	wait_for_search();
	assert(results == 2 && selected == 1 && !wcscmp(item_name(matches[selected].index),L"enum Berry"));
	write_rules(0,L"add_symbol: \"struct \\w+\";");
	wait_for_search();
	assert(results == 3 && selected == 1);
	type_query(L"struct");
	assert(results == 2);
	select_result(1);
	press_key(VK_ESCAPE,FALSE,FALSE);
	press_ctrl('O',TRUE);
	wait_for_search();
	assert(!wcscmp(query.text,L"struct") && !query.anchor && query.cursor == query.length);
	assert(selected == 1 && !wcscmp(item_name(matches[selected].index),L"struct Apple"));
	assert(preview == &doc);
	type_query(L"ordinary");
	assert(!worker && !results);
	press_ctrl('A',FALSE);
	type_query(L"bry");
	assert(results == 1 && result_hit(0).offset == 15);
	write_rules(1,L"add_symbol: \"[\";");
	wait_for_search();
	assert(settings[1].error_line && results == 1);
	write_rules(1,L"add_symbol: \"enum \\w+\";");
	wait_for_search();
	assert(results == 1);
	type_query(L"\r");
	assert(!palette && doc.cursor == doc.lines[1]+15 && doc.saved != doc.revision);
	press_alt(VK_LEFT);
	assert(!doc.cursor);
	press_alt(VK_RIGHT);
	assert(doc.cursor == doc.lines[1]+15);
	command(cmd_undo);
	assert(!doc.length && doc.saved == doc.revision);
	const wchar_t *nested = L"sub dir\\deep\\symbols.c";
	Document other;
	assert(init_document(&other,source,_countof(source)-1));
	assert(!save_file(&other,nested));
	wchar_t names[10][32];
	for (int i = 0; i < 10; ++i) {
		swprintf_s(names[i],32,L"more%02d.txt",i);
		assert(!save_file(&other,names[i]));
	}
	destroy_document(&other);
	press_palette(TRUE);
	type_query(L"go to symbol\r");
	assert(!wcscmp(query.text,L"bry"));
	press_key(VK_F2,FALSE,FALSE);
	type_query(L"pear");
	wait_for_search();
	assert(symbols_all && results == 11 && preview && paint(400,200));
	select_result(7);
	close_palette();
	press_ctrl('F',TRUE);
	type_query(L"ordinary");
	wait_for_search();
	assert(results == 11);
	select_result(2);
	close_palette();
	press_ctrl('O',TRUE);
	wait_for_search();
	assert(!wcscmp(query.text,L"pear") && selected == 7 && preview_file == result_hit(7).file);
	close_palette();
	// Removing an earlier file changes the index. Skip two missing results,
	// including a different symbol at exactly the selected location.
	assert(DeleteFileW(names[0]) && DeleteFileW(names[6]));
	assert(!load_file(&other,names[7]));
	assert(replace_range(&other,other.length-5,other.length-1,L"PEAR",4));
	assert(!save_file(&other,names[7]));
	destroy_document(&other);
	press_ctrl('O',TRUE);
	wait_for_search();
	assert(results == 9 && selected == 4 && !wcscmp(search_path(result_hit(selected).file),names[5]));
	close_palette();
	press_ctrl('F',TRUE);
	wait_for_search();
	assert(!wcscmp(query.text,L"ordinary") && selected == 1);
	close_palette();
	press_ctrl('O',TRUE);
	wait_for_search();
	select_result(results-1);
	assert(!wcscmp(search_path(result_hit(selected).file),nested));
	type_query(L"\r");
	assert(!palette && wcsstr(path,nested) && !wcsncmp(doc.text+doc.cursor,L"struct Pear",11));
	symbols_all = FALSE;
	load_find_options();
	assert(symbols_all);
	edit(L"enum Plum; ",11,0);
	press_ctrl('O',TRUE);
	type_query(L"plum");
	wait_for_search();
	assert(results == 1 && preview == &doc);
	Layout p = palette_layout();
	SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(p.x+2*pad,p.list-p.row+4));
	wait_for_search();
	assert(!symbols_all && scan.local && results == 1);
	close_palette();
	command(cmd_undo);
	command(cmd_close);
	finish_search();
	for (int i = 1; i < 10; ++i) if (i != 6) assert(DeleteFileW(names[i]));
	assert(DeleteFileW(nested) && DeleteFileW(finder.file));
	finder.file[0] = 0;
	for (int i = 0; i < 2; ++i) {
		assert(DeleteFileW(settings_files[i].file));
		check_settings();
		wcscpy_s(settings_files[i].file,MAX_PATH,old[i]);
	}
	puts("Symbol rules, live filtering, scope persistence and navigation passed");
}

static void blacklist_tests(void)
{
	assert(GetTempFileNameW(root,L"opt",0,finder.file));
	BOOL initial_regex = regex_mode;
	wchar_t old[2][MAX_PATH];
	for (int i = 0; i < 2; ++i) {
		wcscpy_s(old[i],MAX_PATH,settings_files[i].file);
		assert(GetTempFileNameW(root,L"blk",0,settings_files[i].file));
	}
	const wchar_t *names[] = {L"foo.cpp",L"sub dir\\foo.cpp",L"bar.c",
		L"sub dir\\deep\\inside.c",L"sub dir\\foo.cpp.bak",L"deep",L"bar.cpp"};
	const char source[] = "struct Needle;";
	for (int i = 0; i < (int)_countof(names); ++i)
		write_fixture(names[i],source,sizeof(source)-1);
	write_rules(0,L"add_symbol: \"struct \\w+\";\nadd_blacklist_file: \"FOO\\.cpp\";\nadd_blacklist_folder: \"Deep\";");
	write_rules(1,L"add_blacklist_file: \"bar\\.c\";\nadd_blacklist_folder: \"unused\";");
	assert(!settings[0].error_line && !settings[1].error_line);
	change_document(open_existing,names[0]);
	edit(L" ",1,0);
	press_ctrl('H',FALSE);
	type_query(L"needle");
	assert(finder.matches == 1);
	press_key(VK_F6,FALSE,FALSE);
	wait_for_search();
	assert(finder.matches == 3 && !finder.message);
	press_key(VK_F2,FALSE,FALSE);
	wait_for_search();
	assert(!finder.matches);
	press_key(VK_F2,FALSE,FALSE);
	press_key(VK_F4,FALSE,FALSE);
	press_key(VK_F5,FALSE,FALSE);
	command(cmd_all);
	type_query(L"nee\\w+");
	wait_for_search();
	assert(finder.matches == 3 && !finder.message);
	press_key(VK_F4,FALSE,FALSE);
	press_key(VK_F5,FALSE,FALSE);
	press_key(VK_F6,FALSE,FALSE);
	wait_for_search();
	assert(!replace_all_files && !finder.waiting && !finder.options);
	close_palette();
	press_ctrl('F',TRUE);
	type_query(L"Needle");
	wait_for_search();
	assert(results == 3 && !scan.error && scan.current == -1);
	for (int i = 0; i < (int)_countof(names); ++i)
		assert((file_number(&scan.index,names[i]) >= 0) == (i >= 4));
	write_rules(1,L"add_blacklist_folder: \"sub dir\";\nadd_blacklist_file: \"bar\\.c\";");
	wait_for_search();
	assert(results == 2 && file_number(&scan.index,names[4]) < 0);
	write_rules(1,L"add_blacklist_file: \"\";");
	wait_for_search();
	assert(settings[1].error_line == 1 && results == 2);
	write_rules(1,L"add_blacklist_file: \"bar\\.c\";");
	wait_for_search();
	assert(!settings[1].error_line && results == 3);
	press_key(VK_F2,FALSE,FALSE);
	wait_for_search();
	assert(regex_mode != initial_regex && results == 3);
	press_key(VK_F2,FALSE,FALSE);
	wait_for_search();
	const wchar_t *batch[] = {L"make.bat",L"sub dir\\MAKE.BAT",L"make.bat.bak",L"makeXbat",L"barXc"};
	for (int i = 0; i < (int)_countof(batch); ++i)
		write_fixture(batch[i],source,sizeof(source)-1);
	// Even a lone unescaped dot in an otherwise plain filename is a wildcard.
	write_rules(1,L"add_blacklist_file: \"bar.c\";");
	wait_for_search();
	assert(file_number(&scan.index,L"bar.c") < 0 && file_number(&scan.index,L"barXc") < 0);
	write_rules(1,L"add_blacklist_file: \".*\\.bat\";\nadd_blacklist_file: \"bar\\.c\";");
	wait_for_search();
	assert(!settings[1].error_line && results == 6);
	for (int i = 0; i < (int)_countof(batch); ++i)
		assert((file_number(&scan.index,batch[i]) >= 0) == (i >= 2));
	write_rules(1,L"add_blacklist_file: \"[\";");
	wait_for_search();
	assert(settings[1].error_line == 1 && results == 6 && file_number(&scan.index,batch[0]) < 0);
	write_rules(1,L"add_blacklist_file: \".*\\.(bat|bak)\";\nadd_blacklist_file: \"bar\\.c\";");
	wait_for_search();
	assert(!settings[1].error_line && results == 4);
	close_palette();
	press_ctrl('O',TRUE);
	type_query(L"Needle");
	wait_for_search();
	assert(scan.local && results == 1);
	press_key(VK_F2,FALSE,FALSE);
	wait_for_search();
	assert(!scan.local && results == 4 && file_number(&scan.index,batch[1]) < 0);
	for (int i = 0; i < (int)_countof(batch); ++i) assert(DeleteFileW(batch[i]));
	write_rules(1,L"add_blacklist_file: \"bar\\.c\";");
	wait_for_search();
	assert(!scan.local && results == 3 && scan.current == -1);
	write_rules(1,L"# Remove local exclusions");
	wait_for_search();
	assert(results == 4);
	write_rules(0,L"add_symbol: \"struct \\w+\";");
	wait_for_search();
	assert(results == 7 && scan.current >= 0);
	write_rules(1,L"add_blacklist_folder: \"sub dir\";\nadd_blacklist_file: \"foo\\.cpp\";");
	wait_for_search();
	assert(results == 3);
	press_key(VK_F2,FALSE,FALSE);
	wait_for_search();
	assert(scan.local && results == 1);
	close_palette();
	press_palette(FALSE);
	assert(file_number(&files,names[0]) >= 0 && file_number(&files,names[3]) >= 0);
	close_palette();
	command(cmd_undo);
	command(cmd_close);
	finish_search();
	for (int i = 0; i < (int)_countof(names); ++i) assert(DeleteFileW(names[i]));
	assert(DeleteFileW(finder.file));
	finder.file[0] = 0;
	for (int i = 0; i < 2; ++i) {
		assert(DeleteFileW(settings_files[i].file));
		check_settings();
		wcscpy_s(settings_files[i].file,MAX_PATH,old[i]);
	}
	puts("Global search and symbol blacklists, local scope and hot reload passed");
}

static void header_source_tests(void)
{
	const wchar_t *names[] = {L"sub dir\\deep\\test.part.c",L"sub dir\\deep\\test.part.h",
		L"sub dir\\deep\\test.part.cpp",L"sub dir\\deep\\test.part.hpp"};
	const int preferred[] = {1,0,3,2}, fallback[] = {3,2,1,0};
	Document sample;
	assert(init_document(&sample,L"sample",6));
	assert(!save_file(&sample,L"test.part.h"));
	for (int i = 0; i < 4; ++i) {
		const wchar_t *from = names[i], *first = names[preferred[i]], *second = names[fallback[i]];
		wchar_t expected[MAX_PATH];
		assert(!save_file(&sample,from));
		change_document(open_existing,from);
		edit(L"x",1,0);
		press_ctrl('I',FALSE);
		assert(wcsstr(path,from) && doc.saved != doc.revision);
		assert(!save_file(&sample,second));
		press_ctrl('I',FALSE);
		assert(GetFullPathNameW(second,MAX_PATH,expected,NULL) && !wcscmp(path,expected));
		assert(tab_count == 2);
		press_ctrl(VK_TAB,FALSE);
		assert(palette == tab_palette && !wcscmp(item_name(active_tab),wcsrchr(second,L'\\')+1));
		assert(!wcscmp(item_name(matches[0].index),wcsrchr(from,L'\\')+1));
		assert(paint(640,480));
		press_ctrl(VK_ESCAPE,FALSE);
		press_ctrl(VK_PRIOR,FALSE);
		assert(wcsstr(path,from) && doc.saved != doc.revision && !wcscmp(doc.text,L"xsample"));
		expected_detail = L"Save changes";
		message_reply = IDCANCEL;
		press_ctrl('W',FALSE);
		assert(!expected_detail && tab_count == 2 && doc.cursor == 1);
		message_reply = IDOK;
		press_ctrl(VK_NEXT,FALSE);
		assert(!wcscmp(path,expected));
		change_document(open_existing,from);
		assert(tab_count == 2 && doc.cursor == 1);
		assert(paint(400,200));
		SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(tab_size()+pad,7));
		assert(active_tab == 1 && !wcscmp(path,expected));
		change_document(open_existing,from);
		command(cmd_undo);
		assert(!wcscmp(doc.text,L"sample"));
		assert(!save_file(&sample,first));
		press_palette(TRUE);
		type_query(L"switch between header and source\r");
		assert(!palette && GetFullPathNameW(first,MAX_PATH,expected,NULL) && !wcscmp(path,expected));
		assert(tab_count == 3);
		press_ctrl('I',FALSE);
		assert(tab_count == 3 && active_tab == 0);
		press_ctrl('I',FALSE);
		assert(tab_count == 3 && active_tab == 2);
		press_ctrl(VK_NEXT,FALSE);
		assert(active_tab == 0);
		press_ctrl(VK_PRIOR,FALSE);
		assert(active_tab == 2);
		while (tab_count > 1) command(cmd_close);
		command(cmd_close);
		assert(DeleteFileW(from) && DeleteFileW(first) && DeleteFileW(second));
	}
	assert(DeleteFileW(L"test.part.h"));
	destroy_document(&sample);
	puts("Header and source priority, same directory and cancellation passed");
}

static void navigation_tests(void)
{
	assert(!*path && !doc.length && tab_count == 1);
	Document sample;
	const wchar_t text[] = L"abcdef\nsecond\nthird\nfourth";
	assert(init_document(&sample,text,_countof(text)-1));
	assert(!save_file(&sample,L"jump.c") && !save_file(&sample,L"jump.h"));
	destroy_document(&sample);
	change_document(open_existing,L"jump.c");
	record_position();
	int origin = visit_index;
	press_key(VK_RIGHT,FALSE,FALSE);
	press_key(VK_RIGHT,FALSE,FALSE);
	assert(visit_index == origin);
	press_ctrl('I',FALSE);
	assert(wcsstr(path,L"jump.h") && !doc.cursor && visit_index == origin+1);
	press_alt(VK_LEFT);
	assert(wcsstr(path,L"jump.c") && doc.cursor == 2);
	press_key(VK_RIGHT,FALSE,FALSE);
	press_alt(VK_RIGHT);
	assert(wcsstr(path,L"jump.h") && !doc.cursor);
	press_key(VK_DOWN,FALSE,FALSE);
	press_key(VK_END,FALSE,FALSE);
	press_ctrl('G',FALSE);
	type_query(L"4\r");
	assert(doc.cursor == doc.lines[3] && visit_index == origin+3);
	press_alt(VK_LEFT);
	assert(doc.cursor == line_end(&doc,1));
	press_key(VK_DOWN,FALSE,FALSE);
	press_alt(VK_RIGHT);
	assert(doc.cursor == line_end(&doc,2));
	press_alt(VK_LEFT);
	press_alt(VK_LEFT);
	press_alt(VK_LEFT);
	assert(wcsstr(path,L"jump.c") && doc.cursor == 3 && tab_count == 2);
	press_ctrl('W',FALSE);
	assert(wcsstr(path,L"jump.h") && tab_count == 1);
	press_palette(TRUE);
	type_query(L"go back\r");
	assert(wcsstr(path,L"jump.c") && doc.cursor == 3 && tab_count == 2);
	press_ctrl('W',FALSE);
	LPARAM click = MAKELPARAM(text_origin()+2*gpu.cw,tab_height()+pad+(2-top)*gpu.ch+1);
	SendMessageW(window,WM_LBUTTONDOWN,0,click);
	SendMessageW(window,WM_LBUTTONUP,0,click);
	assert(doc.cursor == doc.lines[2]+2);
	press_alt(VK_LEFT);
	assert(!doc.cursor);
	press_alt(VK_RIGHT);
	assert(doc.cursor == doc.lines[2]+2);
	press_ctrl('I',FALSE);
	press_ctrl('W',FALSE);
	assert(DeleteFileW(L"jump.c"));
	int previous = visit_index;
	press_alt(VK_LEFT);
	assert(visit_index == previous-2 && wcsstr(path,L"jump.h") && tab_count == 1);
	press_alt(VK_RIGHT);
	assert(visit_index == previous);
	press_ctrl('W',FALSE);
	press_alt(VK_LEFT);
	assert(wcsstr(path,L"jump.h") && tab_count == 1);
	press_ctrl('W',FALSE);
	assert(DeleteFileW(L"jump.h"));
	puts("Position history, same-line changes, branching, tab switching and reopening passed");
}

static void tab_tests(void)
{
	assert(tab_count == 1 && !*path);
	press_ctrl(VK_TAB,FALSE);
	assert(palette == tab_palette && results == 1 && !selected);
	SendMessageW(window,WM_KEYUP,VK_CONTROL,0);
	assert(!palette && !doc.length);
	command(cmd_new);
	command(cmd_new);
	activate_tab(0);
	activate_tab(1);
	press_ctrl(VK_TAB,FALSE);
	assert(palette == tab_palette && results == 3 && !selected && active_tab == 1);
	assert(matches[0].index == 0 && matches[1].index == 2 && matches[2].index == 1);
	assert(!wcscmp(item_name(0),L"Untitled-1") && paint(640,480));
	press_ctrl(VK_UP,FALSE);
	assert(selected == 2 && active_tab == 1);
	press_ctrl(VK_DOWN,FALSE);
	assert(!selected && active_tab == 1);
	press_ctrl(VK_TAB,TRUE);
	assert(selected == 2);
	SendMessageW(window,WM_KEYUP,VK_SHIFT,0);
	assert(palette == tab_palette && active_tab == 1);
	press_ctrl(VK_TAB,FALSE);
	assert(!selected);
	press_ctrl(VK_DOWN,FALSE);
	assert(selected == 1 && active_tab == 1);
	SendMessageW(window,WM_KEYUP,VK_CONTROL,0);
	assert(!palette && active_tab == 2);
	press_ctrl(VK_TAB,FALSE);
	assert(matches[selected].index == 1);
	SendMessageW(window,WM_KEYUP,VK_CONTROL,0);
	assert(!palette && active_tab == 1);
	press_ctrl(VK_TAB,TRUE);
	assert(matches[selected].index == 0);
	press_ctrl(VK_ESCAPE,FALSE);
	assert(!palette && active_tab == 1);
	press_ctrl(VK_TAB,FALSE);
	SendMessageW(window,WM_KILLFOCUS,0,0);
	SendMessageW(window,WM_KEYUP,VK_CONTROL,0);
	assert(!palette && active_tab == 1);
	close_tab(2);
	close_tab(1);
	assert(tab_count == 1 && !active_tab);
	edit(L"one\ntwo",7,0);
	command(cmd_all);
	command(cmd_line_cursors);
	press_ctrl('N',FALSE);
	assert(!caret_count && !doc.length && tab_count == 2);
	expected_detail = L"Untitled-1";
	message_reply = IDCANCEL;
	SendMessageW(window,WM_CLOSE,0,0);
	assert(IsWindow(window) && !expected_detail && tab_count == 2 && !active_tab);
	assert(caret_count == 2 && carets[0].pos == 3 && carets[1].pos == 7);
	message_reply = IDOK;
	SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(2*tab_size()-pad,7));
	assert(tab_count == 2 && active_tab == 1 && tab_dirty(0));
	SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(tab_size()-2*pad+gpu.cw/2,7+gpu.ch/2));
	assert(tab_count == 2 && active_tab == 0 && tab_dirty(0));
	press_ctrl(VK_NEXT,FALSE);
	press_ctrl('W',FALSE);
	assert(tab_count == 1 && caret_count == 2 && !wcscmp(doc.text,L"one\ntwo"));
	command(cmd_undo);
	assert(!doc.length && !tab_dirty(0));
	command(cmd_close);
	const wchar_t *a = L"reopen-a.txt", *b = L"reopen-b.txt";
	write_fixture(a,"a",1);
	write_fixture(b,"b",1);
	change_document(open_existing,a);
	change_document(open_existing,b);
	int before = closed_count;
	close_tab(0);
	press_ctrl('W',FALSE);
	assert(!*path && closed_count == before+2);
	command(cmd_close); // Closing an untitled buffer leaves the stack alone.
	press_ctrl('T',TRUE);
	assert(tab_count == 1 && !wcscmp(tab_label(active_tab),b));
	press_ctrl('T',TRUE);
	assert(tab_count == 2 && !wcscmp(tab_label(active_tab),a) && closed_count == before);
	press_ctrl('W',FALSE);
	press_ctrl('W',FALSE);
	change_document(open_existing,a);
	assert(closed_count == before+1);
	press_ctrl('W',FALSE);
	assert(DeleteFileW(a));
	press_palette(TRUE);
	type_query(L"reopen closed file\r");
	assert(!palette && !wcscmp(tab_label(active_tab),b) && closed_count == before);
	command(cmd_close);
	assert(DeleteFileW(b));
	puts("Tab state, click selection, keyboard close and canceled exit passed");
}

static void definition_tests(void)
{
	assert(GetCurrentDirectoryW(MAX_PATH,root));
	const wchar_t *file = L"sub dir\\deep\\definitions.hpp";
	const wchar_t source[] =
		L"#define foo(x) { x; }\n// func foo() {}\n/* struct s_foo {}; */\n"
		L"const char *example = \"void foo() {}\";\n"
		L"void foo(int, float, char);\nstruct s_foo;\nextern int g_count;\n"
		L"struct Other { int g_count; };\n"
		L"void test() { int g_count; foo(1,2,3); }\n"
		L"static func foo(\n int a, float b, char c) /* ok */\n{ }\n"
		L"struct s_foo\n{ int value; };\n"
		L"enum class Mode : int { One };\nunion Data { int n; };\n"
		L"static unsigned g_count = 1;\n"
		L"namespace app { int g_total; }\n"
		L"typedef struct { int field; } record_t;\n"
		L"void A::callback(void (*f)(int)) const noexcept { }\n";
	Document sample;
	assert(init_document(&sample,source,_countof(source)-1));
	volatile LONG cancel = 0;
	const wchar_t *names[] = {L"foo",L"s_foo",L"Mode",L"Data",L"g_count",L"callback"};
	const wchar_t *targets[] = {L"foo(\n",L"s_foo\n",L"Mode :",L"Data {",L"g_count =",L"callback("};
	for (int i = 0; i < (int)_countof(names); ++i)
		assert(definition_position(&sample,names[i],&cancel) == wcsstr(source,targets[i])-source);
	assert(definition_position(&sample,L"Foo",&cancel) < 0);
	assert(definition_position(&sample,L"value",&cancel) < 0);
	assert(definition_position(&sample,L"g_total",&cancel) == wcsstr(source,L"g_total")-source);
	assert(definition_position(&sample,L"record_t",&cancel) == wcsstr(source,L"record_t")-source);
	assert(!save_file(&sample,file));
	destroy_document(&sample);
	const wchar_t usage[] = L"void foo(int,float,char);\nvoid call() { foo(a,b,c); s_foo my_foo; g_count++; live_value++; }";
	edit(usage,_countof(usage)-1,0);
	move_caret(&doc,(int)(wcsstr(doc.text,L"foo(a")-doc.text)+1,FALSE);
	record_position();
	int origin = doc.cursor;
	press_ctrl('O',FALSE);
	wait_for_search();
	assert(tab_count == 2 && wcsstr(path,file) && doc.cursor == wcsstr(source,L"foo(\n")-source);
	press_alt(VK_LEFT);
	assert(!*path && doc.cursor == origin);
	press_alt(VK_RIGHT);
	assert(wcsstr(path,file) && doc.cursor == wcsstr(source,L"foo(\n")-source);
	press_ctrl(VK_PRIOR,FALSE);
	move_caret(&doc,(int)(wcsstr(doc.text,L"s_foo")-doc.text)+2,FALSE);
	go_to_definition((int)(wcsstr(doc.text,L"g_count")-doc.text));
	assert(!wcscmp(definition.name,L"s_foo"));
	wait_for_search();
	assert(active_tab == 1 && doc.cursor == wcsstr(source,L"s_foo\n")-source);
	press_ctrl(VK_PRIOR,FALSE);
	press_palette(TRUE);
	type_query(L"go to definition\r");
	wait_for_search();
	assert(!palette && tab_count == 2 && doc.cursor == wcsstr(source,L"s_foo\n")-source);
	press_ctrl(VK_END,FALSE);
	edit(L"int live_value;",15,0);
	press_ctrl(VK_PRIOR,FALSE);
	move_caret(&doc,doc.length,FALSE);
	go_to_definition((int)(wcsstr(doc.text,L"live_value")-doc.text));
	assert(!wcscmp(definition.name,L"live_value"));
	wait_for_search();
	assert(active_tab == 1 && tab_dirty(1) && !wcscmp(doc.text+doc.cursor,L"live_value;"));
	command(cmd_undo);
	press_ctrl(VK_PRIOR,FALSE);
	go_to_definition((int)(wcsstr(doc.text,L"g_count")-doc.text));
	move_caret(&doc,0,FALSE);
	wait_for_search();
	assert(!active_tab && !doc.cursor);
	move_caret(&doc,(int)(wcsstr(doc.text,L"call")-doc.text)+4,FALSE);
	command(cmd_definition);
	wait_for_search();
	assert(!active_tab && doc.cursor == wcsstr(usage,L"call")-usage);
	command(cmd_undo);
	command(cmd_close);
	command(cmd_close);
	finish_search();
	assert(DeleteFileW(file));
	puts("C/C++ definitions, workspace lookup, open tabs and stale requests passed");
}

static void hint_tests(void)
{
	const wchar_t *file = L"sub dir\\deep\\draw.cpp";
	const wchar_t source[] = L"func void fbo_add_color(s_fbo* fbo, u32 internal_format,\n"
		L" u32 filtering, b8 wrap = false) {}\n";
	Document sample;
	assert(init_document(&sample,source,_countof(source)-1));
	assert(!save_file(&sample,file));
	destroy_document(&sample);
	const wchar_t usage[] =
		L"void fbo_add_color(s_fbo*, u32, u32, b8);\n"
		L"int nested(int x, const char* text) { return x; }\n"
		L"void example() {\n"
		L"\tfbo_add_color(&fbo, GL_RGBA16F, GL_LINEAR, false);\n"
		L"\tfbo_add_color(&other, nested(1, \"a,b\"),\n"
		L"\t\tGL_LINEAR, false);\n"
		L"// nested(1, 2);\n"
		L"if (ok) { unknown(3); }\n"
		L"if (flag) { }\n"
		L"}";
	edit(usage,_countof(usage)-1,0);
	int argument = (int)(wcsstr(doc.text,L"GL_LINEAR")-doc.text);
	move_caret(&doc,argument,FALSE);
	doc.anchor = argument+3;
	Edit *undo = doc.undo;
	unsigned long long revision = doc.revision;
	int old_top = top, old_left = left;
	press_modified(VK_MENU,FALSE,FALSE,TRUE);
	wait_for_search();
	assert(hints_held && hints.count == 10);
	const wchar_t *labels[] = {L"s_fbo* fbo: ",L"u32 internal_format: ",L"u32 filtering: ",L"b8 wrap: "};
	for (int i = 0; i < 4; ++i) assert(!wcscmp(hints.items[i].label,labels[i]));
	assert(!wcscmp(hints.items[6].label,L"int x: ") && !wcscmp(hints.items[7].label,L"const char* text: "));
	assert(doc.cursor == argument && doc.anchor == argument+3 && doc.undo == undo && doc.revision == revision);
	assert(top == old_top && left == old_left && !wcscmp(usage,doc.text));
	assert(paint(1400,300));
	int col = display_column(3,argument);
	assert(text_position(3,col+2) == argument+2 && text_position(3,col-2) == argument);
	press_modified(VK_UP,FALSE,FALSE,TRUE);
	assert(paint(1400,300) && hints_held && hints.count == 10);
	assert(hints.items[2].row == 2 && hints.items[2].pos == doc.cursor);
	press_modified(VK_DOWN,FALSE,FALSE,TRUE);
	assert(paint(1400,300) && hints_held && hints.count == 10);
	assert(hints.items[2].row == 3 && hints.items[2].pos == argument);
	command(cmd_undo);
	command(cmd_undo);
	SendMessageW(window,WM_SYSKEYUP,VK_MENU,0);
	assert(!hints_held && !hints.count && display_column(3,argument) == column_of(&doc,argument));
	assert(doc.cursor == argument && doc.anchor == argument+3 && doc.undo == undo);
	press_modified(VK_MENU,FALSE,FALSE,TRUE);
	wait_for_search();
	assert(hints.count == 10);
	SendMessageW(window,WM_CHAR,'Z',0);
	assert(doc.cursor == argument+1 && !wcsncmp(doc.text+argument,L"ZLINEAR",7));
	assert(paint(1400,300));
	assert(hints.count == 6 && hints.items[0].row == 4);
	assert(hints.items[0].pos == doc.lines[4]+2+(int)wcslen(L"fbo_add_color"));
	wait_for_search();
	assert(hints.count == 10 && hints.items[2].pos == argument);
	SendMessageW(window,WM_SYSKEYUP,VK_MENU,0);
	command(cmd_undo);
	assert(!wcscmp(usage,doc.text));
	press_modified(VK_MENU,FALSE,FALSE,TRUE);
	wait_for_search();
	for (int i = 0; i < 2; ++i) {
		press_modified(i ? VK_UP : VK_DOWN,FALSE,TRUE,TRUE);
		assert(hints_held && paint(1400,300));
		// Check the very first frame, before the background lookup is collected.
		assert(hints.count == 14+4*i);
		assert(hints.items[4].pos == doc.lines[4]+hints.items[0].pos-doc.lines[3]);
		assert(!wcscmp(hints.items[4].label,labels[0]));
		wait_for_search();
		assert(hints.count == 14+4*i && hint_revision == doc.revision);
		assert(!wcscmp(hints.items[4].label,labels[0]));
	}
	SendMessageW(window,WM_SYSKEYUP,VK_MENU,0);
	assert(!hints_held && !hints.count);
	command(cmd_undo);
	command(cmd_undo);
	assert(!wcscmp(usage,doc.text));
	press_modified(VK_MENU,FALSE,FALSE,TRUE);
	SendMessageW(window,WM_SYSKEYUP,VK_MENU,0);
	wait_for_search();
	assert(!hints.count && !hints_held);
	const wchar_t partial[] =
		L"\nfbo_add_color();\n"
		L"fbo_add_color(&fbo);\n"
		L"fbo_add_color(&fbo, );\n"
		L"void over(int a, int b) {}\n"
		L"void over(int x) {}\n"
		L"over(1); over(1, );\n"
		L"fbo_add_color(";
	move_caret(&doc,doc.length,FALSE);
	edit(partial,_countof(partial)-1,0);
	press_modified(VK_MENU,FALSE,FALSE,TRUE);
	wait_for_search();
	assert(hints.count == 19);
	ArgumentHint *extra = hints.items+10;
	assert(!wcscmp(extra[0].label,L"s_fbo* fbo, u32 internal_format, u32 filtering, b8 wrap"));
	assert(doc.text[extra[0].pos] == ')' && display_column(extra[0].row,extra[0].pos) == extra[0].column);
	assert(text_position(extra[0].row,extra[0].column+12) == extra[0].pos);
	assert(!wcscmp(extra[1].label,labels[0]));
	assert(!wcscmp(extra[2].label,L", u32 internal_format, u32 filtering, b8 wrap"));
	assert(!wcscmp(extra[4].label,extra[2].label+2));
	assert(!wcscmp(extra[5].label,L"int x: "));
	assert(!wcscmp(extra[6].label,L"int a: ") && !wcscmp(extra[7].label,L"int b"));
	assert(extra[8].pos == doc.length && !wcscmp(extra[8].label,extra[0].label));
	assert(paint(1400,600));
	SendMessageW(window,WM_SYSKEYUP,VK_MENU,0);
	command(cmd_undo);
	change_document(open_existing,file);
	command(cmd_all);
	const wchar_t replacement[] = L"void fbo_add_color(int a, int b, int c, int d) {}";
	edit(replacement,_countof(replacement)-1,0);
	press_ctrl(VK_PRIOR,FALSE);
	press_modified(VK_MENU,FALSE,FALSE,TRUE);
	wait_for_search();
	assert(hints.count && !wcscmp(hints.items[0].label,L"int a: "));
	SendMessageW(window,WM_KILLFOCUS,0,0);
	assert(!hints.count && !hints_held);
	command(cmd_undo);
	command(cmd_close);
	command(cmd_undo);
	command(cmd_close);
	finish_search();
	assert(DeleteFileW(file));
	puts("Alt function hints, nested arguments, hit testing, unsaved tabs and cancellation passed");
}

static void bookmark_tests(void)
{
	wchar_t first[MAX_PATH], second[MAX_PATH];
	workspace_filename(first,root,L"bookmarks");
	wchar_t workspace[MAX_PATH], other[MAX_PATH];
	wcscpy_s(workspace,MAX_PATH,root);
	assert(GetFullPathNameW(L"sub dir",MAX_PATH,other,NULL));
	workspace_filename(second,other,L"bookmarks");
	assert(wcscmp(first,second));
	wcscpy_s(bookmark_file,MAX_PATH,first);
	Document sample;
	assert(init_document(&sample,L"first\nsecond\nthird",18));
	assert(!save_file(&sample,L"marks file.txt"));
	change_document(open_existing,L"marks file.txt");
	move_caret(&doc,doc.lines[2]+2,FALSE);
	press_ctrl('X',TRUE);
	assert(doc.bookmarks.count == 1 && doc.bookmarks.items[0].row == 2);
	assert(!tab_dirty(active_tab) && !doc.undo);
	move_caret(&doc,doc.lines[1],FALSE);
	press_palette(TRUE);
	type_query(L"toggle line bookmark\r");
	assert(!palette && doc.bookmarks.count == 2 && paint(400,200));
	edit(L"extra\n\n",7,0);
	assert(doc.bookmarks.items[0].row == 3 && doc.bookmarks.items[1].row == 4);
	command(cmd_undo);
	assert(doc.bookmarks.items[0].row == 1 && doc.bookmarks.items[1].row == 2);
	command(cmd_redo);
	assert(save_document(FALSE));
	press_ctrl('C',TRUE);
	assert(doc.cursor == doc.lines[4] && !wcscmp(doc.text+doc.cursor,L"third"));
	change_document(open_existing,L"another.txt");
	press_ctrl('X',TRUE);
	press_ctrl('C',TRUE);
	assert(tab_count == 2 && !active_tab && doc.cursor == doc.lines[3]);
	press_ctrl('C',TRUE);
	assert(doc.cursor == doc.lines[4]);
	command(cmd_close);
	assert(tab_count == 1 && closed_marks);
	press_ctrl('C',TRUE);
	assert(tab_count == 2 && doc.cursor == doc.lines[3] && !closed_marks);
	assert(save_document(FALSE));
	while (tab_count > 1) command(cmd_close);
	command(cmd_close);
	while (closed_marks) restore_bookmarks(NULL,closed_marks->name);
	wcscpy_s(root,MAX_PATH,other);
	wcscpy_s(bookmark_file,MAX_PATH,second);
	load_bookmarks();
	assert(!closed_marks);
	press_ctrl('C',TRUE);
	assert(!*path && !doc.bookmarks.count);
	wcscpy_s(root,MAX_PATH,workspace);
	wcscpy_s(bookmark_file,MAX_PATH,first);
	assert(replace_range(&sample,0,0,L"added\n",6));
	assert(!save_file(&sample,L"marks file.txt"));
	destroy_document(&sample);
	load_bookmarks();
	press_ctrl('C',TRUE);
	assert(wcsstr(path,L"another.txt") && doc.bookmarks.count == 1);
	press_ctrl('X',TRUE);
	press_ctrl('C',TRUE);
	assert(wcsstr(path,L"marks file.txt") && doc.cursor == doc.lines[2]);
	press_ctrl('X',TRUE);
	press_ctrl('C',TRUE);
	assert(doc.cursor == doc.lines[3]);
	press_ctrl('X',TRUE);
	assert(!doc.bookmarks.count && !tab_dirty(active_tab));
	save_bookmarks();
	load_bookmarks();
	assert(!closed_marks);
	command(cmd_close);
	command(cmd_close);
	assert(DeleteFileW(bookmark_file) && DeleteFileW(L"marks file.txt"));
	bookmark_file[0] = 0;
	puts("Bookmarks, cross-file navigation, edits and workspace persistence passed");
}

static void session_tests(void)
{
	assert(tab_count == 1 && !*path && !doc.length && *root);
	workspace_filename(session_file,root,L"session");
	restore_session();
	assert(tab_count == 1 && !*path);
	write_fixture(L"temporary.txt","a\r\nb\r\nc",7);
	write_fixture(L"another.txt","one\ntwo\nthree",13);
	change_document(open_existing,L"another.txt");
	doc.anchor = doc.cursor = doc.lines[2]+1;
	change_document(open_existing,L"temporary.txt");
	doc.anchor = 0;
	doc.cursor = doc.lines[2];
	change_document(open_existing,L"sub dir\\deep\\café.txt");
	activate_tab(1);
	save_session(active_tab);
	while (tab_count > 1) command(cmd_close);
	command(cmd_close);
	restore_session();
	assert(tab_count == 3 && active_tab == 1 && !wcscmp(tab_label(1),L"temporary.txt"));
	assert(doc.cursor == doc.lines[2] && doc.anchor == doc.cursor);
	assert(!wcscmp(tab_label(0),L"another.txt") && !wcscmp(tab_label(2),L"café.txt"));
	change_document(open_existing,L"another.txt");
	assert(tab_count == 3 && !active_tab);
	assert(doc.cursor == doc.lines[2] && doc.anchor == doc.cursor);
	while (tab_count > 1) command(cmd_close);
	command(cmd_close);
	assert(DeleteFileW(L"temporary.txt"));
	write_fixture(L"another.txt","one\ntwo",7);
	restore_session();
	assert(doc.count == 2 && doc.cursor == doc.lines[1] && doc.anchor == doc.cursor);
	assert(tab_count == 2 && !active_tab && !wcscmp(tab_label(1),L"café.txt"));
	close_tab(0);
	command(cmd_new);
	save_session(active_tab);
	command(cmd_close);
	command(cmd_close);
	restore_session();
	assert(tab_count == 2 && active_tab == 1 && !*path && !wcscmp(tab_label(0),L"café.txt"));
	command(cmd_close);
	command(cmd_close);
	save_session(active_tab);
	restore_session();
	assert(tab_count == 1 && !*path && !doc.length);
	wchar_t legacy[2*MAX_PATH+8];
	int n = swprintf_s(legacy,_countof(legacy),L"%s\n*%s\\another.txt",root,root);
	Document old;
	assert(init_document(&old,legacy,n));
	assert(!save_file(&old,session_file));
	destroy_document(&old);
	restore_session();
	assert(tab_count == 1 && !wcscmp(tab_label(0),L"another.txt") && !doc.cursor);
	command(cmd_close);
	assert(DeleteFileW(session_file));
	session_file[0] = 0;
	puts("Session tab order, active tab, cursor lines, shortened files, missing files, untitled and closed tabs passed");
}

static void navigation(void)
{
	wchar_t original[MAX_PATH], dir[MAX_PATH], file[MAX_PATH];
	assert(GetCurrentDirectoryW(MAX_PATH, original));
	assert(GetTempFileNameW(original, L"mru", 0, recent_path));
	assert(!parse_launch(L"tkeditor.exe",file) && !*file && !root[0] && !files.names && !doc.length);
	press_ctrl('F',TRUE);
	type_query(L"needle");
	assert(!pending_search && !worker && !results);
	close_palette();
	press_palette(TRUE);
	assert(palette == action_palette && results == _countof(actions) && !files.names);
	check_list_navigation();
	Layout list = palette_layout();
	RECT thumb = scroll_thumb(list);
	assert(thumb.top == list.list && thumb.bottom < list.list+list.visible*list.row);
	SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(thumb.left,thumb.top));
	assert(palette == action_palette && selected == 0);
	SendMessageW(window, WM_KEYDOWN, VK_NEXT, 0);
	assert(selected > 0 && first_result > 0);
	assert(scroll_thumb(list).top > thumb.top);
	select_result(results-1);
	assert(scroll_thumb(list).bottom == list.list+list.visible*list.row);
	assert(paint(400,200));
	SendMessageW(window, WM_LBUTTONDOWN, 0, MAKELPARAM(0,0));
	assert(!palette && !doc.length);
	press_palette(TRUE);
	type_query(L"undx");
	assert(!results && !doc.length);
	type_query(L"\bo");
	assert(results && actions[matches[selected].index].id == cmd_undo);
	assert(!scroll_thumb(palette_layout()).bottom);
	type_query(L"\r");
	assert(!palette && !wcscmp(doc.text,L"M"));
	command(cmd_redo);
	assert(doc.length == 0 && doc.saved == doc.revision);
	assert(match_score(L"src\\readme",L"readme",NULL) > match_score(L"readme.md",L"readme",NULL));
	assert(match_score(L"readme.md",L"rdm",NULL) > match_score(L"roadmap.md",L"rdm",NULL));
	assert(match_score(L"README.md",L"rmz",NULL) == -1);
	Highlight highlight = {0};
	match_score(L"README.md",L"rdm",&highlight);
	assert(highlight.span > 3 && highlight.letters[0] && highlight.letters[3] && highlight.letters[4]);
	match_score(L"README.md",L"adm",&highlight);
	assert(highlight.span == 3 && !highlight.letters[0]);
	assert(parse_launch(L"tkeditor.exe . extra",file) == ERROR_BAD_ARGUMENTS);
	assert(!parse_launch(L"tkeditor.exe .",file) && !*file && !wcscmp(original, root));
	swprintf_s(dir, MAX_PATH, L"build/test folder %lu", GetCurrentProcessId());
	assert(CreateDirectoryW(dir, NULL));
	wchar_t line[MAX_PATH+32];
	swprintf_s(line, _countof(line), L"tkeditor.exe \"%s\"", dir);
	assert(!parse_launch(line,file) && !*file);
	wchar_t current[MAX_PATH];
	assert(GetCurrentDirectoryW(MAX_PATH, current) && !wcscmp(current, root));
	wchar_t caption[2*MAX_PATH+320], suffix[MAX_PATH+16];
	swprintf_s(suffix,_countof(suffix),L"tkeditor \u2014 %s",root);
	title();
	assert(GetWindowTextW(window,caption,_countof(caption)) && wcsstr(caption,suffix));
	SendMessageW(window, WM_SIZE, 0, MAKELPARAM(400,200));
	press_ctrl('P', TRUE);
	assert(!palette && !doc.length);
	press_palette(FALSE);
	assert(palette == file_palette && !results);
	SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0);
	assert(!palette);
	assert(CreateDirectoryW(L"sub dir", NULL));
	assert(CreateDirectoryW(L"sub dir\\deep", NULL));
	global_search_tests();
	symbol_tests();
	command(cmd_close);
	blacklist_tests();
	Document sample;
	assert(init_document(&sample, L"nested", 6));
	assert(!save_file(&sample, L"sub dir\\deep\\café.txt"));
	assert(!save_file(&sample, L"another.txt"));
	assert(!save_file(&sample, L"archive.txt"));
	destroy_document(&sample);
	press_palette(TRUE);
	type_query(L"opf\r");
	assert(palette == file_palette && results == 3);
	check_list_navigation();
	close_palette();
	input_editing();
	press_palette(FALSE);
	int input_y = palette_layout().y;
	type_query(L"ar");
	assert(palette_layout().y == input_y);
	assert(results == 2 && !wcscmp(item_name(matches[0].index),L"archive.txt"));
	type_query(L"\b\bDEEP/ca");
	assert(results == 1 && doc.length == 0);
	assert(palette_layout().y == input_y);
	type_query(L"!");
	assert(!results && palette_layout().y == input_y);
	type_query(L"\b");
	paint(400, 200);
	SendMessageW(window, WM_CHAR, '\r', 0);
	assert(!palette && !wcscmp(doc.text,L"nested") && wcsstr(path,L"deep\\café.txt"));
	press_palette(FALSE);
	assert(!wcscmp(item_name(matches[0].index),L"sub dir\\deep\\café.txt"));
	type_query(L"ca");
	assert(!wcscmp(item_name(matches[0].index),L"sub dir\\deep\\café.txt"));
	SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0);
	assert(!palette && !wcscmp(doc.text,L"nested"));
	assert(GetWindowTextW(window,caption,_countof(caption)) && wcsstr(caption,suffix));
	press_palette(FALSE);
	Layout p = palette_layout();
	SendMessageW(window, WM_LBUTTONDOWN, 0, MAKELPARAM(p.x+2*pad,p.list+p.row+4));
	assert(!palette && wcsstr(path,L"another.txt"));
	edit(L"new ", 4, 0);
	press_ctrl('S', FALSE);
	assert(doc.saved == doc.revision);
	assert(!load_file(&sample, L"another.txt") && !wcscmp(sample.text, L"new nested"));
	destroy_document(&sample);
	press_ctrl('W', FALSE);
	assert(tab_count == 1 && wcsstr(path,L"deep") && !wcscmp(doc.text,L"nested"));
	command(cmd_close);
	assert(IsWindow(window) && !*path && !doc.length && doc.count == 1 && doc.saved == doc.revision);
	press_palette(FALSE);
	assert(!wcscmp(item_name(matches[0].index), L"another.txt"));
	assert(!wcscmp(item_name(matches[1].index), L"sub dir\\deep\\café.txt"));
	type_query(L"ar");
	assert(!wcscmp(item_name(matches[0].index), L"archive.txt"));
	type_query(L"\b\b");
	assert(!wcscmp(item_name(matches[0].index), L"another.txt"));
	SendMessageW(window, WM_KEYDOWN, VK_DOWN, 0);
	type_query(L"\r");
	press_palette(FALSE);
	assert(results == 3 && !wcscmp(item_name(matches[0].index), L"sub dir\\deep\\café.txt"));
	assert(!wcscmp(item_name(matches[1].index), L"another.txt"));
	close_palette();
	assert(parse_launch(L"tkeditor.exe missing.txt",file) == ERROR_FILE_NOT_FOUND);
	assert(!parse_launch(L"tkeditor.exe \"sub dir\\deep\\café.txt\"",file));
	assert(!wcscmp(file,path) && wcsstr(root,L"sub dir\\deep"));
	command(cmd_close);
	change_document(open_existing,file);
	assert(!palette && !wcscmp(path,file) && !wcscmp(doc.text,L"nested"));
	press_palette(FALSE);
	assert(results == 1 && !wcscmp(item_name(matches[0].index),L"café.txt"));
	close_palette();
	assert(SetCurrentDirectoryW(current));
	swprintf_s(line,_countof(line),L"\"C:\\My Apps\\tkeditor.exe\" \"%s\"",file);
	assert(!parse_launch(line,file) && !wcscmp(file,path));
	assert(SetCurrentDirectoryW(current));
	assert(DeleteFileW(recent_path));
	recent_path[0] = 0;
	command(cmd_close);
	header_source_tests();
	navigation_tests();
	tab_tests();
	definition_tests();
	hint_tests();
	bookmark_tests();
	session_tests();
	assert(DeleteFileW(L"another.txt"));
	assert(DeleteFileW(L"archive.txt"));
	assert(DeleteFileW(L"sub dir\\deep\\café.txt"));
	assert(RemoveDirectoryW(L"sub dir\\deep"));
	assert(RemoveDirectoryW(L"sub dir"));
	assert(SetCurrentDirectoryW(original));
	assert(RemoveDirectoryW(dir));
	assert(!files.names && !matches);
	puts("Working directory and file navigation passed");
}

static void save_rules(int layer, const wchar_t *text)
{
	Document source;
	assert(init_document(&source, text, (int)wcslen(text)));
	assert(!save_file(&source, settings_files[layer].file));
	destroy_document(&source);
}

static void write_rules(int layer, const wchar_t *text)
{
	save_rules(layer,text);
	settings_files[layer].dirty = TRUE; // Simulate the watcher even for identical sizes and timestamps.
	check_settings();
}

static void quick_swap_tests(void)
{
	Document saved = doc;
	const wchar_t sample[] = L"x\ntrue\nextra";
	assert(init_document(&doc,sample,_countof(sample)-1));
	write_rules(0,L"add_swap: \"x|y|z\";\nadd_swap: \"true|false\";");
	assert(settings[0].swap_count == 2 && bound_command(parse_hotkey(L"Ctrl+Q")) == cmd_quick_swap);
	press_ctrl('Q',FALSE);
	assert(doc.text[0] == 'y' && doc.cursor == 1 && doc.anchor == 1);
	press_ctrl('Q',FALSE);
	assert(doc.text[0] == 'z');
	press_ctrl('Q',FALSE);
	assert(!wcscmp(doc.text,sample));
	move_caret(&doc,10,FALSE);
	Edit *before = doc.undo;
	press_ctrl('Q',FALSE);
	assert(doc.undo == before && doc.cursor == 10);
	move_caret(&doc,8,FALSE);
	press_ctrl('Q',FALSE);
	assert(!wcscmp(doc.text,L"x\ntrue\neytra") && doc.cursor == 9);
	command(cmd_undo);
	move_caret(&doc,doc.length,FALSE);
	type_query(L"x");
	for (const wchar_t *value = L"yzx"; *value; ++value) {
		press_ctrl('Q',FALSE);
		assert(doc.cursor == 13 && doc.anchor == 13 && doc.text[11] == 'a' && doc.text[12] == *value);
	}
	doc.anchor = 11;
	before = doc.undo;
	press_ctrl('Q',FALSE);
	assert(doc.undo == before && doc.anchor == 11 && doc.cursor == 13);
	for (int i = 0; i < 4; ++i) command(cmd_undo);
	assert(!wcscmp(doc.text,sample));
	doc.anchor = 6;
	doc.cursor = 2;
	press_ctrl('Q',FALSE);
	assert(!wcscmp(doc.text,L"x\nfalse\nextra") && doc.anchor == 7 && doc.cursor == 2);
	command(cmd_undo);
	assert(doc.anchor == 6 && doc.cursor == 2 && !wcscmp(doc.text,sample));
	command(cmd_redo);
	assert(doc.anchor == 7 && doc.cursor == 2);
	press_ctrl('Q',FALSE);
	assert(!wcscmp(doc.text,sample));
	write_rules(1,L"add_swap: \"x|long\";");
	write_rules(1,L"add_swap: \"x||bad\";");
	assert(settings[1].error_line == 1);
	command(cmd_all);
	command(cmd_line_cursors);
	press_ctrl('Q',FALSE);
	assert(caret_count == 3 && !wcscmp(doc.text,L"long\nfalse\nextra"));
	assert(carets[0].pos == 4 && carets[1].pos == 10 && doc.cursor == doc.length);
	command(cmd_undo);
	assert(!wcscmp(doc.text,sample) && caret_count == 3 && carets[1].pos == 6);
	carets[0] = (Caret){2,2,-1};
	carets[1] = (Caret){4,4,-1};
	carets[2] = (Caret){12,7,-1};
	sync_primary();
	press_ctrl('Q',FALSE);
	assert(caret_count == 2 && !wcscmp(doc.text,L"x\nfalse\nextra"));
	assert(doc.anchor == 13 && doc.cursor == 8);
	command(cmd_undo);
	assert(caret_count == 3 && doc.anchor == 12 && doc.cursor == 7);
	single_cursor();
	assert(DeleteFileW(settings_files[1].file));
	check_settings();
	doc.anchor = 8;
	doc.cursor = 9;
	press_palette(TRUE);
	type_query(L"quick_swap\r");
	assert(!palette && !wcscmp(doc.text,L"x\ntrue\neytra") && doc.anchor == 8 && doc.cursor == 9);
	destroy_document(&doc);
	doc = saved;
	title();
	reveal();
	puts("Quick Swap, exact selections, wraparound, local overrides and multiple cursors passed");
}

static void scroll_settings(void)
{
	Motion m = {0};
	BOOL moving = FALSE;
	assert(interpolate(&m,1,1,0.5,FALSE,&moving) == 0 && moving);
	assert(interpolate(&m,1,1.25,0.5,FALSE,&moving) == 0.5);
	assert(interpolate(&m,3,1.25,0.5,FALSE,&moving) == 0.5);
	assert(interpolate(&m,3,1.5,0.5,FALSE,&moving) == 1.75);
	moving = FALSE;
	assert(interpolate(&m,3,1.75,0.5,FALSE,&moving) == 3 && !moving);
	assert(interpolate(&m,-3,2,0,FALSE,&moving) == -3 && !moving);
	assert(interpolate(&m,7,3,1,TRUE,&moving) == 7 && !moving);
	Document saved = doc;
	assert(init_document(&doc, L"\n\n\n\n\n\n\n\n\n\n\n\n", 12));
	SendMessageW(window, WM_SIZE, 0, MAKELPARAM(400,tab_height()+2*pad+9*gpu.ch));
	move_caret(&doc, 8, FALSE);
	assert(top == 0);
	write_rules(0,L"cursor_smoothness: 0.5;\nscroll_smoothness: 1.25;\ncursor_trail_duration: 0.45;");
	assert(cursor_trail_duration == 0.45);
	write_rules(1,L"cursor_trail_duration: 0;");
	assert(!cursor_trail_duration && cursor_smoothness == 0.5);
	write_rules(1,L"cursor_trail_duration: -1;");
	assert(settings[1].error_line == 1 && !cursor_trail_duration);
	assert(cursor_smoothness == 0.5 && scroll_smoothness == 1.25);
	assert(paint(400,200) && !animating);
	move_caret(&doc, 9, FALSE);
	assert(top == 1);
	assert(paint(400,200) && animating && doc.cursor == 9);
	assert(scroll_motion.from == 0 && scroll_motion.target == 1);
	assert(cursor_motion[0].y.from == 8 && cursor_motion[0].y.target == 9);
	edit(L"x",1,0);
	assert(doc.cursor == 10 && doc.text[9] == 'x' && paint(400,200));
	assert(cursor_motion[0].x.from == 0 && cursor_motion[0].x.target == 1);
	// Advance both animations past their deadlines without sleeping.
	cursor_motion[0].x.start -= 2;
	cursor_motion[0].y.start -= 2;
	scroll_motion.start -= 2;
	assert(paint(400,200) && !animating);
	assert(cursor_motion[0].x.from == 1 && cursor_motion[0].y.from == 9 && scroll_motion.from == 1);
	POINT mouse = {100,tab_height()+pad};
	assert(ClientToScreen(window,&mouse));
	SendMessageW(window,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),MAKELPARAM(mouse.x,mouse.y));
	assert(top == 4 && doc.cursor == 10 && paint(400,200) && animating);
	assert(scroll_motion.from == 1 && scroll_motion.target == 4);
	SendMessageW(window,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),MAKELPARAM(mouse.x,mouse.y));
	command(cmd_undo);
	write_rules(1,L"cursor_smoothness: 0;");
	assert(cursor_trail_duration == 0.45);
	assert(!cursor_smoothness && scroll_smoothness == 1.25);
	write_rules(1,L"scroll_smoothness: -0.5;");
	assert(settings[1].error_line && !cursor_smoothness && scroll_smoothness == 1.25);
	write_rules(1,L"scroll_smoothness: 0.0;");
	assert(cursor_smoothness == 0.5 && !scroll_smoothness);
	assert(paint(400,200) && scroll_motion.from == top);
	assert(DeleteFileW(settings_files[1].file));
	write_rules(0, L"scroll_offset: 0.5;");
	assert(!scroll_smoothness && !cursor_smoothness && paint(400,200) && !animating);
	assert(cursor_trail_duration == 0.2);
	assert(top == 3);
	move_caret(&doc, 5, FALSE);
	assert(top == 3);
	move_caret(&doc, 4, FALSE);
	assert(top == 2);
	write_rules(1, L"scroll_offset: 1.0;");
	assert(top == 0);
	move_caret(&doc, 0, FALSE);
	assert(top == -4 && paint(400,200));
	SendMessageW(window, WM_SIZE, 0, MAKELPARAM(400,tab_height()+2*pad+6*gpu.ch));
	assert(top == -3);
	move_caret(&doc, 12, FALSE);
	assert(top == 9);
	write_rules(1, L"scroll_offset: 1.01;");
	assert(settings[1].error_line && scroll_offset == 1);
	write_rules(1, L"scroll_offset: 0.0;");
	move_caret(&doc, 0, FALSE);
	assert(top == 0);
	assert(DeleteFileW(settings_files[1].file));
	check_settings();
	assert(scroll_offset == 0.5 && top == -2);
	SendMessageW(window, WM_SIZE, 0, MAKELPARAM(400,tab_height()+2*pad+gpu.ch));
	assert(top == 0);
	assert(DeleteFileW(settings_files[0].file));
	check_settings();
	assert(scroll_offset == 0);
	destroy_document(&doc);
	doc = saved;
	SendMessageW(window, WM_SIZE, 0, MAKELPARAM(400,200));
	puts("Cursor and scroll animation, vertical offsets and hot reload passed");
}

static void function_header_tests(void)
{
	Document saved = doc;
	const wchar_t source[] = L"void update()\n{\n\tif (ready()) {\n\t\twork();\n\n\t}\n}\nint outside;\n"
		L"class Game:\n    def tick(self) -> None:\n        if ready():\n            run()\n    other = 1\n"
		L"void render(\n    int x,\n    int y) {\n    draw();\n}\n"
		L"void done() {}\n\n/*\nvoid fake() {\n    text\n*/\n"
		L"func Builder<2048> describe(int id)\n{\n\n\tfor_enum(i, Kind) {\n\t\tfor (;;) {\n"
		L"\t\t\tforeach_val(j, v, items) {\n\t\t\t\tuse(v);\n\t\t\t}\n\t\t\tadd(\n\t\t\t\tid\n\t\t\t);\n\t\t}\n\t}\n}\n"
		L"run() {\n    each(item) {\n        use(item);\n    }\n}\n"
		L"    void nested() {\n        log(\"}\"); // }\n    }\nvoid unfinished() {\n";
	assert(init_document(&doc,source,_countof(source)-1));
	++document_id;
	assert(show_function_header && pinned_header(3,0) < 0);
	assert(pinned_header(3,1) == 0 && current_header.end == 13);
	assert(pinned_header(4,2) == 0 && pinned_header(6,2) == 0);
	assert(pinned_header(7,2) < 0);
	doc.comments = hash_comments;
	assert(pinned_header(11,10) == doc.lines[9]+4 && current_header.end == line_end(&doc,9)-1);
	assert(pinned_header(12,10) < 0);
	doc.comments = slash_comments;
	assert(pinned_header(16,14) == doc.lines[13]);
	assert(pinned_header(19,19) < 0 && pinned_header(22,22) < 0);
	// A loop macro must not hide the declaration while visible or replace it when scrolled off.
	for (int i = 26; i <= 37; ++i) {
		assert(pinned_header(i,25) == doc.lines[24] && current_header.end == line_end(&doc,24));
		assert(pinned_header(i,i-1) == doc.lines[24]);
	}
	assert(pinned_header(40,39) == doc.lines[38]);
	doc.comments = plain_text;
	assert(pinned_header(16,14) < 0);
	doc.comments = slash_comments;
	top = 3;
	move_caret(&doc,doc.lines[3],FALSE);
	assert(top == 2 && paint(400,200));
	SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(text_origin(),tab_height()+pad));
	assert(doc.cursor == 0 && top == 0);
	press_ctrl('J',FALSE);
	assert(doc.cursor == doc.lines[6] && doc.anchor == doc.cursor);
	press_ctrl('J',FALSE);
	assert(doc.cursor == 0);
	move_caret(&doc,doc.lines[34],FALSE);
	press_ctrl('J',FALSE);
	assert(doc.cursor == doc.lines[24] && doc.anchor == doc.cursor && top == 24);
	press_ctrl('J',FALSE);
	assert(doc.cursor == doc.lines[37] && doc.anchor == doc.cursor);
	move_caret(&doc,doc.lines[27]+1,FALSE);
	press_ctrl('J',FALSE);
	assert(doc.cursor == doc.lines[24]);
	move_caret(&doc,doc.lines[13],FALSE);
	press_ctrl('J',FALSE);
	assert(doc.cursor == doc.lines[17]);
	move_caret(&doc,doc.lines[18],FALSE);
	press_ctrl('J',FALSE);
	assert(doc.cursor == line_end(&doc,18)-1);
	move_caret(&doc,doc.lines[46],FALSE);
	press_ctrl('J',FALSE);
	assert(doc.cursor == doc.lines[46]);
	move_caret(&doc,doc.lines[7],FALSE);
	press_ctrl('J',FALSE);
	assert(doc.cursor == doc.lines[7]);
	write_rules(0,L"show_function_header: false;");
	assert(!show_function_header && pinned_header(3,1) < 0);
	move_caret(&doc,doc.lines[44],FALSE);
	press_ctrl('J',FALSE);
	assert(doc.cursor == doc.lines[43]+4);
	press_ctrl('J',FALSE);
	assert(doc.cursor == doc.lines[45]+4);
	move_caret(&doc,doc.lines[11],FALSE);
	press_ctrl('J',FALSE);
	assert(doc.cursor == doc.lines[9]+4 && doc.anchor == doc.cursor);
	press_ctrl('J',FALSE);
	assert(doc.cursor == doc.lines[9]+4);
	write_rules(1,L"show_function_header: true;");
	assert(pinned_header(3,1) == 0);
	assert(replace_range(&doc,doc.lines[1],doc.lines[1]+1,L";",1));
	assert(pinned_header(3,1) < 0);
	assert(DeleteFileW(settings_files[1].file) && DeleteFileW(settings_files[0].file));
	check_settings();
	assert(show_function_header);
	destroy_document(&doc);
	doc = saved;
	++document_id;
	puts("Pinned function headers, indentation, click navigation and settings passed");
}

static void syntax_colors(void)
{
	const wchar_t source[] = L"return \"https://example.com/\\\"/*return*/\"; // \"return\n"
		L"'\"' /* \"\r\nreturn // \"\n*/ return \"//\"";
	Document sample;
	assert(init_document(&sample,source,_countof(source)-1));
	write_rules(0,L"string: 0xCE9178;\ncomment: 0x00CC00;\n\"return\": 0xFF0000;");
	const UINT orange = RGB(206,145,120), green = RGB(0,204,0), red = RGB(255,0,0);
	const UINT *colors = highlight_line(&sample,3,0,30,NULL);
	assert(colors[0] == green && colors[1] == green && colors[2] == default_ink);
	assert(colors[3] == red && colors[10] == orange && colors[12] == orange);
	colors = highlight_line(&sample,0,0,60,NULL);
	int semi = (int)(wcschr(source,';')-source);
	assert(colors[0] == red && colors[semi] == default_ink);
	for (int i = 7; i < semi; ++i) assert(colors[i] == orange);
	for (int i = semi+2; i < line_end(&sample,0); ++i) assert(colors[i] == green);
	colors = highlight_line(&sample,0,14,1,NULL);
	assert(colors[0] == orange && colors[1] == orange);
	colors = highlight_line(&sample,1,0,8,NULL);
	assert(colors[1] == orange && colors[4] == green);
	assert(highlight_line(&sample,2,0,10,NULL)[0] == green);
	int pos = sample.lines[1]+4;
	assert(replace_range(&sample,pos,pos+2,L"",0));
	assert(highlight_line(&sample,2,0,10,NULL)[0] == red);
	history(&sample,FALSE);
	assert(highlight_line(&sample,2,0,10,NULL)[0] == green);
	write_rules(1,L"comment: null;\n\"return\": 0x0000FF;");
	colors = highlight_line(&sample,3,0,30,NULL);
	assert(colors[0] == default_ink && colors[3] == RGB(0,0,255) && colors[12] == orange);
	write_rules(1,L"string: 0x000000;");
	colors = highlight_line(&sample,3,0,30,NULL);
	assert(colors[0] == green && colors[12] == RGB(0,0,0));
	write_rules(1,L"string: 0x123;");
	assert(settings[1].error_line && highlight_line(&sample,0,0,60,NULL)[7] == RGB(0,0,0));
	assert(DeleteFileW(settings_files[1].file));
	check_settings();
	assert(comment_style(L"src\\main.CPP") == slash_comments);
	assert(comment_style(L"src.py/unknown.xyz") == slash_comments);
	assert(comment_style(L"src.py/unknown") == slash_comments);
	assert(comment_style(L".tkeditor") == hash_comments);
	assert(comment_style(L"settings.txt") == plain_text);
	assert(comment_style(L"README.Md") == plain_text);
	assert(comment_style(L"build.sh") == hash_comments);
	assert(comment_style(L"config.YML") == hash_comments);
	assert(comment_style(L"test.lua") == dash_comments);
	const wchar_t operators[] = L"/*\n\"#\" // 2 # return";
	assert(replace_range(&sample,0,sample.length,operators,_countof(operators)-1));
	assert(highlight_line(&sample,1,0,30,NULL)[0] == green);
	wchar_t name[MAX_PATH];
	swprintf_s(name,MAX_PATH,L"build\\syntax-%lu.PY",GetCurrentProcessId());
	FileVersion saved;
	assert(!save_version(&sample,name,NULL,&saved));
	assert(sample.comments == hash_comments && !sample.scanned_lines);
	colors = highlight_line(&sample,1,0,30,NULL);
	assert(colors[1] == orange && colors[4] == default_ink && colors[9] == green && colors[11] == green);
	assert(!load_file(&sample,name) && sample.comments == hash_comments);
	assert(DeleteFileW(name));
	swprintf_s(name,MAX_PATH,L"build\\syntax-%lu.TxT",GetCurrentProcessId());
	const wchar_t notes[] = L"I'm a frog\nhttps://meshy.ai/\n/* \"return\" */";
	assert(replace_range(&sample,0,sample.length,notes,_countof(notes)-1));
	assert(!save_version(&sample,name,NULL,&saved) && sample.comments == plain_text);
	assert(highlight_line(&sample,0,0,30,NULL)[2] == default_ink);
	assert(!load_file(&sample,name) && sample.comments == plain_text);
	UINT ink;
	colors = highlight_line(&sample,1,0,30,&ink);
	assert(colors[8] == default_ink && ink == CLR_INVALID);
	colors = highlight_line(&sample,2,0,30,&ink);
	assert(colors[0] == default_ink && colors[4] == red && ink == CLR_INVALID && !sample.scanned_lines);
	assert(DeleteFileW(name));
	sample.comments = comment_style(L"query.sql");
	assert(replace_range(&sample,0,sample.length,L"'--' -- return",14));
	colors = highlight_line(&sample,0,0,20,NULL);
	assert(colors[1] == orange && colors[5] == green && colors[8] == green);
	destroy_document(&sample);
	puts("String and comment colors, clipping, cache invalidation and overrides passed");
}

static void comment_extensions(void)
{
	const wchar_t source[] = L"// hi\n\"// hi\"\nx; /* hi */  \n/* hi */ x;\n# hi\n-- hi\n/* start\nmiddle\n*/";
	Document sample;
	assert(init_document(&sample,source,_countof(source)-1));
	write_rules(0,L"comment: 0x123456;");
	write_rules(1,L"extend_comments: false;");
	UINT ink;
	highlight_line(&sample,0,0,20,&ink);
	assert(ink == CLR_INVALID);
	write_rules(1,L"extend_comments: true;");
	write_rules(1,L"extend_comments: maybe;");
	assert(settings[1].error_line == 1 && extend_comments);
	for (int row = 0; row < sample.count; ++row) {
		sample.comments = row == 4 ? hash_comments : row == 5 ? dash_comments : slash_comments;
		highlight_line(&sample,row,0,20,&ink);
		assert(ink == (row == 1 || row == 3 ? CLR_INVALID : RGB(18,52,86)));
	}
	assert(DeleteFileW(settings_files[1].file));
	write_rules(0,L"extend_comments: false;");
	assert(!extend_comments);
	write_rules(0,L"");
	assert(extend_comments && paint(400,200) && !gpu.used);
	// Five characters, one visual space, then dashes in cells 6 through 11.
	paint_line(&sample,0,0,0,0,11,0,0,no_braces,NULL);
	assert(gpu.used == 4+6 && gpu.batch[4].color == (foreground_color | 0xff000000u));
	assert(gpu.keys[1+'-'%1023] == '-'+1);
	flush_batch();
	paint_line(&sample,0,0,0,12,11,0,0,no_braces,NULL);
	assert(gpu.used == 12 && !wcscmp(sample.text,source) && sample.revision == sample.saved);
	flush_batch();
	destroy_document(&sample);
	puts("Visual comment extensions, syntax, horizontal scrolling and overrides passed");
}

static void check_brace_pair(int open, int close)
{
	assert(doc.text[open] == '{' && doc.text[close] == '}');
	for (int side = 0; side <= 1; ++side) {
		doc.cursor = open+side;
		BracePair pair = caret_braces();
		assert(pair.at == open && pair.match == close);
		doc.cursor = close+side;
		pair = caret_braces();
		assert(pair.at == close && pair.match == open);
	}
}

static void brace_pair_tests(void)
{
	Document saved = doc;
	const wchar_t source[] = L"{\n\t{\n\t\t\"}\" // {\n\t\t/* }\n\t\t{ */\n\t}\n}\n{ { } }\n} {";
	assert(init_document(&doc,source,_countof(source)-1));
	++document_id;
	assert(!closing_brace_min_lines);
	check_brace_pair(0,doc.lines[6]);
	check_brace_pair(doc.lines[1]+1,doc.lines[5]+1);
	BracePair pair = caret_braces();
	assert(paint(400,200) && !gpu.used);
	for (int row = 1; row <= 5; row += 4) {
		paint_line(&doc,row,0,0,1,20,0,0,pair,NULL);
		assert(gpu.used == 2 && gpu.batch[1].color == (RGB(255,215,120) | 0xff000000u));
		flush_batch();
	}
	int start = doc.lines[7];
	check_brace_pair(start,start+6);
	check_brace_pair(start+2,start+4);
	for (int i = doc.lines[2]; i < doc.lines[5]; ++i)
		if (doc.text[i] == '{' || doc.text[i] == '}') assert(cached_brace(i) < 0);
	assert(cached_brace(doc.lines[8]) < 0 && cached_brace(doc.length-1) < 0);
	doc.cursor = doc.length;
	assert(caret_braces().match < 0);
	assert(replace_range(&doc,doc.length,doc.length,L" }",2));
	check_brace_pair(doc.length-3,doc.length-1);
	const wchar_t notes[] = L"I'm // { text }";
	assert(replace_range(&doc,0,doc.length,notes,_countof(notes)-1));
	assert(cached_brace(7) < 0);
	doc.comments = plain_text;
	check_brace_pair(7,doc.length-1);
	destroy_document(&doc);
	doc = saved;
	++document_id;
	puts("Matching brace highlights, both caret sides, nesting and edits passed");
}

static void brace_label_tests(void)
{
	Document saved = doc;
	const wchar_t source[] = L"void run()\n{\n\tif(hello) {\n\t\tprint(\"}\"); // {\n"
		L"\t\t/* {\n\t\t}\n\t\t*/\n\t}\n}\n}\na { b {\n}\n}\nif(x) {\n} else {\n}"
		L"\n// @Note: Build refine table\n{\n}\nwork(); // done\n{\n}\n/* note */\n{\n}\nif(x) // note\n{\n}";
	assert(init_document(&doc,source,_countof(source)-1));
	++document_id;
	assert(!closing_brace_min_lines);
	write_rules(0,L"closing_brace_min_lines: 5;");
	assert(closing_brace_min_lines == 5 && paint(400,200) && !gpu.used);
	assert(cached_brace(first_nonblank(&doc,5)) < 0 && cached_brace(doc.lines[9]) < 0);
	assert(cached_brace(doc.lines[11]) == doc.lines[10]+6 && cached_brace(doc.lines[12]) == doc.lines[10]+2);
	assert(cached_brace(doc.lines[15]) == doc.lines[14]+7);
	paint_brace_label(7,line_end(&doc,7),0,0,30);
	assert(gpu.used == 9 && gpu.batch[0].color == (ui.muted | 0xff000000u)); // if(hello)
	flush_batch();
	write_rules(1,L"closing_brace_min_lines: 6;");
	paint_brace_label(7,line_end(&doc,7),0,0,30);
	assert(!gpu.used);
	paint_brace_label(8,line_end(&doc,8),0,0,30);
	assert(gpu.used == 9 && !wcscmp(doc.text,source) && doc.saved == doc.revision); // void run()
	flush_batch();
	write_rules(1,L"closing_brace_min_lines: 1;");
	for (int row = 18; row <= 24; row += 3)
		paint_brace_label(row,line_end(&doc,row),0,0,30);
	assert(!gpu.used);
	paint_brace_label(27,line_end(&doc,27),0,0,30);
	assert(gpu.used == 5); // if(x)
	flush_batch();
	write_rules(1,L"closing_brace_min_lines: 0;");
	paint_brace_label(8,line_end(&doc,8),0,0,30);
	assert(!gpu.used && !closing_brace_min_lines);
	write_rules(1,L"closing_brace_min_lines: 1.5;");
	assert(settings[1].error_line == 1 && !closing_brace_min_lines);
	assert(DeleteFileW(settings_files[1].file));
	check_settings();
	assert(closing_brace_min_lines == 5);
	assert(replace_range(&doc,doc.lines[1],doc.lines[1]+1,L" ",1));
	assert(cached_brace(doc.lines[8]) < 0);
	write_rules(0,L"");
	assert(!closing_brace_min_lines);
	destroy_document(&doc);
	doc = saved;
	++document_id;
	puts("Closing brace hints, nesting, threshold, overrides and edits passed");
}

static void wait_settings_message(WPARAM layer)
{
	ULONGLONG deadline = GetTickCount64()+3000;
	for (;;) {
		MSG msg;
		assert(GetTickCount64() < deadline);
		if (!PeekMessageW(&msg,window,settings_changed,settings_changed,PM_REMOVE)) {
			Sleep(1);
			continue;
		}
		DispatchMessageW(&msg);
		if (msg.wParam == layer) return;
	}
}

static void settings_watch_tests(const wchar_t *folder)
{
	wchar_t dir[MAX_PATH], temp[MAX_PATH];
	swprintf_s(dir,MAX_PATH,L"%s\\watch-%lu",folder,GetCurrentProcessId());
	assert(CreateDirectoryW(dir,NULL));
	swprintf_s(settings_files[1].file,MAX_PATH,L"%s\\.tkeditor",dir);
	assert(start_settings_watch(window));
	Document source;
	const wchar_t rule[] = L"indentation_display_size: 3;";
	assert(init_document(&source,rule,_countof(rule)-1));
	assert(!save_file(&source,settings_files[0].file));
	wait_settings_message(1);
	assert(tab_width == 3);

	// A writer can keep the new file locked long after the create notification.
	HANDLE file = CreateFileW(settings_files[1].file,GENERIC_WRITE,0,NULL,CREATE_NEW,0,NULL);
	assert(file != INVALID_HANDLE_VALUE);
	const char local[] = "indentation_display_size: 7;";
	DWORD written;
	assert(WriteFile(file,local,sizeof(local)-1,&written,NULL) && written == sizeof(local)-1);
	wait_settings_message(2);
	for (int i = 0; i < 3; ++i) {
		wait_settings_message(0);
		assert(tab_width == 3 && !settings[1].error_line);
	}
	CloseHandle(file);
	wait_settings_message(0);
	assert(tab_width == 7);
	swprintf_s(temp,MAX_PATH,L"%s\\other",dir);
	assert(MoveFileW(settings_files[1].file,temp));
	while (tab_width == 7) wait_settings_message(2);
	assert(tab_width == 3);
	assert(MoveFileW(temp,settings_files[1].file));
	wait_settings_message(2);
	assert(tab_width == 7);
	assert(DeleteFileW(settings_files[1].file));
	wait_settings_message(2);
	assert(tab_width == 3);
	stop_settings_watch();
	destroy_document(&source);
	assert(RemoveDirectoryW(dir));
	puts("Settings directory notifications, locked retries, renames and deletion passed");
}

static void keybinding_tests(void)
{
	assert(_countof(actions) == cmd_count-1);
	for (int i = 0; i < (int)_countof(actions); ++i) {
		int id = actions[i].id;
		assert(command_id(actions[i].internal) == id);
		for (int j = 0; j < i; ++j) assert(actions[j].id != id);
		for (int j = 0; j < 2; ++j) {
			UINT k = defaults.items[id].key[j];
			if (k) assert(bound_command(k) == id);
		}
	}
	write_rules(0,L"go_to_line: \"CTRL+j\";\ncommand_palette: \"F8\";\nexit: null;\n"
		L"show_function_hints: \"F9\";\nnew_file: \"Alt+N\";\nredo: \"Ctrl+R\";");
	assert(!settings[0].error_line && !wcscmp(shortcuts[cmd_line],L"CTRL+j"));
	assert(bound_command(parse_hotkey(L"Ctrl+L")) == cmd_snippet);
	assert(!bound_command(parse_hotkey(L"Ctrl+Y")) && !bound_command(parse_hotkey(L"Ctrl+Shift+Z")));
	assert(bound_command(parse_hotkey(L"Ctrl+O")) == cmd_definition);
	assert(!bound_command(parse_hotkey(L"Ctrl+U")));
	press_ctrl('G',FALSE);
	press_key(VK_F1,FALSE,FALSE);
	press_alt(VK_F4);
	assert(IsWindow(window) && !palette);
	press_key(VK_F8,FALSE,FALSE);
	assert(palette == action_palette);
	type_query(L"go_to_line");
	assert(results && actions[matches[0].index].id == cmd_line && paint(500,300));
	type_query(L"\r");
	assert(palette == line_palette);
	close_palette();
	press_ctrl('J',FALSE);
	assert(palette == line_palette);
	close_palette();
	press_alt('N');
	assert(tab_count == 2 && !doc.length);
	command(cmd_close);
	press_modified(VK_MENU,FALSE,FALSE,TRUE);
	assert(!hints_held);
	SendMessageW(window,WM_SYSKEYUP,VK_MENU,0);
	press_key(VK_F9,FALSE,FALSE);
	assert(hints_held);
	SendMessageW(window,WM_KEYUP,VK_F9,0);
	assert(!hints_held);

	int width = tab_width;
	write_rules(1,L"indentation_display_size: 11;\nopen_local_settings: \"F8\";");
	assert(settings[1].error_line == 2 && tab_width == width);
	assert(bound_command(parse_hotkey(L"F8")) == cmd_palette);
	const wchar_t *message = inherited_error(&settings[1],1);
	assert(message && wcsstr(message,L"F8") && wcsstr(message,L"command_palette: null;"));
	assert(inherited_error(&settings[0],1) == message);
	write_rules(1,L"go_to_line: \"Ctrl+P\";\nopen_local_settings: \"F8\";\ncommand_palette: null;");
	assert(!settings[1].error_line && !*shortcuts[cmd_open] && !*shortcuts[cmd_palette]);
	assert(bound_command(parse_hotkey(L"Ctrl+J")) == cmd_function_start);
	press_ctrl('P',FALSE);
	assert(palette == line_palette);
	close_palette();
	write_rules(1,L"go_to_line: \"Ctrl+P\";\nfind: \"F7, CTRL+p\";\nnew_file: null;\nindentation_display_size: 11;");
	assert(settings[1].error_line == 1 && settings[1].conflicts[0] == 2 && settings[1].conflicts[1] == 1);
	assert(tab_width == width && *shortcuts[cmd_new] && bound_command(parse_hotkey(L"Ctrl+P")) == cmd_line);
	assert(!bound_command(parse_hotkey(L"F7")));
	write_rules(1,L"\"python_A\": \"\"\"\n# hotkey: Shift+Ctrl+J\npass\n\"\"\"\n"
		L"find: \"CTRL+SHIFT+j\";\nsave: \"F7\";\nredo: \"F7\";");
	assert(settings[1].error_line == 2 && settings[1].conflicts[1] == 5 && settings[1].conflicts[4] == 2);
	assert(settings[1].conflicts[5] == 7 && settings[1].conflicts[6] == 6 && !settings[1].snippet_count);
	write_rules(1,L"find: null;\ngo_to_line: \"Ctrl+Bogus\";");
	assert(settings[1].error_line == 2 && !settings[1].conflicts && bound_command(parse_hotkey(L"Ctrl+P")) == cmd_line);
	write_rules(1,L"go_to_line: null;\nfind: \"Ctrl+P\";\nnew_file: null;");
	assert(!settings[1].error_line && !*shortcuts[cmd_line] && !*shortcuts[cmd_new]);
	assert(bound_command(parse_hotkey(L"Ctrl+P")) == cmd_find);
	write_rules(0,L"save: \"Ctrl+R, Shift+Ctrl+J\";");
	write_rules(1,L"find: \"CTRL+SHIFT+j\";");
	assert(settings[1].error_line == 1 && bound_command(parse_hotkey(L"Ctrl+Shift+J")) == cmd_save);
	assert(wcsstr(inherited_error(&settings[1],0),L"save: null;"));
	write_rules(0,L"save: \"Ctrl+R\";");
	assert(!settings[1].error_line && bound_command(parse_hotkey(L"Ctrl+Shift+J")) == cmd_find);
	write_rules(0,L"save: \"Shift+Ctrl+J\";");
	assert(settings[0].error_line == 1 && bound_command(parse_hotkey(L"Ctrl+R")) == cmd_save);
	write_rules(1,L"find: \"CTRL+SHIFT+j\";\nsave: \"F9\";");
	assert(!settings[0].error_line && !settings[1].error_line && bound_command(parse_hotkey(L"F9")) == cmd_save);
	write_rules(1,L"\"python_Local\": \"\"\"\n# hotkey: Ctrl+Shift+J\npass\n\"\"\"");
	assert(settings[1].error_line == 2 && wcsstr(inherited_error(&settings[1],1),L"save: null;"));
	write_rules(0,L"\"python_Global\": \"\"\"\n# hotkey: Ctrl+Shift+J\npass\n\"\"\"");
	assert(settings[1].error_line == 2 && wcsstr(inherited_error(&settings[1],1),L"python_Global"));
	write_rules(1,L"\"python_Global\": \"\"\"\n# hotkey: Ctrl+Shift+J\npass\n\"\"\"");
	assert(!settings[1].error_line && python_binding(parse_hotkey(L"Ctrl+Shift+J"))->local);
	write_rules(0,L"go_to_line: \"Ctrl+J\";");
	assert(DeleteFileW(settings_files[1].file));
	check_settings();
	assert(bound_command(parse_hotkey(L"Ctrl+J")) == cmd_line);
	write_rules(0,L"# defaults");
	assert(bound_command(parse_hotkey(L"Ctrl+G")) == cmd_line);
	assert(bound_command(parse_hotkey(L"Alt+F4")) == cmd_exit);
	puts("Command names, remapping, overrides, conflicts and unbinding passed");
}

static void startup_binding_tests(void)
{
	assert(DeleteFileW(settings_files[0].file));
	check_settings();
	const wchar_t duplicate[] = L"save: \"F8\";\n# comment\nfind: \"f8\";";
	for (int i = 0; i < 3; ++i) {
		assert(!settings_files[0].present && !settings_files[1].present);
		save_rules(0,i == 0 ? duplicate : L"save: \"F8\";");
		save_rules(1,i == 1 ? duplicate : L"find: \"F8\";");
		expected_detail = i == 0 ? L"global .tkeditor shortcut conflict on lines 1 and 3" :
			i == 1 ? L"local .tkeditor shortcut conflict on lines 1 and 3" : L"save: null;";
		startup_settings();
		assert(!expected_detail && settings[i != 0].error_line == 1);
		assert(bound_command(parse_hotkey(L"F8")) == (i == 0 ? cmd_find : cmd_save));
		if (i == 2) {
			assert(inherited_error(&settings[0],0) && inherited_error(&settings[1],0));
			write_rules(1,L"find: \"F8\";\nsave: null;");
			assert(!settings[1].error_line && !settings[1].inherited_count);
			assert(bound_command(parse_hotkey(L"F8")) == cmd_find && !*shortcuts[cmd_save]);
		}
		assert(DeleteFileW(settings_files[0].file) && DeleteFileW(settings_files[1].file));
		check_settings();
		assert(!bound_command(parse_hotkey(L"F8")));
	}
	puts("Startup shortcut conflicts within and across settings files passed");
}

static void editor_color_tests(void)
{
	write_rules(0,L"background_color: 0xffffff;\nforeground_color: 0x000000;");
	assert(ui.mask == light_background_mask && ui.text == 0);
	assert(occurrence_color == RGB(198,198,198) && occurrence_color != selection_color);
	assert(ui.panel == RGB(237,237,237) && ui.input == RGB(221,221,221));
	assert(GetRValue(ui.muted) < 100 && GetRValue(ui.thumb) < 140);
	assert(GetBValue(ui.selection) > GetRValue(ui.selection) && GetRValue(ui.selection) > 160);
	write_rules(1,L"background_color: 0xfff0cc;");
	assert(GetRValue(ui.panel) > GetBValue(ui.panel) && ui.text == 0);
	assert(DeleteFileW(settings_files[1].file));
	check_settings();
	assert(ui.panel == RGB(237,237,237));
	write_rules(0,L"foreground_color: 0x010203;\nbackground_color: 0x040506;\ncursor_color: 0x070809;\n"
		L"\"foo\": null;\nstring: null;\ncomment: null;");
	assert(foreground_color == RGB(1,2,3) && background_color == RGB(4,5,6) && cursor_color == RGB(7,8,9));
	assert(brightness(occurrence_color) > brightness(background_color)+40000);
	assert(occurrence_color != selection_color);
	write_rules(1,L"foreground_color: 0x000000;\nbackground_color: null;");
	assert(!foreground_color && background_color == default_background && cursor_color == RGB(7,8,9));
	write_rules(1,L"foreground_color: 0xffffff;\ncursor_color: 0x123;");
	assert(settings[1].error_line == 2 && !foreground_color && cursor_color == RGB(7,8,9));
	Document sample;
	const wchar_t text[] = L"foo \"x\" // x";
	assert(init_document(&sample,text,_countof(text)-1));
	const UINT *colors = highlight_line(&sample,0,0,sample.length,NULL);
	assert(colors);
	for (int i = 0; i < sample.length; ++i) assert(colors[i] == 0);
	destroy_document(&sample);
	assert(DeleteFileW(settings_files[1].file));
	check_settings();
	assert(foreground_color == RGB(1,2,3) && background_color == RGB(4,5,6));
}

static void color_settings(void)
{
	init_settings(L"");
	assert(wcsstr(settings_files[0].file, L"\\.tkeditor") && !settings_files[1].file[0]);
	init_settings(L"C:\\project");
	assert(!wcscmp(settings_files[1].file,L"C:\\project\\.tkeditor"));
	init_settings(L"");
	wchar_t build_dir[MAX_PATH];
	DWORD length = GetFullPathNameW(L"build",MAX_PATH,build_dir,NULL);
	assert(length && length < MAX_PATH);
	assert(GetTempFileNameW(build_dir, L"glb", 0, settings_files[0].file));
	settings_watch_tests(build_dir);
	assert(DeleteFileW(settings_files[0].file));
	check_settings();
	assert(GetTempFileNameW(build_dir, L"glb", 0, settings_files[0].file));
	assert(GetTempFileNameW(build_dir, L"loc", 0, settings_files[1].file));
	assert(DeleteFileW(settings_files[1].file));
	assert(!ensure_global_settings());
	Document generated = {0}, example = {0};
	assert(!load_file(&generated,settings_files[0].file) && !generated.length);
	assert(DeleteFileW(settings_files[0].file));
	assert(!ensure_global_settings());
	assert(!load_file(&generated,settings_files[0].file) && !load_file(&example,L".tkeditor.example"));
	assert(generated.length && !wcscmp(generated.text,example.text));
	check_settings();
	assert(settings[0].colors.foreground.set && foreground_color == default_ink);
	assert(settings[0].colors.background.set && background_color == default_background);
	assert(settings[0].colors.cursor.set && cursor_color == default_cursor);
	assert(settings[0].extend_comments == setting_on && extend_comments);
	assert(settings[0].trim_whitespace_on_save == setting_on);
	assert(settings[0].show_line_numbers == setting_on && show_line_numbers);
	assert(settings[0].show_function_header == setting_on && show_function_header);
	assert(settings[0].cursor_trail_duration.set && cursor_trail_duration == 0.2);
	assert(!ui.mask && ui.panel == RGB(38,41,46) && ui.input == RGB(56,60,67));
	assert(ui.text == RGB(235,239,245) && ui.muted == RGB(162,174,189));
	assert(ui.selection == RGB(8,68,109) && ui.match == RGB(87,193,255));
	assert(GetFileAttributesW(settings_files[1].file) == INVALID_FILE_ATTRIBUTES);
	destroy_document(&generated);
	destroy_document(&example);
	puts("Embedded global settings creation and existing file preservation passed");
	keybinding_tests();
	startup_binding_tests();
	scroll_settings();
	function_header_tests();
	quick_swap_tests();
	syntax_colors();
	comment_extensions();
	brace_pair_tests();
	brace_label_tests();
	int origin = text_origin(), columns = visible_columns();
	write_rules(0,L"show_line_numbers: false;");
	assert(!show_line_numbers && extend_comments && text_origin() < origin);
	assert(!line_number_cells(1000) && visible_columns() > columns && paint(400,200));
	write_rules(1,L"show_line_numbers: true;");
	assert(show_line_numbers && text_origin() == origin);
	write_rules(1,L"show_line_numbers: maybe;");
	assert(settings[1].error_line == 1 && show_line_numbers);
	assert(DeleteFileW(settings_files[1].file));
	check_settings();
	assert(!show_line_numbers);
	write_rules(0,L"");
	assert(show_line_numbers && visible_columns() == columns);
	editor_color_tests();
	Document sample;
	assert(init_document(&sample,L"return break return",19));
	write_rules(0, L"indentation_display_size: 2;\n# keywords\r\n\"return|break\": 0xFF0000;\r\n\"^M$\": 0xFF0000;");
	Document mixed;
	assert(init_document(&mixed, L" \t  \tx", 6));
	assert(tab_width == 2 && column_of(&mixed, 5) == 7);
	write_rules(1, L"indentation_display_size: 1;");
	assert(tab_width == 1 && column_of(&mixed, 5) == 5);
	write_rules(1, L"indentation_display_size:  4;");
	assert(tab_width == 4 && column_of(&mixed, 5) == 11);
	assert(position_at(&mixed, 0, 2) == 1 && position_at(&mixed, 0, 3) == 2);
	write_rules(1, L"indentation_display_size: 0;");
	assert(settings[1].error_line == 1 && tab_width == 4);
	assert(!wcscmp(mixed.text, L" \t  \tx") && mixed.revision == mixed.saved);
	destroy_document(&mixed);
	assert(settings[0].count == 2);
	const UINT *colors = highlight_line(&sample, 0, 0, 19,NULL);
	assert(colors[0] == RGB(255,0,0) && colors[6] == default_ink &&
		colors[7] == RGB(255,0,0) && colors[18] == RGB(255,0,0));
	write_rules(1, L"\"break\": null;");
	assert(tab_width == 2);
	colors = highlight_line(&sample, 0, 0, 19,NULL);
	assert(colors[7] == default_ink && colors[13] == RGB(255,0,0));
	write_rules(1, L"\"\\bbreak\\b\": 0x12ab34;\n\"ak\": null;");
	colors = highlight_line(&sample, 0, 8, 4,NULL);
	assert(colors[0] == RGB(18,171,52) && colors[2] == default_ink);
	write_rules(1, L"\"return\": null;\n\"[\": 0xFFFFFF;");
	assert(settings[1].error_line == 2);
	colors = highlight_line(&sample, 0, 0, 19,NULL);
	assert(colors[0] == RGB(255,0,0) && colors[7] == RGB(18,171,52));
	write_rules(1, L"\"break\": 0x12;");
	assert(settings[1].error_line == 1);
	write_rules(1, L"indentation_display_size: 8;\n\"(?=r)\": 0x000000;\n\"break\": 0x0000FF;");
	assert(tab_width == 8);
	assert(!settings[1].error_line);
	colors = highlight_line(&sample, 0, 0, 19,NULL);
	assert(colors[0] == RGB(255,0,0) && colors[7] == RGB(0,0,255));
	assert(DeleteFileW(settings_files[1].file));
	check_settings();
	assert(!settings[1].count && highlight_line(&sample, 0, 0, 19,NULL)[7] == RGB(255,0,0));
	destroy_document(&sample);
	assert(tab_width == 2);
	puts("Tab width, mixed indentation and settings inheritance passed");
	puts("Regex colors, overrides and hot reload passed");
}

static void snippet_tests(void)
{
	const wchar_t *settings_text =
		L"\"snippet_fori\": \"\"\"\r\n"
		L"for(int $1 = 0; $1 < $2; $1 += 1) {\r\n"
		L"\t$0\r\n}\r\n\"\"\"\r\n"
		L"\"snippet_print\": \"\"\"\nputs(\"$1\");\n\"\"\";";
	write_rules(0, settings_text);
	assert(!settings[0].error_line && settings[0].snippet_count == 2);
	write_rules(1, L"\"snippet_print\": \"\"\"\nlocal($1);\n\"\"\"");
	command(cmd_all);
	edit(L"\told", 4, 0);
	doc.anchor = 1;
	press_palette(TRUE);
	type_query(L"insert snip\r");
	assert(palette == snippet_palette && results == 2);
	check_list_navigation();
	type_query(L"pri");
	assert(results == 1 && !wcscmp(choices[matches[0].index]->body,L"local($1);"));
	write_rules(1, L"\"snippet_print\": \"\"\"\nbroken");
	assert(settings[1].error_line && results == 1);
	assert(DeleteFileW(settings_files[1].file));
	check_settings();
	assert(results == 1 && !wcscmp(choices[matches[0].index]->body,L"puts(\"$1\");"));
	SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0);
	assert(!wcscmp(doc.text,L"\told") && doc.anchor == 1 && doc.cursor == 4);
	doc.crlf = FALSE;
	press_ctrl('L', FALSE);
	assert(palette == snippet_palette && !query.length);
	type_query(L"fori\r");
	assert(!palette && snippet.count == 5 && doc.cursor == 9);
	press_ctrl('I',FALSE);
	assert(snippet.count == 5 && doc.cursor == 9);
	assert(!wcscmp(doc.text,L"\tfor(int  = 0;  < ;  += 1) {\n\t\t\n\t}"));
	command(cmd_undo);
	assert(!snippet.count && !wcscmp(doc.text,L"\told") && doc.anchor == 1 && doc.cursor == 4);
	command(cmd_snippet);
	type_query(L"fori\ridx");
	assert(paint(400,200));
	press_ctrl(VK_BACK, FALSE);
	type_query(L"i");
	press_key(VK_TAB, FALSE, FALSE);
	type_query(L"count");
	press_key(VK_TAB, FALSE, TRUE);
	assert(doc.cursor-doc.anchor == 1 && doc.text[doc.anchor] == 'i');
	edit(L"index", 5, 0);
	assert(!wcscmp(doc.text,L"\tfor(int index = 0; index < count; index += 1) {\n\t\t\n\t}"));
	press_key(VK_TAB, FALSE, FALSE);
	assert(doc.cursor-doc.anchor == 5 && !wcsncmp(doc.text+doc.anchor,L"count",5));
	press_key(VK_TAB, FALSE, FALSE);
	assert(!snippet.count && doc.cursor == doc.lines[1]+2);
	command(cmd_undo);
	assert(!wcscmp(doc.text,L"\tfor(int i = 0; i < count; i += 1) {\n\t\t\n\t}"));
	command(cmd_redo);
	assert(!wcscmp(doc.text,L"\tfor(int index = 0; index < count; index += 1) {\n\t\t\n\t}"));
	command(cmd_all);
	doc.crlf = TRUE;
	insert_snippet(L"$3 $1 $3\n$$");
	type_query(L"one\tthree\t");
	assert(!snippet.count && !wcscmp(doc.text,L"three one three\r\n$") && doc.cursor == doc.length);
	command(cmd_all);
	insert_snippet(L"$1:$1");
	type_query(L"x");
	SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0);
	type_query(L"y");
	assert(!snippet.count && !wcscmp(doc.text,L"xy:x"));
	assert(DeleteFileW(settings_files[0].file));
	check_settings();
	puts("Snippet settings, palette, linked fields and tab stops passed");
}

static void settings_commands(void)
{
	doc.saved = doc.revision;
	assert(GetCurrentDirectoryW(MAX_PATH, root));
	write_rules(0, L"# global");
	press_palette(TRUE);
	type_query(L"open global settings\r");
	assert(!palette && !wcscmp(doc.text,L"# global"));
	type_query(L"x");
	wchar_t original[MAX_PATH];
	wcscpy_s(original, MAX_PATH, path);
	expected_message = L"Local settings not found.";
	press_palette(TRUE);
	type_query(L"open local settings\r");
	assert(!palette && !expected_message && !wcscmp(path, original));
	assert(!wcscmp(doc.text,L"x# global") && doc.saved != doc.revision);
	assert(GetFileAttributesW(settings_files[1].file) == INVALID_FILE_ATTRIBUTES);
	command(cmd_undo);
	write_rules(1, L"# local\nadd_blacklist_file: \"*+\\.funcs\";");
	assert(settings[1].error_line == 2 && !settings_errors());
	command(cmd_local_settings);
	assert(settings_errors() == &settings[1] && paint(400,200));
	command(cmd_all);
	const wchar_t duplicate[] = L"save: \"Ctrl+J\";\n# comment\nfind: \"CTRL+j\";";
	edit(duplicate,_countof(duplicate)-1,0);
	press_ctrl('S',FALSE);
	check_settings();
	assert(settings_errors() == &settings[1] && paint(800,200));
	assert(settings[1].conflicts[0] == 3 && !settings[1].conflicts[1] && settings[1].conflicts[2] == 1);
	wchar_t caption[MAX_PATH+128];
	assert(GetWindowTextW(window,caption,_countof(caption)) && wcsstr(caption,L"shortcut conflict on lines 1 and 3"));
	command(cmd_all);
	edit(L"# local",7,0);
	press_ctrl('S',FALSE);
	check_settings();
	assert(!settings[1].error_line && !settings_errors() && !settings[1].conflicts);
	assert(!wcscmp(doc.text,L"# local"));
	assert(DeleteFileW(settings_files[0].file));
	expected_message = L"Global settings not found.";
	command(cmd_global_settings);
	assert(!expected_message && !wcscmp(doc.text,L"# local"));
	assert(GetFileAttributesW(settings_files[0].file) == INVALID_FILE_ATTRIBUTES);
	assert(DeleteFileW(settings_files[1].file));
	check_settings();
	puts("Global and local settings commands passed");
}

static void save_shortcut_tests(void)
{
	wchar_t name[MAX_PATH];
	assert(GetTempFileNameW(L"build",L"eol",0,name));
	const wchar_t clip[] = L"x\ny\r\nz";
	assert(!test_clipboard);
	test_clipboard = GlobalAlloc(GMEM_MOVEABLE,sizeof(clip));
	assert(test_clipboard);
	memcpy(GlobalLock(test_clipboard),clip,sizeof(clip));
	GlobalUnlock(test_clipboard);
	static const struct { const char *before, *after; } cases[] = {
		{"A\nB\r\nC","A\nx\ny\nz\nB\r\nC"},
		{"\xef\xbb\xbf" "A\r\nB\nC","\xef\xbb\xbf" "A\r\nx\r\ny\r\nz\r\nB\nC"},
		{"A\n\x80\r\n\xe9\n","A\nx\ny\nz\n\x80\r\n\xe9\n"},
		{"A","A\r\nx\r\ny\r\nz"}
	};
	for (int i = 0; i < (int)_countof(cases); ++i) {
		const char *before = cases[i].before, *after = cases[i].after;
		write_fixture(name,before,strlen(before));
		change_document(open_existing,name);
		press_ctrl('S',FALSE);
		expect_bytes(name,before,strlen(before));
		press_key(VK_END,FALSE,FALSE);
		press_key(VK_RETURN,FALSE,FALSE);
		press_ctrl('V',FALSE);
		press_ctrl('S',FALSE);
		assert(doc.saved == doc.revision);
		expect_bytes(name,after,strlen(after));
		press_ctrl('Z',FALSE);
		press_ctrl('Z',FALSE);
		press_ctrl('S',FALSE);
		expect_bytes(name,before,strlen(before));
		press_ctrl('W',FALSE);
	}
	test_clipboard = GlobalFree(test_clipboard);

	const char legacy[] = "\x93\x80\x94\r\ncaf\xe9\n";
	const char utf8[] = "\xe6\xb0\xb4\xe2\x80\x9c\xe2\x82\xac\xe2\x80\x9d\r\ncaf\xc3\xa9\n";
	write_fixture(name,legacy,sizeof(legacy)-1);
	change_document(open_existing,name);
	SendMessageW(window,WM_CHAR,L'\u6c34',0);
	expected_detail = L"Save as UTF-8 instead?";
	message_reply = IDNO;
	press_ctrl('S',FALSE);
	assert(!expected_detail && doc.cp1252 && doc.saved != doc.revision);
	expect_bytes(name,legacy,sizeof(legacy)-1);
	expected_detail = L"Save as UTF-8 instead?";
	message_reply = IDYES;
	press_ctrl('S',FALSE);
	assert(!expected_detail && !doc.cp1252 && doc.saved == doc.revision);
	expect_bytes(name,utf8,sizeof(utf8)-1);
	message_reply = IDOK;
	press_ctrl('W',FALSE);
	change_document(open_existing,name);
	assert(!doc.cp1252 && !doc.bom && doc.crlf && doc.text[0] == L'\u6c34');
	press_ctrl('S',FALSE);
	expect_bytes(name,utf8,sizeof(utf8)-1);
	press_ctrl('W',FALSE);
	assert(DeleteFileW(name));
	puts("Ctrl+S, Enter, paste, undo and explicit Windows-1252 conversion passed");
}

static void trim_tests(void)
{
	wchar_t name[MAX_PATH];
	assert(GetTempFileNameW(L"build",L"trm",0,name));
	const char before[] = "  a b \t\r\n \t\n\tc  ";
	const char after[] = "  a b\r\n\n\tc";
	write_fixture(name,before,sizeof(before)-1);
	change_document(open_existing,name);
	BoolSetting global = settings[0].trim_whitespace_on_save, local = settings[1].trim_whitespace_on_save;
	settings[0].trim_whitespace_on_save = setting_inherit;
	settings[1].trim_whitespace_on_save = setting_inherit;
	doc.anchor = doc.length;
	doc.cursor = 6;
	assert(save_document(FALSE) && doc.saved == doc.revision);
	expect_bytes(name,after,sizeof(after)-1);
	assert(doc.anchor == 10 && doc.cursor == 5 && doc.length == 10);
	Edit *trim = doc.undo;
	assert(trim && save_document(FALSE) && doc.undo == trim);
	document_history(FALSE);
	assert(doc.anchor == 16 && doc.cursor == 6 && doc.saved != doc.revision);
	document_history(TRUE);
	assert(doc.anchor == 10 && doc.cursor == 5 && doc.saved == doc.revision);
	document_history(FALSE);
	settings[1].trim_whitespace_on_save = setting_off;
	assert(save_document(FALSE) && doc.length == 16);
	expect_bytes(name,before,sizeof(before)-1);
	settings[0].trim_whitespace_on_save = setting_off;
	settings[1].trim_whitespace_on_save = setting_on;
	line_cursors();
	assert(save_document(FALSE) && caret_count == 3);
	assert(carets[0].pos == 5 && carets[1].pos == 7 && carets[2].pos == 10);
	document_history(FALSE);
	assert(caret_count == 3 && carets[0].pos == 7 && carets[1].pos == 11 && carets[2].pos == 16);
	document_history(TRUE);
	settings[0].trim_whitespace_on_save = global;
	settings[1].trim_whitespace_on_save = local;
	command(cmd_close);
	assert(DeleteFileW(name));
}

static void external_edits(void)
{
	wchar_t name[MAX_PATH];
	assert(GetTempFileNameW(L"build", L"ext", 0, name));
	Document other;
	assert(init_document(&other, L"abc\none", 7));
	assert(!save_file(&other, name));
	change_document(open_existing, name);
	doc.anchor = 4;
	doc.cursor = 6;
	assert(replace_range(&other, 0, 7, L"a\nthree", 7));
	assert(!save_file(&other, name));
	SendMessageW(window, WM_TIMER, 2, 0);
	assert(!wcscmp(doc.text,L"a\nthree") && doc.anchor == 2 && doc.cursor == 4);
	edit(L"X", 1, 0);
	HANDLE watch = CreateFileW(L"build", GENERIC_READ, FILE_SHARE_READ, NULL,
		OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
	assert(watch != INVALID_HANDLE_VALUE);
	short_write_countdown = 2; // Temporary file succeeds, transactional write is short.
	expected_detail = L"";
	press_ctrl('S',FALSE);
	assert(!short_write_countdown && !expected_detail && doc.saved != doc.revision);
	expect_bytes(name,"a\nthree",7);
	assert(replace_range(&other, 2, 7, L"seven", 5));
	assert(!save_file(&other, name));
	FileVersion saved;
	assert(save_version(&doc,name,&disk_version,&saved) == ERROR_REVISION_MISMATCH);
	expect_bytes(name,"a\nseven",7);
	SendMessageW(window, WM_TIMER, 2, 0);
	assert(!wcscmp(doc.text,L"a\nXree") && doc.saved != doc.revision);
	expected_message = conflict_message;
	message_reply = IDCANCEL;
	assert(!save_document(FALSE) && !expected_message && doc.saved != doc.revision);
	expect_bytes(name,"a\nseven",7);
	assert(!load_file(&other, name) && !wcscmp(other.text,L"a\nseven"));
	expected_message = conflict_message;
	message_reply = IDYES;
	press_ctrl('S', FALSE);
	assert(!expected_message && doc.saved == doc.revision);
	assert(!load_file(&other, name) && !wcscmp(other.text,L"a\nXree"));
	assert(CloseHandle(watch));
	check_document();
	assert(doc.undo && !wcscmp(doc.text, other.text));
	edit(L"Y", 1, 0);
	assert(replace_range(&other, 0, other.length, L"external", 8));
	assert(!save_file(&other, name));
	expected_message = conflict_message;
	message_reply = IDNO;
	assert(save_document(FALSE) && !expected_message);
	assert(!wcscmp(doc.text, L"external") && doc.saved == doc.revision && !doc.undo);
	message_reply = IDOK;
	assert(replace_range(&other, 0, other.length, L"new", 3));
	assert(!save_file(&other, name));
	assert(save_document(FALSE) && !wcscmp(doc.text,L"new"));
	command(cmd_find);
	type_query(L"new");
	assert(finder.matches == 1);
	assert(replace_range(&other, 0, 3, L"new new", 7));
	assert(!save_file(&other, name));
	check_document();
	assert(palette == find_palette && finder.matches == 2);
	close_palette();
	assert(DeleteFileW(name));
	check_document();
	assert(doc.missing && !tab_dirty(active_tab) && !wcscmp(doc.text,L"new new"));
	expected_message = L"The file was deleted on disk. Recreate it?";
	message_reply = IDNO;
	assert(!save_document(FALSE) && !expected_message);
	assert(GetFileAttributesW(name) == INVALID_FILE_ATTRIBUTES);
	assert(doc.missing);
	int index = active_tab;
	command(cmd_new);
	assert(!doc.missing && tab_document(index)->missing && paint(600,300));
	assert(!save_file(&other,name));
	SendMessageW(window,WM_TIMER,2,0);
	assert(!tab_document(index)->missing);
	command(cmd_close);
	edit(L"X",1,0);
	assert(DeleteFileW(name));
	SendMessageW(window,WM_TIMER,2,0);
	assert(doc.missing && tab_dirty(active_tab));
	command(cmd_new);
	assert(!doc.missing && tab_document(index)->missing && tab_dirty(index));
	command(cmd_close);
	expected_message = L"The file was deleted on disk. Recreate it?";
	message_reply = IDYES;
	press_ctrl('S',FALSE);
	assert(!expected_message && !doc.missing && !tab_dirty(active_tab));
	assert(DeleteFileW(name));
	message_reply = IDOK;
	command(cmd_close);
	destroy_document(&other);
	puts("Automatic reload and external edit conflicts passed");
}

static void wait_python(void)
{
	assert(python_job.thread && WaitForSingleObject(python_job.thread,10000) == WAIT_OBJECT_0);
	MSG message;
	assert(PeekMessageW(&message,window,python_finished,python_finished,PM_REMOVE));
	DispatchMessageW(&message);
	assert(!python_job.thread && !expected_detail && !expected_message);
}

static void python_tests(void)
{
	const wchar_t rules[] =
		L"\"snippet_plain\": \"\"\"\nplain\n\"\"\"\n"
		L"\"python_Evaluate\": \"\"\"\r\n# hotkey: Ctrl+Shift+E\r\ninsert(eval(selection),select=True)\r\n\"\"\"\n"
		L"\"python_Info\": \"\"\"\n# hotkey: F8\n"
		L"assert text[selection_start:selection_end] == selection == '2'\n"
		L"assert lines == ['first', '\\U0001f6002', ''] and line_count == 3\n"
		L"assert current_line == lines[1] and line_number == 2 and column == 3\n"
		L"assert cursor == selection_end and file_path.endswith(file_name) and file_name.endswith('.tmp')\n"
		L"print('diagnostic')\ninsert('hi\\nthere')\n\"\"\"\n"
		L"\"python_Launch\": \"\"\"\nimport subprocess,sys\n"
		L"subprocess.run([sys.executable,'-I','-c','print(123)'],check=True)\n\"\"\"\n"
		L"\"python_Error\": \"\"\"\ninsert('lost')\nraise ValueError('test error')\n\"\"\"";
	write_rules(0,rules);
	assert(!settings[0].error_line && settings[0].snippet_count == 5);
	assert(parse_hotkey(L"CTRL+Shift+e") == MAKELONG('E',MOD_CONTROL|MOD_SHIFT));
	assert(!parse_hotkey(L"Ctrl+Ctrl+F4") && !parse_hotkey(L"E") && !parse_hotkey(L"F25"));
	press_ctrl('L',FALSE);
	assert(results == 1 && !wcscmp(item_name(matches[0].index),L"plain"));
	close_palette();
	press_palette(TRUE);
	type_query(L"run python\r");
	assert(palette == python_palette && results == 4 && paint(400,200));
	type_query(L"eval");
	assert(results == 1);
	wchar_t exe[MAX_PATH];
	BOOL launcher;
	BOOL available = python_executable(exe,&launcher);
	wchar_t *saved_path = _wcsdup(_wgetenv(L"PATH"));
	assert(saved_path && !_wputenv_s(L"PATH",L""));
	expected_detail = L"Python 3 was not found";
	type_query(L"\r");
	assert(!expected_detail && !python_job.thread && !palette);
	assert(!_wputenv_s(L"PATH",saved_path));
	free(saved_path);
	if (available) {
		assert(start_python(TRUE));
		DWORD interpreter_id = GetProcessId(interpreter.process);
		assert(interpreter_id);
		wchar_t name[MAX_PATH];
		assert(GetTempFileNameW(L"build",L"pyt",0,name));
		change_document(open_existing,name);
		const wchar_t initial[] = L"first\r\n\U0001F6001+1\r\n";
		edit(initial,_countof(initial)-1,0);
		doc.cursor = doc.lines[1]+2;
		doc.anchor = doc.cursor+3;
		command(cmd_python);
		type_query(L"eval\r");
		wait_python();
		assert(!wcscmp(doc.text,L"first\r\n\U0001F6002\r\n") && doc.cursor == doc.anchor+1);
		command(cmd_undo);
		assert(!wcscmp(doc.text,initial) && doc.anchor == doc.cursor+3);
		press_ctrl('E',TRUE);
		assert(python_job.thread);
		++doc.cursor;
		expected_detail = L"Python edit was skipped";
		wait_python();
		assert(!wcscmp(doc.text,initial));
		command(cmd_redo);
		assert(doc.cursor == doc.anchor+1);
		press_key(VK_F8,FALSE,FALSE);
		assert(python_job.thread);
		wait_python();
		assert(!wcscmp(doc.text,L"first\r\n\U0001F600hi\r\nthere\r\n") && doc.cursor == doc.anchor);
		unsigned long long rev = doc.revision;
		command(cmd_python);
		type_query(L"launch\r");
		wait_python();
		assert(doc.revision == rev);
		expected_detail = L"ValueError: test error";
		command(cmd_python);
		type_query(L"error\r");
		wait_python();
		assert(doc.revision == rev);
		write_rules(1,L"\"python_Info\": \"\"\"\ninsert('local')\n\"\"\"");
		press_key(VK_F8,FALSE,FALSE);
		assert(!python_job.thread);
		expected_detail = L"Run Python from this project";
		message_reply = IDNO;
		command(cmd_python);
		type_query(L"info\r");
		assert(!expected_detail && !python_job.thread && doc.revision == rev);
		message_reply = IDYES;
		expected_detail = L"Run Python from this project";
		command(cmd_python);
		type_query(L"info\r");
		wait_python();
		assert(wcsstr(doc.text,L"therelocal") && doc.anchor == doc.cursor);
		assert(GetProcessId(interpreter.process) == interpreter_id);
		Snippet large = {.body=L"assert 'scratch' not in globals()\nscratch=1\ninsert('Z'*65536,select=True)"};
		for (int i = 0; i < 2; ++i) {
			run_python(&large);
			wait_python();
			assert(doc.cursor-doc.anchor == 65536 && doc.text[doc.cursor-1] == 'Z');
		}
		Snippet stop = {.body=L"import os\nos._exit(1)"};
		expected_detail = L"Python stopped unexpectedly";
		run_python(&stop);
		wait_python();
		assert(!interpreter.process);
		Snippet recover = {.body=L"insert('recovered')"};
		run_python(&recover);
		wait_python();
		assert(wcsstr(doc.text,L"therelocalrecovered"));
		close_python();
		message_reply = IDOK;
		assert(DeleteFileW(settings_files[1].file));
		check_settings();
		doc.saved = doc.revision;
		command(cmd_close);
		assert(DeleteFileW(name));
	}
	assert(DeleteFileW(settings_files[0].file));
	check_settings();
	puts(available ? "Python selection edits, context, hotkeys and program launch passed" :
		"Python unavailable message passed, interpreter tests skipped");
}

static void CALLBACK stop_test_loop(HWND hwnd,UINT message,UINT_PTR id,DWORD time)
{
	(void)message; (void)time;
	KillTimer(hwnd,id);
	PostQuitMessage(0);
}

static void frame_loop_tests(void)
{
	cursor_smoothness = 0.1;
	simulate_visible = TRUE;
	SetFocus(window);
	assert(paint(400,200) && !animating);
	assert(GetFocus() == window && motion_count == 1);
	press_palette(TRUE);
	assert(paint(400,200) && !animating);
	type_query(L"abc");
	assert(paint(400,200) && animating && query.cursor == 3);
	assert(query_motion.x.from == 0 && query_motion.x.target == 3 && query_motion.trail_count == 1);
	cursor_trail_duration = 0;
	type_query(L"d");
	assert(paint(400,200) && animating && !query_motion.trail_count && query_motion.x.target == 4);
	cursor_trail_duration = 0.2;
	show_palette(line_palette);
	assert(paint(400,200) && !animating && !query_motion.trail_count && query_motion.x.target == 0);
	show_palette(action_palette);
	for (int i = palette_layout().cells; i > 0; --i) type_query(L"x");
	assert(paint(400,200) && query_left > 0);
	type_query(L"x");
	assert(paint(400,200) && query_motion.x.target == query.cursor && query_motion.trail_count);
	show_palette(line_palette);
	cursor_smoothness = 0;
	type_query(L"1");
	assert(paint(400,200) && !animating && query_motion.x.from == 1 && query_motion.x.target == 1);
	press_key(VK_ESCAPE,FALSE,FALSE);
	cursor_smoothness = 0.1;
	assert(paint(400,200) && !animating && cursor_motion->pos == doc.cursor);
	// Use a controlled clock to separate the movement from the fade.
	BOOL moving = FALSE;
	move_caret(&doc,0,FALSE);
	paint_moving_carets(1,0,50,30,FALSE,&moving);
	assert(moving && cursor_motion->trail_count == 1);
	paint_moving_carets(1.05,0,50,30,FALSE,&moving);
	assert(cursor_motion->trail_count == 2);
	moving = FALSE;
	paint_moving_carets(1.11,0,50,30,FALSE,&moving);
	assert(moving && cursor_motion->trail_count == 3);
	cursor_trail_duration = 0.5;
	moving = FALSE;
	paint_moving_carets(1.32,0.5,50,30,FALSE,&moving);
	assert(moving && cursor_motion->trail_count);
	moving = FALSE;
	paint_moving_carets(1.62,0.5,50,30,FALSE,&moving);
	assert(!moving && !cursor_motion->trail_count);
	cursor_trail_duration = 0;
	move_caret(&doc,1,FALSE);
	paint_moving_carets(1.65,0,50,30,FALSE,&moving);
	assert(moving && !cursor_motion->trail_count);
	moving = FALSE;
	paint_moving_carets(1.76,0,50,30,FALSE,&moving);
	assert(!moving && !cursor_motion->trail_count);
	cursor_trail_duration = 0.2;
	// Typing at the right edge moves the document and caret by the same amount.
	int columns = visible_columns();
	for (int i = 1; i < columns; ++i) SendMessageW(window,WM_CHAR,'x',0);
	assert(left == 1 && doc.cursor == columns);
	paint_moving_carets(2,0,50,columns,TRUE,&moving);
	SendMessageW(window,WM_CHAR,'y',0);
	assert(left == 2);
	paint_moving_carets(2.01,0,50,columns,FALSE,&moving);
	assert(moving && cursor_motion->trail_count == 1);
	paint_moving_carets(2.06,0,50,columns,FALSE,&moving);
	assert(cursor_motion->trail_count == 2 && fabs(cursor_motion->trail[0].x-columns-0.5) < 0.001);
	command(cmd_all);
	edit(L"M",1,0);
	paint_moving_carets(3,0,50,columns,TRUE,&moving);
	flush_batch();
	assert(PostMessageW(window,WM_KEYDOWN,VK_LEFT,0));
	assert(SetTimer(window,6,350,stop_test_loop));
	assert(!editor_loop());
	assert(!doc.cursor && synced_submissions >= 2 && !animating && !needs_redraw);
	int before = submissions;
	assert(SetTimer(window,6,50,stop_test_loop));
	assert(!editor_loop() && submissions == before);
	SetFocus(NULL);
	simulate_visible = FALSE;
	cursor_smoothness = 0;
	press_key(VK_RIGHT,FALSE,FALSE);
	assert(doc.cursor == 1);
	puts("Cursor trail, frame-driven animation and idle wait passed");
}

static LRESULT CALLBACK test_window_proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
	assert(msg != WM_ENTERMENULOOP);
	return process(hwnd,msg,w,l);
}

static void system_menu_tests(void)
{
	press_palette(TRUE);
	press_modified(VK_MENU,FALSE,FALSE,TRUE);
	SendMessageW(window,WM_SYSKEYUP,VK_MENU,0);
	press_key(VK_DOWN,FALSE,FALSE);
	assert(palette == action_palette && selected == 1);
	press_key(VK_ESCAPE,FALSE,FALSE);
	SendMessageW(window,WM_SYSCHAR,VK_SPACE,1L<<29);
	SendMessageW(window,WM_SYSCOMMAND,SC_KEYMENU,VK_SPACE);
	SendMessageW(window,WM_SYSCOMMAND,SC_MOUSEMENU|HTSYSMENU,0);
	SendMessageW(window,WM_NCLBUTTONDOWN,HTSYSMENU,0);
	SendMessageW(window,WM_CONTEXTMENU,(WPARAM)window,0);
	puts("System menu suppression and Alt release passed");
}

static void font_size_tests(void)
{
	wchar_t original[MAX_PATH+96], caption[MAX_PATH+96];
	assert(GetWindowTextW(window,original,_countof(original)));
	RECT client;
	assert(GetClientRect(window,&client));
	int cw = gpu.cw, ch = gpu.ch;
	assert(gpu.font_size == default_font_size);
	command(cmd_all);
	int cursor = doc.cursor, anchor = doc.anchor;
	Edit *undo = doc.undo;
	press_ctrl(VK_ADD,FALSE);
	assert(gpu.font_size == default_font_size+1 && gpu.ch >= ch);
	assert(GetWindowTextW(window,caption,_countof(caption)) && wcsstr(caption,L"tkeditor [14 pt]"));
	assert(!gpu.keys[0] && paint(client.right,client.bottom) && gpu.keys[0]);
	press_palette(TRUE);
	type_query(L"font size");
	int index = selected;
	press_ctrl(VK_ADD,FALSE);
	assert(gpu.font_size == default_font_size+2 && gpu.ch > ch);
	assert(palette == action_palette && selected == index && !wcscmp(query.text,L"font size"));
	assert(palette_layout().row == gpu.ch+8 && paint(client.right,client.bottom));
	assert(rows == max(1,(client.bottom-tab_height()-2*pad)/gpu.ch));
	press_key(VK_ESCAPE,FALSE,FALSE);
	press_ctrl(VK_SUBTRACT,FALSE);
	press_ctrl(VK_SUBTRACT,FALSE);
	assert(gpu.font_size == default_font_size && gpu.cw == cw && gpu.ch == ch);
	assert(GetWindowTextW(window,caption,_countof(caption)) && !wcscmp(original,caption));
	assert(doc.cursor == cursor && doc.anchor == anchor && doc.undo == undo);
	assert(set_font_size(window,min_font_size));
	press_ctrl(VK_SUBTRACT,FALSE);
	assert(gpu.font_size == min_font_size);
	assert(set_font_size(window,max_font_size));
	press_ctrl(VK_ADD,FALSE);
	assert(gpu.font_size == max_font_size);
	assert(set_font_size(window,default_font_size));
	move_caret(&doc,cursor,FALSE);
	puts("Font resizing, glyph cache, palette layout and size limits passed");
}

static void wait_diff(void)
{
	assert(diff_job.thread && WaitForSingleObject(diff_job.thread,10000) == WAIT_OBJECT_0);
	MSG message;
	assert(PeekMessageW(&message,window,diff_finished,diff_finished,PM_REMOVE));
	DispatchMessageW(&message);
}

static void git_diff_tests(void)
{
	assert(!diff_mode && !diff.count);
	command(cmd_new);
	command(cmd_git_diff);
	press_ctrl('2',FALSE);
	assert(!diff_mode && active_document() == &doc);
	int columns = visible_columns();
	wchar_t source[64];
	wmemset(source,'\n',_countof(source));
	wmemcpy(source+49,L"xyz",3);
	edit(source,_countof(source),0);
	press_ctrl(VK_HOME,FALSE);
	SendMessageW(window,WM_SIZE,0,MAKELPARAM(600,tab_height()+2*pad+4*gpu.ch));
	Document *d = &diff.buffer;
	d->text = _wcsdup(L"--- a/test\n+++ b/test\n@@ -1,2 +1,2 @@\n"
		L"-int n = 1;\r\n-old \U0001F600\n+int n = 2;\r\n+old \U0001F601\n"
		L"@@ -4,0 +5 @@\n+++ new\n@@ -8,2 +8,0 @@\n-red\n-\n"
		L"@@ -50 +50 @@\n-abc\n+xyz\n\\ No newline at end of file\n");
	assert(d->text && parse_diff(&diff) && diff.count == 9 && d->count == diff.count);
	DiffLine *lines = diff.lines;
	assert(lines[0].begin == 8 && lines[0].end == 9 && lines[1].begin == 4);
	assert(!wcscmp(d->text,L"int n = 1;\nold \U0001F600\nint n = 2;\nold \U0001F601\n++ new\nred\n\nabc\nxyz"));
	assert(lines[4].row == 4 && lines[4].number == 5 && lines[5].number == -8);
	assert(lines[5].row == 8 && lines[6].row == 8 && lines[6].number == -9);
	assert(lines[7].row == 49 && lines[8].row == 49 && rows == 4 && paint(600,200));
	assert(!diff_separator(0) && !diff_separator(4) && !diff_separator(5));
	assert(diff_separator(7) && !diff_separator(8));
	int y = tab_height()+pad+gpu.ch/2;
	POINT mouse = {diff_origin(client_width),y};
	assert(ClientToScreen(window,&mouse));
	SendMessageW(window,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),MAKELPARAM(mouse.x,mouse.y));
	assert(paint(600,200) && diff_top == 3 && !diff_active);
	SendMessageW(window,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),MAKELPARAM(mouse.x,mouse.y));
	assert(!diff_top);
	SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(diff_origin(client_width),y));
	SendMessageW(window,WM_LBUTTONUP,0,0);
	assert(active_document() == d && !d->cursor && top == -rows/2);
	int narrow = 2*(diff_origin(client_width)-client_width/2+pad+5*gpu.cw);
	SendMessageW(window,WM_SIZE,0,MAKELPARAM(narrow,tab_height()+2*pad+4*gpu.ch));
	press_key(VK_END,FALSE,FALSE);
	assert(diff_left == 6 && left == diff_left && paint(narrow,200));
	press_key(VK_HOME,FALSE,FALSE);
	assert(!diff_left && !left);
	SendMessageW(window,WM_SIZE,0,MAKELPARAM(600,tab_height()+2*pad+4*gpu.ch));
	press_key(VK_DOWN,FALSE,FALSE);
	assert(d->cursor == d->lines[1] && top == 1-rows/2);
	assert(doc.cursor == doc.lines[1] && doc.anchor == doc.cursor);
	press_key(VK_NEXT,FALSE,FALSE);
	assert(d->cursor == d->lines[5] && top == 8-rows/2);
	assert(doc.cursor == doc.lines[8]);
	press_key(VK_PRIOR,FALSE,FALSE);
	press_ctrl(VK_DOWN,FALSE);
	assert(d->cursor == d->lines[4] && top == 4-rows/2);
	press_ctrl(VK_UP,FALSE);
	assert(!d->cursor);
	press_key(VK_END,FALSE,TRUE);
	command(cmd_copy);
	assert(!wcscmp(GlobalLock(test_clipboard),L"int n = 1;"));
	GlobalUnlock(test_clipboard);
	SendMessageW(window,WM_CHAR,'x',0);
	press_key(VK_DELETE,FALSE,FALSE);
	press_key(VK_BACK,FALSE,FALSE);
	command(cmd_cut); command(cmd_paste); command(cmd_undo); command(cmd_delete_line);
	command(cmd_toggle_comment); command(cmd_duplicate_down); command(cmd_find_replace);
	assert(!palette && d->cursor == 10 && !d->anchor && !d->revision && !d->undo);
	assert(!doc.cursor && doc.length == _countof(source));
	command(cmd_find);
	type_query(L"int n");
	assert(finder.matches == 2);
	type_query(L"\r");
	assert(match_selected() && d->cursor == 5);
	command(cmd_find_next);
	assert(d->anchor == d->lines[2] && !doc.cursor && match_selected());
	command(cmd_find_previous);
	assert(!d->anchor && d->cursor == 5);
	command(cmd_line);
	type_query(L"50\r");
	assert(d->cursor == d->lines[8] && top == 49-rows/2 && paint(600,200));
	assert(diff_top == 7 && doc.cursor == doc.lines[49]);
	int height = tab_height()+2*pad+6*gpu.ch;
	SendMessageW(window,WM_SIZE,0,MAKELPARAM(600,height));
	assert(paint(600,height) && diff_top == 6 && diff_row_at(gpu.ch) == 6);
	assert(diff_row_at(4*gpu.ch-1) == 7 && diff_row_at(4*gpu.ch) == 7 && diff_row_at(5*gpu.ch) == 8);
	press_key(VK_UP,FALSE,FALSE);
	press_key(VK_UP,FALSE,TRUE);
	assert(d->anchor == d->lines[7] && d->cursor == d->lines[6] && top == 8-rows/2);
	command(cmd_copy);
	assert(!wcscmp(GlobalLock(test_clipboard),L"\r\n"));
	GlobalUnlock(test_clipboard);
	press_key(VK_DOWN,FALSE,FALSE);
	assert(d->cursor == d->lines[7] && top == 49-rows/2);
	SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(text_origin(),y+3*gpu.ch));
	SendMessageW(window,WM_LBUTTONUP,0,0);
	assert(active_document() == &doc && doc.cursor == doc.lines[49]);
	SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(diff_origin(client_width)+gpu.cw,y+5*gpu.ch));
	SendMessageW(window,WM_LBUTTONUP,0,0);
	assert(diff_active && doc.cursor == doc.lines[49]+1 && doc.anchor == doc.cursor);
	press_ctrl('1',FALSE);
	assert(active_document() == &doc && doc.cursor == doc.lines[49]+1);
	press_ctrl('2',FALSE);
	assert(active_document() == d && d->cursor == d->lines[8]+1 && top == 49-rows/2);
	diff_mode = TRUE;
	command(cmd_git_diff);
	assert(!diff_mode && !diff_active && doc.cursor == doc.lines[49]+1);
	press_key(VK_RIGHT,FALSE,FALSE);
	assert(doc.cursor == doc.lines[49]+2 && top == 49-rows/2);
	free_find();
	command(cmd_undo);
	SendMessageW(window,WM_SIZE,0,MAKELPARAM(400,200));
	columns = visible_columns();
	puts("Compact Git rows, line numbers, navigation, focus, read-only selection and Find passed");

	// Give Git a disposable working tree with this checkout's existing HEAD.
	wchar_t exe[MAX_PATH], dir[MAX_PATH], marker[MAX_PATH], file[MAX_PATH];
	if (GetFileAttributesW(L".git\\HEAD") != INVALID_FILE_ATTRIBUTES && git_executable(exe)) {
		assert(GetTempFileNameW(L"build",L"git",0,dir));
		assert(DeleteFileW(dir) && CreateDirectoryW(dir,NULL));
		swprintf_s(marker,MAX_PATH,L"%s\\.git",dir);
		swprintf_s(file,MAX_PATH,L"%s\\README.md",dir);
		const char link[] = "gitdir: ../../.git\n";
		write_fixture(marker,link,sizeof(link)-1);
		write_fixture(file,"changed\n",8);
		change_document(open_existing,file);
		command(cmd_git_diff);
		assert(diff_mode && diff_job.thread);
		command(cmd_new);
		wait_diff();
		assert(diff_mode && !diff.count && !diff_job.thread);
		command(cmd_close);
		wait_diff();
		assert(diff.count && diff.lines[diff.count-1].number == 1);
		assert(!wcscmp(d->text+d->lines[d->count-1],L"changed"));
		edit(L"more ",5,0);
		command(cmd_save);
		assert(diff.count);
		wait_diff();
		assert(diff.count && !wcscmp(d->text+d->lines[d->count-1],L"more changed"));
		focus_diff(TRUE);
		press_ctrl(VK_END,FALSE);
		command(cmd_find);
		type_query(L"more changed");
		refresh_diff();
		wait_diff();
		assert(diff_active && d->cursor == d->length && finder.matches == 1);
		type_query(L"\r");
		assert(match_selected() && d->anchor == d->lines[d->count-1]);
		wchar_t clean[MAX_PATH];
		assert(GetTempFileNameW(dir,L"new",0,clean));
		change_document(open_existing,clean);
		wait_diff();
		assert(diff_mode && !diff_active && !diff.count && visible_columns() == columns);
		command(cmd_close);
		assert(DeleteFileW(clean));
		wait_diff();
		assert(diff.count);
		command(cmd_git_diff);
		assert(!diff_mode && !diff.count);
		command(cmd_close);
		assert(DeleteFileW(file) && DeleteFileW(marker) && RemoveDirectoryW(dir));
		puts("Git HEAD comparison, stale replies, tab switches and save refresh passed");
	}
	if (tab_count > 1 && !*path) command(cmd_close);
}

static void rendering(void)
{
	assert(init_document(&doc, NULL, 0));
	WNDCLASSW cls = {.lpfnWndProc = test_window_proc, .hInstance = GetModuleHandleW(NULL),
		.lpszClassName = L"tkeditorTest"};
	assert(RegisterClassW(&cls));
	window = CreateWindowW(cls.lpszClassName, L"Test", WS_OVERLAPPEDWINDOW,
		0, 0, 500, 300, NULL, NULL, cls.hInstance, NULL);
	assert(window && init_renderer(window));
	title();
	wchar_t caption[MAX_PATH+64], expected[MAX_PATH+64], cwd[MAX_PATH];
	assert(GetCurrentDirectoryW(MAX_PATH,cwd));
	swprintf_s(expected,_countof(expected),L"Untitled \u2014 tkeditor \u2014 %s",cwd);
	assert(GetWindowTextW(window,caption,_countof(caption)));
	assert(!wcscmp(caption,expected));
	SendMessageW(window, WM_SIZE, 0, MAKELPARAM(400,200));
	system_menu_tests();
	SendMessageW(window, WM_CHAR, 'M', 0);
	SendMessageW(window, WM_CHAR, '\r', 0);
	assert(!wcscmp(doc.text, L"M\r\n"));
	SendMessageW(window, WM_KEYDOWN, VK_BACK, 0);
	assert(!wcscmp(doc.text, L"M"));
	color_settings();
	press_ctrl('X',TRUE);
	paint(400, 200);
	assert(gpu.target);
	// Render the same glyph on both backgrounds in one batch.
	int sample_y = tab_height()+pad;
	Document glyph;
	assert(init_document(&glyph,L"g",1));
	UINT old_bg = background_color, old_fg = foreground_color;
	for (int light = 0; light <= 1; ++light) {
		int x = 200+light*gpu.cw;
		background_color = light ? 0xffffff : 0;
		foreground_color = light ? 0 : 0xffffff;
		draw_quad(x,sample_y,gpu.cw,gpu.ch,background_color,0);
		paint_line(&glyph,0,x,sample_y,0,1,0,0,no_braces,NULL);
	}
	background_color = old_bg;
	foreground_color = old_fg;
	destroy_document(&glyph);
	draw_smooth_rect(300.25,120.5,2,gpu.ch,RGB(255,255,255),255);
	// With 100 columns scrolled away, columns 100..106 must draw in cells 0..6.
	CaretMotion trail = {.trail_count = 1, .trail = {{106,3,0.84}}};
	paint_cursor_trail(&trail,(TrailPoint){100,3,1},1,tab_height()+pad-gpu.ch,240,100,30);
	// A page-sized jump with no intermediate samples and the view scrolled by 10 rows.
	trail.trail[0] = (TrailPoint){0,8,0.9};
	paint_cursor_trail(&trail,(TrailPoint){0,22,1},1,tab_height()+pad-10*gpu.ch,360,0,30);
	// Check the full height of the trail tip in both vertical directions.
	for (int direction = -1; direction <= 1; direction += 2) {
		trail.trail[0] = (TrailPoint){0,2+direction,0.9};
		paint_cursor_trail(&trail,(TrailPoint){0,2,1},1,tab_height()+pad,330+direction*10,0,30);
	}
	// A 3:4 diagonal split at (125.5,145.5), with a five-pixel half width.
	TrailSection a = {85.5,115.5,-3,4,1}, b = {125.5,145.5,-3,4,1}, c = {165.5,175.5,-3,4,1};
	draw_strip(a,b,TRUE,FALSE,1,RGB(255,255,255),1);
	draw_strip(b,c,FALSE,TRUE,1,RGB(255,255,255),1);
	// Double back at a steep angle, as when moving between uneven lines.
	TrailSection turn[12] = {{208,116,0,0,0.6},{300,150,0,0,0.6},{208,184,0,0,0.6}};
	draw_trail(turn,3,_countof(turn));
	// White backing makes both stair-stepping and opaque shadows visible.
	draw_quad(8,128,80,68,0xffffff,0);
	draw_rounded_rect(24,148,48,32,12,0x64000000u,10);
	rounded_box(24,144,48,32,12,0);
	flush_batch();
	ID3D11Resource *back;
	ID3D11RenderTargetView_GetResource(gpu.target, &back);
	D3D11_TEXTURE2D_DESC desc;
	ID3D11Texture2D_GetDesc((ID3D11Texture2D*)back, &desc);
	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = desc.MiscFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	ID3D11Texture2D *copy;
	assert(SUCCEEDED(ID3D11Device_CreateTexture2D(gpu.device, &desc, NULL, &copy)));
	ID3D11DeviceContext_CopyResource(gpu.ctx, (ID3D11Resource*)copy, back);
	D3D11_MAPPED_SUBRESOURCE map;
	assert(SUCCEEDED(ID3D11DeviceContext_Map(gpu.ctx, (ID3D11Resource*)copy, 0, D3D11_MAP_READ, 0, &map)));
	int origin = text_origin();
	// Compare the composited pixels to GDI drawing directly onto each background.
	for (int light = 0; light <= 1; ++light) {
		RECT bounds = {0,0,gpu.cw,gpu.ch};
		SetTextColor(gpu.atlas.dc,light ? 0 : 0xffffff);
		SetBkColor(gpu.atlas.dc,light ? 0xffffff : 0);
		assert(ExtTextOutW(gpu.atlas.dc,0,1,ETO_OPAQUE,&bounds,L"g",1,NULL));
		GdiFlush();
		for (int y = 0; y < gpu.ch; ++y) {
			BYTE *line = (BYTE*)map.pData+(sample_y+y)*map.RowPitch+(200+light*gpu.cw)*4;
			for (int x = 0; x < gpu.cw; ++x)
				assert(line[x*4] == ((BYTE*)gpu.atlas.pixels)[(y*gpu.cw+x)*4]);
		}
	}
	BYTE *stripe = (BYTE*)map.pData+3*map.RowPitch+4;
	BYTE *fill = (BYTE*)map.pData+7*map.RowPitch+4;
	assert(stripe[0] == 232 && stripe[1] == 216 && stripe[2] == 118);
	assert(fill[0] == 133 && fill[1] == 88 && fill[2] == 31);
	BYTE *ribbon = (BYTE*)map.pData+(tab_height()+pad+gpu.ch/2)*map.RowPitch+10*4;
	assert(ribbon[2] == 255 && ribbon[1] == 191 && ribbon[0] == 73);
	press_ctrl('X',TRUE);
	assert(!doc.bookmarks.count);
	BYTE *diagonal = (BYTE*)map.pData+145*map.RowPitch+125*4;
	BYTE *corner_row = (BYTE*)map.pData+144*map.RowPitch+24*4;
	assert(corner_row[8*4] > 50 && corner_row[8*4] < 180);
	assert(corner_row[7*4] > corner_row[8*4] && corner_row[8*4] > corner_row[9*4]);
	assert(corner_row[12*4] == 0);
	BYTE *shadow = (BYTE*)map.pData+176*map.RowPitch+48*4;
	assert(shadow[0] > 150 && shadow[0] < shadow[4*map.RowPitch]);
	assert(shadow[4*map.RowPitch] < shadow[10*map.RowPitch] && shadow[14*map.RowPitch] == 255);
	assert(diagonal[0] == 255 && diagonal[-4] == 255 && diagonal[4] == 255);
	BYTE *side = diagonal+4*map.RowPitch-3*4;
	assert(side[0] > 110 && side[0] < 170);
	assert(side[-4] < side[0] && side[4] > side[0]);
	BYTE *cap = (BYTE*)map.pData+115*map.RowPitch+85*4;
	assert(cap[0] > 110 && cap[0] < 170 && cap[-4] < cap[0] && cap[4] > cap[0]);
	for (int y = 146; y <= 153; ++y) {
		BYTE *line = (BYTE*)map.pData+y*map.RowPitch;
		assert(line[277*4] > 120 && line[277*4] < 190);
		assert(line[300*4] < 50);
	}
	BYTE *trace = (BYTE*)map.pData+(tab_height()+pad+2*gpu.ch+gpu.ch/2)*map.RowPitch+240*4;
	assert(trace[4*gpu.cw] > trace[16*gpu.cw] && trace[16*gpu.cw] > trace[0]);
	for (int x = 1; x <= 6*gpu.cw; ++x) assert(trace[x*4] > trace[0]);
	for (int y = 0; y < gpu.ch; ++y) {
		BYTE *line = (BYTE*)map.pData+(tab_height()+pad+2*gpu.ch+y)*map.RowPitch;
		assert(line[320*4] > 150 && line[340*4] > 150);
	}
	for (int y = tab_height()+pad; y < 200; ++y) {
		BYTE *line = (BYTE*)map.pData+y*map.RowPitch;
		assert(line[360*4] > 100 && line[362*4] > 100);
	}
	BYTE *edge = (BYTE*)map.pData+121*map.RowPitch+300*4;
	assert(edge[4] == 255 && edge[0] < edge[4] && edge[0] > edge[8] && edge[8] > edge[12]);
	assert(edge[3] == 255 && edge[7] == 255 && edge[11] == 255);
	assert(edge[4-(int)map.RowPitch] > edge[8] && edge[4-(int)map.RowPitch] < edge[0]);
	int cells[] = {origin-2*pad-gpu.cw, origin}; // line 1 and the typed M
	for (int i = 0; i < 2; ++i) {
		int bright = 0;
		for (int y = tab_height()+pad; y < tab_height()+pad+gpu.ch; ++y)
			for (int x = cells[i]; x < cells[i]+gpu.cw; ++x) {
				BYTE *pixel = (BYTE*)map.pData+y*map.RowPitch+x*4;
				bright += i == 0 ? pixel[0] > 128 : pixel[2] > 128 && pixel[1] < 64 && pixel[0] < 64;
			}
		assert(bright > 0);
	}
	ID3D11DeviceContext_Unmap(gpu.ctx, (ID3D11Resource*)copy, 0);
	// With the document unchanged, only the caret rectangle may blink.
	SetFocus(window);
	assert(GetFocus() == window);
	BYTE *baseline = malloc(desc.Width*desc.Height*4);
	assert(baseline);
	int caret_x = origin+gpu.cw;
	write_rules(1,L"background_color: 0x123456;\ncursor_color: 0xABCDEF;\nforeground_color: 0x00FF00;\n\"^M$\": null;");
	for (int frame = 0; frame < 32; ++frame) {
		SendMessageW(window, WM_TIMER, 1, 0);
		assert(paint(desc.Width, desc.Height));
		ID3D11DeviceContext_CopyResource(gpu.ctx, (ID3D11Resource*)copy, back);
		assert(SUCCEEDED(ID3D11DeviceContext_Map(gpu.ctx, (ID3D11Resource*)copy, 0, D3D11_MAP_READ, 0, &map)));
		int changed = 0;
		if (!frame) {
			BYTE *corner = (BYTE*)map.pData+(desc.Height-1)*map.RowPitch+(desc.Width-1)*4;
			assert(corner[0] == 0x56 && corner[1] == 0x34 && corner[2] == 0x12);
			BOOL green = FALSE;
			for (int y = tab_height()+pad; y < tab_height()+pad+gpu.ch; ++y)
				for (int x = origin; x < caret_x; ++x)
					if (((BYTE*)map.pData)[y*map.RowPitch+x*4+1] > 128) green = TRUE;
			assert(green);
		}
		if (blink) {
			BYTE *pixel = (BYTE*)map.pData+(tab_height()+pad+gpu.ch/2)*map.RowPitch+caret_x*4;
			assert(pixel[0] == 0xEF && pixel[1] == 0xCD && pixel[2] == 0xAB);
		}
		for (int y = 0; y < (int)desc.Height; ++y) {
			BYTE *line = (BYTE*)map.pData+y*map.RowPitch;
			BYTE *ref = baseline+y*desc.Width*4;
			if (!frame) memcpy(ref, line, desc.Width*4);
			for (int x = 0; x < (int)desc.Width; ++x) {
				assert(line[x*4+3] == 255);
				if (memcmp(line+x*4, ref+x*4, 4)) {
					assert(x >= caret_x && x < caret_x+caret_width && y >= tab_height()+pad && y < tab_height()+pad+gpu.ch);
					++changed;
				}
			}
		}
		assert(changed == (frame%2)*caret_width*gpu.ch);
		ID3D11DeviceContext_Unmap(gpu.ctx, (ID3D11Resource*)copy, 0);
		assert(WaitForSingleObject(gpu.frame_event,2000) == WAIT_OBJECT_0);
		assert(SUCCEEDED(IDXGISwapChain_Present(gpu.swap, 0, 0)));
	}
	free(baseline);
	assert(DeleteFileW(settings_files[1].file));
	check_settings();
	SetFocus(NULL);
	ID3D11Texture2D_Release(copy);
	// Force ResizeBuffers to fail by keeping a reference to the old buffer.
	RECT client;
	GetClientRect(window, &client);
	assert(client.right != gpu.width || client.bottom != gpu.height);
	int before = submissions;
	SendMessageW(window, WM_PAINT, 0, 0);
	assert(needs_redraw && gpu.target && submissions == before);
	render_before_blocking();
	assert(!gpu.target);
	assert(FAILED(gpu.frame_error));
	assert(submissions == before);
	ID3D11Resource_Release(back);
	SendMessageW(window, WM_PAINT, 0, 0);
	assert(frame_ready);
	render_before_blocking();
	assert(gpu.target && submissions == before+1);
	assert(SUCCEEDED(gpu.frame_error));
	// Input alone should request a frame without needing a WM_PAINT.
	for (int i = 0; i < 32; ++i) {
		SendMessageW(window, WM_CHAR, 'a'+i%26, 0);
		assert(needs_redraw);
		render_before_blocking();
		assert(SUCCEEDED(gpu.frame_error));
		press_key(VK_BACK,FALSE,FALSE);
		assert(needs_redraw);
		render_before_blocking();
		assert(SUCCEEDED(gpu.frame_error) && !wcscmp(doc.text,L"M"));
	}
	assert(submissions == before+65 && !synced_submissions);
	puts("Caret frame stability and failed resize recovery passed");
	frame_loop_tests();
	font_size_tests();
	assert(DeleteFileW(settings_files[0].file));
	check_settings();
	assert(!highlight_line(&doc, 0, 0, 1,NULL));
	assert(tab_width == default_tab_width);
	free(line_colors);
	paint(600, 300);
	assert(gpu.width == 600);
	command(cmd_all);
	edit(NULL, 0, 0);
	doc.saved = doc.revision;
	navigation();
	indentation_jumps();
	vertical_jumps();
	command(cmd_all);
	wchar_t lines[99];
	wmemset(lines, '\n', 99);
	edit(lines, 99, 0);
	assert(doc.count == 100 && text_origin() == origin+gpu.cw);
	doc.anchor = doc.lines[95];
	int saved_top = top;
	press_ctrl('G', FALSE);
	assert(palette == line_palette && !query.length);
	Layout empty = palette_layout();
	assert(!empty.context);
	type_query(L"4");
	Layout shown = palette_layout();
	assert(shown.context%2 == 1 && shown.y == empty.y && shown.h > empty.h);
	assert(requested_line() == 4 && paint(400,200));
	type_query(L"2");
	assert(requested_line() == 42 && paint(400,200));
	assert(doc.cursor == doc.length && doc.anchor == doc.lines[95] && top == saved_top);
	type_query(L"0");
	assert(!palette_layout().context && paint(400,200));
	type_query(L"\b");
	assert(palette_layout().context == shown.context && paint(400,200));
	SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0);
	assert(!palette && doc.cursor == doc.length && doc.anchor == doc.lines[95] && top == saved_top);
	press_ctrl('G', FALSE);
	type_query(L"\r0\r\b101\r");
	assert(palette == line_palette && doc.cursor == doc.length);
	type_query(L"\b\b\b42\r");
	assert(!palette && doc.cursor == doc.lines[41] && doc.anchor == doc.cursor);
	assert(top <= 41 && top+rows > 41);
	press_palette(TRUE);
	type_query(L"go to line\r");
	assert(palette == line_palette);
	type_query(L"100\r");
	assert(!palette && doc.cursor == doc.length);
	puts("Go to Line live preview, cancellation and navigation passed");
	command(cmd_undo);
	assert(text_origin() == origin);
	press_ctrl(VK_HOME, FALSE);
	SendMessageW(window, WM_LBUTTONDOWN, 0, MAKELPARAM(origin+gpu.cw,tab_height()+pad));
	assert(doc.cursor == 1 && doc.anchor == 1);
	SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(origin+3*gpu.cw,tab_height()+pad));
	assert(doc.cursor == 3 && doc.anchor == 1);
	SendMessageW(window, WM_LBUTTONUP, 0, 0);
	puts("Line numbers and mouse selection passed");
	auto_indent();
	home_navigation();
	word_navigation();
	word_deletion();
	line_deletion();
	find_tests();
	replace_tests();
	occurrence_cursors();
	line_move_tests();
	selected_line_tests();
	duplicate_lines();
	indentation_tests();
	line_comment_tests();
	vertical_cursor_tests();
	multiple_cursors();
	snippet_tests();
	settings_commands();
	while (tab_count > 1) command(cmd_close);
	command(cmd_close);
	save_shortcut_tests();
	trim_tests();
	external_edits();
	control_characters();
	python_tests();
	git_diff_tests();
	shutdown_renderer();
	DestroyWindow(window);
	free_tabs();
	puts("Window input and Direct3D readback passed");
}

int main(void)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	assert(load_default_keys());
	refresh_bindings();
	editing();
	file_io();
	save_matrix();
	save_boundaries();
	rendering();
	return 0;
}
