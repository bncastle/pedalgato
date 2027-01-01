/* Console test runner for the pure core modules. */
#include "../src/config.h"
#include "../src/engine.h"
#include "../src/keys.h"
#include "../src/loglevel.h"
#include "../src/report.h"

#include <stdio.h>
#include <string.h>

int keys_selftest(void);
int config_selftest(void);

static int failures = 0;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                              \
        }                                                                            \
    } while (0)

static Binding mk(const char *press, const char *tap, const char *hold, uint32_t thr) {
    Binding b;
    memset(&b, 0, sizeof(b));
    char err[128];
    if (press != NULL) {
        CHECK(combo_parse(press, &b.press, err, sizeof(err)));
        b.has_press = true;
    }
    if (tap != NULL) {
        CHECK(combo_parse(tap, &b.tap, err, sizeof(err)));
        b.has_tap = true;
    }
    if (hold != NULL) {
        CHECK(combo_parse(hold, &b.hold, err, sizeof(err)));
        b.has_hold = true;
    }
    b.hold_threshold_ms = thr;
    return b;
}

static void check_out(const Output *o, Pedal pedal, OutputKind kind, const char *combo_fmt,
                      Reason reason) {
    char buf[64];
    CHECK(o->pedal == pedal);
    CHECK(o->kind == kind);
    combo_format(&o->combo, buf, sizeof(buf));
    if (strcmp(buf, combo_fmt) != 0) {
        fprintf(stderr, "expected combo %s, got %s\n", combo_fmt, buf);
        failures++;
    }
    CHECK(o->reason == reason);
}

