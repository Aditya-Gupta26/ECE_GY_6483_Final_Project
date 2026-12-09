#pragma once
#include "features.h"
#include "imu_sample.h"

namespace synapsense {
enum class State { Monitoring, Candidate, Alert, Cooldown };
struct Result {
    bool newEvent;
    State state;
    unsigned score;
    bool valid;
};
const char* stateName(State state);

class Detector {
public:
    // Pass a fresh chronological window. Pass nullptr during a sensor fault.
    Result update(const ImuSample* samples, unsigned count, uint32_t nowMs);
private:
    State state_ = State::Monitoring;
    uint32_t since_ = 0;
    bool quiet_ = false;        // Cooldown: the score has been low since quietSince_
    uint32_t quietSince_ = 0;
};

// Level 2 detector, same interface and states. Each run can be a model hit (probability
// >= 0.5) and a safety-net hit (Level 1 score >= 70). Alerts on 8 of 10 model hits or, once 16
// of 20 runs are net hits, on slowing jerks, 5 min of rhythm or 20 s of stillness after them.
// Re-armed after 10 s with no hit and a score <= 35. Mirrors training/safety_net.py.
class DetectorL2 {
public:
    static constexpr unsigned kRateHistory = 20;   // runs kept for the slowing test
    // useModel = false: safety net only; the probability is still computed and reported.
    explicit DetectorL2(bool useModel = true) : useModel_(useModel) {}
    Result update(const ImuSample* samples, unsigned count, uint32_t nowMs);
    float probability() const { return probability_; }
    unsigned level1Score() const { return level1_; }
    // 1 model, 2 slowing, 3 five minutes, 4 stillness afterwards; 0 = none yet.
    unsigned alertPath() const { return path_; }
    bool netWaiting() const { return waiting_; }
    bool lastHit() const { return lastHit_; }
    const WindowFeatures& features() const { return features_; }
private:
    bool useModel_;
    State state_ = State::Monitoring;
    uint32_t since_ = 0;
    bool quiet_ = false;
    uint32_t quietSince_ = 0;
    uint32_t modelHits_ = 0;    // one bit per run, newest in bit 0
    uint32_t netHits_ = 0;
    float probability_ = 0;
    unsigned level1_ = 0;
    unsigned path_ = 0;
    float rates_[kRateHistory] = {};   // jerk rate per run, oldest first; 0 = no rate that run
    float fdoms_[kRateHistory] = {};   // f_dom per run, the same way
    bool waiting_ = false;
    uint32_t waitSince_ = 0;
    uint32_t lastNetHit_ = 0;
    bool stillRun_ = false;            // still in every run since stillSince_
    uint32_t stillSince_ = 0;
    bool lastHit_ = false;
    WindowFeatures features_{};
};

// Trend of a jerk-rate history (Hz per run, oldest first; <= 0 = no rate) over its rated
// values: Kendall's tau (-1 = always falling) and the Theil-Sen fitted change over the whole
// history (0.8 = 20% slower). count <= DetectorL2::kRateHistory. Not re-entrant.
struct RateTrend {
    unsigned rated;   // values used
    float tau;
    float change;
};
RateTrend jerk_rate_trend(const float* rates, unsigned count);
// The slowing test: at least 12 rated values, tau <= -0.6 and change <= 0.85.
bool jerk_rate_slowing(const float* rates, unsigned count);
// Rhythm frequency confirmation: at least 12 values, tau < 0 and change < 1.
bool rhythm_frequency_falling(const float* fdoms, unsigned count);
}
