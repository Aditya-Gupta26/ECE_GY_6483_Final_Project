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
#if SYNAPSENSE_TEST_STALL
#include "stall_monitor.h"
#include "ble_hci_peek.h"
#define STALL_MARK(where) stall_monitor_mark(where)
#else
#define STALL_MARK(where) ((void)0)
#endif
#if defined(SYNAPSENSE_DETECTION)
#include <cmath>
#include <cstdio>
#include <cstring>
#include "console.h"
#include "hil_motion.h"
#include "imu_format.h"
#include "motion_detector.h"
#if SYNAPSENSE_DETECTOR_LEVEL >= 2
// Level 2: the seizure-window model with the Level 1 score as a safety net (ROADMAP L2-4)
static synapsense::DetectorL2 s_detector;
#else
static synapsense::Detector s_detector;   // Level 1 (Part B as integrated on 2026-12-05)
#endif
static ImuSample s_window[imu::kWindowLen];

// The brief (section 4, step 6): on a suspected event, "timestamp it, save a short
// sensor-data window". The 4 s window that triggered the latest event is kept in RAM
// and written to the console as comment lines ("# ev,<csv>"), which the recording
// tools skip; with no computer listening, the writes return at once. Called AFTER the
// alert is raised: with a computer listening the 208 lines take ~90 ms (measured).
// detected_ms is the detection time on the IMU clock, the clock of the rows.
static ImuSample s_event_window[imu::kWindowLen];
static void save_event_window(const ImuSample *window, uint32_t count, unsigned score,
                              uint32_t detected_ms)
{
    std::memcpy(s_event_window, window, count * sizeof(ImuSample));
    if (!console_printf("event at t_ms=%lu score=%u: %lu samples follow (ev," IMU_CSV_COLUMNS ")",
                        (unsigned long)detected_ms, score, (unsigned long)count)) {
        return;
    }
    char line[64];
    for (uint32_t i = 0; i < count; i++) {
        const int length = imu_format_csv(line, sizeof line, &s_event_window[i]);
        if (length <= 1) break;
        if (!console_printf("ev,%.*s", length - 1, line)) break;   // without its newline
    }
}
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

#if SYNAPSENSE_TEST_POWER_CUT || SYNAPSENSE_TEST_HIL
// Test 8: cut the IMU's power at 20 s, restore it at 22 s (the self-test: 60 s / 62 s).
// Timeout callbacks run in interrupt context (Recitation 5); a single GPIO register
// write is fine there.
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

#if SYNAPSENSE_TEST_HIL
// Hardware self-test (env xiao_hil; see app_config.h and docs/INTEGRATION.md).
static uint32_t s_boot_entry_ms, s_boot_imu_ms, s_boot_ble_ms, s_boot_end_ms;
static uint32_t s_boot_resetreas, s_boot_wdt_crv;
static bool s_boot_wdt_running;
static uint32_t s_led_on_passes, s_led_passes, s_led_edges;
static bool s_led_was_on;

static void hil_sample_led(void)
{
    const bool on = ((NRF_P0->OUT >> 26) & 1u) == 0u;   // red LED on P0.26, active-low
    if (on != s_led_was_on) s_led_edges++;
    s_led_was_on = on;
    if (on) s_led_on_passes++;
    s_led_passes++;
}

// Replace the axis values of the samples stamped 20-35 s with a vigorous 3 Hz motion
// (1.5 g and 300 dps peaks, on top of gravity). The timestamps stay real, so the
// detector's freshness and gap checks still judge the real acquisition.
#if SYNAPSENSE_DETECTOR_LEVEL >= 2
// Level 2: 30 s of seizure-like jerking, lib/imu_core/src/hil_motion.h (host-tested).
static void hil_inject(ImuSample *w, uint32_t n) { hil_motion_inject(w, n); }
#else
static void hil_inject(ImuSample *w, uint32_t n)
{
    const float kTwoPi = 6.2831853f;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t t = w[i].t_ms;
        if (t < 20000u || t >= 35000u) continue;
        const float phase = kTwoPi * 3.0f * static_cast<float>(t % 1000u) / 1000.0f;
        w[i].acc[0]  = static_cast<int16_t>((1.0f + 1.5f * std::sin(phase)) / imu::kAccGPerLsb);
        w[i].acc[1]  = static_cast<int16_t>(0.8f * std::sin(phase + 1.0f) / imu::kAccGPerLsb);
        w[i].gyro[0] = static_cast<int16_t>(300.0f * std::sin(phase + 0.5f) / imu::kGyroDpsPerLsb);
        w[i].gyro[2] = static_cast<int16_t>(200.0f * std::sin(phase + 2.0f) / imu::kGyroDpsPerLsb);
    }
}
#endif

