// board_xiao.cpp - Seeed Studio XIAO nRF52840 Sense, "mbed" Arduino core (v2.9.2).
//
// Pins checked against Seeed's variant files (pins_arduino.h, variant.cpp) and the
// Mbed target's PinNames.h for SEEED_XIAO_NRF52840_SENSE:
//   IMU power  P1_8   PIN_LSM6DS3TR_C_POWER (Arduino pin 15)
//   I2C SCL    P0_27  PIN_WIRE_SCL1 (16), Mbed I2C_SCL1
//   I2C SDA    P0_7   PIN_WIRE_SDA1 (17), Mbed I2C_SDA1
//   IMU INT1   P0_11  PIN_LSM6DS3TR_C_INT1 (18)
#if !defined(TARGET_SEEED_XIAO_NRF52840_SENSE)
#error "board_xiao.cpp is only for the XIAO nRF52840 Sense - check build_src_filter in platformio.ini"
#endif

#include <Arduino.h>
#include "nrf.h"   // nRF52840 register definitions (NRF_P1, NRF_WDT, NRF_POWER)
#include "board.h"
#include "imu_config.h"

using namespace std::chrono_literals;

const BoardPins kBoard = {"xiao-nrf52840-sense", P0_7, P0_27, P0_11};

void board_imu_power_on(void)
{
    // The IMU is powered from GPIO P1.08. Seeed's own LSM6DS3 library configures this
    // pin as a high-drive output (the sensor's supply current flows through it), sets
    // it high, waits, and only then starts I2C. Same here, with direct register writes
    // (memory-mapped I/O, Recitation 4). OUTSET/OUTCLR work like the STM32's BSRR.
    const uint32_t pin = 8;
    NRF_P1->OUTCLR = (1u << pin);   // output latch low first: every boot is a clean power-up
    NRF_P1->PIN_CNF[pin] = (GPIO_PIN_CNF_DIR_Output << GPIO_PIN_CNF_DIR_Pos)
                         | (GPIO_PIN_CNF_INPUT_Disconnect << GPIO_PIN_CNF_INPUT_Pos)
                         | (GPIO_PIN_CNF_PULL_Disabled << GPIO_PIN_CNF_PULL_Pos)
                         | (GPIO_PIN_CNF_DRIVE_H0H1 << GPIO_PIN_CNF_DRIVE_Pos)
                         | (GPIO_PIN_CNF_SENSE_Disabled << GPIO_PIN_CNF_SENSE_Pos);
    rtos::ThisThread::sleep_for(10ms);                                // hold the sensor off
    NRF_P1->OUTSET = (1u << pin);                                     // power on
    rtos::ThisThread::sleep_for(std::chrono::milliseconds(imu::kPowerUpMs));   // boot time
}

void board_imu_power_set(bool on)
{
    if (on) NRF_P1->OUTSET = (1u << 8);   // one register write each: ISR-safe
    else    NRF_P1->OUTCLR = (1u << 8);
}

void board_console_init(void)
{
    Serial.begin(115200);   // USB CDC serial; the baud rate is ignored over USB
}

size_t board_console_write(const char *buf, size_t len)
{
    // Returns 0 without blocking when no computer has the port open
    // (checked in the core's PluggableUSBSerial.h).
    return Serial.write((const uint8_t *)buf, len);
}

bool board_console_detects_connection(void)
{
    return true;
}

static bool wdt_running(void)
{
    return (NRF_WDT->RUNSTATUS & WDT_RUNSTATUS_RUNSTATUS_Msk) != 0;
}

void board_watchdog_start(uint32_t timeout_ms)
{
    // Mbed's Watchdog class is not built for this target (no DEVICE_WATCHDOG in the
    // core), so this drives the nRF52840 WDT registers directly. Once started it cannot
    // be stopped or reconfigured until a reset that resets the WDT (pin, watchdog,
    // brownout, power-on; NOT a soft reset: Product Specification v1.1, 5.3.6.8).
    if (!wdt_running()) {
        NRF_WDT->CONFIG = (WDT_CONFIG_SLEEP_Run << WDT_CONFIG_SLEEP_Pos)    // keep counting while the CPU sleeps
                        | (WDT_CONFIG_HALT_Pause << WDT_CONFIG_HALT_Pos);   // pause under a debugger
        // timeout [s] = (CRV + 1) / 32768   (Product Specification, WDT chapter)
        NRF_WDT->CRV = (uint32_t)(((uint64_t)timeout_ms * 32768u) / 1000u) - 1u;
        // Two reload registers, one per channel: RR[0] the acquisition thread, RR[1]
        // the main loop. The counter reloads only when both have been written (6.36.1).
        NRF_WDT->RREN = (WDT_RREN_RR0_Enabled << WDT_RREN_RR0_Pos)
                      | (WDT_RREN_RR1_Enabled << WDT_RREN_RR1_Pos);
        NRF_WDT->TASKS_START = 1;
    }
    board_watchdog_kick_all();
}

// Write the reload value to register i if a watchdog is running with it enabled
// (a watchdog left running by an older firmware may have only RR[0] enabled).
static void wdt_reload(uint32_t i)
{
    if (wdt_running() && (NRF_WDT->RREN & (1u << i))) NRF_WDT->RR[i] = WDT_RR_RR_Reload;
}

void board_watchdog_kick(void)      { wdt_reload(0); }
void board_watchdog_kick_loop(void) { wdt_reload(1); }

void board_watchdog_kick_all(void)
{
    // Every enabled reload register: start-up only, before the threads that own the
    // channels are running (a previous firmware may have enabled other registers).
    if (!wdt_running()) return;
    const uint32_t enabled = NRF_WDT->RREN;
    for (uint32_t i = 0; i < 8; i++) {
        if (enabled & (1u << i)) NRF_WDT->RR[i] = WDT_RR_RR_Reload;
    }
}

void board_system_reset(void)
{
    // A soft reset: the bootloader sees no update request (GPREGRET is only set by
    // the core's 1200-baud upload trigger) and starts this firmware again.
    NVIC_SystemReset();
}

const char *board_reset_cause(void)
{
    static const char *cause = nullptr;
    if (cause != nullptr) return cause;
    uint32_t r = NRF_POWER->RESETREAS;
    NRF_POWER->RESETREAS = r;   // these bits are cleared by writing 1s
    if (r & POWER_RESETREAS_DOG_Msk)           cause = "watchdog";
    else if (r & POWER_RESETREAS_LOCKUP_Msk)   cause = "lockup";
    else if (r & POWER_RESETREAS_SREQ_Msk)     cause = "software";
    else if (r & POWER_RESETREAS_RESETPIN_Msk) cause = "reset-pin";
    else if (r == 0)                           cause = "power-on";
    else                                       cause = "other";
    return cause;
}
