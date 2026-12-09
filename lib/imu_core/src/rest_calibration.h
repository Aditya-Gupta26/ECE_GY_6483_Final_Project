// rest_calibration.h - first-wear calibration: the forearm rests palm down for 15 s. Sets the
// stillness check's 1 g reference (0.95-1.05 g) and gyro limit (1.5 x tremor, 8-20 deg/s); it
// never changes how strong a movement must be to count as a seizure.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "imu_sample.h"

namespace cal {
constexpr uint32_t kDurationMs = 15000;
constexpr float kMovedDps = 30.0f;          // any sample faster: the wrist moved
constexpr float kMovedMagLowG = 0.90f;      // any |a| outside 0.90-1.10 g: moved (or a fault)
constexpr float kMovedMagHighG = 1.10f;
constexpr float kRefLowG = 0.95f;           // accepted resting |a|
constexpr float kRefHighG = 1.05f;
constexpr float kTremorFactor = 1.5f;       // stillness limit = 1.5 x the 95th percentile
constexpr float kStillMinDps = 8.0f;
constexpr float kStillMaxDps = 20.0f;
constexpr unsigned kMinSamples = 600;       // about 11.5 s at 52 Hz

struct Values {
    float mag_ref_g = 1.0f;                 // the stillness check's "1 g"
    float still_dps = kStillMinDps;         // the stillness check's gyro limit
    float gravity[3] = {0.0f, 0.0f, 1.0f};  // unit vector, the watch's frame
};

enum class Result : uint8_t { Running, Ok, Moved, OutOfRange, TooFew, Idle };
const char *result_name(Result r);

class Calibrator {
public:
    void start(uint32_t nowMs);
    bool running() const { return running_; }
    // Samples not newer than the last one are ignored.
    void add(const ImuSample &s);
    // Running until kDurationMs pass or the wrist moves; then the result once. Fills *out on Ok.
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

// Stored in one flash page (calibration_store.cpp).
struct Record {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    float mag_ref_g;
    float still_dps;
    float gravity[3];
    uint32_t crc;         // CRC-32 of everything before it
};
constexpr uint32_t kMagic = 0x53434C31u;    // "SCL1"
constexpr uint16_t kVersion = 1;

uint32_t crc32(const void *data, size_t len);
void record_pack(const Values &v, Record *r);
// False (and *v unchanged) if missing, another version, corrupt or out of bounds.
bool record_unpack(const Record *r, Values *v);
}  // namespace cal
