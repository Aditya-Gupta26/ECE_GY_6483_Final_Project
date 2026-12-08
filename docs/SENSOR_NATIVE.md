# What the IMU does natively, and what we code

Rule: if the LSM6DS3TR-C does something in hardware, we use it and don't code it again.

**Sources.**
- ST's official driver, `lsm6ds3tr-c_reg.h`. The independent test suite downloads it, and
  `tests_independent/regs/check_regs.py` checks every register constant in our
  `lib/imu_core/src/lsm6_regs.h` against it, for the XIAO's LSM6DS3TR-C and for the course
  board's LSM6DSL.
- ST application note AN5130 (Rev 1), read in full for the 2026-12-08 fix below.
- Audit date: 2026-12-07; corrected on 2026-12-08 after the first test on the wrist.

| What we need | Native? | Decision |
|---|---|---|
| Data-ready interrupt | Yes (INT1, latched) | Native, since Level 1 |
| Removing the gyroscope's zero-rate offset (§4.2 "remove sensor bias") | **Yes**: digital high-pass filter, `CTRL7_G` HP_EN_G, cut-off 16 mHz | **Native since 2026-12-07.** The software bias estimator (`GyroBias`) was deleted |
| Free-fall (falls, ROADMAP L2-5 / L3-1) | **Yes**: `FREE_FALL`, below 312 mg for 6 samples (115 ms) | **Native.** The roadmap's software rule (\|a\| < 0.5 g then > 3 g) was dropped |
| Impacts | **Yes**: the wake-up function. It compares the slope (a(t) − a(t−1)) / 2 on each axis (AN5130 §3.7.1) with `WAKE_UP_THS` × (16 g / 64): code 6 = a 1.5 g slope = **a 3 g change between samples** | **Native.** (Until 2026-12-08 the code was 12, which is a 6 g change: the halving had been missed) |
| Orientation changes, coarse posture | **Yes**: 6D orientation (60° threshold) | **Native**. Since 2026-12-08 also the position for the wearer's flip gesture (two-stage alert, `lib/imu_core/src/flip_gesture.h`): face up / face down from `D6D_SRC`, read with every sample; only "held still" (gyro under 30 °/s for 0.5 s) and the sequence are code. The position is taken from every read (the newest non-zero bits), not only when the orientation flag rises |
| A tilt of the wrist (the "posture step" of a tonic phase, L2-3) | **Yes**: the tilt function, about 35° | **Native** |
| Steps (walking context, L2-5) | **Yes**: pedometer, `STEP_COUNTER` | **Native**, but on the wrist it is not a walking signal yet: it counted 8 "steps" for taps on a table and none for stepping on the spot (see the board check below) |
| Reading those events | Free-fall, wake-up and 6D share one block with `STATUS_REG`; the tilt flag is in `FUNC_SRC1` | Every sample: the 1-byte status read became a 4-byte read (`WAKE_UP_SRC`..`STATUS_REG`), plus a 1-byte read of `FUNC_SRC1` (the tilt flag lasts only 1/26 s). The step count is read once a second. Counted in `ImuStatus` and printed in every `# status` line |
| Stillness over 1 s (a model input) | The inactivity function exists, but every mode **drops the accelerometer to 12.5 Hz** (ST: `XL_12Hz5_GY_*`), and its duration counts in steps of 512 samples (about 9.8 s) | **Software** (`features.still`): the native function would break 52 Hz monitoring and can't express 1 s |
| Long stillness (after a seizure, device removed) | As above | Software, for the same reason |
| Wrist tilt ("raised to look at the watch") | Yes (`A_WRIST_TILT_*`, embedded register bank) | Not yet. A candidate for the "forearm raised" brushing cue (L2-4); to be measured before use |
| Double tap | Yes | Not used: a clonic jerk could look like a tap and cancel a real seizure (ROADMAP L2-8) |
| FIFO and the sensor's own timestamp | Yes | To use with the power work (ROADMAP L2-11) |
| Accelerometer offset calibration | Yes: user offset registers `X/Y/Z_OFS_USR` | Not used yet: the first-wear calibration (2026-12-08) is one still pose, which cannot separate a per-axis offset from a slight tilt; it corrects only the magnitude reference of the stillness check. The registers need a several-pose calibration (ROADMAP L2-1 item 2) |
| Significant motion | Yes | Not needed yet; a candidate for power saving |
| Energy, rhythm, jerk timing, the seizure model | **No**: this chip has no machine-learning core or finite-state machine (newer ST chips such as the LSM6DSOX do) | Software, necessarily (`features.cpp`, `seizure_model.cpp`) |
| Clipping, frozen sensor, stalls, gaps | No | Software (Level 1) |

