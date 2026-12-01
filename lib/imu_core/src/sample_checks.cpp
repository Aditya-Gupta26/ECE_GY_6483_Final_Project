// sample_checks.cpp - see sample_checks.h
#include "sample_checks.h"

uint32_t imu_missed_between(uint32_t prev_t_ms, uint32_t t_ms, uint32_t period_us)
{
    if (period_us == 0) return 0;
    uint32_t dt_ms = t_ms - prev_t_ms;                 // unsigned: correct across wrap-around
    uint64_t dt_us = (uint64_t)dt_ms * 1000u;
    uint64_t periods = (dt_us + period_us / 2u) / period_us;   // round to nearest
    return periods > 1u ? (uint32_t)(periods - 1u) : 0u;
}

uint32_t imu_rate_millihz(uint32_t n, uint32_t t_first_ms, uint32_t t_last_ms)
{
    if (n < 2u) return 0;
    uint32_t span_ms = t_last_ms - t_first_ms;
    if (span_ms == 0u) return 0;
    // (n - 1) intervals in span_ms ms -> intervals per second * 1000, rounded.
    uint64_t mhz = ((uint64_t)(n - 1u) * 1000000u + span_ms / 2u) / span_ms;
    return mhz > UINT32_MAX ? 0u : (uint32_t)mhz;   // impossible input: can't be computed
}

void frozen_init(FrozenDetector *f)
{
    f->has_last = false;
    f->run = 0;
    f->reported = false;
}

bool frozen_update(FrozenDetector *f, const ImuSample *s, uint32_t run_len)
{
    bool fire = false;
    if (f->has_last && imu_same_values(&f->last, s)) {
        f->run++;
        if (f->run >= run_len && !f->reported) {
            f->reported = true;
            fire = true;
        }
    } else {
        f->run = 0;
        f->reported = false;
    }
    f->last = *s;
    f->has_last = true;
    return fire;
}
