#pragma once

// NUL-terminated UTF-16 paths, newest first. Only the order matters.
static wchar_t recent_path[MAX_PATH];

static void user_file(wchar_t *path, const wchar_t *filename)
{
	const wchar_t folder[] = L"\\tkeditor";
	DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", path, MAX_PATH);
	if (!n || n+_countof(folder)+1+wcslen(filename) > MAX_PATH) {
		path[0] = 0;
		return;
	}
	wcscpy_s(path+n, MAX_PATH-n, folder);
	CreateDirectoryW(path, NULL);
	wcscat_s(path,MAX_PATH,L"\\");
	wcscat_s(path,MAX_PATH,filename);
}

static wchar_t *read_recent(void)
{
	if (!*recent_path) return NULL;
	HANDLE f = CreateFileW(recent_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
		NULL, OPEN_EXISTING, 0, NULL);
	if (f == INVALID_HANDLE_VALUE) return NULL;
	DWORD size = GetFileSize(f, NULL), got;
	wchar_t *data = NULL;
	if (size != INVALID_FILE_SIZE && !(size % sizeof(wchar_t))) {
		data = calloc(size/sizeof(wchar_t)+2, sizeof(wchar_t));
		if (data && (!ReadFile(f, data, size, &got, NULL) || got != size)) {
			free(data);
			data = NULL;
		}
	}
	CloseHandle(f);
	return data;
}

static void remember_open(const wchar_t *name)
{
	if (!*recent_path) return;
	wchar_t *data = read_recent();
	if (data && !_wcsicmp(data, name)) { free(data); return; }
	wchar_t temp[MAX_PATH+16];
	swprintf_s(temp, _countof(temp), L"%s.%lu", recent_path, GetCurrentProcessId());
	HANDLE f = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
	if (f != INVALID_HANDLE_VALUE) {
		DWORD written, size = (DWORD)(wcslen(name)+1)*sizeof(wchar_t);
		BOOL ok = WriteFile(f, name, size, &written, NULL) && written == size;
		if (data) {
			wchar_t *end = data;
			for (wchar_t *p = data; *p; ) {
				size_t len = wcslen(p)+1;
				if (_wcsicmp(p, name)) {
					wmemmove(end, p, len);
					end += len;
				}
				p += len;
			}
			size = (DWORD)(end-data)*sizeof(wchar_t);
			ok = ok && WriteFile(f, data, size, &written, NULL) && written == size;
		}
		CloseHandle(f);
		if (!ok || !MoveFileExW(temp, recent_path, MOVEFILE_REPLACE_EXISTING)) DeleteFileW(temp);
	}
	free(data);
}
