#include "report.h"

bool pedal_report_parse(const uint8_t *report, size_t len, PedalState *out) {
    if (report == NULL || out == NULL || len < 7 || report[0] != 0x01) {
        return false;
    }
    out->pressed[0] = report[4] != 0;
    out->pressed[1] = report[5] != 0;
    out->pressed[2] = report[6] != 0;
    return true;
}
