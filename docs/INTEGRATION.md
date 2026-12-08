# A + B + C integration

How the three parts fit together on branch `Integrations`, how to build and run the
combined firmware, the BLE message format, the hardware self-test, and the end-to-end
test on the board.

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
when at least 1 s has passed on `imu_now_ms()`. The clock is read again after the window
is copied, so a sample stored in between can't make the window look stale.

| Detector / sensor result | Sent to C |
|---|---|
| IMU fault (`sensor_ok` false) | state `Fault` |
| valid window, `newEvent` | `E` event message, LED blinks 6 s, state `Alert`; the 4 s window is saved (below) |
| valid window, no new event | state Monitoring / Candidate / Alert / Cooldown |
| full window but invalid (gap in the data, stale) | state `Fault` |
| fewer than 4 s of data yet (start-up) | nothing (warm-up) |

Clipped samples no longer make a window invalid (see "Detector revision" below), so
violent shaking is reported as motion, not as a fault.

**Saved event window.** The brief asks to "timestamp [an event], save a short
sensor-data window". On every new event the 4 s window that triggered it is copied into
RAM and written to the serial console as comment lines, which the recording tools skip:

```
# event at t_ms=24082 score=100: 208 samples follow (ev,t_ms,ax,ay,az,gx,gy,gz)
# ev,20132,3917,-556,1772,655,-31,-2785
...
```

`t_ms` in the header is the detection time on the IMU clock (the clock of the rows). The
window is written **after** the alert has gone out: with a computer listening, the 208
lines take about 90 ms, and on 2026-12-06 the phone's `E` was found to wait for them
(fixed, see open issue 13). The `E` message's uptime comes from `millis()`, which starts
a few ms before the IMU clock, so the two times of one event differ by about 15 ms.

**Watchdog.** The hardware watchdog has two channels (`include/board.h`): the
acquisition thread feeds one, `loop()` the other, and the board resets unless both were
fed within 2 s (nRF52840 PS v1.1, 6.36.1: the counter reloads only when every enabled
reload register has been written). Before, only the acquisition thread fed it, so a hung
detector or BLE stack would have gone unnoticed while the IMU kept running.

## Builds

| Environment | Contents | Serial output |
|---|---|---|
| `xiao` | Task A only | CSV + status lines |
| `xiao_detect` | A + B | one JSON line per second |
| `xiao_c_smoke` | C only (no IMU): type `t` (test event) or `e` (event) in the serial monitor | C's log lines |
| **`xiao_integrated`** | **A + B + C** | one JSON line per second, C's log lines |
| `xiao_integrated_rec` | A + B + C **plus** A's CSV recorder | CSV + `# status` + JSON + C's log lines |
| `xiao_hil` | `xiao_integrated_rec` + the hardware self-test (below) | as above + `# hil` lines |
| `xiao_stall` | `xiao_integrated_rec` + the freeze diagnostic ("Board freezes" below); serial commands `W`, `B`, `F`, `E` | as above + `# stall` lines |

`xiao_integrated_rec` is the one to use for testing: its `# status` lines show A's health
(`polled`, `missed`, ...) while BLE is running, and the CSV it records can be replayed
through B's detector later. The JSON lines don't start with a digit, so the recording
tools ignore them.

```sh
pio run -e xiao_integrated_rec -t upload
pio device monitor -e xiao_integrated_rec > integrated_run.csv
python3 tools/check_recording.py integrated_run.csv
```

