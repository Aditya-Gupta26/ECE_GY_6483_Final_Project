// sample_checks.h - data-quality checks for the acquisition thread.
#pragma once
#include <stdint.h>
#include "imu_sample.h"

// Samples missing between two stored timestamps (rounded to whole periods, wrap-safe).
uint32_t imu_missed_between(uint32_t prev_t_ms, uint32_t t_ms, uint32_t period_us);

// Sample rate in milli-hertz (521 samples over 10000 ms -> 52000); 0 if not computable.
uint32_t imu_rate_millihz(uint32_t n, uint32_t t_first_ms, uint32_t t_last_ms);

// Spots a frozen sensor: the same six raw values over and over.
typedef struct {
    ImuSample last;
    bool      has_last;
    uint32_t  run;       // consecutive samples identical to the one before
    bool      reported;  // this run has already been reported
} FrozenDetector;

void frozen_init(FrozenDetector *f);

// True once per frozen run, when run_len repeats are reached; any change resets it.
bool frozen_update(FrozenDetector *f, const ImuSample *s, uint32_t run_len);
