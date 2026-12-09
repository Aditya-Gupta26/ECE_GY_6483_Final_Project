// lsm6.cpp - LSM6DS3TR-C / LSM6DSL driver over Mbed I2C (see lsm6.h).
#include <new>
#include "lsm6.h"
#include "imu_config.h"

using namespace std::chrono_literals;

// Created only after the IMU is powered; placement new, no heap.
alignas(mbed::I2C) static unsigned char s_i2c_mem[sizeof(mbed::I2C)];
static mbed::I2C *s_i2c = nullptr;
static uint8_t s_addr7 = LSM6_ADDR7_SA0_LOW;

void lsm6_bus_init(PinName sda, PinName scl)
{
    if (s_i2c == nullptr) {
        s_i2c = new (s_i2c_mem) mbed::I2C(sda, scl);
        s_i2c->frequency(400000);   // 400 kHz, as in Recitation 6
    }
}

uint8_t lsm6_addr7(void)
{
    return s_addr7;
}

bool lsm6_write_reg(uint8_t reg, uint8_t val)
{
    char buf[2] = {(char)reg, (char)val};
    return s_i2c->write(s_addr7 << 1, buf, 2) == 0;
}

bool lsm6_read_burst(uint8_t first_reg, uint8_t *dst, uint32_t len)
{
    char reg = (char)first_reg;
    // Register address, repeated start, then read len bytes (as in Recitation 6).
    if (s_i2c->write(s_addr7 << 1, &reg, 1, true) != 0) return false;
    return s_i2c->read(s_addr7 << 1, (char *)dst, (int)len) == 0;
}

bool lsm6_read_reg(uint8_t reg, uint8_t *val)
{
    return lsm6_read_burst(reg, val, 1);
}

bool lsm6_probe(uint8_t *who_am_i)
{
    const uint8_t candidates[2] = {LSM6_ADDR7_SA0_LOW, LSM6_ADDR7_SA0_HIGH};
    for (int i = 0; i < 2; i++) {
        s_addr7 = candidates[i];
        uint8_t id = 0;
        if (lsm6_read_reg(LSM6_WHO_AM_I, &id)) {
            *who_am_i = id;
            return id == LSM6_WHO_AM_I_VALUE;
        }
    }
    s_addr7 = LSM6_ADDR7_SA0_LOW;
    *who_am_i = 0;
    return false;
}

static bool write_and_verify(uint8_t reg, uint8_t val)
{
    uint8_t readback = 0;
    return lsm6_write_reg(reg, val) && lsm6_read_reg(reg, &readback) && readback == val;
}

bool lsm6_configure(uint32_t odr_hz)
{
    const uint8_t odr = lsm6_odr_code(odr_hz);
    if (odr == 0) return false;

    // 1. Power down and software reset (ST's sequence); needed for recovery, harmless at boot.
    if (!lsm6_write_reg(LSM6_CTRL1_XL, 0) || !lsm6_write_reg(LSM6_CTRL2_G, 0)) return false;
    if (!lsm6_write_reg(LSM6_CTRL3_C, LSM6_CTRL3_C_SW_RESET)) return false;
    bool reset_done = false;
    for (int i = 0; i < 20 && !reset_done; i++) {
        rtos::ThisThread::sleep_for(1ms);
        uint8_t c3 = LSM6_CTRL3_C_SW_RESET;
        reset_done = lsm6_read_reg(LSM6_CTRL3_C, &c3) && (c3 & LSM6_CTRL3_C_SW_RESET) == 0;
    }
    if (!reset_done) return false;

    // 2. Configure and read back. Data-ready is latched, not pulsed as in Recitation 6.
    return write_and_verify(LSM6_CTRL3_C, LSM6_CTRL3_C_BDU | LSM6_CTRL3_C_IF_INC)
        && write_and_verify(LSM6_CTRL1_XL, lsm6_ctrl1_xl(odr, imu::kFsXl))
        && write_and_verify(LSM6_CTRL2_G, lsm6_ctrl2_g(odr, imu::kFsG))
        && write_and_verify(LSM6_DRDY_PULSE_CFG_G, LSM6_DRDY_LATCHED)
        && write_and_verify(LSM6_INT1_CTRL, LSM6_INT1_DRDY_XL)
        // 3. Built-in functions (gyro high-pass, free-fall, wake-up, 6D, pedometer, tilt);
        //    their flags are polled every sample, so INT1 carries only accel data-ready.
        && write_and_verify(LSM6_CTRL7_G, lsm6_ctrl7_g_hpf_16mhz())
        && write_and_verify(LSM6_TAP_CFG, LSM6_TAP_CFG_INTERRUPTS_EN)
        && write_and_verify(LSM6_TAP_THS_6D, LSM6_SIXD_THS_60DEG << LSM6_SIXD_THS_SHIFT)
        && write_and_verify(LSM6_WAKE_UP_THS, imu::kWakeUpThsCode)                  // 3 g change
        && write_and_verify(LSM6_WAKE_UP_DUR, 0)
        && write_and_verify(LSM6_FREE_FALL, imu::kFreeFallCode)
        && write_and_verify(LSM6_CTRL10_C, LSM6_CTRL10_C_FUNC_EN | LSM6_CTRL10_C_TILT_EN |
                                               LSM6_CTRL10_C_PEDO_EN);
}
