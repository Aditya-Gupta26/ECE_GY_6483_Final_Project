// test_calibration.cpp - the first-wear calibration (lib/imu_core/src/rest_calibration.h):
// what it measures, when it refuses, the stored record, and what it does to the stillness
// check of features.cpp.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <random>
#include <vector>

#include "features.h"
#include "imu_config.h"
#include "rest_calibration.h"

static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int16_t q(double v, double per)
{
    long c = lround(v / per);
    if (c > 32767) c = 32767;
    if (c < -32768) c = -32768;
    return static_cast<int16_t>(c);
}

// A resting wrist: gravity of `mag` g along +Z (tilted a little), gyro noise of sd dps per axis.
static std::vector<ImuSample> rest(double seconds, double mag, double sd, unsigned seed, uint32_t t0 = 1000)
{
    std::mt19937 rng(seed);
    std::normal_distribution<double> n(0, 1);
    std::vector<ImuSample> v(static_cast<size_t>(seconds * 52));
    for (size_t i = 0; i < v.size(); i++) {
        v[i].t_ms = t0 + static_cast<uint32_t>(static_cast<double>(i) * 1000.0 / 52.0);
        const double a[3] = {0.10 * mag + 0.002 * n(rng), -0.20 * mag + 0.002 * n(rng), 0.9747 * mag + 0.002 * n(rng)};
        for (size_t k = 0; k < 3; k++) {
            v[i].acc[k] = q(a[k], imu::kAccGPerLsb);
            v[i].gyro[k] = q(sd * n(rng), imu::kGyroDpsPerLsb);
        }
    }
    return v;
}

static cal::Result run(const std::vector<ImuSample> &s, cal::Values *out, uint32_t extra_ms = 0)
{
    cal::Calibrator c;
    c.start(s.front().t_ms);
    for (const auto &x : s) c.add(x);
    CHECK(c.poll(s.front().t_ms + 1000, out) == cal::Result::Running);
    return c.poll(s.front().t_ms + cal::kDurationMs + extra_ms, out);
}

// The 95th percentile of |gyro| of the samples, as the calibrator's bins see it.
static double p95(const std::vector<ImuSample> &s)
{
    std::vector<double> m;
    for (const auto &x : s) {
        double w2 = 0;
        for (int k = 0; k < 3; k++) w2 += pow(x.gyro[k] * static_cast<double>(imu::kGyroDpsPerLsb), 2);
        m.push_back(sqrt(w2));
    }
    std::sort(m.begin(), m.end());
    return m[static_cast<size_t>(0.95 * static_cast<double>(m.size()))];
}

// The fraction of 1 s windows (of the last second of each 4 s window) judged still.
static double still_fraction(const std::vector<ImuSample> &s)
{
    int still = 0, n = 0;
    for (size_t end = imu::kWindowLen; end <= s.size(); end += 52) {
        synapsense::WindowFeatures f;
        if (!synapsense::compute_features(&s[end - imu::kWindowLen], imu::kWindowLen, &f)) continue;
        n++;
        still += f.still ? 1 : 0;
    }
    return n ? static_cast<double>(still) / n : 0.0;
}

