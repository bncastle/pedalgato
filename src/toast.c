#include "toast.h"

#include "resource.h"
#include "util.h"

#include <shellapi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define TOAST_CLASS L"PedalgatoToast"
#define TOAST_TIMER_ID 1u
#define TOAST_ID_OPEN 101
#define TOAST_ID_DISMISS 102

/* The timer ticks once a second. The toast goes away after 15 ticks unless
 * the pointer rests inside it, and in any case after 45 ticks. */
#define TOAST_AUTO_DISMISS_TICKS 15
#define TOAST_MAX_TICKS 45

static const wchar_t TOAST_TITLE[] = L"Starter config created";
static const wchar_t TOAST_MESSAGE[] = L"No config file was found, so pedalgato created one:";
static const wchar_t TOAST_NOTE[] = L"Edit it and save: changes are picked up automatically.";
static const wchar_t TOAST_OPEN[] = L"Open folder";
static const wchar_t TOAST_DISMISS[] = L"Dismiss";

typedef struct {
    HWND hwnd;
    HWND btn_open;
    HWND btn_dismiss;
    HINSTANCE inst;
    int dpi;

    HFONT font_title;
    HFONT font_body;
    HFONT font_small;
    HFONT font_button;
    HICON icon;
    HBRUSH brush_bg;
    HBRUSH brush_border;
    HBRUSH brush_accent;
    HBRUSH brush_accent_down;
    HBRUSH brush_soft_down;
    HPEN pen_border;
    HPEN pen_accent;
    HPEN pen_accent_down;
    COLORREF color_text;
    COLORREF color_secondary;

    int width;
    int height;
    int icon_x;
    int icon_y;
    int icon_sz;
    int radius;
    RECT rc_title;
    RECT rc_msg;
    RECT rc_path;
    RECT rc_note;
    RECT rc_btn_open;
    RECT rc_btn_dismiss;

    wchar_t config_path[APP_PATH_MAX];
    wchar_t path_display[APP_PATH_MAX * 2 + 8];
    int ticks;
} Toast;

static Toast g_toast;
static bool g_class_registered;

static int S(int v) {
    return MulDiv(v, g_toast.dpi > 0 ? g_toast.dpi : 96, 96);
}

static bool apps_use_light_theme(void) {
    DWORD value = 1;
    DWORD size = (DWORD)sizeof(value);
    DWORD type = 0;
    LONG rc = RegGetValueW(HKEY_CURRENT_USER,
                           L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                           L"AppsUseLightTheme", RRF_RT_REG_DWORD, &type, &value, &size);
    if (rc == ERROR_SUCCESS) {
        return value != 0;
    }
    return true;
}

/* Creates a GDI object set for the current theme/DPI. Any failure leaves the
 * already-created handles for toast_free_gdi() to clean up. */
