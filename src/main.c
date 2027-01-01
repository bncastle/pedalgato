/* pedalgato - a tiny Windows tray daemon that turns Elgato Stream Deck Pedal
 * presses into keystrokes, driven entirely from one thread and one wait loop. */

#include "config.h"
#include "engine.h"
#include "frontmost.h"
#include "hid.h"
#include "inject.h"
#include "report.h"
#include "resource.h"
#include "toast.h"
#include "util.h"
#include "watch.h"

#include <dbt.h>
#include <hidclass.h>
#include <shellapi.h>
#include <windowsx.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define APP_NAME L"pedalgato"
#define APP_VERSION L"1.0.0"
#define APP_VERSION_W L"1.0.0"

#define WINDOW_CLASS L"PedalgatoHiddenWindow"
#define WM_TRAY_ICON (WM_APP + 1)
#define TRAY_ICON_ID 1

#define IDM_RELOAD 1
#define IDM_PAUSE 2
#define IDM_EXIT 3

#define CONFIG_DEBOUNCE_MS 200u
#define HID_RETRY_MS 1000u

#ifndef NIIF_RESPECT_QUIET_TIME
#define NIIF_RESPECT_QUIET_TIME 0x00000080u
#endif

#define BALLOON_FLAGS_QUIET (NIIF_NOSOUND | NIIF_RESPECT_QUIET_TIME)

typedef enum {
    ICON_OK = 0,
    ICON_PAUSED = 1,
    ICON_ERROR = 2
} IconKind;

typedef struct {
    HINSTANCE inst;
    HWND hwnd;
    HANDLE mutex;

    HICON icons[3];
    bool icon_owned[3];
    bool tray_added;
    HICON tray_icon_shown;
    wchar_t tray_tip_shown[128];
    bool have_tray_state;
    UINT msg_taskbar_created;
    HDEVNOTIFY dev_notify;
    HWINEVENTHOOK fg_hook;

    Config *config;
    Engine engine;
    bool paused;
    bool have_config_file;
    bool config_error;
    char config_error_msg[512];
    bool connected;
    PedalState prev_pedal;
    char fg_exe[EXE_NAME_MAX];

    bool reload_pending;
    uint64_t reload_at;
    uint64_t hid_retry_at;
    bool hid_rescan_now;
    bool fg_dirty;

    bool running;
    bool exit_requested;

    wchar_t config_path[APP_PATH_MAX];
    Watch watch;
} App;

static App g;

/* ---- logging helpers ---------------------------------------------------- */

static void log_wide(LogLevel level, const char *prefix, const wchar_t *w) {
    if (!log_level_enabled(log_get_level(), level)) {
        return;
    }
    char utf8[APP_PATH_MAX * 3];
    if (!utf16_to_utf8(w, utf8, (int)sizeof(utf8))) {
        snprintf(utf8, sizeof(utf8), "?");
    }
    log_msg(level, "%s%s", prefix, utf8);
}

/* ---- tray tooltip / icon / balloon -------------------------------------- */

static void append_w(wchar_t *dst, size_t cap, size_t *used, const wchar_t *src) {
    size_t n = wcslen(src);
    if (*used >= cap - 1) {
        return;
    }
    size_t avail = cap - 1 - *used;
    if (n > avail) {
        n = avail;
    }
    memcpy(dst + *used, src, n * sizeof(wchar_t));
    *used += n;
    dst[*used] = L'\0';
}

static void build_tray_tip(wchar_t *tip, size_t cap) {
    wchar_t line1[96];
    if (g.config_error) {
        swprintf(line1, 96, L"%ls - config error%ls", APP_NAME, g.paused ? L" (paused)" : L"");
    } else if (g.paused) {
        swprintf(line1, 96, L"%ls - paused", APP_NAME);
    } else if (!g.have_config_file) {
        swprintf(line1, 96, L"%ls - no config file", APP_NAME);
    } else {
        swprintf(line1, 96, L"%ls - running", APP_NAME);
    }

    wchar_t line2[320];
    if (g.config_error) {
        if (!utf8_to_utf16(g.config_error_msg, line2, 320)) {
            wcscpy(line2, L"invalid config (previous config kept)");
        }
    } else if (g.connected) {
        wcscpy(line2, L"Pedal connected");
    } else {
        wcscpy(line2, L"Pedal not found");
    }

    size_t used = 0;
    tip[0] = L'\0';
    append_w(tip, cap, &used, line1);
    if (used + 1 < cap - 1) {
        append_w(tip, cap, &used, L"\n");
        append_w(tip, cap, &used, line2);
    }
}

static HICON icon_for_state(int *index_out) {
    int idx = ICON_OK;
    if (g.config_error) {
        idx = ICON_ERROR;
    } else if (g.paused) {
        idx = ICON_PAUSED;
    }
    if (g.icons[idx] == NULL) {
        idx = ICON_OK;
    }
    if (index_out != NULL) {
        *index_out = idx;
    }
    return g.icons[idx];
}

static void fill_nid(NOTIFYICONDATAW *nid) {
    memset(nid, 0, sizeof(*nid));
    nid->cbSize = sizeof(*nid);
    nid->hWnd = g.hwnd;
    nid->uID = TRAY_ICON_ID;
}

static bool tray_add(void) {
    if (g.hwnd == NULL) {
        return false;
    }
    wchar_t tip[128];
    build_tray_tip(tip, 128);
    NOTIFYICONDATAW nid;
    fill_nid(&nid);
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_TRAY_ICON;
    nid.hIcon = icon_for_state(NULL);
    wcsncpy(nid.szTip, tip, 127);
    nid.szTip[127] = L'\0';

    if (!Shell_NotifyIconW(NIM_ADD, &nid)) {
        DWORD err = GetLastError();
        static bool logged_add_failure = false;
        if (!logged_add_failure) {
            log_warning("tray: Shell_NotifyIconW(NIM_ADD) failed: error %lu", (unsigned long)err);
            logged_add_failure = true;
        }
        g.tray_added = false;
        return false;
    }
    NOTIFYICONDATAW ver;
    fill_nid(&ver);
    ver.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &ver);

    g.tray_added = true;
    g.have_tray_state = false;
    return true;
}

