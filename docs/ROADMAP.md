# SynapSense roadmap: after the first version

This is the plan for what we build once the first version (Level 1, the `Integrations`
branch) is finished and tested on the wrist. It has two parts:

- **Level 2** covers everything the project description asks for or suggests that Level 1
  does not do yet. Nothing in Level 2 goes beyond the project description.
- **Level 3** covers options we can add once Level 2 is done: other seizure types, machine
  learning, and other algorithms.

Two rules hold throughout. We use only what is on the XIAO nRF52840 Sense; we will not buy
any extra sensors. And every change has to be tested on recorded data before its thresholds
are trusted.

The medical and engineering background for this plan, with sources, is in
`reports/Strengthening tonic clonic detection.md`. Section numbers like "§4.3" below refer to
the project description (`SynapSense_Seizure_Detection_Project_Description.pdf`).

## Progress (branch `Level2`)

| Item | Status | Where |
|---|---|---|
| Step zero: data and replay harness | **Done.** The replay matches the board's own output (same alerts, about 99% of states). The evaluation covers 24 synthetic seizure sequences, 19 synthetic activities, the team's recordings and 45 h of real WISDM activity; each detector level has its own baseline, and both run in `verify.sh` | `docs/EVALUATION.md`, `tools/run_eval.py` |
| Serial `M` marks, run time in the status line | **Done, and checked on the board** (2026-12-07): `# mark` lines appear, and `--times-from-board` replays reproduce the board's decisions one for one | `src/main_xiao.cpp` |
| L2-1, L2-2 preprocessing and features | **Done.** All of section 4.3, plus a direction-independent rhythm and jerk timing. The FFT band ratio is still optional and not done | `lib/imu_core/src/features.h` |
| L2-4 two-stage detection | **Done in a changed form, decided by the measurements.** A seizure-window model (logistic regression, 8 of 10 runs) with the Level 1 score as a safety net (16 of 20). The hand-tuned fast, normal and deferred paths below were replaced: the ablations showed the old score loses seizures under any long confirmation | `DetectorL2`, `docs/EVALUATION.md` |
| L3-2 ML classification | **Started early**, at the team's request: a dataset of 22,000 synthetic occurrences, five model types, ablations, and real-data false alarms | `ablations/` |
| Use the IMU's built-in functions, don't re-code them | **Done** (`docs/SENSOR_NATIVE.md`): the gyro's own high-pass filter replaces the software bias estimate; free-fall, impacts (wake-up), 6D orientation, tilt and the pedometer are on, read with every sample (a 4-byte status read plus 1 byte for tilt). Short stillness stays in software because the chip's inactivity function drops the data rate to 12.5 Hz. **Checked on the wrist (2026-12-08):** orientation and tilt count correctly after a fix found there (the chip's flags are not latched on this board: one fall had counted about 11 times, most tilts were missed, and the impact threshold was 6 g, not 3 g). Not yet seen on the board: a free-fall, an impact over 3 g, steps while really walking; the pedometer counted taps as steps | `src/lsm6.cpp`, `src/imu_acquisition.cpp` |
| L2-3 history and episodes (tonic precursor, slowing, stillness afterwards) | **Done for the safety net** (2026-12-07): it no longer alerts on strong rhythm alone but waits for slowing jerks, stillness afterwards or 5 minutes. False alarms: synthetic 6 → 0, real WISDM 6 → 1 in 45 h, with every synthetic seizure still detected as fast. Rest *before* an episode was measured and dropped. **Not yet:** the tonic precursor (native tilt/6D), which needs board recordings with event times | `DetectorL2`, `ablations/explore_sequence.py`, `docs/EVALUATION.md` |
| L2-8 two-stage alert with cancellation | **Built, tested on the host and on the board** (2026-12-08). **Team decision (2026-12-08): the model's alerts go out at once; only the safety net's (rule-based) alerts ask first**, the prompt starting when the net decides (the roadmap's design below, a prompt after 3 hits for every alert, stays available as an option). When asked, the watch blinks blue for 15 s and the phone only logs `P,seq`; the flip gesture (palm up and back twice, each position held still, under 40 °/s, for 0.5 s; within 10 s of turning away from the first position; the chip's 6D orientation) cancels (`C,seq`, green LED); a gesture under way when the window closes (two turns, made in answer to the question) gets up to 10 s more; otherwise the alert goes out at the end of the window (red, `E`). After a cancel, the model saying "seizure" in 18 of 20 runs alerts anyway. Changes from the design below: the prompt needs 3 hits in a row (Level 2's Candidate lasts 5 runs after one hit); the gesture may take 10 s, "still" is 40 °/s, and a gesture under way may finish after the window (on the wrist a slow sequence took 9 s and finished 1 s late; the team judged the looser limits safe); the re-alert uses the model, not "score ≥ 70" (vigorous brushing reaches 70). Synthetic seizure: the model's alert 8 s after the jerking starts, no question (18 s with the roadmap's design). 30 s of strong shaking, then rest: the net decides 21 s after it stops and asks; unanswered, the alert 15 s later; the gesture cancels it. **On the board (2026-12-08):** test prompts (serial `P`) with no answer ended in the test event 15.2 and 15.4 s later (red LED, `P` and `T` received over Bluetooth); with the gesture, `C` and green, no alert. A backup-rule simulation on the wrist (17 s of strong shaking, then 20 s still): the net decided, the watch asked (`P,3`), nobody answered, `E,3`; it came 25 s after the question instead of 15 s because a half-made gesture left over from earlier handling counted as "under way". Fixed: a half-made gesture expires once it cannot finish in time, and the extra time needs two turns made in answer. The phone-side cancel (`CANCEL,seq`) is not built | `include/two_stage.h`, `lib/imu_core/src/flip_gesture.h`, `host_tests/test_two_stage.cpp` |
| L2-10 the phone side | **Partly** (2026-12-08): live values on their own characteristic (`c6b1d0e3`, six lines a second) and a live card on the dashboard; `P`/`C` logged quietly; battery level. The family email was built (EmailJS) and then dropped for now (2026-12-08). Not yet: time sync, "I'm with them" / "False alarm" buttons, escalation emails and the 5-minute message | `lib/imu_core/src/live_values.h`, `web/index.html`, `docs/INTEGRATION.md` |
| L2-6 personal calibration | **First-wear part built, tested on the host and on the board** (2026-12-08): from the dashboard, resting 1.013 g, limit 8.0 °/s (a steady arm), saved to flash (4 samples missed during the write), the chip reports the bootloader at `0xF4000`. The dashboard's Calibrate button (`K,start` on the write characteristic `c6b1d0e2`) or the serial `K`: 15 s with the forearm resting palm down. It measures the resting reading (the stillness check's "1 g", 0.95-1.05 g) and the resting tremor (stillness limit 1.5 × its 95th percentile, 8-20 °/s), refuses if the wrist moves, and keeps the values in flash (first page of the bootloader's application-data area, `0xED000`, only if the chip says the bootloader is above it). Why: on a resting wrist the stillness check held in 46-80% of seconds (the board reads 1.02 g at rest; tremor above 8 °/s); on the wrist recording it rose from 20 to 28 of 43 s. It never changes how strong a movement must be to count. A single pose cannot calibrate the accelerometer's per-axis offsets, so the chip's offset registers are not used. Not yet: the brushing recording and template | `lib/imu_core/src/rest_calibration.h`, `include/calibration_store.h`, `host_tests/test_calibration.cpp` |
| L2-7 battery | **Level and charging built, checked on the board** (2026-12-08): the battery voltage through the XIAO's divider (P0.31; P0.14 held LOW for good, as Seeed's wiki warns), against the chip's 2.4 V reference with a 40 µs acquisition time, every 10 s; charging from the charger's ~CHG (P0.17). Sent as the live line `B,mv,percent,charging`; the dashboard shows it ("Battery" box, amber when 15% or less). On the board while charging: 4110 mV, about 91%. The percentage is approximate (a typical LiPo curve) and reads high while charging. Not yet: faults, low-battery `F` message, worn detection | `lib/imu_core/src/battery.h`, `src/board_xiao.cpp` |
| L2-5, L2-9, L2-11, L2-12 | Not started | |

---

## Contents

1. Where Level 1 stands
2. Ground rules for all later work
3. Step zero: data and a replay harness
4. Level 2: what the project description asks for
   - L2-1 Preprocessing
   - L2-2 The feature set
   - L2-3 Per-second history and episodes
   - L2-4 Two-stage detection and a confidence score
   - L2-5 Activity and context
   - L2-6 Personal calibration
   - L2-7 Sensor quality, device checks and battery
   - L2-8 Two-stage alert with cancellation
   - L2-9 Event records, time and storage
   - L2-10 The phone side
   - L2-11 Power and efficiency
   - L2-12 Microphone as optional context
5. Order of work and milestones
6. Level 3: options after Level 2
7. Validation and what we can claim
8. Appendices: Bluetooth protocol, parameters, resource budget, test matrix, board facts

---

## 1. Where Level 1 stands

How the first version measures against each point of the project description.

| Project description | Level 1 status |
|---|---|
| §2 accelerometer + gyroscope | Done: LSM6DS3TR-C, both used |
| §2 microphone "optional contextual research, not a primary trigger" | Not used (allowed) |
| §2 BLE to a phone | Done |
| §4.1 synchronized 3-axis acceleration and angular velocity, 25–100 Hz | Done: 52 Hz, one interrupt per sample |
| §4.2 remove sensor bias | Partly: the detector subtracts each window's mean; no stored gyroscope bias |
| §4.2 suitable filtering | Missing: no explicit filters |
| §4.2 acceleration magnitude and angular-rate magnitude | Missing as signals (the detector uses per-axis RMS) |
| §4.2 identify missing or saturated samples | Done: gaps, clipping and frozen readings are counted |
| §4.3 overlapping windows of 2–5 s | Done: 4 s window every 1 s |
| §4.3 features | Partly: energy (RMS) and periodicity (autocorrelation). Missing: peak-to-peak, variance as a feature, dominant frequency, jerk, axis relationships, duration |
| §4.4 candidate stage | Done: score of 70 or more |
| §4.4 confirmation: persistence | Done: 3 s |
| §4.4 confirmation: "learned or clinician-reviewed user-specific signature" | Missing |
| §4.5 context: activity state, recent movement, device fit | Missing |
| §4.5 context: sensor quality | Done |
| §4.5 context: wearer acknowledged or cancelled a preliminary alert | Missing |
| §4.6 calibrated threshold | Missing: thresholds were set by hand |
| §4.6 timestamp, save a short window, alert | Partly: timestamp is time since power-on; the window is written to USB only, not kept on the device |
| §5 multi-feature confirmation | Partly: two features |
| §5 persistence and sequence ("sustained, evolving pattern consistent with tonic-to-clonic activity") | Persistence done; sequence and evolution missing |
| §5 personal calibration | Missing |
| §5 activity-aware logic | Missing |
| §5 sensor-quality checks | Partly: clipping and dropouts yes; loose or removed device and low battery missing |
| §5 two-stage alert with a cancellation period | Missing |
| §5 hysteresis and cooldown | Done: trigger 70, reset 35, 10 s to re-arm |
| §6 LED (required) | Done |
| §6 phone notification (required) with "event time, confidence, battery status, and instructions" | Partly: time since power-on and confidence; no battery, no instructions from the device |
| §6 caregiver notification, escalation | Not started (the description marks them "future") |
| §8 item 7: use timers, GPIO, LEDs efficiently | Partly: interrupt-driven sampling and sleeping threads; current draw not measured; sensor FIFO unused |

---

## 2. Ground rules for all later work

1. **Traceable.** Every change names the section of the project description it serves.
   Level 3 items say which Level 2 work they depend on.
2. **Hardware is fixed.** Only what is on the XIAO nRF52840 Sense:
   - the LSM6DS3TR-C, including its built-in functions (FIFO, free-fall, wake-up, tilt,
     6D orientation, tap, step detector);
   - the PDM microphone and the RGB LED;
   - the battery voltage divider and the charge-status pin;
   - the nRF52840's flash, timers and Bluetooth.

   No vibration motor, button, PPG, EDA or temperature sensor.
3. **Keep the interfaces.** `Detector::update()` keeps returning `newEvent`, `state`,
   `score` and `valid`; new information is added as new fields. The existing Bluetooth
   messages (`S,n` and `E,seq,ms,score`) keep their meaning; new messages get new letters.
4. **Everything new can be switched off.**
   - Each feature has a compile-time switch in `include/app_config.h` and, once L2-6 is in
     place, a runtime setting.
   - A feature stays off by default until it has passed its tests.
5. **No threshold without data.** A threshold or weight changes only together with a replay
   result on the regression set from section 3.
6. **Test layers for every item:**
   - host unit tests;
   - the independent suite, where it applies;
   - replay of recordings;
   - the `xiao_hil` self-test;
   - a board test and a wrist test.
7. **Latency budget: an alert within 30 s of the start of convulsive movement.** This is
   about what users say they accept. Published wrist detectors alert after about 25–55 s.
   Level 1 alerts after about 4 s, so there is room to collect more evidence before alerting.
8. **Never require a cancel** (§5). A real seizure must produce an alert without anyone
   pressing anything. A cancel never deletes the event record.
9. **Honest scope.**
   - The primary target stays generalized and focal-to-bilateral tonic-clonic seizures (§1, §3).
   - We make no claim about preventing sudden death in epilepsy (SUDEP).
   - We describe our evidence as early-stage. See section 7.

---

## 3. Step zero: data and a replay harness

Every Level 2 item needs this, so it comes first.

### 3.1 Recordings on the wrist

Record with the `xiao_integrated_rec` build (52 Hz, all three parts running) and the watch
assembled and worn on the wrist. Always use the same wrist and orientation, and write both
in `data/recordings/NOTES.md` (for example: left wrist, USB toward the elbow).

Each recording gets a label file next to it, `<name>.labels.csv`:

```
start_ms,end_ms,label,notes
1320000,1380000,brushing_vigorous,manual brush
1395000,1455000,walking,
```

`start_ms` and `end_ms` are board times taken from the CSV rows. The simplest way to get them
is to type a marker in the serial monitor at the start and end of each activity: add a serial
command `M<text>` that prints `# mark t_ms=... text=...`.

| Group | Activities (about 60 s each unless noted) |
|---|---|
| Everyday, low intensity | sitting still, typing, writing, using a phone, eating with a fork, drinking |
| Everyday, rhythmic | **tooth brushing: gentle, normal, vigorous, each 2 min (also electric if available)**, hair brushing, washing hands, shaking hands dry, clapping, waving, stirring or whisking, chopping, washing dishes, scratching |
| Movement | walking, fast walking, jogging, stairs, cycling if possible, a ride on a bus or in a car |
| Impacts | dropping the wrist onto a table, knocking, putting the watch on and taking it off |
| Lying and still | lying on the back and side (5 min), the watch lying on a table (5 min) |
| Acted seizure | **10–20 s of stiffening (arm locked, slight trembling), then 30–60 s of jerking that starts fast and slows down, then 60 s lying still**; repeat seated and lying, and once with jerking only |

**Acted seizures are not real seizures.** A study using surface muscle sensors (Conradsen
2013) found that healthy people could not fake the way real clonic jerks slow down. We use
acted seizures only to check that the pipeline works end to end, never to claim
sensitivity.

**Synthetic seizures that follow the medical numbers.** Extend `tools/synth_imu.py` to
generate whole sequences. The ranges below come from the research report:

| Part | What to generate |
|---|---|
| Tonic phase | 4–60 s, absent in about a quarter of cases |
| Clonic phase | 15–90 s, slowing from about 5 Hz to under 1 Hz, with exponentially growing gaps between jerks |
| Wrist amplitude | 0.3–3 g RMS |
| Ending | A cut-short slow tail in about a third of cases (the sensor arm stops first) |
| Afterwards | Stillness in about nine in ten |

These test whether the detector logic follows the published pattern. Like acted seizures,
they are not evidence of clinical sensitivity.

**Our hand-shake test is retired as proof of detection.** A steady 4–6 Hz voluntary shake
with no tonic step, no slowing and no stillness afterwards is how the literature describes
a false alarm. From L2-4 on, it only checks the basic "sustained vigorous rhythm" path.

**Public data for false-alarm testing.**

| Dataset | Contents | Sample rate |
|---|---|---|
| WISDM 2019 | Smartwatch accelerometer and gyroscope, 51 people, including tooth brushing | 20 Hz |
| UCI ADL wrist accelerometer dataset | Everyday activities, including brushing teeth | 32 Hz |
| mORAL | Wrist sensors, brushing sessions | 16 Hz |
| UEA "Epilepsy" | Acted seizure movements | 16 Hz |

All of these are sampled slower than 52 Hz. To use them we either resample, or run a copy of
the feature code at their rate; see 3.2.

### 3.2 The replay tool

- **The tool.** Build `tools/replay_detector` on the host from the same
  `src/motion_detector.cpp` and the future feature files (the host tests already compile the
  detector).
- **What it reads.** A recording CSV and its label file.
- **What it does.** It feeds the samples through the detector exactly as `loop()` does:
  a 4 s window every 1 s, the clock read after the copy.
- **What it prints:**
  - per second: time, state, score, and (from L2-2 on) every feature;
  - per recording: the alerts with their times; false alarms per hour of non-seizure labels;
    for acted seizures, the time from the labelled start to the alert.
- **Feature dump.** A `--features out.csv` option dumps every feature for analysis in
  Python (`tools/features.py`, a cleaned-up version of the script used on 2026-12-07).
- **Other sample rates.** A `--rate N` option resamples by linear interpolation so the public
  datasets can be replayed; results at those rates are marked as approximate.

### 3.3 Regression set and targets

`data/eval/manifest.csv` lists each recording, its label file, and the expected result: the
number of alerts, and the maximum latency for acted seizures. `verify.sh` runs the replay on
every entry and fails if anything gets worse.

Targets for our own tests:

| Measure | Target |
|---|---|
| Acted and synthetic seizure sequences | Alert in every one, within 30 s of the start of jerking (except those flagged brushing-like, which must alert through the deferred path) |
| Each everyday-activity recording | 0 alerts |
| Brushing | 0 alerts in **30 sessions**. Zero in 30 bounds the chance of an alarm per session at about 10% (95% confidence, the "rule of three") |
| Everyday wear without an alert | **About 72 h** before claiming at most 1 false alarm a day. Published detectors manage about 0.1–0.8 a day |

### 3.4 Done when

- At least one full session of the table in 3.1 has been recorded and labelled.
- The replay tool reproduces, second by second, the detector output stored in the same
  recording's JSON lines.
- `verify.sh` runs the regression set.

---

## 4. Level 2: what the project description asks for

Each item is written as: **Description reference · Why · Design · Code · Parameters · Cost ·
Tests · Done when · Risks.** Suggested owners follow the original split: A acquisition and
board, B detection, C alerts and phone.

### L2-1 Preprocessing (§4.2)

**Why.** §4.2 asks us to remove sensor bias, filter, compute the acceleration and
angular-rate magnitudes, and flag missing and saturated samples. The last part is done.

**Design.**

1. **Gyroscope bias.** *(Superseded 2026-12-07: the IMU's own gyro high-pass filter does
   this, `docs/SENSOR_NATIVE.md`. The design below is kept for reference only.)*
   - Detect stillness: in the newest 2 s, every gyroscope axis varies by less than 3 °/s
     and |a| stays within 1 ± 0.05 g.
   - While still, update a slow running mean of each gyroscope axis (time constant about
     60 s). That mean is the bias.
   - Subtract the bias from every gyroscope sample used for features.
   - Store the last bias in flash (L2-9) so it is available right after power-on.

   Bring-up measured offsets of +0.6, −1.8 and +2.3 °/s, so the correction is small but
   real.
2. **Accelerometer offset (optional).**
   - Place the watch still on each of its six faces for 10 s, compute the per-axis offset
     and scale on the laptop, and write them to the calibration page.
   - Run it once per device, not per wearer.
3. **Gravity and body acceleration.**
   - Gravity is the slow part of the acceleration. Estimate it as the mean acceleration
     vector of the newest 1 s, then smooth it across seconds with a one-pole filter
     (about 0.3 Hz, the usual convention in activity-recognition work).
   - Body acceleration = acceleration − gravity.

   We do not need a per-sample streaming filter. Working once per second on the copied
   window keeps the acquisition thread unchanged.
4. **Band limits for features.**
   - Frequency features use 0.5–12 Hz, which leaves out gravity drift and sensor noise
     above 12 Hz.
   - Rhythm stays at 1.5–6 Hz.
   - The 0.5–12 Hz band is applied in the spectrum (L2-2), not as a time-domain filter.
5. **Magnitudes.**
   - Compute |a_body| and |ω| per sample. They are used for amplitude, jerk and spike
     features.
   - Do not use magnitudes for frequency. A back-and-forth motion along one axis doubles in
     frequency when you take its magnitude, so frequency features use per-axis spectra
     summed together.

**Code.**
- New `lib/imu_core/src/preprocess.{h,cpp}`, a pure function of a window plus state, so it
  can be host-tested: `Preprocess::apply(const ImuSample*, n, PreprocessState&,
  ProcessedWindow&)`.
- `ProcessedWindow` holds float arrays (body acceleration ×3, gyroscope ×3, |a_body|, |ω|)
  plus the gravity vector.

**Parameters.**

| Parameter | Start value |
|---|---|
| Stillness: gyroscope spread | < 3 °/s |
| Stillness: acceleration band | 1 ± 0.05 g |
| Stillness: duration | 2 s |
| Bias time constant | 60 s |
| Gravity smoothing | 0.3 Hz |

**Cost.**
- About 208 × 6 operations per second: negligible.
- About 7 KB of RAM for the float window. Floats are used because the Cortex-M4F has a
  hardware FPU.

**Tests.**
- Host: a synthetic window with a constant gyroscope offset converges to that offset within
  3 time constants.
- Host: a window that only tilts slowly gives near-zero body acceleration.
- Replay: the gyroscope bias estimated on the 2026-12-05 rest recording matches the
  bring-up offsets within 0.5 °/s.

**Done when** the bias and gravity estimates match the bring-up numbers and every Level 1
replay result stays the same with L2-1 on and the old detector rules.

**Risks.** Bias updates during slow, smooth arm movement. The stillness rule prevents most
of this, and we cap any bias update at 0.5 °/s per minute.

**Owner:** A.

### L2-2 The feature set (§4.3, §5 multi-feature confirmation)

**Why.** §4.3 lists the features: "signal energy, peak-to-peak amplitude, variance, dominant
frequency, periodicity, jerk, axis relationships, and duration". §5 asks for "a combination
of high movement energy, rhythmicity, characteristic frequency, duration, and/or angular
motion rather than a single acceleration spike". Level 1 has energy and periodicity.

**Design.** Once per second, on the processed 4 s window from L2-1, compute a
`WindowFeatures` struct:

| # | Feature | How | Why it helps |
|---|---|---|---|
| 1 | `acc_rms`, `gyro_rms` | RMS of body acceleration (g) and of bias-corrected angular rate (°/s) | Energy; exists |
| 2 | `acc_p2p`, `gyro_p2p` | Per-axis max − min, largest axis | Peak-to-peak amplitude (§4.3); shows big swings that RMS averages out |
| 3 | `acc_var` per axis | Variance | Listed in §4.3; also feeds feature 9 |
| 4 | `f_dom` | The lag of the existing autocorrelation peak (summed over the three axes, so it does not depend on how the watch is rotated), refined with parabolic interpolation. Without interpolation the steps are coarse at high frequency: lag 9 is 5.78 Hz, lag 10 is 5.20 Hz | The characteristic frequency (§4.3, §5); tracked over time in L2-3. The report found the autocorrelation a sound way to estimate the period |
| 5 | `band_ratio` (optional, needs the FFT) | Power in 2–8 Hz ÷ power in 0.5–12 Hz | Rejects broadband, non-rhythmic movement and walking step harmonics. OpenSeizureDetector alarms when 3–8 Hz holds over 57% of 0.2–12 Hz. Does not reject brushing, which is also narrowband |
| 6 | `peak_sharpness` | Share of 0.5–12 Hz power within ±0.5 Hz of `f_dom` | A narrow, steady peak suggests a machine-like or practised motion; used only after data shows it separates anything |
| 7 | `rhythm` | Autocorrelation peak at lags 1/6–2/3 s | Periodicity; exists. Also guards `f_dom` against locking onto twice the true rate |
| 8 | `jerk_rms`, `jerk_peak` | Derivative of body acceleration (g/s), RMS and maximum | §4.3 "jerk". Clonic jerks are short, sharp contractions; brushing strokes are smoother |
| 9 | `axis_share`, `axis_dir` | Largest eigenvalue of the 3×3 acceleration covariance ÷ its trace, and its eigenvector | §4.3 "axis relationships". Brushing changes its main axis every few seconds as the brush moves around the mouth (mTeeth, 2021). **Not used to reject one-axis motion**: our own shake test was up to 96% one axis |
| 10 | `acc_gyro_coupling` | Correlation between the envelopes of the body-acceleration magnitude and the angular-rate magnitude | Whole-arm convulsions move and rotate together. Recorded, used only if data supports it |
| 11 | `gravity` | Unit vector from L2-1 | Posture and orientation change (L2-3, L2-5) |
| 12 | `still` | Acceleration magnitude within 1 ± 0.05 g and angular-rate magnitude under 8 °/s for the newest 1 s | Stillness before (tonic) and after (postictal) |
| 13 | `duration` | Seconds since the current active run began | §4.3 "duration"; kept in the history (L2-3) |

**FFT (optional; only for `band_ratio` and `peak_sharpness`).**
- **Not needed for the dominant frequency.** The research report found no frequency band
  that separates brushing from clonic jerking, so a fixed band is not the answer either;
  what matters is how the frequency changes over an episode (L2-3). An FFT is still cheap
  enough to add for the band ratio.
- First check whether the core includes CMSIS-DSP (`arm_math.h`). If it does, use
  `arm_rfft_fast_f32` with the 256-point init so unused twiddle tables are left out of the
  build. Arm's published measurement is about 14,000 cycles per 256-point transform.
- If CMSIS-DSP is not available, write a 256-point radix-2 real FFT (about 80 lines) in
  `lib/imu_core`. It can then be tested on the host against a direct DFT.
- Copy the window first: the CMSIS function overwrites its input.
- Frequency resolution with a 4 s window is 0.25 Hz. Zero-padding makes the bins finer but
  does not add real resolution. Late clonic jerks below 1.5 Hz need the 8 s view from L2-3.

**Code.**
- New `lib/imu_core/src/features.{h,cpp}`, a pure function `compute_features(const
  ProcessedWindow&, WindowFeatures&)` with host tests.
- `Detector::update()` calls preprocessing and then features before the state machine.
- The JSON status line gains a compact feature list (behind a switch) for the replay
  comparison.

**Cost.**
- Six FFTs take about 86,000 cycles, roughly 1.3 ms per second at 64 MHz. All features
  together come to under 3 ms per second, about 0.3% of the CPU.
- About 10 KB of RAM for buffers.
- Flash: twiddle tables of a few KB.

**Tests (host).**
- A sine at 2.0 / 3.5 / 5.0 Hz gives `f_dom` within ±0.15 Hz.
- A pulse train at 2 Hz with sharp pulses gives `f_dom` 2 Hz, not 4 Hz.
- RMS, peak-to-peak and jerk are exact on hand-computed signals.
- `axis_share` is 1.0 for single-axis motion and about 0.33 for isotropic noise.
- An independent-suite check against `tools/features.py` on the shake recording, within 2%.

**Done when** the features are computed on the board in under 5 ms per second (measured
with the low-power timer). Their values on the 2026-12-06 shake recording must match the
Python reference.

**Risks.**
- **Feature count grows faster than data.** Rule: a feature only gets a weight in L2-4 if
  it separates at least one everyday activity from acted seizures by a clear margin in the
  replay data.

**Owner:** B, with A for the FFT and timing.

### L2-3 Per-second history and episodes (§5 persistence and sequence)

**Why.** §5 asks us to "look for a sustained, evolving pattern consistent with
tonic-to-clonic activity; reject isolated impacts or brief ordinary movements". A 4 s window
cannot see a sequence. A short history can.

**What the research says about the sequence** (sources in the report):
- **Tonic phase.** Median about 20 s, range 4–60 s (Kuo 2016). At the wrist it mostly shows
  as a posture change with little motion (Nijsen 2005). Before the jerking there can be a
  trembling ("vibratory") stage around 8 → 4 Hz.
- **Clonic phase.** The jerks start fast (around 5 Hz) and slow down to one every 1–3 s by
  the end. Each burst stays about the same length while the gaps between bursts grow (shown
  with muscle sensors, Conradsen 2013). The dominant frequency varies a lot over a real
  seizure: a median coefficient of variation of 52%, against 17% for psychogenic
  (non-epileptic) events (Bayly 2013).
- **Afterwards.** Stillness followed 20 of 22 convulsive seizures in one wearable study,
  median 53 s.
- **Not always textbook.** Only 27% of seizures showed every textbook phase (Theodore
  1994), and the clonic phase often ends unevenly between the two arms.

**Conclusion:**
- A tonic precursor, slowing jerks and stillness afterwards are strong supporting evidence.
- None of them may be a required condition, or we miss real seizures. Most of all, nighttime
  seizures in bed may show no fall and no clear tonic step, and those are the most
  dangerous.

**Design.**

1. **History ring.**
   - Every second, store a `SecondSummary` with: time, valid, score, `acc_rms`, `gyro_rms`,
     `jerk_rms`, `f_dom`, `band_ratio`, `rhythm`, gravity (3 × int8, scaled), `axis_dir`
     (3 × int8), `still`, and the free-fall/impact flags from L2-5.
   - About 32 bytes each, 180 entries (3 minutes): about 6 KB of RAM.
2. **Episode tracker.**
   - An episode starts when the score first reaches 50 (below the candidate level, so the
     start is captured early). It ends when the score stays at 35 or below for 10 s, the
     same as the current re-arm rule.
   - Gaps of up to 3 s inside an episode are allowed.
   - Store the episode start time and the index of its first second in the history.
3. **Evolution features**, recomputed every second during an episode:
   - `f_slope`: least-squares slope of `f_dom` against time over the episode so far
     (Hz per 10 s), using only seconds with `rhythm` ≥ 0.4.
   - `f_cv`: coefficient of variation of `f_dom` over the episode.
   - `interval_slope`: an independent check.
     - Detect jerk peaks in |a_body|: local maxima above 40% of the window's 95th percentile,
       at least 120 ms apart.
     - Fit log(interval) against time. A positive slope means the jerks are slowing.
     - This needs at least 8 intervals.
   - **Note on scale.** These published differences are measured over whole seizures. In the
     first 10–20 s the differences will be smaller, so the weights in L2-4 must come from
     data.
   - **Use the trend, not raw variability.** Brushing strokes vary by about 26% from stroke
     to stroke (230 ± 60 ms, mTeeth 2021), so the slope across seconds must carry the
     decision, not stroke-to-stroke scatter.
   - **Reach below 1.5 Hz during an episode.** While an episode is running, also compute the
     autocorrelation on an 8 s buffer down to 0.75 Hz. The 10 s ring buffer holds it.
     Otherwise the slow tail of the clonic phase falls out of the analysis. It costs about
     2–4 ms per second, and only during episodes.
3b. **Activity summary for context.** Every minute, store the share of active seconds in a
   second ring of 30 entries, covering 30 minutes, 30 bytes in all. L2-5 uses it for the rest
   context.
4. **Precursor check** (the "tonic" part of the sequence). When an episode starts, look at
   the 60 s before it:
   - `posture_step`: the gravity direction changed by more than 30° and then stayed within
     10° for at least 3 s.
   - `quiet_tremor`: during those steady seconds `acc_rms` was between 0.02 and 0.3 g with
     `band_ratio` low and energy at 4–12 Hz. This is fine trembling, not voluntary movement.
   - `impact`: a free-fall/impact flag (L2-5) within 30 s before the start.
   - Each is a boolean recorded in the episode; L2-4 uses them only to raise confidence.
5. **After-event check.**
   - When the rhythm stops, check whether near-total stillness starts within about 5 s. If it
     lasts at least 20–30 s, set `post_event_stillness`.
   - **Three uses:**
     - It is the late-alert path for brushing-like episodes (L2-4 item 4).
     - After an alert, it sends a follow-up (L2-10, `X,seq,s`: "the wearer has been still for
       s seconds since the event"), which is useful to a caregiver.
     - It tells L2-7 not to report "device removed" during that time.

**Code.**
- New `lib/imu_core/src/episode.{h,cpp}`, host-tested with synthetic sequences.
- The detector owns one `History` and one `Episode`.

**Cost.**
- About 6 KB of RAM.
- The regressions are a few hundred operations per second.

**Tests (host).**
- **Slowing jerks:** a synthetic jerk train slowing from 5 to 1.5 Hz over 40 s gives
  `f_slope` < 0 and `interval_slope` > 0.
- **Steady rhythm:** a steady 4.3 Hz sine for 60 s (brushing-like) gives `f_slope` ≈ 0 and
  `f_cv` < 0.1.
- **Tonic precursor:** a 15 s tilt-and-tremble followed by jerking sets `posture_step` and
  `quiet_tremor`.
- **Postictal stillness:** stillness after an episode sets `post_event_stillness` after 30 s.

**Done when** the replay shows the episode boundaries, slopes and precursor flags for every
acted-seizure and brushing recording, and they look right by eye.

**Risks.**
- **Acted seizures may not slow the way real ones do.** This means the slope weights cannot
  be fully validated by us. We keep them small and document it.

**Owner:** B.

### L2-4 Two-stage detection and a confidence score (§4.4, §4.6, §5)

**Why.** §4.4 asks for "a candidate stage" and "a confirmation stage" that "checks whether
the pattern persists and matches". §4.6 asks for a declared event only "if confidence
remains above a calibrated threshold for a defined duration".

**What the research changed** (sources in the report):
- **Level 1 confirms far less than validated devices.** Validated wrist detectors confirm
  for 10–20 s and alert about 25–55 s after onset. Users accept up to about 30 s. Level 1's
  3 s is much shorter than any validated device.
- **Longer persistence works against short activities.** In one accelerometer study, a 20 s
  minimum gave 2.43 false alarms a day against 5.44 with 5 s (Naganur 2019). It does not
  stop brushing, which lasts 1.5–3.5 minutes.
- **The intensity scale must not be raised.** It could silence real seizures: wrist
  amplitudes during real convulsions have never been published, and they may be near 1 g
  RMS. The 0.2 g floor matches the published activity gates.

**Design.**

1. **Candidate stage, unchanged.**
   - The Level 1 score with the same intensity scale (0.2–0.95 g, 30–145 °/s) and the same
     threshold of 70.
   - The candidate gate stays as sensitive as it is today.
2. **Default confirmation: 20 of 25 seconds.**
   - The episode must spend 20 Candidate-seconds within the last 25 s; short gaps are
     tolerated.
   - Clapping, shaking hands dry and short shakes never reach this.
3. **Faster path: 10 of 12 seconds.** It applies when any of these holds:
   - **Rest context** (L2-5): the wrist was mostly still in the 15–30 minutes before. Embrace
     had no false alarms during rest, and a wrist-watch study had 1 of 204 during sleep.
   - **Tonic precursor** (L2-3): an orientation step of at least 30°, then a 3–5 s still hold,
     ending 10–60 s before the rhythm. It does not count if the brushing cues below are
     present.
   - **Slowing already visible** (L2-3): `f_slope` clearly negative.
4. **Deferred path for brushing-like episodes.**
   - **The flag.** An episode is brushing-like when at least two of three cues hold in its
     first 15–20 s:
     1. the forearm is raised (L2-5);
     2. the main axis or the orientation jumps several times within 15 s, with short pauses
        (L2-2 `axis_dir`, gravity). Brushing moves between tooth surfaces every few seconds;
     3. `f_dom` holds steady (small `f_slope`, small spread).
   - **At rest** the flag is ignored.
   - **In an active context** a flagged episode does not alert on duration alone. It alerts
     as soon as one of these happens:
     - clonic slowing appears;
     - the rhythm stops, near-total stillness starts within about 5 s, and it lasts 20–30 s.
       After brushing, people rinse and walk away; after a convulsion about nine in ten lie
       still;
     - the rhythm continues past **5 minutes**, the emergency threshold in the brief's CDC
       reference.
   - **The trade-off.** A seizure wrongly flagged as brushing still alerts, about 20–30 s
     after the jerking stops (about 1.5 minutes after onset). It is missed only if the
     person is agitated rather than still afterwards. The user information must say this.
5. **Confidence C (0–100).** Reported with every event, as §4.6 and §6 ask.
   - It is built from the evidence: the share of Candidate seconds, intensity, rhythm
     strength, the tonic precursor, slowing, rest context and stillness afterwards, minus
     brushing-likeness.
   - The paths above decide when to alert. C is what the phone shows and what we fit on the
     replay set, with a plain logistic regression in `tools/`.
6. **Never silent.**
   - Every episode that stays strong ends in an alert: by 20 s on the default path, and for
     deferred episodes through slowing, stillness or the 5-minute rule.
   - No single feature can stop an alert.
7. **Hysteresis and cooldown.** Kept: trigger 70, reset 35, 10 s of calm to re-arm, one
   alert per episode. Updates after the alert (stillness, longer than 5 minutes) reuse the
   same event number.
8. **Result.** `Result` gains:
   - `confidence` (0–100);
   - `path` (default, fast, deferred);
   - `episode_s` (seconds since the episode started);
   - `flags` (rest, precursor, slowing, brushing-like, stillness after).

   `newEvent` still means "entered Alert".
9. **Latency** (from the start of rhythmic jerking; add the tonic phase, median about 20 s,
   for latency from seizure onset).

   | Path | Detector decides | Phone and email (with the 15 s LED window of L2-8) |
   |---|---|---|
   | Fast | about 11 s | about 18 s |
   | Default | about 21 s | about 21 s |
   | Deferred (brushing-like) | 20–30 s after the jerking stops | the same |

   The fast and default paths are inside the 30 s budget measured from the start of jerking.
   Measured from the start of the tonic phase they land at about 25–40 s, in line with
   Embrace and Epi-Care.

**Effect on our demo.**
- **Our usual hand shake will now look like a false alarm.** The report points out that it
  is steady, voluntary, has no tonic step, no slowing and no stillness afterwards, which is
  exactly how the literature describes one.
- **On the default path** it still alerts after 20 s, unless it is flagged brushing-like.
- **What to demo instead.** An acted seizure sequence: arm locked for 10 s, then jerking that
  slows, then lying still. Keep the plain shake only as a check that the basic "sustained
  vigorous rhythm" path works.

**Code.**
- `src/motion_detector.cpp`: the confirmation logic.
- All thresholds go in one `DetectorConfig` struct with defaults in `motion_detector.h`, so
  L2-6 can adjust the brushing template.

**Tests.**
- Host: one test per path.
- Host: short bursts (5–15 s of strong rhythm) never alert.
- Host: a synthetic brushing-like signal at seizure intensity alerts when stillness follows,
  and at 5 minutes if it never stops.
- Host: a synthetic tonic step, then slowing jerks, then stillness alerts on the fast path.
- Host: one alert per episode with pauses.
- Replay: the full regression set.

**Done when**:
- every acted seizure sequence alerts within 30 s of the start of jerking;
- short bursts give no alert;
- brushing gives no alert in the active context;
- the remaining false alarms are listed honestly.

**Risks.**
- **Wrongly flagged seizures.** The deferred path delays alerts for seizures that look like
  brushing. To measure how often this happens, use synthetic sequences that cover the
  published ranges (section 3.1).
- **Unvalidated cues.** The brushing cues come from one study (mTeeth 2021) and are not yet
  validated for seizure detection. They must be tuned on our own recordings.

**Owner:** B.

### L2-5 Activity and context (§4.5, §5 activity-aware logic)

**Why.** §4.5 asks for context checks: "activity state, recent movement, device fit".
§5 says to recognise common activities but "use these as context rather than automatically
suppressing all alerts during activity".

**Design.**

1. **Steps from the sensor itself.**
   - The LSM6DS3TR-C has a built-in step detector and counter that works from 26 Hz up. Turn
     it on (`CTRL10_C` / `TAP_CFG` pedometer bits; check the register map against ST's
     drivers as in Level 1).
   - Read the step counter once per second in the acquisition thread. That is one extra
     2-byte read, or none if we read it during the detector's second instead.
   - Cadence above 1.2 steps/s for the last 5 s means `walking`; above 2.4 means `running`.
2. **Posture from gravity** (L2-1). With the watch in a fixed orientation on the wrist
   (decided once with the case, written in NOTES.md):
   - `forearm_up`: the forearm points up more than 45°. This is a hand-to-face posture:
     brushing, eating, drinking.
   - `lying_like`: the forearm is near horizontal and the gravity direction has been steady
     with little activity for 60 s.

   A study (Kangas 2008) found the wrist a poor place to judge body posture, so these are
   soft hints, never rules.
3. **Free-fall and impact.** *(Done 2026-12-07 with the chip's functions; no software
   rule, `docs/SENSOR_NATIVE.md`.)*
   - Turn on the built-in free-fall function (`FREE_FALL` register) and the wake-up function
     (`WAKE_UP_THS` / `WAKE_UP_DUR`) with a high threshold, so that only impacts count.
   - Only INT1 is wired on the XIAO and it is in use for data-ready, so we poll
     `FUNC_SRC1` / `WAKE_UP_SRC` once per second instead of routing these to an interrupt.
   - A software check backs this up: |a| drops below 0.5 g and then rises above 3 g within
     1.5 s, the same rule OpenSeizureDetector uses.
4. **Recent movement.**
   - From the history (L2-3): the share of active seconds in the 60 s before an episode, and
     whether the same `f_dom` (within 0.5 Hz) was already present for more than 30 s before.
   - Example: brushing that started gently and got vigorous carries over the same frequency.
     A seizure starting from rest does not.
5. **Rest context.**
   - `rest` holds when the activity summary (L2-3, 3b) shows the wrist mostly still over the
     last 15–30 minutes: under 10% active seconds, a starting value to tune on recordings.
   - It switches L2-4 to the fast path and makes it ignore the brushing flag. Evidence:
     - Embrace had no false alarms during rest periods (about 38% of recording time).
     - Nocturnal systems reached 0–0.03 false alarms a night.
6. **Night.**
   - With the phone's time from L2-9, `night` is 22:00–07:00 by default (configurable).
   - Without phone time, `rest` plus `lying_like` held for more than 20 min counts as night.

   SUDEP is mostly sleep-related (58% in one series) and mostly unwitnessed, so at night the
   confirmation may be shorter, never longer.

**How context enters L2-4.**
- `walking` / `running`: if `f_dom` is within ±0.3 Hz of the step frequency or its double,
  lower the rhythm credit. Running foot strikes at 2.6–3.8 Hz can look rhythmic.
- `forearm_up`: one of the three brushing cues.
- `rest` or `night`: the fast path, and the brushing flag is ignored.
- `impact` before an episode: recorded as a precursor (L2-3). A fall on its own is a separate
  event (L3-1), never a requirement.

**Code.**
- `src/imu_acquisition.cpp`: turn on the built-in functions and poll their source
  registers. This is A's code; the register values are checked against ST's drivers.
- New `lib/imu_core/src/context.{h,cpp}`, host-tested.

**Cost.**
- Two to three extra I2C reads per second.
- The pedometer adds a small current in the sensor; measure it in L2-11.

**Tests.**
- Board: step count matches 100 counted steps within 5%.
- Board: free-fall fires when the watch is dropped onto a cushion.
- Replay: walking and jogging recordings are labelled `walking` or `running` in over 90% of
  seconds; brushing recordings give `forearm_up` in over 80%.

**Done when** the context terms improve the regression set (fewer false alarms, no later
alerts on acted seizures) compared with L2-4 alone.

**Risks.**
- The wrist orientation differs between wearers. This is fixed by L2-6, which records the
  wearer's own postures.

**Owner:** A for the sensor functions, B for the logic.

### L2-6 Personal calibration (§5 personal calibration, §4.4 user-specific signature)

**Why.** §5: "Collect examples of the wearer's normal activities and, where available,
clinician-confirmed seizure recordings. Tune thresholds to the individual." For us, that
means tuning the brushing-like flag (L2-4) and the context baselines (L2-5) to the wearer.

**What calibration does not change.** It does not raise the candidate intensity scale. The
research report explains why: no one has published wrist amplitudes for real seizures, so a
higher scale could silence them.

**Design.**

1. **Calibration session.**
   - The wearer does their normal activities while the board records, with brushing at least
     twice, at their normal pace. Use the `xiao_integrated_rec` build, or a Bluetooth command
     `K,start` / `K,stop` that marks the session.
   - The laptop runs `tools/calibrate.py` on the labelled recording.
2. **What it computes:**
   - **The brushing-like template:**
     - the wearer's brushing `f_dom` range;
     - the gravity direction of their raised forearm (`forearm_up`);
     - how often their main axis switches while brushing;
     - their brushing amplitude band.
   - **Context baselines:** walking cadence, and how still their wrist is at rest (for the
     rest context in L2-5).
3. **Writing the settings back.**
   - Over USB serial with a `C` command followed by a short text block, or over the
     Bluetooth config characteristic (L2-10).
   - The firmware checks every value against its allowed range and rejects the whole block if
     any value is out of range.
4. **Storage.**
   - One 4 KB page of internal flash, at a fixed address near the end of the 1 MB flash, well
     above the about 323 KB firmware. The core includes `mbed::FlashIAP`
     (`COMPONENT_FLASHIAP`).
   - Contents: a version number, the `DetectorConfig` values, the gyroscope bias, and a
     CRC32.
   - On boot, a bad CRC means the defaults are used, and the status line says so.
5. **Signature hook (later).** If a real recorded seizure of the wearer ever becomes
   available (clinician-reviewed, as §4.4 says), store its `f_dom` start and end, amplitude
   and duration as a template. A match raises the confidence. Without such a recording this
   stays empty.

**Cost.**
- Flash writes happen only when a new calibration is saved: one erase (about 85 ms, during
  which the CPU stalls) and one write.
- Do it with monitoring paused and say so on the phone. L2-11's FIFO removes the sample loss.

**Tests.**
- Host: config parsing rejects every out-of-range value.
- Host: CRC failure falls back to the defaults.
- Board: the config survives a power cycle.
- Replay: calibrate on one session, then check the brushing recordings from another session:
  no alert in the active context. All acted seizure sequences still alert within 30 s of the
  start of jerking.

**Done when** brushing is flagged brushing-like in held-out recordings of the same wearer and
gives no alert, with no acted seizure lost.

**Risks.**
- **Over-fitting to one brushing style.** Calibrate on at least two sessions, including the
  other hand and an electric brush if the wearer uses one.

**Owner:** B (tool), A (flash), C (Bluetooth config).

### L2-7 Sensor quality, device checks and battery (§5 sensor-quality checks, §6 battery status)

**Why.** §5 asks us to "detect a loose or removed device, clipping, poor contact, low
battery, and data dropouts. Report device faults separately from seizure alerts." §6 lists
"battery status" on the phone.

**Design.**

| Check | Method | Reported as |
|---|---|---|
| Data dropouts | Exists (gaps, stalls, frozen readings) | `F,1` (sensor), `F,2` (data gap), and `S,4` as now |
| Clipping | Exists as a counter. New: clipped share per window. A fault only if clipping happens while not in an episode for more than 5 s, which points to a damaged sensor | `F,5` |
| Device removed | Experiment first. On a table, the readings show only sensor noise. On a still wrist there is a tiny constant motion (pulse, tremor). Compare the noise floor of 5 min on the table with 5 min worn and still (section 3.1 has both). If they separate cleanly, report `not worn` after 5 min. **Never within 10 min after a detected convulsion**, because postictal stillness looks the same | `N,0` / `N,1` |
| Loose fit | Not reliably measurable with the sensor alone. Optional research: the rattling impacts of a loose case during walking | None for now |
| Poor contact | Not measurable without skin sensors. Stated in the user information | None |
| Battery level | Read the battery through the on-board divider. Pull P0.14 (`VBAT_ENABLE`) low, read P0.31 (AIN7) with `mbed::AnalogIn`, release P0.14. Convert with the divider ratio, measured against a multimeter on our board rather than assumed. Map volts to a percentage with a simple LiPo curve. Read once a minute | `B,pct,chg` in every 5th status |
| Charging | P0.17 (`~CHG`) is low while charging | the `chg` field |
| Low battery | Below 3.5 V: warn. Below 3.3 V: tell the phone monitoring will stop soon | `F,4` |

**Notes.**
- P0.13 (`HICHG`) sets the charge current. Leave the core's default unless the 220 mAh
  cell's rating says otherwise; most 220 mAh cells take 0.5 C (110 mA) at most.
- All new codes are separate from seizure alerts, as §5 asks.

**Code.**
- New `src/battery.cpp`.
- `src/Alerts.cpp`: the new message letters.
- `include/board.h`: `board_battery_mv()` and `board_charging()`.

**Tests.**
- Board: battery voltage within 50 mV of a multimeter.
- Board: the charging flag follows USB in and out.
- Replay: the device-removed experiment, with result recorded either way.

**Done when** battery and charging show on the phone, and every fault code can be produced
on purpose. Use the sensor power cut for `F,1`, and a low battery simulated by a debug
command.

**Owner:** A, with C for the messages.

### L2-8 Two-stage alert with cancellation (§5 two-stage alert, §4.5 acknowledged or cancelled)

**Why.** §5: "first vibrate locally or show a discreet prompt or LED; allow a short
configurable cancellation period when the wearer is responsive. Do not require cancellation
to confirm an event when the wearer may be unable to respond."

**Team decision (2026-12-07): the first stage is the watch's LED only. If the wearer
responds, the event is cancelled. If not, the phone is alerted and the family is emailed
(L2-10).** This is the §5 two-stage alert, with §6's caregiver notification as the second
stage. The idea behind it: a person having a tonic-clonic seizure loses consciousness and
cannot respond, while someone brushing their teeth can.

**Design.**

1. **Stage 1, the LED prompt (watch only).**
   - When a Candidate has lasted 3 s (Level 1's alert moment), the LED switches to a
     distinct pattern: **blue, fast blink** (`LEDB`, P0.06). It must not look like the red
     alert blink.
   - The phone is not alarmed. The device sends a silent `P,seq` so the dashboard can log
     "prompt shown"; the dashboard makes no sound or pop-up for it.
   - The board has no vibration motor or buzzer, so the LED is the only local signal. That is
     why the window below is longer than in phone-based devices.
2. **Response window.**
   - Configurable 5–30 s, default **15 s**. An LED is easy to miss while busy, and Embrace
     uses 15 s with a vibrating band.
   - It runs at the same time as the confirmation in L2-4, so it adds little delay: the alert
     goes out at max(confirmation time, prompt + window).
3. **How the wearer responds: a deliberate gesture on the watch, with no new hardware.**
   - **The response must be an action, never stillness.** After a seizure the person lies
     still (postictal immobility, median about 53 s), so "hold still" would cancel real
     seizures.
   - **The gesture: flip and back twice.** Turn the wrist palm-up and back palm-down twice
     within 4 s.
     - It uses only gravity direction, so it works at 52 Hz.
     - Each position must be held still for at least 0.5 s. A convulsing arm cannot hold
       still; someone who was brushing stops to do the gesture.
     - The gesture only counts once the rhythmic movement has stopped (score below 35 during
       the holds).
   - **Not a double tap.** The sensor has built-in tap detection, but clonic jerks are sharp
     impulses and could look like taps, cancelling a real seizure. The research report
     advises against it. ST also recommends a much higher data rate than 52 Hz for taps.
   - **Test it.** The gesture must never fire in the section 3.1 recordings, and never at all
     during acted seizures, including their jerking and the stillness afterwards.
   - **Acknowledgement.** When a response is accepted, the LED shows a 1 s green blink
     (`LEDG`), so the wearer knows it worked.
   - **Optional second route.** A Cancel button on the phone (`CANCEL,seq`) for the case
     where the wearer is holding the phone, off by default to match the team's "watch only"
     choice.
4. **What a response does.**
   - The pending alert is not sent, and the phone gets a silent `C,seq` for the log.
   - The event is stored with a `cancelled` flag. It is not deleted and not counted as a
     proven false alarm: in one study about half of all false alarms were never cancelled.
5. **When a response is ignored.**
   - **Why this rule exists.** A focal-to-bilateral seizure can start while the person is
     still aware. They might cancel and then lose consciousness as it spreads.
   - **The rule.** If strong rhythmic movement continues for 20 s after a cancel (score
     ≥ 70 in 90% of seconds), the device skips the prompt and alerts the phone directly.
     Someone who was brushing stops when they cancel; a convulsion does not.
   - The phone shows that this alert came after a cancel.
6. **No response.**
   - No response in the window means stage 2 runs: the red LED and the `E` message to the
     phone.
   - The phone then alarms and emails the family (L2-10). Nothing ever waits for a button.

**Latency.**
- The prompt starts 3 s into the Candidate stage, so the 15 s window mostly overlaps the
  confirmation in L2-4.
- Fast path: the phone and the email at about 18 s after the jerking starts.
- Default path: about 21 s; the window is already over by then.
- Deferred path: no change.

All are inside the 30 s budget except the deliberate deferred path.

**Code.**
- `src/Alerts.cpp`: the prompt state, the blue LED pattern, the new message, and a new
  writable characteristic (`c6b1d0e2-…`; UUID chosen to sit next to the existing ones).
- The detector exposes `stage`; the glue in `main_xiao.cpp` runs the window and listens for
  a cancel from Bluetooth or the gesture.

**Tests.**
- Host: with no response, the alert goes out at the end of the window.
- Host: a gesture inside the window stops the alert and stores the event.
- Host: a cancel followed by 20 s of strong movement alerts anyway.
- Host: postictal-style stillness after jerking never counts as a response.
- Board: the gesture, plus the optional phone cancel.
- Recordings: the gesture never fires during the everyday activities in section 3.1, nor
  during acted seizures.

**Done when** the chosen gesture works reliably for the wearer and no recording or test can
make it block an alert for an unresponsive (acted) seizure.

**Risks.**
- **The wearer misses the LED** (busy, sleeve over the watch) and a harmless activity
  reaches the family as an email. Handled by the 15 s window, the brushing calibration
  (L2-6), and the "false alarm" button on the phone (L2-10).
- **The wearer cancels a real seizure** in an early focal phase. Handled by the re-alert
  rule (item 5) and the stored record.

**Owner:** A (gesture detection in the sensor code), B (prompt timing in the detector), C
(LED patterns, messages).

### L2-9 Event records, time and storage (§4.6, §6 event time and confidence)

**Why.** §4.6: "declare a suspected event, timestamp it, save a short sensor-data window".
§6: the phone shows "event time, confidence, battery status, and instructions". Level 1
stamps time since power-on and only prints the window over USB.

**Design.**

1. **Real time.**
   - On connect, the phone writes the current Unix time to a new characteristic, `T,unix`.
     The dashboard does this automatically; in nRF Connect it is typed.
   - The firmware keeps the offset to its uptime clock.
   - Events carry both times; `unix` is 0 if never set.
   - The nRF52840 has no battery-backed clock, so the time is lost when power is lost.
2. **Event record.** About 48 bytes:
   - sequence number, uptime, Unix time;
   - confidence, peak score, episode length;
   - `f_dom` at start and end;
   - flags: precursor, evolution, brushing-like, cancelled, delivered, post-event stillness;
   - battery percentage.
3. **Saved window.**
   - The ring buffer holds 10 s. On an alert, copy all of it: 520 samples × 12 bytes =
     6.2 KB. That covers the 10 s before detection, including the start of the jerking and
     any precursor.
4. **Storage.**
   - **Stage A (simple, no flash).**
     - Keep the last 4 records and windows in RAM marked `.noinit`, the same technique as
       the freeze diagnostic. That is about 25 KB.
     - They survive watchdog and soft resets but not power loss.
   - **Stage B (internal flash).**
     - Reserve 64 KB at the end of the flash (16 pages), and keep 8 events of 8 KB each as a
       ring.
     - Write them after the alert has gone out, one page at a time with yields in between.
     - A page erase stalls the CPU about 85 ms, which is about 4 samples at 52 Hz. So stage B
       waits for the sensor FIFO (L2-11), which absorbs the stall.
   - The 2 MB QSPI flash on the board would be roomier. This core ships no QSPI flash driver
     (`COMPONENT_QSPIF` is not enabled), so it is a Level 3 option.
5. **Getting events out.**
   - A Bluetooth event-log characteristic: write an index, read back the record (the window
     comes as a series of notifications, or over USB with a `D` serial command).
   - The dashboard lists the stored events and can export them.

**Tests.**
- Host: ring wrap-around.
- Host: a record survives a simulated reset (stage A).
- Board: an acted seizure, then a reset, then the record is read back intact.
- Board: no sample lost during a flash write once the FIFO is on (stage B).

**Done when** every alert can be retrieved with its real time, confidence and 10 s of data
after a reset.

**Owner:** A (storage), C (Bluetooth and dashboard).

### L2-10 The phone side (§6)

*(2026-12-08: the family email below was built and then dropped for now; the dashboard does
not send email.)*

**Why.** §6: the phone app "can display event time, confidence, battery status, and
instructions". Caregiver notification and escalation are marked "future". Automatic
emergency calls must not be on by default.

**Dashboard changes** (`web/index.html`, Tianqi):
1. Write the time on connect (L2-9).
2. Show the battery percentage and charging status (L2-7).
3. **Stage-1 prompt (L2-8): log only.** Show a quiet "prompt shown on the watch" line in the
   history. No sound, no pop-up: the team decided stage 1 is the watch's LED only.
4. **Alerts** (an `E` arrives, so the wearer did not respond on the watch):
   - Show the real time, the confidence, and the instructions text from
     `docs/PDF_USER_INFO.md`: what to do, what not to do, and when to call emergency
     services (5 minutes, or as the wearer's care plan says).
   - Play sound and vibrate (`navigator.vibrate`, Android Chrome only).
   - An "I'm with them" button that writes `ACK,seq`, so the device logs that someone
     responded.
   - A "False alarm" button that writes `FA,seq`, so the record is labelled for later tuning.
5. **Family notification by email** (§6 caregiver/family notification; for the demo the
   "family" address is a team member's). Details below.
6. Show follow-ups: `X,seq,s` (still since the event) and the fault codes.
7. **Event log viewer** (L2-9).
8. **Escalation** (§6 escalation workflow):
   - If nobody presses "I'm with them" within N minutes (default 2), send a second email
     marked "no response yet" and repeat the alarm on the phone.
   - If the device reports the convulsion still going after 5 minutes (`L,seq,300`), send an
     email and show a phone alarm saying "seizure longer than 5 minutes: call emergency
     services as the care plan says". Five minutes is the threshold in the brief's CDC and
     Epilepsy Foundation references.
   - The device sends `L,seq,s` every minute while an alerted episode keeps going.
   - If the phone loses the Bluetooth link to the watch for more than 1 minute, show a
     warning. A lost link is a known failure mode, per the AES statement.
9. **Clear wording.** A line on the page states that this is a student prototype and does not
   call emergency services. Automatic emergency calls stay off, as §6 says.

**Family email, design.**

- **Who sends it.** The board has no internet connection, so the email comes from the phone
  or laptop running the dashboard, at the moment the `E` message arrives.
- **Two ways to send email from a static web page, both free for a demo.** Both need an
  account that the team member sets up themselves.

  | Option | How it works | For | Against |
  |---|---|---|---|
  | **EmailJS** | A browser email service. The page calls its JavaScript SDK with a service ID, a template ID and a public key | Made for exactly this. About 10 lines in the dashboard. Free tier of about 200 emails a month | A third-party service. The public key is visible in the page; restrict it to our site's address in EmailJS's settings |
  | **Google Apps Script web app** | A small script in the sender's Google account (`MailApp.sendEmail`), deployed as a web app. The dashboard POSTs the event to its URL | No third party beyond Google. The email comes from the sender's own Gmail | NYU-managed Google accounts may block public web apps; a personal Gmail account is more reliable. CORS needs a plain-text POST |

  **Recommendation:** EmailJS for the demo, since it is the least code and the least to set
  up.
- **Email contents:** subject "SynapSense: possible seizure, no response on the watch". The
  body has:
  - the event's real time and confidence;
  - "the wearer did not respond to the watch prompt within 15 s";
  - the battery level;
  - optionally the phone's location (`navigator.geolocation`, only if the user turned it on
    in the dashboard settings; §6 says "if enabled");
  - the instructions text;
  - the line "student prototype; this is not an emergency service".
- **Privacy.**
  - The recipient address and the service keys are entered in a dashboard settings panel and
    kept in the browser (`localStorage`).
  - They are never written into the repository or the public website.
- **Reliability limits, to state in the user information:**
  - The email only goes out if the dashboard is open and connected to the watch, and the
    phone or laptop has internet.
  - If the phone was out of range, the device keeps the alert (Level 1) and the email goes
    out when it reconnects, with the original time and a "delayed" note.
  - nRF Connect cannot send email; it still shows the `E` message.
- **Testing.**
  - Use the dashboard's existing demo button, extended to send a test email marked "TEST".
  - Then run an acted seizure with no response on the watch, and check the email arrives
    within 30 s of the start of the jerking.

**nRF Connect** keeps working: every message stays plain text, and writes are plain text too.

**Owner:** C.

### L2-11 Power and efficiency (§8 item 7, battery life)

**Why.** Rubric item 7: "efficiently use the capabilities we discussed in class". The user
information should state a battery life.

**Design.**

1. **Measure first.**
   - Put a USB power meter on the board, or a multimeter in series with the battery.
   - Measure each state: advertising only, connected and idle, connected with the LED
     blinking, recording build vs normal build.
   - Write the numbers in `docs/INTEGRATION.md`. Battery life = 220 mAh ÷ average current.
2. **Sensor FIFO.**
   - The LSM6DS3TR-C has a 4 KB FIFO. Store samples there and wake the acquisition thread on
     a FIFO threshold (for example every 13 samples, 4 times a second) instead of on every
     sample.
   - Timestamps come from the sample count and the measured rate. The sensor's own
     timestamp counter (25 µs steps) can detect gaps.
   - This cuts CPU wake-ups about 13 times, and it means a flash erase or a slow Bluetooth
     operation can no longer cost samples.
   - It is the biggest change to the acquisition code since Level 1. It needs the simulator
     in `tests_independent` extended with a FIFO model, and the full bring-up tests 1–9
     repeated.
3. **Sensor modes.**
   - Test the accelerometer's normal (not high-performance) mode at 52 Hz. It uses less
     current but has more noise.
   - Keep it only if the features (L2-2) on the regression set are unchanged.
4. **Bluetooth.**
   - Longer advertising interval when not connected (500–1000 ms).
   - Longer connection interval when connected (100–200 ms), since messages are rare.
   - ArduinoBLE has calls for both; measure the effect.
5. **LED.**
   - Short pulses (50 ms on in every 220 ms) instead of 50% duty.
   - Optional "alive" blink: green, 20 ms every 30 s.
6. **Main loop.** `loop()` runs every 10 ms for Bluetooth. Try 20–50 ms while no phone is
   connected, and measure.
7. **Microphone** stays off (L2-12).

**Tests.**
- Current measured before and after each step.
- Bring-up tests repeated after the FIFO change.
- The regression set must stay the same.

**Done when** the battery life is measured and in the user information, and the FIFO build
passes bring-up and has run on the wrist for 24 h without a missed sample.

**Owner:** A.

### L2-12 Microphone as optional context (§2)

**Why.** §2: the microphone is "available for optional contextual research, but audio should
not be a primary trigger. It raises privacy concerns and may miss quiet events."

**Design.**

1. Off by default (a compile switch and a runtime setting).
2. When an episode reaches Candidate:
   - power the microphone (`PIN_PDM_PWR`, P1.10);
   - record at 16 kHz with the core's `PDM` library for up to 10 s;
   - compute only a loudness envelope (dB per 100 ms) and the energy share in 300–3,000 Hz
     (voice band).
3. **Throw away the raw audio immediately.** Nothing is stored or sent except two numbers
   per second.
4. **Use as context only.** A loud voice-band burst near the start of the episode (an
   "ictal cry") adds a small bonus to the confidence. It can never start or stop an alert.
5. State it in the user information: what is measured, and that no audio is kept.

**Evidence.** Weak. Audio systems in bedrooms detected most convulsive seizures, but there
are no studies with a microphone on the wrist. This is research, not a feature to promise.

**Cost.** About 0.7 mA while the microphone is on (manufacturer datasheet), only during
candidates.

**Owner:** anyone, after L2-4.

---

## 5. Order of work and milestones

The order follows the research report's priorities: the cheap items the project description
requires come first, then the core strengthening, then the rest.

| Milestone | Contents | Depends on | Owner |
|---|---|---|---|
| M0 | Section 3: recordings, labels, synthetic sequences, replay tool, regression set | Level 1 on the wrist | all |
| M1 | Cheap, required: L2-4 items 2 and 7 (20-of-25 s persistence, same event number for updates); L2-7 (faults, battery); L2-8 (LED prompt, gesture); L2-10 (alarm, email, escalation); L2-9 stage A (event records) | M0 | B, A, C in parallel |
| M2 | Core: L2-1 preprocessing; L2-2 features (without the FFT); L2-3 history, tonic precursor, stillness afterwards; L2-5 rest context; L2-4 fast path | M1 | B (+A) |
| M3 | Brushing: L2-3 slowing (8 s buffer), L2-4 brushing flag and deferred path, L2-6 calibration, tuned on 30+ brushing sessions | M2 and the brushing recordings | B |
| M4 | Optional features: FFT band ratio (L2-2), steps and free-fall (L2-5), confidence fit | M2 | B, A |
| M5 | Power: L2-11 measurement, FIFO, Bluetooth tuning; L2-9 stage B (flash) | M1 | A |
| M6 | L2-12 microphone research | M2 | optional |

M1's three parts (detector, device checks, alert chain) can be built at the same time by
the three of us.

Every milestone ends with:
- `sh verify.sh` passing;
- the regression set no worse;
- the `xiao_hil` self-test passing;
- a wrist test;
- `docs/INTEGRATION.md` updated;
- the website "Testing" tab updated.

---

## 6. Level 3: options after Level 2

Still no new hardware. Each option says which Level 2 work it builds on.

### L3-1 Other seizure types with this board

What the research says is realistic with a wrist motion sensor. Details and sources are in
the report.

| Type | What the wrist sees | Approach | Evidence | Verdict |
|---|---|---|---|---|
| **Tonic seizures** (named in §1 as a secondary target) | Sudden stiffening: posture locks, little movement, fine trembling | Extend the L2-3 precursor check into its own detector: gravity locked for ≥ 10 s + `quiet_tremor` energy + no voluntary movement, mostly while lying. Raise the accelerometer rate to 104 Hz to see the trembling with margin | One wrist study (Larsen 2024): 10 of 10 test seizures, 0.16 false alarms a night, but only 3 patients | Feasible as an experiment; person-specific |
| **Focal motor (clonic) seizures of the arm wearing the watch** (§1 secondary target "if a person-specific pattern can be established") | The same jerking as the clonic phase but weaker, often one arm | Lower intensity scale + the wearer's own template (L2-6) | About 75% sensitivity but 13.4 false alarms a day in one study (Böttcher 2022) | Only with personal calibration and a recorded example |
| **Hypermotor seizures** (often at night) | Large, irregular, flailing movement | Night + lying context (L2-5) + high irregular energy (rhythm low, energy high) for over 10 s | The validated device (NightWatch) sits on the upper arm and adds heart rate | Research-level |
| **Myoclonic clusters** | Short single jerks | Count sharp spikes (`jerk_peak` high, under 300 ms) in a sliding window, for example 5 in 3 min. Report as a "cluster" notice, not an emergency | Little wrist evidence | Experiment; isolated jerks are out of scope |
| **Falls, including atonic drop attacks** | Free-fall, impact, orientation change, stillness | The built-in sensor functions (L2-5) + stillness afterwards → a separate fall alert `F,9` | Wrist fall detection is modest (about 57% of real falls in one study); it cannot say why the person fell | Useful as its own alert and as a precursor (L2-3) |
| Absence, focal non-motor, epileptic spasms (infants), single myoclonic jerks | Little or no wrist movement, or too short | none | The guideline does not recommend wearables for these | Out of scope; say so in the PDF |

Each new type gets its own state in the detector, its own Bluetooth message, and its own
regression entries. None may change the tonic-clonic behaviour.

### L3-2 Machine-learning classification

**Prerequisite.** L2-2 features, the M0 dataset, and ideally the public datasets in 3.1.

**Ladder, simplest first:**

1. **Logistic regression on the L2-2 features.**
   - Used to fit the L2-4 weights (already planned there), then as a separate
     "false-alarm risk" output.
   - Exported as a few lines of C; it is fully explainable.
2. **Small decision tree or random forest** on the same features.
   - Export to C (for example with `m2cgen`, or by hand for a depth-4 tree).
   - Good at rules like "brushing-like if forearm up and `f_dom` 3.5–5.5 Hz and …".
3. **One-class model of the wearer's normal life.**
   - The idea from Kusmakar 2019: learn what this person's everyday movement looks like and
     flag what does not fit. It needs no seizure examples.
   - Train on L2-6 calibration sessions; Poincaré-plot features plus the L2-2 set.
4. **Small 1-D CNN on raw windows.**
   - A recent study (Spahr 2025) reached 96% sensitivity and 0.13 false alarms a day with a
     wrist-accelerometer CNN on real seizures.
   - Run with TensorFlow Lite Micro or an Edge Impulse export. A model of 50–100 KB fits: we
     use 92 KB of 256 KB RAM and 323 KB of 1 MB flash.
   - Needs real seizure data that we do not have, so this stays a design until such data
     exists.

**Rules for any model.**
- **Train on our own data first.** The public datasets have other sample rates and wrist
  placements, so models trained on them must be checked on our recordings.
- **Evaluate leave-one-person-out.**
- **A model may only adjust the confidence.** The L2-4 paths (persistence, the deferred path, the 5-minute rule) stay
  rule-based and always on.
- **Report results as early-stage evidence** (section 7).

### L3-3 Other algorithms worth trying

| Algorithm | What it adds | Where |
|---|---|---|
| Zero-crossing rate per axis | A cheap motion measure. NightWatch alarms when it stays above a threshold for at least 15 s | L2-2 feature |
| Poincaré features of successive intervals | Variability of the rhythm; used by Kusmakar 2019 | L2-2 / L3-2 |
| Wavelet sub-band energies | Resolution that follows the signal's own time scale; good for slowing jerks | L2-2 |
| Harmonic-sum pitch estimate | A more robust jerk rate than the highest FFT peak | L2-2 `f_dom` |
| Hidden Markov model over phases (quiet → tonic → clonic → still) | Scores the whole sequence instead of hand rules | Replaces the L2-3 precursor and after-event checks |
| Accelerometer + gyroscope orientation filter (complementary or Madgwick) | Better posture during movement than gravity alone | L2-1, L2-5 |
| Goertzel filters | Cheaper than an FFT when only 5–10 frequencies are needed | Power optimisation of L2-2 |
| 8 s analysis window alongside the 4 s one | 0.125 Hz resolution and late clonic jerks below 1.5 Hz | L2-3 evolution |

### L3-4 Hardware options already on the board

- **QSPI flash (2 MB).** Needs a driver, since the core has none. Use the nRF52840's QSPI
  peripheral through `nrfx_qspi`, which is in the Nordic SDK under the core. It would allow
  hours of raw data for later analysis.
- **104 or 208 Hz sampling.** Already have the `xiao_rec104` build. Needed for tonic
  trembling (L3-1) and tap detection (L2-8).

---

## 7. Validation and what we can claim

- **Guideline.** The ILAE–IFCN clinical practice guideline (2021) supports wearables only for
  tonic-clonic seizures, and only clinically validated devices.
- **Validation phases.** Studies are graded in phases 0–4 (Beniczky & Ryvlin 2018). A
  phase-3 study needs patients in a hospital monitoring unit with video-EEG, a fixed
  algorithm decided in advance, and enough seizures (the draft benchmark asks for about 30
  seizures from 20 patients).
- **Our evidence is phase 0/1.** That means acted seizures and a few people, which is normal
  for a course prototype. The one-page PDF must say so.
- **What we can claim:**
  - the sensitivity on acted seizures;
  - false alarms per hour of recorded everyday activities;
  - the measured latency;
  - the battery life.
- **What we must not claim.** Clinical sensitivity, or protection from SUDEP. The AES /
  Epilepsy Foundation / Danny Did statement (2026) says there is not enough data for that.
- **Known failure modes** listed in that statement are Bluetooth loss and the device not being
  worn. Both are reported (Level 1 keeps alerts while Bluetooth is down; L2-7 covers not
  worn).

---

## 8. Appendices

### A. Bluetooth protocol, current and planned

All messages are plain text and at most 20 bytes.

| Message | Direction | Meaning | Status |
|---|---|---|---|
| `S,n` | device → phone | State 0–4 | Level 1 |
| `E,seq,ms,score` | device → phone | Suspected seizure | Level 1 |
| `P,seq` | device → phone | Stage-1 prompt shown on the watch (silent, log only) | **Built** (L2-8) |
| `C,seq` | device → phone | Wearer responded on the watch; no alert (silent, log only) | **Built** (L2-8) |
| `D`, `M`, `H`, `U`, `G` lines | device → phone, on the live characteristic `c6b1d0e3-…` | Live values once a second (docs/INTEGRATION.md) | **Built** (L2-10) |
| `X,seq,s` | device → phone | Wearer still for s seconds after event seq | L2-3 / L2-10 |
| `L,seq,s` | device → phone | Episode seq still going after s seconds (every minute; 300 s = 5 minutes) | L2-4 / L2-10 |
| `B,mv,pct,chg` | device → phone, on the live characteristic `c6b1d0e3-…` | Battery voltage, percentage, charging 0/1 (with the live values, every second; measured every 10 s) | **Built** (L2-7, 2026-12-08) |
| `F,code` | device → phone | Fault: 1 sensor, 2 data gap, 4 low battery, 5 clipping at rest | L2-7 |
| `N,w` | device → phone | Worn 1 / not worn 0 | L2-7 (if the experiment works) |
| `T,unix` | phone → device | Set time | L2-9 |
| `CANCEL,seq` | phone → device | Cancel the prompt (optional, off by default) | L2-8 |
| `ACK,seq` | phone → device | Someone is responding | L2-10 |
| `FA,seq` | phone → device | Mark the event as a false alarm (for tuning) | L2-10 |
| `K,start` / `K,get` / `K,clear` | phone → device, on `c6b1d0e2-…` | Start the 15 s first-wear calibration / report it / back to the defaults | **Built** (L2-6, 2026-12-08) |
| `K,run,15` / `K,ok,mg,dps×10,saved` / `K,now,mg,dps×10,stored` / `K,fail,moved\|range\|few` / `K,busy` | device → phone | The calibration's replies | **Built** (L2-6) |
| `K,stop` | phone → device | Mark the end of an activity calibration session | L2-6 (later) |
| config text | phone → device | Detector settings (range-checked) | L2-6 |

The writes go to a new writable characteristic, `c6b1d0e2-…`. The existing read/notify
characteristic `c6b1d0e1-…` is unchanged. The live values (2026-12-08) have their own
read/notify characteristic, `c6b1d0e3-…`, so a line every second never replaces an alert
in a phone app that shows only the latest value.

### B. Main parameters

| Parameter | Level 1 | Level 2 start | Tuned by |
|---|---|---|---|
| Window / hop | 4 s / 1 s | same, plus a 3 min history | none |
| Intensity scale (candidate gate) | 0.2–0.95 g, 30–145 °/s | unchanged (no published seizure amplitudes) | none until real data |
| Candidate score / reset score | 70 / 35 | same | replay |
| Confirmation | 3 s | 20 of 25 s; 10 of 12 s at rest, after a tonic step or with slowing; brushing-like in active context: slowing, stillness afterwards, or 5 min | replay |
| Stillness afterwards | none | starts within 5 s, lasts 20–30 s | replay |
| Rest context | none | under 10% active seconds in the last 15–30 min | replay |
| Re-arm calm | 10 s | same | none |
| Response window (LED prompt) | none | 15 s (5–30 s) | the user |
| Escalation email if no "I'm with them" | none | 2 min | the user |
| Episode history | none | 180 s | none |
| Precursor look-back | none | 60 s | replay |
| Night hours | none | 22:00–07:00 | the user |

### C. Resource budget (estimates)

| Item | RAM | Flash | CPU per second |
|---|---|---|---|
| Level 1 today | 92 KB | 323 KB | well under 1 ms |
| L2-1 + L2-2 (features, FFT) | +17 KB | +8 KB | about 3 ms |
| L2-3 (history) | +6 KB | +3 KB | under 0.1 ms |
| L2-9 stage A (4 events in .noinit) | +25 KB | small | 0 |
| L2-9 stage B (flash ring) | small | 64 KB reserved | page writes after alerts only |
| L3-2 CNN (if ever) | +50–100 KB | +50–100 KB | 5–20 ms |

Even with every item, RAM stays below about 60% of 256 KB and CPU below 3%.

### D. Test matrix

| Item | Host | Independent suite | Replay | HIL | Board | Wrist |
|---|---|---|---|---|---|---|
| L2-1 | ✓ | | ✓ | | | |
| L2-2 | ✓ | ✓ (vs Python) | ✓ | | timing | |
| L2-3 | ✓ | | ✓ | | | |
| L2-4 | ✓ | ✓ (characterisation re-run) | ✓ | ✓ | | ✓ |
| L2-5 | ✓ | | ✓ | | steps, free-fall | ✓ |
| L2-6 | ✓ | | ✓ (held-out sessions) | | flash | ✓ |
| L2-7 | ✓ | | removal experiment | | battery, faults | |
| L2-8 | ✓ | ✓ (protocol) | gesture false triggers | ✓ | all 3 routes | ✓ |
| L2-9 | ✓ | | | | reset survival | |
| L2-10 | | ✓ (dashboard parity) | | | | ✓ |
| L2-11 | | ✓ (FIFO simulator) | ✓ | ✓ | current, bring-up 1–9 | 24 h |
| L2-12 | ✓ | | | | power | |

### E. Board facts this plan relies on

All of these were checked in the board package (`framework-arduino-mbed`, variant
`SEEED_XIAO_NRF52840_SENSE`) on 2026-12-07.

| Function | Pin / fact |
|---|---|
| RGB LED | red P0.26, green P0.30, blue P0.06 (`LEDR`, `LEDG`, `LEDB`) |
| Battery voltage | P0.31 (`PIN_VBAT`, analogue input), divider enabled by P0.14 (`PIN_VBAT_ENABLE`) |
| Charging status | P0.17 (`~CHG`, low while charging); charge current select P0.13 (`HICHG`) |
| Motion sensor | power P1.08, I2C P0.07 / P0.27, **INT1 only** on P0.11 (no INT2 wired) |
| Microphone | power P1.10, clock P1.00, data P0.16; `PDM` library included in the core |
| External flash | P25Q16H 2 MB on QSPI. The core defines its pins, but no QSPI flash driver is compiled in |
| Internal flash | `COMPONENT_FLASHIAP` and `DEVICE_FLASH` enabled: `mbed::FlashIAP` is usable |
| Other | `DEVICE_ANALOGIN`, `DEVICE_PWMOUT`, `DEVICE_LPTICKER`, `DEVICE_SLEEP` enabled |

Still to confirm against ST's datasheet and drivers before coding:
- the LSM6DS3TR-C FIFO size (4 KB);
- the pedometer, free-fall, wake-up and tap register bits;
- the tap function's recommended data rate.
