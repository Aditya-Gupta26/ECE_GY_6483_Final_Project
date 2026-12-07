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

// The Level 2 detector (docs/ROADMAP.md L2-4, docs/EVALUATION.md). Same interface and states.
// Every second it computes the window features (lib/imu_core/src/features.h) and two pieces
// of evidence:
//   * the seizure-window model's probability (seizure_model.h), a hit when >= 0.5;
//   * the Level 1 score, a hit when >= 70 (the rule-based safety net).
// Alert when 8 of the last 10 runs were model hits, OR 16 of the last 20 were Level 1 hits
// (strong, sustained rhythmic movement alerts even if the model has never seen it). Short
// gaps are tolerated; Candidate falls back to Monitoring after 5 runs without any hit.
// One alert per episode: re-armed after 10 s with neither kind of hit and a Level 1 score of
// 35 or less. The reported score is the larger of 100 x probability and the Level 1 score.
class DetectorL2 {
public:
    Result update(const ImuSample* samples, unsigned count, uint32_t nowMs);
    float probability() const { return probability_; }   // the model's last probability
    unsigned level1Score() const { return level1_; }     // the Level 1 score of the last run
    // Which evidence raised the last alert: 1 = the model, 2 = the safety net, 0 = none yet.
    unsigned alertPath() const { return path_; }
private:
    State state_ = State::Monitoring;
    uint32_t since_ = 0;
    bool quiet_ = false;
    uint32_t quietSince_ = 0;
    uint32_t modelHits_ = 0;    // one bit per run, newest in bit 0
    uint32_t netHits_ = 0;
    float probability_ = 0;
    unsigned level1_ = 0;
    unsigned path_ = 0;
    GyroBias bias_;
};
}