static void tray_remove(void) {
    if (!g.tray_added || g.hwnd == NULL) {
        g.tray_added = false;
        return;
    }
    NOTIFYICONDATAW nid;
    fill_nid(&nid);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g.tray_added = false;
    g.have_tray_state = false;
}

/* Updates the icon and tooltip to reflect the current state. Adds the icon if
 * it is not present yet (e.g. Explorer was not ready at login). */
static void tray_apply_state(bool force) {
    if (g.hwnd == NULL) {
        return;
    }
    wchar_t tip[128];
    build_tray_tip(tip, 128);
    HICON want = icon_for_state(NULL);
    if (want == NULL) {
        return;
    }
    if (!g.tray_added) {
        (void)tray_add(); /* if this fails, NIM_MODIFY below may still find it */
    }
    if (!force && g.tray_added && g.have_tray_state && want == g.tray_icon_shown &&
        wcscmp(tip, g.tray_tip_shown) == 0) {
        return;
    }
    NOTIFYICONDATAW nid;
    fill_nid(&nid);
    nid.uFlags = NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.hIcon = want;
    wcsncpy(nid.szTip, tip, 127);
    nid.szTip[127] = L'\0';
    if (Shell_NotifyIconW(NIM_MODIFY, &nid)) {
        g.tray_added = true;
        g.tray_icon_shown = want;
        wcsncpy(g.tray_tip_shown, tip, 127);
        g.tray_tip_shown[127] = L'\0';
        g.have_tray_state = true;
    } else if (g.tray_added) {
        /* The icon may have vanished with an Explorer restart; re-add it. */
        g.tray_added = false;
        g.have_tray_state = false;
        if (tray_add()) {
            g.tray_icon_shown = want;
            wcsncpy(g.tray_tip_shown, tip, 127);
            g.tray_tip_shown[127] = L'\0';
            g.have_tray_state = true;
        }
    }
}

static void tray_balloon(const wchar_t *title, const wchar_t *text, DWORD flags) {
    if (!g.tray_added) {
        tray_apply_state(true);
        if (!g.tray_added) {
            /* Nothing to show a balloon on; icon and tooltip still carry state. */
            return;
        }
    }
    NOTIFYICONDATAW nid;
    fill_nid(&nid);
    nid.uFlags = NIF_INFO;
    wcsncpy(nid.szInfoTitle, title, 63);
    nid.szInfoTitle[63] = L'\0';
    wcsncpy(nid.szInfo, text, 255);
    nid.szInfo[255] = L'\0';
    nid.dwInfoFlags = flags | BALLOON_FLAGS_QUIET;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void balloon_from_utf8(const wchar_t *title, const char *utf8, DWORD flags) {
    wchar_t text[512];
    if (!utf8_to_utf16(utf8, text, 512)) {
        wcscpy(text, L"(error text unavailable)");
    }
    tray_balloon(title, text, flags);
}

static void show_config_error_dialog(void) {
    if (!g.config_error) {
        return;
    }
    wchar_t err[512];
    if (!utf8_to_utf16(g.config_error_msg, err, 512)) {
        wcscpy(err, L"(error text unavailable)");
    }
    wchar_t msg[1400];
    swprintf(msg, 1400,
             L"Config error:\n%ls\n\nThe previous valid configuration (or the built-in empty "
             L"default) stays active.\nFix the file and save it to reload automatically.",
             err);
    MessageBoxW(g.hwnd, msg, L"pedalgato - config error", MB_OK | MB_ICONWARNING);
}

/* ---- output dispatch ---------------------------------------------------- */

static void dispatch_outputs(const Output *outs, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char desc[256];
        engine_describe_output(&outs[i], desc, sizeof(desc));
        log_info("  -> %s", desc);
        switch (outs[i].kind) {
            case OUT_PRESS:
                inject_combo_down(&outs[i].combo);
                inject_combo_up(&outs[i].combo);
                break;
            case OUT_HOLD_START:
                inject_combo_down(&outs[i].combo);
                break;
            case OUT_HOLD_END:
                inject_combo_up(&outs[i].combo);
                break;
        }
    }
}

/* Drops every active hold timer, releases held keys and force-releases any
 * modifier this process still holds down. */
static void release_all_outputs(const char *why) {
    Output outs[ENGINE_MAX_OUTPUTS];
    size_t n = engine_release_all(&g.engine, outs);
    if (n > 0) {
        log_info("releasing held gestures (%s)", why);
    }
    dispatch_outputs(outs, n);
    uint32_t mods = inject_force_release_modifiers();
    if (mods > 0) {
        log_warning("force-released %lu modifier key(s) (%s)", (unsigned long)mods, why);
    }
}

static void pump_engine(uint64_t now) {
    Output outs[ENGINE_MAX_OUTPUTS];
    size_t n = engine_tick(&g.engine, now, outs);
    dispatch_outputs(outs, n);
}

/* ---- foreground tracking ------------------------------------------------ */

static void refresh_foreground(void) {
    char exe[EXE_NAME_MAX];
    if (!frontmost_exe_lower(exe, sizeof(exe))) {
        exe[0] = '\0';
    }
    if (strcmp(exe, g.fg_exe) != 0) {
        snprintf(g.fg_exe, sizeof(g.fg_exe), "%s", exe);
        log_debug("foreground: %s", g.fg_exe[0] != '\0' ? g.fg_exe : "(unknown)");
    }
}

/* Focus moved to another window: drop timers, release holds/modifiers, then
 * resolve the new foreground executable. The physical pedal state is kept, so
 * a pedal that is still down does not re-fire until pressed again. */
