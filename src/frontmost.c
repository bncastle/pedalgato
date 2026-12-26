#include "frontmost.h"

#include "util.h"

bool frontmost_exe_lower(char *out, size_t cap) {
    if (out == NULL || cap == 0) {
        return false;
    }
    out[0] = '\0';

    HWND hwnd = GetForegroundWindow();
    if (hwnd == NULL) {
        return false;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) {
        return false;
    }

    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (proc == NULL) {
        return false;
    }
    wchar_t path[APP_PATH_MAX];
    DWORD len = (DWORD)(sizeof(path) / sizeof(path[0]));
    BOOL ok = QueryFullProcessImageNameW(proc, 0, path, &len);
    CloseHandle(proc);
    if (!ok || len == 0) {
        return false;
    }

    const wchar_t *base = path_basename_w(path);
    if (!utf16_to_utf8(base, out, (int)cap)) {
        out[0] = '\0';
        return false;
    }
    ascii_lower(out);
    return out[0] != '\0';
}
