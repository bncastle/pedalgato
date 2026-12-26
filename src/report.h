/* Stream Deck Pedal input-report parsing (pure, testable). */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    bool pressed[3]; /* left, center, right */
} PedalState;

/* Input reports look like [0x01, 0x00, count, 0x00, left, center, right, ...].
 * Returns true when the report is a pedal report (at least 7 bytes, ID 0x01). */
bool pedal_report_parse(const uint8_t *report, size_t len, PedalState *out);
