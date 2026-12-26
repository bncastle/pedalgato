/* Elgato Stream Deck Pedal access through hid.dll + SetupAPI with overlapped
 * reads, so the main thread can wait on input reports together with messages
 * and timers (no reader thread). */
#pragma once

#include "report.h"

#include <windows.h>

#include <stdbool.h>

typedef struct {
    void (*on_connected)(void);
    void (*on_disconnected)(const char *reason);
    void (*on_state)(const PedalState *state);
} HidCallbacks;

void hid_set_callbacks(const HidCallbacks *callbacks);

/* Closes any open handles, enumerates HID interfaces matching the pedal's
 * VID/PID, opens them and starts overlapped reads. Invokes on_connected() when
 * at least one interface is open (even if one was already open: the handles
 * were replaced, so the caller must treat it as a reconnect), or
 * on_disconnected() if previously open and nothing is open now. Returns
 * whether the pedal is connected afterwards. */
bool hid_rescan(void);

bool hid_connected(void);

/* Adds pending read events to out[]. Returns how many were added. */
int hid_collect_handles(HANDLE *out, int max);

/* Call for a handle returned by hid_collect_handles(). */
void hid_handle_signal(HANDLE h);

/* Closes all handles without invoking callbacks. */
void hid_shutdown(void);
