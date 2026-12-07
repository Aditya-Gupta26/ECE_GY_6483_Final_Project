// features.cpp - see features.h.
#include "features.h"

#include <math.h>

#include <algorithm>

#include "imu_config.h"

namespace synapsense {
namespace {

constexpr float kG = imu::kAccGPerLsb;        // g per count
constexpr float kDps = imu::kGyroDpsPerLsb;   // deg/s per count

inline bool at_rail(int16_t v) { return v == 32767 || v == -32768; }

// Envelopes for the acc/gyro coupling: the magnitude of each sample around the window mean,
// smoothed over about 0.25 s. Static: one window at a time, never on the stack.
constexpr unsigned kMaxN = imu::kRingLen;
float g_env_a[kMaxN], g_env_g[kMaxN];

float g_tmp[kMaxN];

// Direction-independent rhythm from the magnitude series g_env_a[0..n): autocorrelation
// peak at lags for 0.75..6 Hz, and the jerk-timing measures. Fills the fields of f.
void magnitude_rhythm(unsigned n, float hz, WindowFeatures *f)
{
    float m = 0;
    for (unsigned i = 0; i < n; i++) m += g_env_a[i];
    m /= static_cast<float>(n);
    float e0 = 0;
    for (unsigned i = 0; i < n; i++) e0 += (g_env_a[i] - m) * (g_env_a[i] - m);
    if (e0 > 1e-9f) {
        auto r = [&](unsigned lag) {
            float c = 0;
            for (unsigned i = lag; i < n; i++) c += (g_env_a[i] - m) * (g_env_a[i - lag] - m);
            return c / e0;
        };
        const unsigned low = static_cast<unsigned>(hz / 6.0f + 0.5f);
        unsigned high = static_cast<unsigned>(hz / 0.75f);
        if (high > n / 2) high = n / 2;
        if (low >= 2 && high > low) {
            float prev = r(low - 1), cur = r(low);
            for (unsigned lag = low; lag <= high; lag++) {
                const float next = r(lag + 1);
                if (cur >= prev && cur >= next && cur > f->rhythm_mag) {
                    f->rhythm_mag = cur;
                    const float den = prev - 2 * cur + next;
                    float delta = den < -1e-9f ? 0.5f * (prev - next) / den : 0.0f;
                    delta = delta > 0.5f ? 0.5f : (delta < -0.5f ? -0.5f : delta);
                    f->f_mag = hz / (static_cast<float>(lag) + delta);
                }
                prev = cur;
                cur = next;
            }
        }
    }
    // jerk timing
    for (unsigned i = 0; i < n; i++) g_tmp[i] = g_env_a[i];
    const unsigned k95 = (n * 95) / 100;
    std::nth_element(g_tmp, g_tmp + k95, g_tmp + n);
    float th = 0.4f * g_tmp[k95];
    if (th < 0.05f) th = 0.05f;
    const unsigned sep = static_cast<unsigned>(0.12f * hz + 0.5f);
    float times[64];
    float heights[64];
    unsigned count = 0;
    for (unsigned i = 1; i + 1 < n; i++) {
        const float v = g_env_a[i];
        if (v <= th || v <= g_env_a[i - 1] || v < g_env_a[i + 1]) continue;
        const float t = static_cast<float>(i) / hz;
        if (count > 0 && (t - times[count - 1]) * hz < static_cast<float>(sep)) {
            if (v > heights[count - 1]) { times[count - 1] = t; heights[count - 1] = v; }   // keep the larger
            continue;
        }
        if (count < 64) { times[count] = t; heights[count] = v; count++; }
    }
    f->onsets = count;
    if (count >= 4) {
        const unsigned ng = count - 1;
        float sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (unsigned k = 0; k < ng; k++) {
            const float x = static_cast<float>(k), y = times[k + 1] - times[k];
            sx += x; sy += y; sxx += x * x; sxy += x * y;
        }
        const float N = static_cast<float>(ng);
        const float mean = sy / N;
        const float den = N * sxx - sx * sx;
        const float b = den > 1e-9f ? (N * sxy - sx * sy) / den : 0.0f;
        const float a = (sy - b * sx) / N;
        float res = 0;
        for (unsigned k = 0; k < ng; k++) {
            const float y = times[k + 1] - times[k], fit = a + b * static_cast<float>(k);
            res += (y - fit) * (y - fit);
        }
        const float spread = sqrtf(res / N);
        f->onset_rate = mean > 1e-6f ? 1.0f / mean : 0.0f;
        float reg = mean > 1e-6f ? 1.0f - spread / mean : 0.0f;
        f->onset_regularity = reg < 0 ? 0 : (reg > 1 ? 1 : reg);
        f->onset_slope = mean > 1e-6f ? b / mean : 0.0f;
    }
}

// Pearson correlation of the two series after a trailing moving average of w samples.
float envelope_correlation(unsigned n, unsigned w)
{
    float sa = 0, sg = 0, saa = 0, sgg = 0, sag = 0, run_a = 0, run_g = 0;
    unsigned used = 0;
    for (unsigned i = 0; i < n; i++) {
        run_a += g_env_a[i];
        run_g += g_env_g[i];
        if (i >= w) { run_a -= g_env_a[i - w]; run_g -= g_env_g[i - w]; }
        if (i + 1 < w) continue;
        const float a = run_a / static_cast<float>(w), g = run_g / static_cast<float>(w);
        sa += a; sg += g; saa += a * a; sgg += g * g; sag += a * g;
        used++;
    }
    if (used < 2) return 0;
    const float N = static_cast<float>(used);
    const float cov = sag / N - (sa / N) * (sg / N);
    const float va = saa / N - (sa / N) * (sa / N), vg = sgg / N - (sg / N) * (sg / N);
    return (va > 1e-12f && vg > 1e-12f) ? cov / sqrtf(va * vg) : 0.0f;
}

// Normalised autocorrelation of the mean-removed acceleration at `lag` samples, summed over
// the three axes, divided by the lag-0 energy.
float autocorr(const ImuSample *s, unsigned n, unsigned lag, const float m[3], float energy)
{
    float cross = 0;
    for (unsigned axis = 0; axis < 3; axis++)
        for (unsigned i = lag; i < n; i++)
            cross += (s[i].acc[axis] - m[axis]) * (s[i - lag].acc[axis] - m[axis]);
    return cross / energy;
}

}  // namespace

bool GyroBias::update(const ImuSample *s, unsigned n)
{
    const unsigned span = 2 * imu::kOdrHz;   // the newest 2 s
    if (!s || n < span) return false;
    const ImuSample *w = s + (n - span);
    int16_t lo[3], hi[3];
    float sum[3] = {0, 0, 0};
    for (unsigned k = 0; k < 3; k++) lo[k] = hi[k] = w[0].gyro[k];
    for (unsigned i = 0; i < span; i++) {
        float a2 = 0;
        for (unsigned k = 0; k < 3; k++) {
            const int16_t g = w[i].gyro[k];
            if (g < lo[k]) lo[k] = g;
            if (g > hi[k]) hi[k] = g;
            sum[k] += g * kDps;
            const float a = w[i].acc[k] * kG;
            a2 += a * a;
        }
        if (fabsf(sqrtf(a2) - 1.0f) > 0.05f) return false;          // not still: gravity only
    }
    for (unsigned k = 0; k < 3; k++)
        if ((hi[k] - lo[k]) * kDps > 3.0f) return false;              // not still: rotating
    for (unsigned k = 0; k < 3; k++) {
        const float mean = sum[k] / span;
        if (!known) {
            dps[k] = mean;
        } else {
            // time constant ~60 updates (one per second), at most 0.5 dps per minute
            float step = (mean - dps[k]) / 60.0f;
            const float cap = 0.5f / 60.0f;
            if (step > cap) step = cap;
            if (step < -cap) step = -cap;
            dps[k] += step;
        }
    }
    known = true;
    return true;
}

bool compute_features(const ImuSample *s, unsigned n, const GyroBias *bias, WindowFeatures *out)
{
    WindowFeatures f;
    *out = f;
    if (!s || n < 2 * imu::kOdrHz || n > kMaxN) return false;
    const uint32_t span_ms = s[n - 1].t_ms - s[0].t_ms;
    if (span_ms == 0 || static_cast<int32_t>(span_ms) < 0) return false;
    f.hz = (n - 1) * 1000.0f / span_ms;
    const unsigned hz_round = static_cast<unsigned>(f.hz + 0.5f);
    const unsigned recent = hz_round < n ? hz_round : n;                // the newest second
    const unsigned r0 = n - recent;

    // means (counts) and rails
    float am[3] = {0, 0, 0}, gm[3] = {0, 0, 0};
    for (unsigned i = 0; i < n; i++) {
        bool rail = false;
        for (unsigned k = 0; k < 3; k++) {
            am[k] += s[i].acc[k];
            gm[k] += s[i].gyro[k];
            rail = rail || at_rail(s[i].acc[k]) || at_rail(s[i].gyro[k]);
        }
        if (rail) f.clipped++;   // samples with at least one axis at a rail
    }
    for (unsigned k = 0; k < 3; k++) { am[k] /= n; gm[k] /= n; }

    // energy, peak-to-peak, variance, covariance, jerk, envelopes
    float acc_e = 0, gyro_e = 0, acc_e1 = 0, gyro_e1 = 0;
    float amin[3], amax[3], gmin[3], gmax[3], var[3] = {0, 0, 0};
    float C[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    float jerk_e = 0, jerk_pk = 0;
    for (unsigned k = 0; k < 3; k++) {
        amin[k] = amax[k] = s[0].acc[k] * kG;
        gmin[k] = gmax[k] = s[0].gyro[k] * kDps;
    }
    for (unsigned i = 0; i < n; i++) {
        float da[3], ma2 = 0, mg2 = 0;
        for (unsigned k = 0; k < 3; k++) {
            const float a = s[i].acc[k] * kG, g = s[i].gyro[k] * kDps;
            if (a < amin[k]) amin[k] = a;
            if (a > amax[k]) amax[k] = a;
            if (g < gmin[k]) gmin[k] = g;
            if (g > gmax[k]) gmax[k] = g;
            da[k] = (s[i].acc[k] - am[k]) * kG;
            const float dg = (s[i].gyro[k] - gm[k]) * kDps;
            ma2 += da[k] * da[k];
            mg2 += dg * dg;
            var[k] += da[k] * da[k];
        }
        for (unsigned r = 0; r < 3; r++)
            for (unsigned c = r; c < 3; c++) C[r][c] += da[r] * da[c];
        acc_e += ma2;
        gyro_e += mg2;
        if (i >= r0) { acc_e1 += ma2; gyro_e1 += mg2; }
        g_env_a[i] = sqrtf(ma2);
        g_env_g[i] = sqrtf(mg2);
        if (i > 0) {
            float j2 = 0;
            for (unsigned k = 0; k < 3; k++) {
                const float d = (s[i].acc[k] - s[i - 1].acc[k]) * kG * f.hz;
                j2 += d * d;
            }
            jerk_e += j2;
            const float j = sqrtf(j2);
            if (j > jerk_pk) jerk_pk = j;
        }
    }
    f.acc_rms = sqrtf(acc_e / n);
    f.gyro_rms = sqrtf(gyro_e / n);
    f.acc_rms_1s = sqrtf(acc_e1 / recent);
    f.gyro_rms_1s = sqrtf(gyro_e1 / recent);
    for (unsigned k = 0; k < 3; k++) {
        f.acc_var[k] = var[k] / n;
        if (amax[k] - amin[k] > f.acc_p2p) f.acc_p2p = amax[k] - amin[k];
        if (gmax[k] - gmin[k] > f.gyro_p2p) f.gyro_p2p = gmax[k] - gmin[k];
    }
    f.jerk_rms = sqrtf(jerk_e / (n - 1));
    f.jerk_peak = jerk_pk;
    {   // correlation of the two envelopes, smoothed over about 0.25 s
        const unsigned w = hz_round / 4 > 0 ? hz_round / 4 : 1;
        f.acc_gyro_coupling = envelope_correlation(n, w);
    }

    // direction-independent rhythm and jerk timing (uses g_env_a, filled above)
    magnitude_rhythm(n, f.hz, &f);

    // axis relationships: principal axis of the acceleration covariance (power iteration)
    C[1][0] = C[0][1]; C[2][0] = C[0][2]; C[2][1] = C[1][2];
    const float trace = C[0][0] + C[1][1] + C[2][2];
    if (trace > 1e-9f) {
        float v[3] = {0.577f, 0.577f, 0.577f};
        for (int it = 0; it < 40; it++) {
            float w[3];
            for (unsigned r = 0; r < 3; r++) w[r] = C[r][0] * v[0] + C[r][1] * v[1] + C[r][2] * v[2];
            const float norm = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
            if (norm < 1e-12f) break;
            for (unsigned r = 0; r < 3; r++) v[r] = w[r] / norm;
        }
        float lambda = 0;
        for (unsigned r = 0; r < 3; r++) lambda += v[r] * (C[r][0] * v[0] + C[r][1] * v[1] + C[r][2] * v[2]);
        f.axis_share = lambda / trace;
        unsigned big = 0;
        for (unsigned r = 1; r < 3; r++) if (fabsf(v[r]) > fabsf(v[big])) big = r;
        const float sign = v[big] < 0 ? -1.0f : 1.0f;
        for (unsigned r = 0; r < 3; r++) f.axis_dir[r] = sign * v[r];
    }

    // periodicity and dominant frequency (same lag range as the detector)
    const float energy = acc_e / (kG * kG);   // lag-0 autocorrelation in counts^2
    const unsigned low = (hz_round + 5) / 6, high = 2 * hz_round / 3;
    if (energy > 0 && low >= 2 && high + 1 < n) {
        float prev = autocorr(s, n, low - 1, am, energy);
        float cur = autocorr(s, n, low, am, energy);
        for (unsigned lag = low; lag <= high; lag++) {
            const float next = autocorr(s, n, lag + 1, am, energy);
            if (cur >= prev && cur >= next && cur > f.rhythm) {
                f.rhythm = cur;
                const float den = prev - 2 * cur + next;
                float delta = 0;
                if (den < -1e-9f) delta = 0.5f * (prev - next) / den;
                if (delta > 0.5f) delta = 0.5f;
                if (delta < -0.5f) delta = -0.5f;
                f.f_dom = f.hz / (lag + delta);
            }
            prev = cur;
            cur = next;
        }
        if (f.rhythm < 0) f.rhythm = 0;
    }

    // orientation and stillness over the newest second (bias-corrected gyro)
    float gsum[3] = {0, 0, 0}, mag_sum = 0;
    bool still = true;
    const float b[3] = {bias && bias->known ? bias->dps[0] : 0.0f, bias && bias->known ? bias->dps[1] : 0.0f,
                        bias && bias->known ? bias->dps[2] : 0.0f};
    for (unsigned i = r0; i < n; i++) {
        float a2 = 0, w2 = 0;
        for (unsigned k = 0; k < 3; k++) {
            const float a = s[i].acc[k] * kG, w = s[i].gyro[k] * kDps - b[k];
            gsum[k] += a;
            a2 += a * a;
            w2 += w * w;
        }
        const float mag = sqrtf(a2);
        mag_sum += mag;
        if (fabsf(mag - 1.0f) >= 0.05f || w2 >= 64.0f) still = false;
    }
    const float gn = sqrtf(gsum[0] * gsum[0] + gsum[1] * gsum[1] + gsum[2] * gsum[2]);
    if (gn > 1e-9f)
        for (unsigned k = 0; k < 3; k++) f.gravity[k] = gsum[k] / gn;
    f.acc_mag_mean = mag_sum / recent;
    f.still = still;
    f.ok = true;
    *out = f;
    return true;
}

}  // namespace synapsense
