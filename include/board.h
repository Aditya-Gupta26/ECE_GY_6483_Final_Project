// board.h - the only things that differ between the boards: board_xiao.cpp (XIAO nRF52840
// Sense) or board_disco.cpp (ST B-L475E-IOT01A); platformio.ini compiles one.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "mbed.h"

typedef struct {
    const char *name;      // written into recording headers
    PinName     imu_sda;
    PinName     imu_scl;
    PinName     imu_int1;  // IMU INT1 (data-ready)
} BoardPins;

extern const BoardPins kBoard;

// Power the IMU and wait until it has booted. Call once, before any I2C traffic.
void board_imu_power_on(void);

// IMU supply on/off without waiting, for the power-cut tests. One register write: ISR-safe.
void board_imu_power_set(bool on);

// Serial console; use console.h instead. Returns bytes accepted, 0 if nobody is listening.
void   board_console_init(void);
size_t board_console_write(const char *buf, size_t len);

// True if writes can tell nobody is listening (XIAO USB); else the recorder repeats its header.
bool board_console_detects_connection(void);

// Watchdog (Lecture 12): resets unless every channel was kicked within timeout_ms. On the
// nRF52840 it survives a soft reset (PS v1.1, 5.3.6.8); the course board has one channel.
void board_watchdog_start(uint32_t timeout_ms);
void board_watchdog_kick(void);        // the acquisition thread's channel
void board_watchdog_kick_loop(void);   // the main loop's channel
void board_watchdog_kick_all(void);    // every channel: during start-up only

// Full chip reset (all peripherals and pins).
void board_system_reset(void);

// "power-on", "watchdog", "software", "reset-pin", "lockup" or "other"; read once, then cached.
const char *board_reset_cause(void);

// LiPo battery (XIAO only); init may be called again. read: mV (8 ADC readings averaged, ~0.5 ms).
void board_battery_init(void);
bool board_battery_read(uint32_t *mv, bool *charging);
