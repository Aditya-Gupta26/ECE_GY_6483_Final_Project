# Task A interface: IMU data for B and C

Everything you need is in [`include/imu_acquisition.h`](../include/imu_acquisition.h).
Task A starts the IMU and keeps the **last 10 seconds** of samples in memory. You copy
what you need; you never talk to the sensor yourself.

## The sample

```cpp
typedef struct {
    uint32_t t_ms;     // ms since boot, taken right after the data-ready interrupt
    int16_t  acc[3];   // accelerometer x, y, z in counts
    int16_t  gyro[3];  // gyroscope x, y, z in counts
} ImuSample;           // 16 bytes
```

Values are **raw counts**. Convert with the constants in `imu_config.h`:

| Quantity | Conversion | Range |
|---|---|---|
| acceleration [g] | `acc[i] * imu::kAccGPerLsb` (0.000488) | ±16 g |
| angular rate [dps] | `gyro[i] * imu::kGyroDpsPerLsb` (0.070) | ±2000 dps |

At rest, the axis pointing **up** reads about +1 g (the accelerometer measures the
table pushing back against gravity).

### Axis directions on the XIAO (measured 2026-11-30, bring-up test 4)

Board flat, chip side up, USB-C connector pointing toward you:

| Axis | Points |
|---|---|
| +X | away from you: along the long side, away from the USB-C connector |
| +Y | to your left |
| +Z | up, out of the chip side |

Right-handed (X × Y = Z), as checked by a prediction. In the enclosure the board's long
axis (USB end) runs across the wrist and its short axis along the forearm
(`enclosure/README.md`), so on the wrist **X is across the wrist, Y is along the
forearm, Z points out of the back of the wrist** (if the chip side faces away from the
skin). Which way along the forearm +Y points depends on how the case is strapped on:
note it when recording.

