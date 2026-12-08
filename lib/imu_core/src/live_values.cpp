// live_values.cpp - see live_values.h.
#include "live_values.h"

#include <stdio.h>

namespace live {
namespace {
uint32_t cap(uint32_t v, uint32_t max) { return v > max ? max : v; }

// A non-negative float rounded to a whole number, capped.
uint32_t rounded(float v, float scale, uint32_t max)
{
    if (!(v > 0.0f)) return 0;   // also NaN
    const float x = v * scale + 0.5f;
    return x >= static_cast<float>(max) ? max : static_cast<uint32_t>(x);
}
}  // namespace

unsigned format(const Values &v, char out[kLines][kLineMax + 1])
{
    const int prob = v.prob_pct < -1 ? -1 : (v.prob_pct > 100 ? 100 : v.prob_pct);
    snprintf(out[0], kLineMax + 1, "D,%u,%u,%d,%u,%u", static_cast<unsigned>(cap(v.state, 9)),
             static_cast<unsigned>(cap(v.score, 100)), prob, static_cast<unsigned>(cap(v.level1, 100)),
             static_cast<unsigned>(cap(v.flags, 63)));
    snprintf(out[1], kLineMax + 1, "M,%lu,%lu,%lu,%u",
             static_cast<unsigned long>(rounded(v.acc_rms_g, 1000.0f, 99999)),
             static_cast<unsigned long>(rounded(v.gyro_rms_dps, 1.0f, 9999)),
             static_cast<unsigned long>(rounded(v.f_dom_hz, 10.0f, 999)),
             static_cast<unsigned>(cap(v.orientation, 63)));
    snprintf(out[2], kLineMax + 1, "H,%u,%lu,%lu,%lu", v.sensor_ok ? 1u : 0u,
             static_cast<unsigned long>(cap(v.missed, 99999)),
             static_cast<unsigned long>(cap(v.i2c_errors, 99999)),
             static_cast<unsigned long>(cap(v.rate_millihz / 10u + (v.rate_millihz % 10u >= 5u ? 1u : 0u), 9999)));
    snprintf(out[3], kLineMax + 1, "U,%lu,%lu,%lu,%lu", static_cast<unsigned long>(cap(v.free_falls, 999)),
             static_cast<unsigned long>(cap(v.impacts, 999)), static_cast<unsigned long>(cap(v.tilts, 9999)),
             static_cast<unsigned long>(cap(v.steps, 65535)));
    snprintf(out[4], kLineMax + 1, "G,%lu,%lu,%u", static_cast<unsigned long>(cap(v.gestures, 99999)),
             static_cast<unsigned long>(cap(v.orientation_changes, 99999)),
             static_cast<unsigned>(cap(v.gesture_progress, 9)));
    snprintf(out[5], kLineMax + 1, "B,%lu,%u,%u", static_cast<unsigned long>(cap(v.battery_mv, 9999)),
             static_cast<unsigned>(cap(v.battery_percent, 100)), v.charging ? 1u : 0u);
    return kLines;
}
}  // namespace live
