#include "util.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

static HANDLE g_log = INVALID_HANDLE_VALUE;
static LogLevel g_log_level = LOG_LEVEL_INFO;

uint64_t now_ms(void) {
    return (uint64_t)GetTickCount64();
}

void ascii_lower(char *s) {
    if (s == NULL) {
        return;
    }
    for (; *s != '\0'; s++) {
        if (*s >= 'A' && *s <= 'Z') {
            *s = (char)(*s - 'A' + 'a');
        }
    }
}

bool utf16_to_utf8(const wchar_t *src, char *dst, int dst_cap) {
    if (src == NULL || dst == NULL || dst_cap <= 0) {
        return false;
    }
    int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, dst_cap, NULL, NULL);
    return n > 0;
}

bool utf8_to_utf16(const char *src, wchar_t *dst, int dst_cap) {
    if (src == NULL || dst == NULL || dst_cap <= 0) {
        return false;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, dst_cap);
    return n > 0;
}

const wchar_t *path_basename_w(const wchar_t *path) {
    const wchar_t *base = path;
    for (const wchar_t *p = path; *p != L'\0'; p++) {
        if (*p == L'\\' || *p == L'/') {
            base = p + 1;
        }
    }
    return base;
}

void ensure_directory_tree(const wchar_t *dir) {
    if (dir == NULL || dir[0] == L'\0') {
        return;
    }
    wchar_t tmp[APP_PATH_MAX];
    size_t len = wcslen(dir);
    if (len >= sizeof(tmp) / sizeof(tmp[0])) {
        return;
    }
    memcpy(tmp, dir, (len + 1) * sizeof(wchar_t));
    while (len > 1 && (tmp[len - 1] == L'\\' || tmp[len - 1] == L'/')) {
        tmp[--len] = L'\0';
    }
    for (wchar_t *p = tmp; *p != L'\0'; p++) {
        if (*p == L'\\' || *p == L'/') {
            if (p == tmp) {
                continue; /* root slash or UNC prefix */
            }
            wchar_t saved = *p;
            *p = L'\0';
            size_t n = wcslen(tmp);
            /* Skip the "C:" drive prefix and bare UNC server/share roots. */
            bool skip = (n == 2 && tmp[1] == L':');
            if (!skip && tmp[0] != L'\0') {
                CreateDirectoryW(tmp, NULL);
            }
            *p = saved;
        }
    }
    CreateDirectoryW(tmp, NULL);
}

bool ensure_parent_directories(const wchar_t *file_path) {
    wchar_t tmp[APP_PATH_MAX];
    size_t len = wcslen(file_path);
    if (len >= sizeof(tmp) / sizeof(tmp[0])) {
        return false;
    }
    memcpy(tmp, file_path, (len + 1) * sizeof(wchar_t));
    wchar_t *slash = NULL;
    for (wchar_t *p = tmp; *p != L'\0'; p++) {
        if (*p == L'\\' || *p == L'/') {
            slash = p;
        }
    }
    if (slash == NULL) {
        return true;
    }
    if (slash == tmp) {
        return false;
    }
    *slash = L'\0';
    ensure_directory_tree(tmp);
    DWORD attrs = GetFileAttributesW(tmp);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool win_error_text(DWORD code, char *out, size_t cap) {
    if (out == NULL || cap == 0) {
        return false;
    }
    wchar_t wbuf[512];
    DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code,
                             0, wbuf, (DWORD)(sizeof(wbuf) / sizeof(wbuf[0])), NULL);
    if (n == 0) {
        snprintf(out, cap, "Windows error %lu", (unsigned long)code);
        return false;
    }
    while (n > 0 && (wbuf[n - 1] == L'\r' || wbuf[n - 1] == L'\n' || wbuf[n - 1] == L' ' ||
                     wbuf[n - 1] == L'.')) {
        wbuf[--n] = L'\0';
    }
    if (!utf16_to_utf8(wbuf, out, (int)cap)) {
        snprintf(out, cap, "Windows error %lu", (unsigned long)code);
        return false;
    }
    return true;
}

void format_timestamp(char *out, size_t cap) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    snprintf(out, cap, "%04u-%02u-%02u %02u:%02u:%02u.%03u", (unsigned)st.wYear,
             (unsigned)st.wMonth, (unsigned)st.wDay, (unsigned)st.wHour, (unsigned)st.wMinute,
             (unsigned)st.wSecond, (unsigned)st.wMilliseconds);
}

void log_open(const wchar_t *path) {
    if (path == NULL || path[0] == L'\0') {
        return;
    }
    ensure_parent_directories(path);

    /* Keep the log bounded: rotate a single .old file at 512 KiB. */
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(path, GetFileExInfoStandard, &fad) && fad.nFileSizeHigh == 0 &&
        fad.nFileSizeLow > 512u * 1024u) {
        wchar_t old_path[APP_PATH_MAX];
        if (swprintf(old_path, APP_PATH_MAX, L"%ls.old", path) > 0) {
            MoveFileExW(path, old_path, MOVEFILE_REPLACE_EXISTING);
        }
    }

    g_log = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_log == INVALID_HANDLE_VALUE) {
        return;
    }
}

void log_close(void) {
    if (g_log != INVALID_HANDLE_VALUE) {
        CloseHandle(g_log);
        g_log = INVALID_HANDLE_VALUE;
    }
}

void log_set_level(LogLevel level) {
    if ((int)level < (int)LOG_LEVEL_DEBUG || (int)level > (int)LOG_LEVEL_ERROR) {
        level = LOG_LEVEL_INFO;
    }
    g_log_level = level;
}

LogLevel log_get_level(void) {
    return g_log_level;
}

void log_msg(LogLevel level, const char *fmt, ...) {
    /* Filter before doing any formatting work. */
    if (g_log == INVALID_HANDLE_VALUE || !log_level_enabled(g_log_level, level)) {
        return;
    }
    char ts[40];
    format_timestamp(ts, sizeof(ts));
    char msg[900];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    char line[1024];
    int n = snprintf(line, sizeof(line), "%s %s\r\n", ts, msg);
    if (n <= 0) {
        return;
    }
    if ((size_t)n >= sizeof(line)) {
        n = (int)sizeof(line) - 1;
        line[n - 1] = '\n';
    }
    DWORD written = 0;
    WriteFile(g_log, line, (DWORD)n, &written, NULL);
}
