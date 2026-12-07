// test_detector_l2.cpp - the Level 2 detector (synapsense::DetectorL2) end to end on
// synthetic motion: windows of 208 samples every second, as loop() runs it.
#include <math.h>
#include <stdio.h>

#include <array>
#include <functional>
#include <random>
#include <vector>

#include "hil_motion.h"
#include "imu_config.h"
#include "motion_detector.h"

using synapsense::DetectorL2;
using synapsense::State;

static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static const double PI = 3.14159265358979;

static int16_t q(double v, double per)
{
    long c = lround(v / per);
    if (c > 32767) c = 32767;
    if (c < -32768) c = -32768;
    return static_cast<int16_t>(c);
}

// seconds of motion at 52 Hz: acc(t) in g, gyro(t) in deg/s
static std::vector<ImuSample> record(double seconds, std::function<void(double, double *, double *)> fn)
{
    std::vector<ImuSample> v(static_cast<size_t>(seconds * 52));
    for (size_t i = 0; i < v.size(); i++) {
        const double t = static_cast<double>(i) / 52.0;
        double a[3] = {0, 0, 1}, w[3] = {0, 0, 0};
        fn(t, a, w);
        v[i].t_ms = 100000u + static_cast<uint32_t>(static_cast<double>(i) * 1000.0 / 52.0);
        for (size_t k = 0; k < 3; k++) { v[i].acc[k] = q(a[k], imu::kAccGPerLsb); v[i].gyro[k] = q(w[k], imu::kGyroDpsPerLsb); }
    }
    return v;
}

struct Run { std::vector<double> events_s; std::vector<unsigned> paths; State last; bool all_valid; };

static Run run(const std::vector<ImuSample> &s)
{
    DetectorL2 d;
    Run r{{}, {}, State::Monitoring, true};
    for (size_t n = imu::kWindowLen; n <= s.size(); n += 52) {
        const auto res = d.update(&s[n - imu::kWindowLen], imu::kWindowLen, s[n - 1].t_ms);
        r.all_valid = r.all_valid && res.valid;
        if (res.newEvent) {
            r.events_s.push_back((s[n - 1].t_ms - s[0].t_ms) / 1000.0);
            r.paths.push_back(d.alertPath());
        }
        r.last = res.state;
    }
    return r;
}

// clonic-like jerking between t0 and t1: pulses with growing gaps and random directions
static std::function<void(double, double *, double *)> jerking(double t0, double t1, double peak, unsigned seed)
{
    auto times = std::make_shared<std::vector<double>>();
    auto dirs = std::make_shared<std::vector<std::array<double, 3>>>();
    std::mt19937 rng(seed);
    std::normal_distribution<double> n01(0, 1);
    double x = t0, gap = 0.2;
    while (x < t1) {
        times->push_back(x);
        std::array<double, 3> d = {1 + 0.25 * n01(rng), 0.25 * n01(rng), 0.25 * n01(rng)};
        const double n = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (auto &c : d) c /= n;
        dirs->push_back(d);
        x += gap;
        gap *= 1.02;   // slowing down
    }
    return [=](double t, double *a, double *w) {
        for (size_t k = 0; k < times->size(); k++) {
            const double u = (t - (*times)[k]) / 0.12;
            if (u >= 0 && u < 1) {
                const double p = peak * sin(2 * PI * u) * exp(-2 * u);
                for (size_t j = 0; j < 3; j++) a[j] += p * (*dirs)[k][j];
                w[0] += 400 * p / peak * cos(2 * PI * u);
            }
        }
    };
}

