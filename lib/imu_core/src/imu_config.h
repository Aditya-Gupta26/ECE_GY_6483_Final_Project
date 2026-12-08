// imu_config.h - every Task A acquisition setting in one place.
//
// Pure C++14, no Mbed: also compiled into the host unit tests.
#pragma once
#include <stdint.h>
#include "lsm6_regs.h"

// Sensor output data rate in Hz. Builds can override it, e.g. -D IMU_ODR_HZ=104
// for B's recording sessions (see platformio.ini).
#ifndef IMU_ODR_HZ
#define IMU_ODR_HZ 52
#endif

namespace imu {

// ---- Sampling ---------------------------------------------------------------------
// 52 Hz: Nyquist limit 26 Hz, ~10 readings per swing of a 5 Hz jerk, half the cost of 104 Hz.
constexpr uint32_t kOdrHz = IMU_ODR_HZ;
// 208 Hz is left out on purpose: its 4.8 ms period is too close to the 1 ms
// resolution of the timestamps for reliable gap counting.
static_assert(kOdrHz == 26 || kOdrHz == 52 || kOdrHz == 104, "IMU_ODR_HZ must be 26, 52 or 104");
static_assert(lsm6_odr_code(kOdrHz) != 0, "no register code for this IMU_ODR_HZ");

// Sample period in microseconds, rounded to the nearest microsecond (52 Hz -> 19231 us).
constexpr uint32_t kPeriodUs = (1000000u + kOdrHz / 2u) / kOdrHz;

// If no data-ready interrupt arrives within ~1.2 periods, the acquisition thread
// checks STATUS_REG itself and reads the sample anyway (fallback for a missed
// interrupt). Rounded up to whole ms: 24 ms at 52 Hz. It must stay between 1 and 1.5
// periods: later than the next sample is due, but early enough that the sample's
// timestamp still counts as one period after the previous one (no false "missed").
constexpr uint32_t kPollTimeoutMs = (kPeriodUs * 12u + 9999u) / 10000u;
static_assert(kPollTimeoutMs * 1000u > kPeriodUs, "poll timeout must exceed one period");
static_assert(kPollTimeoutMs * 2000u < 3u * kPeriodUs, "poll timeout must stay under 1.5 periods");

// If that fallback had to read several samples in a row, the interrupt has
// apparently stopped working. Then poll every ~0.4 periods instead (7 ms at 52 Hz):
// a sample stays in the registers for a whole period, so none is lost, and reads
// stay 0.6-1.4 periods apart, which the gap counter never mistakes for a lost sample.
// Back to normal as soon as an interrupt arrives again.
constexpr uint32_t kFastPollMs = (kPeriodUs * 4u) / 10000u;
constexpr uint32_t kFastPollAfterPolled = 3;
static_assert(kFastPollMs >= 1u, "fast poll interval must be at least 1 ms");
static_assert(kFastPollMs * 1000u * 5u <= kPeriodUs * 2u, "fast poll must stay at or under 0.4 periods");

// ---- Ranges (fixed): +/-16 g and +/-2000 dps --------------------------------------
// Conversion factors from ST's driver: 0.488 mg per count, 70 mdps per count.
constexpr uint8_t  kFsXl = LSM6_FS_XL_16G;
constexpr uint8_t  kFsG  = LSM6_FS_G_2000DPS;
constexpr uint32_t kAccMicroGPerLsb    = 488;   // 0.488 mg = 488 micro-g per count
constexpr uint32_t kGyroMilliDpsPerLsb = 70;    // 70 milli-dps per count
constexpr float    kAccGPerLsb    = 0.000488f;  // g per count
constexpr float    kGyroDpsPerLsb = 0.070f;     // dps per count

// ---- Rolling window ---------------------------------------------------------------
// Ring buffer holds the last 10 s. B's detector copies the latest 4 s every 1 s.
constexpr uint32_t kRingSeconds   = 10;
constexpr uint32_t kRingLen       = kOdrHz * kRingSeconds;    // 520 samples at 52 Hz
constexpr uint32_t kWindowSeconds = 4;
constexpr uint32_t kWindowLen     = kOdrHz * kWindowSeconds;  // 208 samples at 52 Hz
constexpr uint32_t kHopSeconds    = 1;
static_assert(kWindowLen <= kRingLen, "the ring must hold at least one window");

// ---- Start-up timing --------------------------------------------------------------
// After power-up: ST's example waits 15 ms, Seeed's library 10 ms. We wait 20 ms.
constexpr uint32_t kPowerUpMs = 20;
// After configuring: let the gyro and accel settle before using data
// (Recitation 6 waits 100 ms; we wait longer to be safe).
constexpr uint32_t kSettleMs = 250;

// ---- Fault detection --------------------------------------------------------------
// No stored sample for this long = stall (several missed periods in a row).
constexpr uint32_t kStallTimeoutMs = 100;
static_assert(kStallTimeoutMs * 1000u >= 2u * kPeriodUs, "stall timeout must span >= 2 periods");

// All six raw values unchanged for this long = sensor output frozen. A working
// sensor always shows some noise on the accelerometer, even at rest (Recitation 6).
constexpr uint32_t kFrozenSeconds = 3;
constexpr uint32_t kFrozenRunLen  = kOdrHz * kFrozenSeconds;

// I2C failures in a row before the sensor is treated as lost and re-initialised.
constexpr uint32_t kMaxConsecutiveI2cErrors = 5;

// Recovery schedule after a fault: the first re-initialisation is immediate, then
// the waits between attempts are 200 ms, 1 s, then 5 s from there on. The count
// only resets once samples are actually stored again.
constexpr uint32_t kRecoveryBackoffMs[] = {200, 1000, 5000};
constexpr uint32_t kRecoveryBackoffSteps = sizeof(kRecoveryBackoffMs) / sizeof(kRecoveryBackoffMs[0]);

// After this many failed re-initialisations in a row, and only if the sensor had
// worked earlier since boot, reset the whole chip: start-up then power-cycles the
// IMU cleanly, which I2C alone cannot do. A sensor that never worked since boot
// causes no reset, so a dead sensor cannot make the board reboot in a loop.
constexpr uint32_t kResetAfterFailedRecoveries = 6;

// ---- Built-in functions of the IMU (docs/SENSOR_NATIVE.md) --------------------------
// Wake-up, used as an impact detector: a change of more than 3 g between two samples.
// The chip compares its slope filter, (acc(t) - acc(t-1)) / 2, with WAKE_UP_THS (ST AN5130
// section 3.7.1), and WAKE_UP_THS counts in full scale / 64 = 0.25 g at our +/-16 g:
// a 3 g change is a 1.5 g slope, code 6. (Code 12 had meant a 6 g change; found on the
// board on 2026-12-08.)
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
