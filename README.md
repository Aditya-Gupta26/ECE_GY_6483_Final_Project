# SynapSense

Wrist-worn seizure detection on the Seeed Studio XIAO nRF52840 Sense
(ECE-GY 6483 Embedded Challenge, Fall 2026). Educational prototype, not a medical device.

This repository is the team's shared PlatformIO project. **Task A: IMU data
acquisition** provides the interface in [docs/INTERFACE.md](docs/INTERFACE.md).
The **Task B detection draft** and its outputs for Task C are documented in
[docs/PART_B.md](docs/PART_B.md). **Task C** (LED + BLE alerts, phone dashboard) and how
the three parts run together are in [docs/INTEGRATION.md](docs/INTEGRATION.md).

## What Task A does

```
IMU (52 Hz, ±16 g, ±2000 dps, block data update)
   │ INT1 data-ready (latched: stays high until the data is read)
   ▼
ISR: count the pulse, release a semaphore          ← no I2C, no locks, no printf
   ▼
Acquisition thread (highest priority)
   wakes on the semaphore, or after ~1.2 sample periods at most (fallback check;
   every ~0.4 periods if interrupts seem to have stopped, so no sample is lost)
   check STATUS_REG → 12-byte burst read → timestamp → gap / clipping / frozen checks
   push into the ring buffer (under a mutex) → kick the watchdog
   faults → re-initialise with back-off → one chip reset if that keeps failing
   ▼
Ring buffer: last 10 s (520 samples, 8.3 KB)  →  B copies the latest 4 s every 1 s
Health counters (ImuStatus)                   →  C reports faults separately from alerts
Recorder thread (low priority)                →  CSV over USB for B's recordings
```


## What Task B does

Task B reads the latest 4 seconds of six-axis IMU data from Task A's ring
buffer once per second. It looks for sustained, rhythmic wrist motion
associated with a suspected event and provides the outputs Task C needs
for the webpage and alerts.

```text
Task A ring buffer (52 Hz)
    ↓ copy the latest 208 samples once per second
Window quality check: enough samples, no gaps or clipping, fresh data
    ↓
Measure acceleration and rotation intensity
Estimate how regularly the motion repeats using autocorrelation
    ↓
Update motion match score (0–100) and detection state
    ↓
Monitoring → Candidate → Alert → Cooldown
    ↓
Report newEvent, state, score, and valid to Task C
```

| Design choice | Why |
|---|---|
| Four-second window, updated every second | Captures several cycles of repetitive motion while keeping the status display responsive. |
| Combine motion intensity and periodicity | A single strong movement can raise intensity, while sustained repetitive motion also produces a strong periodicity score. |
| Require a match to persist before alerting | Brief repetitive activity can raise the score without triggering an event. |
| Emit `newEvent` only when entering `Alert` | Task C gets one trigger per confirmed event, even while the state remains `Alert`. |
| Wait for the score to fall during cooldown | Allows the detector to rearm after the motion subsides and avoids repeated alerts during one sustained episode. |
| Report `valid` separately | Task C can display warm-up or a data-quality issue when the detector has no usable window. |

