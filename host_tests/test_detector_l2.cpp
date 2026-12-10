// test_detector_l2.cpp - DetectorL2 end to end on synthetic motion, run as loop() runs it.
#include <math.h>
#include <stdio.h>

#include <algorithm>
#include <array>
#include <functional>
#include <random>
#include <vector>

#include "hil_motion.h"
#include "imu_config.h"
#include "motion_detector.h"
#include "rate_trend_vectors.h"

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
        gap *= 1.02;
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
    // Steady strong shaking: the model ignores it; the safety net waits for sequence evidence.
    auto shaking = [](double t0, double t1, double hz) {
        return [=](double t, double *a, double *w) {
            if (t >= t0 && t < t1) {
                a[0] += 3.0 * sin(2 * PI * hz * t);
                a[1] += 1.0 * cos(2 * PI * hz * t);
                w[0] += 600 * cos(2 * PI * hz * t);
            }
        };
    };
    printf("never silent: 30 s of strong steady shaking, then the wrist lies still: one alert\n");
    {
        auto sh = shaking(10, 40, 4.0);
        auto r = run(record(90, sh));
        CHECK(r.events_s.size() == 1);
        if (!r.events_s.empty()) {
            printf("  alert %.1f s after the shaking stopped, path %u\n", r.events_s[0] - 40, r.paths[0]);
            CHECK(r.paths[0] == 4);                                         // stillness afterwards
            CHECK(r.events_s[0] - 40 >= 20.0 && r.events_s[0] - 40 <= 27.0);   // 20 s of it, starting within 5 s
        }
    }
    printf("the same shaking, then everyday arm movement (a run that ends in walking): no alert\n");
    {
        auto sh = shaking(10, 40, 4.0);
        DetectorL2 d;
        auto s = record(110, [&](double t, double *a, double *w) {
            sh(t, a, w);
            if (t >= 40) {
                a[0] += 0.25 * sin(2 * PI * 1.8 * t);
                a[2] += 0.15 * cos(2 * PI * 3.6 * t);
                w[1] += 40 * cos(2 * PI * 1.8 * t);
            }
        });
        bool waited = false, alerted = false;
        for (size_t n = imu::kWindowLen; n <= s.size(); n += 52) {
            const auto res = d.update(&s[n - imu::kWindowLen], imu::kWindowLen, s[n - 1].t_ms);
            waited = waited || d.netWaiting();
            alerted = alerted || res.newEvent;
        }
        CHECK(waited);
        CHECK(!alerted);
        CHECK(!d.netWaiting());             // it gave up 30 s after the shaking
        CHECK(d.update(&s[s.size() - imu::kWindowLen], imu::kWindowLen, s.back().t_ms).state == State::Monitoring);
    }
    printf("6 minutes of the same shaking: one alert, 5 minutes after the safety net was reached\n");
    {
        auto sh = shaking(10, 370, 4.0);
        auto r = run(record(380, sh));
        CHECK(r.events_s.size() == 1);
        if (!r.events_s.empty()) {
            printf("  alert %.1f s after the shaking started, path %u\n", r.events_s[0] - 10, r.paths[0]);
            CHECK(r.paths[0] == 3);
            CHECK(r.events_s[0] - 10 >= 300.0 + 15.0 && r.events_s[0] - 10 <= 300.0 + 22.0);
        }
    }
    printf("the same 6 minutes, the window invalid when the 5 minutes run out: no alert until the data is good\n");
    {
        const auto s = record(380, shaking(10, 370, 4.0));
        size_t due = 0;   // the run the 5-minute alert comes on with a healthy sensor
        {
            DetectorL2 d;
            for (size_t n = imu::kWindowLen; n <= s.size() && !due; n += 52) {
                if (d.update(&s[n - imu::kWindowLen], imu::kWindowLen, s[n - 1].t_ms).newEvent) due = n;
            }
        }
        CHECK(due != 0);
        DetectorL2 d;
        unsigned events = 0;
        for (size_t n = imu::kWindowLen; n <= s.size(); n += 52) {
            const ImuSample *w = &s[n - imu::kWindowLen];
            std::vector<ImuSample> gapped(w, w + imu::kWindowLen);
            for (size_t i = imu::kWindowLen / 2; i < imu::kWindowLen; i++) gapped[i].t_ms += 100;   // samples missed
            const bool sensorFault = n == due, missing = n == due + 52 || n == due + 104;
            const auto res = d.update(sensorFault ? nullptr : missing ? gapped.data() : w, imu::kWindowLen,
                                      s[n - 1].t_ms);
            if (sensorFault || missing) {
                CHECK(!res.valid);
                CHECK(!res.newEvent);
                CHECK(res.state == State::Candidate);
                CHECK(d.netWaiting());
            }
            if (res.newEvent) {
                events++;
                CHECK(res.valid);
                CHECK(n == due + 156);   // the first good window after the fault
                CHECK(d.alertPath() == 3);
            }
        }
        CHECK(events == 1);
    }
    printf("smooth shaking speeding up from 3.5 to 5.5 Hz: not mistaken for slowing jerks\n");
    {
        // The onset counter sees two peaks per cycle below ~4.5 Hz, one above: its rate falls here.
        auto r = run(record(50, [](double t, double *a, double *w) {
            if (t >= 10 && t < 40) {
                const double u = t - 10;
                const double ph = 2 * PI * (3.5 * u + 2.0 * u * u / 60.0);
                a[0] += 3.0 * sin(ph);
                a[1] += 1.0 * cos(ph);
                w[0] += 600 * cos(ph);
            }
        }));
        CHECK(r.events_s.empty());
    }
    auto run_net_only = [](const std::vector<ImuSample> &s) {
        DetectorL2 d(false);
        Run r{{}, {}, State::Monitoring, true};
        for (size_t n = imu::kWindowLen; n <= s.size(); n += 52) {
            const auto res = d.update(&s[n - imu::kWindowLen], imu::kWindowLen, s[n - 1].t_ms);
            if (res.newEvent) {
                r.events_s.push_back((s[n - 1].t_ms - s[0].t_ms) / 1000.0);
                r.paths.push_back(d.alertPath());
            }
            r.last = res.state;
        }
        return r;
    };
    printf("model off: strong jerks that slow down, a slow tail, then stillness: one alert\n");
    {
        // Below 1.5 Hz (from ~35 s) Level 1 goes quiet while the jerks go on; the net must not
        // give up while the wrist then lies still.
        std::vector<double> times;
        for (double x = 10, gap = 1.0 / 5.0; x < 50; x += gap, gap *= 1.02) times.push_back(x);
        auto r = run_net_only(record(90, [&](double t, double *a, double *w) {
            for (size_t k = 0; k + 1 < times.size(); k++) {
                const double u = (t - times[k]) / (0.8 * (times[k + 1] - times[k]));
                if (u >= 0 && u < 1) {
                    const double p = 5.0 * sin(2 * PI * u) * exp(-2 * u);
                    a[0] += p;
                    w[2] += 75 * p * cos(2 * PI * u);
                }
            }
        }));
        CHECK(r.events_s.size() == 1);
        if (!r.events_s.empty()) {
            printf("  alert %.1f s after the jerking stopped, path %u\n", r.events_s[0] - 50, r.paths[0]);
            CHECK(r.paths[0] == 4);
            CHECK(r.events_s[0] - 50 >= 19.0 && r.events_s[0] - 50 <= 25.0);
        }
    }
    printf("the slowing test on its own\n");
    {
        using synapsense::jerk_rate_slowing;
        using synapsense::jerk_rate_trend;
        float v[DetectorL2::kRateHistory];
        const unsigned n = DetectorL2::kRateHistory;
        for (unsigned i = 0; i < n; i++) v[i] = 5.0f * powf(0.6f, static_cast<float>(i) / 19.0f);   // 5 -> 3 Hz
        auto t = jerk_rate_trend(v, n);
        CHECK(t.rated == 20 && fabsf(t.tau + 1.0f) < 1e-6f && fabsf(t.change - 0.6f) < 1e-4f);
        CHECK(jerk_rate_slowing(v, n));
        v[0] = 2.5f;                                   // one odd value: still slowing
        CHECK(jerk_rate_slowing(v, n));
        for (unsigned i = 0; i < 9; i++) v[i] = 0.0f;  // only 11 rated values: not enough
        CHECK(!jerk_rate_slowing(v, n));
        for (unsigned i = 0; i < n; i++) v[i] = 4.0f;
        t = jerk_rate_trend(v, n);
        CHECK(t.tau == 0.0f && t.change == 1.0f && !jerk_rate_slowing(v, n));
        for (unsigned i = 0; i < n; i++) v[i] = 3.0f + 0.1f * static_cast<float>(i);
        CHECK(!jerk_rate_slowing(v, n));
        for (unsigned i = 0; i < n; i++) v[i] = 4.0f - 0.02f * static_cast<float>(i);  // a slow drift: 10%
        CHECK(!jerk_rate_slowing(v, n));
        std::mt19937 rng(3);
        std::uniform_real_distribution<float> noise(-0.4f, 0.4f);
        for (unsigned i = 0; i < n; i++) v[i] = 4.0f + noise(rng);                     // noise around 4 Hz
        CHECK(!jerk_rate_slowing(v, n));
    }
    printf("the slowing and falling tests give what the Python prototype gives on %u real histories\n",
           static_cast<unsigned>(sizeof kRateVectors / sizeof kRateVectors[0]));
    {
        unsigned same = 0, total = 0;
        double worst_tau = 0, worst_change = 0;
        for (const auto &rv : kRateVectors) {
            const auto t = synapsense::jerk_rate_trend(rv.rates, DetectorL2::kRateHistory);
            worst_tau = std::max(worst_tau, fabs(t.tau - rv.tau));
            worst_change = std::max(worst_change, fabs(t.change - rv.change) / rv.change);
            same += (synapsense::jerk_rate_slowing(rv.rates, DetectorL2::kRateHistory) ? 1 : 0) == rv.slowing &&
                    (synapsense::rhythm_frequency_falling(rv.rates, DetectorL2::kRateHistory) ? 1 : 0) == rv.falling;
            total++;
        }
        printf("  largest differences: tau %.2g, change %.2g (relative); same decision in %u of %u\n",
               worst_tau, worst_change, same, total);
        CHECK(worst_tau < 1e-6);
        CHECK(worst_change < 1e-4);
        CHECK(same == total);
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
        // a still IMU; the self-test replaces each copied window with its motion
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
