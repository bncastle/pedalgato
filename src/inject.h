/* Synthesizes keystrokes with SendInput and tracks modifier reference counts. */
#pragma once

#include "keys.h"

#include <stdbool.h>
#include <stdint.h>

void inject_combo_down(const Combo *combo);
void inject_combo_up(const Combo *combo);

/* Releases every modifier this process still holds down. Returns how many
 * modifier keys were released. Use after releasing active holds on focus
 * changes, config reloads, pause, unplug and shutdown. */
uint32_t inject_force_release_modifiers(void);

/* True while any modifier is logically held down by this process. */
bool inject_any_modifier_down(void);