static void test_engine(void) {
    const uint32_t T = 250;
    Engine e;
    Output out[ENGINE_MAX_OUTPUTS];
    Binding b;
    size_t n;

    /* press fires on down only */
    engine_init(&e);
    b = mk("ctrl+z", NULL, NULL, T);
    n = engine_down(&e, PEDAL_LEFT, &b, NULL, 1000, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_LEFT, OUT_PRESS, "ctrl+z", REASON_DOWN);
    CHECK(engine_tick(&e, 6000, out) == 0);
    CHECK(engine_up(&e, PEDAL_LEFT, 6000, out) == 0);
    CHECK(e.pedals[PEDAL_LEFT].phase == PHASE_IDLE);

    /* hold spans down to up */
    engine_init(&e);
    b = mk(NULL, NULL, "shift+alt+d", T);
    n = engine_down(&e, PEDAL_CENTER, &b, NULL, 1000, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_CENTER, OUT_HOLD_START, "alt+shift+d", REASON_DOWN);
    uint64_t dl;
    CHECK(!engine_next_deadline(&e, &dl));
    n = engine_up(&e, PEDAL_CENTER, 4000, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_CENTER, OUT_HOLD_END, "alt+shift+d", REASON_UP);
    CHECK(out[0].elapsed_ms == 3000);

    /* tap-or-hold: released before the threshold -> tap (press+hold) */
    engine_init(&e);
    b = mk("a", NULL, "b", T);
    CHECK(engine_down(&e, PEDAL_RIGHT, &b, NULL, 1000, out) == 0);
    CHECK(engine_next_deadline(&e, &dl) && dl == 1250);
    CHECK(engine_tick(&e, 1100, out) == 0);
    n = engine_up(&e, PEDAL_RIGHT, 1120, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_RIGHT, OUT_PRESS, "a", REASON_TAP);
    CHECK(out[0].elapsed_ms == 120);
    CHECK(!engine_next_deadline(&e, &dl));

    /* tap-or-hold: stays down past threshold -> hold */
    engine_init(&e);
    CHECK(engine_down(&e, PEDAL_RIGHT, &b, NULL, 1000, out) == 0);
    n = engine_tick(&e, 1250, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_RIGHT, OUT_HOLD_START, "b", REASON_THRESHOLD);
    CHECK(out[0].elapsed_ms == 250);
    n = engine_up(&e, PEDAL_RIGHT, 1900, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_RIGHT, OUT_HOLD_END, "b", REASON_UP);
    CHECK(out[0].elapsed_ms == 900);

    /* late release without tick still counts as a hold */
    engine_init(&e);
    CHECK(engine_down(&e, PEDAL_RIGHT, &b, NULL, 1000, out) == 0);
    n = engine_up(&e, PEDAL_RIGHT, 1400, out);
    CHECK(n == 2);
    check_out(&out[0], PEDAL_RIGHT, OUT_HOLD_START, "b", REASON_THRESHOLD);
    check_out(&out[1], PEDAL_RIGHT, OUT_HOLD_END, "b", REASON_UP);

    /* unbound / disabled pedals are silent */
    engine_init(&e);
    CHECK(engine_down(&e, PEDAL_LEFT, NULL, NULL, 1000, out) == 0);
    CHECK(engine_up(&e, PEDAL_LEFT, 2000, out) == 0);
    Binding disabled;
    memset(&disabled, 0, sizeof(disabled));
    CHECK(engine_down(&e, PEDAL_LEFT, &disabled, NULL, 1000, out) == 0);
    CHECK(engine_up(&e, PEDAL_LEFT, 2000, out) == 0);

    /* release_all ends holds and drops pending taps */
    engine_init(&e);
    Binding hold_b = mk(NULL, NULL, "b", T);
    Binding pend_b = mk("a", NULL, "c", T);
    engine_down(&e, PEDAL_CENTER, &hold_b, NULL, 1000, out);
    engine_down(&e, PEDAL_RIGHT, &pend_b, NULL, 1000, out);
    n = engine_release_all(&e, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_CENTER, OUT_HOLD_END, "b", REASON_RELEASED);
    CHECK(e.pedals[PEDAL_CENTER].phase == PHASE_IDLE);
    CHECK(e.pedals[PEDAL_RIGHT].phase == PHASE_IDLE);
    CHECK(!engine_next_deadline(&e, &dl));
    CHECK(engine_tick(&e, 5000, out) == 0);
    CHECK(engine_up(&e, PEDAL_CENTER, 5000, out) == 0);

    /* release_all after tail promotion returns only HoldEnd */
    engine_init(&e);
    engine_down(&e, PEDAL_RIGHT, &pend_b, NULL, 1000, out);
    CHECK(engine_tick(&e, 1300, out) == 1);
    n = engine_release_all(&e, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_RIGHT, OUT_HOLD_END, "c", REASON_RELEASED);

    /* pedals are independent */
    engine_init(&e);
    engine_down(&e, PEDAL_CENTER, &hold_b, NULL, 1000, out);
    b = mk("a", NULL, NULL, T);
    n = engine_down(&e, PEDAL_LEFT, &b, NULL, 1010, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_LEFT, OUT_PRESS, "a", REASON_DOWN);
    n = engine_up(&e, PEDAL_CENTER, 1020, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_CENTER, OUT_HOLD_END, "b", REASON_UP);

    /* tap alone fires on release */
    engine_init(&e);
    b = mk(NULL, "shift+4", NULL, T);
    CHECK(engine_down(&e, PEDAL_LEFT, &b, NULL, 1000, out) == 0);
    CHECK(engine_tick(&e, 99999, out) == 0);
    n = engine_up(&e, PEDAL_LEFT, 1500, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_LEFT, OUT_PRESS, "shift+4", REASON_TAP);
    CHECK(out[0].elapsed_ms == 500);

    /* press + tap: press on down, tap on release */
    engine_init(&e);
    b = mk("ctrl+k", "ctrl+u", NULL, T);
    n = engine_down(&e, PEDAL_LEFT, &b, NULL, 1000, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_LEFT, OUT_PRESS, "ctrl+k", REASON_DOWN);
    n = engine_up(&e, PEDAL_LEFT, 1100, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_LEFT, OUT_PRESS, "ctrl+u", REASON_TAP);

    /* press + tap + hold: press immediately, then tap or hold */
    engine_init(&e);
    b = mk("ctrl+k", "ctrl+u", "f13", T);
    n = engine_down(&e, PEDAL_LEFT, &b, NULL, 1000, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_LEFT, OUT_PRESS, "ctrl+k", REASON_DOWN);
    n = engine_up(&e, PEDAL_LEFT, 1100, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_LEFT, OUT_PRESS, "ctrl+u", REASON_TAP);

    engine_init(&e);
    n = engine_down(&e, PEDAL_LEFT, &b, NULL, 1000, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_LEFT, OUT_PRESS, "ctrl+k", REASON_DOWN);
    n = engine_tick(&e, 1250, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_LEFT, OUT_HOLD_START, "f13", REASON_THRESHOLD);
    n = engine_up(&e, PEDAL_LEFT, 1500, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_LEFT, OUT_HOLD_END, "f13", REASON_UP);

    /* tap + hold without press */
    engine_init(&e);
    b = mk(NULL, "ctrl+u", "f13", T);
    CHECK(engine_down(&e, PEDAL_LEFT, &b, NULL, 1000, out) == 0);
    n = engine_up(&e, PEDAL_LEFT, 1100, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_LEFT, OUT_PRESS, "ctrl+u", REASON_TAP);
    engine_down(&e, PEDAL_LEFT, &b, NULL, 2000, out);
    CHECK(engine_tick(&e, 2250, out) == 1);
    check_out(&out[0], PEDAL_LEFT, OUT_HOLD_START, "f13", REASON_THRESHOLD);

    /* zero threshold promotes on the next tick at the same timestamp */
    engine_init(&e);
    b = mk("a", NULL, "b", 0);
    CHECK(engine_down(&e, PEDAL_RIGHT, &b, NULL, 1000, out) == 0);
    CHECK(engine_next_deadline(&e, &dl) && dl == 1000);
    n = engine_tick(&e, 1000, out);
    CHECK(n == 1);
    check_out(&out[0], PEDAL_RIGHT, OUT_HOLD_START, "b", REASON_THRESHOLD);
    CHECK(out[0].elapsed_ms == 0);

    /* earliest deadline across pedals */
    engine_init(&e);
    Binding p100 = mk("a", NULL, "b", 100);
    Binding p50 = mk("a", NULL, "b", 50);
    engine_down(&e, PEDAL_LEFT, &p100, NULL, 1000, out);
    engine_down(&e, PEDAL_CENTER, &p50, NULL, 1000, out);
    CHECK(engine_next_deadline(&e, &dl) && dl == 1050);
    n = engine_tick(&e, 1100, out);
    CHECK(n == 2);
    check_out(&out[0], PEDAL_LEFT, OUT_HOLD_START, "b", REASON_THRESHOLD);
    check_out(&out[1], PEDAL_CENTER, OUT_HOLD_START, "b", REASON_THRESHOLD);

    /* profile label is carried to outputs only for app profiles */
    engine_init(&e);
    b = mk("a", NULL, NULL, T);
    n = engine_down(&e, PEDAL_LEFT, &b, "app:slack.exe", 1000, out);
    CHECK(n == 1 && out[0].has_profile && strcmp(out[0].profile, "app:slack.exe") == 0);
    engine_init(&e);
    n = engine_down(&e, PEDAL_LEFT, &b, "default", 1000, out);
    CHECK(n == 1 && !out[0].has_profile);

    /* duplicate down while already down is ignored */
    engine_init(&e);
    Binding press_a = mk("a", NULL, NULL, T);
    CHECK(engine_down(&e, PEDAL_LEFT, &press_a, NULL, 1000, out) == 1);
    CHECK(engine_down(&e, PEDAL_LEFT, &press_a, NULL, 1100, out) == 0);
    CHECK(engine_up(&e, PEDAL_LEFT, 1200, out) == 0);

    /* describe output */
    char text[160];
    engine_init(&e);
    engine_down(&e, PEDAL_LEFT, &b, "app:slack.exe", 1000, out);
    engine_describe_output(&out[0], text, sizeof(text));
    CHECK(strcmp(text, "left press a (on pedal down) [profile app:slack.exe]") == 0);
}

