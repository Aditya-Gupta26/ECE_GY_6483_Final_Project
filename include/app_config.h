// app_config.h - build options. Each environment in platformio.ini sets these with
// -D flags; the defaults below apply if a flag is missing.
#pragma once

// 1 = stream every sample over the serial console (recorder thread).
#ifndef SYNAPSENSE_RECORDER
#define SYNAPSENSE_RECORDER 1
#endif

// Recorder output: 0 = CSV for B's recordings, 1 = Teleplot lines (Recitation 6) for live plots.
#ifndef SYNAPSENSE_RECORDER_FORMAT
#define SYNAPSENSE_RECORDER_FORMAT 0
#endif

// 1 = start the hardware watchdog (Lecture 12). The XIAO builds set it to 1: bring-up
// tests 9a/9b (2026-11-30) showed uploads still work with it running and that it resets
// a hung system. Default 0 for any build that doesn't set it (e.g. untested boards).
#ifndef SYNAPSENSE_WATCHDOG
#define SYNAPSENSE_WATCHDOG 0
#endif

// The acquisition thread kicks the watchdog at least every imu::kPollTimeoutMs
// (24 ms at 52 Hz); the longest pause is a sensor re-initialisation (~300 ms).
#define SYNAPSENSE_WATCHDOG_TIMEOUT_MS 2000

// ---- Bring-up fault tests (docs/BRINGUP_TEST_PLAN.md). Never 1 in normal builds. ----

// Test 8: switch the IMU's power off 20 s after start and back on at 22 s (XIAO only).
#ifndef SYNAPSENSE_TEST_POWER_CUT
#define SYNAPSENSE_TEST_POWER_CUT 0
#endif

// Test 9b: at 30 s, start a top-priority thread that never sleeps. It starves the
// acquisition thread, which stops kicking the watchdog, so the watchdog must reset
// the board (Recitation 7's "wrong priorities" lesson, on purpose).
#ifndef SYNAPSENSE_TEST_STARVE
#define SYNAPSENSE_TEST_STARVE 0
#endif

// Hardware self-test of the A+B+C firmware that needs no shaking (env xiao_hil,
// docs/INTEGRATION.md): reports how long setup() takes; from 20 s to 35 s of IMU time
// the detector gets a synthetic 3 Hz motion in place of the real axis values (real
// timestamps, so the window checks stay real); the IMU's power is cut at 60 s and
// restored at 62 s; the red LED's output is sampled and reported every second.
#ifndef SYNAPSENSE_TEST_HIL
#define SYNAPSENSE_TEST_HIL 0
#endif

// Freeze diagnostic (env xiao_stall, include/stall_monitor.h): if loop() stops for
// 600 ms, every thread's state and code address is recorded before the watchdog fires
// and printed after the reset; 'W' over serial stalls loop() on purpose.
#ifndef SYNAPSENSE_TEST_STALL
#define SYNAPSENSE_TEST_STALL 0
#endif

// Which detector loop() runs: 1 = Level 1 (Part B's intensity x rhythm score), 2 = Level 2
// (the seizure-window model with the Level 1 score as a safety net; docs/EVALUATION.md).
#ifndef SYNAPSENSE_DETECTOR_LEVEL
#define SYNAPSENSE_DETECTOR_LEVEL 2
#endif

// The two-stage alert (include/two_stage.h, docs/ROADMAP.md L2-8): the watch's LED asks the
// wearer first, and the phone is alerted only if nobody responds. On by default with the
// Level 2 detector and Bluetooth; -D SYNAPSENSE_TWO_STAGE=0 alerts the phone at once.
// The wearer's first-wear calibration (lib/imu_core/src/rest_calibration.h), started from the
// dashboard ("K,start") or the serial monitor ("K"), kept in flash (include/calibration_store.h).
#ifndef SYNAPSENSE_CALIBRATION
#if defined(SYNAPSENSE_DETECTION) && defined(SYNAPSENSE_BLE)
#define SYNAPSENSE_CALIBRATION 1
#else
#define SYNAPSENSE_CALIBRATION 0
#endif
#endif

#ifndef SYNAPSENSE_TWO_STAGE
#if defined(SYNAPSENSE_DETECTION) && defined(SYNAPSENSE_BLE) && SYNAPSENSE_DETECTOR_LEVEL >= 2
#define SYNAPSENSE_TWO_STAGE 1
#else
#define SYNAPSENSE_TWO_STAGE 0
#endif
#endif
