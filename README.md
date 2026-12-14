# SynapSense

SynapSense is a wrist-worn detector for convulsive (tonic-clonic) seizures. It runs on a
Seeed Studio XIAO nRF52840 Sense, watches the wrist's movement 52 times a second, and
alerts a phone over Bluetooth when it sees the jerking of a seizure.

It is a student prototype, not a medical device. Do not rely on it in place of supervision
or emergency care.

Project website: <https://aditya-gupta26.github.io/ECE_GY_6483_Final_Project/>

One-page user guide: [SynapSense_User_Guide.pdf](website/SynapSense_User_Guide.pdf)

## What it can and cannot do

SynapSense looks for the repeated, sharp wrist jerks of a convulsive seizure, which usually
slow down as the seizure goes on. It cannot see seizures without strong wrist movement,
such as absence seizures or most focal seizures.

It has been tested on synthetic seizure recordings, on 45 hours of real everyday activity
from other people's smartwatches (the WISDM dataset), and on short acted tests on our own
wrists. It has never seen a real seizure. On the synthetic seizures it alerted in all 24,
about 8 seconds after the jerking started; on the 45 hours of everyday activity it raised
one false alarm. How the model was trained and tested is in
[training/README.md](training/README.md).

## How it works

The board's motion sensor (LSM6DS3TR-C) measures acceleration (up to 16 g)
and rotation (up to 2000 degrees per second). Every reading is taken when the sensor says
it is ready, time-stamped, and kept in a 10-second buffer. Lost readings, clipping and
sensor faults are counted and reported separately from alerts. The sensor's own built-in
functions remove the gyroscope's offset and count free-falls, impacts, orientation
changes, tilts and steps.

Every second the board looks at the last 4 seconds of movement and turns
it into 21 numbers: how strong the movement is, whether it repeats and how fast, how sharp
the jerks are, whether they are slowing down, and whether the wrist is still. A small
machine-learning model turns those numbers into a probability of seizure jerking. If the
probability stays at 50% or more for 8 of the last 10 seconds, that is an alert.

A backup rule watches for strong rhythmic movement the model might not recognise. Because
brushing teeth or jogging is also strong and rhythmic, it does not alert straight away: it
waits for what a seizure does next, the jerks slowing down, the person lying still
afterwards, or the rhythm going on for 5 minutes.

How the alert goes out depends on which of the two raised it:

- When the model recognises seizure jerking, the LED blinks red and the phone alarms at once.
- When only the backup rule decides, the watch asks first: the LED blinks blue for 15
  seconds and the phone stays silent. A wearer who is fine answers with a flip gesture:
  palm up, palm down, palm up, palm down, holding each position still for about a second.
  The LED shows green and no alert is sent. If nobody answers, the LED blinks red and the
  phone alarms. Someone having a tonic-clonic seizure cannot make the gesture.
- If strong seizure-like jerking goes on for 20 seconds after an answer, the alert goes out
  anyway.

Alerts raised while no phone is connected are kept (up to 8) and sent when it reconnects.
A watchdog restarts the board within 2 seconds if it ever stops responding.

The first time someone wears it, they rest their forearm on a table, palm
down, press Calibrate on the dashboard and keep still for 15 seconds. The board learns how
its sensor reads at rest and how much that arm trembles, so it can tell reliably when the
wrist is still. It saves this in flash. Calibration never changes how strong a movement has
to be to count as a seizure.

## Hardware

- Seeed Studio XIAO nRF52840 Sense (nRF52840 microcontroller, LSM6DS3TR-C motion sensor,
  RGB LED, Bluetooth Low Energy)
- A small single-cell LiPo battery on the XIAO's battery pads (it charges over USB-C)
- A wrist strap or case

## Building and flashing

We use [PlatformIO](https://platformio.org) (the `pio` command, or the PlatformIO toolbar
in VS Code). The first build downloads Seeed's board support, pinned to release 1.1.1.

```sh
pio run -e xiao_integrated -t upload
```

`xiao_integrated` is the full firmware: detection, LED and Bluetooth alerts, the dashboard's
live values, calibration and battery. It is the default build, so the PlatformIO toolbar's
Upload button and a plain `pio run -t upload` flash it too. With the watchdog running, the
first upload attempt usually fails and a second one succeeds; the upload script retries by
itself. If all three attempts fail, double-press the XIAO's reset button and upload again.

