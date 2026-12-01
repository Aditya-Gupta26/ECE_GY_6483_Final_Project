// lsm6.h - LSM6DS3TR-C / LSM6DSL driver over Mbed I2C.
//
// Written the Recitation 6 way (write_reg / read_reg), plus a burst read and the
// start-up sequence from ST's own example. Blocking I2C: call from a thread, never
// from an ISR (Lecture 9 / Recitation 6). Only the acquisition code uses it.
#pragma once
#include <stdint.h>
#include "mbed.h"
#include "lsm6_regs.h"

// Create the I2C bus at 400 kHz. Call once, after the IMU has been powered
// (the I2C pins must not be driven while the sensor is unpowered).
void lsm6_bus_init(PinName sda, PinName scl);

// Find the sensor: tries 0x6A, then 0x6B. *who_am_i gets the value read (0 if
// neither address answered). True only if the answer is 0x6A (an LSM6DS3TR-C or LSM6DSL).
bool lsm6_probe(uint8_t *who_am_i);

// 7-bit address in use (valid after a successful probe).
uint8_t lsm6_addr7(void);

// One register write / read. True on success (the sensor acknowledged).
bool lsm6_write_reg(uint8_t reg, uint8_t val);
bool lsm6_read_reg(uint8_t reg, uint8_t *val);

// Read `len` consecutive registers starting at first_reg in one I2C transaction
// (relies on address auto-increment, CTRL3_C.IF_INC).
bool lsm6_read_burst(uint8_t first_reg, uint8_t *dst, uint32_t len);

// Software reset, then: BDU + auto-increment, the given output data rate at
// +/-16 g and +/-2000 dps, latched data-ready (stays high until the data is read),
// accel data-ready routed to INT1.
// Every register written is read back and compared. True if all of it worked.
bool lsm6_configure(uint32_t odr_hz);
