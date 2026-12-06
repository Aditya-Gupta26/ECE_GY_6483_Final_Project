// board_disco.cpp - B-L475E-IOT01A course board (plain Mbed OS 6).
//
// Pins from Recitation 6: I2C2 SDA = PB_11, SCL = PB_10; LSM6DSL INT1 = PD_11.
// The IMU on this board is always powered.
#if !defined(TARGET_DISCO_L475VG_IOT01A)
#error "board_disco.cpp is only for the B-L475E-IOT01A - check build_src_filter in platformio.ini"
#endif

#include "mbed.h"
#include "board.h"
#include "imu_config.h"

const BoardPins kBoard = {"disco-l475vg-iot01a", PB_11, PB_10, PD_11};

void board_imu_power_on(void)
{
    rtos::ThisThread::sleep_for(std::chrono::milliseconds(imu::kPowerUpMs));   // boot time only
}

void board_imu_power_set(bool on)
{
    (void)on;   // the IMU on this board is always powered
}

// ST-LINK virtual COM port. Mbed's own printf / error output goes here too (Recitation 6).
static mbed::BufferedSerial s_console(USBTX, USBRX, 115200);

mbed::FileHandle *mbed::mbed_override_console(int)
{
    return &s_console;
}

void board_console_init(void)
{
}

size_t board_console_write(const char *buf, size_t len)
{
    ssize_t n = s_console.write(buf, len);   // blocking: waits for room in the buffer
    return n > 0 ? (size_t)n : 0;
}

bool board_console_detects_connection(void)
{
    return false;   // the ST-LINK serial port has no "terminal open" signal
}

void board_system_reset(void)
{
    NVIC_SystemReset();
}

static bool s_watchdog_started = false;

void board_watchdog_start(uint32_t timeout_ms)
{
    s_watchdog_started = mbed::Watchdog::get_instance().start(timeout_ms);
}

void board_watchdog_kick(void)
{
    if (s_watchdog_started) mbed::Watchdog::get_instance().kick();
}

// One-channel watchdog (IWDG); main_disco.cpp's loop only sleeps.
void board_watchdog_kick_loop(void) {}
void board_watchdog_kick_all(void) { board_watchdog_kick(); }

const char *board_reset_cause(void)
{
    static const char *cause = nullptr;
    if (cause != nullptr) return cause;
    switch (mbed::ResetReason::get()) {
        case RESET_REASON_POWER_ON:  cause = "power-on";  break;
        // The STM32L4 has no separate power-on flag: a power-on sets the brown-out
        // flag (BORRSTF), which Mbed reports as BROWN_OUT (targets/TARGET_STM/reset_reason.c).
        case RESET_REASON_BROWN_OUT: cause = "power-on";  break;
        case RESET_REASON_WATCHDOG:  cause = "watchdog";  break;
        case RESET_REASON_SOFTWARE:  cause = "software";  break;
        case RESET_REASON_PIN_RESET: cause = "reset-pin"; break;
        case RESET_REASON_LOCKUP:    cause = "lockup";    break;
        default:                     cause = "other";     break;
    }
    return cause;
}
