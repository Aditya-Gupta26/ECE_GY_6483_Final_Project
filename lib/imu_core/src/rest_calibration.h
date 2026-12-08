// rest_calibration.h - the first-wear calibration (docs/ROADMAP.md L2-6, the part that needs
// no activity recording), started from the dashboard: the wearer rests the forearm on a
// table, palm down, and keeps still for 15 s.
//
// Why: on a resting wrist the stillness check of features.cpp ("| |a| - 1 g | < 0.05 g and
// every gyro sample under 8 deg/s") held in only 46-80% of seconds (wrist recordings of
// 2026-12-08), because this board reads 1.02 g at rest (on the desk too) and an arm at rest
// trembles a little. Stillness is a model input and the safety net's "lying still
// afterwards" path needs 20 s of it.
//
// What it measures and how it is used (only by the stillness check):
//   - the resting reading |a| (mean): the stillness check's reference instead of 1 g,
//     accepted between 0.95 and 1.05 g;
//   - the resting tremor (95th percentile of |gyro|): the stillness limit becomes 1.5 x it,
//     never below the default 8 deg/s and never above 20 deg/s (seizure jerks reach
//     hundreds of deg/s);
//   - how the watch sits (the direction of gravity): kept for later posture cues.
// It never touches how strong a movement must be to count as a seizure (the research
// report: no published wrist amplitudes of real seizures, so that could silence them).
// What it cannot do: a single still pose cannot separate an accelerometer offset from a
// slight tilt, so the chip's offset registers are not set.
//
// Pure C++14, no Mbed: firmware glue (src/main_xiao.cpp) and host tests.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "imu_sample.h"

namespace cal {
constexpr uint32_t kDurationMs = 15000;     // the still hold
constexpr float kMovedDps = 30.0f;          // any sample faster: the wrist moved
constexpr float kMovedMagLowG = 0.90f;      // any |a| outside 0.90-1.10 g: moved (or a fault)
constexpr float kMovedMagHighG = 1.10f;
constexpr float kRefLowG = 0.95f;           // an accepted resting reading
constexpr float kRefHighG = 1.05f;
constexpr float kTremorFactor = 1.5f;       // stillness limit = 1.5 x the 95th percentile
constexpr float kStillMinDps = 8.0f;        // ... never below the default
constexpr float kStillMaxDps = 20.0f;       // ... never above this
constexpr unsigned kMinSamples = 600;       // about 11.5 s at 52 Hz

struct Values {
    float mag_ref_g = 1.0f;                 // the stillness check's "1 g"
    float still_dps = kStillMinDps;         // the stillness check's gyro limit
    float gravity[3] = {0.0f, 0.0f, 1.0f};  // unit vector, the watch's frame
};

enum class Result : uint8_t { Running, Ok, Moved, OutOfRange, TooFew, Idle };
const char *result_name(Result r);          // "ok", "moved", "range", "few", ...

class Calibrator {
public:
    void start(uint32_t nowMs);
    bool running() const { return running_; }
    // One sample; older or repeated samples (by timestamp) are ignored.
    void add(const ImuSample &s);
    // Running until kDurationMs have passed since start (or the wrist moved); then the
    // result, once (Idle afterwards). Fills *out on Ok.
    Result poll(uint32_t nowMs, Values *out);

private:
    static constexpr unsigned kBins = 160;  // |gyro| histogram, 0.25 deg/s bins up to 40
    bool running_ = false;
    bool moved_ = false;
    uint32_t startMs_ = 0;
    bool haveLast_ = false;
    uint32_t lastT_ = 0;
    uint32_t n_ = 0;
    double magSum_ = 0.0;
    double accSum_[3] = {0.0, 0.0, 0.0};
    uint16_t hist_[kBins] = {};
};

// The stored record: one flash page holds it (src/calibration_store.cpp).
struct Record {
    uint32_t magic;       // kMagic
    uint16_t version;     // kVersion
    uint16_t size;        // sizeof(Record)
    float mag_ref_g;
    float still_dps;
    float gravity[3];
    uint32_t crc;         // CRC-32 of everything before it
};
constexpr uint32_t kMagic = 0x53434C31u;    // "SCL1"
constexpr uint16_t kVersion = 1;

uint32_t crc32(const void *data, size_t len);
void record_pack(const Values &v, Record *r);
// False if the record is missing (erased flash), from another version, corrupt, or holds
// values outside the accepted bounds; then *v is left unchanged.
bool record_unpack(const Record *r, Values *v);
}  // namespace cal
