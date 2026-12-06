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

The three files above are integration-test logs, not wrist recordings for B.
