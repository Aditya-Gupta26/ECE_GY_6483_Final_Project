// live_values.h - the dashboard's live values (docs/ROADMAP.md appendix A).
//
// Once a second the board sends six short text lines on their own Bluetooth
// characteristic (c6b1d0e3-...), separate from the alert characteristic, so they never
// overwrite or delay an alert. Each line is at most 20 bytes (one notification at the
// default ATT MTU) and in the same comma style as the alert messages:
//
//   D,state,score,prob,level1,flags      the detector (prob: model probability x 100, -1 = no model)
//   M,acc_mg,gyro_dps,fdom_x10,orient    the motion of the last 4 s, and the 6D position
//   H,ok,missed,i2c_errors,rate_x100     sensor health (rate in 1/100 Hz)
//   U,falls,impacts,tilts,steps          the IMU's built-in counters since boot
//   G,gestures,orient_changes,progress   flip gestures, 6D orientation changes, the gesture under way (holds, 0-4)
//   B,mv,percent,charging                the battery (battery.h); 0,0,0 when not read yet
//
// flags: kLiveValid, kLiveStill, kLiveNetWaiting, kLivePrompt, kLiveHeld, kLiveCancelled.
// A number too large for its place is sent as its largest value.
//
// Pure C++14, no Mbed: firmware glue and host tests.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace live {
constexpr unsigned kLines = 6;
constexpr size_t kLineMax = 20;   // bytes per line, without the terminating NUL

enum : unsigned {
    kLiveValid = 1u << 0,       // the detector's window was usable
    kLiveStill = 1u << 1,       // the wrist was still in the newest second
    kLiveNetWaiting = 1u << 2,  // the safety net is waiting for the seizure sequence
    kLivePrompt = 1u << 3,      // the stage-1 prompt is showing on the watch
    kLiveHeld = 1u << 4,        // an alert waits for the end of the response window
    kLiveCancelled = 1u << 5,   // the wearer cancelled this episode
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
    unsigned gesture_progress = 0;   // holds of the gesture under way (flip_gesture_progress)
    uint32_t battery_mv = 0;         // 0: not read
    unsigned battery_percent = 0;
    bool charging = false;
};

// Writes the six lines into out (each NUL-terminated). Returns the number of lines.
unsigned format(const Values &v, char out[kLines][kLineMax + 1]);
}  // namespace live
