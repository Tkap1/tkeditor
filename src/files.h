#pragma once
#include "document.h"
#include <ktmw32.h>
#pragma comment(lib, "ktmw32.lib")

typedef BY_HANDLE_FILE_INFORMATION FileVersion;

static CommentStyle comment_style(const wchar_t *path)
{
	static const wchar_t *const hash[] = {
		L".py", L".pyw", L".pyi", L".rb", L".pl", L".pm", L".r", L".jl",
		L".sh", L".bash", L".zsh", L".fish", L".ps1", L".psm1", L".psd1",
		L".yaml", L".yml", L".toml", L".conf", L".env", L".cmake", L".mk",
		L".gd", L".tcl", L".tf", L".hcl", L".ex", L".exs"
	};
	const wchar_t *name = path;
	for (const wchar_t *p = path; *p; ++p)
		if (*p == '\\' || *p == '/') name = p+1;
	if (!_wcsicmp(name,L".tkeditor") || !_wcsicmp(name,L".tkeditor.example") ||
		!_wcsicmp(name,L"Makefile") || !_wcsicmp(name,L"CMakeLists.txt") ||
		!_wcsicmp(name,L"Dockerfile") || !_wcsicmp(name,L".gitignore")) return hash_comments;
	const wchar_t *ext = wcsrchr(name,'.');
	if (!ext) return slash_comments;
	if (!_wcsicmp(ext,L".txt") || !_wcsicmp(ext,L".md")) return plain_text;
	if (!_wcsicmp(ext,L".sql")) return sql_comments;
	if (!_wcsicmp(ext,L".lua") || !_wcsicmp(ext,L".hs")) return dash_comments;
	for (int i = 0; i < (int)_countof(hash); ++i)
		if (!_wcsicmp(ext,hash[i])) return hash_comments;
	return slash_comments;
}

static const wchar_t *line_comment_marker(CommentStyle style)
{
	return style == hash_comments ? L"#" : style == dash_comments || style == sql_comments ? L"--" : L"//";
}

static BOOL same_version(const FileVersion *a, const FileVersion *b)
{
	return a->dwVolumeSerialNumber == b->dwVolumeSerialNumber &&
		a->nFileIndexHigh == b->nFileIndexHigh && a->nFileIndexLow == b->nFileIndexLow &&
		a->nFileSizeHigh == b->nFileSizeHigh && a->nFileSizeLow == b->nFileSizeLow &&
		!CompareFileTime(&a->ftLastWriteTime, &b->ftLastWriteTime);
}

static DWORD file_version(const wchar_t *path, FileVersion *version)
{
	HANDLE f = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE |
		FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
	if (f == INVALID_HANDLE_VALUE) return GetLastError();
	DWORD error = GetFileInformationByHandle(f, version) ? 0 : GetLastError();
	CloseHandle(f);
	return error;
}

