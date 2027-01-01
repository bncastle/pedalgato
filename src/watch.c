#include "watch.h"

#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define WATCH_FILTER                                                                        \
    (FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE | \
     FILE_NOTIFY_CHANGE_CREATION)
#define WATCH_RETRY_MS 1000u
#define WATCH_RECHECK_MS 3000u

static void log_dir(LogLevel level, const char *prefix, const wchar_t *dir, const char *suffix) {
    char dir_utf8[APP_PATH_MAX * 3];
    if (!utf16_to_utf8(dir, dir_utf8, (int)sizeof(dir_utf8))) {
        snprintf(dir_utf8, sizeof(dir_utf8), "?");
    }
    log_msg(level, "%s%s%s", prefix, dir_utf8, suffix);
}

static void close_dir_handle(Watch *w) {
    if (w->dir != NULL && w->dir != INVALID_HANDLE_VALUE) {
        if (w->pending) {
            CancelIoEx(w->dir, &w->ov);
            WaitForSingleObject(w->event, 100);
        }
        CloseHandle(w->dir);
    }
    w->dir = INVALID_HANDLE_VALUE;
    w->pending = false;
}

void watch_init(Watch *w, const wchar_t *config_path) {
    memset(w, 0, sizeof(*w));
    w->dir = INVALID_HANDLE_VALUE;
    w->event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (w->event == NULL) {
        log_warning("watch: CreateEvent failed: error %lu", (unsigned long)GetLastError());
    }

    const wchar_t *last = NULL;
    for (const wchar_t *p = config_path; *p != L'\0'; p++) {
        if (*p == L'\\' || *p == L'/') {
            last = p;
        }
    }
    if (last == NULL) {
        wcscpy(w->dir_path, L".");
        wcsncpy(w->file_name, config_path, APP_PATH_MAX - 1);
        w->file_name[APP_PATH_MAX - 1] = L'\0';
        return;
    }
    size_t dir_len = (size_t)(last - config_path);
    if (dir_len == 0) {
        wcscpy(w->dir_path, L"\\");
    } else if (dir_len >= APP_PATH_MAX) {
        dir_len = APP_PATH_MAX - 1;
        memcpy(w->dir_path, config_path, dir_len * sizeof(wchar_t));
        w->dir_path[dir_len] = L'\0';
    } else {
        memcpy(w->dir_path, config_path, dir_len * sizeof(wchar_t));
        w->dir_path[dir_len] = L'\0';
    }
    /* Keep "C:" from being treated as a relative path on drive roots. */
    if (wcslen(w->dir_path) == 2 && w->dir_path[1] == L':') {
        wcscat(w->dir_path, L"\\");
    }
    wcsncpy(w->file_name, last + 1, APP_PATH_MAX - 1);
    w->file_name[APP_PATH_MAX - 1] = L'\0';
}

void watch_close(Watch *w) {
    close_dir_handle(w);
    if (w->event != NULL) {
        CloseHandle(w->event);
        w->event = NULL;
    }
}

static bool open_directory(Watch *w, uint64_t now_ms) {
    /* Recreate the directory if it disappeared; matches laminar-terrace's
     * "create the watched directory" behavior. */
    ensure_directory_tree(w->dir_path);
    HANDLE h = CreateFileW(w->dir_path, FILE_LIST_DIRECTORY,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        w->retry_at_ms = now_ms + WATCH_RETRY_MS;
        if (!w->warned) {
            char text[160];
            DWORD err = GetLastError();
            win_error_text(err, text, sizeof(text));
            char suffix[220];
            snprintf(suffix, sizeof(suffix), ": %s (error %lu); retrying", text, (unsigned long)err);
            log_dir(LOG_LEVEL_WARNING, "watch: cannot open config directory ", w->dir_path, suffix);
            w->warned = true;
        }
        return false;
    }
    w->dir = h;
    w->dir_vol = 0;
    w->dir_index = 0;
    BY_HANDLE_FILE_INFORMATION info;
    if (GetFileInformationByHandle(h, &info)) {
        w->dir_vol = info.dwVolumeSerialNumber;
        w->dir_index = ((uint64_t)info.nFileIndexHigh << 32) | (uint64_t)info.nFileIndexLow;
    }
    return true;
}

/* Starts an overlapped ReadDirectoryChangesW on the open directory. */
static bool arm_read(Watch *w, uint64_t now_ms) {
    if (w->pending) {
        return true;
    }
    if (w->dir == INVALID_HANDLE_VALUE || w->dir == NULL) {
        if (!open_directory(w, now_ms)) {
            return false;
        }
    }
    if (w->event == NULL) {
        close_dir_handle(w);
        w->retry_at_ms = now_ms + WATCH_RETRY_MS;
        return false;
    }
    ResetEvent(w->event);
    memset(&w->ov, 0, sizeof(w->ov));
    w->ov.hEvent = w->event;
    BOOL ok = ReadDirectoryChangesW(w->dir, w->buf, sizeof(w->buf), FALSE, WATCH_FILTER, NULL,
                                    &w->ov, NULL);
    if (!ok) {
        DWORD err = GetLastError();
        if (err != ERROR_IO_PENDING) {
            close_dir_handle(w);
            w->retry_at_ms = now_ms + WATCH_RETRY_MS;
            if (!w->warned) {
                char text[160];
                win_error_text(err, text, sizeof(text));
                char suffix[220];
                snprintf(suffix, sizeof(suffix), ": %s (error %lu); retrying", text,
                         (unsigned long)err);
                log_dir(LOG_LEVEL_WARNING, "watch: ReadDirectoryChangesW failed for ",
                        w->dir_path, suffix);
                w->warned = true;
            }
            return false;
        }
    }
    w->pending = true;
    w->warned = false;
    w->recheck_at_ms = now_ms + WATCH_RECHECK_MS;
    if (!w->ever_armed) {
        w->ever_armed = true;
        log_dir(LOG_LEVEL_INFO, "watching ", w->dir_path, " for config changes");
    }
    return true;
}

