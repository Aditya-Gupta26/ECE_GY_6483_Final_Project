// sample_checks.h - data-quality checks used by the acquisition thread.
//
// Pure C++14, no Mbed: also compiled into the host unit tests.
#pragma once
#include <stdint.h>
#include "imu_sample.h"

// How many samples are missing between two consecutive stored samples, from their
// timestamps. The gap is rounded to the nearest whole number of periods; one period
// means nothing is missing. Timing wobble of up to half a period is tolerated.
// Works across uint32_t wrap-around of the millisecond clock.
uint32_t imu_missed_between(uint32_t prev_t_ms, uint32_t t_ms, uint32_t period_us);

// Sample rate in milli-hertz from n samples spanning t_first_ms .. t_last_ms
// (e.g. 521 samples over 10000 ms -> 52000). Returns 0 if it can't be computed.
uint32_t imu_rate_millihz(uint32_t n, uint32_t t_first_ms, uint32_t t_last_ms);

// Spots a frozen sensor: the same six raw values over and over.
typedef struct {
    ImuSample last;      // previous sample
    bool      has_last;  // false until the first sample arrives
    uint32_t  run;       // consecutive samples identical to the one before
    bool      reported;  // this run has already been reported
} FrozenDetector;

void frozen_init(FrozenDetector *f);

// Feed every stored sample. Returns true exactly once per frozen run: on the sample
// where `run_len` consecutive repeats are reached. Any change in values resets it.
bool frozen_update(FrozenDetector *f, const ImuSample *s, uint32_t run_len);
