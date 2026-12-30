#pragma once

enum { python_finished = WM_APP+2 };

// Keep the protocol on private descriptors so print(), input() and programs
// started by snippets cannot consume requests or write into the edit stream.
static const wchar_t python_bridge[] =
	L"import os,sys,struct,traceback\n"
	L"source=os.fdopen(os.dup(0),'rb')\n"
	L"reply=os.fdopen(os.dup(1),'wb')\n"
	L"os.dup2(2,1)\n"
	L"with open(os.devnull) as null: os.dup2(null.fileno(),0)\n"
	L"cwd=os.getcwd()\n"
	L"def run(header):\n"
	L" size,a,b,pos,row,crlf,length=struct.unpack('<7I',header)\n"
	L" def read(n): return source.read(n*2).decode('utf-16-le','surrogatepass')\n"
	L" code,path=read(size).split(chr(0),1)\n"
	L" before,selection=read(a),read(b-a)\n"
	L" text=before+selection+read(length-b)\n"
	L" start=len(before)\n"
	L" end=start+len(selection)\n"
	L" cursor=start if pos==a else end\n"
	L" lines=text.replace('\\r\\n','\\n').split('\\n')\n"
	L" result=None\n"
	L" def insert(text,select=False):\n"
	L"  nonlocal result\n"
	L"  if result is not None: raise ValueError('Call insert only once per snippet')\n"
	L"  text=str(text).replace('\\r\\n','\\n').replace('\\r','\\n')\n"
	L"  if chr(0) in text: raise ValueError('Cannot insert NUL characters')\n"
	L"  if crlf: text=text.replace('\\n','\\r\\n')\n"
	L"  result=(2 if select else 1,text.encode('utf-16-le'))\n"
	L" scope=dict(__name__='__main__',file_path=path,file_name=os.path.basename(path),text=text,\n"
	L"  lines=lines,line_count=len(lines),current_line=lines[row],line_number=row+1,\n"
	L"  cursor=cursor,column=cursor-text.rfind('\\n',0,cursor),selection=selection,\n"
	L"  selection_start=start,selection_end=end,insert=insert)\n"
	L" os.chdir(cwd)\n"
	L" exec(compile(code,'<tkeditor snippet>','exec'),scope)\n"
	L" return result or (0,b'')\n"
	L"for header in iter(lambda:source.read(struct.calcsize('<7I')),b''):\n"
	L" try:\n"
	L"  kind,data=run(header)\n"
	L" except BaseException:\n"
	L"  kind,data=3,traceback.format_exc()[-4096:].encode('utf-16-le','replace')\n"
	L" reply.write(struct.pack('<II',kind,len(data)//2))\n"
	L" reply.write(data)\n"
	L" reply.flush()\n"
	L" del data";

static struct {
	HANDLE process, input, output;
} interpreter;

static struct {
	HANDLE thread;
	DWORD header[7], kind, length;
	wchar_t *request, *result;
	UINT document;
	unsigned long long revision;
	int anchor, cursor;
} python_job;

static void close_python(void)
{
	if (interpreter.input) CloseHandle(interpreter.input);
	if (interpreter.output) CloseHandle(interpreter.output);
	if (interpreter.process) CloseHandle(interpreter.process);
	memset(&interpreter,0,sizeof(interpreter));
}

static BOOL python_executable(wchar_t *exe, BOOL *launcher)
{
	// Use PATH explicitly. Never implicitly search the open project for an interpreter.
	const wchar_t *path_env = _wgetenv(L"PATH");
	if (!path_env || !*path_env) return FALSE;
	const wchar_t *names[] = {L"python.exe",L"py.exe",L"python3.exe"};
	for (int i = 0; i < (int)_countof(names); ++i) {
		DWORD n = SearchPathW(path_env,names[i],NULL,MAX_PATH,exe,NULL);
		if (!n || n >= MAX_PATH) continue;
		WIN32_FILE_ATTRIBUTE_DATA attr;
		if (!GetFileAttributesExW(exe,GetFileExInfoStandard,&attr) || !attr.nFileSizeLow) continue;
		*launcher = i == 1;
		return TRUE;
	}
	return FALSE;
}

