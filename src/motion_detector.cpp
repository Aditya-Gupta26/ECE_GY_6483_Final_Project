#include "motion_detector.h"
#include "imu_config.h"
#include "sample_checks.h"
#include <algorithm>
#include <cmath>

namespace synapsense {
namespace {
float ramp(float value, float low, float high) {
    return std::max(0.0f, std::min(1.0f, (value - low) / (high - low)));
}

bool usable(const ImuSample* samples, unsigned count, uint32_t nowMs) {
    if (!samples || count != imu::kWindowLen ||
        nowMs - samples[count - 1].t_ms > 250u) return false;
    for (unsigned i = 0; i < count; ++i) {
        if (imu_is_saturated(&samples[i])) return false;
        if (i > 0 && (samples[i].t_ms == samples[i - 1].t_ms ||
            imu_missed_between(samples[i - 1].t_ms, samples[i].t_ms,
                               1000000u / imu::kOdrHz))) return false;
    }
    return true;
}

unsigned matchScore(const ImuSample* samples, unsigned count) {
    float accEnergy = 0;
    float gyroEnergy = 0;
    float means[3]{};
    for (unsigned axis = 0; axis < 3; ++axis) {
        float gyroMean = 0;
        for (unsigned i = 0; i < count; ++i) {
            means[axis] += samples[i].acc[axis];
            gyroMean += samples[i].gyro[axis];
        }
        means[axis] /= count;
        gyroMean /= count;
        for (unsigned i = 0; i < count; ++i) {
            const float a = samples[i].acc[axis] - means[axis];
            const float g = samples[i].gyro[axis] - gyroMean;
            accEnergy += a * a;
            gyroEnergy += g * g;
        }
    }
    if (accEnergy <= 0) return 0;

    const unsigned hz = (imu_rate_millihz(count, samples[0].t_ms,
                                          samples[count - 1].t_ms) + 500) / 1000;
    float rhythm = 0;
    for (unsigned lag = (hz + 5) / 6; lag <= 2 * hz / 3 && lag < count; ++lag) {
        float cross = 0;
        for (unsigned axis = 0; axis < 3; ++axis) {
            for (unsigned i = lag; i < count; ++i) {
                cross += (samples[i].acc[axis] - means[axis]) *
                         (samples[i - lag].acc[axis] - means[axis]);
            }
        }
        rhythm = std::max(rhythm, cross / accEnergy);
    }
    const float acceleration = std::sqrt(accEnergy / count) * imu::kAccGPerLsb;
    const float rotation = std::sqrt(gyroEnergy / count) * imu::kGyroDpsPerLsb;
    const float intensity = 0.65f * ramp(acceleration, 0.20f, 0.95f)
                          + 0.35f * ramp(rotation, 30.0f, 145.0f);
    return static_cast<unsigned>(100 * intensity * ramp(rhythm, 0.25f, 0.72f) + 0.5f);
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
    const auto elapsed = nowMs - since_;
    State next = state_;
    switch (state_) {
        case State::Monitoring:
            if (valid && score >= 70) next = State::Candidate;
            break;
        case State::Candidate:
            if (!valid || score < 70) next = State::Monitoring;
            else if (elapsed >= 2000) next = State::Alert;
            break;
        case State::Alert:
            if (elapsed >= 2000) next = State::Cooldown;
            break;
        case State::Cooldown:
            if (valid && elapsed >= 3000 && score <= 35) next = State::Monitoring;
            break;
    }
    const bool newEvent = next == State::Alert && state_ != State::Alert;
    if (next != state_) since_ = nowMs;
    state_ = next;
    return {newEvent, state_, score, valid};
}
}
