// main_xiao.cpp - entry point on the XIAO nRF52840 Sense ("mbed" Arduino core).
//
// The core runs setup() once, then calls loop() back-to-back forever at normal
// priority (checked in the core's main.cpp). All real work happens in threads, so
// loop() only sleeps; otherwise it would starve lower-priority threads.
//
// Note: printf() is deliberately NOT redirected to USB. Mbed prints fatal errors with
// interrupts disabled, which USB serial cannot do, and other threads' printf output
// would land inside the recorder's CSV lines. Use console_printf() (console.h).
#include <Arduino.h>
#include "mbed.h"
#include "app_config.h"
#include "board.h"
#include "imu_acquisition.h"
#include "recorder.h"
#if defined(SYNAPSENSE_BLE)
#include "Alerts.h"
#endif
#if defined(SYNAPSENSE_C_SMOKE)
#include "console.h"
#endif
#if defined(SYNAPSENSE_DETECTION)
#include <cstdio>
#include "console.h"
#include "motion_detector.h"
static synapsense::Detector s_detector;
static ImuSample s_window[imu::kWindowLen];
#endif

using namespace std::chrono_literals;

#if defined(SYNAPSENSE_DETECTION) && defined(SYNAPSENSE_BLE)
static Alerts::State mapDetectorState(synapsense::State value)
{
    switch (value) {
        case synapsense::State::Monitoring: return Alerts::State::Monitoring;
        case synapsense::State::Candidate: return Alerts::State::Candidate;
        case synapsense::State::Alert: return Alerts::State::Alert;
        case synapsense::State::Cooldown: return Alerts::State::Cooldown;
    }
    return Alerts::State::Fault;
}
#endif

#if SYNAPSENSE_TEST_POWER_CUT
// Test 8: cut the IMU's power at 20 s, restore it at 22 s. Timeout callbacks run in
// interrupt context (Recitation 5); a single GPIO register write is fine there.
static mbed::Timeout s_cut;
static mbed::Timeout s_restore;
static void cut_power(void)     { board_imu_power_set(false); }
static void restore_power(void) { board_imu_power_set(true); }
#endif

#if SYNAPSENSE_TEST_STARVE
// Test 9b: a thread above the acquisition thread's priority that never sleeps.
MBED_ALIGN(8) static unsigned char s_starve_stack[1024];
static rtos::Thread s_starve(osPriorityRealtime, sizeof(s_starve_stack), s_starve_stack, "starve");
static void starve_task(void)
{
    rtos::ThisThread::sleep_for(30s);
    volatile uint32_t spin = 0;   // volatile: the busy loop is not optimised away
    while (true) {
        spin = spin + 1u;
    }
}
#endif

void setup()
{
#if defined(SYNAPSENSE_C_SMOKE)
    board_watchdog_kick();
    board_console_init();
    Alerts::begin();
    console_printf("C smoke test: send 't' for TEST or 'e' for manual E, no IMU detection");
#else
    const char *cause = board_reset_cause();   // read first, before anything can change it
    // A watchdog started by a previous firmware keeps running through a soft reset
    // (nRF52840 PS 5.3.6.8): keep it fed from the very start.
    board_watchdog_kick();
    board_console_init();
    bool imu_ok = imu_start();
#if defined(SYNAPSENSE_BLE)
    Alerts::begin();
#endif
#if SYNAPSENSE_WATCHDOG
    board_watchdog_start(SYNAPSENSE_WATCHDOG_TIMEOUT_MS);
#endif
#if SYNAPSENSE_RECORDER
    recorder_start(cause, imu_ok);
#else
    (void)cause;
    (void)imu_ok;
#endif
#if SYNAPSENSE_TEST_POWER_CUT
    s_cut.attach(&cut_power, 20s);
    s_restore.attach(&restore_power, 22s);
#endif
#if SYNAPSENSE_TEST_STARVE
    s_starve.start(mbed::callback(starve_task));
#endif
#endif // !SYNAPSENSE_C_SMOKE
}

void loop()
{
#if defined(SYNAPSENSE_BLE)
    Alerts::update();
#endif
#if defined(SYNAPSENSE_C_SMOKE)
    // A stand-alone smoke test of the new Mbed / ArduinoBLE adapter.
    // A/B processing is deliberately disabled in this build.
    board_watchdog_kick(); // watchdog from previous firmware may still run
    if (Serial.available()) {
        const char cmd = Serial.read();
        if (cmd == 't' || cmd == 'T') Alerts::sendTestEvent(82);
        if (cmd == 'e' || cmd == 'E') {
            console_printf("Manual E test ONLY; no IMU analysis performed");
            Alerts::sendSuspectedEvent(82);
        }
    }
#elif defined(SYNAPSENSE_DETECTION)
    // Run the classifier every 1 s, while polling BLE every 10 ms.
    static uint32_t lastDetectionMs = 0;
    const uint32_t now = imu_now_ms();
    if (static_cast<uint32_t>(now - lastDetectionMs) >= 1000u) {
        lastDetectionMs = now;
        const auto count = imu_get_latest(s_window, imu::kWindowLen);
        const auto status = imu_get_status();
        // Read the clock again AFTER the copy: a sample stored between the read above
        // and the copy would otherwise look newer than "now", and the window would be
        // judged stale (a false Fault on the phone). B's xiao_detect does the same.
        const uint32_t windowNow = imu_now_ms();
        const auto result = s_detector.update(status.sensor_ok ? s_window : nullptr,
                                               count, windowNow);
#if defined(SYNAPSENSE_BLE)
        if (!status.sensor_ok) {
            Alerts::setState(Alerts::State::Fault);
        } else if (result.valid) {
            if (result.newEvent) {
                // The detector guarantees newEvent only on Alert transition.
                const uint8_t score = static_cast<uint8_t>(result.score > 100 ? 100 : result.score);
                Alerts::sendSuspectedEvent(score);
            } else {
                Alerts::setState(mapDetectorState(result.state));
            }
        } else if (count >= imu::kWindowLen) {
            // Full but invalid window: quality fault. Initial <4s warm-up not fault.
            Alerts::setState(Alerts::State::Fault);
        }
#endif
        char line[96];
        const int length = std::snprintf(
            line, sizeof(line), "{\"newEvent\":%s,\"state\":\"%s\",\"score\":%u,\"valid\":%s}\n",
            result.newEvent ? "true" : "false", synapsense::stateName(result.state),
            result.score, result.valid ? "true" : "false");
        if (length > 0 && static_cast<size_t>(length) < sizeof(line)) {
            console_write(line, static_cast<size_t>(length));
        }
    }
#endif
#if defined(SYNAPSENSE_BLE)
    rtos::ThisThread::sleep_for(10ms);  // BLE serviced ~100x per second
#else
    rtos::ThisThread::sleep_for(1s);    // unchanged for original A/B configurations
#endif
}