int main()
{
    printf("a resting wrist reading 1.024 g with a 3 dps tremor: measured, bounded\n");
    {
        const auto s = rest(16, 1.024, 3.0, 1);
        cal::Values v;
        CHECK(run(s, &v) == cal::Result::Ok);
        CHECK(fabs(v.mag_ref_g - 1.024) < 0.002);
        const double want = std::min(20.0, std::max(8.0, 1.5 * p95(s)));
        printf("    rest %.4f g; tremor p95 %.2f dps -> stillness limit %.2f dps (expected %.2f)\n",
               static_cast<double>(v.mag_ref_g), p95(s), static_cast<double>(v.still_dps), want);
        CHECK(fabs(v.still_dps - want) <= 1.5 * 0.25 + 1e-6);   // one 0.25 dps bin
        CHECK(v.gravity[2] > 0.97f && fabs(v.gravity[0] - 0.10f) < 0.01f);
    }
    printf("bounds: a tiny tremor gives 8 dps (the default), a large one 20 dps (the cap)\n");
    {
        cal::Values v;
        CHECK(run(rest(16, 1.0, 0.3, 2), &v) == cal::Result::Ok && v.still_dps == 8.0f);
        CHECK(run(rest(16, 1.0, 6.0, 3), &v) == cal::Result::Ok && v.still_dps == 20.0f);
    }
    printf("refusals: moved (one 60 dps sample), reading out of range, too few samples\n");
    {
        cal::Values v;
        v.mag_ref_g = 0.5f;   // must stay untouched on a refusal
        auto s = rest(16, 1.0, 1.0, 4);
        s[400].gyro[1] = q(60, imu::kGyroDpsPerLsb);
        cal::Calibrator c;
        c.start(s.front().t_ms);
        for (const auto &x : s) c.add(x);
        CHECK(c.poll(s.front().t_ms + 2000, &v) == cal::Result::Moved);   // at once, not after 15 s
        CHECK(v.mag_ref_g == 0.5f);
        CHECK(run(rest(16, 1.07, 1.0, 5), &v) == cal::Result::OutOfRange);
        CHECK(run(rest(16, 0.93, 1.0, 6), &v) == cal::Result::OutOfRange);
        CHECK(run(rest(8, 1.0, 1.0, 7), &v) == cal::Result::TooFew);
        CHECK(v.mag_ref_g == 0.5f);
    }
    printf("the same samples fed again (the 4 s windows overlap) count once\n");
    {
        const auto s = rest(16, 1.02, 2.0, 8);
        cal::Calibrator c;
        c.start(s.front().t_ms);
        for (size_t end = 208; end <= s.size(); end += 52)
            for (size_t i = end - 208; i < end; i++) c.add(s[i]);
        cal::Values a, b;
        CHECK(c.poll(s.front().t_ms + cal::kDurationMs, &a) == cal::Result::Ok);
        CHECK(run(s, &b) == cal::Result::Ok);
        CHECK(a.mag_ref_g == b.mag_ref_g && a.still_dps == b.still_dps);
        CHECK(c.poll(s.front().t_ms + cal::kDurationMs + 5000, &a) == cal::Result::Idle);   // once
    }
    printf("the stored record: round trip; erased flash, corruption, other versions and out-of-bounds values refused\n");
    {
        cal::Values v, back;
        v.mag_ref_g = 1.024f; v.still_dps = 12.0f; v.gravity[0] = 0.1f; v.gravity[1] = -0.2f; v.gravity[2] = 0.97f;
        cal::Record r;
        cal::record_pack(v, &r);
        CHECK(cal::record_unpack(&r, &back) && back.mag_ref_g == 1.024f && back.still_dps == 12.0f && back.gravity[1] == -0.2f);
        cal::Record erased;
        memset(&erased, 0xFF, sizeof erased);
        back = cal::Values();
        CHECK(!cal::record_unpack(&erased, &back) && back.mag_ref_g == 1.0f);
        cal::Record bad = r;
        reinterpret_cast<uint8_t *>(&bad)[10] ^= 0x01;
        CHECK(!cal::record_unpack(&bad, &back));
        cal::Record old = r;
        old.version = 2;
        old.crc = cal::crc32(&old, offsetof(cal::Record, crc));
        CHECK(!cal::record_unpack(&old, &back));
        cal::Values wild = v;
        wild.still_dps = 40.0f;   // outside the bounds, with a valid CRC
        cal::record_pack(wild, &old);
        CHECK(!cal::record_unpack(&old, &back));
        CHECK(cal::crc32("123456789", 9) == 0xCBF43926u);   // the standard CRC-32 check value
    }
    printf("the stillness check before and after calibration, on a resting wrist (1.024 g, 4 dps tremor)\n");
    {
        const auto s = rest(60, 1.024, 4.0, 9);
        synapsense::features_set_stillness(1.0f, 8.0f);
        const double before = still_fraction(s);
        cal::Values v;
        CHECK(run(std::vector<ImuSample>(s.begin(), s.begin() + 16 * 52), &v) == cal::Result::Ok);
        synapsense::features_set_stillness(v.mag_ref_g, v.still_dps);
        const double after = still_fraction(s);
        printf("    still in %.0f%% of seconds before, %.0f%% after (limit %.1f dps)\n", 100 * before, 100 * after,
               static_cast<double>(v.still_dps));
        CHECK(before < 0.5);
        CHECK(after > 0.9);
        // jerking is never "still", calibrated or not
        auto j = s;
        for (size_t i = 0; i < j.size(); i += 10) j[i].gyro[0] = q(300, imu::kGyroDpsPerLsb);
        CHECK(still_fraction(j) == 0.0);
        synapsense::features_set_stillness(1.0f, 8.0f);
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
