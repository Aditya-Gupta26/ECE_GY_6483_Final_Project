# A + B + C integration

How the three parts fit together on branch `Integrations`, how to build and run the
combined firmware, the BLE message format, and the end-to-end test on the board.

## How the parts connect

```
Task A  IMU at 52 Hz → ring buffer (last 10 s) + health status          src/imu_acquisition.cpp
           │ imu_get_latest(), imu_get_status(), imu_now_ms()
           ▼
Task B  once per second: latest 4 s → score 0–100 → Monitoring /        src/motion_detector.cpp
        Candidate / Alert / Cooldown, newEvent on entry to Alert
           │ main_xiao.cpp loop() (every 10 ms)
           ▼
Task C  LED blink on an event + BLE notifications "SynapSense"          src/Alerts.cpp
           │ BLE notify (20-byte text messages)
           ▼
        phone: nRF Connect app, or the dashboard web/index.html
```

`loop()` in `src/main_xiao.cpp` is the glue: it calls `Alerts::update()` every pass
(BLE needs frequent servicing; the LED blink runs from there too) and runs B's detector
when at least 1 s has passed on `imu_now_ms()`:

| Detector / sensor result | Sent to C |
|---|---|
| IMU fault (`sensor_ok` false) | state `Fault` |
| valid window, `newEvent` | `E` event message, LED blinks 6 s, state `Alert` |
| valid window, no new event | state Monitoring / Candidate / Alert / Cooldown |
| full window but invalid (gap, clipping, stale) | state `Fault` |
| fewer than 4 s of data yet (start-up) | nothing (warm-up) |

## Builds

| Environment | Contents | Serial output |
|---|---|---|
| `xiao` | Task A only | CSV + status lines |
| `xiao_detect` | A + B | one JSON line per second |
| `xiao_c_smoke` | C only (no IMU): type `t` (test event) or `e` (event) in the serial monitor | C's log lines |
| **`xiao_integrated`** | **A + B + C** | one JSON line per second, C's log lines |
| `xiao_integrated_rec` | A + B + C **plus** A's CSV recorder | CSV + `# status` + JSON + C's log lines |

`xiao_integrated_rec` is the one to use for testing: its `# status` lines show A's health
(`polled`, `missed`, ...) while BLE is running, and the CSV it records can be replayed
through B's detector later. The JSON lines don't start with a digit, so the recording
tools ignore them.

```sh
pio run -e xiao_integrated_rec -t upload
pio device monitor -e xiao_integrated_rec > integrated_run.csv
python3 tools/check_recording.py integrated_run.csv
```

## BLE messages (C → phone)

Device name `SynapSense`. Service `c6b1d0e0-3c2a-4b7f-92bc-4a5f35d60a11`,
characteristic `c6b1d0e1-3c2a-4b7f-92bc-4a5f35d60a11` (read + notify). Each notification
is plain text, at most 20 bytes:

| Message | Meaning | Sent |
|---|---|---|
| `S,<state>` | 0 Monitoring, 1 Candidate, 2 Alert, 3 Cooldown, 4 Fault | on every state change, and every 5 s |
| `E,<seq>,<ms>,<score>` | suspected event: sequence 0–999, device uptime in ms, score 0–100 | once per detected event |
| `T,<seq>,<ms>,<score>` | test event (smoke build only) | on request |

Longest possible message: `E,999,4294967295,100`, exactly 20 bytes.

Notifications are only sent while a phone is connected and subscribed; an event that
happens with no phone connected still blinks the LED but is not stored for later.
Without a subscriber the characteristic's value isn't updated either, so **reading** it
(nRF Connect's "read" button) shows the `S,0` written at start-up, or the last message
sent while subscribed, not the current state. Always enable notifications.

## The dashboard (`web/index.html`)

A single self-contained page using Web Bluetooth. Browsers only allow Web Bluetooth on
secure pages, so it won't work as a file opened from disk on a phone:

- **Laptop (Chrome or Edge):** `cd web && python3 -m http.server 8000`, then open
  `http://localhost:8000` (localhost counts as secure).
- **Phone:** host the page over HTTPS (for example GitHub Pages), or use the
  nRF Connect app instead (iOS Safari has no Web Bluetooth; the Bluefy browser does).

It shows the current state, a pop-up with sound and vibration on an event, the event
history, and can export events as CSV. `alarm.mp3` is optional: without it, the page
plays built-in tones.

## End-to-end test on the board

| # | Step | Pass |
|---|---|---|
| 1 | Upload `xiao_integrated_rec`, open the serial monitor | `# synapsense-imu-csv` header with `imu_ok=1`; `Part C: ArduinoBLE advertising as SynapSense`; one JSON line per second |
| 2 | nRF Connect: scan, connect to `SynapSense`, enable notifications on `c6b1d0e1-…` | `S,0` arrives at least every 5 s |
| 3 | Leave the board still for 30 s | JSON `"state":"Monitoring","valid":true`, low score; no `E` |
| 4 | Watch the `# status` lines while connected | `polled`, `missed`, `spurious` stay 0: BLE does not disturb acquisition |
| 5 | Shake the board hard and rhythmically for 10 s | Candidate, then Alert; LED blinks for 6 s; phone receives `E,<seq>,<ms>,<score>` |
| 6 | Keep still afterwards | Cooldown, then back to Monitoring; no second `E` for the same shaking |
| 7 | Disconnect the phone, shake again | LED still blinks; nothing is sent |
| 8 | Dashboard on a laptop (see above): connect, repeat step 5 | status panel and event history update; alert pop-up |
| 9 | Everyday motion: walk around, mime brushing teeth, clap (30 s each) | ideally no `E`; record what happens for B |

Keep the recordings from steps 3–9 in `data/recordings/` (see
[RECORDING_PROTOCOL.md](RECORDING_PROTOCOL.md)) so B can tune the detector on them.

## Open issues (from the independent tests, 2026-12-05)

The independent suite (`tests_independent/`: detector, alerts, glue, dashboard protocol)
found no outright bugs in B's or C's code. One race in the glue was fixed; the rest are
design questions for their owners, to settle with real recordings.

| # | Finding | Owner | Status |
|---|---|---|---|
| 1 | The glue read the clock *before* copying the window: a sample stored in between looked newer than "now", the window was judged stale, and the phone showed Fault with a healthy sensor | glue (`main_xiao.cpp`) | **Fixed**: the clock is read after the copy, as in B's `xiao_detect`. The `race` scenario in `tests_independent/glue/test_glue_e2e.cpp` fails on the old code |
| 2 | The 2 s persistence is effectively under 1 s of vigorous motion (each score looks back 4 s): a 0.75 s burst alerts | B | open |
| 3 | Intermittent shaking can give 2–3 events in one episode (cooldown re-arms quickly) | B | open |
| 4 | Rhythmic motion at about 0.9–1.3 Hz never alerts (below the autocorrelation lag range) | B | open: clonic jerks can slow into this range |
| 5 | Likely false alarms: vigorous tooth brushing, running with a big arm swing, whisking, shaking water off the hands | B | open: check with recordings (checklist step 9) |
| 6 | Without a subscriber the BLE value isn't updated, so a read shows a stale `S,0` | C | open: documented above; demo with notifications on |
| 7 | Shaking without wrist rotation tops out at score 65, below the Candidate threshold (70) | B | note |
| 8 | Warm-up (first 4 s) is not shown on the phone; no retry if BLE advertising fails at start-up | C | note |

## Tests

```sh
sh verify.sh        # all host tests, B's replay test, independent suite, every build
```
