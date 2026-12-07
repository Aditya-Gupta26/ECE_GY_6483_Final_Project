# Task B detection draft

Select the `xiao_detect` PlatformIO environment for live detection. The firmware
uses A's 52 Hz acquisition, reads the latest 4-second window once per second,
and writes one JSON status line per update over USB serial at 115200 baud.
The existing `xiao` environment continues to record CSV.

```json
{"newEvent":true,"state":"Alert","score":92,"valid":true,"t":24082}
```

`t` (added 2026-12-07) is the IMU time in ms at which the detector ran, so a recording can
be replayed with exactly the same windows (`tools/replay/replay_detector --times-from-board`).

C can use `Detector::update` from `include/motion_detector.h` directly when
integrating BLE. Keep one detector instance and consume each result once.
`newEvent` is true only on entry to Alert. The score is an integer from 0 to
100. If `valid` is false, show a data-quality or warm-up status; ignore the
score. Gaps, a stale window or a sensor fault invalidate the update (clipped samples
no longer do: see the revision below).

The detector evaluates acceleration, angular velocity and repetition using
autocorrelation. A high match must persist before alerting. Cooldown remains
active until both its timer has elapsed and motion subsides. These draft
thresholds target the supplied synthetic examples and require evaluation with
recorded wrist data. Repetitive activities can cause false positives, and
events with limited wrist movement may be missed.

## Replay the supplied synthetic recordings

Run from the project root with a desktop C++ compiler:

```sh
c++ -std=c++14 -Iinclude -Ilib/imu_core/src host_tests/test_motion_detector.cpp src/motion_detector.cpp lib/imu_core/src/sample_checks.cpp lib/imu_core/src/imu_sample.cpp lib/imu_core/src/features.cpp lib/imu_core/src/seizure_model.cpp -o motion-test
./motion-test data/synthetic/*.csv
```

Expected event counts are one for the synthetic target and zero for the
rest, walking, brushing, and clapping recordings.

## Revision on the Integrations branch (2026-12-05)

An independent characterisation of this detector (`tests_independent/detector`, run by
`sh tests_independent/run_all.sh`) found cases where it disagreed with the project
brief. The interface (`Detector::update`, `Result`) is unchanged; the behaviour changed
as follows:

| Change | Why (brief, section 4-5) | Effect in the characterisation |
|---|---|---|
| Rhythm counts only autocorrelation **peaks** at lags of 1/6-2/3 s (1.5-6 Hz) | "characteristic frequency, periodicity": slow, smooth motion correlated at every short lag and scored as rhythmic | slow arm motion (0.6-0.8 Hz, from 0.25 g) no longer alerts |
| Intensity = the lower of the whole 4 s and the **newest second** | "persistence ... reject brief ordinary movements": a short burst stayed a "match" for as long as it was inside the 4 s window | a burst must last about 3.5-4 s to alert (was 0.75-1 s); shaking water off the hands no longer alerts |
| Candidate must persist **3 s** (was 2 s) | as above | onset to alert: 4.1 s for the tonic-clonic example (was 3.1 s), 6.5 s for the weak one |
| Cooldown ends after the score stayed valid and <= 35 for **10 s** (was: once, after 3 s) | "avoid sending repeated alerts for one continuous event" | intermittent shaking gives one event per episode (was 2-3) |
| Clipped samples keep the window valid | "identify ... saturated samples"; "report device faults separately from seizure alerts": the most violent shaking was reported as a fault | clipped strong shaking scores >= 70 |
| A newest sample up to 250 ms after `nowMs` counts as fresh | a sample stored between reading the clock and copying the window made the window "stale" | no false data-quality fault |

Still true, and to be settled with recorded wrist data: continuous vigorous brushing and
whisking alert (motion indistinguishable by these features); motion below 1.5 Hz never
alerts (by design, to ignore walking and running arm swing). The synthetic replay above
still gives one event for the target and none for the others.
