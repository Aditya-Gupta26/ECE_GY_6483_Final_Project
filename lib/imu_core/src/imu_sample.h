// imu_sample.h - one IMU reading, and how to build it from the 12 burst bytes.
#pragma once
#include <stdint.h>

// Raw counts: full precision at half the memory of floats (Recitation 2).
typedef struct {
    uint32_t t_ms;     // ms since boot, taken right after the data-ready interrupt
    int16_t  acc[3];   // counts, +/-16 g full scale
    int16_t  gyro[3];  // counts, +/-2000 dps full scale
} ImuSample;

static_assert(sizeof(ImuSample) == 16, "ImuSample should be 16 bytes");

// From a burst read at OUTX_L_G: gyro X,Y,Z then accel X,Y,Z, little-endian (Recitation 6).
void imu_decode_burst(const uint8_t raw[12], uint32_t t_ms, ImuSample *out);

bool imu_is_saturated(const ImuSample *s);

bool imu_same_values(const ImuSample *a, const ImuSample *b);
