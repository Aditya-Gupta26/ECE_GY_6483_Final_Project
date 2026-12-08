# Recording notes

One line per recording (see [docs/RECORDING_PROTOCOL.md](../../docs/RECORDING_PROTOCOL.md)).

Wrist and orientation used (keep it the same for every recording):
- Wrist:
- Orientation (USB port pointing towards ...):
- Photo:

| File | Person | Activity | Phase times / notes | Checker result |
|---|---|---|---|---|
| 2026-12-05_integrated_rest_desk.csv | (none: board on a desk) | rest, `xiao_integrated_rec` with BLE advertising | 20 min; detector JSON + `# status` lines interleaved; not on a wrist | PASS (`--rest`): 63,179 samples, 52.641 Hz, 0 missed |
| 2026-12-05_selftest_hil_1.csv | (none: board on a desk) | `xiao_hil` self-test | 3 min; synthetic motion fed to the detector only (the CSV is the real, still IMU); IMU power cut at 60-62 s | FAIL as intended: 140 missed samples, all at the deliberate power cut |
| 2026-12-05_integrated_final_rest_desk.csv | (none: board on a desk) | rest, final `xiao_integrated_rec` (after the strengthening) with BLE advertising | 10 min | PASS (`--rest`): 31,601 samples, 52.642 Hz, 0 missed |
| 2026-12-06_phone_shake_tests.csv | Aditya | hand shaking tests with the phone (nRF Connect, iPhone) subscribed, `xiao_integrated_rec` | 15 min; three shaking episodes, detector events (board uptime) E,1 at 1584.7 s (one episode, kept shaking through Cooldown), E,2 at 1732.3 s (shake, pause, shake: one event), E,3 at 1768.5 s (notifications off: kept, delivered on re-subscribe); not noted whether hand-held or strapped; peaks 11.8 g / 2059 dps, no clipping | PASS: 46,349 samples, 52.637 Hz, 0 missed |
| 2026-12-06_fixed_soak_ble_desk.csv | (none: board on a desk) | rest, `xiao_integrated_rec` with the freeze fixes (BLE flow control, bounded USB writes); three Mac BLE sessions | 15 min | PASS: 46,744 samples, 52.637 Hz, 0 missed, no reset |
| 2026-12-08_wrist_native_functions_1.csv | Aditya, strapped to the wrist (which wrist and orientation not noted), USB cable attached | Level 2 `xiao_integrated_rec`: the IMU's built-in functions test (docs/SENSOR_NATIVE.md): palm turns x2, forearm raises x2 (only about 20°), knocks on a table, stepping on the spot with the arm hanging, then typing; times in the label file | 2.5 min. **Firmware before the 2026-12-08 counting fix**: its `tilts` (1) is wrong and is why the fix was made; the samples and detector lines are unaffected. No alert, highest score 36 (knocks) | PASS: 7,898 samples, 52.632 Hz, 0 missed |
| 2026-12-08_wrist_native_functions_2.csv | Aditya, as above | the retest after the fix: palm turns x2, watch-check raises x2, taps on a table, rest | 1.7 min. Counters: tilts +18, orientation +19, steps +8 (from the taps, not walking), impacts 0 and free-falls 0 (as the raw data predicts). No alert, highest score 36 | PASS: 5,261 samples, 52.632 Hz, 0 missed |

The files above are integration-test logs, not wrist recordings for B (the two 2026-12-08
files are on a wrist, but short and without the recording protocol's activity list).
