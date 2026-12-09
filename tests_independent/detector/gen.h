// Header-only IMU signal generator for the detector tests. Motion is in g and dps in the wrist
// frame (X across, Y along the forearm, Z out of the back; +1 g on Z at rest), turned into
// ImuSample streams as the firmware stores them (int16 counts, whole-ms stamps, 52.64 Hz).
#pragma once
#include "imu_sample.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <random>
#include <vector>

namespace gen {

constexpr double kPi = 3.14159265358979323846;
constexpr double kG = 9.80665;
constexpr double kRadToDeg = 180.0 / kPi;

struct Frame {
    double acc[3];    // g
    double gyro[3];   // dps
};
using Motion = std::function<Frame(double t)>;

struct Opts {
    double rate_hz = 52.64;
    uint32_t t0_ms = 1000;
    uint32_t seed = 1;
    double acc_noise_g = 0.0015;
    double gyro_noise_dps = 0.15;
    double jitter_ms = 0.9;          // timestamp = t0 + floor(ideal + U[0, jitter))
    // Gyro zero-rate offsets, high-pass filter off.
    double gyro_offset_dps[3] = {0.6, -1.8, 2.3};
    double acc_offset_g[3] = {0.010, -0.008, 0.012};
};

inline int16_t quantize(double v, double per_lsb)
{
    double c = std::nearbyint(v / per_lsb);
    if (c > 32767.0) c = 32767.0;
    if (c < -32768.0) c = -32768.0;
    return (int16_t)c;
}

inline std::vector<ImuSample> make(const Motion &m, double seconds, const Opts &o = Opts())
{
    std::mt19937 rng(o.seed);
    std::normal_distribution<double> nacc(0.0, o.acc_noise_g), ngyr(0.0, o.gyro_noise_dps);
    std::uniform_real_distribution<double> jit(0.0, o.jitter_ms > 0 ? o.jitter_ms : 1e-12);
    const long n = (long)std::floor(seconds * o.rate_hz);
    std::vector<ImuSample> out;
    out.reserve((size_t)std::max(0L, n));
    for (long i = 0; i < n; i++) {
        const double t = (double)i / o.rate_hz;
        Frame f = m(t);
        ImuSample s;
        const double ideal_ms = t * 1000.0 + (o.jitter_ms > 0 ? jit(rng) : 0.0);
        s.t_ms = o.t0_ms + (uint32_t)std::floor(ideal_ms);
        for (int k = 0; k < 3; k++) {
            s.acc[k] = quantize(f.acc[k] + o.acc_offset_g[k] + nacc(rng), 0.000488);
            s.gyro[k] = quantize(f.gyro[k] + o.gyro_offset_dps[k] + ngyr(rng), 0.070);
        }
        out.push_back(s);
    }
    return out;
}

// Gravity seen when the wrist is rolled by theta (rad) about +Y (same sign as gyro[1]):
// "up" reads -sin theta on X, which adds to the tangential r * theta'' on X.
inline void gravity_rolled(double theta, double acc[3])
{
    acc[0] -= std::sin(theta);
    acc[2] += std::cos(theta);
}

inline Frame still(double)
{
    Frame f{{0, 0, 0}, {0, 0, 0}};
    gravity_rolled(0.0, f.acc);
    return f;
}

// Rotation amplitude matching a linear amplitude A (g) at f: A = r_eff * Theta * w^2 with
// r_eff = 0.135 m; Theta is limited to +/-60 deg and the rate to 1800 dps.
struct Shake {
    double f_hz;
    double acc_g;         // tangential amplitude along X
    double gyro_dps;      // about Y
    double theta_rad;
};
inline Shake matched_shake(double f_hz, double acc_g, double r_eff_m = 0.135)
{
    const double w = 2 * kPi * f_hz;
    double theta = acc_g * kG / (r_eff_m * w * w);
    theta = std::min(theta, 60.0 / kRadToDeg);
    double rate_dps = theta * w * kRadToDeg;
    if (rate_dps > 1800.0) {
        rate_dps = 1800.0;
        theta = rate_dps / kRadToDeg / w;
    }
    return Shake{f_hz, acc_g, rate_dps, theta};
}
inline Shake translation_shake(double f_hz, double acc_g) { return Shake{f_hz, acc_g, 0.0, 0.0}; }

// Sinusoidal shaking active in [t_on, t_off) (phase 0 at t_on), still otherwise.
inline Frame shake_at(const Shake &s, double t, double t_on, double t_off)
{
    Frame f{{0, 0, 0}, {0, 0, 0}};
    if (t < t_on || t >= t_off) {
        gravity_rolled(0.0, f.acc);
        return f;
    }
    const double w = 2 * kPi * s.f_hz;
    const double ph = w * (t - t_on);
    gravity_rolled(s.theta_rad * std::sin(ph), f.acc);
    f.acc[0] += -s.acc_g * std::sin(ph);
    f.acc[1] += 0.2 * s.acc_g * std::sin(ph + 0.7);
    f.gyro[1] = s.gyro_dps * std::cos(ph);
    f.gyro[0] = 0.15 * s.gyro_dps * std::cos(ph + 0.4);
    return f;
}

// A damped impact, e.g. a hand slapping a table.
inline double impact(double dt, double peak_g, double tau_s = 0.012, double ring_hz = 18.0)
{
    if (dt < 0.0 || dt > 0.12) return 0.0;
    return peak_g * std::exp(-dt / tau_s) * std::sin(2 * kPi * ring_hz * dt + 1.2);
}

// Replays like main_xiao.cpp: every period_ms, update() on the newest <= 208 samples with t_ms <= T.
template <typename Det, typename Res>
struct Tick {
    uint32_t now;
    unsigned count;
    Res r;
};

template <typename Det>
inline auto replay(Det &d, const std::vector<ImuSample> &s, uint32_t first_tick, uint32_t period_ms,
                   uint32_t n_ticks, unsigned window_len)
    -> std::vector<Tick<Det, decltype(d.update(nullptr, 0u, 0u))>>
{
    using R = decltype(d.update(nullptr, 0u, 0u));
    std::vector<Tick<Det, R>> out;
    static std::vector<ImuSample> buf;
    buf.resize(window_len);
    size_t idx = 0;
    for (uint32_t k = 0; k < n_ticks; k++) {
        const uint32_t T = first_tick + k * period_ms;
        while (idx < s.size() && (int32_t)(s[idx].t_ms - T) <= 0) idx++;
        const unsigned count = (unsigned)std::min<size_t>(idx, window_len);
        for (unsigned j = 0; j < count; j++) buf[j] = s[idx - count + j];
        R r = d.update(buf.data(), count, T);
        out.push_back({T, count, r});
    }
    return out;
}

}  // namespace gen