static BOOL start_python(BOOL quiet)
{
	if (interpreter.process) {
		if (WaitForSingleObject(interpreter.process,0) == WAIT_TIMEOUT) return TRUE;
		close_python();
	}
	wchar_t exe[MAX_PATH], cmd[MAX_PATH+_countof(python_bridge)+32];
	BOOL launcher;
	if (!python_executable(exe,&launcher)) {
		if (!quiet) MessageBoxW(window,L"Python 3 was not found. Install Python 3 and add python.exe or py.exe to PATH.",
			L"Run Python Snippet",MB_ICONERROR);
		return FALSE;
	}
	swprintf_s(cmd,_countof(cmd),L"\"%s\" %s-I -X utf8 -c \"%s\"",exe,launcher ? L"-3 " : L"",python_bridge);
	SECURITY_ATTRIBUTES sa = {sizeof(sa),NULL,TRUE};
	PROCESS_INFORMATION pi = {0};
	STARTUPINFOW si = {.cb=sizeof(si),.dwFlags=STARTF_USESTDHANDLES};
	si.hStdError = CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ | FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,NULL);
	BOOL ok = si.hStdError != INVALID_HANDLE_VALUE &&
		CreatePipe(&si.hStdInput,&interpreter.input,&sa,0) &&
		SetHandleInformation(interpreter.input,HANDLE_FLAG_INHERIT,0) &&
		CreatePipe(&interpreter.output,&si.hStdOutput,&sa,0) &&
		SetHandleInformation(interpreter.output,HANDLE_FLAG_INHERIT,0) &&
		CreateProcessW(exe,cmd,NULL,NULL,TRUE,CREATE_NO_WINDOW,NULL,NULL,&si,&pi);
	DWORD error = GetLastError();
	if (si.hStdInput) CloseHandle(si.hStdInput);
	if (si.hStdOutput) CloseHandle(si.hStdOutput);
	if (si.hStdError != INVALID_HANDLE_VALUE) CloseHandle(si.hStdError);
	if (!ok) {
		close_python();
		if (!quiet) report(error);
		return FALSE;
	}
	CloseHandle(pi.hThread);
	interpreter.process = pi.hProcess;
	return TRUE;
}

static BOOL read_python(void *data, DWORD size)
{
	while (size) {
		DWORD n;
		if (!ReadFile(interpreter.output,data,size,&n,NULL) || !n) return FALSE;
		data = (BYTE *)data+n;
		size -= n;
	}
	return TRUE;
}

// All blocking I/O belongs to this thread. The UI owns the job again after
// the completion message and checks the original selection before editing.
static DWORD WINAPI exchange_python(void *unused)
{
	(void)unused;
	DWORD n, response[2], size = (python_job.header[0]+python_job.header[6])*sizeof(wchar_t);
	BOOL ok = WriteFile(interpreter.input,python_job.header,sizeof(python_job.header),&n,NULL) &&
		n == sizeof(python_job.header) && WriteFile(interpreter.input,python_job.request,size,&n,NULL) && n == size;
	free(python_job.request);
	python_job.request = NULL;
	if (ok && read_python(response,sizeof(response)) && response[0] <= 3 && response[1] <= max_units) {
		python_job.kind = response[0];
		python_job.length = response[1];
		python_job.result = malloc((response[1]+1)*sizeof(wchar_t));
		if (python_job.result && read_python(python_job.result,response[1]*sizeof(wchar_t))) {
			python_job.result[response[1]] = 0;
			PostMessageW(window,python_finished,0,0);
			return 0;
		}
	}
	free(python_job.result);
	python_job.result = NULL;
	PostMessageW(window,python_finished,0,0);
	return 0;
}

