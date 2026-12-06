#pragma once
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
}
