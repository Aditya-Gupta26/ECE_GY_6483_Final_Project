// flip_gesture.h - the wearer's "I'm all right" gesture: palm up and back down, twice. The
// IMU's 6D function gives the face (D6D_SRC ZH/ZL); this code checks the order of the holds
// and that each is held still, which the chip cannot do.
#pragma once
#include <stdint.h>

namespace imu {
// Five alternating still holds: a convulsing arm cannot hold still again and again, and
// requiring movement keeps stillness (as after a seizure) from ever counting as an answer.
constexpr uint32_t kGestureHoldMs   = 500;     // each position held this long
constexpr uint32_t kGestureMaxMs    = 10000;   // from leaving the first position to the end of the last hold
constexpr float    kGestureStillDps = 40.0f;   // "held still": every gyro sample under this
constexpr uint8_t  kGestureHolds    = 5;       // alternating holds: four turns
constexpr uint8_t  kSixdZh = 0x20;             // D6D_SRC: face up (Z axis up)
constexpr uint8_t  kSixdZl = 0x10;             // D6D_SRC: face down
}  // namespace imu

struct FlipGesture {
    uint8_t  face;          // face of the hold in progress (kSixdZh / kSixdZl), 0 = not holding
    uint32_t hold_since;
    bool     hold_counted;
    uint8_t  holds;
    uint8_t  last_face;
    uint32_t first_ms;      // when the wrist left the first position (the time limit starts)
    uint32_t left_ms;       // the last time the watch faced the last counted position
};

void flip_gesture_reset(FlipGesture *g);

// Feed samples in time order (with the D6D_SRC byte); true when the gesture completes.
bool flip_gesture_update(FlipGesture *g, uint32_t t_ms, uint8_t d6d_src, const int16_t gyro[3]);

// Holds counted so far (0-4); falls back to 1 once the gesture can no longer finish in time.
inline uint8_t flip_gesture_progress(const FlipGesture *g) { return g->holds; }
