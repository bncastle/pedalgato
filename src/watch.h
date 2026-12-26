/* Watches the config directory with overlapped ReadDirectoryChangesW. */
#pragma once

#include "util.h"

#include <windows.h>

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    HANDLE dir;
    HANDLE event;
    OVERLAPPED ov;
    bool pending;
    bool warned;
    bool ever_armed;
    uint64_t retry_at_ms;
    uint64_t recheck_at_ms;
    uint64_t dir_vol;
    uint64_t dir_index;
    wchar_t dir_path[APP_PATH_MAX];
    wchar_t file_name[APP_PATH_MAX];
    __declspec(align(8)) unsigned char buf[8192];
} Watch;

/* Splits config_path into directory + basename and creates the event handle.
 * Call watch_tick() to open the directory and arm the first read. */
void watch_init(Watch *w, const wchar_t *config_path);
void watch_close(Watch *w);

/* Adds the watch event to out[] when a read is pending. Returns 0 or 1. */
int watch_collect_handles(Watch *w, HANDLE *out, int max);

/* Complete a signaled read, report whether the config file was touched, then
 * re-arm. Handles buffer overflow (reports an overflow as a change). */
void watch_on_signal(Watch *w, bool *changed);

/* Re-arms after failures, and periodically verifies the watched directory
 * was not deleted or replaced. May set *changed if an immediate completion
 * happens to report changes (normally changes arrive through the event). */
void watch_tick(Watch *w, uint64_t now_ms, bool *changed);

/* Next time watch_tick() has work to do (retry or recheck), if any. */
bool watch_next_deadline(const Watch *w, uint64_t *deadline_ms);

bool watch_is_armed(const Watch *w);
