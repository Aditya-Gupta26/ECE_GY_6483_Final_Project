// board_xiao.cpp - XIAO nRF52840 Sense on the Mbed Arduino core (v2.9.2).
// Pins (checked against Seeed's variant files): IMU power P1_8, I2C SCL P0_27,
// I2C SDA P0_7, IMU INT1 P0_11.
#if !defined(TARGET_SEEED_XIAO_NRF52840_SENSE)
#error "board_xiao.cpp is only for the XIAO nRF52840 Sense - check build_src_filter in platformio.ini"
#endif

#include <Arduino.h>
#include <USB/PluggableUSBSerial.h>   // _SerialUSB: the USB CDC object behind Serial
#include "nrf.h"   // nRF52840 register definitions (NRF_P1, NRF_WDT, NRF_POWER)
#include "board.h"
#include "bounded_write.h"
#include "imu_config.h"
#include "battery.h"

using namespace std::chrono_literals;

const BoardPins kBoard = {"xiao-nrf52840-sense", P0_7, P0_27, P0_11};

void board_imu_power_on(void)
{
    // The IMU is powered from P1.08, driven as a high-drive output because the sensor's
    // supply current flows through it (as in Seeed's LSM6DS3 library). Direct register
    // writes (Recitation 4); OUTSET/OUTCLR work like the STM32's BSRR.
    const uint32_t pin = 8;
    NRF_P1->OUTCLR = (1u << pin);   // low first, so every boot is a clean power-up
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

// USB console writes that never hang. Serial.write() blocks until the computer has read
// every byte; here each 64-byte USB packet is queued without waiting and the write gives
// up after kConsoleStallMs without progress, returning a short count. Called only under
// the console lock (console.cpp).
static constexpr uint32_t kConsoleStallMs = 20;
static bool s_cut_line = false;   // a write stopped mid-line: start the next on a new line

static size_t usb_write_bounded(const uint8_t *buf, size_t len)
{
    return bounded_write(
        buf, len, kConsoleStallMs,
        [](const uint8_t *b, size_t n) -> size_t {
            uint32_t actual = 0;
            _SerialUSB.send_nb(const_cast<uint8_t *>(b), (uint32_t)n, &actual, true);
            return actual;
        },
        [] { rtos::ThisThread::sleep_for(1ms); },
        [] { return (uint32_t)rtos::Kernel::Clock::now().time_since_epoch().count(); });
}

size_t board_console_write(const char *buf, size_t len)
{
    // Nothing is sent (and nothing waits) when no computer has the port open.
    if (!_SerialUSB.connected()) return 0;
    if (s_cut_line) {
        if (usb_write_bounded((const uint8_t *)"\n", 1) != 1) return 0;
        s_cut_line = false;
    }
    const size_t sent = usb_write_bounded((const uint8_t *)buf, len);
    if (sent > 0 && sent < len) s_cut_line = true;
    return sent;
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
    // The core has no Mbed Watchdog for this target, so this uses the WDT registers.
    // Once started it runs until a pin, watchdog, brownout or power-on reset; a soft
    // reset does not stop it (nRF52840 PS v1.1, 5.3.6.8).
    if (!wdt_running()) {
        NRF_WDT->CONFIG = (WDT_CONFIG_SLEEP_Run << WDT_CONFIG_SLEEP_Pos)    // keep counting while the CPU sleeps
                        | (WDT_CONFIG_HALT_Pause << WDT_CONFIG_HALT_Pos);   // pause under a debugger
        // timeout [s] = (CRV + 1) / 32768   (Product Specification, WDT chapter)
        NRF_WDT->CRV = (uint32_t)(((uint64_t)timeout_ms * 32768u) / 1000u) - 1u;
        // Two channels: RR[0] for the acquisition thread, RR[1] for the main loop. The
        // counter reloads only when both have been written (6.36.1).
        NRF_WDT->RREN = (WDT_RREN_RR0_Enabled << WDT_RREN_RR0_Pos)
                      | (WDT_RREN_RR1_Enabled << WDT_RREN_RR1_Pos);
        NRF_WDT->TASKS_START = 1;
    }
    board_watchdog_kick_all();
}

// Reload register i, if the watchdog is running with it enabled (one left running by an
// older firmware may have only RR[0] enabled).
static void wdt_reload(uint32_t i)
{
    if (wdt_running() && (NRF_WDT->RREN & (1u << i))) NRF_WDT->RR[i] = WDT_RR_RR_Reload;
}

void board_watchdog_kick(void)      { wdt_reload(0); }
void board_watchdog_kick_loop(void) { wdt_reload(1); }

void board_watchdog_kick_all(void)
{
    // Start-up only, before the threads that own the channels run: reload every enabled
    // register (an older firmware may have enabled others).
    if (!wdt_running()) return;
    const uint32_t enabled = NRF_WDT->RREN;
    for (uint32_t i = 0; i < 8; i++) {
        if (enabled & (1u << i)) NRF_WDT->RR[i] = WDT_RR_RR_Reload;
    }
}

void board_system_reset(void)
{
    // Soft reset: with no update request (GPREGRET), the bootloader starts this firmware again.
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

// ---- LiPo battery (pins from Seeed's wiki and the core's variant files)
//   P0.14  enables the voltage divider. It must stay LOW: Seeed warns that HIGH lets P0.31
//          rise towards the battery voltage, above its 3.6 V limit, and can damage it.
//   P0.31  the divided battery voltage (conversion in battery.h).
//   P0.17  the charger's ~CHG: LOW while charging.
//   P0.13  charging current: not touched.
// ADC: internal reference, 2.4 V full scale (independent of the 3.3 V supply), and 40 us
// acquisition because the divider's ~340 kOhm source is too high for the default 10 us.
static mbed::DigitalOut *s_bat_enable = nullptr;
static mbed::DigitalIn *s_bat_chg = nullptr;
static mbed::AnalogIn *s_bat_adc = nullptr;

void board_battery_init(void)
{
    if (s_bat_adc != nullptr) return;
    s_bat_enable = new mbed::DigitalOut(P0_14, 0);   // LOW, never HIGH (see above)
    s_bat_chg = new mbed::DigitalIn(P0_17, PullUp);  // the charger's open-drain ~CHG
    s_bat_adc = new mbed::AnalogIn(P0_31);
    analogin_config_t cfg = {};                      // single-ended, no burst, no resistors
    cfg.gain = NRF_SAADC_GAIN1_4;
    cfg.reference = NRF_SAADC_REFERENCE_INTERNAL;
    cfg.acq_time = NRF_SAADC_ACQTIME_40US;
    cfg.mode = NRF_SAADC_MODE_SINGLE_ENDED;
    s_bat_adc->configure(cfg);
}

bool board_battery_read(uint32_t *mv, bool *charging)
{
    board_battery_init();
    uint32_t sum = 0;
    for (int i = 0; i < 8; i++) sum += static_cast<uint32_t>(s_bat_adc->read_u16() >> 4);   // 12 bits
    *mv = battery::millivolts_from_adc(sum / 8u);
    *charging = s_bat_chg->read() == 0;
    return true;
}