static void hil_report(void)
{
    static uint32_t reports = 0;
    console_printf("hil t=%lu led_on=%lu/%lu led_edges=%lu", (unsigned long)imu_now_ms(),
                   (unsigned long)s_led_on_passes, (unsigned long)s_led_passes,
                   (unsigned long)s_led_edges);
    s_led_on_passes = s_led_passes = s_led_edges = 0;
    if (reports++ % 10u == 0u) {
        console_printf("hil boot setup_entry_ms=%lu imu_start_done_ms=%lu ble_begin_done_ms=%lu "
                       "setup_done_ms=%lu resetreas=0x%lx wdt_running_at_entry=%d wdt_crv=%lu",
                       (unsigned long)s_boot_entry_ms, (unsigned long)s_boot_imu_ms,
                       (unsigned long)s_boot_ble_ms, (unsigned long)s_boot_end_ms,
                       (unsigned long)s_boot_resetreas, s_boot_wdt_running ? 1 : 0,
                       (unsigned long)s_boot_wdt_crv);
    }
}
#endif

void setup()
{
#if defined(SYNAPSENSE_C_SMOKE)
    board_watchdog_kick_all();
    board_console_init();
    Alerts::begin();
    console_printf("C smoke test: send 't' for TEST or 'e' for manual E, no IMU detection");
#else
#if SYNAPSENSE_TEST_HIL
    s_boot_entry_ms = millis();
    s_boot_resetreas = NRF_POWER->RESETREAS;    // reading doesn't clear it
    s_boot_wdt_running = (NRF_WDT->RUNSTATUS & WDT_RUNSTATUS_RUNSTATUS_Msk) != 0;
    s_boot_wdt_crv = NRF_WDT->CRV;
#endif
    const char *cause = board_reset_cause();   // read first, before anything can change it
    // A watchdog started by a previous firmware keeps running through a soft reset
    // (nRF52840 PS 5.3.6.8): keep it fed from the very start, and between the slow
    // start-up steps (IMU power-up and configuration, BLE start-up).
    board_watchdog_kick_all();
    board_console_init();
#if SYNAPSENSE_TEST_STALL
    stall_monitor_start();
#endif
    bool imu_ok = imu_start();
    board_watchdog_kick_all();
#if SYNAPSENSE_TEST_HIL
    s_boot_imu_ms = millis();
#endif
#if defined(SYNAPSENSE_BLE)
    Alerts::begin();
    board_watchdog_kick_all();
#endif
#if SYNAPSENSE_TEST_HIL
    s_boot_ble_ms = millis();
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
#if SYNAPSENSE_TEST_HIL
    s_cut.attach(&cut_power, 60s);
    s_restore.attach(&restore_power, 62s);
    s_boot_end_ms = millis();
#endif
#if SYNAPSENSE_TEST_STARVE
    s_starve.start(mbed::callback(starve_task));
#endif
#endif // !SYNAPSENSE_C_SMOKE
}