static bool toast_create_gdi(void) {
    bool light = apps_use_light_theme();
    COLORREF bg = light ? RGB(250, 250, 250) : RGB(32, 32, 32);
    COLORREF border = light ? RGB(210, 210, 210) : RGB(72, 72, 72);
    g_toast.color_text = light ? RGB(26, 26, 26) : RGB(243, 243, 243);
    g_toast.color_secondary = light ? RGB(96, 96, 96) : RGB(176, 176, 176);
    COLORREF accent = RGB(37, 99, 235);
    COLORREF accent_down = RGB(29, 78, 216);
    COLORREF soft_down = light ? RGB(232, 232, 232) : RGB(58, 58, 58);

    g_toast.brush_bg = CreateSolidBrush(bg);
    g_toast.brush_border = CreateSolidBrush(border);
    g_toast.brush_accent = CreateSolidBrush(accent);
    g_toast.brush_accent_down = CreateSolidBrush(accent_down);
    g_toast.brush_soft_down = CreateSolidBrush(soft_down);
    g_toast.pen_border = CreatePen(PS_SOLID, 1, border);
    g_toast.pen_accent = CreatePen(PS_SOLID, 1, accent);
    g_toast.pen_accent_down = CreatePen(PS_SOLID, 1, accent_down);

    g_toast.font_title = CreateFontW(-S(15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_toast.font_body = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_toast.font_small = CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_toast.font_button = CreateFontW(-S(14), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                      CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    if (g_toast.brush_bg == NULL || g_toast.brush_border == NULL || g_toast.brush_accent == NULL ||
        g_toast.brush_accent_down == NULL || g_toast.brush_soft_down == NULL ||
        g_toast.pen_border == NULL || g_toast.pen_accent == NULL || g_toast.pen_accent_down == NULL ||
        g_toast.font_title == NULL || g_toast.font_body == NULL || g_toast.font_small == NULL ||
        g_toast.font_button == NULL) {
        return false;
    }
    return true;
}

static void toast_free_gdi(void) {
    if (g_toast.font_title != NULL) DeleteObject(g_toast.font_title);
    if (g_toast.font_body != NULL) DeleteObject(g_toast.font_body);
    if (g_toast.font_small != NULL) DeleteObject(g_toast.font_small);
    if (g_toast.font_button != NULL) DeleteObject(g_toast.font_button);
    if (g_toast.icon != NULL) DestroyIcon(g_toast.icon);
    if (g_toast.brush_bg != NULL) DeleteObject(g_toast.brush_bg);
    if (g_toast.brush_border != NULL) DeleteObject(g_toast.brush_border);
    if (g_toast.brush_accent != NULL) DeleteObject(g_toast.brush_accent);
    if (g_toast.brush_accent_down != NULL) DeleteObject(g_toast.brush_accent_down);
    if (g_toast.brush_soft_down != NULL) DeleteObject(g_toast.brush_soft_down);
    if (g_toast.pen_border != NULL) DeleteObject(g_toast.pen_border);
    if (g_toast.pen_accent != NULL) DeleteObject(g_toast.pen_accent);
    if (g_toast.pen_accent_down != NULL) DeleteObject(g_toast.pen_accent_down);

    g_toast.font_title = NULL;
    g_toast.font_body = NULL;
    g_toast.font_small = NULL;
    g_toast.font_button = NULL;
    g_toast.icon = NULL;
    g_toast.brush_bg = NULL;
    g_toast.brush_border = NULL;
    g_toast.brush_accent = NULL;
    g_toast.brush_accent_down = NULL;
    g_toast.brush_soft_down = NULL;
    g_toast.pen_border = NULL;
    g_toast.pen_accent = NULL;
    g_toast.pen_accent_down = NULL;
}

/* Inserts '\n' into a long path so every display line fits in max_w pixels.
 * GDI's word wrapping does not break unspaced paths on its own, so line breaks
 * are placed after path separators where possible and mid-segment otherwise. */
static void wrap_path(HDC hdc, const wchar_t *path, int max_w, wchar_t *out, size_t cap) {
    size_t n = wcslen(path);
    size_t oi = 0;
    size_t line_start = 0;
    size_t last_break = 0;
    if (cap == 0) {
        return;
    }
    for (size_t i = 0; i < n; i++) {
        SIZE sz;
        if (!GetTextExtentPoint32W(hdc, path + line_start, (int)(i - line_start + 1), &sz)) {
            sz.cx = 0;
        }
        bool overflow = sz.cx > max_w && i > line_start;
        if (overflow) {
            size_t brk = (last_break > line_start && last_break <= i) ? last_break : i;
            size_t chunk = brk - line_start;
            if (oi + chunk + 2 >= cap) {
                break; /* cannot happen with our buffer sizes, but stay safe */
            }
            memcpy(out + oi, path + line_start, chunk * sizeof(wchar_t));
            oi += chunk;
            out[oi++] = L'\n';
            line_start = brk;
            last_break = 0;
            i = line_start - 1; /* restart measuring at the new line start */
            continue;
        }
        if (path[i] == L'\\' || path[i] == L'/') {
            last_break = i + 1;
        }
    }
    if (line_start < n) {
        size_t chunk = n - line_start;
        if (oi + chunk + 1 >= cap) {
            chunk = cap - oi - 1;
        }
        memcpy(out + oi, path + line_start, chunk * sizeof(wchar_t));
        oi += chunk;
    }
    out[oi] = L'\0';
}

static int measure_text(HDC hdc, HFONT font, const wchar_t *text, int max_w, UINT flags) {
    HGDIOBJ old = SelectObject(hdc, font);
    RECT rc;
    rc.left = 0;
    rc.top = 0;
    rc.right = max_w;
    rc.bottom = 0;
    DrawTextW(hdc, text, -1, &rc, flags | DT_CALCRECT);
    SelectObject(hdc, old);
    int h = rc.bottom - rc.top;
    return h > 0 ? h : 0;
}

static bool toast_layout(void) {
    HDC hdc = GetDC(NULL);
    if (hdc == NULL) {
        return false;
    }
    int pad = S(16);
    int width = S(430);
    int max_text = width - 2 * pad;
    int icon_sz = S(24);
    int header_h = icon_sz;

    g_toast.icon_x = pad;
    g_toast.icon_y = pad;
    g_toast.icon_sz = icon_sz;

    g_toast.rc_title.left = pad + icon_sz + S(10);
    g_toast.rc_title.top = pad;
    g_toast.rc_title.right = width - pad;
    g_toast.rc_title.bottom = pad + header_h;

    int y = pad + header_h + S(12);
    int msg_h = measure_text(hdc, g_toast.font_body, TOAST_MESSAGE, max_text,
                             DT_WORDBREAK | DT_NOPREFIX);
    g_toast.rc_msg.left = pad;
    g_toast.rc_msg.top = y;
    g_toast.rc_msg.right = width - pad;
    g_toast.rc_msg.bottom = y + msg_h;
    y += msg_h + S(6);

    HGDIOBJ old_font = SelectObject(hdc, g_toast.font_body);
    wrap_path(hdc, g_toast.config_path, max_text, g_toast.path_display,
              sizeof(g_toast.path_display) / sizeof(g_toast.path_display[0]));
    SelectObject(hdc, old_font);
    int path_h = measure_text(hdc, g_toast.font_body, g_toast.path_display, max_text,
                              DT_WORDBREAK | DT_NOPREFIX);
    g_toast.rc_path.left = pad;
    g_toast.rc_path.top = y;
    g_toast.rc_path.right = width - pad;
    g_toast.rc_path.bottom = y + path_h;
    y += path_h + S(8);

    int note_h = measure_text(hdc, g_toast.font_small, TOAST_NOTE, max_text,
                              DT_WORDBREAK | DT_NOPREFIX);
    g_toast.rc_note.left = pad;
    g_toast.rc_note.top = y;
    g_toast.rc_note.right = width - pad;
    g_toast.rc_note.bottom = y + note_h;
    y += note_h + S(16);

    int btn_h = S(32);
    int open_w = S(112);
    int dismiss_w = S(84);
    int right = width - pad;
    g_toast.rc_btn_open.left = right - open_w;
    g_toast.rc_btn_open.top = y;
    g_toast.rc_btn_open.right = right;
    g_toast.rc_btn_open.bottom = y + btn_h;
    right -= open_w + S(8);
    g_toast.rc_btn_dismiss.left = right - dismiss_w;
    g_toast.rc_btn_dismiss.top = y;
    g_toast.rc_btn_dismiss.right = right;
    g_toast.rc_btn_dismiss.bottom = y + btn_h;

    g_toast.width = width;
    g_toast.height = y + btn_h + pad;
    g_toast.radius = S(12);
    ReleaseDC(NULL, hdc);
    return true;
}

static void toast_paint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    FillRect(hdc, &rc, g_toast.brush_bg);
    FrameRect(hdc, &rc, g_toast.brush_border);

    if (g_toast.icon != NULL) {
        DrawIconEx(hdc, g_toast.icon_x, g_toast.icon_y, g_toast.icon, g_toast.icon_sz,
                   g_toast.icon_sz, 0, NULL, DI_NORMAL);
    }

    SetBkMode(hdc, TRANSPARENT);
    HGDIOBJ old = SelectObject(hdc, g_toast.font_title);
    SetTextColor(hdc, g_toast.color_text);
    RECT rt = g_toast.rc_title;
    DrawTextW(hdc, TOAST_TITLE, -1, &rt, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);

    SelectObject(hdc, g_toast.font_body);
    SetTextColor(hdc, g_toast.color_text);
    RECT rm = g_toast.rc_msg;
    DrawTextW(hdc, TOAST_MESSAGE, -1, &rm, DT_WORDBREAK | DT_NOPREFIX);
    RECT rp = g_toast.rc_path;
    DrawTextW(hdc, g_toast.path_display, -1, &rp, DT_WORDBREAK | DT_NOPREFIX);

    SelectObject(hdc, g_toast.font_small);
    SetTextColor(hdc, g_toast.color_secondary);
    RECT rn = g_toast.rc_note;
    DrawTextW(hdc, TOAST_NOTE, -1, &rn, DT_WORDBREAK | DT_NOPREFIX);

    SelectObject(hdc, old);
    EndPaint(hwnd, &ps);
}

static void toast_draw_button(const DRAWITEMSTRUCT *dis) {
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    SetBkMode(hdc, TRANSPARENT);
    HGDIOBJ old_font = SelectObject(hdc, g_toast.font_button);
    int r = S(10); /* corner diameter for the button's rounded corners */
    HGDIOBJ old_brush;
    HGDIOBJ old_pen;
    if (dis->CtlID == TOAST_ID_OPEN) {
        old_brush = SelectObject(hdc, pressed ? g_toast.brush_accent_down : g_toast.brush_accent);
        old_pen = SelectObject(hdc, pressed ? g_toast.pen_accent_down : g_toast.pen_accent);
        RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, r, r);
        SetTextColor(hdc, RGB(255, 255, 255));
        DrawTextW(hdc, TOAST_OPEN, -1, &rc,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else if (dis->CtlID == TOAST_ID_DISMISS) {
        old_brush = SelectObject(hdc, pressed ? g_toast.brush_soft_down : g_toast.brush_bg);
        old_pen = SelectObject(hdc, g_toast.pen_border);
        RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, r, r);
        SetTextColor(hdc, g_toast.color_text);
        DrawTextW(hdc, TOAST_DISMISS, -1, &rc,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else {
        old_brush = SelectObject(hdc, g_toast.brush_bg);
        old_pen = SelectObject(hdc, g_toast.pen_border);
    }
    SelectObject(hdc, old_brush);
    SelectObject(hdc, old_pen);
    SelectObject(hdc, old_font);
}

/* Opens Explorer with the config file selected (or just its folder if the file
 * has since disappeared or selecting it fails). */
static void toast_open_folder(const wchar_t *path) {
    wchar_t dir[APP_PATH_MAX];
    wcsncpy(dir, path, APP_PATH_MAX - 1);
    dir[APP_PATH_MAX - 1] = L'\0';
    wchar_t *last = NULL;
    for (wchar_t *p = dir; *p != L'\0'; p++) {
        if (*p == L'\\' || *p == L'/') {
            last = p;
        }
    }
    if (last == NULL) {
        dir[0] = L'\0';
    } else if (last == dir) {
        last[1] = L'\0'; /* "\config.ini" -> "\" */
    } else if (last == dir + 2 && dir[1] == L':') {
        last[1] = L'\0'; /* "C:\config.ini" -> "C:\" */
    } else {
        *last = L'\0';
    }

    if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
        wchar_t args[APP_PATH_MAX + 32];
        swprintf(args, APP_PATH_MAX + 32, L"/select,\"%ls\"", path);
        HINSTANCE r = ShellExecuteW(NULL, L"open", L"explorer.exe", args, NULL, SW_SHOWNORMAL);
        if ((INT_PTR)r > 32) {
            log_info("toast: opened Explorer at the config file location");
            return;
        }
    }
    if (dir[0] != L'\0') {
        HINSTANCE r = ShellExecuteW(NULL, L"open", dir, NULL, NULL, SW_SHOWNORMAL);
        if ((INT_PTR)r > 32) {
            log_info("toast: opened Explorer at the config folder");
            return;
        }
        log_warning("toast: could not open Explorer (ShellExecute returned %lld)",
                    (long long)(INT_PTR)r);
    } else {
        log_warning("toast: cannot open Explorer: config path has no folder");
    }
}

static LRESULT CALLBACK toast_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT:
            toast_paint(hwnd);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_DRAWITEM: {
            const DRAWITEMSTRUCT *dis = (const DRAWITEMSTRUCT *)lp;
            if (dis != NULL && dis->CtlType == ODT_BUTTON) {
                toast_draw_button(dis);
            }
            return TRUE;
        }
        case WM_COMMAND: {
            UINT id = LOWORD(wp);
            if (HIWORD(wp) == BN_CLICKED) {
                if (id == TOAST_ID_OPEN) {
                    toast_open_folder(g_toast.config_path);
                    DestroyWindow(hwnd);
                    return 0;
                }
                if (id == TOAST_ID_DISMISS) {
                    DestroyWindow(hwnd);
                    return 0;
                }
            }
            return 0;
        }
        case WM_TIMER:
            if (wp == TOAST_TIMER_ID) {
                g_toast.ticks++;
                POINT pt;
                RECT wr;
                bool hovered = false;
                if (GetCursorPos(&pt) && GetWindowRect(hwnd, &wr)) {
                    hovered = PtInRect(&wr, pt) != 0;
                }
                if (g_toast.ticks >= TOAST_AUTO_DISMISS_TICKS &&
                    (!hovered || g_toast.ticks >= TOAST_MAX_TICKS)) {
                    DestroyWindow(hwnd);
                }
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (g_toast.hwnd == hwnd) {
                KillTimer(hwnd, TOAST_TIMER_ID);
                g_toast.hwnd = NULL;
                g_toast.btn_open = NULL;
                g_toast.btn_dismiss = NULL;
                g_toast.ticks = 0;
                toast_free_gdi();
                /* The toast is a one-off first-run notice; give its pages back
                 * to the OS so the idle footprint returns to the usual ~1.5 MB. */
                SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
            }
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static HWND toast_make_button(HWND parent, int id, const wchar_t *text, const RECT *rc) {
    HWND b = CreateWindowExW(0, L"BUTTON", text,
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, rc->left, rc->top,
                             rc->right - rc->left, rc->bottom - rc->top, parent,
                             (HMENU)(INT_PTR)id, g_toast.inst, NULL);
    if (b != NULL) {
        SendMessageW(b, WM_SETFONT, (WPARAM)g_toast.font_button, FALSE);
    }
    return b;
}

bool toast_show_starter(const wchar_t *config_path) {
    if (config_path == NULL || config_path[0] == L'\0') {
        return false;
    }
    if (g_toast.hwnd != NULL) {
        DestroyWindow(g_toast.hwnd);
    }
    memset(&g_toast, 0, sizeof(g_toast));
    g_toast.inst = GetModuleHandleW(NULL);
    wcsncpy(g_toast.config_path, config_path, APP_PATH_MAX - 1);
    g_toast.config_path[APP_PATH_MAX - 1] = L'\0';

    if (!g_class_registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_DROPSHADOW;
        wc.lpfnWndProc = toast_proc;
        wc.hInstance = g_toast.inst;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = TOAST_CLASS;
        if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            log_error("toast: RegisterClassExW failed: error %lu",
                      (unsigned long)GetLastError());
            return false;
        }
        g_class_registered = true;
    }

    g_toast.dpi = (int)GetDpiForSystem();
    if (g_toast.dpi <= 0) {
        g_toast.dpi = 96;
    }
    if (!toast_create_gdi() || !toast_layout()) {
        log_error("toast: could not prepare the starter config notification");
        toast_free_gdi();
        return false;
    }
    g_toast.icon = (HICON)LoadImageW(g_toast.inst, MAKEINTRESOURCEW(IDI_PEDAL_APP), IMAGE_ICON,
                                     g_toast.icon_sz, g_toast.icon_sz, LR_DEFAULTCOLOR);

    RECT work;
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        work.left = 0;
        work.top = 0;
        work.right = GetSystemMetrics(SM_CXSCREEN);
        work.bottom = GetSystemMetrics(SM_CYSCREEN);
    }
    int margin = S(12);
    int x = work.right - g_toast.width - margin;
    int y = work.bottom - g_toast.height - margin;
    if (x < work.left) {
        x = work.left;
    }
    if (y < work.top) {
        y = work.top;
    }

    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, TOAST_CLASS, L"pedalgato",
                                WS_POPUP | WS_CLIPCHILDREN, x, y, g_toast.width, g_toast.height,
                                NULL, NULL, g_toast.inst, NULL);
    if (hwnd == NULL) {
        log_error("toast: CreateWindowExW failed: error %lu", (unsigned long)GetLastError());
        toast_free_gdi();
        return false;
    }
    g_toast.hwnd = hwnd;

    HRGN rgn = CreateRoundRectRgn(0, 0, g_toast.width + 1, g_toast.height + 1, g_toast.radius,
                                  g_toast.radius);
    if (rgn != NULL && !SetWindowRgn(hwnd, rgn, FALSE)) {
        DeleteObject(rgn);
    }

    g_toast.btn_open = toast_make_button(hwnd, TOAST_ID_OPEN, TOAST_OPEN, &g_toast.rc_btn_open);
    g_toast.btn_dismiss =
        toast_make_button(hwnd, TOAST_ID_DISMISS, TOAST_DISMISS, &g_toast.rc_btn_dismiss);
    if (g_toast.btn_open == NULL || g_toast.btn_dismiss == NULL) {
        log_error("toast: could not create notification buttons: error %lu",
                  (unsigned long)GetLastError());
        DestroyWindow(hwnd); /* WM_DESTROY releases the GDI objects */
        return false;
    }

    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(hwnd, HWND_TOPMOST, x, y, g_toast.width, g_toast.height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    g_toast.ticks = 0;
    SetTimer(hwnd, TOAST_TIMER_ID, 1000, NULL);
    log_info("toast: starter config notification shown");
    return true;
}

void toast_close(void) {
    if (g_toast.hwnd != NULL) {
        DestroyWindow(g_toast.hwnd);
    }
}

bool toast_is_visible(void) {
    return g_toast.hwnd != NULL && IsWindowVisible(g_toast.hwnd) != 0;
}
