// imu_sample.cpp - see imu_sample.h
#include "imu_sample.h"

// Combine a low and a high byte into a signed 16-bit value (two's complement).
// Bytes are uint8_t, so a low byte >= 0x80 is not sign-extended by mistake.
static int16_t le16(uint8_t lo, uint8_t hi)
{
    return (int16_t)(uint16_t)(((uint16_t)hi << 8) | lo);
}

void imu_decode_burst(const uint8_t raw[12], uint32_t t_ms, ImuSample *out)
{
    out->t_ms = t_ms;
    for (int i = 0; i < 3; i++) {
        out->gyro[i] = le16(raw[2 * i], raw[2 * i + 1]);       // bytes 0..5: gyro X, Y, Z
        out->acc[i]  = le16(raw[6 + 2 * i], raw[7 + 2 * i]);  // bytes 6..11: accel X, Y, Z
    }
}

bool imu_is_saturated(const ImuSample *s)
{
    for (int i = 0; i < 3; i++) {
        if (s->acc[i] == INT16_MAX || s->acc[i] == INT16_MIN) return true;
        if (s->gyro[i] == INT16_MAX || s->gyro[i] == INT16_MIN) return true;
    }
    return false;
}

bool imu_same_values(const ImuSample *a, const ImuSample *b)
{
    for (int i = 0; i < 3; i++) {
        if (a->acc[i] != b->acc[i] || a->gyro[i] != b->gyro[i]) return false;
    }
    return true;
}
