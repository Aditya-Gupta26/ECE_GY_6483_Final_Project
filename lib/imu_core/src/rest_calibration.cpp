// rest_calibration.cpp - see rest_calibration.h.
#include "rest_calibration.h"

#include <math.h>
#include <string.h>

#include "imu_config.h"

namespace cal {

const char *result_name(Result r)
{
    switch (r) {
        case Result::Running: return "running";
        case Result::Ok: return "ok";
        case Result::Moved: return "moved";
        case Result::OutOfRange: return "range";
        case Result::TooFew: return "few";
        case Result::Idle: return "idle";
    }
    return "?";
}

void Calibrator::start(uint32_t nowMs)
{
    *this = Calibrator();
    running_ = true;
    startMs_ = nowMs;
}

void Calibrator::add(const ImuSample &s)
{
    if (!running_ || moved_) return;
    if (haveLast_ && static_cast<int32_t>(s.t_ms - lastT_) <= 0) return;   // already seen
    if (static_cast<int32_t>(s.t_ms - startMs_) < 0) return;               // from before the start
    haveLast_ = true;
    lastT_ = s.t_ms;
    float a2 = 0.0f, w2 = 0.0f;
    for (int k = 0; k < 3; k++) {
        const float a = static_cast<float>(s.acc[k]) * imu::kAccGPerLsb;
        const float w = static_cast<float>(s.gyro[k]) * imu::kGyroDpsPerLsb;
        a2 += a * a;
        w2 += w * w;
        accSum_[k] += a;
    }
    const float mag = sqrtf(a2), wmag = sqrtf(w2);
    if (wmag > kMovedDps || mag < kMovedMagLowG || mag > kMovedMagHighG) {
        moved_ = true;
        return;
    }
    magSum_ += mag;
    unsigned bin = static_cast<unsigned>(wmag * 4.0f);
    if (bin >= kBins) bin = kBins - 1;
    if (hist_[bin] < 0xFFFF) hist_[bin]++;
    n_++;
}

Result Calibrator::poll(uint32_t nowMs, Values *out)
{
    if (!running_) return Result::Idle;
    if (!moved_ && static_cast<uint32_t>(nowMs - startMs_) < kDurationMs) return Result::Running;
    running_ = false;
    if (moved_) return Result::Moved;
    if (n_ < kMinSamples) return Result::TooFew;
    const float mag_ref = static_cast<float>(magSum_ / n_);
    if (!(mag_ref >= kRefLowG && mag_ref <= kRefHighG)) return Result::OutOfRange;
    // the 95th percentile of |gyro| (upper edge of its bin)
    const uint32_t need = (n_ * 95u + 99u) / 100u;
    uint32_t seen = 0;
    unsigned bin = 0;
    for (; bin < kBins; bin++) {
        seen += hist_[bin];
        if (seen >= need) break;
    }
    const float p95 = static_cast<float>(bin + 1) * 0.25f;
    float still = kTremorFactor * p95;
    if (still < kStillMinDps) still = kStillMinDps;
    if (still > kStillMaxDps) still = kStillMaxDps;
    Values v;
    v.mag_ref_g = mag_ref;
    v.still_dps = still;
    const double gn = sqrt(accSum_[0] * accSum_[0] + accSum_[1] * accSum_[1] + accSum_[2] * accSum_[2]);
    for (int k = 0; k < 3; k++) v.gravity[k] = gn > 0.0 ? static_cast<float>(accSum_[k] / gn) : 0.0f;
    if (out) *out = v;
    return Result::Ok;
}

uint32_t crc32(const void *data, size_t len)
{
    const uint8_t *p = static_cast<const uint8_t *>(data);
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

void record_pack(const Values &v, Record *r)
{
    memset(r, 0, sizeof *r);
    r->magic = kMagic;
    r->version = kVersion;
    r->size = static_cast<uint16_t>(sizeof *r);
    r->mag_ref_g = v.mag_ref_g;
    r->still_dps = v.still_dps;
    for (int k = 0; k < 3; k++) r->gravity[k] = v.gravity[k];
    r->crc = crc32(r, offsetof(Record, crc));
}

bool record_unpack(const Record *r, Values *v)
{
    if (r->magic != kMagic || r->version != kVersion || r->size != sizeof *r) return false;
    if (r->crc != crc32(r, offsetof(Record, crc))) return false;
    if (!(r->mag_ref_g >= kRefLowG && r->mag_ref_g <= kRefHighG)) return false;
    if (!(r->still_dps >= kStillMinDps && r->still_dps <= kStillMaxDps)) return false;
    v->mag_ref_g = r->mag_ref_g;
    v->still_dps = r->still_dps;
    for (int k = 0; k < 3; k++) v->gravity[k] = r->gravity[k];
    return true;
}

}  // namespace cal
