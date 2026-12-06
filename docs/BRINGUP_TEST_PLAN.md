# Bring-up test plan: first day with the XIAO

Each test checks one thing and has a clear pass condition. Do them in order: each relies
on the ones before (Lecture 12: unit → subsystem → integration). Note results in the
table at the end.

**You need:** the XIAO nRF52840 **Sense** (the one with the IMU), a USB-C cable that
carries data, this repository, PlatformIO.

**If an upload fails** because the board isn't found: press the XIAO's reset button
twice quickly. That starts the bootloader; then upload again.

**What the output looks like:**

```
# synapsense-imu-csv v1
# board=xiao-nrf52840-sense odr_hz=52 acc_ug_per_lsb=488 gyro_mdps_per_lsb=70 reset_cause=... imu_ok=1
# columns=t_ms,ax,ay,az,gx,gy,gz
# status t_ms=... ok=1 addr=0x6a who=0x6a total=... missed=0 saturated=0 i2c_errors=0 stalls=0 ...
21345,15,-8,2047,3,-1,2          <- one line per sample: time, accel x y z, gyro x y z (raw counts)
```

A status line appears every 5 seconds. Accelerometer counts × 0.000488 = g;
gyroscope counts × 0.070 = degrees per second.

---

## Test 1: build and upload

```sh
pio run -e xiao -t upload
```

**Pass:** the output contains `Device programmed.` Don't trust the `SUCCESS` line at the
end: PlatformIO prints it even when the upload itself failed (for example with
`No data received on serial port`).

**First upload onto a new board:** the factory program doesn't react to the automatic
"restart into bootloader" request, so the first upload fails that way. Press the reset
button twice quickly (the board appears as `XIAO-SENSE` drive / USB ID `2886:0045`),
then upload again. From then on our firmware handles the restart itself.

