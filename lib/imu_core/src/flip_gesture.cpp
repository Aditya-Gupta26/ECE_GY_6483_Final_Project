// flip_gesture.cpp - see flip_gesture.h.
#include "flip_gesture.h"

#include "imu_config.h"

void flip_gesture_reset(FlipGesture *g)
{
    g->face = 0;
    g->hold_since = 0;
    g->hold_counted = false;
    g->holds = 0;
    g->last_face = 0;
    g->first_ms = 0;
    g->left_ms = 0;
}

bool flip_gesture_update(FlipGesture *g, uint32_t t_ms, uint8_t d6d_src, const int16_t gyro[3])
{
    uint8_t face = 0;
    if (d6d_src & imu::kSixdZh) face = imu::kSixdZh;
    else if (d6d_src & imu::kSixdZl) face = imu::kSixdZl;

    const int64_t limit = static_cast<int64_t>(imu::kGestureStillDps / imu::kGyroDpsPerLsb);
    int64_t m2 = 0;
    for (int i = 0; i < 3; i++) m2 += static_cast<int64_t>(gyro[i]) * gyro[i];
    const bool still = m2 < limit * limit;

    // A gesture too old to finish restarts from the last position, so it cannot delay an alert.
    if (g->holds >= 2 && static_cast<uint32_t>(t_ms - g->first_ms) > imu::kGestureMaxMs) g->holds = 1;
    // Still facing the last counted position: the turn has not begun, so the clock waits.
    if (g->holds > 0 && face == g->last_face) g->left_ms = t_ms;
    if (face == 0 || !still) {   // turning, or on its side: no hold in progress
        g->face = 0;
        return false;
    }
    if (face != g->face) {
        g->face = face;
        g->hold_since = t_ms;
        g->hold_counted = false;
    }
    if (g->hold_counted) return false;
    if (static_cast<uint32_t>(t_ms - g->hold_since) < imu::kGestureHoldMs) return false;
    g->hold_counted = true;
    const uint32_t prev_left = g->left_ms;
    g->left_ms = t_ms;

    if (g->holds == 0 || face == g->last_face) {
        // The first position, or the same position again (a pause or a wobble): not a turn.
        if (g->holds <= 1) {
            g->holds = 1;
            g->last_face = face;
        }
        return false;
    }
    if (g->holds == 1) g->first_ms = prev_left;   // the time limit starts when the first position was left
    if (static_cast<uint32_t>(t_ms - g->first_ms) > imu::kGestureMaxMs) {
        // Too slow: start over, with the position just left as the first.
        g->holds = 1;
        g->first_ms = prev_left;
    }
    g->holds++;
    g->last_face = face;
    if (g->holds < imu::kGestureHolds) return false;
    g->holds = 0;                // complete; this hold does not start the next gesture
    return true;
}
