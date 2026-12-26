#include "inject.h"

#include "util.h"

#include <string.h>

typedef struct {
    uint16_t vk;
    bool extended;
} ModKey;

/* Left-hand modifier keys, in the order they are pressed. */
static const ModKey MOD_KEYS[MOD_COUNT] = {
    {0xA2 /* VK_LCONTROL */, false},
    {0xA4 /* VK_LMENU */, false},
    {0xA0 /* VK_LSHIFT */, false},
    {0x5B /* VK_LWIN */, true},
};

static int g_mod_ref[MOD_COUNT];

static bool send_key(uint16_t vk, bool extended, bool up) {
    INPUT in;
    memset(&in, 0, sizeof(in));
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    in.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (extended ? KEYEVENTF_EXTENDEDKEY : 0);
    UINT sent = SendInput(1, &in, sizeof(in));
    if (sent != 1) {
        DWORD err = GetLastError();
        log_printf("SendInput failed (%s vk=0x%02x): error %lu", up ? "up" : "down",
                   (unsigned)vk, (unsigned long)err);
        return false;
    }
    return true;
}

void inject_combo_down(const Combo *combo) {
    if (combo == NULL) {
        return;
    }
    bool ok = true;
    for (int m = 0; m < MOD_COUNT; m++) {
        if ((combo->mods & (1u << m)) == 0) {
            continue;
        }
        if (g_mod_ref[m] > 0) {
            g_mod_ref[m]++;
            continue;
        }
        if (send_key(MOD_KEYS[m].vk, MOD_KEYS[m].extended, false)) {
            g_mod_ref[m] = 1;
        } else {
            ok = false;
        }
    }
    /* If a required modifier could not be pressed, do not emit the bare key. */
    if (combo->vk != 0 && ok) {
        send_key(combo->vk, combo->extended != 0, false);
    }
}

void inject_combo_up(const Combo *combo) {
    if (combo == NULL) {
        return;
    }
    if (combo->vk != 0) {
        send_key(combo->vk, combo->extended != 0, true);
    }
    for (int m = MOD_COUNT - 1; m >= 0; m--) {
        if ((combo->mods & (1u << m)) == 0) {
            continue;
        }
        if (g_mod_ref[m] <= 0) {
            continue;
        }
        g_mod_ref[m]--;
        if (g_mod_ref[m] == 0 && !send_key(MOD_KEYS[m].vk, MOD_KEYS[m].extended, true)) {
            /* Keep the count so a later forced release retries the key-up. */
            g_mod_ref[m] = 1;
        }
    }
}

uint32_t inject_force_release_modifiers(void) {
    uint32_t released = 0;
    for (int m = 0; m < MOD_COUNT; m++) {
        if (g_mod_ref[m] > 0) {
            send_key(MOD_KEYS[m].vk, MOD_KEYS[m].extended, true);
            g_mod_ref[m] = 0;
            released++;
        }
    }
    return released;
}

bool inject_any_modifier_down(void) {
    for (int m = 0; m < MOD_COUNT; m++) {
        if (g_mod_ref[m] > 0) {
            return true;
        }
    }
    return false;
}
