/* INI-style configuration model and parser. No OS headers: pure C, testable. */
#pragma once

#include "keys.h"
#include "loglevel.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PEDAL_COUNT 3
#define DEFAULT_HOLD_THRESHOLD_MS 250u
#define MAX_HOLD_THRESHOLD_MS 3600000u
#define MAX_APP_PROFILES 64
#define CONFIG_MAX_BYTES (256u * 1024u)
#define EXE_NAME_MAX 80

typedef enum {
    PEDAL_LEFT = 0,
    PEDAL_CENTER = 1,
    PEDAL_RIGHT = 2
} Pedal;

const char *pedal_name(Pedal p);

/* Gesture semantics for one pedal in one section:
 *   press : fire once on pedal down
 *   tap   : fire once on release when the pedal was not treated as a hold
 *   hold  : hold the combo down while the pedal is held
 * With hold + (press or tap), nothing fires until the threshold passes; a
 * release before the threshold fires tap (or press if tap is not set), and
 * passing the threshold starts the hold. This matches laminar-terrace's
 * press/hold behavior when using `press` and `hold`.
 */
typedef struct {
    bool has_press;
    bool has_tap;
    bool has_hold;
    Combo press;
    Combo tap;
    Combo hold;
    uint32_t hold_threshold_ms;
} Binding;

typedef struct {
    bool defined; /* false: this section does not mention the pedal at all */
    bool threshold_set;
    uint32_t threshold_ms;
    Binding binding;
} PedalSlot;

typedef struct {
    char label[96]; /* "default" or "app:<exe or pattern>" */
    char exe[EXE_NAME_MAX];
    bool has_hold_threshold;
    uint32_t hold_threshold_ms;
    PedalSlot pedals[PEDAL_COUNT];
} Profile;

typedef struct {
    Profile base;
    Profile apps[MAX_APP_PROFILES];
    size_t app_count;
    LogLevel debug_level; /* [config] debug_level; default LOG_LEVEL_INFO */
} Config;

/* Parses INI text. Returns NULL on error and writes a message like
 * "line 4: unknown key \"foo\"" into err. */
Config *config_parse(const char *text, size_t len, char *err, size_t err_cap);

/* Empty valid config (every pedal disabled). */
Config *config_empty(void);

void config_free(Config *cfg);

/* Returns the binding for `pedal` given the foreground executable's lowercase
 * basename (e.g. "slack.exe", may be NULL/""). App sections may use the glob
 * wildcards '*' (any run, including empty) and '?' (one character); matching
 * is anchored and case-insensitive against the whole basename.
 *
 * Every matching app section that mentions the pedal is a candidate. The most
 * specific one wins: more literal characters, then fewer wildcards (so an
 * exact name beats a trailing '*'), then the earlier section in the file. A
 * section that mentions a pedal (including "<pedal> = none") replaces less
 * specific app layers and [default] for that pedal; unmentioned pedals fall
 * through to broader matching sections and finally to [default]. Sets
 * *profile_label to the label to report (the winning app section, otherwise
 * "default"). */
const Binding *config_resolve(const Config *cfg, Pedal pedal, const char *fg_exe_lower,
                              const char **profile_label);

/* Normalizes an executable name or app pattern: basename only, ASCII
 * lowercase, ensures ".exe", collapses runs of '*'. '*' and '?' are kept as
 * wildcards; all other filename-invalid characters are rejected. Returns
 * false if the result is empty or contains invalid characters. */
bool normalize_exe_name(const char *in, char *out, size_t cap);

#ifdef CONFIG_TEST
int config_selftest(void);
#endif
