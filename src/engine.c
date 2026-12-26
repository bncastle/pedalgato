#include "engine.h"

#include <stdio.h>
#include <string.h>

void engine_init(Engine *e) {
    memset(e, 0, sizeof(*e));
}

static const char *kind_name(OutputKind k) {
    switch (k) {
        case OUT_PRESS: return "press";
        case OUT_HOLD_START: return "hold start";
        case OUT_HOLD_END: return "hold end";
        default: return "?";
    }
}

static void copy_profile(PedalPhase *ph, const char *label) {
    if (label != NULL && label[0] != '\0' && strcmp(label, "default") != 0) {
        ph->has_profile = true;
        snprintf(ph->profile, sizeof(ph->profile), "%s", label);
    } else {
        ph->has_profile = false;
        ph->profile[0] = '\0';
    }
}

static Output make_output(const PedalPhase *ph, Pedal pedal, OutputKind kind, const Combo *combo,
                          Reason reason, uint64_t elapsed_ms) {
    Output o;
    memset(&o, 0, sizeof(o));
    o.pedal = pedal;
    o.kind = kind;
    o.combo = *combo;
    o.reason = reason;
    o.elapsed_ms = elapsed_ms;
    o.has_profile = ph->has_profile;
    if (ph->has_profile) {
        memcpy(o.profile, ph->profile, sizeof(o.profile));
    }
    return o;
}

size_t engine_down(Engine *e, Pedal pedal, const Binding *binding, const char *profile_label,
                   uint64_t now_ms, Output out[ENGINE_MAX_OUTPUTS]) {
    PedalPhase *ph = &e->pedals[pedal];
    if (ph->phase != PHASE_IDLE) {
        return 0;
    }
    memset(ph, 0, sizeof(*ph));
    ph->since_ms = now_ms;
    if (binding == NULL ||
        (!binding->has_press && !binding->has_tap && !binding->has_hold)) {
        ph->phase = PHASE_DOWN;
        return 0;
    }

    ph->has_press = binding->has_press;
    ph->has_tap = binding->has_tap;
    ph->has_hold = binding->has_hold;
    ph->press = binding->press;
    ph->tap = binding->tap;
    ph->hold = binding->hold;
    copy_profile(ph, profile_label);

    if (binding->has_hold) {
        if (!binding->has_press && !binding->has_tap) {
            out[0] = make_output(ph, pedal, OUT_HOLD_START, &ph->hold, REASON_DOWN, 0);
            ph->phase = PHASE_HOLDING;
            return 1;
        }
        /* hold plus a tap action: decide at the threshold. When both press and
         * tap are present, press fires immediately and tap is the fallback. */
        ph->phase = PHASE_PENDING;
        ph->deadline_ms = now_ms + binding->hold_threshold_ms;
        if (binding->has_press && binding->has_tap) {
            out[0] = make_output(ph, pedal, OUT_PRESS, &ph->press, REASON_DOWN, 0);
            return 1;
        }
        return 0;
    }

    ph->phase = PHASE_DOWN;
    if (binding->has_press) {
        out[0] = make_output(ph, pedal, OUT_PRESS, &ph->press, REASON_DOWN, 0);
        return 1;
    }
    return 0;
}

/* Promotes one pedal from PENDING to HOLDING when its deadline has passed. */
static size_t tick_one(PedalPhase *ph, Pedal pedal, uint64_t now_ms,
                       Output out[ENGINE_MAX_OUTPUTS]) {
    if (ph->phase != PHASE_PENDING || now_ms < ph->deadline_ms) {
        return 0;
    }
    uint64_t waited = ph->deadline_ms - ph->since_ms;
    out[0] = make_output(ph, pedal, OUT_HOLD_START, &ph->hold, REASON_THRESHOLD, waited);
    ph->phase = PHASE_HOLDING;
    return 1;
}

size_t engine_tick(Engine *e, uint64_t now_ms, Output out[ENGINE_MAX_OUTPUTS]) {
    size_t n = 0;
    for (int p = 0; p < PEDAL_COUNT; p++) {
        n += tick_one(&e->pedals[p], (Pedal)p, now_ms, out + n);
    }
    return n;
}

