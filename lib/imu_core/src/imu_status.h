// imu_status.h - IMU health counters, reported separately from seizure alerts.
#pragma once
#include <stdint.h>

typedef struct {
    bool     sensor_ok;          // IMU found and configured (false while it is being recovered)
    uint8_t  i2c_addr7;
    uint8_t  who_am_i;           // last WHO_AM_I value read (0x6A expected; 0 = no answer)
    uint32_t samples_total;
    uint32_t samples_missed;     // samples lost, estimated from gaps between timestamps
    uint32_t samples_saturated;
    uint32_t samples_polled;     // interrupt never arrived; read by the fallback poll
    uint32_t i2c_errors;         // during normal acquisition only, not while re-initialising
    uint32_t stalls;
    uint32_t recoveries;
    uint32_t frozen_events;
    uint32_t spurious_wakeups;
    uint32_t gyro_late;          // accel had new data but gyro did not yet (should stay near 0)
    uint32_t int1_pulses;
    uint32_t rate_millihz;       // effective sample rate over the ring, e.g. 52000 = 52.000 Hz
    uint32_t last_sample_ms;
    // The IMU's built-in functions, counted since boot:
    uint32_t free_falls;
    uint32_t impacts;            // wake-up events: a change of more than 3 g between samples
    uint32_t orientation_changes;// 6D orientation changes (60 degree threshold)
    uint8_t  orientation;        // the 6D position now (D6D_SRC bits XL XH YL YH ZL ZH), 0 = not yet known
    uint32_t tilts;              // tilt events (about 35 degrees from the previous position)
    uint32_t steps;              // the pedometer's count (16 bits, restarts after a recovery)
    uint32_t gestures;
    uint8_t  gesture_progress;   // the gesture under way now: holds counted (flip_gesture_progress)
} ImuStatus;
