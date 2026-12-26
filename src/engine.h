/* Pure press / tap / hold state machine (no OS headers, time is injected). */
#pragma once

#include "config.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    OUT_PRESS,      /* send the combo once (down + up) */
    OUT_HOLD_START, /* combo keys go down and stay down */
    OUT_HOLD_END    /* release the held combo */
} OutputKind;

typedef enum {
    REASON_DOWN,      /* pedal went down: immediate press or hold */
    REASON_TAP,       /* released before the hold threshold */
    REASON_THRESHOLD, /* stayed down past the hold threshold */
    REASON_UP,        /* pedal went up after holding */
    REASON_RELEASED   /* forced release: focus change, reload, pause, unplug, exit */
} Reason;

#define ENGINE_MAX_OUTPUTS 4

typedef struct {
    Pedal pedal;
    OutputKind kind;
    Combo combo;
    char profile[96];
    bool has_profile; /* true when an [app:...] profile supplied the binding */
    Reason reason;
    uint64_t elapsed_ms;
} Output;

typedef enum {
    PHASE_IDLE,
    PHASE_DOWN,    /* down, nothing more to do until release (tap may fire on up) */
    PHASE_PENDING, /* down with hold + (press or tap): waiting for the threshold */
    PHASE_HOLDING  /* hold keys are down until release */
} EnginePhase;

typedef struct {
    EnginePhase phase;
    uint64_t since_ms;
    uint64_t deadline_ms;
    bool has_press;
    bool has_tap;
    bool has_hold;
    Combo press;
    Combo tap;
    Combo hold;
    bool has_profile;
    char profile[96];
} PedalPhase;

typedef struct {
    PedalPhase pedals[PEDAL_COUNT];
} Engine;

void engine_init(Engine *e);

/* Pedal went down. binding/label are the values resolved for the foreground
 * app at this moment and are copied into the engine. */
size_t engine_down(Engine *e, Pedal pedal, const Binding *binding, const char *profile_label,
                   uint64_t now_ms, Output out[ENGINE_MAX_OUTPUTS]);

/* Pedal went up. May emit HoldStart (if the deadline passed before this call)
 * followed by HoldEnd, or a single Press for a tap. */
size_t engine_up(Engine *e, Pedal pedal, uint64_t now_ms, Output out[ENGINE_MAX_OUTPUTS]);

/* Promotes pending pedals whose deadline has passed to holds. */
size_t engine_tick(Engine *e, uint64_t now_ms, Output out[ENGINE_MAX_OUTPUTS]);

/* Releases every active hold; pending taps are forgotten silently. */
size_t engine_release_all(Engine *e, Output out[ENGINE_MAX_OUTPUTS]);

/* Earliest pending deadline, or false when no pedal is waiting. */
bool engine_next_deadline(const Engine *e, uint64_t *deadline_ms);

/* Forgets all state without producing output (call after engine_release_all). */
void engine_reset(Engine *e);

/* "left press ctrl+z (on pedal down) [profile app:slack.exe]" */
void engine_describe_output(const Output *o, char *out, size_t cap);
