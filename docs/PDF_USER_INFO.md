# One-page PDF: information for the user

Draft text for C to merge into the one-page PDF (rubric item 2: "Include any information
for the user that is required to fully understand your device"). About 230 words; the
numbers match the firmware on the Integrations branch (docs/INTEGRATION.md).

---

**What it detects.** SynapSense watches for the sustained, rhythmic shaking of a
convulsive (tonic–clonic) seizure: strong wrist movement repeating 1.5–6 times a second.
It alerts about 4 seconds after such shaking starts, sends one alert per episode, and is
ready again after 10 seconds of calm. It cannot detect seizures without strong wrist
movement (for example absence or most focal seizures). It is a student prototype, not a
medical device: do not rely on it in place of supervision or emergency care.

**Wearing it.** Wear it snugly on the wrist. Vigorous rhythmic activity such as brushing
teeth can cause a false alarm.

**On the device.** The red LED blinks for 6 seconds when a seizure is suspected.

**On the phone** (nRF Connect, free): scan, connect to *SynapSense*, open the service
starting `C6B1D0E0`, and turn on notifications for the characteristic starting
`C6B1D0E1` (switch the value display to text/UTF-8).

| Message | Meaning |
|---|---|
| `S,0` | monitoring (repeated every 5 s) |
| `S,1` | possible seizure movement, being checked |
| `S,2` | alert |
| `S,3` | after an alert, waiting for calm |
| `S,4` | sensor fault or missing data (not a seizure) |
| `E,n,t,c` | suspected seizure number *n*, at *t* ms after the device started, confidence *c* (0–100) |

Alerts raised while the phone is not connected are kept (up to 8) and sent when it
reconnects. If the device ever stops responding, it restarts itself within 2 seconds.
