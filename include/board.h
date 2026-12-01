// board.h - the only things that differ between the two boards.
//
//   board_xiao.cpp  : Seeed Studio XIAO nRF52840 Sense (the project's target)
//   board_disco.cpp : B-L475E-IOT01A course board (fallback for teammates without a XIAO)
//
// platformio.ini compiles exactly one of them (build_src_filter).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "mbed.h"

typedef struct {
    const char *name;      // written into recording headers
    PinName     imu_sda;   // I2C data line to the IMU
    PinName     imu_scl;   // I2C clock line to the IMU
    PinName     imu_int1;  // IMU INT1 (data-ready) pin
} BoardPins;

extern const BoardPins kBoard;

// Power the IMU and wait until it has booted. Call once, before any I2C traffic.
void board_imu_power_on(void);

// Switch the IMU's supply on or off without waiting. Only used by the bring-up fault
// test (SYNAPSENSE_TEST_POWER_CUT). A single register write, so it is safe to call
// from an ISR / Timeout callback. Does nothing on boards whose IMU is always powered.
void board_imu_power_set(bool on);

// Serial console. Use console.h rather than calling this directly: it adds the lock
// that keeps lines from different threads apart. Returns the number of bytes
// accepted; 0 means nobody is listening (the XIAO's USB port is not open).
void   board_console_init(void);
size_t board_console_write(const char *buf, size_t len);

// True if board_console_write() can tell that nobody is listening (XIAO USB). If
// false (course board UART), the recorder repeats its header periodically instead.
bool board_console_detects_connection(void);

// Hardware watchdog (Lecture 12): resets the board unless kicked within timeout_ms.
// board_watchdog_kick() kicks whenever a watchdog is running, even one started by a
// previous firmware: on the nRF52840 a soft reset does not stop the watchdog
// (Product Specification v1.1, 5.3.6.8 Reset behavior).
void board_watchdog_start(uint32_t timeout_ms);
void board_watchdog_kick(void);

// Reset the whole chip (all peripherals and pins), as if restarted.
void board_system_reset(void);

// Why the board last reset: "power-on", "watchdog", "software", "reset-pin",
// "lockup" or "other". The first call reads the hardware; later calls return the same.
const char *board_reset_cause(void);
