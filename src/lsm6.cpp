// lsm6.cpp - see lsm6.h
#include <new>
#include "lsm6.h"
#include "imu_config.h"

using namespace std::chrono_literals;

// The I2C object is created only after the IMU is powered, so it lives in static
// memory and is constructed with placement new (no heap, no static-init ordering).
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
    // Register address first, keeping the bus (repeated start), then read len bytes.
    // Same call pattern as Recitation 6 and as Arduino's Wire on this core.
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
        if (lsm6_read_reg(LSM6_WHO_AM_I, &id)) {   // this address answered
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

    // 1. Power both sensors down, then software reset and wait for the reset bit to
    //    clear (ST's example sequence). Harmless at boot, needed when recovering.
    if (!lsm6_write_reg(LSM6_CTRL1_XL, 0) || !lsm6_write_reg(LSM6_CTRL2_G, 0)) return false;
    if (!lsm6_write_reg(LSM6_CTRL3_C, LSM6_CTRL3_C_SW_RESET)) return false;
    bool reset_done = false;
    for (int i = 0; i < 20 && !reset_done; i++) {
        rtos::ThisThread::sleep_for(1ms);
        uint8_t c3 = LSM6_CTRL3_C_SW_RESET;
        reset_done = lsm6_read_reg(LSM6_CTRL3_C, &c3) && (c3 & LSM6_CTRL3_C_SW_RESET) == 0;
    }
    if (!reset_done) return false;

    // 2. Configure, checking each register by reading it back.
    //    Data-ready is LATCHED (stays high until the data is read), not Recitation 6's
    //    short pulse: on the nRF52, Mbed's InterruptIn can miss a pulse that is already
    //    over when its interrupt code runs (see imu_acquisition.cpp).
    //    Only the accel data-ready drives INT1: one source, one interrupt per sample.
    return write_and_verify(LSM6_CTRL3_C, LSM6_CTRL3_C_BDU | LSM6_CTRL3_C_IF_INC)    // 0x44
        && write_and_verify(LSM6_CTRL1_XL, lsm6_ctrl1_xl(odr, imu::kFsXl))          // 0x34 at 52 Hz
        && write_and_verify(LSM6_CTRL2_G, lsm6_ctrl2_g(odr, imu::kFsG))             // 0x3C at 52 Hz
        && write_and_verify(LSM6_DRDY_PULSE_CFG_G, LSM6_DRDY_LATCHED)               // 0x00
        && write_and_verify(LSM6_INT1_CTRL, LSM6_INT1_DRDY_XL)                      // 0x01
        // 3. The chip's built-in functions (docs/SENSOR_NATIVE.md), so we don't code them:
        //    the gyro's own high-pass filter removes its zero-rate offset (16 mHz);
        //    free-fall, wake-up (impacts), 6D orientation, the pedometer and tilt.
        //    Their flags are polled with every sample, so INT1 stays data-ready. Not
        //    latched: ST's latch (TAP_CFG LIR) only works for events routed to a pin.
        && write_and_verify(LSM6_CTRL7_G, lsm6_ctrl7_g_hpf_16mhz())                 // 0x40
        && write_and_verify(LSM6_TAP_CFG, LSM6_TAP_CFG_INTERRUPTS_EN)               // 0x80
        && write_and_verify(LSM6_TAP_THS_6D, LSM6_SIXD_THS_60DEG << LSM6_SIXD_THS_SHIFT)  // 0x40
        && write_and_verify(LSM6_WAKE_UP_THS, imu::kWakeUpThsCode)                  // 6: a 3 g change
        && write_and_verify(LSM6_WAKE_UP_DUR, 0)
        && write_and_verify(LSM6_FREE_FALL, imu::kFreeFallCode)                     // 0x33
        && write_and_verify(LSM6_CTRL10_C, LSM6_CTRL10_C_FUNC_EN | LSM6_CTRL10_C_TILT_EN |
                                               LSM6_CTRL10_C_PEDO_EN);              // 0x1C
}
