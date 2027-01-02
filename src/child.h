#pragma once

typedef struct {
	HANDLE process, input, output;
} Child;

static void close_child(Child *child)
{
	if (child->input) CloseHandle(child->input);
	if (child->output) CloseHandle(child->output);
	if (child->process) CloseHandle(child->process);
	memset(child,0,sizeof(*child));
}

static DWORD start_child(Child *child, const wchar_t *exe, wchar_t *cmd, const wchar_t *directory)
{
	SECURITY_ATTRIBUTES sa = {sizeof(sa),NULL,TRUE};
	PROCESS_INFORMATION pi = {0};
	STARTUPINFOW si = {.cb=sizeof(si),.dwFlags=STARTF_USESTDHANDLES};
	si.hStdError = CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ | FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,NULL);
	BOOL ok = si.hStdError != INVALID_HANDLE_VALUE &&
		CreatePipe(&si.hStdInput,&child->input,&sa,0) &&
		SetHandleInformation(child->input,HANDLE_FLAG_INHERIT,0) &&
		CreatePipe(&child->output,&si.hStdOutput,&sa,0) &&
		SetHandleInformation(child->output,HANDLE_FLAG_INHERIT,0) &&
		CreateProcessW(exe,cmd,NULL,NULL,TRUE,CREATE_NO_WINDOW,NULL,directory,&si,&pi);
	DWORD error = GetLastError();
	if (si.hStdInput) CloseHandle(si.hStdInput);
	if (si.hStdOutput) CloseHandle(si.hStdOutput);
	if (si.hStdError != INVALID_HANDLE_VALUE) CloseHandle(si.hStdError);
	if (!ok) {
		close_child(child);
		return error;
	}
	CloseHandle(pi.hThread);
	child->process = pi.hProcess;
	return 0;
}
