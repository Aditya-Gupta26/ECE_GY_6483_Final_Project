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
