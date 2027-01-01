#pragma once
#include <windows.h>
#include <icu.h>
#include <stdlib.h>
#include <wchar.h>

typedef struct {
	BOOL folder;
	wchar_t name[MAX_PATH];
	URegularExpression *regex;
} BlacklistEntry;

typedef struct {
	BlacklistEntry *items;
	int count;
} Blacklist;

static void free_blacklist(Blacklist *list)
{
	for (int i = 0; i < list->count; ++i)
		if (list->items[i].regex) uregex_close(list->items[i].regex);
	free(list->items);
	*list = (Blacklist){0};
}

// ICU borrows its subject. Release it before the buffer moves or is reused,
// even if matching left an error in the caller's status.
static void detach_text(URegularExpression *regex)
{
	UErrorCode status = U_ZERO_ERROR;
	uregex_setText(regex,L"",0,&status);
}

static BOOL blacklisted(const Blacklist *list, const wchar_t *name, BOOL folder)
{
	if (!list) return FALSE;
	for (int i = 0; i < list->count; ++i) {
		const BlacklistEntry *item = list->items+i;
		if (item->folder != folder) continue;
		if (folder) {
			if (CompareStringOrdinal(item->name,-1,name,-1,TRUE) == CSTR_EQUAL) return TRUE;
			continue;
		}
		UErrorCode status = U_ZERO_ERROR;
		uregex_setText(item->regex,name,-1,&status);
		BOOL match = uregex_matches(item->regex,0,&status);
		detach_text(item->regex);
		if (U_SUCCESS(status) && match) return TRUE;
	}
	return FALSE;
}

typedef struct {
	int offset;
	DWORD size;
	FILETIME written;
} IndexedFile;

typedef struct {
	wchar_t *names;
	IndexedFile *entries;
	int count, capacity, used, space, skipped;
} FileIndex;

static void free_index(FileIndex *index)
{
	free(index->names);
	free(index->entries);
	*index = (FileIndex){0};
}

static BOOL add_path(FileIndex *index, const wchar_t *name, int size, const WIN32_FIND_DATAW *entry)
{
	if (index->used > INT_MAX-size) return FALSE;
	if (index->used + size > index->space) {
		int space = index->space > INT_MAX/2 ? INT_MAX : 2*index->space;
		space = max(space, 4096);
		wchar_t *names = realloc(index->names, space*sizeof(*names));
		if (!names) return FALSE;
		index->names = names;
		index->space = space;
	}
	if (index->count == index->capacity) {
		int capacity = max(128, 2*index->capacity);
		IndexedFile *entries = realloc(index->entries, capacity*sizeof(*entries));
		if (!entries) return FALSE;
		index->entries = entries;
		index->capacity = capacity;
	}
	index->entries[index->count++] = (IndexedFile){index->used,
		entry->nFileSizeHigh ? MAXDWORD : entry->nFileSizeLow, entry->ftLastWriteTime};
	wmemcpy(index->names + index->used, name, size);
	index->used += size;
	return TRUE;
}

// Each level owns the suffix of one shared path buffer.
static DWORD scan_directory(FileIndex *index, wchar_t *name, int prefix, int start,
	const Blacklist *blacklist, volatile LONG *cancel)
{
	if (start+2 > MAX_PATH) return ERROR_FILENAME_EXCED_RANGE;
	name[start] = '*';
	name[start+1] = 0;
	WIN32_FIND_DATAW entry;
	HANDLE search = FindFirstFileExW(name, FindExInfoBasic, &entry, FindExSearchNameMatch, NULL, 0);
	if (search == INVALID_HANDLE_VALUE) {
		DWORD error = GetLastError();
		return error == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : error;
	}
	DWORD error = ERROR_SUCCESS;
	do {
		if (cancel && *cancel) { error = ERROR_CANCELLED; break; }
		const wchar_t *leaf = entry.cFileName;
		if (!wcscmp(leaf,L".") || !wcscmp(leaf,L"..")) continue;
		BOOL folder = (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
		if (blacklisted(blacklist,leaf,folder)) continue;
		int length = (int)wcslen(leaf);
		int end = start+length;
		if (end >= MAX_PATH) { ++index->skipped; continue; }
		wmemcpy(name+start, leaf, length+1);
		if (folder) {
			if (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
			name[end] = '\\';
			error = scan_directory(index, name, prefix, end+1, blacklist, cancel);
			if (error == ERROR_OUTOFMEMORY || error == ERROR_CANCELLED) break;
			if (error) ++index->skipped;
			error = ERROR_SUCCESS;
		} else if (!add_path(index, name+prefix, end-prefix+1, &entry)) {
			error = ERROR_OUTOFMEMORY;
			break;
		}
	} while (FindNextFileW(search, &entry));
	if (!error) {
		error = GetLastError();
		if (error == ERROR_NO_MORE_FILES) error = ERROR_SUCCESS;
	}
	FindClose(search);
	return error;
}

static int compare_paths(void *context, const void *a, const void *b)
{
	const wchar_t *names = context;
	return _wcsicmp(names+((const IndexedFile *)a)->offset, names+((const IndexedFile *)b)->offset);
}

static int find_path(void *names, const void *key, const void *entry)
{
	return _wcsicmp(key, (const wchar_t *)names + ((const IndexedFile *)entry)->offset);
}

static int file_number(const FileIndex *index, const wchar_t *name)
{
	if (!index->count) return -1;
	const IndexedFile *entry = bsearch_s(name,index->entries,index->count,sizeof(*entry),find_path,index->names);
	return entry ? (int)(entry-index->entries) : -1;
}

static int indexed_path(const FileIndex *index, const wchar_t *directory, const wchar_t *path)
{
	size_t n = wcslen(directory);
	if (!n || _wcsnicmp(directory,path,n)) return -1;
	if (directory[n-1] != '\\') {
		if (path[n] != '\\') return -1;
		++n;
	}
	return file_number(index,path+n);
}

static DWORD build_index(FileIndex *index, const wchar_t *directory, const Blacklist *blacklist, volatile LONG *cancel)
{
	wchar_t name[MAX_PATH];
	int prefix = (int)wcslen(directory);
	if (!prefix) return ERROR_SUCCESS;
	if (prefix >= MAX_PATH) return ERROR_FILENAME_EXCED_RANGE;
	wmemcpy(name, directory, prefix);
	if (name[prefix-1] != '\\') name[prefix++] = '\\';
	FileIndex next = {0};
	DWORD error = scan_directory(&next, name, prefix, prefix, blacklist, cancel);
	if (error) {
		free_index(&next);
		return error;
	}
	if (next.count > 1)
		qsort_s(next.entries, next.count, sizeof(IndexedFile), compare_paths, next.names);
	free_index(index);
	*index = next;
	return ERROR_SUCCESS;
}