/* Returns false when the watched directory was deleted or replaced. */
static bool directory_still_same(Watch *w) {
    HANDLE h = CreateFileW(w->dir_path, FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info;
    BOOL ok = GetFileInformationByHandle(h, &info);
    CloseHandle(h);
    if (!ok) {
        return false;
    }
    uint64_t index = ((uint64_t)info.nFileIndexHigh << 32) | (uint64_t)info.nFileIndexLow;
    uint64_t vol = info.dwVolumeSerialNumber;
    if (w->dir_index != 0 || w->dir_vol != 0) {
        return index == w->dir_index && vol == w->dir_vol;
    }
    return true;
}

static bool buffer_mentions_config(const Watch *w, DWORD bytes) {
    if (bytes == 0) {
        /* Overflow: the change log did not fit; assume our file changed. */
        return true;
    }
    size_t want = wcslen(w->file_name);
    DWORD offset = 0;
    for (unsigned guard = 0; guard < 4096 && offset + sizeof(FILE_NOTIFY_INFORMATION) <= bytes;
         guard++) {
        const FILE_NOTIFY_INFORMATION *fni = (const FILE_NOTIFY_INFORMATION *)(const void *)(w->buf + offset);
        size_t chars = fni->FileNameLength / sizeof(wchar_t);
        if (chars == want && _wcsnicmp(fni->FileName, w->file_name, want) == 0) {
            return true;
        }
        if (fni->NextEntryOffset == 0) {
            break;
        }
        if (fni->NextEntryOffset > bytes - offset) {
            break;
        }
        offset += fni->NextEntryOffset;
    }
    return false;
}

int watch_collect_handles(Watch *w, HANDLE *out, int max) {
    if (w->pending && w->event != NULL && max > 0) {
        out[0] = w->event;
        return 1;
    }
    return 0;
}

void watch_on_signal(Watch *w, bool *changed) {
    if (!w->pending || w->dir == INVALID_HANDLE_VALUE || w->dir == NULL) {
        return;
    }
    DWORD bytes = 0;
    if (!GetOverlappedResult(w->dir, &w->ov, &bytes, FALSE)) {
        DWORD err = GetLastError();
        if (err == ERROR_IO_INCOMPLETE) {
            return;
        }
        char text[160];
        win_error_text(err, text, sizeof(text));
        log_warning("watch: pending read failed (%s, error %lu); re-opening", text,
                    (unsigned long)err);
        close_dir_handle(w);
        w->retry_at_ms = now_ms() + WATCH_RETRY_MS;
        return;
    }
    w->pending = false;
    if (buffer_mentions_config(w, bytes)) {
        *changed = true;
    } else {
        log_dir(LOG_LEVEL_DEBUG, "watch: ignoring unrelated change in ", w->dir_path, "");
    }
    arm_read(w, now_ms());
}

void watch_tick(Watch *w, uint64_t now_ms, bool *changed) {
    if (w->pending && now_ms >= w->recheck_at_ms) {
        /* Always advance the recheck time, even when nothing changed, so the
         * event loop keeps sleeping instead of waking immediately forever. */
        w->recheck_at_ms = now_ms + WATCH_RECHECK_MS;
        if (!directory_still_same(w)) {
            log_dir(LOG_LEVEL_WARNING,
                    "watch: config directory was removed or replaced; re-opening ", w->dir_path,
                    "");
            close_dir_handle(w);
            w->retry_at_ms = now_ms;
            w->ever_armed = true; /* avoid a second "watching" line */
        }
    }
    if (!w->pending && now_ms >= w->retry_at_ms) {
        if (w->event == NULL) {
            return;
        }
        if (w->dir == INVALID_HANDLE_VALUE || w->dir == NULL) {
            if (!open_directory(w, now_ms)) {
                return;
            }
        }
        arm_read(w, now_ms);
        (void)changed;
    }
}

bool watch_next_deadline(const Watch *w, uint64_t *deadline_ms) {
    if (w->event == NULL) {
        return false;
    }
    if (w->pending) {
        if (deadline_ms != NULL) {
            *deadline_ms = w->recheck_at_ms;
        }
        return true;
    }
    if (deadline_ms != NULL) {
        *deadline_ms = w->retry_at_ms;
    }
    return true;
}

bool watch_is_armed(const Watch *w) {
    return w->pending;
}
