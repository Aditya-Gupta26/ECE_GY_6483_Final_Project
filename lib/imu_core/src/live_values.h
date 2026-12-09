// live_values.h - the dashboard's live values: six lines of at most 20 bytes, sent once a second
// on their own characteristic (c6b1d0e3-...) so they never delay an alert. D detector,
// M motion, H health, U IMU counters, G gestures, B battery; fields in live_values.cpp.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace live {
constexpr unsigned kLines = 6;
constexpr size_t kLineMax = 20;   // bytes per line, without the terminating NUL

enum : unsigned {
    kLiveValid = 1u << 0,
    kLiveStill = 1u << 1,       // the wrist was still in the newest second
    kLiveNetWaiting = 1u << 2,
    kLivePrompt = 1u << 3,
    kLiveHeld = 1u << 4,        // an alert waits for the end of the response window
    kLiveCancelled = 1u << 5,
};

struct Values {
    unsigned state = 0;         // the status code sent as "S,n" (0-4)
    unsigned score = 0;         // 0-100
    int prob_pct = -1;          // model probability x 100; -1: no model
    unsigned level1 = 0;        // the Level 1 score (the safety net), 0-100
    unsigned flags = 0;
    float acc_rms_g = 0.0f;     // movement of the last 4 s (gravity removed)
    float gyro_rms_dps = 0.0f;
    float f_dom_hz = 0.0f;      // rhythm frequency, 0 = none
    unsigned orientation = 0;   // 6D position bits
    bool sensor_ok = false;
    uint32_t missed = 0, i2c_errors = 0, rate_millihz = 0;
    uint32_t free_falls = 0, impacts = 0, tilts = 0, steps = 0;
    uint32_t gestures = 0, orientation_changes = 0;
    unsigned gesture_progress = 0;
    uint32_t battery_mv = 0;         // 0: not read
    unsigned battery_percent = 0;
    bool charging = false;
};

// Writes the six NUL-terminated lines; oversized numbers are capped. Returns the line count.
unsigned format(const Values &v, char out[kLines][kLineMax + 1]);
}  // namespace live