static void test_report(void) {
    PedalState s;
    const uint8_t left[] = {1, 0, 3, 0, 1, 0, 0, 0};
    const uint8_t center[] = {1, 0, 3, 0, 0, 1, 0, 0};
    const uint8_t right[] = {1, 0, 3, 0, 0, 0, 1, 0};
    const uint8_t none[] = {1, 0, 3, 0, 0, 0, 0, 0};
    const uint8_t shortr[] = {1, 0, 3};
    const uint8_t foreign[] = {2, 0, 3, 0, 1, 0, 0, 0};
    memset(&s, 0xAA, sizeof(s));
    CHECK(pedal_report_parse(left, sizeof(left), &s) && s.pressed[0] && !s.pressed[1] && !s.pressed[2]);
    CHECK(pedal_report_parse(center, sizeof(center), &s) && !s.pressed[0] && s.pressed[1] && !s.pressed[2]);
    CHECK(pedal_report_parse(right, sizeof(right), &s) && !s.pressed[0] && !s.pressed[1] && s.pressed[2]);
    CHECK(pedal_report_parse(none, sizeof(none), &s) && !s.pressed[0] && !s.pressed[1] && !s.pressed[2]);
    CHECK(!pedal_report_parse(shortr, sizeof(shortr), &s));
    CHECK(!pedal_report_parse(foreign, sizeof(foreign), &s));
    CHECK(!pedal_report_parse(NULL, 0, &s));
}

