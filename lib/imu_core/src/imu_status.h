// imu_status.h - health counters for the IMU, read by C (alerts) and the recorder.
//
// Faults are reported separately from seizure alerts, as the project brief asks.
// Pure C++14, no Mbed: also compiled into the host unit tests.
#pragma once
#include <stdint.h>

typedef struct {
    bool     sensor_ok;          // IMU found and configured (false while it is being recovered)
    uint8_t  i2c_addr7;          // 7-bit address the IMU answered on (0x6A expected)
    uint8_t  who_am_i;           // last WHO_AM_I value read (0x6A expected; 0 = no answer)
    uint32_t samples_total;      // samples stored since boot
    uint32_t samples_missed;     // samples lost, estimated from gaps between timestamps
    uint32_t samples_saturated;  // stored samples with an axis at the +/-32767 limit
    uint32_t samples_polled;     // stored samples whose interrupt never arrived (read by the
                                 // fallback check instead; should stay near 0)
    uint32_t i2c_errors;         // failed I2C reads during normal acquisition (failures while
                                 // re-initialising are counted in `recoveries`, not here)
    uint32_t stalls;             // times no sample was stored for imu::kStallTimeoutMs
    uint32_t recoveries;         // re-initialisation attempts
    uint32_t frozen_events;      // times all six values stayed identical for imu::kFrozenSeconds
    uint32_t spurious_wakeups;   // wake-ups with no new accel data (should stay near 0)
    uint32_t gyro_late;          // accel had new data but gyro did not yet (should stay near 0)
    uint32_t int1_pulses;        // data-ready pulses seen by the interrupt (should track the ODR)
    uint32_t rate_millihz;       // effective sample rate over the ring, e.g. 52000 = 52.000 Hz
    uint32_t last_sample_ms;     // timestamp of the newest stored sample
    // The IMU's built-in functions (docs/SENSOR_NATIVE.md), counted since boot:
    uint32_t free_falls;         // free-fall events (below 312 mg for 115 ms)
    uint32_t impacts;            // wake-up events: a change of more than 3 g between samples
    uint32_t orientation_changes;// 6D orientation changes (60 degree threshold)
    uint8_t  orientation;        // the 6D position now (D6D_SRC bits XL XH YL YH ZL ZH), 0 = not yet known
    uint32_t tilts;              // tilt events (about 35 degrees from the previous position)
    uint32_t steps;              // the pedometer's count (16 bits, restarts after a recovery)
    uint32_t gestures;           // completed "I'm all right" flip gestures (flip_gesture.h)
    uint8_t  gesture_progress;   // the gesture under way now: holds counted (flip_gesture_progress)
} ImuStatus;
