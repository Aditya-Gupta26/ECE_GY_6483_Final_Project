// test_features.cpp - lib/imu_core/src/features.cpp on signals with known answers.
//   built and run by host_tests/run_tests.sh (with the address and UB sanitizers)
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <array>
#include <random>
#include <vector>

#include "features.h"
#include "imu_config.h"
#include "seizure_model.h"
#include "seizure_model_vectors.h"

using synapsense::GyroBias;
using synapsense::WindowFeatures;
using synapsense::compute_features;

static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define NEAR(a, b, tol) do { checks++; const double _a = (a), _b = (b); \
    if (!(fabs(_a - _b) <= (tol))) { failures++; printf("  FAIL %s:%d: %s = %.4f, want %.4f +/- %.4f\n", \
        __FILE__, __LINE__, #a, _a, _b, (double)(tol)); } } while (0)

static const double PI = 3.14159265358979;
static const double G = imu::kAccGPerLsb, D = imu::kGyroDpsPerLsb;

static int16_t q(double v, double per)
{
    long c = lround(v / per);
    if (c > 32767) c = 32767;
    if (c < -32768) c = -32768;
    return static_cast<int16_t>(c);
}

// n samples at 52 Hz; acc(t) and gyro(t) in g and deg/s.
template <typename A, typename W>
static std::vector<ImuSample> make(unsigned n, A acc, W gyro)
{
    std::vector<ImuSample> v(n);
    for (unsigned i = 0; i < n; i++) {
        const double t = i / 52.0;
        double a[3], w[3];
        acc(t, a);
        gyro(t, w);
        v[i].t_ms = 100000u + static_cast<uint32_t>(i * 1000.0 / 52.0);
        for (int k = 0; k < 3; k++) { v[i].acc[k] = q(a[k], G); v[i].gyro[k] = q(w[k], D); }
    }
    return v;
}
static void no_gyro(double, double *w) { w[0] = w[1] = w[2] = 0; }

static void test_sine_frequency_energy_axis()
{
    printf("sine along x: frequency, energy, peak-to-peak, axis\n");
    for (double f : {2.0, 3.5, 5.0}) {
        auto s = make(208, [f](double t, double *a) { a[0] = sin(2 * PI * f * t); a[1] = 0; a[2] = 1; }, no_gyro);
        WindowFeatures r;
        CHECK(compute_features(s.data(), 208, nullptr, &r));
        NEAR(r.f_dom, f, 0.15);
        CHECK(r.rhythm > 0.8);
        NEAR(r.acc_rms, 1 / sqrt(2.0), 0.02);
        NEAR(r.acc_p2p, 2.0, 0.03);
        CHECK(r.axis_share > 0.99);
        NEAR(r.axis_dir[0], 1.0, 0.01);
        NEAR(r.hz, 52.0, 0.3);
        // jerk of A sin(wt): amplitude A w, RMS A w / sqrt 2 (discrete difference: a little less)
        NEAR(r.jerk_rms, 2 * PI * f / sqrt(2.0), 0.06 * 2 * PI * f);
        CHECK(r.clipped == 0);
    }
}

static void test_pulse_train_not_doubled()
{
    printf("sharp pulse train at 2 Hz: f_dom 2 Hz, not a harmonic\n");
    auto s = make(208, [](double t, double *a) {
        const double x = fmod(t * 2.0, 1.0);                          // 2 pulses per second
        a[0] = x < 0.1 ? 3.0 * sin(PI * x / 0.1) : 0.0;
        a[1] = 0; a[2] = 1;
    }, no_gyro);
    WindowFeatures r;
    compute_features(s.data(), 208, nullptr, &r);
    NEAR(r.f_dom, 2.0, 0.2);
    CHECK(r.jerk_peak > 20.0);                                       // sharp: large jerk
}

static void test_rest_and_gravity()
{
    printf("rest: still, gravity, no rhythm\n");
    const double c = cos(0.5), sn = sin(0.5);                         // tilted 0.5 rad about x
    auto s = make(208, [c, sn](double, double *a) { a[0] = 0; a[1] = sn; a[2] = c; }, no_gyro);
    WindowFeatures r;
    CHECK(compute_features(s.data(), 208, nullptr, &r));
    CHECK(r.still);
    NEAR(r.gravity[1], sn, 0.002);
    NEAR(r.gravity[2], c, 0.002);
    NEAR(r.acc_mag_mean, 1.0, 0.002);
    CHECK(r.rhythm == 0 && r.f_dom == 0);
    NEAR(r.acc_rms, 0.0, 0.001);
    // a slow tilt is not still if the gyro shows the rotation
    auto m = make(208, [](double t, double *a) { a[0] = 0; a[1] = sin(0.3 * t); a[2] = cos(0.3 * t); },
                  [](double, double *w) { w[0] = 17.0; w[1] = 0; w[2] = 0; });
    compute_features(m.data(), 208, nullptr, &r);
    CHECK(!r.still);
}

static void test_isotropic_noise_axis_share()
{
    printf("isotropic noise: no main axis\n");
    std::mt19937 rng(7);
    std::normal_distribution<double> n01(0.0, 0.5);
    std::vector<ImuSample> s(208);
    for (unsigned i = 0; i < 208; i++) {
        s[i].t_ms = 100000u + static_cast<uint32_t>(i * 1000.0 / 52.0);
        for (int k = 0; k < 3; k++) { s[i].acc[k] = q(n01(rng) + (k == 2), G); s[i].gyro[k] = 0; }
    }
    WindowFeatures r;
    compute_features(s.data(), 208, nullptr, &r);
    CHECK(r.axis_share > 0.33 && r.axis_share < 0.5);
    CHECK(r.rhythm < 0.35);
}

static void test_coupling()
{
    printf("acc/gyro envelope coupling\n");
    auto together = make(208, [](double t, double *a) { const double e = 1 + sin(2 * PI * 0.5 * t);
                             a[0] = e * sin(2 * PI * 4 * t); a[1] = 0; a[2] = 1; },
                         [](double t, double *w) { const double e = 1 + sin(2 * PI * 0.5 * t);
                             w[0] = 300 * e * sin(2 * PI * 4 * t + 0.3); w[1] = w[2] = 0; });
    WindowFeatures r;
    compute_features(together.data(), 208, nullptr, &r);
    CHECK(r.acc_gyro_coupling > 0.7);
    auto apart = make(208, [](double t, double *a) { const double e = 1 + sin(2 * PI * 0.5 * t);
                          a[0] = e * sin(2 * PI * 4 * t); a[1] = 0; a[2] = 1; },
                      [](double t, double *w) { const double e = 1 - sin(2 * PI * 0.5 * t);
                          w[0] = 300 * e * sin(2 * PI * 4 * t); w[1] = w[2] = 0; });
    compute_features(apart.data(), 208, nullptr, &r);
    CHECK(r.acc_gyro_coupling < -0.5);
}

static void test_clipping_counted_without_breaking_means()
{
    printf("clipped samples counted; other axes unaffected\n");
    auto s = make(208, [](double, double *a) { a[0] = 0.2; a[1] = -0.3; a[2] = 0.93; }, no_gyro);
    WindowFeatures base;
    compute_features(s.data(), 208, nullptr, &base);
    for (unsigned i = 100; i < 103; i++) s[i].acc[0] = 32767;
    WindowFeatures r;
    compute_features(s.data(), 208, nullptr, &r);
    CHECK(r.clipped == 3);
    NEAR(r.acc_var[1], base.acc_var[1], 1e-9);    // y and z untouched by the x-axis rail
    NEAR(r.acc_var[2], base.acc_var[2], 1e-9);
}

static void test_gyro_bias()
{
    printf("gyro bias learned while still, not while moving, rate-limited\n");
    const double off[3] = {0.6, -1.8, 2.3};                           // bring-up offsets (dps)
    auto still = make(208, [](double, double *a) { a[0] = 0; a[1] = 0; a[2] = 1; },
                      [&off](double, double *w) { for (int k = 0; k < 3; k++) w[k] = off[k]; });
    GyroBias b;
    CHECK(b.update(still.data(), 208));
    for (int k = 0; k < 3; k++) NEAR(b.dps[k], off[k], 0.05);
    WindowFeatures r;
    compute_features(still.data(), 208, &b, &r);
    CHECK(r.still);
    auto moving = make(208, [](double t, double *a) { a[0] = 0.5 * sin(2 * PI * 3 * t); a[1] = 0; a[2] = 1; },
                       [](double t, double *w) { w[0] = 50 * sin(2 * PI * 3 * t); w[1] = w[2] = 0; });
    GyroBias b2 = b;
    CHECK(!b2.update(moving.data(), 208));
    NEAR(b2.dps[0], b.dps[0], 1e-9);
    // a sudden 3 dps jump in the still reading moves the learned bias by at most 0.5/60 per update
    auto jumped = make(208, [](double, double *a) { a[0] = 0; a[1] = 0; a[2] = 1; },
                       [&off](double, double *w) { w[0] = off[0] + 3.0; w[1] = off[1]; w[2] = off[2]; });
    GyroBias b3 = b;
    CHECK(b3.update(jumped.data(), 208));
    NEAR(b3.dps[0] - b.dps[0], 0.5 / 60.0, 1e-4);
}

static void test_too_short()
{
    printf("too few samples or a broken clock: not ok\n");
    auto s = make(208, [](double, double *a) { a[0] = 0; a[1] = 0; a[2] = 1; }, no_gyro);
    WindowFeatures r;
    CHECK(!compute_features(s.data(), 100, nullptr, &r) && !r.ok);
    CHECK(!compute_features(nullptr, 208, nullptr, &r));
    for (auto &x : s) x.t_ms = 5;                                     // all the same time
    CHECK(!compute_features(s.data(), 208, nullptr, &r));
}

// Pulses ("jerks") at the given times (s), each along its own unit direction.
static std::vector<ImuSample> pulses(const std::vector<double> &times, const std::vector<std::array<double, 3>> &dirs,
                                     double peak_g)
{
    return make(208, [&](double t, double *a) {
        a[0] = a[1] = 0; a[2] = 1;
        for (size_t k = 0; k < times.size(); k++) {
            const double x = (t - times[k]) / 0.12;
            if (x >= 0 && x < 1) {
                const double p = peak_g * sin(2 * PI * x) * exp(-2 * x);
                for (size_t j = 0; j < 3; j++) a[j] += p * dirs[k][j];
            }
        }
    }, no_gyro);
}
static std::array<double, 3> random_dir(std::mt19937 &rng)
{
    std::normal_distribution<double> n01(0, 1);
    double v[3] = {n01(rng), n01(rng), n01(rng)};
    const double n = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return {v[0] / n, v[1] / n, v[2] / n};
}

static void test_direction_independent_rhythm()
{
    printf("jerks in random directions: magnitude rhythm and jerk timing find them\n");
    std::mt19937 rng(11);
    std::vector<double> t;
    std::vector<std::array<double, 3>> d;
    for (double x = 0.05; x < 4.0; x += 1.0 / 3.0) { t.push_back(x); d.push_back(random_dir(rng)); }
    auto s = pulses(t, d, 3.0);
    WindowFeatures r;
    CHECK(compute_features(s.data(), 208, nullptr, &r));
    CHECK(r.rhythm_mag > 0.5);
    NEAR(r.f_mag, 3.0, 0.3);
    NEAR(r.onset_rate, 3.0, 0.2);
    CHECK(r.onset_regularity > 0.8);
    NEAR(r.onset_slope, 0.0, 0.03);
    CHECK(r.onsets >= 10 && r.onsets <= 13);
    // the same jerks along ONE axis: the axis-summed rhythm sees them too (sanity)
    std::vector<std::array<double, 3>> same(t.size(), {1.0, 0.0, 0.0});
    auto s1 = pulses(t, same, 3.0);
    WindowFeatures r1;
    compute_features(s1.data(), 208, nullptr, &r1);
    CHECK(r1.rhythm > 0.5);
    CHECK(r.rhythm < r1.rhythm);   // random directions weaken the axis-summed rhythm
}

static void test_slowing_jerks_stay_regular()
{
    printf("jerks slowing down: still regular, slope shows the slowing\n");
    std::mt19937 rng(5);
    std::vector<double> t;
    std::vector<std::array<double, 3>> d;
    // gaps grow from 0.15 s by 0.02 s per jerk (about 6.7 Hz slowing to 2.6 Hz in 4 s): the
    // raw gaps spread a lot (regularity ~0.74 without removing the trend), around the trend
    // they are almost exact
    double x = 0.05, gap = 0.15;
    while (x < 4.0) { t.push_back(x); d.push_back(random_dir(rng)); x += gap; gap += 0.02; }
    auto s = pulses(t, d, 3.0);
    WindowFeatures r;
    compute_features(s.data(), 208, nullptr, &r);
    CHECK(r.onset_regularity > 0.85);
    NEAR(r.onset_slope, 0.02 / 0.27, 0.03);
    // and speeding up gives a negative slope
    std::vector<double> t2;
    x = 0.05; gap = 0.40;
    while (x < 4.0 && gap > 0.1) { t2.push_back(x); x += gap; gap -= 0.012; }
    auto s2 = pulses(t2, std::vector<std::array<double, 3>>(t2.size(), {1, 0, 0}), 3.0);
    WindowFeatures r2;
    compute_features(s2.data(), 208, nullptr, &r2);
    CHECK(r2.onset_slope < -0.02);
}

static void test_irregular_jerks_not_regular()
{
    printf("jerks at random times: not regular\n");
    std::mt19937 rng(3);
    std::exponential_distribution<double> gapd(3.0);
    std::vector<double> t;
    std::vector<std::array<double, 3>> d;
    double x = 0.05;
    while (x < 4.0) { t.push_back(x); d.push_back(random_dir(rng)); x += 0.13 + gapd(rng); }
    auto s = pulses(t, d, 3.0);
    WindowFeatures r;
    compute_features(s.data(), 208, nullptr, &r);
    CHECK(r.onset_regularity < 0.6);
    auto rest = make(208, [](double, double *a) { a[0] = 0; a[1] = 0; a[2] = 1; }, no_gyro);
    compute_features(rest.data(), 208, nullptr, &r);
    CHECK(r.onsets == 0 && r.rhythm_mag == 0 && r.onset_rate == 0);
}

static void test_model_matches_scikit_learn()
{
    printf("seizure model: same probability as scikit-learn on 200 test windows\n");
    double worst = 0;
    int agree = 0;
    for (const ModelVector &v : kModelVectors) {
        WindowFeatures f;
        f.ok = true;
        const float *r = v.raw;
        f.acc_rms = r[0]; f.gyro_rms = r[1]; f.acc_rms_1s = r[2]; f.gyro_rms_1s = r[3];
        f.acc_p2p = r[4]; f.gyro_p2p = r[5]; f.rhythm = r[6]; f.f_dom = r[7];
        f.jerk_rms = r[8]; f.jerk_peak = r[9]; f.axis_share = r[10]; f.acc_gyro_coupling = r[11];
        f.acc_mag_mean = r[12]; f.still = r[13] > 0.5f; f.rhythm_mag = r[14]; f.f_mag = r[15];
        f.onset_regularity = r[16]; f.onset_rate = r[17]; f.onset_slope = r[18];
        f.onsets = static_cast<unsigned>(r[19] + 0.5f);
        const double p = synapsense::seizure_probability(f);
        const double d = fabs(p - v.p);
        if (d > worst) worst = d;
        agree += (p >= 0.5) == (v.p >= 0.5);
    }
    printf("  largest difference %.2e, same side of 0.5 in %d of 200\n", worst, agree);
    CHECK(worst < 1e-3);          // float on the board vs double in scikit-learn
    CHECK(agree == 200);
    WindowFeatures bad;           // not ok -> 0
    CHECK(synapsense::seizure_probability(bad) == 0.0f);
}

int main()
{
    test_sine_frequency_energy_axis();
    test_pulse_train_not_doubled();
    test_rest_and_gravity();
    test_isotropic_noise_axis_share();
    test_coupling();
    test_clipping_counted_without_breaking_means();
    test_gyro_bias();
    test_too_short();
    test_direction_independent_rhythm();
    test_slowing_jerks_stay_regular();
    test_irregular_jerks_not_regular();
    test_model_matches_scikit_learn();
    printf("\nfeatures: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
