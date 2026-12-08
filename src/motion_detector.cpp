#include "motion_detector.h"
#include "imu_config.h"
#include "sample_checks.h"
#include "seizure_model.h"
#include <algorithm>
#include <cmath>

namespace synapsense {
namespace {
// Tuning (docs/PART_B.md). Revised on the Integrations branch (2026-12-05) after the
// independent characterisation in tests_independent/detector: see docs/INTEGRATION.md.
constexpr unsigned kCandidateScore = 70;   // a window scoring this much is a candidate match
constexpr unsigned kQuietScore = 35;       // at or below: the motion has subsided
constexpr uint32_t kPersistMs = 3000;      // a candidate must hold this long to alert
constexpr uint32_t kAlertMs = 2000;        // Alert lasts at least this long
constexpr uint32_t kRearmQuietMs = 10000;  // quiet this long ends the episode (one alert per episode)
constexpr int32_t kMaxAgeMs = 250;         // newest sample older than this: stale window

float ramp(float value, float low, float high) {
    return std::max(0.0f, std::min(1.0f, (value - low) / (high - low)));
}

bool usable(const ImuSample* samples, unsigned count, uint32_t nowMs) {
    if (!samples || count != imu::kWindowLen) return false;
    // Signed age: a sample stored just after nowMs was read (slightly "in the future")
    // counts as fresh too.
    const int32_t age = static_cast<int32_t>(nowMs - samples[count - 1].t_ms);
    if (age > kMaxAgeMs || age < -kMaxAgeMs) return false;
    for (unsigned i = 1; i < count; ++i) {
        // Clipped samples are kept: clipping only makes strong motion look a little
        // weaker, while rejecting the window turned the most violent shaking into a
        // data-quality fault instead of an alert. (Task A still counts them.)
        if (samples[i].t_ms == samples[i - 1].t_ms ||
            imu_missed_between(samples[i - 1].t_ms, samples[i].t_ms,
                               1000000u / imu::kOdrHz)) return false;
    }
    return true;
}

// Intensity 0..1 of samples [first, count): acceleration and rotation RMS around the
// window's means (removes gravity and the gyro offset).
float intensity(const ImuSample* samples, unsigned first, unsigned count,
                const float accMean[3], const float gyroMean[3]) {
    float accEnergy = 0;
    float gyroEnergy = 0;
    for (unsigned i = first; i < count; ++i) {
        for (unsigned axis = 0; axis < 3; ++axis) {
            const float a = samples[i].acc[axis] - accMean[axis];
            const float g = samples[i].gyro[axis] - gyroMean[axis];
            accEnergy += a * a;
            gyroEnergy += g * g;
        }
    }
    const float n = static_cast<float>(count - first);
    const float acceleration = std::sqrt(accEnergy / n) * imu::kAccGPerLsb;
    const float rotation = std::sqrt(gyroEnergy / n) * imu::kGyroDpsPerLsb;
    return 0.65f * ramp(acceleration, 0.20f, 0.95f) + 0.35f * ramp(rotation, 30.0f, 145.0f);
}

// Acceleration autocorrelation at `lag` samples (not normalised).
float correlation(const ImuSample* samples, unsigned count, unsigned lag, const float accMean[3]) {
    float cross = 0;
    for (unsigned axis = 0; axis < 3; ++axis) {
        for (unsigned i = lag; i < count; ++i) {
            cross += (samples[i].acc[axis] - accMean[axis]) *
                     (samples[i - lag].acc[axis] - accMean[axis]);
        }
    }
    return cross;
}

unsigned matchScore(const ImuSample* samples, unsigned count) {
    float accMean[3]{};
    float gyroMean[3]{};
    for (unsigned axis = 0; axis < 3; ++axis) {
        for (unsigned i = 0; i < count; ++i) {
            accMean[axis] += samples[i].acc[axis];
            gyroMean[axis] += samples[i].gyro[axis];
        }
        accMean[axis] /= count;
        gyroMean[axis] /= count;
    }
    const float accEnergy = correlation(samples, count, 0, accMean);
    if (accEnergy <= 0) return 0;

    // Rhythm: the highest autocorrelation PEAK at a lag of 1/6 to 2/3 s, i.e. motion
    // that repeats at about 1.5-6 Hz. Only local maxima count: slow, smooth motion
    // correlates strongly at every short lag without repeating, and is not rhythm.
    const unsigned hz = (imu_rate_millihz(count, samples[0].t_ms,
                                          samples[count - 1].t_ms) + 500) / 1000;
    const unsigned low = (hz + 5) / 6;
    const unsigned high = 2 * hz / 3;
    float rhythm = 0;
    float previous = correlation(samples, count, low - 1, accMean);
    float current = correlation(samples, count, low, accMean);
    for (unsigned lag = low; lag <= high && lag + 1 < count; ++lag) {
        const float next = correlation(samples, count, lag + 1, accMean);
        if (current >= previous && current >= next) rhythm = std::max(rhythm, current / accEnergy);
        previous = current;
        current = next;
    }

    // The whole 4 s AND the newest second must be intense: the score then follows the
    // current motion, so a short burst stops counting as soon as it ends instead of
    // staying a "match" while it is still inside the window.
    const unsigned recentFrom = count > hz ? count - hz : 0;
    const float level = std::min(intensity(samples, 0, count, accMean, gyroMean),
                                 intensity(samples, recentFrom, count, accMean, gyroMean));
    return static_cast<unsigned>(100 * level * ramp(rhythm, 0.25f, 0.72f) + 0.5f);
}
}

const char* stateName(State state) {
    switch (state) {
        case State::Monitoring: return "Monitoring";
        case State::Candidate: return "Candidate";
        case State::Alert: return "Alert";
        case State::Cooldown: return "Cooldown";
    }
    return "Monitoring";
}

Result Detector::update(const ImuSample* samples, unsigned count, uint32_t nowMs) {
    const bool valid = usable(samples, count, nowMs);
    const unsigned score = valid ? matchScore(samples, count) : 0;
    const bool match = valid && score >= kCandidateScore;
    const auto elapsed = nowMs - since_;
    State next = state_;
    switch (state_) {
        case State::Monitoring:
            if (match) next = State::Candidate;
            break;
        case State::Candidate:
            if (!match) next = State::Monitoring;
            else if (elapsed >= kPersistMs) next = State::Alert;
            break;
        case State::Alert:
            if (elapsed >= kAlertMs) next = State::Cooldown;
            break;
        case State::Cooldown:
            // The episode ends only after the score has stayed low for kRearmQuietMs, so
            // pauses within one episode don't cause a second alert.
            if (valid && score <= kQuietScore) {
                if (!quiet_) {
                    quiet_ = true;
                    quietSince_ = nowMs;
                } else if (nowMs - quietSince_ >= kRearmQuietMs) {
                    next = State::Monitoring;
                }
            } else {
                quiet_ = false;
            }
            break;
    }
    const bool newEvent = next == State::Alert && state_ != State::Alert;
    if (next != state_) {
        since_ = nowMs;
        quiet_ = false;
    }
    state_ = next;
    return {newEvent, state_, score, valid};
}

// ---------------------------------------------------------------------------------------
// Level 2 (see motion_detector.h)
namespace {
constexpr float kModelHit = 0.5f;
constexpr unsigned kModelNeed = 8, kModelOf = 10;      // 8 of the last 10 runs
constexpr unsigned kNetNeed = 16, kNetOf = 20;         // 16 of the last 20 runs
constexpr unsigned kGiveUpRuns = 5;                    // Candidate -> Monitoring without hits
// The safety net's sequence evidence (ablations/explore_sequence.py, docs/EVALUATION.md)
constexpr unsigned kSlowMinRated = 12;                 // rated runs the slowing test needs
constexpr float kSlowTau = -0.6f;                      // Kendall's tau at or below
constexpr float kSlowChange = 0.85f;                   // fitted change over the history at or below
constexpr unsigned kRatedMinOnsets = 4;                // a window's jerk rate needs 4 jerks ...
constexpr float kRateAgree = 0.25f;                    // ... and to be within 25% of f_dom
constexpr uint32_t kLongWaitMs = 300000;               // 5 minutes of rhythm: alert regardless
constexpr uint32_t kWaitMs = 30000;                    // after the last net hit: wait this long for
                                                       // stillness to start (the slow clonic tail)
constexpr uint32_t kStillForMs = 20000;                // stillness that lasts this long: alert

unsigned hits(uint32_t history, unsigned of)
{
    const uint32_t mask = of >= 32 ? 0xFFFFFFFFu : ((1u << of) - 1u);
    uint32_t v = history & mask;
    unsigned n = 0;
    while (v) { v &= v - 1; n++; }
    return n;
}

constexpr unsigned kMaxPairs = DetectorL2::kRateHistory * (DetectorL2::kRateHistory - 1) / 2;
float g_slopes[kMaxPairs];   // jerk_rate_trend's pairwise slopes (static: not on loop()'s stack)
}

RateTrend jerk_rate_trend(const float* rates, unsigned count) {
    RateTrend t{0, 0.0f, 1.0f};
    if (count > DetectorL2::kRateHistory) count = DetectorL2::kRateHistory;
    unsigned index[DetectorL2::kRateHistory];
    float logRate[DetectorL2::kRateHistory];
    for (unsigned i = 0; i < count; ++i) {
        if (rates[i] > 0.0f) {
            index[t.rated] = i;
            logRate[t.rated] = std::log(rates[i]);
            t.rated++;
        }
    }
    if (t.rated < 2) return t;
    int concordant = 0;
    unsigned pairs = 0;
    for (unsigned a = 0; a < t.rated; ++a) {
        for (unsigned b = a + 1; b < t.rated; ++b) {
            if (logRate[b] > logRate[a]) concordant++;
            else if (logRate[b] < logRate[a]) concordant--;
            g_slopes[pairs++] = (logRate[b] - logRate[a]) / static_cast<float>(index[b] - index[a]);
        }
    }
    t.tau = static_cast<float>(concordant) / static_cast<float>(pairs);
    std::sort(g_slopes, g_slopes + pairs);
    const float median = (pairs % 2) ? g_slopes[pairs / 2]
                                     : 0.5f * (g_slopes[pairs / 2 - 1] + g_slopes[pairs / 2]);
    t.change = std::exp(median * static_cast<float>(count - 1));
    return t;
}

bool jerk_rate_slowing(const float* rates, unsigned count) {
    const RateTrend t = jerk_rate_trend(rates, count);
    return t.rated >= kSlowMinRated && t.tau <= kSlowTau && t.change <= kSlowChange;
}

bool rhythm_frequency_falling(const float* fdoms, unsigned count) {
    const RateTrend t = jerk_rate_trend(fdoms, count);
    return t.rated >= kSlowMinRated && t.tau < 0.0f && t.change < 1.0f;
}

Result DetectorL2::update(const ImuSample* samples, unsigned count, uint32_t nowMs) {
    const bool valid = usable(samples, count, nowMs);
    level1_ = valid ? matchScore(samples, count) : 0;
    probability_ = 0;
    float rate = 0.0f;     // this run's jerk rate (0: none)
    float fdom = 0.0f;     // this run's rhythm frequency (0: none)
    bool still = false;
    features_ = WindowFeatures{};
    if (valid) {
        WindowFeatures& f = features_;
        if (compute_features(samples, count, &f)) {
            probability_ = seizure_probability(f);
            if (f.f_dom > 0.0f) fdom = f.f_dom;
            // The jerk rate counts only when it agrees with the rhythm's own frequency. On
            // smooth (not jerky) shaking the onset counter can see two peaks per cycle, so a
            // cadence that speeds up past ~4.5 Hz would read as a rate halving: a fake slowing.
            if (f.onsets >= kRatedMinOnsets && f.onset_rate > 0.0f && f.f_dom > 0.0f &&
                std::fabs(f.onset_rate / f.f_dom - 1.0f) <= kRateAgree) {
                rate = f.onset_rate;
            }
            still = f.still;
        }
    }
    const bool modelHit = useModel_ && valid && probability_ >= kModelHit;
    const bool netHit = valid && level1_ >= kCandidateScore;
    lastHit_ = modelHit || netHit;
    modelHits_ = (modelHits_ << 1) | (modelHit ? 1u : 0u);
    netHits_ = (netHits_ << 1) | (netHit ? 1u : 0u);
    for (unsigned i = 1; i < kRateHistory; ++i) {
        rates_[i - 1] = rates_[i];
        fdoms_[i - 1] = fdoms_[i];
    }
    rates_[kRateHistory - 1] = rate;
    fdoms_[kRateHistory - 1] = fdom;
    if (netHit) {
        lastNetHit_ = nowMs;
        stillRun_ = false;               // stillness counts only once the strong rhythm stops
    } else if (still) {
        if (!stillRun_) {
            stillRun_ = true;
            stillSince_ = nowMs;
        }
    } else {
        stillRun_ = false;
    }
    const unsigned p100 = static_cast<unsigned>(100.0f * probability_ + 0.5f);
    const unsigned score = p100 > level1_ ? p100 : level1_;

    const auto elapsed = nowMs - since_;
    State next = state_;
    switch (state_) {
        case State::Monitoring:
            if (modelHit || netHit) next = State::Candidate;
            break;
        case State::Candidate:
            if (hits(modelHits_, kModelOf) >= kModelNeed) {
                next = State::Alert;
                path_ = 1;
                break;
            }
            if (!waiting_ && hits(netHits_, kNetOf) >= kNetNeed) {
                waiting_ = true;
                waitSince_ = nowMs;
            }
            if (waiting_) {
                if (netHit && jerk_rate_slowing(rates_, kRateHistory) &&
                    rhythm_frequency_falling(fdoms_, kRateHistory)) {
                    next = State::Alert;
                    path_ = 2;
                } else if (nowMs - waitSince_ >= kLongWaitMs) {
                    next = State::Alert;
                    path_ = 3;
                } else {
                    // stillness that began while the net was still waiting
                    const bool stillAfter = stillRun_ && stillSince_ - lastNetHit_ <= kWaitMs;
                    if (stillAfter && nowMs - stillSince_ >= kStillForMs) {
                        next = State::Alert;
                        path_ = 4;
                    } else if (!stillAfter && nowMs - lastNetHit_ > kWaitMs) {
                        waiting_ = false;    // the activity carried on in another form
                    }
                }
            }
            if (next == state_ && !waiting_ && hits(modelHits_ | netHits_, kGiveUpRuns) == 0) {
                next = State::Monitoring;
            }
            break;
        case State::Alert:
            if (elapsed >= kAlertMs) next = State::Cooldown;
            break;
        case State::Cooldown:
            if (valid && !modelHit && !netHit && level1_ <= kQuietScore) {
                if (!quiet_) {
                    quiet_ = true;
                    quietSince_ = nowMs;
                } else if (nowMs - quietSince_ >= kRearmQuietMs) {
                    next = State::Monitoring;
                }
            } else {
                quiet_ = false;
            }
            break;
    }
    const bool newEvent = next == State::Alert && state_ != State::Alert;
    if (newEvent) waiting_ = false;
    if (next != state_) {
        since_ = nowMs;
        quiet_ = false;
        if (next == State::Monitoring) {   // a new episode starts clean
            modelHits_ = 0;
            netHits_ = 0;
            waiting_ = false;
        }
    }
    state_ = next;
    return {newEvent, state_, score, valid};
}
}
