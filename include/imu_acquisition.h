// imu_acquisition.h - Task A's interface for B (detection) and C (alerts).
//
// See docs/INTERFACE.md for how to use it.
#pragma once
#include <stdint.h>
#include "imu_config.h"
#include "imu_sample.h"
#include "imu_status.h"

// Power the IMU, configure it and start the acquisition thread. Call once at start-up.
// Returns true if the IMU was found and configured. If it returns false the thread
// still runs and keeps retrying (watch ImuStatus.sensor_ok), so the device stays up
// and can report the fault.
bool imu_start(void);

// Copy the newest n samples into dst, oldest first. Returns how many were copied
// (fewer than n during the first seconds after boot).
// Thread-safe; never call from an ISR. Holds the lock only while copying.
// B: once per second, n = imu::kWindowLen (the latest 4 s), then compute on the copy.
uint32_t imu_get_latest(ImuSample *dst, uint32_t n);

// For readers that must see every sample exactly once (the recorder): copy up to
// `max` samples starting at global index first_index. See ring_copy_from() for details.
uint32_t imu_copy_from(uint32_t first_index, ImuSample *dst, uint32_t max,
                       uint32_t *actual_first);

// Number of samples stored since boot (= global index of the next sample).
uint32_t imu_total_samples(void);

// Milliseconds since imu_start(): the same clock as ImuSample.t_ms. Thread-safe.
uint32_t imu_now_ms(void);

// Snapshot of the health counters (Lecture 12: report faults separately from alerts).
// Thread-safe; never call from an ISR.
ImuStatus imu_get_status(void);
