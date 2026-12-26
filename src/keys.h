/* Key-combo parsing and formatting. No OS headers: pure C, unit-testable. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MOD_CTRL = 0,
    MOD_ALT = 1,
    MOD_SHIFT = 2,
    MOD_WIN = 3,
    MOD_COUNT = 4
} Modifier;

#define COMBO_MOD_CTRL  (1u << MOD_CTRL)
#define COMBO_MOD_ALT   (1u << MOD_ALT)
#define COMBO_MOD_SHIFT (1u << MOD_SHIFT)
#define COMBO_MOD_WIN   (1u << MOD_WIN)

/* Zero or more modifiers plus at most one non-modifier key (vk == 0 means none). */
typedef struct {
    uint8_t mods;      /* bitmask of COMBO_MOD_* */
    uint16_t vk;       /* Windows virtual-key code, 0 for modifier-only combos */
    uint8_t extended;  /* KEYEVENTF_EXTENDEDKEY needed for this key */
} Combo;

/* Parses "ctrl+shift+4", "Cmd + alt + d", "win", etc. Returns false and fills
 * err on failure. Input is case-insensitive; whitespace around parts is ignored. */
bool combo_parse(const char *text, Combo *out, char *err, size_t err_cap);

/* Formats in canonical lowercase form, e.g. "ctrl+shift+4". */
void combo_format(const Combo *c, char *out, size_t cap);

/* "ctrl", "alt", "shift", "win" */
const char *modifier_name(Modifier m);
