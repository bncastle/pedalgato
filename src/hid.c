#include "hid.h"

#include "util.h"

#include <initguid.h>
#include <hidclass.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ELGATO_VID 0x0FD9u
#define PEDAL_PID 0x0086u
#define HID_MAX_DEVICES 8
#define HID_REPORT_MAX 256

typedef struct {
    bool used;
    bool read_pending;
    HANDLE file;
    HANDLE event;
    OVERLAPPED ov;
    DWORD buf_len;
    unsigned char buf[HID_REPORT_MAX];
} HidDev;

static HidDev g_devs[HID_MAX_DEVICES];
static int g_open_count;
static HidCallbacks g_cb;

static void close_dev(HidDev *d) {
    if (!d->used) {
        return;
    }
    if (d->file != NULL && d->file != INVALID_HANDLE_VALUE) {
        if (d->read_pending) {
            CancelIoEx(d->file, &d->ov);
            DWORD dummy = 0;
            if (!GetOverlappedResult(d->file, &d->ov, &dummy, FALSE)) {
                if (GetLastError() == ERROR_IO_INCOMPLETE && d->event != NULL) {
                    /* Let the cancellation finish; the buffer is static anyway. */
                    WaitForSingleObject(d->event, 100);
                }
            }
            d->read_pending = false;
        }
        CloseHandle(d->file);
    }
    if (d->event != NULL) {
        CloseHandle(d->event);
    }
    memset(d, 0, sizeof(*d));
}

static void close_all(void) {
    for (int i = 0; i < HID_MAX_DEVICES; i++) {
        close_dev(&g_devs[i]);
    }
    g_open_count = 0;
}

static bool start_read(HidDev *d) {
    if (d->event == NULL || d->buf_len == 0 || d->buf_len > HID_REPORT_MAX) {
        return false;
    }
    ResetEvent(d->event);
    memset(&d->ov, 0, sizeof(d->ov));
    d->ov.hEvent = d->event;
    DWORD bytes = 0;
    BOOL ok = ReadFile(d->file, d->buf, d->buf_len, &bytes, &d->ov);
    if (ok) {
        d->read_pending = true; /* completed immediately; the event is signaled */
        return true;
    }
    DWORD err = GetLastError();
    if (err == ERROR_IO_PENDING) {
        d->read_pending = true;
        return true;
    }
    char text[160];
    win_error_text(err, text, sizeof(text));
    log_printf("HID ReadFile failed: %s (%lu)", text, (unsigned long)err);
    d->read_pending = false;
    return false;
}

static void open_interface(const wchar_t *path, DWORD *last_err) {
    if (g_open_count >= HID_MAX_DEVICES) {
        return;
    }
    HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                              FILE_FLAG_OVERLAPPED, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        *last_err = GetLastError();
        file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    }
    if (file == INVALID_HANDLE_VALUE) {
        *last_err = GetLastError();
        return;
    }

    HIDD_ATTRIBUTES attr;
    memset(&attr, 0, sizeof(attr));
    attr.Size = sizeof(attr);
    if (!HidD_GetAttributes(file, &attr) || attr.VendorID != ELGATO_VID ||
        attr.ProductID != PEDAL_PID) {
        CloseHandle(file);
        return;
    }

    PHIDP_PREPARSED_DATA pp = NULL;
    HIDP_CAPS caps;
    memset(&caps, 0, sizeof(caps));
    bool caps_ok = false;
    if (HidD_GetPreparsedData(file, &pp) && pp != NULL) {
        caps_ok = HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS;
        HidD_FreePreparsedData(pp);
    }
    if (!caps_ok) {
        CloseHandle(file);
        return;
    }
    DWORD report_len = caps.InputReportByteLength;
    if (report_len < 7 || report_len > HID_REPORT_MAX) {
        log_printf("HID: ignoring interface with input report length %lu", (unsigned long)report_len);
        CloseHandle(file);
        return;
    }

    int slot = -1;
    for (int i = 0; i < HID_MAX_DEVICES; i++) {
        if (!g_devs[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        CloseHandle(file);
        return;
    }
    HidDev *d = &g_devs[slot];
    memset(d, 0, sizeof(*d));
    d->used = true;
    d->file = file;
    d->buf_len = report_len;
    d->event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (d->event == NULL) {
        close_dev(d);
        return;
    }
    if (!start_read(d)) {
        close_dev(d);
        return;
    }
    g_open_count++;
    log_printf("HID: opened pedal interface (usage page 0x%04x, usage 0x%04x, input %lu bytes)",
               (unsigned)caps.UsagePage, (unsigned)caps.Usage, (unsigned long)report_len);
}

/* Returns the number of open matching interfaces. */
static int enumerate_and_open(DWORD *last_err) {
    int open_now = 0;
    HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVINTERFACE_HID, NULL, NULL,
                                        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) {
        *last_err = GetLastError();
        return 0;
    }
    SP_DEVICE_INTERFACE_DATA did;
    memset(&did, 0, sizeof(did));
    did.cbSize = sizeof(did);
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, NULL, &GUID_DEVINTERFACE_HID, i, &did); i++) {
        DWORD required = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &did, NULL, 0, &required, NULL);
        if (required == 0 || required > 8192) {
            continue;
        }
        SP_DEVICE_INTERFACE_DETAIL_DATA_W *detail =
            (SP_DEVICE_INTERFACE_DETAIL_DATA_W *)malloc(required);
        if (detail == NULL) {
            break;
        }
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (SetupDiGetDeviceInterfaceDetailW(set, &did, detail, required, NULL, NULL)) {
            open_interface(detail->DevicePath, last_err);
        }
        free(detail);
        if (g_open_count >= HID_MAX_DEVICES) {
            break;
        }
    }
    SetupDiDestroyDeviceInfoList(set);
    open_now = g_open_count;
    return open_now;
}