static void process_focus_change(void) {
    g.fg_dirty = false;
    release_all_outputs("foreground change");
    refresh_foreground();
}

static void CALLBACK fg_win_event_proc(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG id_object,
                                       LONG id_child, DWORD thread_id, DWORD event_time) {
    (void)hwnd;
    (void)id_object;
    (void)id_child;
    (void)thread_id;
    (void)event_time;
    if (hook != NULL && event == EVENT_SYSTEM_FOREGROUND) {
        g.fg_dirty = true;
    }
}

/* ---- starter config ----------------------------------------------------- */

typedef enum {
    STARTER_CREATED,
    STARTER_EXISTED,
    STARTER_FAILED
} StarterResult;

/* Writes the built-in starter config (src/default_config.ini, embedded as an
 * RCDATA resource) to path using CREATE_NEW, so an existing file is never
 * touched. LF line endings are converted to CRLF for Windows editors. */
static StarterResult write_starter_config(const wchar_t *path, char *err, size_t err_cap) {
    err[0] = '\0';
    HRSRC res = FindResourceW(g.inst, MAKEINTRESOURCEW(IDR_DEFAULT_CONFIG), RT_RCDATA);
    if (res == NULL) {
        snprintf(err, err_cap, "starter config resource is missing (error %lu)",
                 (unsigned long)GetLastError());
        return STARTER_FAILED;
    }
    DWORD size = SizeofResource(g.inst, res);
    HGLOBAL loaded = LoadResource(g.inst, res);
    const unsigned char *data =
        loaded != NULL ? (const unsigned char *)LockResource(loaded) : NULL;
    if (data == NULL || size == 0) {
        snprintf(err, err_cap, "cannot read starter config resource (error %lu)",
                 (unsigned long)GetLastError());
        return STARTER_FAILED;
    }

    HANDLE file =
        CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS) {
            return STARTER_EXISTED; /* someone else got there first; leave it alone */
        }
        char text[200];
        win_error_text(e, text, sizeof(text));
        snprintf(err, err_cap, "cannot create config file: %s (error %lu)", text, (unsigned long)e);
        return STARTER_FAILED;
    }

    bool ok = true;
    DWORD e = 0;
    char out[2048];
    size_t used = 0;
    for (DWORD i = 0; i < size && ok; i++) {
        unsigned char c = data[i];
        if (c == '\n' && (i == 0 || data[i - 1] != '\r')) {
            out[used++] = '\r';
        }
        out[used++] = (char)c;
        if (used >= sizeof(out) - 2) {
            DWORD written = 0;
            if (!WriteFile(file, out, (DWORD)used, &written, NULL) || written != (DWORD)used) {
                e = GetLastError();
                ok = false;
            }
            used = 0;
        }
    }
    if (ok && used > 0) {
        DWORD written = 0;
        if (!WriteFile(file, out, (DWORD)used, &written, NULL) || written != (DWORD)used) {
            e = GetLastError();
            ok = false;
        }
    }
    if (ok) {
        FlushFileBuffers(file);
    }
    CloseHandle(file);
    if (!ok) {
        /* Never leave a truncated starter behind; a missing file simply
         * counts as "pedals disabled" and is retried on the next start. */
        DeleteFileW(path);
        char text[200];
        win_error_text(e, text, sizeof(text));
        snprintf(err, err_cap, "cannot write config file: %s (error %lu)", text, (unsigned long)e);
        return STARTER_FAILED;
    }
    return STARTER_CREATED;
}

/* ---- config loading / hot reload ---------------------------------------- */

static bool load_config_file(const wchar_t *path, Config **out, bool *missing, char *err,
                             size_t err_cap) {
    *out = NULL;
    *missing = false;
    err[0] = '\0';

    char base_utf8[APP_PATH_MAX * 3];
    if (!utf16_to_utf8(path_basename_w(path), base_utf8, (int)sizeof(base_utf8))) {
        snprintf(base_utf8, sizeof(base_utf8), "config.ini");
    }

    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD open_err = GetLastError();
        if (open_err == ERROR_FILE_NOT_FOUND || open_err == ERROR_PATH_NOT_FOUND) {
            *missing = true;
            return true;
        }
        char text[200];
        win_error_text(open_err, text, sizeof(text));
        snprintf(err, err_cap, "%s: cannot open file: %s (error %lu)", base_utf8, text,
                 (unsigned long)open_err);
        return false;
    }

    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0) {
        DWORD e = GetLastError();
        CloseHandle(h);
        snprintf(err, err_cap, "%s: cannot determine file size (error %lu)", base_utf8,
                 (unsigned long)e);
        return false;
    }
    if ((uint64_t)size.QuadPart > CONFIG_MAX_BYTES) {
        CloseHandle(h);
        snprintf(err, err_cap, "%s: file is too large (limit %u bytes)", base_utf8,
                 CONFIG_MAX_BYTES);
        return false;
    }

    size_t want = (size_t)size.QuadPart;
    char *buf = (char *)malloc(want + 1);
    if (buf == NULL) {
        CloseHandle(h);
        snprintf(err, err_cap, "%s: out of memory reading file", base_utf8);
        return false;
    }
    size_t got_total = 0;
    bool read_ok = true;
    while (got_total < want) {
        DWORD chunk = 0;
        DWORD ask = (DWORD)((want - got_total) > 0x100000u ? 0x100000u : (want - got_total));
        if (!ReadFile(h, buf + got_total, ask, &chunk, NULL)) {
            char text[200];
            DWORD e = GetLastError();
            win_error_text(e, text, sizeof(text));
            snprintf(err, err_cap, "%s: read failed: %s (error %lu)", base_utf8, text,
                     (unsigned long)e);
            read_ok = false;
            break;
        }
        if (chunk == 0) {
            break;
        }
        got_total += chunk;
    }
    CloseHandle(h);
    if (!read_ok) {
        free(buf);
        return false;
    }
    buf[got_total] = '\0';

    char parse_err[384];
    parse_err[0] = '\0';
    Config *cfg = config_parse(buf, got_total, parse_err, sizeof(parse_err));
    free(buf);
    if (cfg == NULL) {
        snprintf(err, err_cap, "%s: %s", base_utf8, parse_err);
        return false;
    }
    *out = cfg;
    return true;
}