size_t engine_up(Engine *e, Pedal pedal, uint64_t now_ms, Output out[ENGINE_MAX_OUTPUTS]) {
    PedalPhase *ph = &e->pedals[pedal];
    size_t n = 0;

    /* A release after the deadline without an intervening tick still counts
     * as a hold: HoldStart then HoldEnd. */
    if (ph->phase == PHASE_PENDING) {
        n += tick_one(ph, pedal, now_ms, out + n);
    }

    switch (ph->phase) {
        case PHASE_IDLE:
            break;
        case PHASE_DOWN:
            if (ph->has_tap) {
                out[n++] = make_output(ph, pedal, OUT_PRESS, &ph->tap, REASON_TAP,
                                       now_ms - ph->since_ms);
            }
            ph->phase = PHASE_IDLE;
            break;
        case PHASE_PENDING: {
            /* Released before the threshold: tap wins, else press acts as the tap. */
            const Combo *c = ph->has_tap ? &ph->tap : &ph->press;
            out[n++] = make_output(ph, pedal, OUT_PRESS, c, REASON_TAP, now_ms - ph->since_ms);
            ph->phase = PHASE_IDLE;
            break;
        }
        case PHASE_HOLDING:
            out[n++] = make_output(ph, pedal, OUT_HOLD_END, &ph->hold, REASON_UP,
                                   now_ms - ph->since_ms);
            ph->phase = PHASE_IDLE;
            break;
    }
    return n;
}

size_t engine_release_all(Engine *e, Output out[ENGINE_MAX_OUTPUTS]) {
    size_t n = 0;
    for (int p = 0; p < PEDAL_COUNT; p++) {
        PedalPhase *ph = &e->pedals[p];
        if (ph->phase == PHASE_HOLDING) {
            out[n++] = make_output(ph, (Pedal)p, OUT_HOLD_END, &ph->hold, REASON_RELEASED, 0);
        }
        memset(ph, 0, sizeof(*ph)); /* pending taps and down states are dropped */
    }
    return n;
}

bool engine_next_deadline(const Engine *e, uint64_t *deadline_ms) {
    bool found = false;
    uint64_t best = 0;
    for (int p = 0; p < PEDAL_COUNT; p++) {
        const PedalPhase *ph = &e->pedals[p];
        if (ph->phase == PHASE_PENDING && (!found || ph->deadline_ms < best)) {
            found = true;
            best = ph->deadline_ms;
        }
    }
    if (found && deadline_ms != NULL) {
        *deadline_ms = best;
    }
    return found;
}

void engine_reset(Engine *e) {
    memset(e, 0, sizeof(*e));
}

void engine_describe_output(const Output *o, char *out, size_t cap) {
    char combo[64];
    combo_format(&o->combo, combo, sizeof(combo));
    char why[64];
    switch (o->reason) {
        case REASON_DOWN:
            snprintf(why, sizeof(why), "on pedal down");
            break;
        case REASON_TAP:
            snprintf(why, sizeof(why), "tap, released after %llu ms",
                     (unsigned long long)o->elapsed_ms);
            break;
        case REASON_THRESHOLD:
            snprintf(why, sizeof(why), "held past %llu ms threshold",
                     (unsigned long long)o->elapsed_ms);
            break;
        case REASON_UP:
            snprintf(why, sizeof(why), "released after %llu ms",
                     (unsigned long long)o->elapsed_ms);
            break;
        case REASON_RELEASED:
            snprintf(why, sizeof(why), "forced release");
            break;
        default:
            snprintf(why, sizeof(why), "?");
            break;
    }
    if (o->has_profile) {
        snprintf(out, cap, "%s %s %s (%s) [profile %s]", pedal_name(o->pedal), kind_name(o->kind),
                 combo, why, o->profile);
    } else {
        snprintf(out, cap, "%s %s %s (%s)", pedal_name(o->pedal), kind_name(o->kind), combo, why);
    }
}