void hid_set_callbacks(const HidCallbacks *callbacks) {
    if (callbacks != NULL) {
        g_cb = *callbacks;
    } else {
        memset(&g_cb, 0, sizeof(g_cb));
    }
}

bool hid_rescan(void) {
    bool was_connected = g_open_count > 0;
    close_all();
    DWORD last_err = 0;
    int now_open = enumerate_and_open(&last_err);
    if (now_open > 0) {
        if (g_cb.on_connected != NULL) {
            g_cb.on_connected();
        }
        return true;
    }
    if (was_connected) {
        char text[160];
        win_error_text(last_err, text, sizeof(text));
        log_printf("HID: pedal unavailable after rescan (%s, error %lu)", text,
                   (unsigned long)last_err);
        if (g_cb.on_disconnected != NULL) {
            g_cb.on_disconnected("Stream Deck Pedal disconnected");
        }
    }
    return false;
}

bool hid_connected(void) {
    return g_open_count > 0;
}

int hid_collect_handles(HANDLE *out, int max) {
    int n = 0;
    for (int i = 0; i < HID_MAX_DEVICES && n < max; i++) {
        if (g_devs[i].used && g_devs[i].read_pending && g_devs[i].event != NULL) {
            out[n++] = g_devs[i].event;
        }
    }
    return n;
}

static void fail_all(const char *reason) {
    close_all();
    if (g_cb.on_disconnected != NULL) {
        g_cb.on_disconnected(reason);
    }
}

void hid_handle_signal(HANDLE h) {
    HidDev *d = NULL;
    for (int i = 0; i < HID_MAX_DEVICES; i++) {
        if (g_devs[i].used && g_devs[i].event == h) {
            d = &g_devs[i];
            break;
        }
    }
    if (d == NULL) {
        return;
    }
    DWORD bytes = 0;
    if (!GetOverlappedResult(d->file, &d->ov, &bytes, FALSE)) {
        DWORD err = GetLastError();
        if (err == ERROR_IO_INCOMPLETE) {
            return;
        }
        char text[160];
        win_error_text(err, text, sizeof(text));
        log_printf("HID read failed: %s (%lu)", text, (unsigned long)err);
        fail_all("Stream Deck Pedal disconnected");
        return;
    }
    d->read_pending = false;

    PedalState state;
    bool have_state = bytes > 0 && pedal_report_parse(d->buf, bytes, &state);

    /* Re-arm before running callbacks so a new report can arrive meanwhile. */
    if (!start_read(d)) {
        fail_all("Stream Deck Pedal I/O error");
        return;
    }
    if (have_state && g_cb.on_state != NULL) {
        g_cb.on_state(&state);
    }
}

void hid_shutdown(void) {
    close_all();
}