static void schedule_reload(void) {
    g.reload_pending = true;
    g.reload_at = now_ms() + CONFIG_DEBOUNCE_MS;
    log_debug("config change detected; reload in %u ms", (unsigned)CONFIG_DEBOUNCE_MS);
}

static void do_reload(bool startup, bool manual) {
    bool was_error = g.config_error;

    if (!startup) {
        /* Clear active hold timers and stuck modifiers before swapping. */
        release_all_outputs("config reload");
    }

    Config *staging = NULL;
    bool missing = false;
    char err[512];
    bool ok = load_config_file(g.config_path, &staging, &missing, err, sizeof(err));
    if (ok && missing) {
        staging = config_empty();
        if (staging == NULL) {
            ok = false;
            snprintf(err, sizeof(err), "out of memory");
        }
    }

    if (!ok) {
        /* Keep the last valid config. */
        g.config_error = true;
        snprintf(g.config_error_msg, sizeof(g.config_error_msg), "%s", err);
        log_error("config error (keeping previous config): %s", err);
        if (!startup) {
            refresh_foreground(); /* re-resolve the active foreground */
        }
        tray_apply_state(true);
        wchar_t title[64];
        swprintf(title, 64, L"%ls - config error", APP_NAME);
        balloon_from_utf8(title, g.config_error_msg, NIIF_WARNING);
        return;
    }

    Config *old = g.config;
    LogLevel previous_level = log_get_level();
    g.config = staging;
    config_free(old);
    g.have_config_file = !missing;
    g.config_error = false;
    g.config_error_msg[0] = '\0';

    LogLevel new_level = g.config->debug_level;
    log_set_level(new_level);
    if (new_level != previous_level) {
        /* Confirm the change at a severity the new level permits, so switching
         * to a quieter level does not look like the daemon went silent. */
        LogLevel note_level = new_level <= LOG_LEVEL_INFO ? LOG_LEVEL_INFO : new_level;
        log_msg(note_level, "log level set to %s", log_level_name(new_level));
    }

    if (missing) {
        log_wide(LOG_LEVEL_WARNING, "config not found at ", g.config_path);
        log_warning(
            "pedals do nothing until the file exists (restart pedalgato to write a fresh starter)");
    } else {
        log_info("config loaded (%u app profile(s))", (unsigned)g.config->app_count);
    }
    if (!startup) {
        refresh_foreground();
    }
    tray_apply_state(true);

    if (manual || (!startup && was_error)) {
        if (missing) {
            tray_balloon(APP_NAME, L"Config file not found; pedals are disabled.", NIIF_INFO);
        } else if (was_error) {
            tray_balloon(APP_NAME, L"Config reloaded; the previous error is cleared.", NIIF_INFO);
        } else {
            tray_balloon(APP_NAME, L"Config reloaded.", NIIF_INFO);
        }
    }
}

/* ---- pedal events ------------------------------------------------------- */

static void edge_down(Pedal pedal, uint64_t now) {
    if (g.paused) {
        return;
    }
    if (g.fg_exe[0] != '\0') {
        log_info("%s down in %s", pedal_name(pedal), g.fg_exe);
    } else {
        log_info("%s down", pedal_name(pedal));
    }
    if (g.fg_hook == NULL) {
        refresh_foreground(); /* hook unavailable: fall back to a live lookup */
    }
    const char *label = NULL;
    const Binding *binding =
        config_resolve(g.config, pedal, g.fg_exe[0] != '\0' ? g.fg_exe : NULL, &label);
    Output outs[ENGINE_MAX_OUTPUTS];
    size_t n = engine_down(&g.engine, pedal, binding, label, now, outs);
    dispatch_outputs(outs, n);
}

static void edge_up(Pedal pedal, uint64_t now) {
    if (g.paused) {
        return;
    }
    log_info("%s up", pedal_name(pedal));
    Output outs[ENGINE_MAX_OUTPUTS];
    size_t n = engine_up(&g.engine, pedal, now, outs);
    dispatch_outputs(outs, n);
}

static void on_hid_state(const PedalState *state) {
    if (g.fg_dirty) {
        process_focus_change();
    } else {
        /* A foreground WinEvent message may still be queued behind this HID
         * event. If the executable already changed, treat it as a focus
         * transition now so the new app's bindings are used for this report. */
        char before[EXE_NAME_MAX];
        snprintf(before, sizeof(before), "%s", g.fg_exe);
        refresh_foreground();
        if (strcmp(before, g.fg_exe) != 0) {
            release_all_outputs("foreground change");
        }
    }
    pump_engine(now_ms());
    bool changed = false;
    for (int i = 0; i < PEDAL_COUNT; i++) {
        bool was = g.prev_pedal.pressed[i];
        bool now = state->pressed[i];
        g.prev_pedal.pressed[i] = now;
        if (was != now) {
            changed = true;
        }
        if (!was && now) {
            edge_down((Pedal)i, now_ms());
        } else if (was && !now) {
            edge_up((Pedal)i, now_ms());
        }
    }
    if (changed) {
        log_debug("pedal state: left=%s center=%s right=%s",
                  state->pressed[PEDAL_LEFT] ? "down" : "up",
                  state->pressed[PEDAL_CENTER] ? "down" : "up",
                  state->pressed[PEDAL_RIGHT] ? "down" : "up");
    }
}

static void on_hid_connected(void) {
    if (g.connected) {
        log_info("pedal reconnected");
    } else {
        log_info("pedal connected");
    }
    /* New handles may belong to a different device instance: drop any state
     * tied to the old one. */
    release_all_outputs("pedal connection changed");
    memset(&g.prev_pedal, 0, sizeof(g.prev_pedal));
    g.connected = true;
    tray_apply_state(true);
}