int main()
{
    printf("rest: no alert\n");
    {
        auto r = run(record(60, [](double, double *, double *) {}));
        CHECK(r.events_s.empty());
        CHECK(r.last == State::Monitoring);
        CHECK(r.all_valid);
    }
    printf("seizure-like jerking (10 s rest, 40 s jerking, 40 s still): one alert, by the model\n");
    {
        auto j = jerking(10, 50, 3.0, 1);
        auto r = run(record(90, [&](double t, double *a, double *w) { j(t, a, w); }));
        CHECK(r.events_s.size() == 1);
        if (!r.events_s.empty()) {
            printf("  alert %.1f s after the jerking started, path %u\n", r.events_s[0] - 10, r.paths[0]);
            CHECK(r.events_s[0] - 10 <= 15.0);
            CHECK(r.paths[0] == 1);
        }
        CHECK(r.last == State::Monitoring);   // re-armed after the stillness
    }
    printf("a 6 s burst of the same jerking: no alert\n");
    {
        auto j = jerking(10, 16, 3.0, 2);
        auto r = run(record(50, [&](double t, double *a, double *w) { j(t, a, w); }));
        CHECK(r.events_s.empty());
    }
    printf("never silent: 30 s of strong steady shaking alerts\n");
    {
        auto r = run(record(50, [](double t, double *a, double *w) {
            if (t >= 10 && t < 40) {
                a[0] += 3.0 * sin(2 * PI * 4.0 * t);
                a[1] += 1.0 * cos(2 * PI * 4.0 * t);
                w[0] += 600 * cos(2 * PI * 4.0 * t);
            }
        }));
        CHECK(r.events_s.size() == 1);
        if (!r.events_s.empty()) {
            printf("  alert %.1f s after the shaking started, path %u\n", r.events_s[0] - 10, r.paths[0]);
            CHECK(r.events_s[0] - 10 <= 22.0);
            if (r.paths[0] == 2) CHECK(r.events_s[0] - 10 >= 15.0);   // the safety net needs 16 of 20
        }
    }
    printf("one alert per episode, even with a 3 s pause\n");
    {
        auto j1 = jerking(10, 30, 3.0, 3), j2 = jerking(33, 60, 3.0, 4);
        auto r = run(record(100, [&](double t, double *a, double *w) { j1(t, a, w); j2(t, a, w); }));
        CHECK(r.events_s.size() == 1);
    }
    printf("two episodes separated by 40 s of stillness: two alerts\n");
    {
        auto j1 = jerking(10, 40, 3.0, 5), j2 = jerking(80, 110, 3.0, 6);
        auto r = run(record(140, [&](double t, double *a, double *w) { j1(t, a, w); j2(t, a, w); }));
        CHECK(r.events_s.size() == 2);
    }
    printf("invalid windows (sensor fault, short windows): never an alert\n");
    {
        DetectorL2 d;
        bool any = false;
        for (uint32_t t = 1000; t < 60000; t += 1000) {
            const auto r1 = d.update(nullptr, 0, t);
            any = any || r1.newEvent || r1.valid;
        }
        CHECK(!any);
        auto s = record(10, [](double, double *, double *) {});
        const auto r2 = d.update(s.data(), 100, s[99].t_ms);
        CHECK(!r2.valid && !r2.newEvent);
    }
    printf("the hardware self-test motion (xiao_hil): one alert, as the board will see it\n");
    {
        // a still IMU from t = 1 s to 90 s; every second loop() copies the newest 208 samples
        // and the self-test replaces them with its motion before the detector runs
        std::vector<ImuSample> still(90 * 52);
        for (size_t i = 0; i < still.size(); i++) {
            still[i].t_ms = 1000u + static_cast<uint32_t>(static_cast<double>(i) * 1000.0 / 52.0);
            still[i].acc[2] = q(1.0, imu::kAccGPerLsb);
        }
        DetectorL2 d;
        std::vector<double> ev;
        for (size_t n = imu::kWindowLen; n <= still.size(); n += 52) {
            std::vector<ImuSample> w(still.begin() + static_cast<long>(n - imu::kWindowLen), still.begin() + static_cast<long>(n));
            hil_motion_inject(w.data(), static_cast<uint32_t>(w.size()));
            const auto r = d.update(w.data(), imu::kWindowLen, w.back().t_ms);
            if (r.newEvent) ev.push_back(w.back().t_ms / 1000.0);
        }
        CHECK(ev.size() == 1);
        if (!ev.empty()) { printf("  alert at %.1f s (motion from 20 s), path %u\n", ev[0], d.alertPath()); CHECK(ev[0] >= 20 && ev[0] <= 35); }
    }
    printf("\ndetector L2: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
