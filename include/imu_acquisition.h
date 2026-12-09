// imu_acquisition.h - the sensor acquisition's interface for the detector and the alerts.
#pragma once
#include <stdint.h>
#include "imu_config.h"
#include "imu_sample.h"
#include "imu_status.h"

// Start the IMU and its thread. False if the IMU was not found; the thread keeps retrying.
bool imu_start(void);

// Copy the newest n samples into dst, oldest first; returns how many. Not from an ISR.
uint32_t imu_get_latest(ImuSample *dst, uint32_t n);

// For readers that need every sample once (the recorder); see ring_copy_from().
uint32_t imu_copy_from(uint32_t first_index, ImuSample *dst, uint32_t max,
                       uint32_t *actual_first);

// Samples stored since boot (the global index of the next one).
uint32_t imu_total_samples(void);

// Milliseconds since imu_start(), the clock of ImuSample.t_ms. Thread-safe.
uint32_t imu_now_ms(void);

// Snapshot of the health counters (Lecture 12). Not from an ISR.
ImuStatus imu_get_status(void);