// Capture the version from the same handle as the text, even if the path is replaced later.
static DWORD load_version(Document *d, const wchar_t *path, FileVersion *version)
{
	// Background searches can finish reading the old file while a save replaces it.
	HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
	if (f == INVALID_HANDLE_VALUE) return GetLastError();
	LARGE_INTEGER size;
	DWORD error = ERROR_SUCCESS, got;
	char *bytes = NULL;
	wchar_t *text = NULL;
	if (!GetFileSizeEx(f, &size)) { error = GetLastError(); goto done; }
	if (size.QuadPart > 3LL*max_units+3) { error = ERROR_FILE_TOO_LARGE; goto done; }
	DWORD n = size.LowPart;
	// Reject binary files before allocating or reading a large payload.
	char prefix[4096];
	DWORD head = min(n,sizeof(prefix));
	if (!ReadFile(f, prefix, head, &got, NULL)) { error = GetLastError(); goto done; }
	if (got != head) { error = ERROR_READ_FAULT; goto done; }
	if (memchr(prefix, 0, head)) { error = ERROR_NO_UNICODE_TRANSLATION; goto done; }
	bytes = malloc(n+1);
	if (!bytes) { error = ERROR_OUTOFMEMORY; goto done; }
	memcpy(bytes,prefix,head);
	if (n > head) {
		if (!ReadFile(f, bytes+head, n-head, &got, NULL)) { error = GetLastError(); goto done; }
		if (got != n-head) { error = ERROR_READ_FAULT; goto done; }
		if (memchr(bytes+head, 0, n-head)) { error = ERROR_NO_UNICODE_TRANSLATION; goto done; }
	}
	BOOL bom = n >= 3 && !memcmp(bytes, "\xef\xbb\xbf", 3);
	const char *body = bytes + (bom ? 3 : 0);
	n -= bom ? 3 : 0;
	UINT encoding = CP_UTF8;
	int len = n ? MultiByteToWideChar(encoding, MB_ERR_INVALID_CHARS, body, n, NULL, 0) : 0;
	// Older Windows headers often use a single byte for the copyright sign.
	// Only fall back for unmarked text, never for a malformed UTF-8 BOM file.
	if (n && !len && !bom && GetLastError() == ERROR_NO_UNICODE_TRANSLATION) {
		for (DWORD i = 0; i < n; ++i) {
			BYTE c = (BYTE)body[i];
			if (c < 32 && c != '\t' && c != '\n' && c != '\r' && c != '\f') {
				error = ERROR_INVALID_DATA;
				goto done;
			}
		}
		encoding = 1252;
		len = MultiByteToWideChar(encoding, MB_ERR_INVALID_CHARS, body, n, NULL, 0);
	}
	if (len > max_units) { error = ERROR_FILE_TOO_LARGE; goto done; }
	if (n && !len) { error = ERROR_NO_UNICODE_TRANSLATION; goto done; }
	text = malloc((len+1)*sizeof(*text));
	if (!text) { error = ERROR_OUTOFMEMORY; goto done; }
	if (len && !MultiByteToWideChar(encoding, MB_ERR_INVALID_CHARS, body, n, text, len)) {
		error = GetLastError();
		goto done;
	}
	text[len] = 0;
	free(bytes);
	bytes = NULL;
	for (int i = 0; i < len; ++i)
		if (text[i] == '\r' && text[i+1] != '\n') { error = ERROR_INVALID_DATA; goto done; }
	Document next;
	if (version && !GetFileInformationByHandle(f, version)) { error = GetLastError(); goto done; }
	if (!init_document(&next, text, len)) { error = ERROR_OUTOFMEMORY; goto done; }
	next.bom = bom;
	next.comments = comment_style(path);
	next.cp1252 = encoding == 1252;
	destroy_document(d);
	*d = next;
done:
	CloseHandle(f);
	free(text);
	free(bytes);
	return error;
}

static DWORD load_file(Document *d, const wchar_t *path)
{
	return load_version(d, path, NULL);
}

static DWORD write_bytes(HANDLE f, const void *bytes, DWORD size, BOOL shorten)
{
	DWORD written;
	if (!WriteFile(f, bytes, size, &written, NULL)) return GetLastError();
	if (written != size) return ERROR_WRITE_FAULT;
	if (shorten && !SetEndOfFile(f)) return GetLastError();
	return FlushFileBuffers(f) ? 0 : GetLastError();
}