static void run_python(const Snippet *item)
{
	if (python_job.thread) {
		MessageBoxW(window,L"A Python snippet is still running.",L"tkeditor",MB_ICONINFORMATION);
		return;
	}
	if (!start_python(FALSE)) return;
	int code = (int)wcslen(item->body)+1, filename = (int)wcslen(path);
	wchar_t *request = malloc((code+filename+doc.length)*sizeof(wchar_t));
	if (!request) { report(ERROR_OUTOFMEMORY); return; }
	wmemcpy(request,item->body,code);
	wmemcpy(request+code,path,filename);
	wmemcpy(request+code+filename,doc.text,doc.length);
	DWORD header[] = {code+filename,min(doc.anchor,doc.cursor),max(doc.anchor,doc.cursor),
		doc.cursor,row_of(&doc,doc.cursor),doc.crlf,doc.length};
	memcpy(python_job.header,header,sizeof(header));
	python_job.document = document_id;
	python_job.revision = doc.revision;
	python_job.anchor = doc.anchor;
	python_job.cursor = doc.cursor;
	if (item->local) {
		wchar_t message[2048];
		_snwprintf_s(message,_countof(message),_TRUNCATE,
			L"Run Python from this project's .tkeditor?\nOnly run code you trust.\n\n%s\n\n%s",
			item->name,item->body);
		if (MessageBoxW(window,message,L"Run Python Snippet",MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES) {
			free(request);
			return;
		}
	}
	python_job.request = request;
	python_job.thread = CreateThread(NULL,0,exchange_python,NULL,0,NULL);
	if (!python_job.thread) {
		DWORD error = GetLastError();
		free(request);
		report(error);
	}
}

static void finish_python(void)
{
	if (!python_job.thread) return;
	WaitForSingleObject(python_job.thread,INFINITE);
	CloseHandle(python_job.thread);
	python_job.thread = NULL;
	wchar_t *data = python_job.result;
	python_job.result = NULL;
	if (!data) {
		close_python();
		MessageBoxW(window,L"Python stopped unexpectedly. Check your Python 3 installation.",
			L"Python snippet failed",MB_ICONERROR);
		return;
	}
	if (python_job.kind == 3) {
		MessageBoxW(window,data,L"Python snippet failed",MB_ICONERROR);
	} else if (python_job.kind) {
		if (python_job.document != document_id || python_job.revision != doc.revision ||
			python_job.anchor != doc.anchor || python_job.cursor != doc.cursor || palette) {
			MessageBoxW(window,L"The document, selection or focus changed. The Python edit was skipped.",
				L"Run Python Snippet",MB_ICONINFORMATION);
		} else {
			single_cursor();
			end_snippet();
			unsigned long long before = doc.revision;
			edit(data,python_job.length,0);
			if (python_job.kind == 2 && doc.revision != before) {
				doc.anchor = doc.cursor-python_job.length;
				doc.undo->anchor_delta = doc.anchor-doc.cursor;
			}
		}
	}
	free(data);
}

static BOOL python_hotkey(UINT key, LPARAM flags)
{
	if (palette) return FALSE;
	UINT mods = (GetKeyState(VK_CONTROL) < 0 ? MOD_CONTROL : 0) |
		(GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0) | (GetKeyState(VK_MENU) < 0 ? MOD_ALT : 0);
	if (!(mods & (MOD_CONTROL|MOD_ALT)) && (key < VK_F1 || key > VK_F24)) return FALSE;
	for (int layer = 1; layer >= 0; --layer) {
		for (int i = settings[layer].snippet_count-1; i >= 0; --i) {
			const Snippet *item = &settings[layer].snippets[i];
			if (item->hotkey != (UINT)MAKELONG(key,mods)) continue;
			if (overridden_snippet(layer,i)) continue;
			if (!(flags & (1L<<30))) run_python(item);
			return TRUE;
		}
	}
	return FALSE;
}