**Uploading with the watchdog on.** The upload trigger is a soft reset, which doesn't
stop the nRF52840 watchdog. The bootloader feeds it while it handles USB but not while it
erases the flash (about 7 s), so the first attempt is cut off ("write failed: Device not
configured"). That reset stops the watchdog, and the next attempt works. Measured on the
board on 2026-12-05: from firmware without the watchdog, every upload works first time;
from firmware with it, every first attempt fails about 7 s in. `tools/pio_upload_retry.py`
(an `extra_scripts` entry in `platformio.ini`) retries automatically and reports a real
failure; before, PlatformIO printed SUCCESS even when the upload had failed. One `pio run
-t upload` is enough; expect "Upload attempt 2 of 3" in the output. A side effect: after an
upload the new firmware reports `reset_cause=watchdog` (from the cut-off attempt).

## BLE messages (C → phone)

Device name `SynapSense`. Service `c6b1d0e0-3c2a-4b7f-92bc-4a5f35d60a11`,
characteristic `c6b1d0e1-3c2a-4b7f-92bc-4a5f35d60a11` (read + notify). Each notification
is plain text, at most 20 bytes:

| Message | Meaning | Sent |
|---|---|---|
| `S,<state>` | 0 Monitoring, 1 Candidate, 2 Alert, 3 Cooldown, 4 Fault | on every state change, and every 5 s |
| `E,<seq>,<ms>,<score>` | suspected event: sequence 0–999, device uptime in ms, score 0–100 | once per detected event |
| `T,<seq>,<ms>,<score>` | test event (smoke build; and the end of an unanswered test prompt, `P` command) | on request |
| `P,<seq>` | Level 2: the stage-1 prompt is showing on the watch (blue LED); a log line, no alarm | when a rule-based (safety-net) alert asks first; the model's alerts go out at once (team decision 2026-12-08) |
| `C,<seq>` | Level 2: the wearer answered on the watch (flip gesture); no alert | when the answer is accepted |

Longest possible message: `E,999,4294967295,100`, exactly 20 bytes. In the Level 2 firmware
an alert after a prompt carries the prompt's sequence number, so `P,7` … `C,7` … `E,7,…`
belong together (an `E` after a `C` with the same number is the re-alert rule).

**The two-stage alert on the board (Level 2, 2026-12-08).** In the recording build, typing
`P` + Enter in the serial monitor starts a **test prompt**: the blue LED for the 15 s window,
`P,n` to the phone; answer with the flip gesture (`C,n`, green) or wait (`T,n,…`, red).
Results on the board: with no answer, the test event came 15.2 and 15.4 s after the prompt
and the Mac received `P` then `T` over Bluetooth; with the gesture, `C,1`, green, no test
event (`data/recordings/2026-12-08_wrist_gesture_accepted.csv`). The serial log says what
happened: `two-stage: gesture at t_ms=…`, `Part C: P,…`, `Part C: C,…`.

**Commands from the phone (2026-12-08)** go to a writable characteristic,
`c6b1d0e2-3c2a-4b7f-92bc-4a5f35d60a11`, as plain text: `K,start` starts the first-wear
calibration (`lib/imu_core/src/rest_calibration.h`; the serial monitor's `K` does the same,
and it also takes `K,get` and `K,clear`, which log the flash page and the bootloader address),
`K,get` asks for the values in use, `K,clear` goes back to the defaults. The replies come on
the alert characteristic: `K,run,15`, then `K,ok,<rest mg>,<stillness limit ×10>,<saved>` or
`K,fail,moved|range|few`; `K,now,<mg>,<limit ×10>,<stored>` for `K,get` and `K,clear`;
`K,busy` while one is running. The dashboard's Calibration card sends them and shows the
result. The values are kept in flash (`include/calibration_store.h`) and loaded at boot:
the serial log says `calibration: loaded (...)` or `calibration: none stored, defaults ...`,
with the flash page and the bootloader's address read from the chip.

**Live values (Level 2, 2026-12-08)** go on their own characteristic,
`c6b1d0e3-3c2a-4b7f-92bc-4a5f35d60a11` (read + notify), so they never overwrite or delay
an alert: five lines every second (`lib/imu_core/src/live_values.h`), sent one per loop
pass and only while at least two controller buffers are free; a line waits while the
link is busy and is replaced by the next second's set.

| Line | Fields |
|---|---|
| `D,state,score,prob,level1,flags` | the state sent as `S`, alert score, model probability ×100 (−1: no model), Level 1 (backup rule) score, flags: 1 window usable, 2 wrist still, 4 backup rule waiting, 8 prompt showing, 16 alert held for the window, 32 cancelled by the wearer |
| `M,acc_mg,gyro_dps,fdom_x10,orient` | movement of the last 4 s (RMS, gravity removed), rhythm frequency ×10, 6D position |
| `H,ok,missed,errors,rate_x100` | sensor OK, missed samples, I2C read errors, sample rate in 1/100 Hz |
| `U,falls,impacts,tilts,steps` | the IMU's built-in counters since boot (`docs/SENSOR_NATIVE.md`) |
| `G,gestures,orient_changes` | flip gestures and 6D orientation changes since boot |

- Notifications go only to a phone that is connected and has subscribed (enabled
  notifications).
- The characteristic's value is always the latest message, so a phone that only
  **reads** it (nRF Connect's read button) sees the current state.
- An event that happens while no phone is subscribed still blinks the LED and is
  **kept** (up to 8, the oldest dropped). When a phone subscribes, the kept events are
  sent oldest first with their original sequence number and uptime. The current state
  follows with the next regular status message, 5 s later (sooner if the state
  changes): nRF Connect shows only the latest value, and on 2026-12-06 an immediate
  status replaced the kept event on an iPhone before it could be seen. The dashboard
  ignores repeats (it keys events on type, sequence and uptime).
- If BLE fails to start or to advertise, it is retried every 5 s; the LED works anyway.
- If the Bluetooth controller has no free buffer, a message is held instead of sent (an
  event is kept and resent; a status is repeated within 5 s anyway), and a link on which
  no buffer frees up for 3 s is dropped so the phone can reconnect. Without this the
  board could hang inside ArduinoBLE (open issue 16).

## The dashboard (`web/index.html`)

A single self-contained page using Web Bluetooth. Browsers only allow Web Bluetooth on
secure pages, so it won't work as a file opened from disk on a phone:

- **Laptop (Chrome or Edge):** `cd web && python3 -m http.server 8000`, then open
  `http://localhost:8000` (localhost counts as secure), or use the hosted copy at
  https://tianqizhen426.github.io/SynapSense-Web/ (identical to `web/index.html`).
- **Phone:** the hosted copy (HTTPS) in Chrome on Android, or the nRF Connect app
  (iOS Safari has no Web Bluetooth; the Bluefy browser does).

It shows the current state, a pop-up with sound and vibration on an event, the event
history, and can export events as CSV. `alarm.mp3` is optional: without it, the page
plays built-in tones.

Level 2 additions (2026-12-08):
- **Live values**: a card with the score, the model's probability, the backup rule, the
  movement, the rhythm, the watch prompt, the orientation, the sensor's health and its
  built-in counters, and a 60 s chart of the score and the probability. It greys out when
  nothing has come for 3 s, and says so when the firmware has no live characteristic.
- **Two-stage messages**: `P` and `C` are quiet lines in the history (no pop-up, no
  sound); a `C` also turns the status card green for 30 s ("Wearer answered on the watch",
  over the ordinary states, never over an alert or a fault); an `E` after a `C` with the
  same number is shown as "Alert after the wearer cancelled", an `E` after an unanswered
  `P` as "the watch asked and the wearer did not respond", any other `E` as a model alert.
- **Family email** (optional, "Family email" panel): when an `E` arrives, the page emails
  the address entered there through EmailJS. Set-up, done once by the person who will
  send: create a free EmailJS account, add an email service (e.g. Gmail), and a template
  whose **To Email** is `{{to_email}}`, **Subject** `{{subject}}` and content
  `{{message}}`; then enter the service ID, template ID and public key in the panel,
  save, and press **Send test email**. Restrict the key to the dashboard's address in
  EmailJS (Account → Security / Domains). The address and keys stay in the browser
  (`localStorage`), never in this repository. The email only goes out while the page is
  open, connected and online. Request format: EmailJS REST API, `POST
  https://api.emailjs.com/api/v1.0/email/send` with `service_id`, `template_id`,
  `user_id` (the public key) and `template_params`.

## BLE from a Mac without a phone (`tools/ble_central.swift`)

A small CoreBluetooth program that does what the phone does: finds `SynapSense`,
connects, subscribes and prints every message with the time. macOS asks once whether
the terminal app (e.g. VS Code) may use Bluetooth.

```sh
swiftc -O tools/ble_central.swift -o /tmp/ble_central \
  -Xlinker -sectcreate -Xlinker __TEXT -Xlinker __info_plist -Xlinker tools/ble_central_Info.plist
/tmp/ble_central 120                          # listen for 2 minutes
/tmp/ble_central 120 "30:unsub,40:read,50:sub"  # also test reading without subscribing
```

Lines start with the Mac's time in ms: `READ` is a read of the value, `RX` a notification,
`LIVE` a live-values line (the tool subscribes to the live characteristic when the
firmware has it).

Results from a MacBook, 2026-12-06 (the board about 1 m away, RSSI −59 to −76 dBm):

| Test | Firmware | Result |
|---|---|---|
| find, connect, read, subscribe | `xiao_integrated_rec` at rest | found by name in under 2 s; one service, characteristic properties 0x12 (read + notify); read `S,0`; `S,0` every 5 s |
| unsubscribe, read, subscribe again | same | no notifications while unsubscribed; the read still returned the current `S,0`; notifications resumed |
| disconnect from the Mac | same | board kept running; `# status` stayed `missed=0 polled=0` throughout the BLE activity |
| live alert, Mac subscribed from boot | `xiao_hil` | `S,1` → `S,2` + `E,1,24242,100` → `S,3` → `S,0` after the quiet time → `S,4` during the IMU power cut → `S,0` after recovery; reads during the run returned `S,3`, `S,0`, `S,4` (always the current state) |
| event while nobody is subscribed | `xiao_hil`, Mac connects 30 s after boot | board: `E,1,24096,100 -> no subscriber, kept for later`; Mac: read `S,3`, then 3 ms after subscribing `RX E,1,24096,100` and `RX S,3`; board: `-> BLE queued (kept while no phone was subscribed)` |
| reconnect after a disconnect | same boot | the Mac found and connected again at once (advertising restarted); saw `S,4` and `S,0` around the power cut |

## Hardware self-test (`xiao_hil`, no shaking needed)

```sh
pio run -e xiao_hil -t upload
pio device monitor -e xiao_hil > selftest.csv     # 3 minutes
```

What it does and what to expect (times are IMU time, from start-up):

| Time | Test | Expected |
|---|---|---|
| start | `# hil boot ...` every 10 s: how long `setup()` took, the reset reason register, whether a watchdog was already running | setup well under the 2 s watchdog |
| 20–35 s (Level 1 build) | a synthetic 3 Hz motion (1.5 g, 300 dps) replaces the real axis values in the window handed to the detector; the timestamps stay real, so the window checks still judge the real acquisition | Candidate, Alert 3 s later with exactly one `E` (kept for later if no phone), `# event at ...` + 208 `# ev,` lines, LED blinking about 6 s |
| 20–50 s (Level 2 build, the default on branch `Level2`) | 30 s of seizure-like jerking: short jerks slowing from about 5 to 1.5 Hz, in slightly different directions, 3 g (`lib/imu_core/src/hil_motion.h`) | Alert at about 28–31 s (depending on when the 1 s runs fall) with exactly one `E`, by the model, then the window and the LED as above |
| after the motion | motion stops | Cooldown, then Monitoring after 10 s of quiet |
| 60–62 s | the IMU's power is cut and restored (as bring-up test 8) | `valid:false` (Fault on BLE), then recovery to Monitoring |
| every second | `# hil t=... led_on=a/b led_edges=c`: the red LED's output sampled every loop pass | activity only while blinking |

Result on the XIAO, 2026-12-05 (`data/recordings/2026-12-05_selftest_hil_1.csv`):
setup 470 ms (IMU 283 ms, BLE 185 ms); Candidate at 21.1 s (score 87), Alert and one
event at 24.1 s, 208 window rows, `E,1,24185,100 -> no subscriber, kept for later`, LED
active 7 s at ~50 % with 4–5 edges/s, Cooldown 26.1 s, Monitoring 47.2 s; IMU power cut:
invalid from 61.3 s, valid again 67.3 s, 140 samples counted as missed, 3 recoveries; no
reset in 3 minutes (two-channel watchdog fed correctly).

Again on 2026-12-06 with the alert sent before the window is written: setup 473 ms;
Candidate 21.1 s, Alert and the event 24.1 s (`E,1,24096,100` printed before
`# event at t_ms=24082`, 14 ms apart), 208 window rows, LED active 24.1–30.1 s at ~50 %,
Cooldown 26.1 s, Monitoring 47.2 s, invalid 61.3–67.3 s, 140 missed, 3 recoveries, no
reset. The BLE side of these runs is in the table above.

**Level 2 build on the XIAO, 2026-12-07** (with the safety net's sequence gate): setup 465 ms
(IMU 286 ms); Candidate from 22.1 s, **one alert at 31.2 s** by the model (`E,1,31207,100
-> no subscriber, kept for later`), 208 window rows, LED active 31.2–37.2 s at ~50 % with 4–5
edges/s, Cooldown from 33.2 s; IMU power cut: invalid 61.3–66.3 s, 140 samples counted as
missed, 3 recoveries, no alert; Monitoring at 77.4 s (10 s of quiet after the recovery); no
reset. `replay_detector REC --times-from-board --compare-board --hil` reproduces all 85
decisions (same state and alert every second, score within 1).

## End-to-end test on the board

| # | Step | Pass |
|---|---|---|
| 1 | Upload `xiao_integrated_rec`, open the serial monitor | `# synapsense-imu-csv` header with `imu_ok=1`; `Part C: ArduinoBLE advertising as SynapSense`; one JSON line per second |
| 2 | nRF Connect: scan, connect to `SynapSense`, enable notifications on `c6b1d0e1-…` | `S,0` arrives at least every 5 s |
| 3 | Leave the board still for 30 s | JSON `"state":"Monitoring","valid":true`, low score; no `E` |
| 4 | Watch the `# status` lines while connected | `polled`, `missed`, `spurious` stay 0: BLE does not disturb acquisition |
| 5 | Shake the board hard and rhythmically for 10 s | Candidate, then Alert about 3 s later; LED blinks for 6 s; phone receives `E,<seq>,<ms>,<score>`; serial shows `# event at ...` and the window |
| 6 | Keep still afterwards | Cooldown, then Monitoring after 10 s of stillness; no second `E` for the same shaking, even with short pauses |
| 7 | Disable notifications (or disconnect), shake again for 10 s, then enable them again | LED blinks; on re-subscribing the phone receives the kept `E`, then the state |
| 8 | Dashboard on a laptop (see above): connect, repeat step 5 | status panel and event history update; alert pop-up |
| 9 | Everyday motion: walk around, mime brushing teeth, clap (30 s each) | ideally no `E`; record what happens for B |

Already verified on the XIAO without a phone (2026-12-05), board still on a desk with
BLE advertising:

- before the strengthening: 20 minutes (`data/recordings/2026-12-05_integrated_rest_desk.csv`):
  63,179 samples, 52.64 Hz, 0 missed, 0 polled (every sample came by interrupt), 0 errors,
  the detector Monitoring / valid / score 0 throughout, no resets;
- the final firmware: the self-test above, and 10 minutes at rest
  (`data/recordings/2026-12-05_integrated_final_rest_desk.csv`): 31,601 samples, 0 missed,
  0 polled, 0 errors, Monitoring / valid / score 0 throughout, no resets.

Steps 2, 4 and 7 were checked on 2026-12-06 from a Mac in place of the phone, with the
self-test's synthetic event in place of shaking (see "BLE from a Mac" above).

On 2026-12-06 with an iPhone (nRF Connect) and real shaking by hand
(`data/recordings/2026-12-06_phone_shake_tests.csv`, 15 min, 0 missed, no clipping):

- step 2: connected, read `S,0` (shown as hex `53 2C 30` until switched to text),
  notifications every 5 s;
- step 5: Candidate 1 s after the shaking became strong, Alert and `E,1,…,96` 3 s
  later (about 4 s after the start), 208 window rows saved; a 1 s pick-up movement before
  it reached Candidate and dropped back without an alert;
- step 6: shaking kept up through Cooldown and shake-pause-shake both gave one event
  each; Monitoring again exactly 10 s after the shaking stopped;
- step 7: notifications off during the shaking: `E,3 … kept for later`, delivered when
  they were turned back on (the iPhone's screen then showed the state at once, which
  hid the event: fixed, open issue 14).

Still to do with a person: the dashboard (8), everyday movements (9), running from a
battery or charger without the computer, and wearing it in the case.

Keep the recordings from steps 3–9 in `data/recordings/` (see
[RECORDING_PROTOCOL.md](RECORDING_PROTOCOL.md)) so B can tune the detector on them.

## Board freezes (2026-12-06)

**What happened.** During phone testing the board froze and the watchdog reset it, at
17:06:00 and then 46.2 s after each of four restarts (resets exactly 50.0 s apart) while
it lay still on the desk; the serial output stopped mid-stream each time. Before and
after, hours of running (rest runs, Mac and iPhone BLE sessions) showed no freeze.

**Diagnostic** (`xiao_stall`, `include/stall_monitor.h`). A top-priority thread watches
`loop()`; if it stops for 600 ms, the state and saved program counter of every thread, the
watchdog channels still waiting (`REQSTATUS`), the console lock's owner and ArduinoBLE's
buffer count are stored in RAM that survives the watchdog reset (`.noinit`) and printed
after it (decode with `arm-none-eabi-addr2line -e .pio/build/xiao_stall/firmware.elf`).
Serial commands: `W` stop feeding the watchdog, `B` 300 notifications back to back, `F`
mark every Bluetooth buffer as in flight, `E` a suspected event.

**What was ruled out on the board:** a watchdog restart as such (two forced, then 15+
min without a freeze); a connected phone as such; a computer that keeps the port open
but stops reading (100 s, no freeze: macOS keeps accepting the data).

**What was found** (both are library code that can wait forever):

1. ArduinoBLE 1.4.1 (`HCIClass::sendAclPkt`) waits, without sleeping, for a free
   controller buffer (4 on this board) before every packet, and does not clear its count
   of packets in flight when the link drops, although the controller discards them. Seen
   on the board: 1 buffer counted in flight with nothing connected for a whole hour after
   a disconnect. With every buffer counted (`F`), the next status message hung `loop()`
   in `HCIClass::sendAclPkt` (diagnostic: `main` ready in `sendAclPkt`, recorder starved,
   `ble_pending=4/4`, loop channel unfed) and the watchdog reset the board 0.5 s later:
   the same signature as the 17:06 freezes (output stops, reset 2 s later).
2. The core's USB serial write (`USBCDC::send`) waits, with no timeout, until the
   computer has taken every byte. A USB link that stops mid-transfer (e.g. a loose
   cable) would stop every printing thread, `loop()` included.

**Root cause of the 17:06 freezes (found from the Mac's power log, `pmset -g log`): the
laptop went to sleep.** Display off 17:05:36, idle sleep (on battery) 17:05:56: a
sleeping Mac stops servicing USB while the port stays open, so the old blocking USB write
(item 2) froze the board and the watchdog reset it. The board re-enumerating woke the Mac
("DarkWake … USB2_plug" at 17:06:00, 17:06:50, 17:07:40, 17:08:30, 17:09:20), which went
back to sleep after its ~45 s maintenance wake: hence a freeze 46 s after each boot and
resets exactly 50 s apart. The Bluetooth defect (item 1) is real and fixed but was not
the trigger that day.

**Fixes.**

- Alerts (`src/Alerts.cpp`, `include/ble_hci_peek.h`): after a disconnect the stale
  count is cleared; with every buffer in flight nothing is sent (events are kept and
  resent, statuses repeat within 5 s); if no buffer frees for 3 s on a connected link,
  the link is dropped so the phone can reconnect. The count is private in ArduinoBLE;
  `src/ble_hci_peek.cpp` reads it through an explicit template instantiation, without
  editing the library.
- Console (`src/board_xiao.cpp`, `include/bounded_write.h`): USB packets are queued
  without waiting (`USBCDC::send_nb`); after 20 ms without progress the rest is dropped
  and the write reports failure (the recorder then starts a new header), and a line cut
  short is ended before the next write.

**Verified on the board after the fixes:** `F` with the Mac subscribed: an event during
the stall was kept ("BLE busy, kept for later"), after 3 s the board dropped the link
(the Mac saw a normal disconnect, not a timeout), the count went 4 → 0, no reset, and on
reconnecting the Mac received the kept event 2 ms after subscribing. The self-test with a
late subscriber passed in full (event 5.0 s on screen before the state, 208 window rows,
LED, power-cut recovery, no reset). Then 15 minutes of the normal firmware
(`xiao_integrated_rec`) on the desk with three Mac BLE sessions (connect, subscribe,
unsubscribe, subscribe again, three reads, disconnect): 46,744 samples, 0 missed, 0
polled, no reset, 140 status notifications received, every read the current state
(`data/recordings/2026-12-06_fixed_soak_ble_desk.csv`, checker PASS). Host tests: `alerts:
hci` (32 checks; 12 fail on the old code, including 3 sends that would hang) and `bounded
USB write` (17 checks).

## Detector revision (2026-12-05)

The independent characterisation (`tests_independent/detector/characterize.cpp`, run by
`run_all.sh`) showed where B's draft disagreed with the brief. The revision keeps B's
interface and design (intensity × rhythm score, the four states); the details and the
before/after numbers are in [PART_B.md](PART_B.md#revision-on-the-integrations-branch-2026-12-05).
In short: rhythm needs a real autocorrelation peak at 1.5–6 Hz; the newest second must be
intense too; Candidate must hold 3 s; one alert per episode (10 s of quiet to re-arm);
clipping no longer invalidates a window.

| Case (synthetic, characterisation) | Before | After |
|---|---|---|
| tonic–clonic example: onset to alert | 3.1 s, 1 event | 4.1 s, 1 event |
| weak tonic–clonic example | 5.5 s, 1 event | 6.5 s, 1 event |
| slowing clonic (2→0.7 Hz) | 1–2 events | 1 event |
| shortest strong (3 g) burst that alerts | 0.75–1 s | 3.5–4 s |
| shaking water off the hands (1.5 s) | alert | no alert |
| intermittent shaking, 2 s on / 5 s off | 3 events | none |
| running with a big arm swing (1.4 Hz) | alert | no alert |
| slow arm motion 0.6–0.8 Hz from 0.25 g | alert | no alert |
| continuous vigorous brushing, whisking | alert | alert (needs real data / personal calibration) |
| data/synthetic replay | 1 event for the target, 0 for the rest | same |

## Open issues (from the independent tests, 2026-12-05)

| # | Finding | Owner | Status |
|---|---|---|---|
| 1 | The glue read the clock before copying the window: a sample stored in between made the window "stale" and the phone showed Fault with a healthy sensor | glue | **Fixed** (clock read after the copy; the detector also accepts a newest sample up to 250 ms "ahead") |
| 2 | Persistence effectively under 1 s of vigorous motion | B | **Fixed** (detector revision) |
| 3 | Intermittent shaking gave 2–3 events per episode | B | **Fixed** (10 s of quiet to re-arm) |
| 4 | Rhythmic motion at 0.9–1.3 Hz never alerted, while slower motion did | B | **Changed**: below 1.5 Hz never alerts (consistent band, ignores walking/running arm swing); an early, faster clonic phase is detected |
| 5 | False alarms: vigorous brushing, whisking (running and shaking water off: fixed) | B | open: needs recorded wrist data (step 9) |
| 6 | Without a subscriber the BLE value wasn't updated, so a read showed a stale `S,0` | C | **Fixed** (value always current) |
| 7 | Shaking without wrist rotation tops out at score 65 | B | note |
| 8 | No BLE retry after a start-up failure | C | **Fixed** (retried every 5 s) |
| 9 | Events while no phone is subscribed were lost | C | **Fixed** (up to 8 kept and delivered on subscription) |
| 10 | Only the acquisition thread fed the watchdog | A / glue | **Fixed** (two watchdog channels) |
| 11 | With the watchdog on, the first upload attempt always failed, and PlatformIO said SUCCESS | tooling | **Fixed** (automatic retry, real failure reporting) |
| 12 | Warm-up (first 4 s) is not shown on the phone | C | note |
| 13 | The 4 s event window was written to serial before the alert, so with a computer listening the phone's `E` (and its uptime) came ~90 ms late (found with the Mac BLE test, 2026-12-06) | glue | **Fixed** (alert first, then the window; e2e test checks the order) |
| 14 | A kept event was followed at once by the state, so nRF Connect (which shows only the latest value) never showed it (iPhone test, 2026-12-06) | C | **Fixed** (the state follows with the next 5 s status; Alerts test checks the timing) |
| 15 | The board froze 5 times on 2026-12-06 (watchdog resets) | all | **Root cause found**: the laptop slept, USB stopped, the blocking USB write hung (issue 17); see "Board freezes" |
| 16 | ArduinoBLE waits forever for a free controller buffer and keeps counting packets of a dropped link (hung `loop()` on the board) | C | **Fixed** (count cleared on disconnect, no send while full, dead link dropped after 3 s; `alerts: hci` test) |
| 17 | USB serial writes wait forever if the computer stops taking data (e.g. the laptop sleeps) | A | **Fixed** (20 ms without progress: rest dropped; `bounded USB write` test). Confirmed 21:40–21:44 the same day: the Mac slept twice (lid closed), USB unserviced 59 s and 145 s, the fixed board kept running (no reset, 0 missed) |

## Tests

```sh
sh verify.sh        # all host tests, B's replay test, independent suite, every build
```
