#pragma once

enum { settings_changed = WM_APP+3 };

typedef struct {
	HANDLE directory;
	OVERLAPPED read;
	DWORD buffer[2048];
} SettingsWatch;

static SettingsWatch watches[2];
static HANDLE watch_thread, watch_stop, watch_retry;

// Paths stay fixed after startup. Only the UI thread touches the parsed settings.
static BOOL watch_directory(int layer)
{
	SettingsWatch *w = &watches[layer];
	if (!w->directory) {
		wchar_t folder[MAX_PATH];
		wcscpy_s(folder,MAX_PATH,settings_files[layer].file);
		wchar_t *slash = wcsrchr(folder,L'\\');
		if (!slash) return FALSE;
		slash[1] = 0; // Keep the separator for drive roots.
		HANDLE dir = CreateFileW(folder,FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
			NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OVERLAPPED,NULL);
		if (dir == INVALID_HANDLE_VALUE) return FALSE;
		w->directory = dir;
	}
	w->read = (OVERLAPPED){.hEvent = w->read.hEvent};
	if (ReadDirectoryChangesW(w->directory,w->buffer,sizeof(w->buffer),FALSE,
		FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_SIZE|FILE_NOTIFY_CHANGE_LAST_WRITE,
		NULL,&w->read,NULL)) return TRUE;
	CloseHandle(w->directory);
	w->directory = NULL;
	return FALSE;
}

static BOOL notification_contains(DWORD *buffer, const wchar_t *name)
{
	FILE_NOTIFY_INFORMATION *entry = (FILE_NOTIFY_INFORMATION *)buffer;
	for (;;) {
		if (CompareStringOrdinal(entry->FileName,entry->FileNameLength/sizeof(wchar_t),name,-1,TRUE) == CSTR_EQUAL)
			return TRUE;
		if (!entry->NextEntryOffset) return FALSE;
		entry = (FILE_NOTIFY_INFORMATION *)((BYTE *)entry+entry->NextEntryOffset);
	}
}

static BOOL settings_notified(int layer)
{
	SettingsWatch *w = &watches[layer];
	DWORD bytes;
	if (!GetOverlappedResult(w->directory,&w->read,&bytes,FALSE)) {
		CloseHandle(w->directory);
		w->directory = NULL;
		return TRUE;
	}
	if (!bytes) return TRUE; // Overflow loses filenames. Recheck this layer.
	const wchar_t *name = wcsrchr(settings_files[layer].file,L'\\')+1;
	return notification_contains(w->buffer,name);
}

static DWORD WINAPI watch_settings(void *arg)
{
	HWND hwnd = arg;
	ULONGLONG retry = 0, reconnect = 0;
	for (;;) {
		HANDLE events[4] = {watch_stop,watch_retry};
		int layers[4], count = 2;
		ULONGLONG now = GetTickCount64();
		BOOL missing = FALSE;
		for (int i = 0; i < 2; ++i) {
			if (!*settings_files[i].file) continue;
			if (!watches[i].directory) {
				if (now < reconnect || !watch_directory(i)) { missing = TRUE; continue; }
				PostMessageW(hwnd,settings_changed,i+1,0);
			}
			layers[count] = i;
			events[count++] = watches[i].read.hEvent;
		}
		if (missing && now >= reconnect) {
			PostMessageW(hwnd,settings_changed,0,0);
			reconnect = now+1000;
		}
		if (!missing) reconnect = 0;
		if (retry && now >= retry) {
			PostMessageW(hwnd,settings_changed,0,0);
			retry = 0;
		}
		ULONGLONG next = retry;
		if (reconnect && (!next || reconnect < next)) next = reconnect;
		DWORD result = WaitForMultipleObjects(count,events,FALSE,next ? (DWORD)(next-now) : INFINITE);
		if (result == WAIT_OBJECT_0 || result == WAIT_FAILED) return 0;
		if (result == WAIT_TIMEOUT) continue;
		if (result == WAIT_OBJECT_0+1) {
			if (!retry) retry = GetTickCount64()+100;
			continue;
		}
		int layer = layers[result-WAIT_OBJECT_0];
		BOOL changed = settings_notified(layer);
		if (!watches[layer].directory || !watch_directory(layer)) reconnect = GetTickCount64()+1000;
		if (changed) PostMessageW(hwnd,settings_changed,layer+1,0);
	}
}

static void stop_settings_watch(void)
{
	if (watch_thread) {
		SetEvent(watch_stop);
		WaitForSingleObject(watch_thread,INFINITE);
		CloseHandle(watch_thread);
	}
	for (int i = 0; i < 2; ++i) {
		SettingsWatch *w = &watches[i];
		if (w->directory) {
			DWORD bytes;
			CancelIoEx(w->directory,&w->read);
			GetOverlappedResult(w->directory,&w->read,&bytes,TRUE);
			CloseHandle(w->directory);
		}
		if (w->read.hEvent) CloseHandle(w->read.hEvent);
		*w = (SettingsWatch){0};
	}
	if (watch_stop) CloseHandle(watch_stop);
	if (watch_retry) CloseHandle(watch_retry);
	watch_thread = watch_stop = watch_retry = NULL;
}

static BOOL start_settings_watch(HWND hwnd)
{
	watch_stop = CreateEventW(NULL,TRUE,FALSE,NULL);
	watch_retry = CreateEventW(NULL,FALSE,FALSE,NULL);
	for (int i = 0; i < 2; ++i) {
		if (!*settings_files[i].file) continue;
		watches[i].read.hEvent = CreateEventW(NULL,TRUE,FALSE,NULL);
		if (!watches[i].read.hEvent) goto fail;
		watch_directory(i); // Arm before the initial load so no save is missed.
	}
	if (watch_stop && watch_retry) watch_thread = CreateThread(NULL,0,watch_settings,hwnd,0,NULL);
	if (watch_thread) return TRUE;
fail:
	stop_settings_watch();
	return FALSE;
}
