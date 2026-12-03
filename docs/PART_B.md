# Task B detection draft

Select the `xiao_detect` PlatformIO environment for live detection. The firmware
uses A's 52 Hz acquisition, reads the latest 4-second window once per second,
and writes one JSON status line per update over USB serial at 115200 baud.
The existing `xiao` environment continues to record CSV.

```json
{"newEvent":true,"state":"Alert","score":92,"valid":true}
```

C can use `Detector::update` from `include/motion_detector.h` directly when
integrating BLE. Keep one detector instance and consume each result once.
`newEvent` is true only on entry to Alert. The score is an integer from 0 to
100. If `valid` is false, show a data-quality or warm-up status; ignore the
score. Saturation, gaps, a stale window or a sensor fault invalidate the update.

The detector evaluates acceleration, angular velocity and repetition using
autocorrelation. A high match must persist before alerting. Cooldown remains
active until both its timer has elapsed and motion subsides. These draft
thresholds target the supplied synthetic examples and require evaluation with
recorded wrist data. Repetitive activities can cause false positives, and
events with limited wrist movement may be missed.

## Replay the supplied synthetic recordings

Run from the project root with a desktop C++ compiler:

```sh
c++ -std=c++14 -Iinclude -Ilib/imu_core/src host_tests/test_motion_detector.cpp src/motion_detector.cpp lib/imu_core/src/sample_checks.cpp lib/imu_core/src/imu_sample.cpp -o motion-test
./motion-test data/synthetic/*.csv
```

Expected event counts are one for the synthetic target and zero for the
rest, walking, brushing, and clapping recordings.
