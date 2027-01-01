/* Small Win32 helpers: clock, strings, paths, file logging. */
#pragma once

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "loglevel.h"

#include <windows.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define APP_PATH_MAX 1024

uint64_t now_ms(void);
void ascii_lower(char *s);

bool utf16_to_utf8(const wchar_t *src, char *dst, int dst_cap);
bool utf8_to_utf16(const char *src, wchar_t *dst, int dst_cap);
const wchar_t *path_basename_w(const wchar_t *path);

void ensure_directory_tree(const wchar_t *dir);
bool ensure_parent_directories(const wchar_t *file_path);
bool win_error_text(DWORD code, char *out, size_t cap);

void log_open(const wchar_t *path);
void log_close(void);
/* Sets the minimum severity written to the log (default LOG_LEVEL_INFO). */
void log_set_level(LogLevel level);
LogLevel log_get_level(void);
/* Writes one line when `level` passes the configured threshold. */
void log_msg(LogLevel level, const char *fmt, ...);
#define log_debug(...) log_msg(LOG_LEVEL_DEBUG, __VA_ARGS__)
#define log_info(...) log_msg(LOG_LEVEL_INFO, __VA_ARGS__)
#define log_warning(...) log_msg(LOG_LEVEL_WARNING, __VA_ARGS__)
#define log_error(...) log_msg(LOG_LEVEL_ERROR, __VA_ARGS__)
void format_timestamp(char *out, size_t cap);
