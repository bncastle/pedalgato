/* Small Win32 helpers: clock, strings, paths, file logging. */
#pragma once

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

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
void log_printf(const char *fmt, ...);
void format_timestamp(char *out, size_t cap);