| Design choice | Why | Course material |
|---|---|---|
| Data-ready interrupt, not polling or a Ticker | One clock (the sensor's) sets the timing: every sample read exactly once | Recitations 5–6, Lecture 9 |
| Latched data-ready + fallback check | On the nRF52, Mbed's InterruptIn can miss Recitation 6's short pulse (its handler runs only if the pin is still high, see `nrfx_gpiote.c`); a latched line can't be missed, and the fallback covers a missed edge | Recitation 6, Lecture 9 |
| ISR only releases a semaphore | I2C blocks and takes a lock, which is not allowed in an ISR | Lecture 9, Recitations 6–7, Lecture 11 |
| Binary semaphore (max 1) | Extra pulses can't cause duplicate reads | Lecture 11 |
| High-priority acquisition thread | Shortest period gets the highest priority (rate-monotonic) | Lecture 10, Recitation 7 |
| 12-byte burst read with BDU + auto-increment | One I2C transaction, all axes from the same sample | Lecture 8, Recitation 6 |
| 52 Hz | Nyquist limit 26 Hz, ~10 readings per swing of a 5 Hz jerk, half the cost of 104 Hz | Lecture 7 |
| ±16 g, ±2000 dps | Violent shaking must not clip; resolution is still far finer than needed | Recitation 6 |
| Ring buffer + mutex, static memory | Fixed memory, no malloc; consistent copies for readers | Recitation 2, Lecture 11 |
| Timestamps from LowPowerTimer | Gap detection and measured sample rate | Recitation 5 |
| Stall / I2C / frozen detection, recovery with back-off, one chip reset as a last resort, watchdog | Faults are detected, reported and recovered from | Lecture 12 |
| One locked console writer | Debug lines from other threads can't land inside the CSV | Lecture 11 |

## Status

Done and checked **without hardware**:

- Every register address, bit and value cross-checked against ST's official drivers for
  both the LSM6DS3TR-C (XIAO) and LSM6DSL (course board). Recitation 6's register tables
  are enforced at compile time.
- XIAO pins (P1.08 power, P0.07/P0.27 I2C, P0.11 INT1) and the IMU power-up sequence
  checked against Seeed's board files and Seeed's own LSM6DS3 library.
- All environments build with no warnings in project files.
- Host unit tests for the hardware-independent code (register values, decoding, ring
  buffer, gap counting, rate, frozen detector, text output) pass with strict warnings
  and the address/undefined-behaviour sanitizers. The tests were checked to catch
  deliberately introduced bugs.
- Recording tools tested, including detection of injected faults.
- An independent code review and an independent test suite (`tests_independent/`,
  written without seeing the tests above, using fake Mbed objects and a simulated
  sensor) found bugs in the recovery logic and elsewhere; all were fixed and re-tested.
- The nRF52840 watchdog behaviour (not stopped by a soft reset, stopped by the reset
  button) checked in Nordic's Product Specification v1.1, section 5.3.6.8.

Verified **on the XIAO** (2026-11-30, details in
[docs/BRINGUP_TEST_PLAN.md](docs/BRINGUP_TEST_PLAN.md)): the IMU answers at 0x6A after
the P1.08 power-up; 52.64 Hz measured (the sensor's clock is ~1.2% fast); every interrupt
gives exactly one sample (56,995 of 56,995 over 18 min, no interrupt missed); 10 minutes
with zero missed samples; axis directions mapped; no clipping under hard shaking (peaks
5.4 g / 759 dps, motion at 4.7 Hz); recovery from a cut to the IMU's power with the
outage counted exactly; the watchdog resets a hung system and doesn't interfere with
uploads, so it is now on in the XIAO builds; live Teleplot plots work. Not yet done:
real recordings for B.

### Task B status

- Both PlatformIO environments, `xiao` and `xiao_detect`, build successfully.
- The C++ detector passed all five synthetic CSV replay tests. The target
  motion triggered once. Rest, walking, brushing, and clapping triggered
  zero times.
- The brushing sample briefly reaches a score of 70 (73 before the revision
  below), the candidate threshold, but not for long enough to trigger.
- `xiao_detect` reports one JSON status line per update over USB serial.
  See [the Task B interface](docs/PART_B.md) for the output fields.
- The score measures how closely the motion matches the current rules. The
  thresholds still need evaluation with recorded wrist data.
- Revised on the `Integrations` branch (2026-12-05) after an independent
  characterisation: real rhythm peaks only, sustained motion (3 s), one alert per
  episode, clipping no longer a fault. See
  [PART_B.md](docs/PART_B.md#revision-on-the-integrations-branch-2026-12-05).

### Integration status (branch `Integrations`)

- A + B + C combined in `xiao_integrated` (and `xiao_integrated_rec`, which also
  records); all builds compile with no warnings in project files.
- Independent tests for B, C and the glue (`tests_independent/`); what they found and
  what was fixed or changed is listed in
  [docs/INTEGRATION.md](docs/INTEGRATION.md#open-issues-from-the-independent-tests-2026-12-05).
- Strengthened: two-channel watchdog (acquisition thread and main loop), BLE value
  always current, events kept while no phone is subscribed, BLE start-up retried, the
  event's 4 s window saved, uploads retried automatically with the watchdog on.
- Verified on the XIAO (2026-12-05): 20 min at rest with BLE advertising, 0 missed
  samples, no false alarm; the `xiao_hil` self-test (synthetic motion through the real
  detector, LED, IMU power cut). Pending: BLE to a phone / the dashboard, real shaking.

## Layout

```
platformio.ini            build environments (see below)
include/                  interfaces: imu_acquisition.h (for B and C), board.h, lsm6.h, ...
src/                      firmware: acquisition, IMU driver, recorder, per-board files, main
lib/imu_core/src/         hardware-independent code (also compiled into the host tests)
host_tests/               unit tests that run on a laptop: sh host_tests/run_tests.sh
tools/                    recording checker, synthetic data generator, their tests
data/synthetic/           synthetic recordings for B (illustrative, not clinical)
docs/                     interface, bring-up test plan, recording protocol, PDF text,
                          Part B, integration (A + B + C)
web/                      phone dashboard (Web Bluetooth), Task C
tools/                    also: upload retry (dfu_upload_retry.py), BLE test from a Mac
                          (ble_central.swift)
tests_independent/        independent test suite (fakes, simulator, protocol checks)
```

## Building

PlatformIO's command-line tool is `pio` (in VS Code: the PlatformIO toolbar).
The first XIAO build downloads Seeed's platform (pinned to release 1.1.1).

| Environment | Board | Purpose |
|---|---|---|
| `xiao` (default) | XIAO nRF52840 Sense | 52 Hz, CSV recorder |
| `xiao_rec104` | XIAO | 104 Hz, for B's recording sessions |
| `xiao_teleplot` | XIAO | 52 Hz, live plots in Teleplot (Recitation 6) |
| `xiao_detect` | XIAO | A + B: live detector, one JSON line per second |
| `xiao_c_smoke` | XIAO | C only: BLE smoke test, no IMU |
| `xiao_integrated` | XIAO | **A + B + C**: detector, LED and BLE alerts |
| `xiao_integrated_rec` | XIAO | A + B + C plus the CSV recorder (for testing) |
| `xiao_hil` | XIAO | A + B + C hardware self-test, no shaking needed |
| `xiao_stall` | XIAO | A + B + C + freeze diagnostic (debugging only) |
| `disco` | B-L475E-IOT01A course board | same firmware on the course board |
| `xiao_wdt`, `xiao_test_powercut`, `xiao_test_watchdog` | XIAO | bring-up tests 8 and 9 only |

```sh
pio run -e xiao                      # build
pio run -e xiao -t upload            # build and upload (board on USB; with the watchdog
                                     # on, expect "Upload attempt 2 of 3": see docs/INTEGRATION.md)
pio device monitor -e xiao           # watch the output
pio device monitor -e xiao > rest.csv    # record to a file (Ctrl+C to stop; Recitation 1)
python3 tools/check_recording.py rest.csv --rest
```

## Tests

```sh
sh verify.sh                         # everything below + build every environment
sh host_tests/run_tests.sh           # C++ unit tests: lib/imu_core, the features, the Level 2 detector
python3 tools/test_tools.py          # tests for the recording tools
sh tests_independent/run_all.sh      # independent suite (fetches ST's register files)
python3 tools/run_eval.py            # detector on the synthetic set + labelled recordings (docs/EVALUATION.md)
```

## Documents

- [docs/INTERFACE.md](docs/INTERFACE.md): how B and C use Task A's data and status
- [docs/BRINGUP_TEST_PLAN.md](docs/BRINGUP_TEST_PLAN.md): first tests on the XIAO
- [docs/RECORDING_PROTOCOL.md](docs/RECORDING_PROTOCOL.md): how to record data for B
- [docs/PDF_SECTION_A.md](docs/PDF_SECTION_A.md): Task A's part of the one-page PDF
- [docs/PDF_USER_INFO.md](docs/PDF_USER_INFO.md): the user information the one-page PDF must include (draft for C)