void loop()
{
    // The main loop's own watchdog channel (board.h): if this loop hangs (detector,
    // BLE), the board resets even though the acquisition thread is still running.
    board_watchdog_kick_loop();
    STALL_MARK(1);
#if SYNAPSENSE_TEST_STALL
    // 'W' from the computer: stop feeding the watchdog on purpose (a watchdog reset).
    // 'B': 300 test notifications back to back, to have packets in flight on purpose.
    if (Serial.available()) {
        const int cmd = Serial.read();
        if (cmd == 'W') {
            stall_monitor_deliberate();
            console_printf("stall: deliberate stall, watchdog reset in 2 s");
            for (;;) rtos::ThisThread::sleep_for(100ms);
        }
#if defined(SYNAPSENSE_BLE)
        if (cmd == 'B') {
            for (int i = 0; i < 300; i++) Alerts::sendTestEvent(1);
            console_printf("stall: burst done");
        }
        // 'F': mark every controller buffer as in flight (what a few disconnects at the
        // wrong moment leave behind); 'E': a suspected event, as if the detector fired.
        if (cmd == 'F') {
            ble_hci_set_in_flight(ble_hci_buffers());
            console_printf("stall: %u of %u BLE buffers marked in flight", ble_hci_in_flight(),
                           ble_hci_buffers());
        }
        if (cmd == 'E') Alerts::sendSuspectedEvent(99);
#endif
    }
    stall_monitor_print();
#endif
#if defined(SYNAPSENSE_BLE)
    Alerts::update();
#endif
    STALL_MARK(2);
#if defined(SYNAPSENSE_C_SMOKE)
    // A stand-alone smoke test of the new Mbed / ArduinoBLE adapter.
    // A/B processing is deliberately disabled in this build.
    board_watchdog_kick_all(); // no acquisition thread here; a previous firmware's watchdog may still run
    if (Serial.available()) {
        const char cmd = Serial.read();
        if (cmd == 't' || cmd == 'T') Alerts::sendTestEvent(82);
        if (cmd == 'e' || cmd == 'E') {
            console_printf("Manual E test ONLY; no IMU analysis performed");
            Alerts::sendSuspectedEvent(82);
        }
    }
#elif defined(SYNAPSENSE_DETECTION)
#if SYNAPSENSE_RECORDER && !SYNAPSENSE_TEST_STALL
    // "M<text>" + Enter in the serial monitor writes "# mark t_ms=... text=..." into the
    // recording, to label activities afterwards (docs/ROADMAP.md section 3.1). Reads at
    // most 64 characters per pass, never waits.
    static ImuLineReader s_serial_line{};
    for (int i = 0; i < 64 && Serial.available(); i++) {
        const char *cmd = nullptr;
        if (s_serial_line.push(static_cast<char>(Serial.read()), &cmd) && (cmd[0] == 'M' || cmd[0] == 'm')) {
            char mark[96];
            const int n = imu_format_mark(mark, sizeof(mark), imu_now_ms(), cmd + 1);
            if (n > 0) console_write(mark, static_cast<size_t>(n));
        }
    }
#endif
    // Run the classifier every 1 s, while polling BLE every 10 ms.
    static uint32_t lastDetectionMs = 0;
    const uint32_t now = imu_now_ms();
    if (static_cast<uint32_t>(now - lastDetectionMs) >= 1000u) {
        lastDetectionMs = now;
        STALL_MARK(10);
        const auto count = imu_get_latest(s_window, imu::kWindowLen);
        const auto status = imu_get_status();
#if SYNAPSENSE_TEST_HIL
        hil_inject(s_window, count);
        hil_report();
#endif
        // Read the clock again AFTER the copy: a sample stored between the read above
        // and the copy would otherwise look newer than "now", and the window would be
        // judged stale (a false Fault on the phone). B's xiao_detect does the same.
        const uint32_t windowNow = imu_now_ms();
        const auto result = s_detector.update(status.sensor_ok ? s_window : nullptr,
                                               count, windowNow);
        STALL_MARK(11);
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
        STALL_MARK(12);
        // The alert (LED, BLE) is out first; then the slower write-out of the window.
        if (result.newEvent) save_event_window(s_window, count, result.score, windowNow);
        STALL_MARK(13);
        // "t" is the IMU time the detector ran at, so a recording can be replayed with the
        // exact same windows (tools/replay/replay_detector --times-from-board).
        char line[96];
        const int length = std::snprintf(
            line, sizeof(line),
            "{\"newEvent\":%s,\"state\":\"%s\",\"score\":%u,\"valid\":%s,\"t\":%lu}\n",
            result.newEvent ? "true" : "false", synapsense::stateName(result.state),
            result.score, result.valid ? "true" : "false", static_cast<unsigned long>(windowNow));
        if (length > 0 && static_cast<size_t>(length) < sizeof(line)) {
            console_write(line, static_cast<size_t>(length));
        }
        STALL_MARK(14);
    }
#endif
#if SYNAPSENSE_TEST_HIL
    hil_sample_led();
#endif
    STALL_MARK(3);
#if defined(SYNAPSENSE_BLE)
    rtos::ThisThread::sleep_for(10ms);  // BLE serviced ~100x per second
#else
    rtos::ThisThread::sleep_for(1s);    // unchanged for original A/B configurations
#endif
}
