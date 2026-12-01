// imu_sample.h - one IMU reading, and how to build it from the 12 burst bytes.
//
// Pure C++14, no Mbed: also compiled into the host unit tests.
#pragma once
#include <stdint.h>

// One reading: a timestamp plus the raw 16-bit counts from the sensor.
// Raw counts keep full precision at half the memory of floats (Recitation 2:
// data types matter). Convert with imu::kAccGPerLsb and imu::kGyroDpsPerLsb.
// (Same struct name as Recitation 6's EventQueue example, raw instead of float.)
typedef struct {
    uint32_t t_ms;     // ms since boot, taken right after the data-ready interrupt
    int16_t  acc[3];   // accelerometer x, y, z in counts (+/-16 g full scale)
    int16_t  gyro[3];  // gyroscope x, y, z in counts (+/-2000 dps full scale)
} ImuSample;

static_assert(sizeof(ImuSample) == 16, "ImuSample should be 16 bytes");

// Build a sample from the 12 bytes of a burst read that started at OUTX_L_G (0x22):
// gyro X,Y,Z then accel X,Y,Z, each value low byte first (little-endian, Recitation 6).
void imu_decode_burst(const uint8_t raw[12], uint32_t t_ms, ImuSample *out);

// True if any of the six axes sits at the 16-bit limit (+32767 or -32768), meaning
// the real motion went past the measurement range and the value is clipped.
bool imu_is_saturated(const ImuSample *s);

// True if all six raw values of a and b are identical (timestamps are ignored).
bool imu_same_values(const ImuSample *a, const ImuSample *b);
