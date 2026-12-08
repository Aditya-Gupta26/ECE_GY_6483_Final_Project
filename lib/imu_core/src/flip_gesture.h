// flip_gesture.h - the wearer's "I'm all right" gesture for the two-stage alert
// (docs/ROADMAP.md L2-8): turn the wrist palm-up and back palm-down, twice.
//
// The IMU sees it as the watch face alternating between facing up and facing down: the
// 6D orientation function's ZH and ZL positions. The chip does the orientation (D6D_SRC,
// read with every sample; docs/SENSOR_NATIVE.md); this code only checks the sequence and
// that the wrist is held still in each position, which the chip cannot do at 52 Hz.
//
// The gesture: five alternating still holds (for example down, up, down, up, down: four
// turns), each lasting kGestureHoldMs with every gyro sample under kGestureStillDps, the
// fifth finished at most kGestureMaxMs after the watch turned away from the first position
// (so looking at the LED for a while before starting, still or not, costs nothing). Why
// each rule:
//   - the holds: a convulsing arm cannot hold still for 0.5 s again and again, while
//     someone who was brushing stops to make the gesture;
//   - the two faces, alternating, whichever comes first: the watch can be worn either way up;
//   - movement, not stillness: after a seizure the person lies still (postictal), so
//     stillness alone must never count as a response;
//   - 10 s, not the roadmap's 4 s: on the wrist (2026-12-08) a slow flip sequence held each
//     position for about 2 s and took 9 s (6 s, the first choice, rejected it). Four
//     180-degree turns with still holds are what make it safe, not speed; the team judged
//     these looser limits safe on 2026-12-08;
//   - "still" is under 40 deg/s: a hand held up in the air trembles at 20-30 deg/s (the
//     first limit, 30, kept breaking the holds); seizure jerks reach hundreds of deg/s.
//
// Pure C++14, no Mbed: compiled into the firmware (acquisition thread) and the host tests.
#pragma once
#include <stdint.h>

namespace imu {
constexpr uint32_t kGestureHoldMs   = 500;     // each position held this long
constexpr uint32_t kGestureMaxMs    = 10000;   // from leaving the first position to the end of the last hold
constexpr float    kGestureStillDps = 40.0f;   // "held still": every gyro sample under this
constexpr uint8_t  kGestureHolds    = 5;       // alternating holds: four turns
constexpr uint8_t  kSixdZh = 0x20;             // D6D_SRC: face up (Z axis up)
constexpr uint8_t  kSixdZl = 0x10;             // D6D_SRC: face down
}  // namespace imu

struct FlipGesture {
    uint8_t  face;          // face of the hold in progress (kSixdZh / kSixdZl), 0 = not holding
    uint32_t hold_since;    // when the hold in progress began
    bool     hold_counted;  // the hold in progress has already been counted
    uint8_t  holds;         // alternating holds counted so far
    uint8_t  last_face;     // face of the last counted hold
    uint32_t first_ms;      // when the wrist left the first position (the time limit starts)
    uint32_t left_ms;       // the last moment the watch faced the way of the last counted position
};

void flip_gesture_reset(FlipGesture *g);

// One sample, in time order: its timestamp, the D6D_SRC byte read with it and its raw gyro
// (counts). Returns true when the gesture is complete; it then starts over.
bool flip_gesture_update(FlipGesture *g, uint32_t t_ms, uint8_t d6d_src, const int16_t gyro[3]);

// How far a gesture has got: the alternating holds counted so far (0 = none, 1 = the first
// position held, 2-4 = that many minus one turns done; back to 1 once it can no longer
// finish in time). The two-stage alert gives extra time to a gesture that advanced to 3 or
// more (two turns) while its window was open.
inline uint8_t flip_gesture_progress(const FlipGesture *g) { return g->holds; }