Other builds:

| Build | What it is for |
|---|---|
| `xiao_integrated_rec` | The full firmware plus a CSV recording of every sample over USB, and serial commands for testing: `M<text>` marks a recording, `P` shows a practice prompt, `K` calibrates, `D` feeds the detector a simulated seizure, `B` simulated strong steady shaking, `G` a simulated answer to the watch's question |
| `xiao_hil` | A self-test that feeds synthetic seizure motion to the detector, no shaking needed |
| `xiao` | Sensor recording only, no detection |

To record with `xiao_integrated_rec`:

```sh
pio device monitor -e xiao_integrated_rec > recording.csv
python3 tools/check_recording.py recording.csv
```

## Using the dashboard

The dashboard is a single web page, [web/index.html](web/index.html), that talks to the
watch over Web Bluetooth. It is published with the website at
<https://aditya-gupta26.github.io/ECE_GY_6483_Final_Project/dashboard/>. Browsers only allow
Bluetooth on secure pages, so to run it from your own computer, serve it locally:

```sh
cd web
python3 -m http.server 8000
```

Then open <http://localhost:8000> in Chrome or Edge (or Chrome on Android), press Connect
wearable and pick SynapSense. Safari on iPhone has no Web Bluetooth; the nRF Connect app
works there, showing the raw messages.

The dashboard shows the watch's state, alerts with sound and vibration, a history you can
export as CSV, live values every second (alert score, model probability, movement, sensor
health and the sensor's own counters) with a 60-second chart, the battery level, and the
Calibrate button.

## Bluetooth messages

The watch advertises as `SynapSense`. Everything the dashboard does goes through these
messages, so any Bluetooth Low Energy app can do the same. Each message is plain text of
at most 20 bytes.

| Characteristic | Use |
|---|---|
| `c6b1d0e1-3c2a-4b7f-92bc-4a5f35d60a11` | state and alerts (read, notify) |
| `c6b1d0e2-3c2a-4b7f-92bc-4a5f35d60a11` | commands from the phone (write) |
| `c6b1d0e3-3c2a-4b7f-92bc-4a5f35d60a11` | live values once a second (read, notify) |

They sit in service `c6b1d0e0-3c2a-4b7f-92bc-4a5f35d60a11`.

| Message | Meaning |
|---|---|
| `S,<state>` | 0 monitoring, 1 checking, 2 alert, 3 after an alert, 4 sensor fault; on every change and every 5 s |
| `E,<seq>,<ms>,<score>` | suspected seizure: sequence number, watch uptime in ms, the episode's highest score 0–100 |
| `P,<seq>` | the watch is asking the wearer (blue LED); no alarm yet |
| `C,<seq>` | the wearer answered with the flip gesture; no alert |

An alert as nRF Connect shows it on an iPhone (from a simulated seizure, with the watch
plugged in): alert 7, sent 583.8 s after the watch started, with confidence 100.

<img src="website/assets/nrf-alert.png" alt="nRF Connect on an iPhone showing the alert E,7,583838,100" width="420">

Messages about one episode share a sequence number. Writing `K,start` starts the
calibration, `K,get` reports it and `K,clear` resets it; the replies start with `K,`. The
live-value lines are listed in `lib/imu_core/src/live_values.h`.

## Checking it

```sh
sh verify.sh
```

This runs everything that does not need a board: the C++ unit tests, the tests for the
Python tools, an independent test suite with a simulated sensor and fake Bluetooth, the
detector replayed on every recording with no change allowed from the saved results, and a
build of every firmware variant with no warnings in our own files.

To run only the C++ unit tests:

```sh
sh host_tests/run_tests.sh
```

To replay the detector on the synthetic and recorded data:

```sh
python3 tools/run_eval.py
```

## Repository

```
src/, include/        firmware
lib/imu_core/src/     code that does not depend on the board (also built into the host tests)
web/index.html        the dashboard
host_tests/           C++ unit tests that run on a laptop
tests_independent/    independent tests: simulated sensor, fake Bluetooth, dashboard protocol
tools/                recording checker, replay and evaluation, upload retry, Mac Bluetooth tester
training/             how the seizure model was trained, and how to train it again
data/                 synthetic data, recordings and evaluation baselines
website/              the project website (published with GitHub Pages)
```

Built by Aditya Gupta, Hongrui Zhuang and Tianqi Zhen.
