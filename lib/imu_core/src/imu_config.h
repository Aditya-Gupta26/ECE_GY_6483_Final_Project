// imu_config.h - every acquisition setting in one place.
#pragma once
#include <stdint.h>
#include "lsm6_regs.h"

// Sensor output data rate in Hz (26, 52 or 104).
#ifndef IMU_ODR_HZ
#define IMU_ODR_HZ 52
#endif

namespace imu {

// ---- Sampling ---------------------------------------------------------------------
// 52 Hz: Nyquist limit 26 Hz, ~10 readings per swing of a 5 Hz jerk, half the cost of 104 Hz.
constexpr uint32_t kOdrHz = IMU_ODR_HZ;
// No 208 Hz: its 4.8 ms period is too close to the 1 ms timestamp resolution.
static_assert(kOdrHz == 26 || kOdrHz == 52 || kOdrHz == 104, "IMU_ODR_HZ must be 26, 52 or 104");
static_assert(lsm6_odr_code(kOdrHz) != 0, "no register code for this IMU_ODR_HZ");

constexpr uint32_t kPeriodUs = (1000000u + kOdrHz / 2u) / kOdrHz;

// Missed-interrupt fallback: read STATUS_REG after ~1.2 periods (24 ms at 52 Hz). Must stay
// within 1-1.5 periods so the late sample is not counted as missed.
constexpr uint32_t kPollTimeoutMs = (kPeriodUs * 12u + 9999u) / 10000u;
static_assert(kPollTimeoutMs * 1000u > kPeriodUs, "poll timeout must exceed one period");
static_assert(kPollTimeoutMs * 2000u < 3u * kPeriodUs, "poll timeout must stay under 1.5 periods");

// After kFastPollAfterPolled polled samples in a row, poll every ~0.4 periods (7 ms) until an
// interrupt arrives; a sample stays readable for a whole period, so none is lost.
constexpr uint32_t kFastPollMs = (kPeriodUs * 4u) / 10000u;
constexpr uint32_t kFastPollAfterPolled = 3;
static_assert(kFastPollMs >= 1u, "fast poll interval must be at least 1 ms");
static_assert(kFastPollMs * 1000u * 5u <= kPeriodUs * 2u, "fast poll must stay at or under 0.4 periods");

// ---- Ranges (fixed): +/-16 g and +/-2000 dps, factors from ST's driver -------------
constexpr uint8_t  kFsXl = LSM6_FS_XL_16G;
constexpr uint8_t  kFsG  = LSM6_FS_G_2000DPS;
constexpr uint32_t kAccMicroGPerLsb    = 488;
constexpr uint32_t kGyroMilliDpsPerLsb = 70;
constexpr float    kAccGPerLsb    = 0.000488f;
constexpr float    kGyroDpsPerLsb = 0.070f;

// ---- Rolling window ---------------------------------------------------------------
constexpr uint32_t kRingSeconds   = 10;
constexpr uint32_t kRingLen       = kOdrHz * kRingSeconds;
constexpr uint32_t kWindowSeconds = 4;
constexpr uint32_t kWindowLen     = kOdrHz * kWindowSeconds;
constexpr uint32_t kHopSeconds    = 1;
static_assert(kWindowLen <= kRingLen, "the ring must hold at least one window");

// ---- Start-up timing --------------------------------------------------------------
// After power-up: ST's example waits 15 ms, Seeed's library 10 ms.
constexpr uint32_t kPowerUpMs = 20;
// Settle after configuring (Recitation 6 waits 100 ms).
constexpr uint32_t kSettleMs = 250;

// ---- Fault detection --------------------------------------------------------------
// No stored sample for this long = stall.
constexpr uint32_t kStallTimeoutMs = 100;
static_assert(kStallTimeoutMs * 1000u >= 2u * kPeriodUs, "stall timeout must span >= 2 periods");

// All six raw values unchanged this long = frozen; a live sensor always shows noise (Recitation 6).
constexpr uint32_t kFrozenSeconds = 3;
constexpr uint32_t kFrozenRunLen  = kOdrHz * kFrozenSeconds;

constexpr uint32_t kMaxConsecutiveI2cErrors = 5;

// Waits between re-initialisations after an immediate first one; reset once samples flow again.
constexpr uint32_t kRecoveryBackoffMs[] = {200, 1000, 5000};
constexpr uint32_t kRecoveryBackoffSteps = sizeof(kRecoveryBackoffMs) / sizeof(kRecoveryBackoffMs[0]);

// Failed re-initialisations in a row before a full chip reset, which power-cycles the IMU.
// Only if the sensor has worked since boot, so a dead sensor cannot cause a reboot loop.
constexpr uint32_t kResetAfterFailedRecoveries = 6;

// ---- Built-in functions of the IMU -------------------------------------------------
// Impact: a change of more than 3 g between samples. WAKE_UP_THS compares the slope
// (acc(t) - acc(t-1)) / 2 in steps of full scale / 64 (ST AN5130 3.7.1): 1.5 g is code 6.
constexpr uint32_t kAccFullScaleG = 16;
static_assert(kFsXl == LSM6_FS_XL_16G, "kAccFullScaleG must match kFsXl");
constexpr float kImpactG = 3.0f;
constexpr uint8_t kWakeUpThsCode =
    static_cast<uint8_t>(kImpactG / 2.0f * 64.0f / static_cast<float>(kAccFullScaleG) + 0.5f);
static_assert(kWakeUpThsCode == 6 && kWakeUpThsCode <= LSM6_WK_THS_MASK, "wake-up threshold code (3 g change)");
// Free-fall: below 312 mg for at least 6 samples (115 ms at 52 Hz).
constexpr uint8_t kFreeFallSamples = 6;
constexpr uint8_t kFreeFallCode = static_cast<uint8_t>((kFreeFallSamples << LSM6_FF_DUR_SHIFT) | LSM6_FF_THS_312MG);
static_assert(kFreeFallCode == 0x33, "FREE_FALL: duration 6 samples, threshold 312 mg");

}  // namespace imu