static void on_hid_disconnected(const char *reason) {
    log_warning("pedal unavailable: %s", reason);
    g.connected = false;
    memset(&g.prev_pedal, 0, sizeof(g.prev_pedal));
    release_all_outputs("pedal disconnected");
    g.hid_retry_at = now_ms() + HID_RETRY_MS;
    tray_apply_state(true);
}

/* ---- tray menu / commands ----------------------------------------------- */

static void toggle_pause(void) {
    if (!g.paused) {
        /* Release everything while still "running" so releases are emitted. */
        release_all_outputs("pause");
        g.paused = true;
        log_info("paused");
    } else {
        g.paused = false;
        log_info("resumed");
        refresh_foreground();
    }
    tray_apply_state(true);
}

static void handle_command(UINT id) {
    switch (id) {
        case IDM_RELOAD:
            log_info("manual reload requested");
            do_reload(false, true);
            break;
        case IDM_PAUSE:
            toggle_pause();
            break;
        case IDM_EXIT:
            log_info("exit requested from tray menu");
            g.exit_requested = true;
            g.running = false;
            PostQuitMessage(0);
            break;
        default:
            break;
    }
}

static void show_tray_menu(int x, int y) {
    HMENU menu = CreatePopupMenu();
    if (menu == NULL) {
        return;
    }
    AppendMenuW(menu, MF_STRING, IDM_RELOAD, L"Reload Config");
    AppendMenuW(menu, MF_STRING, IDM_PAUSE, g.paused ? L"Resume" : L"Pause");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Exit");
    SetMenuDefaultItem(menu, IDM_RELOAD, FALSE);

    /* Required so the menu closes when clicking elsewhere. */
    SetForegroundWindow(g.hwnd);
    UINT cmd = (UINT)TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, x, y, 0,
                                   g.hwnd, NULL);
    PostMessageW(g.hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (cmd != 0) {
        handle_command(cmd);
    }
}

static bool wcs_contains_ci(const wchar_t *hay, const wchar_t *needle) {
    size_t n = wcslen(needle);
    if (n == 0) {
        return true;
    }
    for (const wchar_t *p = hay; *p != L'\0'; p++) {
        size_t i = 0;
        while (i < n && p[i] != L'\0') {
            wchar_t a = p[i];
            wchar_t b = needle[i];
            if (a >= L'A' && a <= L'Z') {
                a = (wchar_t)(a - L'A' + L'a');
            }
            if (b >= L'A' && b <= L'Z') {
                b = (wchar_t)(b - L'A' + L'a');
            }
            if (a != b) {
                break;
            }
            i++;
        }
        if (i == n) {
            return true;
        }
    }
    return false;
}

