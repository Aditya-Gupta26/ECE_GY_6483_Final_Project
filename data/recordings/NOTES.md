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

The files above are integration-test logs, not wrist recordings for B.
