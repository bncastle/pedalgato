/* Log severity levels shared by the config parser and the file logger.
 * Pure C with no OS headers so it can be used by the core unit tests. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    LOG_LEVEL_DEBUG = 0,
    LOG_LEVEL_INFO = 1,
    LOG_LEVEL_WARNING = 2,
    LOG_LEVEL_ERROR = 3
} LogLevel;

static inline bool log_level_eq(const char *s, const char *lit) {
    while (*s != '\0' && *lit != '\0') {
        char a = *s;
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (a != *lit) {
            return false;
        }
        s++;
        lit++;
    }
    return *s == '\0' && *lit == '\0';
}

/* Parses "debug", "info", "warning" ("warn" is accepted), or "error",
 * case-insensitively. Returns false for anything else. */
static inline bool log_level_parse(const char *s, LogLevel *out) {
    if (s == NULL || out == NULL) {
        return false;
    }
    if (log_level_eq(s, "debug")) {
        *out = LOG_LEVEL_DEBUG;
    } else if (log_level_eq(s, "info")) {
        *out = LOG_LEVEL_INFO;
    } else if (log_level_eq(s, "warning") || log_level_eq(s, "warn")) {
        *out = LOG_LEVEL_WARNING;
    } else if (log_level_eq(s, "error")) {
        *out = LOG_LEVEL_ERROR;
    } else {
        return false;
    }
    return true;
}

static inline const char *log_level_name(LogLevel level) {
    switch (level) {
        case LOG_LEVEL_DEBUG:
            return "debug";
        case LOG_LEVEL_INFO:
            return "info";
        case LOG_LEVEL_WARNING:
            return "warning";
        case LOG_LEVEL_ERROR:
            return "error";
    }
    return "info";
}

/* True when a message at `message` should be written with the configured
 * minimum severity `configured`. */
static inline bool log_level_enabled(LogLevel configured, LogLevel message) {
    return (int)message >= (int)configured;
}