**Interrupt pin, and why the flags are counted on their rising edge.** Only INT1 is wired
on the XIAO, and it carries data-ready, so the built-in functions are not routed to a pin.
Then their flags are **not latched**, whatever `TAP_CFG` LIR says: for free-fall, wake-up
and 6D, AN5130 states that if latched mode is enabled but the signal is not driven to
the interrupt pins, "the latch feature does not take effect"; for tilt, that the flag
"is pulsed, with a fixed duration of 1/26 Hz". So each flag is up for as long as its
event lasts:

| Flag | Up for | Read |
|---|---|---|
| Free-fall (`FF_IA`) | the whole fall (about 0.2 s for a 20 cm drop) | every sample |
| Wake-up (`WU_IA`) | every sample whose slope is over the threshold | every sample |
| 6D (`D6D_IA`) | one sample | every sample |
| Tilt (`TILT_IA`) | 1/26 s = 38 ms | every sample (19 ms) |

The firmware counts **one event when a flag that was down at the previous read is up**
(`count_builtin_events` in `src/imu_acquisition.cpp`). LIR is now off (0x80): it did
nothing without a pin.

**The bug this replaced (found on the wrist, 2026-12-08).** The first version assumed the
flags were latched until read. It counted every read that saw a flag up, and read the
tilt flag once a second. On the simulated sensor, now written from AN5130, that version
counts **11 free-falls for one 20 cm drop, 4 impacts for 2, and 0 tilts for 2**. On the
wrist it counted 1 tilt during 4 palm turns and 2 forearm raises. Orientation happened to
be right (its flag lasts exactly one sample). The seizure detector does not use these
counters, so no detector result changed.

**Configuration** (`src/lsm6.cpp`, each value written and read back):

| Register | Value | What it sets |
|---|---|---|
| `CTRL7_G` | 0x40 | Gyro high-pass filter, 16 mHz |
| `TAP_CFG` | 0x80 | Functions on (no latch: it needs a pin) |
| `TAP_THS_6D` | 0x40 | 6D threshold 60° |
| `WAKE_UP_THS` | 6 | Slope 1.5 g = a 3 g change between samples |
| `WAKE_UP_DUR` | 0x00 | |
| `FREE_FALL` | 0x33 | 312 mg, 6 samples |
| `CTRL10_C` | 0x1C | Embedded functions, tilt, pedometer |

**Tests.**
- `check_regs.py`: every constant against ST's definitions for both chips.
- `test_lsm6.cpp`: the values after configuration, written out from the datasheet, and
  nothing routed to a pin (`MD1_CFG`, `MD2_CFG` = 0).
- `test_acquisition.cpp` `builtin` scenario: the simulated sensor (`lsm6_sim.cpp`
  `raise_flag`) holds each flag up for as long as AN5130 says, and latches only when LIR
  is set and the event is routed to a pin. A 0.2 s free-fall, two 2-sample impacts, a
  1-sample orientation change and two 38 ms tilts are each counted exactly once, while
  every sample is still delivered and none is missed. The previous firmware fails it
  (11, 4 and 0, above); so do counting every read, not reading the tilt flag every
  sample, and ignoring the orientation flag.

**Board check (2026-12-08, on the wrist).** Two recordings in `data/recordings/`
(`2026-12-08_wrist_native_functions_1` with the old counting, `_2` after the fix); the
impact and free-fall counts are compared with what the raw samples predict (the slope
rule and the free-fall rule above, applied to the recorded data):

| Function | What was done | Counted | Verdict |
|---|---|---|---|
| Orientation (6D) | 4 palm turns (palm down → up → down, twice) | 8, and 7 in the retest | Right: a 180° turn usually passes through a side-on position (2 changes), a quick one can go straight across (1) |
| Tilt | 4 palm turns, 2 watch-check raises (about 60°), taps | **18** after the fix (1 before, for similar movements) | Right in kind: every count came with a movement, none in 35 s of rest. ST does not give enough detail to predict the exact number (each event resets the reference, so a 180° turn can count several times) |
| Impacts | Knocks and taps of the wrist on a table | 0 | Right: the largest change between samples was 2.4 g (knocks) and 1.5 g (taps), under 3 g; the raw data predicts 0. **A count has not yet been seen on the board** |
| Free-fall | Not done (the drop was optional) | 0 | The raw data predicts 0. **Not yet seen on the board** |
| Steps | 20 steps on the spot, arm hanging, USB cable attached | 0 | As ST's minimum threshold predicts: the steps moved the wrist about 0.1 g, under the default 256 mg. Real walking needs the battery |
| Steps | Taps on a table (4 peaks over 1.4 g, with rebounds) | **8** | A false count: the pedometer took the taps for steps once its 7-step debounce was met |

In both recordings every sample arrived (52.63 Hz, 0 missed, 0 I2C errors, with the extra
read per sample), the detector never left Monitoring (highest score 36, during the knocks
and taps), and the replay matches the board decision by decision (`docs/EVALUATION.md`).

**Still to check on the board:** a free-fall (a 20–30 cm drop onto a pillow should count
exactly 1), an impact over 3 g (for example the board dropped onto a book), and steps
during real walking.
