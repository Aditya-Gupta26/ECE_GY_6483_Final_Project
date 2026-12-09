// hil_motion.cpp - see hil_motion.h.
#include "hil_motion.h"

#include <math.h>

#include "imu_config.h"

void hil_motion_inject(ImuSample *w, uint32_t n) { hil_motion_inject_from(w, n, 20000u); }

void hil_motion_inject_from(ImuSample *w, uint32_t n, uint32_t start_ms)
{
    constexpr uint32_t kStart = 20000u, kEnd = 50000u;
    constexpr unsigned kMaxJerks = 160;
    static uint32_t onset_ms[kMaxJerks];
    static float dir[kMaxJerks][3];
    static unsigned jerks = 0;
    if (jerks == 0) {
        float t = static_cast<float>(kStart), gap = 200.0f;
        uint32_t lcg = 12345u;
        while (t < static_cast<float>(kEnd) && jerks < kMaxJerks) {
            onset_ms[jerks] = static_cast<uint32_t>(t);
            float d[3];
            for (unsigned k = 0; k < 3; k++) {
                lcg = lcg * 1664525u + 1013904223u;
                d[k] = (k == 0 ? 1.0f : 0.0f) + 0.25f * (static_cast<float>(lcg >> 8) / 16777216.0f - 0.5f) * 2.0f;
            }
            const float norm = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (unsigned k = 0; k < 3; k++) dir[jerks][k] = d[k] / norm;
            jerks++;
            t += gap;
            gap *= 1.02f;
        }
    }
    const float kTwoPi = 6.2831853f;
    for (uint32_t i = 0; i < n; i++) {
        // shifted onto the table's own time, so start_ms = 20000 is the self-test exactly
        if (static_cast<int32_t>(w[i].t_ms - start_ms) < 0) continue;
        const uint32_t t = w[i].t_ms - start_ms + kStart;
        if (t >= kEnd + 200u) continue;
        float a[3] = {0.0f, 0.0f, 1.0f}, g = 0.0f;
        for (unsigned k = 0; k < jerks; k++) {
            if (onset_ms[k] > t) break;
            const float u = static_cast<float>(t - onset_ms[k]) / 120.0f;   // a jerk lasts 120 ms
            if (u >= 1.0f) continue;
            const float p = 3.0f * sinf(kTwoPi * u) * expf(-2.0f * u);
            for (unsigned j = 0; j < 3; j++) a[j] += p * dir[k][j];
            g += 400.0f * cosf(kTwoPi * u) * expf(-2.0f * u);
        }
        for (unsigned j = 0; j < 3; j++) w[i].acc[j] = static_cast<int16_t>(a[j] / imu::kAccGPerLsb);
        w[i].gyro[0] = static_cast<int16_t>(g / imu::kGyroDpsPerLsb);
    }
}

void hil_shaking_inject(ImuSample *w, uint32_t n, uint32_t start_ms)
{
    const float kTwoPi = 6.2831853f, kHz = 4.3f, kG = 2.5f;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t rel = w[i].t_ms - start_ms;
        if (static_cast<int32_t>(rel) < 0 || rel >= 30000u) continue;
        const float ph = kTwoPi * kHz * static_cast<float>(rel) / 1000.0f;
        w[i].acc[0] = static_cast<int16_t>(kG * sinf(ph) / imu::kAccGPerLsb);
        w[i].acc[1] = static_cast<int16_t>(0.3f * kG * sinf(ph + 1.0f) / imu::kAccGPerLsb);
        w[i].acc[2] = static_cast<int16_t>(1.0f / imu::kAccGPerLsb);
        w[i].gyro[0] = 0;
        w[i].gyro[1] = 0;
        w[i].gyro[2] = static_cast<int16_t>(250.0f * cosf(ph) / imu::kGyroDpsPerLsb);
    }
}