Measured at rest on the first board: accelerometer noise about 0.001 g (2 counts);
**gyro zero-rate offsets x ≈ +0.6, y ≈ −1.8, z ≈ +2.3 dps**, steady across positions
(subtract them, or estimate them during a still period); measured sample rate
52.64 Hz (the sensor's clock is about 1.2% fast). Vigorous hand shaking (test 6):
dominant frequency 4.7 Hz, peaks 5.4 g and 759 dps, 94–99.6% of the energy below 10 Hz.

## Settings (`lib/imu_core/src/imu_config.h`)

| Constant | Value at 52 Hz | Meaning |
|---|---|---|
| `imu::kOdrHz` | 52 | samples per second (104 in the `xiao_rec104` build) |
| `imu::kRingLen` | 520 | samples kept (10 s) |
| `imu::kWindowLen` | 208 | suggested detection window (4 s) |
| `imu::kHopSeconds` | 1 | suggested time between windows (consecutive windows overlap by 3 s) |

Window and hop are suggestions for B. The ring holds up to 10 s, so any window up to
10 s works.

## For B: getting a window

```cpp
#include "mbed.h"
#include "imu_acquisition.h"

static ImuSample s_window[imu::kWindowLen];   // static: 3.3 KB, kept off the thread stack

void detection_task()
{
    while (true) {
        rtos::ThisThread::sleep_for(std::chrono::seconds(imu::kHopSeconds));
        uint32_t n = imu_get_latest(s_window, imu::kWindowLen);
        if (n < imu::kWindowLen) continue;    // the first 4 s after boot

        // s_window[0] is the oldest sample, s_window[n - 1] the newest.
        // Compute features on this private copy; Task A keeps acquiring meanwhile.
        float ax = s_window[0].acc[0] * imu::kAccGPerLsb;   // g
        (void)ax;
    }
}
```

Rules:

- **Copy, then compute.** `imu_get_latest()` holds the lock only while copying
  (tens of microseconds). Do all the maths on your copy.
- **Never call from an ISR**: the copy takes a mutex (Lecture 11).
- **Use the timestamps.** Consecutive samples are about 19.2 ms apart at 52 Hz. A
  bigger gap means samples were lost (for example while the sensor was being
  re-initialised). For frequency estimates, use the measured rate
  (`imu_get_status().rate_millihz / 1000.0`) rather than assuming exactly 52 Hz; the
  sensor's clock can be off by a few percent.
- **Skip bad windows.** If a window contains a gap or clipped values, judge it as
  "low quality" instead of as a seizure / no seizure. The project brief lists sensor
  artifacts as a cause of false alarms.

## For C: device health

```cpp
ImuStatus st = imu_get_status();   // a snapshot; thread-safe, not from an ISR
```

| Field | Meaning | Suggested use |
|---|---|---|
| `sensor_ok` | IMU found and configured | **false = device fault**: report it, separately from seizure alerts |
| `samples_missed` | samples lost (from timestamp gaps) | report if it keeps growing |
| `samples_saturated` | samples with a clipped axis | information |
| `samples_polled` | samples read by the fallback check because their interrupt never came | should stay near 0 |
| `stalls`, `recoveries`, `frozen_events` | fault history | information / diagnostics |
| `i2c_errors` | failed I2C reads during normal acquisition (not during recovery) | diagnostics |
| `rate_millihz` | measured sample rate (52000 = 52.000 Hz) | sanity check |
| `who_am_i`, `i2c_addr7` | what answered on I2C (0x6A expected) | diagnostics |

While `sensor_ok` is false, Task A keeps re-initialising the sensor in the background:
immediately, then after 200 ms, 1 s, and every 5 s after that. If six attempts in a row
fail and the sensor had worked earlier since boot, the board resets itself once (start-up
then power-cycles the IMU cleanly). The next recording header then shows
`reset_cause=software`.

## Printing debug messages

Use `console_printf()` from [`include/console.h`](../include/console.h), not `printf()`:

```cpp
#include "console.h"
console_printf("window %lu: energy %ld", (unsigned long)k, (long)energy);
// prints "# window 12: energy 3400" as its own line
```

- On the XIAO, `printf()` does not reach the USB port at all.
- The recorder streams CSV over the same port. `console_printf()` takes the same lock,
  so your line never lands in the middle of a CSV line, and the `# ` prefix makes the
  recording tools skip it.
- It can block while a computer is connected but not reading, so keep it out of
  time-critical code, and never call it from an ISR.
- Floating-point formatting (`%f`) is switched off on the XIAO's core: print integers
  (for example milli-g) instead.

## Threads and priorities

| Thread | Priority | Period |
|---|---|---|
| IMU acquisition (Task A) | `osPriorityHigh` | every sample (19.2 ms) |
| Alerts / BLE (C), suggested | `osPriorityAboveNormal` | on events |
| Detection (B), suggested | `osPriorityNormal` | 1 s |
| Recorder (Task A, CSV over USB) | `osPriorityBelowNormal` | background |

The shortest period gets the highest priority (rate-monotonic, Lecture 10), so
acquisition is never delayed by detection or printing (Recitation 7). Mbed threads get a
4 KB stack by default; keep big arrays `static`.

The recorder is switched on by `SYNAPSENSE_RECORDER=1` in `platformio.ini`. It streams
every sample over USB as CSV, which is what B's recordings are made with.


## Added 2026-12-07: the IMU's built-in functions

`ImuStatus` gained these counters, read from the chip's own detectors (`docs/SENSOR_NATIVE.md`):
- `free_falls`, `impacts` (a change of more than 3 g between samples), `orientation_changes`;
- `orientation`, the last 6D position;
- `tilts`, and `steps` (the pedometer, 16 bits, restarting after a recovery).

They are printed at the end of every `# status` line.

**Added 2026-12-08:** `gestures`, the completed flip gestures (the wearer's answer in the
two-stage alert, `lib/imu_core/src/flip_gesture.h`), also at the end of the status line;
`orientation` is now the current 6D position from every read (0 until the chip has
reported one), not only the position at the last change.

**Corrected 2026-12-08** (first test on the wrist): each counter now counts events, not
reads. Before, one fall could add about 11 to `free_falls` and most tilts were missed,
because the chip's flags are not latched on this board (`docs/SENSOR_NATIVE.md`). The
impact threshold is now a true 3 g change (it was 6 g).

The gyroscope readings are now high-pass filtered by the chip (16 mHz), so its zero-rate
offset no longer shows: a gyro at rest reads close to 0 deg/s.
