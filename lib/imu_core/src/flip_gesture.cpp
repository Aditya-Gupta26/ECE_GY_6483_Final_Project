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

    // Still: |gyro| under the limit, compared squared in counts (no square root).
    const int64_t limit = static_cast<int64_t>(imu::kGestureStillDps / imu::kGyroDpsPerLsb);
    int64_t m2 = 0;
    for (int i = 0; i < 3; i++) m2 += static_cast<int64_t>(gyro[i]) * gyro[i];
    const bool still = m2 < limit * limit;

    // A gesture that can no longer finish in time is over: the position held last becomes the
    // first of a new one. (Without this a half-made gesture from minutes before stayed "under
    // way" and delayed an alert by the two-stage alert's extra time: found on the board,
    // 2026-12-08.)
    if (g->holds >= 2 && static_cast<uint32_t>(t_ms - g->first_ms) > imu::kGestureMaxMs) g->holds = 1;
    // Still in the last counted position, moving or not: the turn has not begun (a hand
    // hovering face up while its owner reads the LED does not use up the time limit).
    if (g->holds > 0 && face == g->last_face) g->left_ms = t_ms;
    if (face == 0 || !still) {   // turning, or on its side: no hold in progress
        g->face = 0;
        return false;
    }
    if (face != g->face) {       // a new hold begins
        g->face = face;
        g->hold_since = t_ms;
        g->hold_counted = false;
    }
    if (g->hold_counted) return false;   // this position is already counted
    if (static_cast<uint32_t>(t_ms - g->hold_since) < imu::kGestureHoldMs) return false;
    g->hold_counted = true;      // this hold is complete
    const uint32_t prev_left = g->left_ms;   // when the previous counted position was left
    g->left_ms = t_ms;

    if (g->holds == 0 || face == g->last_face) {
        // The first position, or the same position again (a pause or a wobble): not a turn.
        if (g->holds <= 1) {
            g->holds = 1;
            g->last_face = face;
        }
        return false;
    }
    // A turn into the other position.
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
