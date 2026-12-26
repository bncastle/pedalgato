/* Foreground application lookup: executable basename, lowercased. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Writes e.g. "slack.exe" for the current foreground window's process.
 * Returns false when it cannot be determined (out is set to ""). */
bool frontmost_exe_lower(char *out, size_t cap);
