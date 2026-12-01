// main_disco.cpp - entry point on the B-L475E-IOT01A course board (plain Mbed OS 6).
#include "mbed.h"
#include "app_config.h"
#include "board.h"
#include "imu_acquisition.h"
#include "recorder.h"

#if SYNAPSENSE_TEST_POWER_CUT || SYNAPSENSE_TEST_STARVE
#error "The bring-up fault tests are only implemented for the XIAO"
#endif

int main()
{
    const char *cause = board_reset_cause();   // read first, before anything can change it
    board_watchdog_kick();
    board_console_init();
    bool imu_ok = imu_start();
#if SYNAPSENSE_WATCHDOG
    board_watchdog_start(SYNAPSENSE_WATCHDOG_TIMEOUT_MS);
#endif
#if SYNAPSENSE_RECORDER
    recorder_start(cause, imu_ok);
#else
    (void)cause;
    (void)imu_ok;
#endif
    while (true) {
        rtos::ThisThread::sleep_for(std::chrono::seconds(1));   // all work happens in threads
    }
}
