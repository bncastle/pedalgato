#include "config.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINE_MAX_LEN 2048

static const char *const PEDAL_NAMES[PEDAL_COUNT] = {"left", "center", "right"};
static const char *const GESTURE_NAMES[3] = {"press", "tap", "hold"};

const char *pedal_name(Pedal p) {
    return ((int)p >= 0 && (int)p < PEDAL_COUNT) ? PEDAL_NAMES[(int)p] : "?";
}

static void seterr(char *err, size_t cap, int line_no, const char *fmt, ...) {
    if (err == NULL || cap == 0) {
        return;
    }
    int used = 0;
    if (line_no > 0) {
        used = snprintf(err, cap, "line %d: ", line_no);
        if (used < 0 || (size_t)used >= cap) {
            return;
        }
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err + used, cap - (size_t)used, fmt, ap);
    va_end(ap);
}

static bool is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

static char lower_ascii(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool ieq(const char *a, const char *b) {
    while (*a && *b) {
        if (lower_ascii(*a) != lower_ascii(*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static bool starts_with_ci(const char *s, const char *prefix) {
    while (*prefix) {
        if (lower_ascii(*s) != lower_ascii(*prefix)) {
            return false;
        }
        s++;
        prefix++;
    }
    return true;
}

static void trim_span(const char *s, const char **b, const char **e) {
    while (*s && is_ws(*s)) {
        s++;
    }
    *b = s;
    const char *end = s + strlen(s);
    while (end > s && is_ws(end[-1])) {
        end--;
    }
    *e = end;
}

static bool span_ieq(const char *b, const char *e, const char *lit) {
    size_t n = (size_t)(e - b);
    size_t m = strlen(lit);
    if (n != m) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (lower_ascii(b[i]) != lower_ascii(lit[i])) {
            return false;
        }
    }
    return true;
}

bool normalize_exe_name(const char *in, char *out, size_t cap) {
    if (in == NULL || out == NULL || cap < 6) {
        return false;
    }
    const char *b;
    const char *e;
    trim_span(in, &b, &e);
    /* Basename only: drop any directory components. */
    const char *base = b;
    for (const char *p = b; p < e; p++) {
        if (*p == '\\' || *p == '/') {
            base = p + 1;
        }
    }
    while (base < e && is_ws(*base)) {
        base++;
    }
    while (e > base && is_ws(e[-1])) {
        e--;
    }
    char tmp[256];
    size_t n = 0;
    /* Patterns allow '*' (any run, including empty) and '?' (one character). */
    for (const char *p = base; p < e; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 0x20 || c == 0x7F || strchr("<>:\"/\\|", (int)c) != NULL) {
            return false;
        }
        /* Wildcards '*' and '?' pass through; collapse runs of '*' so
         * godot**.exe and godot*.exe are the same canonical pattern. */
        if (c == '*' && n > 0 && tmp[n - 1] == '*') {
            continue;
        }
        if (n >= sizeof(tmp) - 5) {
            return false;
        }
        tmp[n++] = lower_ascii((char)c);
    }
    tmp[n] = '\0';
    if (n == 0) {
        return false;
    }
    if (!(n > 4 && strcmp(tmp + n - 4, ".exe") == 0)) {
        if (n + 4 >= sizeof(tmp)) {
            return false;
        }
        memcpy(tmp + n, ".exe", 5);
        n += 4;
    }
    if (n <= 4 || n + 1 > cap) {
        return false;
    }
    memcpy(out, tmp, n + 1);
    return true;
}

static bool parse_u32_threshold(const char *s, uint32_t *out) {
    if (*s == '\0') {
        return false;
    }
    uint64_t v = 0;
    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        v = v * 10 + (uint64_t)(*p - '0');
        if (v > MAX_HOLD_THRESHOLD_MS) {
            return false;
        }
    }
    *out = (uint32_t)v;
    return true;
}

Config *config_empty(void) {
    Config *c = (Config *)calloc(1, sizeof(*c));
    if (c != NULL) {
        strcpy(c->base.label, "default");
        c->debug_level = LOG_LEVEL_INFO;
    }
    return c;
}

void config_free(Config *cfg) {
    free(cfg);
}

static int pedal_index(const char *name, size_t len) {
    for (int i = 0; i < PEDAL_COUNT; i++) {
        if (strlen(PEDAL_NAMES[i]) == len && memcmp(PEDAL_NAMES[i], name, len) == 0) {
            return i;
        }
    }
    return -1;
}

static int gesture_index(const char *name, size_t len) {
    for (int i = 0; i < 3; i++) {
        if (strlen(GESTURE_NAMES[i]) == len && memcmp(GESTURE_NAMES[i], name, len) == 0) {
            return i;
        }
    }
    return -1;
}

/* Cleans a raw value: strips inline comments (a ';' or '#' at the start or
 * after whitespace), surrounding whitespace and optional double quotes. */
static bool clean_value(const char *s, char *out, size_t cap, bool *is_none, char *err,
                        size_t err_cap, int line_no) {
    while (is_ws(*s)) {
        s++;
    }
    size_t n = 0;
    if (*s == '"') {
        s++;
        while (*s != '\0' && *s != '"') {
            if (n + 1 >= cap) {
                seterr(err, err_cap, line_no, "value too long");
                return false;
            }
            out[n++] = *s++;
        }
        if (*s != '"') {
            seterr(err, err_cap, line_no, "unterminated quoted value");
            return false;
        }
        s++;
        while (is_ws(*s)) {
            s++;
        }
        if (*s != '\0' && *s != ';' && *s != '#') {
            seterr(err, err_cap, line_no, "unexpected text after closing quote");
            return false;
        }
    } else {
        const char *begin = s;
        const char *end = s + strlen(s);
        for (const char *q = begin; q < end; q++) {
            if ((*q == ';' || *q == '#') && (q == begin || q[-1] == ' ' || q[-1] == '\t')) {
                end = q;
                break;
            }
        }
        while (end > begin && is_ws(end[-1])) {
            end--;
        }
        n = (size_t)(end - begin);
        if (n + 1 > cap) {
            seterr(err, err_cap, line_no, "value too long");
            return false;
        }
        memcpy(out, begin, n);
    }
    /* Trim inside quotes as well. */
    size_t a = 0;
    while (a < n && is_ws(out[a])) {
        a++;
    }
    while (n > a && is_ws(out[n - 1])) {
        n--;
    }
    memmove(out, out + a, n - a);
    n -= a;
    out[n] = '\0';
    if (n == 0) {
        seterr(err, err_cap, line_no, "missing value (use none to disable)");
        return false;
    }
    *is_none = ieq(out, "none") || ieq(out, "off") || ieq(out, "disabled");
    return true;
}

typedef enum {
    SEC_NONE = 0,
    SEC_DEFAULT,
    SEC_APP,
    SEC_CONFIG
} SectionKind;

typedef struct {
    bool active;
    SectionKind kind;
    Profile *profile; /* NULL for [config] */
    int header_line;
    bool have_threshold;
    int threshold_line;
    bool slot_defined[PEDAL_COUNT];
    bool none_flag[PEDAL_COUNT];
    int slot_line[PEDAL_COUNT];
    bool gesture_set[PEDAL_COUNT][3];
    int gesture_line[PEDAL_COUNT][3];
    bool pth_set[PEDAL_COUNT];
    uint32_t pth_val[PEDAL_COUNT];
    int pth_line[PEDAL_COUNT];
    bool have_debug_level;
    int debug_level_line;
} Section;

static bool handle_kv(Config *cfg, Section *sec, const char *line, int line_no, char *err,
                      size_t err_cap) {
    Profile *prof = sec->profile;
    const char *eq = strchr(line, '=');
    if (eq == NULL) {
        seterr(err, err_cap, line_no, "expected `key = value`");
        return false;
    }

    const char *kb;
    const char *ke;
    size_t klen_raw = (size_t)(eq - line);
    char kraw[128];
    if (klen_raw >= sizeof(kraw)) {
        seterr(err, err_cap, line_no, "key too long");
        return false;
    }
    memcpy(kraw, line, klen_raw);
    kraw[klen_raw] = '\0';
    trim_span(kraw, &kb, &ke);
    size_t klen = (size_t)(ke - kb);
    if (klen == 0) {
        seterr(err, err_cap, line_no, "missing key before '='");
        return false;
    }
    char key[128];
    for (size_t i = 0; i < klen; i++) {
        key[i] = lower_ascii(kb[i]);
    }
    key[klen] = '\0';

    char val[160];
    bool is_none = false;
    if (!clean_value(eq + 1, val, sizeof(val), &is_none, err, err_cap, line_no)) {
        return false;
    }

    /* [config] holds daemon-wide settings; debug_level is the first one. */
    if (sec->kind == SEC_CONFIG) {
        if (strcmp(key, "debug_level") == 0) {
            if (sec->have_debug_level) {
                seterr(err, err_cap, line_no,
                       "duplicate debug_level (first set on line %d)", sec->debug_level_line);
                return false;
            }
            LogLevel level;
            if (is_none || !log_level_parse(val, &level)) {
                seterr(err, err_cap, line_no,
                       "debug_level must be debug, info, warning, or error");
                return false;
            }
            sec->have_debug_level = true;
            sec->debug_level_line = line_no;
            cfg->debug_level = level;
            return true;
        }
        if (strcmp(key, "level") == 0 || strcmp(key, "log_level") == 0) {
            seterr(err, err_cap, line_no,
                   "unknown key \"%s\" in [config] (use \"debug_level = debug|info|warning|error\")",
                   key);
            return false;
        }
        seterr(err, err_cap, line_no, "unknown key \"%s\" in [config] (expected debug_level)", key);
        return false;
    }

    if (strcmp(key, "debug_level") == 0) {
        seterr(err, err_cap, line_no, "debug_level is only allowed in the [config] section");
        return false;
    }
    if (strcmp(key, "level") == 0 || strcmp(key, "log_level") == 0) {
        seterr(err, err_cap, line_no,
               "unknown key \"%s\" (log verbosity is set as \"debug_level\" in the [config] "
               "section)",
               key);
        return false;
    }

    if (strcmp(key, "hold_threshold_ms") == 0) {
        if (sec->have_threshold) {
            seterr(err, err_cap, line_no,
                   "duplicate hold_threshold_ms (first set on line %d)", sec->threshold_line);
            return false;
        }
        if (is_none) {
            seterr(err, err_cap, line_no, "hold_threshold_ms cannot be none");
            return false;
        }
        uint32_t v;
        if (!parse_u32_threshold(val, &v)) {
            seterr(err, err_cap, line_no,
                   "hold_threshold_ms must be an integer from 0 to %u", MAX_HOLD_THRESHOLD_MS);
            return false;
        }
        sec->have_threshold = true;
        sec->threshold_line = line_no;
        prof->has_hold_threshold = true;
        prof->hold_threshold_ms = v;
        return true;
    }

    const char *dot = strchr(key, '.');
    size_t plen = dot ? (size_t)(dot - key) : strlen(key);
    int p = pedal_index(key, plen);
    if (p < 0) {
        seterr(err, err_cap, line_no, "unknown key \"%s\"", key);
        return false;
    }

    if (dot == NULL) {
        if (!is_none) {
            seterr(err, err_cap, line_no,
                   "\"%s\" needs a gesture key (e.g. %s.tap = ...) or \"%s = none\" to disable it",
                   key, key, key);
            return false;
        }
        if (sec->slot_defined[p]) {
            seterr(err, err_cap, line_no, "duplicate setting for pedal %s (first set on line %d)",
                   PEDAL_NAMES[p], sec->slot_line[p]);
            return false;
        }
        sec->slot_defined[p] = true;
        sec->none_flag[p] = true;
        sec->slot_line[p] = line_no;
        prof->pedals[p].defined = true;
        return true;
    }

    const char *suffix = dot + 1;
    int g = gesture_index(suffix, strlen(suffix));
    if (g >= 0) {
        if (sec->slot_defined[p] && sec->none_flag[p]) {
            seterr(err, err_cap, line_no, "\"%s\" conflicts with \"%s = none\" on line %d", key,
                   PEDAL_NAMES[p], sec->slot_line[p]);
            return false;
        }
        if (sec->gesture_set[p][g]) {
            seterr(err, err_cap, line_no, "duplicate key \"%s\" (first set on line %d)", key,
                   sec->gesture_line[p][g]);
            return false;
        }
        sec->slot_defined[p] = true;
        sec->slot_line[p] = line_no;
        sec->gesture_set[p][g] = true;
        sec->gesture_line[p][g] = line_no;
        prof->pedals[p].defined = true;
        if (is_none) {
            return true; /* explicitly unset this gesture */
        }
        Binding *b = &prof->pedals[p].binding;
        Combo *dst = (g == 0) ? &b->press : (g == 1) ? &b->tap : &b->hold;
        char cerr[128];
        if (!combo_parse(val, dst, cerr, sizeof(cerr))) {
            seterr(err, err_cap, line_no, "invalid key combo \"%s\": %s", val, cerr);
            return false;
        }
        if (g == 0) {
            b->has_press = true;
        } else if (g == 1) {
            b->has_tap = true;
        } else {
            b->has_hold = true;
        }
        return true;
    }

    if (strcmp(suffix, "hold_threshold_ms") == 0) {
        if (is_none) {
            seterr(err, err_cap, line_no, "%s cannot be none", key);
            return false;
        }
        if (sec->slot_defined[p] && sec->none_flag[p]) {
            seterr(err, err_cap, line_no, "\"%s\" conflicts with \"%s = none\" on line %d", key,
                   PEDAL_NAMES[p], sec->slot_line[p]);
            return false;
        }
        if (sec->pth_set[p]) {
            seterr(err, err_cap, line_no, "duplicate key \"%s\" (first set on line %d)", key,
                   sec->pth_line[p]);
            return false;
        }
        uint32_t v;
        if (!parse_u32_threshold(val, &v)) {
            seterr(err, err_cap, line_no,
                   "%s must be an integer from 0 to %u", key, MAX_HOLD_THRESHOLD_MS);
            return false;
        }
        sec->pth_set[p] = true;
        sec->pth_val[p] = v;
        sec->pth_line[p] = line_no;
        return true;
    }

    seterr(err, err_cap, line_no, "unknown key \"%s\"", key);
    return false;
}

static bool finish_section(Section *sec, char *err, size_t err_cap) {
    if (!sec->active) {
        return true;
    }
    for (int p = 0; p < PEDAL_COUNT; p++) {
        if (sec->pth_set[p] && !sec->slot_defined[p]) {
            seterr(err, err_cap, sec->pth_line[p],
                   "%s.hold_threshold_ms needs a %s gesture in the same section",
                   PEDAL_NAMES[p], PEDAL_NAMES[p]);
            return false;
        }
        if (sec->pth_set[p]) {
            sec->profile->pedals[p].threshold_set = true;
            sec->profile->pedals[p].threshold_ms = sec->pth_val[p];
        }
    }
    sec->active = false;
    return true;
}

static bool parse_section(const char *line, int line_no, Config *cfg, Section *sec,
                          bool *have_default, int *default_line, bool *have_config,
                          int *config_line, char *err, size_t err_cap) {
    const char *close = strchr(line, ']');
    if (close == NULL) {
        seterr(err, err_cap, line_no, "missing ']' in section header");
        return false;
    }
    const char *after = close + 1;
    while (*after && is_ws(*after)) {
        after++;
    }
    if (*after != '\0' && *after != ';' && *after != '#') {
        seterr(err, err_cap, line_no, "unexpected text after ']' in section header");
        return false;
    }

    char inner[192];
    size_t n = (size_t)(close - (line + 1));
    if (n >= sizeof(inner)) {
        seterr(err, err_cap, line_no, "section name too long");
        return false;
    }
    memcpy(inner, line + 1, n);
    inner[n] = '\0';
    const char *b;
    const char *e;
    trim_span(inner, &b, &e);
    char name[160];
    size_t nl = (size_t)(e - b);
    if (nl >= sizeof(name)) {
        seterr(err, err_cap, line_no, "section name too long");
        return false;
    }
    memcpy(name, b, nl);
    name[nl] = '\0';

    if (!finish_section(sec, err, err_cap)) {
        return false;
    }

    if (ieq(name, "default")) {
        if (*have_default) {
            seterr(err, err_cap, line_no, "duplicate [default] section (first on line %d)",
                   *default_line);
            return false;
        }
        *have_default = true;
        *default_line = line_no;
        memset(sec, 0, sizeof(*sec));
        sec->active = true;
        sec->kind = SEC_DEFAULT;
        sec->profile = &cfg->base;
        sec->header_line = line_no;
        strcpy(cfg->base.label, "default");
        return true;
    }

    if (ieq(name, "config")) {
        if (*have_config) {
            seterr(err, err_cap, line_no, "duplicate [config] section (first on line %d)",
                   *config_line);
            return false;
        }
        *have_config = true;
        *config_line = line_no;
        memset(sec, 0, sizeof(*sec));
        sec->active = true;
        sec->kind = SEC_CONFIG;
        sec->profile = NULL;
        sec->header_line = line_no;
        return true;
    }

    if (!starts_with_ci(name, "app:")) {
        seterr(err, err_cap, line_no,
               "unknown section [%s] (expected [default], [config], or [app:<exe or pattern>])",
               name);
        return false;
    }

    const char *ab;
    const char *ae;
    trim_span(name + 4, &ab, &ae);
    char appraw[160];
    size_t al = (size_t)(ae - ab);
    if (al >= sizeof(appraw)) {
        seterr(err, err_cap, line_no, "app name too long");
        return false;
    }
    memcpy(appraw, ab, al);
    appraw[al] = '\0';

    char exe[EXE_NAME_MAX];
    if (!normalize_exe_name(appraw, exe, sizeof(exe))) {
        seterr(err, err_cap, line_no, "invalid app name \"%s\"", appraw);
        return false;
    }
    for (size_t i = 0; i < cfg->app_count; i++) {
        if (strcmp(cfg->apps[i].exe, exe) == 0) {
            seterr(err, err_cap, line_no, "duplicate section [app:%s]", exe);
            return false;
        }
    }
    if (cfg->app_count >= MAX_APP_PROFILES) {
        seterr(err, err_cap, line_no, "too many app sections (max %d)", MAX_APP_PROFILES);
        return false;
    }
    Profile *prof = &cfg->apps[cfg->app_count++];
    memset(prof, 0, sizeof(*prof));
    snprintf(prof->label, sizeof(prof->label), "app:%s", exe);
    snprintf(prof->exe, sizeof(prof->exe), "%s", exe);

    memset(sec, 0, sizeof(*sec));
    sec->active = true;
    sec->kind = SEC_APP;
    sec->profile = prof;
    sec->header_line = line_no;
    return true;
}

static void finalize_thresholds(Config *cfg) {
    uint32_t base_thr =
        cfg->base.has_hold_threshold ? cfg->base.hold_threshold_ms : DEFAULT_HOLD_THRESHOLD_MS;
    for (int p = 0; p < PEDAL_COUNT; p++) {
        PedalSlot *s = &cfg->base.pedals[p];
        if (s->defined) {
            s->binding.hold_threshold_ms = s->threshold_set ? s->threshold_ms : base_thr;
        }
    }
    for (size_t i = 0; i < cfg->app_count; i++) {
        Profile *prof = &cfg->apps[i];
        uint32_t sec_thr =
            prof->has_hold_threshold ? prof->hold_threshold_ms : base_thr;
        for (int p = 0; p < PEDAL_COUNT; p++) {
            PedalSlot *s = &prof->pedals[p];
            if (s->defined) {
                s->binding.hold_threshold_ms = s->threshold_set ? s->threshold_ms : sec_thr;
            }
        }
    }
}

Config *config_parse(const char *text, size_t len, char *err, size_t err_cap) {
    if (err != NULL && err_cap > 0) {
        err[0] = '\0';
    }
    if (text == NULL) {
        seterr(err, err_cap, 0, "no config data");
        return NULL;
    }
    if (len > CONFIG_MAX_BYTES) {
        seterr(err, err_cap, 0, "config is too large (limit %u bytes)", CONFIG_MAX_BYTES);
        return NULL;
    }
    if (memchr(text, '\0', len) != NULL) {
        seterr(err, err_cap, 0, "config contains NUL bytes");
        return NULL;
    }

    Config *cfg = config_empty();
    if (cfg == NULL) {
        seterr(err, err_cap, 0, "out of memory");
        return NULL;
    }

    Section sec;
    memset(&sec, 0, sizeof(sec));
    bool have_default = false;
    int default_line = 0;
    bool have_config = false;
    int config_line = 0;

    size_t pos = 0;
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF) {
        pos = 3;
    }
    int line_no = 0;
    char line[LINE_MAX_LEN];
    bool ok = true;

    while (pos < len) {
        size_t start = pos;
        while (pos < len && text[pos] != '\n') {
            pos++;
        }
        size_t end = pos;
        if (pos < len && text[pos] == '\n') {
            pos++;
        }
        line_no++;
        if (end > start && text[end - 1] == '\r') {
            end--;
        }
        size_t ll = end - start;
        if (ll >= sizeof(line)) {
            seterr(err, err_cap, line_no, "line too long (limit %d characters)",
                   LINE_MAX_LEN - 1);
            ok = false;
            break;
        }
        memcpy(line, text + start, ll);
        line[ll] = '\0';

        const char *b;
        const char *e;
        trim_span(line, &b, &e);
        if (b == e || *b == ';' || *b == '#') {
            if (pos >= len) {
                break;
            }
            continue;
        }
        /* Work on the trimmed text from here on. */
        memmove(line, b, (size_t)(e - b));
        line[e - b] = '\0';

        if (line[0] == '[') {
            if (!parse_section(line, line_no, cfg, &sec, &have_default, &default_line,
                               &have_config, &config_line, err, err_cap)) {
                ok = false;
                break;
            }
        } else {
            if (!sec.active) {
                seterr(err, err_cap, line_no,
                       "setting outside of a section (start with [default], [config], or "
                       "[app:<exe or pattern>])");
                ok = false;
                break;
            }
            if (!handle_kv(cfg, &sec, line, line_no, err, err_cap)) {
                ok = false;
                break;
            }
        }
        if (pos >= len) {
            break;
        }
    }

    if (ok && !finish_section(&sec, err, err_cap)) {
        ok = false;
    }
    if (!ok) {
        config_free(cfg);
        return NULL;
    }
    finalize_thresholds(cfg);
    return cfg;
}

/* Anchored glob match for an app pattern against an executable basename.
 * Both strings are already normalized to lowercase. '*' matches any run of
 * characters (including none), '?' matches exactly one character. Iterative
 * with backtracking to the last '*', no recursion and no allocation. */
static bool exe_pattern_match(const char *pat, const char *name) {
    const char *p = pat;
    const char *s = name;
    const char *star = NULL;
    const char *star_s = NULL;
    while (*s != '\0') {
        if (*p == '*') {
            star = p++;
            star_s = s;
        } else if (*p == '?' || (*p != '\0' && lower_ascii(*p) == lower_ascii(*s))) {
            p++;
            s++;
        } else if (star != NULL) {
            p = star + 1;
            s = ++star_s;
        } else {
            return false;
        }
    }
    while (*p == '*') {
        p++;
    }
    return *p == '\0';
}

/* Counts a pattern's literal and wildcard characters. */
static void pattern_score(const char *pat, size_t *literal, size_t *wildcards) {
    size_t lit = 0;
    size_t wild = 0;
    for (const char *p = pat; *p != '\0'; p++) {
        if (*p == '*' || *p == '?') {
            wild++;
        } else {
            lit++;
        }
    }
    *literal = lit;
    *wildcards = wild;
}

/* True when candidate A (lit_a/wild_a at index idx_a) is more specific than
 * B: more literal characters, then fewer wildcards (exact beats a trailing
 * '*'), then the earlier section in the file. */
static bool pattern_more_specific(size_t lit_a, size_t wild_a, size_t idx_a, size_t lit_b,
                                  size_t wild_b, size_t idx_b) {
    if (lit_a != lit_b) {
        return lit_a > lit_b;
    }
    if (wild_a != wild_b) {
        return wild_a < wild_b;
    }
    return idx_a < idx_b;
}

const Binding *config_resolve(const Config *cfg, Pedal pedal, const char *fg_exe_lower,
                              const char **profile_label) {
    if (profile_label != NULL) {
        *profile_label = NULL;
    }
    if (cfg == NULL || (int)pedal < 0 || (int)pedal >= PEDAL_COUNT) {
        return NULL;
    }
    int p = (int)pedal;
    if (fg_exe_lower != NULL && fg_exe_lower[0] != '\0') {
        /* Every matching app section that defines this pedal is a candidate;
         * the most specific pattern wins. Sections that do not mention the
         * pedal are skipped, so bindings cascade from specific to broad app
         * patterns and finally to [default]. */
        const Profile *best = NULL;
        size_t best_lit = 0;
        size_t best_wild = 0;
        size_t best_idx = 0;
        for (size_t i = 0; i < cfg->app_count; i++) {
            const Profile *app = &cfg->apps[i];
            if (!app->pedals[p].defined || !exe_pattern_match(app->exe, fg_exe_lower)) {
                continue;
            }
            size_t lit;
            size_t wild;
            pattern_score(app->exe, &lit, &wild);
            if (best == NULL ||
                pattern_more_specific(lit, wild, i, best_lit, best_wild, best_idx)) {
                best = app;
                best_lit = lit;
                best_wild = wild;
                best_idx = i;
            }
        }
        if (best != NULL) {
            if (profile_label != NULL) {
                *profile_label = best->label;
            }
            return &best->pedals[p].binding;
        }
    }
    if (cfg->base.pedals[p].defined) {
        if (profile_label != NULL) {
            *profile_label = cfg->base.label;
        }
        return &cfg->base.pedals[p].binding;
    }
    return NULL;
}

/* ---- self-test ---------------------------------------------------------- */

#ifdef CONFIG_TEST
#include <assert.h>

int config_selftest(void) {
    char err[512];
    const char *sample =
        "; comment\n"
        "[default]\n"
        "hold_threshold_ms = 300\n"
        "center.hold = \"shift+alt+d\"   ; push to talk\n"
        "\n"
        "[app:Slack.exe]\n"
        "left.tap = cmd+k\n"
        "left.hold = f13\n"
        "hold_threshold_ms = 400\n"
        "\n"
        "[app:C:\\Program Files\\NotePad.exe]\n"
        "center = none\n"
        "[app:calc]\n"
        "center.hold = ctrl+;\n"
        "center.tap = none\n"
        "right.hold_threshold_ms = 120\n"
        "right.tap = alt+left\n";

    Config *c = config_parse(sample, strlen(sample), err, sizeof(err));
    if (c == NULL) {
        fprintf(stderr, "config_selftest: parse failed: %s\n", err);
        return 1;
    }
    assert(c->app_count == 3);
    const char *label = NULL;
    const Binding *b = config_resolve(c, PEDAL_CENTER, "explorer.exe", &label);
    assert(b != NULL && b->has_hold && !b->has_press && !b->has_tap);
    assert(b->hold.vk == 'D' && b->hold.mods == (COMBO_MOD_SHIFT | COMBO_MOD_ALT));
    assert(b->hold_threshold_ms == 300);
    assert(strcmp(label, "default") == 0);

    /* Slack: left replaced with tap+hold at section threshold 400. */
    b = config_resolve(c, PEDAL_LEFT, "slack.exe", &label);
    assert(b != NULL && b->has_tap && b->has_hold && !b->has_press);
    assert(b->tap.vk == 'K' && b->tap.mods == COMBO_MOD_WIN);
    assert(b->hold.vk == 0x7C /* f13 */);
    assert(b->hold_threshold_ms == 400);
    assert(strcmp(label, "app:slack.exe") == 0);
    /* Slack: center not mentioned in the app section -> default. */
    b = config_resolve(c, PEDAL_CENTER, "slack.exe", &label);
    assert(b != NULL && b->has_hold && strcmp(label, "default") == 0);
    /* Slack: right is not defined anywhere -> disabled. */
    assert(config_resolve(c, PEDAL_RIGHT, "slack.exe", &label) == NULL);

    /* notepad: section name was normalized from a full path. */
    assert(strcmp(c->apps[1].exe, "notepad.exe") == 0);
    b = config_resolve(c, PEDAL_CENTER, "notepad.exe", &label);
    assert(b != NULL && !b->has_press && !b->has_tap && !b->has_hold);
    assert(strcmp(label, "app:notepad.exe") == 0);
    b = config_resolve(c, PEDAL_CENTER, "notepad.exe", &label);
    assert(b->hold_threshold_ms == 300); /* no override: top-level threshold */

    /* calc: [app:calc] normalized to calc.exe; quoted semicolon key works. */
    b = config_resolve(c, PEDAL_CENTER, "calc.exe", &label);
    assert(b != NULL && b->has_hold && !b->has_tap);
    assert(b->hold.vk == 0xBA && b->hold.mods == COMBO_MOD_CTRL);
    b = config_resolve(c, PEDAL_RIGHT, "calc.exe", &label);
    assert(b != NULL && b->has_tap && !b->has_hold);
    assert(b->tap.vk == 0x25 && b->tap.extended == 1 && b->tap.mods == COMBO_MOD_ALT);
    assert(b->hold_threshold_ms == 120); /* per-pedal threshold override */
    config_free(c);

    /* Wildcard app patterns: anchored glob over the normalized basename. */
    const char *wcfg =
        "[default]\n"
        "right.tap = ctrl+z\n"
        "[app:*.exe]\n"
        "left.tap = f1\n"
        "[app:Godot*.exe]\n"
        "left.tap = f2\n"
        "center.tap = f8\n"
        "[app:godot_v4.9*.exe]\n"
        "left.tap = f3\n"
        "center.tap = f4\n"
        "[app:godot_v4.9-beta1_win64.exe]\n"
        "left.tap = f5\n"
        "[app:godot_v4.8*.exe]\n"
        "left = none\n"
        "[app:tool?.exe]\n"
        "center.tap = f6\n";
    c = config_parse(wcfg, strlen(wcfg), err, sizeof(err));
    if (c == NULL) {
        fprintf(stderr, "config_selftest: wildcard parse failed: %s\n", err);
        return 1;
    }
    assert(c->app_count == 6);
    assert(strcmp(c->apps[1].exe, "godot*.exe") == 0);
    assert(strcmp(c->apps[1].label, "app:godot*.exe") == 0);

    /* Both Godot releases match godot*.exe; the more specific pattern wins. */
    b = config_resolve(c, PEDAL_LEFT, "godot_v4.9-beta1_win64.exe", &label);
    assert(b != NULL && b->has_tap && b->tap.vk == 0x74 /* f5 */);
    assert(strcmp(label, "app:godot_v4.9-beta1_win64.exe") == 0);
    b = config_resolve(c, PEDAL_CENTER, "godot_v4.9-beta1_win64.exe", &label);
    assert(b != NULL && b->tap.vk == 0x73 /* f4 */);
    assert(strcmp(label, "app:godot_v4.9*.exe") == 0);
    b = config_resolve(c, PEDAL_RIGHT, "godot_v4.9-beta1_win64.exe", &label);
    assert(b != NULL && b->tap.vk == 'Z' && strcmp(label, "default") == 0);

    b = config_resolve(c, PEDAL_LEFT, "godot_v4.9-rc1_win64.exe", &label);
    assert(b != NULL && b->tap.vk == 0x72 /* f3 */);
    assert(strcmp(label, "app:godot_v4.9*.exe") == 0);
    b = config_resolve(c, PEDAL_LEFT, "godot_v4.7-stable_win64.exe", &label);
    assert(b != NULL && b->tap.vk == 0x71 /* f2 */);
    assert(strcmp(label, "app:godot*.exe") == 0);
    b = config_resolve(c, PEDAL_CENTER, "godot_v4.7-stable_win64.exe", &label);
    assert(b != NULL && b->tap.vk == 0x77 /* f8 */);
    assert(strcmp(label, "app:godot*.exe") == 0);

    /* 'none' in the more specific pattern blocks broader patterns and default. */
    b = config_resolve(c, PEDAL_LEFT, "godot_v4.8-stable_win64.exe", &label);
    assert(b != NULL && !b->has_press && !b->has_tap && !b->has_hold);
    assert(strcmp(label, "app:godot_v4.8*.exe") == 0);
    b = config_resolve(c, PEDAL_CENTER, "godot_v4.8-stable_win64.exe", &label);
    assert(b != NULL && b->tap.vk == 0x77 /* f8 */);
    assert(strcmp(label, "app:godot*.exe") == 0);

    /* Anchoring: godot*.exe does not match a name it is not a prefix of. */
    b = config_resolve(c, PEDAL_LEFT, "mygodot_v4.9-beta1_win64.exe", &label);
    assert(b != NULL && b->tap.vk == 0x70 /* f1 */);
    assert(strcmp(label, "app:*.exe") == 0);
    assert(config_resolve(c, PEDAL_CENTER, "mygodot_v4.9-beta1_win64.exe", &label) == NULL);

    /* '?' matches exactly one character, and a non-matching app falls back. */
    b = config_resolve(c, PEDAL_CENTER, "tool1.exe", &label);
    assert(b != NULL && b->tap.vk == 0x75 /* f6 */);
    assert(strcmp(label, "app:tool?.exe") == 0);
    assert(config_resolve(c, PEDAL_CENTER, "tool12.exe", &label) == NULL);
    assert(config_resolve(c, PEDAL_CENTER, "tool.exe", &label) == NULL);
    b = config_resolve(c, PEDAL_RIGHT, "slack.exe", &label);
    assert(b != NULL && b->tap.vk == 'Z' && strcmp(label, "default") == 0);
    config_free(c);

    /* Specificity: more literal characters wins regardless of file order;
     * ties prefer fewer wildcards, then the earlier section. */
    const char *scfg =
        "[app:godot*.exe]\nleft.tap = f1\n"
        "[app:godot_v*_win64.exe]\nleft.tap = f2\n"
        "[app:godot.exe]\nleft.tap = f3\n";
    c = config_parse(scfg, strlen(scfg), err, sizeof(err));
    assert(c != NULL && c->app_count == 3);
    b = config_resolve(c, PEDAL_LEFT, "godot_v4_win64.exe", &label);
    assert(b != NULL && b->tap.vk == 0x71 /* f2 */);
    assert(strcmp(label, "app:godot_v*_win64.exe") == 0);
    /* godot.exe and godot*.exe both match with 9 literals; fewer wildcards wins. */
    b = config_resolve(c, PEDAL_LEFT, "godot.exe", &label);
    assert(b != NULL && b->tap.vk == 0x72 /* f3 */);
    assert(strcmp(label, "app:godot.exe") == 0);
    config_free(c);

    const char *tcfg =
        "[app:*godot.exe]\nleft.tap = f1\n"
        "[app:godot*.exe]\nleft.tap = f2\n";
    c = config_parse(tcfg, strlen(tcfg), err, sizeof(err));
    assert(c != NULL);
    b = config_resolve(c, PEDAL_LEFT, "godot.exe", &label);
    assert(b != NULL && b->tap.vk == 0x70 /* f1 */);
    assert(strcmp(label, "app:*godot.exe") == 0);
    config_free(c);

    /* Wildcard patterns normalize like exact names: path dropped, lowercased,
     * ".exe" appended. */
    const char *ncfg =
        "[app:C:\\Games\\Godot*]\nleft.tap = a\n"
        "[app:Tool?.EXE]\nleft.tap = b\n";
    c = config_parse(ncfg, strlen(ncfg), err, sizeof(err));
    assert(c != NULL && c->app_count == 2);
    assert(strcmp(c->apps[0].exe, "godot*.exe") == 0);
    assert(strcmp(c->apps[0].label, "app:godot*.exe") == 0);
    assert(strcmp(c->apps[1].exe, "tool?.exe") == 0);
    assert(strcmp(c->apps[1].label, "app:tool?.exe") == 0);
    config_free(c);

    /* [config] debug_level: global log verbosity, default info. Empty or
     * absent [config] leaves it at info; the section may appear anywhere. */
    const char *lcfg_default[] = {
        "",
        "[config]\n",
        "[config]\n; comment only\n",
        "[default]\nleft.tap = a\n",
        "[config]\n[default]\nleft.tap = a\n",
    };
    for (size_t i = 0; i < sizeof(lcfg_default) / sizeof(lcfg_default[0]); i++) {
        c = config_parse(lcfg_default[i], strlen(lcfg_default[i]), err, sizeof(err));
        assert(c != NULL && c->debug_level == LOG_LEVEL_INFO);
        config_free(c);
    }
    struct {
        const char *text;
        LogLevel want;
        size_t apps;
    } lvls[] = {
        {"[config]\ndebug_level = debug\n", LOG_LEVEL_DEBUG, 0},
        {"[config]\ndebug_level = INFO\n", LOG_LEVEL_INFO, 0},
        {"[config]\ndebug_level = warning\n", LOG_LEVEL_WARNING, 0},
        {"[config]\ndebug_level = Warn\n", LOG_LEVEL_WARNING, 0},
        {"[config]\ndebug_level = error\n", LOG_LEVEL_ERROR, 0},
        {"[default]\nleft.tap = a\n"
         "[config]\ndebug_level = \"Debug\" ; noisy\n"
         "[app:x.exe]\nleft.tap = b\n",
         LOG_LEVEL_DEBUG, 1},
        {"[app:x.exe]\nleft.tap = b\n"
         "[config]\ndebug_level = error\n"
         "[default]\nleft.tap = a\n",
         LOG_LEVEL_ERROR, 1},
    };
    for (size_t i = 0; i < sizeof(lvls) / sizeof(lvls[0]); i++) {
        err[0] = '\0';
        c = config_parse(lvls[i].text, strlen(lvls[i].text), err, sizeof(err));
        if (c == NULL) {
            fprintf(stderr, "config_selftest: debug_level case %zu failed: %s\n", i, err);
            return 1;
        }
        assert(c->debug_level == lvls[i].want);
        assert(c->app_count == lvls[i].apps);
        config_free(c);
    }

    /* Empty config is valid and resolves nothing. */
    c = config_parse("", 0, err, sizeof(err));
    assert(c != NULL && c->app_count == 0);
    assert(config_resolve(c, PEDAL_LEFT, NULL, NULL) == NULL);
    config_free(c);

    /* Invalid configs. */
    struct {
        const char *text;
        const char *needle;
    } bad[] = {
        {"[pedal.left]\npress = \"a\"\n", "unknown section"},
        {"[default]\npres = \"a\"\n", "unknown key"},
        {"[default]\nleft.tap = nope\n", "invalid key combo"},
        {"[default]\nleft.tap = a\nleft.tap = b\n", "duplicate key"},
        {"[app:x.exe]\napps = []\n", "unknown key"},
        {"[default]\nleft.hold_threshold_ms = 300\n", "needs a left gesture"},
        {"[default]\nleft = none\nleft.tap = a\n", "conflicts"},
        {"[default]\nleft = ctrl+a\n", "needs a gesture key"},
        {"[default]\nhold_threshold_ms = 99999999\n", "hold_threshold_ms must be"},
        {"[default]\nleft.tap = a\n[default]\nleft.tap = b\n", "duplicate [default]"},
        {"[app:Slack.exe]\nleft.tap = a\n[app:slack]\nleft.tap = b\n", "duplicate section"},
        {"[app:Godot*.exe]\nleft.tap = a\n[app:godot*]\nleft.tap = b\n", "duplicate section"},
        {"[app:godot**.exe]\nleft.tap = a\n[app:godot*.exe]\nleft.tap = b\n",
         "duplicate section"},
        {"[app:*]\nleft.tap = a\n[app:*.exe]\nleft.tap = b\n", "duplicate section"},
        {"[app:]\nleft.tap = a\n", "invalid app name"},
        {"[app:bad<name>.exe]\nleft.tap = a\n", "invalid app name"},
        {"[config]\ndebug_level = debug\n[config]\ndebug_level = info\n", "duplicate [config]"},
        {"[config]\ndebug_level = debug\ndebug_level = info\n", "duplicate debug_level"},
        {"[config]\nlevel = info\n", "use \"debug_level"},
        {"[config]\nlog_level = info\n", "use \"debug_level"},
        {"[config]\nfoo = 1\n", "unknown key \"foo\" in [config]"},
        {"[config]\nleft.tap = a\n", "unknown key \"left.tap\" in [config]"},
        {"[config]\nhold_threshold_ms = 300\n", "unknown key \"hold_threshold_ms\" in [config]"},
        {"[default]\ndebug_level = debug\n", "only allowed in the [config] section"},
        {"[app:x.exe]\ndebug_level = debug\n", "only allowed in the [config] section"},
        {"[default]\nlevel = debug\n", "unknown key \"level\""},
        {"[default]\nlog_level = debug\n", "unknown key \"log_level\""},
        {"[config]\ndebug_level = verbose\n", "debug_level must be"},
        {"[config]\ndebug_level = none\n", "debug_level must be"},
        {"[config]\ndebug_level = \"\"\n", "missing value"},
        {"left.tap = a\n", "outside of a section"},
        {"[default]\nfoo\n", "expected `key = value`"},
        {"[default]\nleft.tap = a ; ok\nleft.hold = \"ctrl+z\" trailing\n", "unexpected text"},
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        err[0] = '\0';
        c = config_parse(bad[i].text, strlen(bad[i].text), err, sizeof(err));
        if (c != NULL) {
            fprintf(stderr, "config_selftest: bad config %zu was accepted\n", i);
            config_free(c);
            return 1;
        }
        if (strstr(err, bad[i].needle) == NULL) {
            fprintf(stderr, "config_selftest: bad config %zu error \"%s\" lacks \"%s\"\n", i, err,
                    bad[i].needle);
            return 1;
        }
        config_free(c);
    }

    /* Threshold inheritance: app section with its own threshold, then per-pedal. */
    const char *t = "[default]\nhold_threshold_ms = 500\nleft.tap = a\nleft.hold = b\n"
                    "[app:two.exe]\nhold_threshold_ms = 700\nleft.tap = c\nleft.hold = d\n"
                    "left.hold_threshold_ms = 900\ncenter.tap = e\ncenter.hold = f\n"
                    "[app:one.exe]\ncenter.tap = g\ncenter.hold = h\n";
    c = config_parse(t, strlen(t), err, sizeof(err));
    assert(c != NULL);
    b = config_resolve(c, PEDAL_LEFT, "one.exe", &label);
    assert(b->hold_threshold_ms == 500);
    b = config_resolve(c, PEDAL_CENTER, "one.exe", &label);
    assert(b->hold_threshold_ms == 500);
    b = config_resolve(c, PEDAL_LEFT, "two.exe", &label);
    assert(b->hold_threshold_ms == 900);
    b = config_resolve(c, PEDAL_CENTER, "two.exe", &label);
    assert(b->hold_threshold_ms == 700);
    config_free(c);

    puts("config: ok");
    return 0;
}
#endif
