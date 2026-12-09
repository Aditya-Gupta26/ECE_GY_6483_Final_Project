// lsm6.h - LSM6DS3TR-C / LSM6DSL driver over Mbed I2C, written the Recitation 6 way.
// Blocking I2C: call from a thread, never from an ISR (Lecture 9 / Recitation 6).
#pragma once
#include <stdint.h>
#include "mbed.h"
#include "lsm6_regs.h"

// Create the 400 kHz I2C bus. Call after the IMU is powered: never drive the pins unpowered.
void lsm6_bus_init(PinName sda, PinName scl);

// Tries 0x6A, then 0x6B; true if WHO_AM_I reads 0x6A. *who_am_i is 0 if neither answered.
bool lsm6_probe(uint8_t *who_am_i);

uint8_t lsm6_addr7(void);

// True if the sensor acknowledged.
bool lsm6_write_reg(uint8_t reg, uint8_t val);
bool lsm6_read_reg(uint8_t reg, uint8_t *val);

// One I2C transaction; relies on address auto-increment (CTRL3_C.IF_INC).
bool lsm6_read_burst(uint8_t first_reg, uint8_t *dst, uint32_t len);

// Reset, then BDU, auto-increment, odr_hz at +/-16 g and +/-2000 dps, latched data-ready on
// INT1. Every write is read back; true if all of it worked.
bool lsm6_configure(uint32_t odr_hz);