// A directory watcher can block renames while allowing file writes. Use a
// transaction so a failed write or truncation never publishes partial text.
static DWORD write_transacted(const wchar_t *path, const void *bytes, DWORD size,
	const FileVersion *expected, FileVersion *saved)
{
	HANDLE tx = CreateTransaction(NULL,NULL,0,0,0,0,NULL);
	if (tx == INVALID_HANDLE_VALUE) return GetLastError();
	HANDLE f = CreateFileTransactedW(path, GENERIC_WRITE | FILE_READ_ATTRIBUTES, 0, NULL,
		expected ? OPEN_EXISTING : CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, NULL, tx, NULL, NULL);
	DWORD error = 0;
	if (f == INVALID_HANDLE_VALUE) error = GetLastError();
	else {
		FileVersion current;
		if (!GetFileInformationByHandle(f,&current)) error = GetLastError();
		else if (expected && !same_version(expected,&current)) error = ERROR_REVISION_MISMATCH;
		else if (current.nNumberOfLinks != 1 || (current.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
			error = ERROR_ACCESS_DENIED;
		else error = write_bytes(f,bytes,size,current.nFileSizeHigh || current.nFileSizeLow > size);
		CloseHandle(f);
	}
	if (!error && !CommitTransaction(tx)) error = GetLastError();
	if (error) RollbackTransaction(tx);
	CloseHandle(tx);
	return error ? error : file_version(path,saved);
}

static DWORD write_version(const wchar_t *path, const void *bytes, DWORD size,
	const FileVersion *expected, FileVersion *saved)
{
	// Write beside the destination so a short write cannot truncate the original.
	wchar_t temp[MAX_PATH+32];
	swprintf_s(temp, _countof(temp), L"%s.%08lx.tmp", path, GetCurrentProcessId());
	HANDLE f = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
	if (f == INVALID_HANDLE_VALUE) return GetLastError();
	DWORD error = write_bytes(f,bytes,size,FALSE);
	CloseHandle(f);
	FileVersion current;
	if (!error) {
		f = CreateFileW(temp, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
		if (f == INVALID_HANDLE_VALUE) error = GetLastError();
	} else f = INVALID_HANDLE_VALUE;
	DWORD flags = MOVEFILE_WRITE_THROUGH;
	if (expected) flags |= MOVEFILE_REPLACE_EXISTING;
	for (DWORD delay = 5; !error; delay *= 2) {
		// Another writer may have changed the destination during a retry.
		if (expected) {
			error = file_version(path, &current);
			if (error) break;
			if (!same_version(expected, &current)) { error = ERROR_REVISION_MISMATCH; break; }
		}
		if (MoveFileExW(temp, path, flags)) {
			// Last-write watchers need the final name. Keep the handle across
			// the rename so we never touch a subsequent replacement.
			FILETIME now;
			GetSystemTimePreciseAsFileTime(&now);
			if (!SetFileTime(f,NULL,NULL,&now) || !GetFileInformationByHandle(f,saved))
				error = GetLastError();
			CloseHandle(f);
			return error;
		}
		error = GetLastError();
		if (error == ERROR_SHARING_VIOLATION) {
			error = write_transacted(path,bytes,size,expected,saved);
			if (!error) break;
		}
		if (delay > 80 || (error != ERROR_SHARING_VIOLATION &&
			error != ERROR_LOCK_VIOLATION && error != ERROR_ACCESS_DENIED)) break;
		Sleep(delay);
		error = ERROR_SUCCESS;
	}
	if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
	DeleteFileW(temp);
	return error;
}

static DWORD save_version(Document *d, const wchar_t *path, const FileVersion *expected, FileVersion *saved)
{
	UINT encoding = d->cp1252 ? 1252 : CP_UTF8;
	DWORD conversion = d->cp1252 ? WC_NO_BEST_FIT_CHARS : WC_ERR_INVALID_CHARS;
	BOOL replaced = FALSE;
	int len = d->length ? WideCharToMultiByte(encoding, conversion, d->text,
		d->length, NULL, 0, NULL, NULL) : 0;
	if (d->length && !len) return GetLastError();
	int prefix = d->bom ? 3 : 0;
	char *bytes = malloc(len+3);
	if (!bytes) return ERROR_OUTOFMEMORY;
	memcpy(bytes, "\xef\xbb\xbf", 3);
	DWORD error = ERROR_SUCCESS;
	if (len && !WideCharToMultiByte(encoding, conversion, d->text,
			d->length, bytes+prefix, len, NULL, d->cp1252 ? &replaced : NULL)) {
		error = GetLastError();
		goto done;
	}

	if (replaced) { error = ERROR_NO_UNICODE_TRANSLATION; goto done; }

	error = write_version(path,bytes,len+prefix,expected,saved);
	if (!error) {
		CommentStyle style = comment_style(path);
		if (style != d->comments) d->scanned_lines = 0;
		d->comments = style;
		d->saved = d->revision;
	}
done:
	free(bytes);
	return error;
}


static DWORD save_file(Document *d, const wchar_t *name)
{
	FileVersion current, saved;
	DWORD error = file_version(name, &current);
	if (error && error != ERROR_FILE_NOT_FOUND) return error;
	return save_version(d, name, error ? NULL : &current, &saved);
}
