// app_config.h - build options, set per environment with -D flags in platformio.ini.
#pragma once

// 1 = stream every sample over the serial console.
#ifndef SYNAPSENSE_RECORDER
#define SYNAPSENSE_RECORDER 1
#endif

// Recorder output: 0 = CSV, 1 = Teleplot (Recitation 6).
#ifndef SYNAPSENSE_RECORDER_FORMAT
#define SYNAPSENSE_RECORDER_FORMAT 0
#endif

// 1 = start the hardware watchdog (Lecture 12); the XIAO builds set it.
#ifndef SYNAPSENSE_WATCHDOG
#define SYNAPSENSE_WATCHDOG 0
#endif

// Kicked at least every imu::kPollTimeoutMs; the longest pause is an IMU re-init (~300 ms).
#define SYNAPSENSE_WATCHDOG_TIMEOUT_MS 2000

// ---- Fault tests (see platformio.ini). Never 1 in normal builds. ----

// Switch the IMU's power off 20 s after start and back on at 22 s (XIAO only).
#ifndef SYNAPSENSE_TEST_POWER_CUT
#define SYNAPSENSE_TEST_POWER_CUT 0
#endif

// At 30 s, start a busy top-priority thread so the watchdog must reset the board (Recitation 7).
#ifndef SYNAPSENSE_TEST_STARVE
#define SYNAPSENSE_TEST_STARVE 0
#endif

// Hardware self-test (env xiao_hil): synthetic seizure motion from 20 s, IMU power cut at 60-62 s.
#ifndef SYNAPSENSE_TEST_HIL
#define SYNAPSENSE_TEST_HIL 0
#endif

// Freeze diagnostic (env xiao_stall, include/stall_monitor.h).
#ifndef SYNAPSENSE_TEST_STALL
#define SYNAPSENSE_TEST_STALL 0
#endif

// Detector: 1 = Level 1 score, 2 = seizure-window model with Level 1 as a safety net.
#ifndef SYNAPSENSE_DETECTOR_LEVEL
#define SYNAPSENSE_DETECTOR_LEVEL 2
#endif

// First-wear calibration (rest_calibration.h), stored in flash (calibration_store.h).
#ifndef SYNAPSENSE_CALIBRATION
#if defined(SYNAPSENSE_DETECTION) && defined(SYNAPSENSE_BLE)
#define SYNAPSENSE_CALIBRATION 1
#else
#define SYNAPSENSE_CALIBRATION 0
#endif
#endif

// Two-stage alert (two_stage.h); 0 alerts the phone at once.
#ifndef SYNAPSENSE_TWO_STAGE
#if defined(SYNAPSENSE_DETECTION) && defined(SYNAPSENSE_BLE) && SYNAPSENSE_DETECTOR_LEVEL >= 2
#define SYNAPSENSE_TWO_STAGE 1
#else
#define SYNAPSENSE_TWO_STAGE 0
#endif
#endif
