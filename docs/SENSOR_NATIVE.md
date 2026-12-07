# What the IMU does natively, and what we code

Rule: if the LSM6DS3TR-C does something in hardware, we use it and don't code it again.

**Sources.**
- ST's official driver, `lsm6ds3tr-c_reg.h`. The independent test suite downloads it, and
  `tests_independent/regs/check_regs.py` checks every register constant in our
  `lib/imu_core/src/lsm6_regs.h` against it, for the XIAO's LSM6DS3TR-C and for the course
  board's LSM6DSL.
- ST application note AN5130.
- Audit date: 2026-12-07.

| What we need | Native? | Decision |
|---|---|---|
| Data-ready interrupt | Yes (INT1, latched) | Native, since Level 1 |
| Removing the gyroscope's zero-rate offset (§4.2 "remove sensor bias") | **Yes**: digital high-pass filter, `CTRL7_G` HP_EN_G, cut-off 16 mHz | **Native since 2026-12-07.** The software bias estimator (`GyroBias`) was deleted |
| Free-fall (falls, ROADMAP L2-5 / L3-1) | **Yes**: `FREE_FALL`, below 312 mg for 6 samples (115 ms) | **Native.** The roadmap's software rule (\|a\| < 0.5 g then > 3 g) was dropped |
| Impacts | **Yes**: the wake-up function, `WAKE_UP_THS` = 12 × (16 g / 64) = a 3 g change between samples | **Native** |
| Orientation changes, coarse posture | **Yes**: 6D orientation (60° threshold) | **Native** |
| A tilt of the wrist (the "posture step" of a tonic phase, L2-3) | **Yes**: the tilt function, about 35° | **Native** |
| Steps (walking context, L2-5) | **Yes**: pedometer, `STEP_COUNTER` | **Native** |
| Reading those events | They share one block with `STATUS_REG` | The 1-byte status read became a 4-byte read (`WAKE_UP_SRC`..`STATUS_REG`): **no extra I2C transaction**. Pedometer and tilt are read once a second. Counted in `ImuStatus` and printed in every `# status` line |
| Stillness over 1 s (a model input) | The inactivity function exists, but every mode **drops the accelerometer to 12.5 Hz** (ST: `XL_12Hz5_GY_*`), and its duration counts in steps of 512 samples (about 9.8 s) | **Software** (`features.still`): the native function would break 52 Hz monitoring and can't express 1 s |
| Long stillness (after a seizure, device removed) | As above | Software, for the same reason |
| Wrist tilt ("raised to look at the watch") | Yes (`A_WRIST_TILT_*`, embedded register bank) | Not yet. A candidate for the "forearm raised" brushing cue (L2-4); to be measured before use |
| Double tap | Yes | Not used: a clonic jerk could look like a tap and cancel a real seizure (ROADMAP L2-8) |
| FIFO and the sensor's own timestamp | Yes | To use with the power work (ROADMAP L2-11) |
| Accelerometer offset calibration | Yes: user offset registers `X/Y/Z_OFS_USR` | To use with calibration (ROADMAP L2-1 item 2) instead of a software correction |
| Significant motion | Yes | Not needed yet; a candidate for power saving |
| Energy, rhythm, jerk timing, the seizure model | **No**: this chip has no machine-learning core or finite-state machine (newer ST chips such as the LSM6DSOX do) | Software, necessarily (`features.cpp`, `seizure_model.cpp`) |
| Clipping, frozen sensor, stalls, gaps | No | Software (Level 1) |

**Interrupt pin.** Only INT1 is wired on the XIAO, and it carries data-ready. The built-in
functions' flags are latched (`TAP_CFG` LIR) and polled with the status read, so no event
is lost between samples and INT1 keeps one meaning.

**Configuration** (`src/lsm6.cpp`, each value written and read back):

| Register | Value | What it sets |
|---|---|---|
| `CTRL7_G` | 0x40 | Gyro high-pass filter, 16 mHz |
| `TAP_CFG` | 0x81 | Functions on, flags latched |
| `TAP_THS_6D` | 0x40 | 6D threshold 60° |
| `WAKE_UP_THS` | 12 | 3 g |
| `WAKE_UP_DUR` | 0x00 | |
| `FREE_FALL` | 0x33 | 312 mg, 6 samples |
| `CTRL10_C` | 0x1C | Embedded functions, tilt, pedometer |

**Tests.**
- `check_regs.py`: every constant against ST's definitions for both chips.
- `test_lsm6.cpp`: the values after configuration, written out from the datasheet.
- `test_acquisition.cpp` `builtin` scenario: a free-fall, two impacts, an orientation
  change, a tilt and a step count are each counted exactly once, while every sample is
  still delivered and none is missed. Ignoring the flags fails it.

**Not yet checked on the board.** Free-fall, impacts, orientation, tilt and steps were
tested on the simulator only.
