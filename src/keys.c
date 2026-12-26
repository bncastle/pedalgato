#include "keys.h"

#include <stdio.h>
#include <string.h>

/* Virtual-key constants (kept local so this file stays free of windows.h). */
#define VK_A_ 0x41
#define VK_0_ 0x30
#define VK_BACK_ 0x08
#define VK_TAB_ 0x09
#define VK_RETURN_ 0x0D
#define VK_SHIFT_ 0x10
#define VK_CONTROL_ 0x11
#define VK_MENU_ 0x12
#define VK_ESCAPE_ 0x1B
#define VK_SPACE_ 0x20
#define VK_PRIOR_ 0x21
#define VK_NEXT_ 0x22
#define VK_END_ 0x23
#define VK_HOME_ 0x24
#define VK_LEFT_ 0x25
#define VK_UP_ 0x26
#define VK_RIGHT_ 0x27
#define VK_DOWN_ 0x28
#define VK_INSERT_ 0x2D
#define VK_DELETE_ 0x2E
#define VK_LWIN_ 0x5B
#define VK_F1_ 0x70
#define VK_OEM_1_ 0xBA
#define VK_OEM_PLUS_ 0xBB
#define VK_OEM_COMMA_ 0xBC
#define VK_OEM_MINUS_ 0xBD
#define VK_OEM_PERIOD_ 0xBE
#define VK_OEM_2_ 0xBF
#define VK_OEM_3_ 0xC0
#define VK_OEM_4_ 0xDB
#define VK_OEM_5_ 0xDC
#define VK_OEM_6_ 0xDD
#define VK_OEM_7_ 0xDE

typedef struct {
    const char *name;
    uint16_t vk;
    uint8_t extended;
} KeyAlias;

/* First alias for each (vk, extended) pair is the canonical name. */
static const KeyAlias KEY_ALIASES[] = {
    {"a", VK_A_ + 0, 0}, {"b", VK_A_ + 1, 0}, {"c", VK_A_ + 2, 0},
    {"d", VK_A_ + 3, 0}, {"e", VK_A_ + 4, 0}, {"f", VK_A_ + 5, 0},
    {"g", VK_A_ + 6, 0}, {"h", VK_A_ + 7, 0}, {"i", VK_A_ + 8, 0},
    {"j", VK_A_ + 9, 0}, {"k", VK_A_ + 10, 0}, {"l", VK_A_ + 11, 0},
    {"m", VK_A_ + 12, 0}, {"n", VK_A_ + 13, 0}, {"o", VK_A_ + 14, 0},
    {"p", VK_A_ + 15, 0}, {"q", VK_A_ + 16, 0}, {"r", VK_A_ + 17, 0},
    {"s", VK_A_ + 18, 0}, {"t", VK_A_ + 19, 0}, {"u", VK_A_ + 20, 0},
    {"v", VK_A_ + 21, 0}, {"w", VK_A_ + 22, 0}, {"x", VK_A_ + 23, 0},
    {"y", VK_A_ + 24, 0}, {"z", VK_A_ + 25, 0},

    {"0", VK_0_ + 0, 0}, {"1", VK_0_ + 1, 0}, {"2", VK_0_ + 2, 0},
    {"3", VK_0_ + 3, 0}, {"4", VK_0_ + 4, 0}, {"5", VK_0_ + 5, 0},
    {"6", VK_0_ + 6, 0}, {"7", VK_0_ + 7, 0}, {"8", VK_0_ + 8, 0},
    {"9", VK_0_ + 9, 0},

    {"equal", VK_OEM_PLUS_, 0}, {"=", VK_OEM_PLUS_, 0},
    {"minus", VK_OEM_MINUS_, 0}, {"-", VK_OEM_MINUS_, 0},
    {"left_bracket", VK_OEM_4_, 0}, {"[", VK_OEM_4_, 0},
    {"right_bracket", VK_OEM_6_, 0}, {"]", VK_OEM_6_, 0},
    {"quote", VK_OEM_7_, 0}, {"'", VK_OEM_7_, 0},
    {"semicolon", VK_OEM_1_, 0}, {";", VK_OEM_1_, 0},
    {"backslash", VK_OEM_5_, 0}, {"\\", VK_OEM_5_, 0},
    {"comma", VK_OEM_COMMA_, 0}, {",", VK_OEM_COMMA_, 0},
    {"slash", VK_OEM_2_, 0}, {"/", VK_OEM_2_, 0},
    {"period", VK_OEM_PERIOD_, 0}, {".", VK_OEM_PERIOD_, 0},
    {"grave", VK_OEM_3_, 0}, {"backtick", VK_OEM_3_, 0}, {"`", VK_OEM_3_, 0},

    {"return", VK_RETURN_, 0}, {"enter", VK_RETURN_, 0},
    {"tab", VK_TAB_, 0},
    {"space", VK_SPACE_, 0},
    {"backspace", VK_BACK_, 0},
    {"escape", VK_ESCAPE_, 0}, {"esc", VK_ESCAPE_, 0},
    /* "delete" is the forward Delete key on Windows (laminar's Mac "delete" is
     * Backspace); "del" and "forward_delete" remain accepted aliases. */
    {"delete", VK_DELETE_, 1}, {"del", VK_DELETE_, 1}, {"forward_delete", VK_DELETE_, 1},
    {"insert", VK_INSERT_, 1}, {"ins", VK_INSERT_, 1},

    {"home", VK_HOME_, 1},
    {"end", VK_END_, 1},
    {"page_up", VK_PRIOR_, 1}, {"pageup", VK_PRIOR_, 1},
    {"page_down", VK_NEXT_, 1}, {"pagedown", VK_NEXT_, 1},
    {"left", VK_LEFT_, 1}, {"left_arrow", VK_LEFT_, 1},
    {"right", VK_RIGHT_, 1}, {"right_arrow", VK_RIGHT_, 1},
    {"up", VK_UP_, 1}, {"up_arrow", VK_UP_, 1},
    {"down", VK_DOWN_, 1}, {"down_arrow", VK_DOWN_, 1},

    {"f1", VK_F1_ + 0, 0}, {"f2", VK_F1_ + 1, 0}, {"f3", VK_F1_ + 2, 0},
    {"f4", VK_F1_ + 3, 0}, {"f5", VK_F1_ + 4, 0}, {"f6", VK_F1_ + 5, 0},
    {"f7", VK_F1_ + 6, 0}, {"f8", VK_F1_ + 7, 0}, {"f9", VK_F1_ + 8, 0},
    {"f10", VK_F1_ + 9, 0}, {"f11", VK_F1_ + 10, 0}, {"f12", VK_F1_ + 11, 0},
    {"f13", VK_F1_ + 12, 0}, {"f14", VK_F1_ + 13, 0}, {"f15", VK_F1_ + 14, 0},
    {"f16", VK_F1_ + 15, 0}, {"f17", VK_F1_ + 16, 0}, {"f18", VK_F1_ + 17, 0},
    {"f19", VK_F1_ + 18, 0}, {"f20", VK_F1_ + 19, 0}, {"f21", VK_F1_ + 20, 0},
    {"f22", VK_F1_ + 21, 0}, {"f23", VK_F1_ + 22, 0}, {"f24", VK_F1_ + 23, 0},
};