static void test_loglevel(void) {
    LogLevel lvl = LOG_LEVEL_INFO;
    CHECK(log_level_parse("debug", &lvl) && lvl == LOG_LEVEL_DEBUG);
    CHECK(log_level_parse("info", &lvl) && lvl == LOG_LEVEL_INFO);
    CHECK(log_level_parse("warning", &lvl) && lvl == LOG_LEVEL_WARNING);
    CHECK(log_level_parse("warn", &lvl) && lvl == LOG_LEVEL_WARNING);
    CHECK(log_level_parse("error", &lvl) && lvl == LOG_LEVEL_ERROR);
    CHECK(log_level_parse("DeBuG", &lvl) && lvl == LOG_LEVEL_DEBUG);
    CHECK(log_level_parse("WARN", &lvl) && lvl == LOG_LEVEL_WARNING);
    CHECK(!log_level_parse("verbose", &lvl));
    CHECK(!log_level_parse("", &lvl));
    CHECK(!log_level_parse("none", &lvl));
    CHECK(!log_level_parse(NULL, &lvl));

    CHECK(strcmp(log_level_name(LOG_LEVEL_DEBUG), "debug") == 0);
    CHECK(strcmp(log_level_name(LOG_LEVEL_INFO), "info") == 0);
    CHECK(strcmp(log_level_name(LOG_LEVEL_WARNING), "warning") == 0);
    CHECK(strcmp(log_level_name(LOG_LEVEL_ERROR), "error") == 0);

    /* Minimum-severity filtering: configured level hides messages below it. */
    CHECK(log_level_enabled(LOG_LEVEL_DEBUG, LOG_LEVEL_DEBUG));
    CHECK(log_level_enabled(LOG_LEVEL_DEBUG, LOG_LEVEL_INFO));
    CHECK(log_level_enabled(LOG_LEVEL_DEBUG, LOG_LEVEL_WARNING));
    CHECK(log_level_enabled(LOG_LEVEL_DEBUG, LOG_LEVEL_ERROR));

    CHECK(!log_level_enabled(LOG_LEVEL_INFO, LOG_LEVEL_DEBUG));
    CHECK(log_level_enabled(LOG_LEVEL_INFO, LOG_LEVEL_INFO));
    CHECK(log_level_enabled(LOG_LEVEL_INFO, LOG_LEVEL_WARNING));
    CHECK(log_level_enabled(LOG_LEVEL_INFO, LOG_LEVEL_ERROR));

    CHECK(!log_level_enabled(LOG_LEVEL_WARNING, LOG_LEVEL_DEBUG));
    CHECK(!log_level_enabled(LOG_LEVEL_WARNING, LOG_LEVEL_INFO));
    CHECK(log_level_enabled(LOG_LEVEL_WARNING, LOG_LEVEL_WARNING));
    CHECK(log_level_enabled(LOG_LEVEL_WARNING, LOG_LEVEL_ERROR));

    CHECK(!log_level_enabled(LOG_LEVEL_ERROR, LOG_LEVEL_DEBUG));
    CHECK(!log_level_enabled(LOG_LEVEL_ERROR, LOG_LEVEL_INFO));
    CHECK(!log_level_enabled(LOG_LEVEL_ERROR, LOG_LEVEL_WARNING));
    CHECK(log_level_enabled(LOG_LEVEL_ERROR, LOG_LEVEL_ERROR));
}

int main(void) {
    int rc = 0;
    rc |= keys_selftest();
    rc |= config_selftest();
    test_engine();
    test_report();
    test_loglevel();
    if (rc != 0 || failures != 0) {
        fprintf(stderr, "tests failed (%d core failures, %d check failures)\n", rc, failures);
        return 1;
    }
    puts("engine: ok");
    puts("report: ok");
    puts("loglevel: ok");
    puts("all tests passed");
    return 0;
}