(Measured 2026-11-30: the first board answered with USB ID `2886:8045`, "Seeed XIAO
nRF52840 Sense".)

## Test 2: the IMU is found

```sh
pio device monitor -e xiao
```

**Pass:** the header says `imu_ok=1`, and the status line says `ok=1 addr=0x6a who=0x6a`.

If not:
- `who=0x0`: nothing answered on I2C. Suspect the IMU power-up (P1.08) or the I2C pins.
  Copy the first 20 lines of output for review.
- `who=` some other value: a different IMU chip than expected. Note the value.
- `addr=0x6b`: the IMU is on the other address. That's fine; the code handles it.

## Test 3: data rate and interrupts

Let it run for at least 60 s, then read the latest status line.

**Pass:**
- `rate_mhz` between 50440 and 53560 (52 Hz ± 3%).
- `total` grows by about 260 between status lines (52 per second × 5 s).
- `int1_pulses` minus `total` stays the same from one status line to the next
  (every interrupt gives exactly one sample).
- `spurious=0`, `gyro_late=0` and `polled=0` (or each stays at a small, fixed number).

If `gyro_late` keeps growing, the accelerometer and gyroscope are not producing data in
lockstep: note it, it changes one setting in `lsm6.cpp`.

If `polled` keeps growing, data-ready interrupts are being missed. Data still flows,
because the fallback check reads those samples, but note how fast it grows.

## Test 4: gravity and axis directions

Put the board flat, component side up, and keep it still.

```sh
pio device monitor -e xiao > rest.csv        # wait 30 s, then Ctrl+C
python3 tools/check_recording.py rest.csv --rest
```

**Pass:** `RESULT: PASS`, and `|acc|` is about 1.0 g.

Then hold the board still in each of these positions for 10 s (one recording each, or
watch the live numbers) and write down which axis reads about +1 g (about +2049 counts)
and which -1 g:

| Position | Axis near +1 g | Axis near -1 g |
|---|---|---|
| Flat, component side up | | |
| Upright, USB-C connector pointing up (cable out of the top), chips facing you | | |
| Standing on a long edge (a row of pin pads on the table), chips facing you, USB-C pointing right | | |

(First board, 2026-11-30: flat → +Z; USB-C up → −X; on edge → −Y. See the axis table
in `docs/INTERFACE.md`.)

Also note the gyroscope means at rest (the zero-rate offsets) from the checker report.
Add the axis table to `docs/INTERFACE.md`.

## Test 5: no missed samples for 10 minutes

Record 10 minutes while moving the board gently now and then.

```sh
pio device monitor -e xiao > ten_min.csv      # 10 min, then Ctrl+C
python3 tools/check_recording.py ten_min.csv --max-missed 0
```

**Pass:** `RESULT: PASS`. In the last status line, `missed=0` and `recorder_skipped=0`.

## Test 6: clipping

Record 10 s while shaking the board as hard as you safely can.

**Pass:** the checker shows `clipped samples 0`. Note the largest acceleration and
rotation rate it reports. If there is clipping, keep the file and tell B.

## Test 7: live plots (Teleplot, Recitation 6)

```sh
pio run -e xiao_teleplot -t upload
```

Open Teleplot in VS Code and connect to the board's port at 115200.

**Pass:** six live traces (`ax_mg` ... `gz_mdps`). Tilting the board moves one
accelerometer trace between about -1000 and +1000 mg; rotating it moves the gyro traces.

## Test 8: recovery from a sensor fault

```sh
pio run -e xiao_test_powercut -t upload
pio device monitor -e xiao_test_powercut
```

This build switches the IMU's power off 20 s after start and back on 2 s later.

Expected timeline (seconds after start): power off at 20, fault detected about 0.1 s
later, then re-initialisation attempts with 200 ms, 1 s, 5 s between them. Measured on
the first board: each failed attempt itself takes about 0.5 s while the IMU is unpowered
(its I2C transactions time out rather than failing instantly), so the third attempt
started after the power returned at ~22.3 s and succeeded; data resumed at 23.0 s.

**Pass:**
- Around 20 s, status shows `ok=0` and `stalls=1`; `recoveries` rises. `i2c_errors`
  goes up by a few (failed reads just before the fault is declared) and then stays put,
  because failures during re-initialisation are counted in `recoveries`.
  The board keeps printing status lines; nothing crashes.
- Within a few seconds of the power returning, status shows `ok=1` again and samples
  flow again.
- `missed` jumps by the length of the outage (about 52 per second of gap): the outage
  is counted, not hidden.

If `ok` stays 0 after the power returns: attempts continue at about 31.3 and 36.3, and
at about 41 s the firmware resets the chip once (its last resort). A new header with
`reset_cause=software` should then appear, hopefully with `imu_ok=1`. Note which of the
two outcomes you saw: the second one means the IMU needs a full power cycle to recover
from this fault.

Re-upload the normal build afterwards: `pio run -e xiao -t upload`.

## Test 9: watchdog

The watchdog is off in the normal build until this passes. On the nRF52840 it can't be
stopped once started, and a **soft reset does not stop it** (Nordic Product Specification
v1.1, 5.3.6.8). The upload trigger is a soft reset, so the bootloader runs with the
watchdog still counting, and it must not reset the chip in the middle of an upload.
The **reset button is a pin reset, which does stop the watchdog**, so double-pressing
reset always gets you safely into the bootloader.

**9a. Normal running and re-uploading with the watchdog on**

```sh
pio run -e xiao_wdt -t upload
pio device monitor -e xiao_wdt      # 2 minutes
pio run -e xiao_wdt -t upload       # upload again while it is running
```

**Pass:** during the 2 minutes no new header line appears (no resets), and the second
upload succeeds. If the second upload fails, double-press reset, upload the `xiao`
build, and keep the watchdog off.

**9b. The watchdog actually resets a hung system**

```sh
pio run -e xiao_test_watchdog -t upload
pio device monitor -e xiao_test_watchdog
```

This build starts a deliberately bad thread at 30 s: top priority, never sleeps.
It starves the acquisition thread, which then stops kicking the watchdog
(the wrong-priorities lesson from Recitation 7).

**Pass:** about 2 s after the output stops, a new header appears with
`reset_cause=watchdog`. It repeats every ~32 s. If the header says something other
than `watchdog`, the board's bootloader probably cleared the reset reason: note what it says.

**If 9a and 9b pass:** set `-D SYNAPSENSE_WATCHDOG=1` in `[env:xiao]` (and `xiao_rec104`,
`xiao_teleplot`) in `platformio.ini`, then re-upload `xiao`.

---

## Results

| Test | Date | Result | Notes (values, surprises) |
|---|---|---|---|
| 1 Build/upload | 2026-11-30 | PASS | first upload needed the double-press reset |
| 2 IMU found | 2026-11-30 | PASS | addr 0x6a / who 0x6a, imu_ok=1 |
| 3 Rate, interrupts | 2026-11-30 | PASS | rate_mhz 52637–52648 (sensor clock ~1.2% fast); int1_pulses = total over 18 min (56,995); polled, spurious, gyro_late, missed all 0 |
| 4 Gravity, axes | 2026-11-30 | PASS | flat: +Z 1.027 g, \|acc\| 1.029 g; axes mapped and right-handedness confirmed; gyro offsets +0.6 / −1.8 / +2.3 dps |
| 5 10 min, no missed | 2026-11-30 | PASS | 31,596 samples / 600 s, 0 missed, largest gap 20 ms, with motion up to ±165 dps |
| 6 Clipping | 2026-11-30 | PASS | 0 clipped; peaks 5.4 g / 759 dps (~3x / 2.6x headroom); shaking at 4.7 Hz, 94–99.6% of energy below 10 Hz, <0.5% above 15 Hz |
| 7 Teleplot | 2026-11-30 | PASS | six live traces; flat: az_mg ≈ 1021, gyro offsets visible (gy ≈ -1890, gz ≈ 2310 mdps); ~52.7 values/s per trace |
| 8 Fault recovery | 2026-11-30 | PASS | ok=0 + stalls=1 at ~20.4 s, board kept running; recovered on attempt 3, data back at 23.0 s; gap 2,747 ms = exactly 142 missed counted; failed attempts take ~0.5 s each (I2C timeouts) |
| 9a Watchdog running + upload | 2026-11-30 | PASS, corrected 2026-12-05 | 2 min with no reset; re-upload with the watchdog running worked (the bootloader keeps it fed). **Correction:** measured again on 2026-12-05, the first upload attempt is always cut off ~7 s in (the bootloader doesn't feed the watchdog while erasing the flash); that watchdog reset stops the watchdog, so a second attempt works. PlatformIO printed SUCCESS either way, which hid this. The upload now retries automatically (`tools/dfu_upload_retry.py`, see docs/INTEGRATION.md) |
| 9b Watchdog reset | 2026-11-30 | PASS | reset ~2 s after starvation began, reboot with reset_cause=watchdog and imu_ok=1, repeated every ~33 s |

Watchdog switched on in the `xiao`, `xiao_rec104` and `xiao_teleplot` builds after 9a/9b.
Since 2026-12-05 it has two channels, one fed by the acquisition thread and one by
`loop()` (`include/board.h`); checked on the board with the `xiao_hil` self-test.