static const KeyAlias *lookup_key(const char *name) {
    for (size_t i = 0; i < sizeof(KEY_ALIASES) / sizeof(KEY_ALIASES[0]); i++) {
        if (strcmp(KEY_ALIASES[i].name, name) == 0) {
            return &KEY_ALIASES[i];
        }
    }
    return NULL;
}

static const char *canonical_key_name(uint16_t vk, uint8_t extended) {
    for (size_t i = 0; i < sizeof(KEY_ALIASES) / sizeof(KEY_ALIASES[0]); i++) {
        if (KEY_ALIASES[i].vk == vk && KEY_ALIASES[i].extended == extended) {
            return KEY_ALIASES[i].name;
        }
    }
    return NULL;
}

const char *modifier_name(Modifier m) {
    switch (m) {
        case MOD_CTRL: return "ctrl";
        case MOD_ALT: return "alt";
        case MOD_SHIFT: return "shift";
        case MOD_WIN: return "win";
        default: return "?";
    }
}

static bool parse_modifier(const char *s, Modifier *out) {
    if (strcmp(s, "ctrl") == 0 || strcmp(s, "control") == 0 || strcmp(s, "ctl") == 0) {
        *out = MOD_CTRL;
    } else if (strcmp(s, "alt") == 0 || strcmp(s, "opt") == 0 || strcmp(s, "option") == 0) {
        *out = MOD_ALT;
    } else if (strcmp(s, "shift") == 0) {
        *out = MOD_SHIFT;
    } else if (strcmp(s, "win") == 0 || strcmp(s, "windows") == 0 || strcmp(s, "cmd") == 0 ||
               strcmp(s, "command") == 0 || strcmp(s, "super") == 0 || strcmp(s, "meta") == 0) {
        *out = MOD_WIN;
    } else {
        return false;
    }
    return true;
}

static bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool combo_parse(const char *text, Combo *out, char *err, size_t err_cap) {
    Combo combo = {0, 0, 0};
    if (text == NULL) {
        snprintf(err, err_cap, "empty key combo");
        return false;
    }

    const char *p = text;
    bool saw_any = false;
    for (;;) {
        const char *start = p;
        while (*p != '\0' && *p != '+') {
            p++;
        }
        const char *end = p;
        while (start < end && is_space(*start)) {
            start++;
        }
        while (end > start && is_space(end[-1])) {
            end--;
        }

        char token[48];
        size_t len = (size_t)(end - start);
        if (len == 0) {
            snprintf(err, err_cap, "empty key name in combo \"%s\"", text);
            return false;
        }
        if (len >= sizeof(token)) {
            snprintf(err, err_cap, "key name too long in combo \"%s\"", text);
            return false;
        }
        for (size_t i = 0; i < len; i++) {
            char c = start[i];
            if (c >= 'A' && c <= 'Z') {
                c = (char)(c - 'A' + 'a');
            }
            token[i] = c;
        }
        token[len] = '\0';
        saw_any = true;

        Modifier mod;
        if (parse_modifier(token, &mod)) {
            combo.mods |= (uint8_t)(1u << mod);
        } else {
            const KeyAlias *k = lookup_key(token);
            if (k == NULL) {
                if (strcmp(token, "fn") == 0 || strcmp(token, "function") == 0 ||
                    strcmp(token, "globe") == 0) {
                    snprintf(err, err_cap, "unknown key \"%s\" (fn/globe is macOS-only)", token);
                } else {
                    snprintf(err, err_cap, "unknown key \"%s\"", token);
                }
                return false;
            }
            if (combo.vk != 0) {
                snprintf(err, err_cap, "only one non-modifier key is allowed in combo \"%s\"", text);
                return false;
            }
            combo.vk = k->vk;
            combo.extended = k->extended;
        }

        if (*p == '\0') {
            break;
        }
        p++; /* skip '+' */
        if (*p == '\0') {
            snprintf(err, err_cap, "trailing '+' in combo \"%s\"", text);
            return false;
        }
    }

    if (!saw_any) {
        snprintf(err, err_cap, "empty key combo");
        return false;
    }
    *out = combo;
    return true;
}

void combo_format(const Combo *c, char *out, size_t cap) {
    size_t used = 0;
    out[0] = '\0';
    for (int m = 0; m < MOD_COUNT; m++) {
        if (c->mods & (1u << m)) {
            int n = snprintf(out + used, cap - used, "%s%s", used ? "+" : "", modifier_name((Modifier)m));
            if (n < 0 || (size_t)n >= cap - used) {
                return;
            }
            used += (size_t)n;
        }
    }
    if (c->vk != 0) {
        const char *name = canonical_key_name(c->vk, c->extended);
        char hex[16];
        if (name == NULL) {
            snprintf(hex, sizeof(hex), "vk_%02x", c->vk);
            name = hex;
        }
        snprintf(out + used, cap - used, "%s%s", used ? "+" : "", name);
    } else if (used == 0) {
        snprintf(out, cap, "(none)");
    }
}

/* ---- self-test ---------------------------------------------------------- */

#ifdef KEYS_TEST
#include <assert.h>
int keys_selftest(void) {
    Combo a, b;
    char err[128];
    char buf[64];
    assert(combo_parse("shift+option+d", &a, err, sizeof(err)));
    assert(a.mods == (COMBO_MOD_SHIFT | COMBO_MOD_ALT));
    assert(a.vk == 'D' && a.extended == 0);
    combo_format(&a, buf, sizeof(buf));
    assert(strcmp(buf, "alt+shift+d") == 0);

    assert(combo_parse(" Cmd + SHIFT + 4 ", &a, err, sizeof(err)));
    assert(combo_parse("command+shift+4", &b, err, sizeof(err)));
    assert(a.mods == b.mods && a.vk == b.vk && a.extended == b.extended);
    assert(combo_parse("opt+a", &a, err, sizeof(err)));
    assert(combo_parse("alt+a", &b, err, sizeof(err)));
    assert(a.mods == b.mods && a.vk == b.vk);

    assert(combo_parse("cmd", &a, err, sizeof(err)));
    assert(a.vk == 0 && a.mods == COMBO_MOD_WIN);
    assert(combo_parse("f13", &a, err, sizeof(err)));
    assert(a.vk == 0x7C && a.extended == 0 && a.mods == 0);
    assert(combo_parse("ctrl+left", &a, err, sizeof(err)));
    assert(a.vk == 0x25 && a.extended == 1);
    assert(combo_parse("ctrl+;", &a, err, sizeof(err)));
    assert(a.vk == 0xBA);
    assert(combo_parse("delete", &a, err, sizeof(err)));
    assert(a.vk == 0x2E && a.extended == 1 && a.mods == 0);
    assert(combo_parse("del", &a, err, sizeof(err)) && a.vk == 0x2E);
    assert(combo_parse("forward_delete", &a, err, sizeof(err)) && a.vk == 0x2E);
    assert(combo_parse("backspace", &a, err, sizeof(err)));
    assert(a.vk == 0x08 && a.extended == 0);
    assert(combo_parse("ctrl++", &a, err, sizeof(err)) == false);
    assert(combo_parse("cmd+a+b", &a, err, sizeof(err)) == false);
    assert(combo_parse("cmd+wat", &a, err, sizeof(err)) == false);
    assert(combo_parse("", &a, err, sizeof(err)) == false);
    assert(combo_parse("cmd+", &a, err, sizeof(err)) == false);
    assert(combo_parse("ctrl+ctrl+a", &a, err, sizeof(err)));
    assert(a.mods == COMBO_MOD_CTRL);
    puts("keys: ok");
    return 0;
}
#endif
