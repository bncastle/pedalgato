/* In-app toast-style notification shown near the notification area.
 *
 * Unpackaged Win32 apps cannot reliably add buttons to Windows' system toast
 * notifications, so the first-run notice is a small topmost popup card with
 * real buttons: "Open folder" (selects the config file in Explorer) and
 * "Dismiss". It never takes focus from the foreground app and dismisses itself
 * once the pointer has been away for a few seconds. */
#pragma once

#include <windows.h>

#include <stdbool.h>

/* Shows (or replaces) the "starter config created" toast for config_path.
 * Returns false when the window could not be created. */
bool toast_show_starter(const wchar_t *config_path);

/* Destroys the toast window if it is still showing. Safe to call at any time. */
void toast_close(void);

bool toast_is_visible(void);