static bool device_name_is_pedal(const wchar_t *name) {
    /* HID interface paths look like \\?\hid#vid_0fd9&pid_0086#... */
    return wcs_contains_ci(name, L"vid_0fd9") && wcs_contains_ci(name, L"pid_0086");
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g.msg_taskbar_created && msg != 0) {
        log_info("taskbar recreated; re-adding tray icon");
        g.tray_added = false;
        g.have_tray_state = false;
        tray_apply_state(true);
        return 0;
    }

    switch (msg) {
        case WM_TRAY_ICON: {
            UINT ev = LOWORD(lp);
            if (ev == WM_CONTEXTMENU || ev == WM_RBUTTONUP) {
                POINT pt;
                pt.x = GET_X_LPARAM(wp);
                pt.y = GET_Y_LPARAM(wp);
                if (ev == WM_RBUTTONUP && (pt.x == 0 && pt.y == 0)) {
                    GetCursorPos(&pt);
                }
                show_tray_menu(pt.x, pt.y);
            } else if (ev == NIN_BALLOONUSERCLICK) {
                show_config_error_dialog();
            }
            if (ev == NIN_SELECT || ev == NIN_KEYSELECT) {
                /* Left click: quietly refresh the tooltip; no action needed. */
                tray_apply_state(false);
            }
            return 0;
        }
        case WM_COMMAND:
            handle_command((UINT)LOWORD(wp));
            return 0;
        case WM_DEVICECHANGE: {
            if (wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) {
                const DEV_BROADCAST_HDR *hdr = (const DEV_BROADCAST_HDR *)lp;
                if (hdr != NULL && hdr->dbch_devicetype == DBT_DEVTYP_DEVICEINTERFACE) {
                    const DEV_BROADCAST_DEVICEINTERFACE_W *di =
                        (const DEV_BROADCAST_DEVICEINTERFACE_W *)hdr;
                    if (device_name_is_pedal(di->dbcc_name)) {
                        g.hid_rescan_now = true;
                    }
                }
            }
            return TRUE;
        }
        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_ENDSESSION:
            if (wp != 0) {
                g.exit_requested = true;
                g.running = false;
                PostQuitMessage(0);
            }
            return 0;
        case WM_CLOSE:
            g.exit_requested = true;
            g.running = false;
            PostQuitMessage(0);
            return 0;
        case WM_DESTROY:
            g.hwnd = NULL;
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ---- event loop --------------------------------------------------------- */

static void drain_messages(void) {
    MSG msg;
    while (g.running && PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            g.exit_requested = true;
            g.running = false;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

static void pump_timers(void) {
    if (g.fg_dirty) {
        process_focus_change();
    }
    pump_engine(now_ms());

    if (g.hid_rescan_now) {
        g.hid_rescan_now = false;
        hid_rescan();
        if (!g.connected) {
            g.hid_retry_at = now_ms() + HID_RETRY_MS;
        }
    } else if (!g.connected && now_ms() >= g.hid_retry_at) {
        hid_rescan();
        if (!g.connected) {
            g.hid_retry_at = now_ms() + HID_RETRY_MS;
        }
    }

    if (g.reload_pending && now_ms() >= g.reload_at) {
        g.reload_pending = false;
        do_reload(false, false);
    }

    bool watch_changed = false;
    watch_tick(&g.watch, now_ms(), &watch_changed);
    if (watch_changed) {
        schedule_reload();
    }
}

static DWORD compute_timeout_ms(uint64_t now) {
    if (g.hid_rescan_now || g.fg_dirty) {
        return 0;
    }
    uint64_t next = UINT64_MAX;
    uint64_t dl = 0;
    if (engine_next_deadline(&g.engine, &dl) && dl < next) {
        next = dl;
    }
    if (g.reload_pending && g.reload_at < next) {
        next = g.reload_at;
    }
    if (!g.connected && g.hid_retry_at < next) {
        next = g.hid_retry_at;
    }
    if (watch_next_deadline(&g.watch, &dl) && dl < next) {
        next = dl;
    }
    if (next == UINT64_MAX) {
        return INFINITE;
    }
    if (next <= now) {
        return 0;
    }
    uint64_t diff = next - now;
    if (diff > 0x7FFFFFFFu) {
        return 0x7FFFFFFFu;
    }
    return (DWORD)diff;
}

static void run_loop(void) {
    g.running = true;
    while (g.running && !g.exit_requested) {
        pump_timers();
        if (g.exit_requested) {
            break;
        }

        HANDLE handles[16];
        int hn = 0;
        hn += hid_collect_handles(handles + hn, 16 - hn);
        hn += watch_collect_handles(&g.watch, handles + hn, 16 - hn);
        if (hn > 16) {
            hn = 16;
        }
        DWORD timeout = compute_timeout_ms(now_ms());
        DWORD w = MsgWaitForMultipleObjectsEx((DWORD)hn, hn > 0 ? handles : NULL, timeout,
                                              QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (w == WAIT_OBJECT_0 + (DWORD)hn) {
            drain_messages();
        } else if (w >= WAIT_OBJECT_0 && w < WAIT_OBJECT_0 + (DWORD)hn) {
            HANDLE h = handles[w - WAIT_OBJECT_0];
            if (h == g.watch.event) {
                bool changed = false;
                watch_on_signal(&g.watch, &changed);
                if (changed) {
                    schedule_reload();
                }
            } else {
                hid_handle_signal(h);
            }
        } else if (w == WAIT_TIMEOUT) {
            /* Timers are serviced at the top of the loop. */
        } else if (w == WAIT_FAILED) {
            DWORD err = GetLastError();
            log_error("MsgWaitForMultipleObjectsEx failed: error %lu", (unsigned long)err);
            Sleep(50);
        }
    }
}

/* ---- startup / shutdown ------------------------------------------------- */

static bool load_icons(void) {
    int cx = GetSystemMetrics(SM_CXSMICON);
    int cy = GetSystemMetrics(SM_CYSMICON);
    if (cx <= 0) {
        cx = 16;
    }
    if (cy <= 0) {
        cy = 16;
    }
    struct {
        int id;
        IconKind kind;
    } items[3] = {{IDI_PEDAL_APP, ICON_OK},
                  {IDI_PEDAL_PAUSED, ICON_PAUSED},
                  {IDI_PEDAL_ERROR, ICON_ERROR}};
    for (int i = 0; i < 3; i++) {
        HICON icon = (HICON)LoadImageW(g.inst, MAKEINTRESOURCEW(items[i].id), IMAGE_ICON, cx, cy,
                                       LR_DEFAULTCOLOR);
        g.icons[items[i].kind] = icon;
        g.icon_owned[items[i].kind] = icon != NULL;
    }
    if (g.icons[ICON_OK] == NULL) {
        g.icons[ICON_OK] = LoadIconW(NULL, IDI_APPLICATION);
        g.icon_owned[ICON_OK] = false;
    }
    return g.icons[ICON_OK] != NULL;
}

static void destroy_icons(void) {
    for (int i = 0; i < 3; i++) {
        if (g.icons[i] != NULL && g.icon_owned[i]) {
            DestroyIcon(g.icons[i]);
        }
        g.icons[i] = NULL;
        g.icon_owned[i] = false;
    }
}

static bool default_config_path(wchar_t *out, size_t cap) {
    const wchar_t *env = _wgetenv(L"PEDALGATO_CONFIG");
    if (env != NULL && env[0] != L'\0') {
        wcsncpy(out, env, cap - 1);
        out[cap - 1] = L'\0';
        return true;
    }
    wchar_t appdata[APP_PATH_MAX];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, APP_PATH_MAX);
    if (n == 0 || n >= APP_PATH_MAX) {
        return false;
    }
    swprintf(out, cap, L"%ls\\pedalgato\\config.ini", appdata);
    return true;
}

static bool default_log_path(wchar_t *out, size_t cap) {
    const wchar_t *env = _wgetenv(L"PEDALGATO_LOG");
    if (env != NULL && env[0] != L'\0') {
        wcsncpy(out, env, cap - 1);
        out[cap - 1] = L'\0';
        return true;
    }
    wchar_t base[APP_PATH_MAX];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, APP_PATH_MAX);
    if (n == 0 || n >= APP_PATH_MAX) {
        n = GetEnvironmentVariableW(L"TEMP", base, APP_PATH_MAX);
        if (n == 0 || n >= APP_PATH_MAX) {
            return false;
        }
    }
    swprintf(out, cap, L"%ls\\pedalgato\\pedalgato.log", base);
    return true;
}

static void show_help(void) {
    const wchar_t *help =
        L"pedalgato " APP_VERSION_W L" - Elgato Stream Deck Pedal key driver\n"
        L"\n"
        L"Usage: pedalgato.exe [options]\n"
        L"\n"
        L"Options:\n"
        L"  -c, --config <path>   Config file (default: %APPDATA%\\pedalgato\\config.ini)\n"
        L"      --log <path>      Log file (default: %LOCALAPPDATA%\\pedalgato\\pedalgato.log)\n"
        L"      --no-log          Disable file logging\n"
        L"  -h, --help            Show this help\n"
        L"      --version         Show version\n"
        L"\n"
        L"pedalgato runs in the notification area. Right-click its icon for\n"
        L"Reload Config, Pause/Resume and Exit. If the config file does not\n"
        L"exist when pedalgato starts, a starter config is written there and\n"
        L"a toast offers to open its folder. Edits to the config file are\n"
        L"picked up automatically when saved; if a save is invalid, the last\n"
        L"good config stays active and the tray icon turns red.\n";
    MessageBoxW(NULL, help, L"pedalgato", MB_OK | MB_ICONINFORMATION);
}

static bool arg_equals(const wchar_t *arg, const wchar_t *lit) {
    return wcscmp(arg, lit) == 0;
}

static bool arg_starts(const wchar_t *arg, const wchar_t *prefix, const wchar_t **rest) {
    size_t n = wcslen(prefix);
    if (wcsncmp(arg, prefix, n) == 0) {
        *rest = arg + n;
        return true;
    }
    return false;
}

/* Returns false if the process should exit immediately (help/version/bad arg). */
static bool parse_args(int argc, wchar_t **argv, wchar_t *config_path, wchar_t *log_path,
                       bool *log_enabled, bool *early_exit) {
    *early_exit = false;
    *log_enabled = true;
    bool have_config = false;
    bool have_log = false;

    for (int i = 1; i < argc; i++) {
        const wchar_t *arg = argv[i];
        const wchar_t *rest = NULL;
        if (arg_equals(arg, L"-h") || arg_equals(arg, L"--help") || arg_equals(arg, L"/?")) {
            show_help();
            *early_exit = true;
            return true;
        }
        if (arg_equals(arg, L"--version") || arg_equals(arg, L"-V")) {
            MessageBoxW(NULL, L"pedalgato " APP_VERSION_W, L"pedalgato", MB_OK | MB_ICONINFORMATION);
            *early_exit = true;
            return true;
        }
        if (arg_equals(arg, L"-c") || arg_equals(arg, L"--config")) {
            if (i + 1 >= argc || argv[i + 1][0] == L'\0') {
                MessageBoxW(NULL, L"--config needs a file path.", L"pedalgato",
                            MB_OK | MB_ICONERROR);
                return false;
            }
            wcsncpy(config_path, argv[++i], APP_PATH_MAX - 1);
            config_path[APP_PATH_MAX - 1] = L'\0';
            have_config = true;
            continue;
        }
        if (arg_starts(arg, L"--config=", &rest)) {
            if (rest[0] == L'\0') {
                MessageBoxW(NULL, L"--config needs a file path.", L"pedalgato",
                            MB_OK | MB_ICONERROR);
                return false;
            }
            wcsncpy(config_path, rest, APP_PATH_MAX - 1);
            config_path[APP_PATH_MAX - 1] = L'\0';
            have_config = true;
            continue;
        }
        if (arg_equals(arg, L"--log")) {
            if (i + 1 >= argc || argv[i + 1][0] == L'\0') {
                MessageBoxW(NULL, L"--log needs a file path.", L"pedalgato", MB_OK | MB_ICONERROR);
                return false;
            }
            wcsncpy(log_path, argv[++i], APP_PATH_MAX - 1);
            log_path[APP_PATH_MAX - 1] = L'\0';
            have_log = true;
            continue;
        }
        if (arg_starts(arg, L"--log=", &rest)) {
            if (rest[0] == L'\0') {
                MessageBoxW(NULL, L"--log needs a file path.", L"pedalgato", MB_OK | MB_ICONERROR);
                return false;
            }
            wcsncpy(log_path, rest, APP_PATH_MAX - 1);
            log_path[APP_PATH_MAX - 1] = L'\0';
            have_log = true;
            continue;
        }
        if (arg_equals(arg, L"--no-log")) {
            *log_enabled = false;
            continue;
        }
        wchar_t msg[600];
        swprintf(msg, 600,
                 L"Unknown option: %ls\n\nUse --help for usage. (If you meant a config path, "
                 L"pass it as: --config <path>.)",
                 arg);
        MessageBoxW(NULL, msg, L"pedalgato", MB_OK | MB_ICONERROR);
        return false;
    }

    if (!have_config && !default_config_path(config_path, APP_PATH_MAX)) {
        MessageBoxW(NULL, L"Cannot determine the config path (APPDATA is not set).",
                    L"pedalgato", MB_OK | MB_ICONERROR);
        return false;
    }
    if (*log_enabled && !have_log && !default_log_path(log_path, APP_PATH_MAX)) {
        *log_enabled = false;
    }
    return true;
}

static bool make_absolute(const wchar_t *in, wchar_t *out, size_t cap) {
    DWORD n = GetFullPathNameW(in, (DWORD)cap, out, NULL);
    return n > 0 && n < cap;
}

static void fatal_box(const wchar_t *what, DWORD err) {
    char text[256];
    win_error_text(err, text, sizeof(text));
    wchar_t wtext[256];
    if (!utf8_to_utf16(text, wtext, 256)) {
        wtext[0] = L'\0';
    }
    wchar_t msg[600];
    swprintf(msg, 600, L"%ls failed:\n%ls (error %lu)", what, wtext, (unsigned long)err);
    MessageBoxW(NULL, msg, L"pedalgato", MB_OK | MB_ICONERROR);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE prev_instance, PWSTR command_line, int show_cmd) {
    (void)prev_instance;
    (void)command_line;
    (void)show_cmd;

    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv == NULL) {
        return 2;
    }
    wchar_t config_arg[APP_PATH_MAX];
    wchar_t log_arg[APP_PATH_MAX];
    bool log_enabled = true;
    bool early_exit = false;
    memset(config_arg, 0, sizeof(config_arg));
    memset(log_arg, 0, sizeof(log_arg));
    bool args_ok = parse_args(argc, argv, config_arg, log_arg, &log_enabled, &early_exit);
    LocalFree(argv);
    if (!args_ok) {
        return 2;
    }
    if (early_exit) {
        return 0;
    }

    /* One instance per session. */
    g.mutex = CreateMutexW(NULL, TRUE, L"Local\\pedalgato-singleton");
    if (g.mutex == NULL) {
        fatal_box(L"CreateMutexW", GetLastError());
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(NULL,
                    L"pedalgato is already running.\nLook for its icon in the notification area.",
                    L"pedalgato", MB_OK | MB_ICONINFORMATION);
        CloseHandle(g.mutex);
        return 0;
    }

    g.inst = instance;

    if (!make_absolute(config_arg, g.config_path, APP_PATH_MAX)) {
        wcsncpy(g.config_path, config_arg, APP_PATH_MAX - 1);
        g.config_path[APP_PATH_MAX - 1] = L'\0';
    }
    if (log_enabled) {
        wchar_t log_full[APP_PATH_MAX];
        if (make_absolute(log_arg, log_full, APP_PATH_MAX)) {
            log_open(log_full);
        } else {
            log_open(log_arg);
        }
    }
    log_info("pedalgato %s starting (pid %lu)", APP_VERSION, (unsigned long)GetCurrentProcessId());
    log_wide(LOG_LEVEL_INFO, "config: ", g.config_path);

    bool starter_created = false;
    if (!ensure_parent_directories(g.config_path)) {
        log_warning("could not create the config directory; will keep retrying");
    } else {
        /* First run (or a --config path that does not exist yet): create a
         * starter file instead of starting with no configuration at all. */
        char starter_err[256];
        StarterResult sr = write_starter_config(g.config_path, starter_err, sizeof(starter_err));
        if (sr == STARTER_CREATED) {
            starter_created = true;
            log_wide(LOG_LEVEL_INFO, "config not found; wrote starter config to ", g.config_path);
        } else if (sr == STARTER_FAILED) {
            log_warning("could not create a starter config: %s", starter_err);
        }
    }

    /* Hidden top-level window: receives tray callbacks, device notifications
     * and the TaskbarCreated broadcast. Never shown. */
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = instance;
    wc.lpszClassName = WINDOW_CLASS;
    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        DWORD err = GetLastError();
        log_error("RegisterClassExW failed: error %lu", (unsigned long)err);
        fatal_box(L"RegisterClassExW", err);
        log_close();
        return 1;
    }
    g.hwnd = CreateWindowExW(0, WINDOW_CLASS, APP_NAME, WS_OVERLAPPED, 0, 0, 0, 0, NULL, NULL,
                             instance, NULL);
    if (g.hwnd == NULL) {
        DWORD err = GetLastError();
        log_error("CreateWindowExW failed: error %lu", (unsigned long)err);
        fatal_box(L"CreateWindowExW", err);
        log_close();
        return 1;
    }
    g.msg_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");

    if (!load_icons()) {
        log_warning("could not load tray icons");
    }

    DEV_BROADCAST_DEVICEINTERFACE_W filter;
    memset(&filter, 0, sizeof(filter));
    filter.dbcc_size = sizeof(filter);
    filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    filter.dbcc_classguid = GUID_DEVINTERFACE_HID;
    g.dev_notify = RegisterDeviceNotificationW(g.hwnd, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
    if (g.dev_notify == NULL) {
        log_warning("RegisterDeviceNotificationW failed: error %lu",
                   (unsigned long)GetLastError());
    }

    g.fg_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL,
                                fg_win_event_proc, 0, 0,
                                WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    if (g.fg_hook == NULL) {
        log_warning("SetWinEventHook failed: error %lu", (unsigned long)GetLastError());
    }

    g.config = config_empty();
    if (g.config == NULL) {
        log_error("out of memory");
        return 1;
    }
    engine_init(&g.engine);
    memset(&g.prev_pedal, 0, sizeof(g.prev_pedal));

    /* Start watching before the initial parse so edits made during startup
     * are not lost. */
    watch_init(&g.watch, g.config_path);
    bool early_watch_change = false;
    watch_tick(&g.watch, now_ms(), &early_watch_change);

    refresh_foreground();
    do_reload(true, false);

    HidCallbacks hid_cb;
    hid_cb.on_connected = on_hid_connected;
    hid_cb.on_disconnected = on_hid_disconnected;
    hid_cb.on_state = on_hid_state;
    hid_set_callbacks(&hid_cb);
    if (hid_rescan()) {
        g.connected = true;
    } else {
        g.connected = false;
        g.hid_retry_at = now_ms() + HID_RETRY_MS;
        log_info("pedal not found; waiting for it to be connected");
        tray_apply_state(true);
    }
    if (early_watch_change) {
        schedule_reload();
    }

    /* Give pages touched only during startup back to the OS. */
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
    log_info("ready");

    /* First run: tell the user a starter config was written and offer to show
     * it in Explorer. Shown after "ready" so the tray icon already exists. */
    if (starter_created) {
        toast_show_starter(g.config_path);
    }

    run_loop();

    /* Shutdown: release any held keys first, then remove every OS resource. */
    toast_close();
    release_all_outputs("shutdown");
    watch_close(&g.watch);
    hid_shutdown();
    if (g.fg_hook != NULL) {
        UnhookWinEvent(g.fg_hook);
        g.fg_hook = NULL;
    }
    if (g.dev_notify != NULL) {
        UnregisterDeviceNotification(g.dev_notify);
        g.dev_notify = NULL;
    }
    tray_remove();
    if (g.hwnd != NULL) {
        DestroyWindow(g.hwnd);
        g.hwnd = NULL;
    }
    destroy_icons();
    config_free(g.config);
    g.config = NULL;
    log_info("shutting down");
    log_close();
    if (g.mutex != NULL) {
        CloseHandle(g.mutex);
        g.mutex = NULL;
    }
    return 0;
}
