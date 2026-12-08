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

// The Level 2 detector (docs/ROADMAP.md L2-3 and L2-4, docs/EVALUATION.md). Same interface
// and states. Every second it computes the window features (lib/imu_core/src/features.h)
// and two pieces of evidence:
//   * the seizure-window model's probability (seizure_model.h), a hit when >= 0.5;
//   * the Level 1 score, a hit when >= 70 (the rule-based safety net).
// Alert (alertPath() says which way):
//   1  the model: 8 of the last 10 runs were model hits;
//   the safety net, once 16 of the last 20 runs were Level 1 hits (strong, sustained rhythm
//   the model may never have seen). Steady strong rhythm is also jogging, dribbling or a
//   hand shake, so the net then waits for what a convulsive seizure does next:
//   2  the jerks slow down: over the last 20 runs the jerk rate falls steadily (Kendall's
//      tau <= -0.6) and by at least 15% (Theil-Sen fit), during a Level 1 hit, and the
//      rhythm frequency f_dom is falling too (tau < 0). A run's jerk rate (features.h
//      onset_rate) counts only if it is within 25% of that run's f_dom. Both checks exist
//      because on smooth (not jerky) shaking the onset counter sees two peaks per cycle
//      below ~4.5 Hz and gradually one above, so a cadence speeding up would read as a
//      jerk rate falling;
//   3  the rhythm goes on: 5 minutes after the net started waiting (the emergency threshold),
//      with no 30 s break;
//   4  stillness follows: the wrist becomes still within 30 s of the last Level 1 hit (the
//      clonic phase ends with jerks too slow for the Level 1 score) and stays still for
//      20 s (immobility after the seizure).
//   The net stops waiting 30 s after the last Level 1 hit unless the wrist is lying still
//   (the activity carried on in another form, e.g. walking after a run).
// Short gaps are tolerated; Candidate falls back to Monitoring after 5 runs without any hit
// (unless the net is waiting). One alert per episode: re-armed after 10 s with neither kind
// of hit and a Level 1 score of 35 or less. The reported score is the larger of
// 100 x probability and the Level 1 score. The rule was designed and measured in
// ablations/explore_sequence.py, which runs the same state machine in Python.
class DetectorL2 {
public:
    static constexpr unsigned kRateHistory = 20;   // runs of jerk rate kept for the slowing test
    // useModel = false: the safety net alone (the model's probability is still computed and
    // reported, but never makes a hit). For tests and the evaluation's "model off" check.
    explicit DetectorL2(bool useModel = true) : useModel_(useModel) {}
    Result update(const ImuSample* samples, unsigned count, uint32_t nowMs);
    float probability() const { return probability_; }   // the model's last probability
    unsigned level1Score() const { return level1_; }     // the Level 1 score of the last run
    // Which evidence raised the last alert (see above): 1 model, 2 slowing, 3 five minutes,
    // 4 stillness afterwards; 0 = none yet.
    unsigned alertPath() const { return path_; }
    bool netWaiting() const { return waiting_; }          // the safety net is waiting for evidence
    bool lastHit() const { return lastHit_; }              // the last run was a model or net hit
    // The window features of the last run (for the dashboard's live values); ok is false if
    // that window was unusable.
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
    float fdoms_[kRateHistory] = {};   // rhythm frequency f_dom per run, the same way
    bool waiting_ = false;             // the safety net's 16 of 20 was reached: waiting
    uint32_t waitSince_ = 0;
    uint32_t lastNetHit_ = 0;
    bool stillRun_ = false;            // still in every run since stillSince_ (after the last net hit)
    uint32_t stillSince_ = 0;
    bool lastHit_ = false;
    WindowFeatures features_{};
};

// The trend of a jerk-rate history (Hz per run, oldest first; 0 or less = no rate that run),
// over the rated values only: Kendall's tau of rate against run number (-1: every later
// value is lower) and the Theil-Sen slope of log(rate) (the median of every pairwise slope),
// given as the fitted change over the whole history: exp(slope x (count - 1)), 0.8 = 20%
// slower at the end. Both are rank or median based, so one odd value can't make or break
// it. count <= DetectorL2::kRateHistory. Not re-entrant (one static buffer).
struct RateTrend {
    unsigned rated;   // values used
    float tau;
    float change;
};
RateTrend jerk_rate_trend(const float* rates, unsigned count);
// The safety net's slowing test: at least 12 rated values, tau <= -0.6 and change <= 0.85.
bool jerk_rate_slowing(const float* rates, unsigned count);
// The confirmation from the rhythm frequency: at least 12 values, tau < 0 and change < 1.
bool rhythm_frequency_falling(const float* fdoms, unsigned count);
}
