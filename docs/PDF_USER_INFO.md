# One-page PDF: information for the user

Draft text for C to merge into the one-page PDF (rubric item 2: "Include any information
for the user that is required to fully understand your device"). About 300 words. The
numbers match the Level 2 firmware on the `Level2` branch (two-stage alert, 2026-12-08);
the Integrations branch alerts the phone at once, about 4 s after the shaking starts.

---

**What it detects.** SynapSense watches for the jerking of a convulsive (tonic–clonic)
seizure: repeated sharp wrist movements, typically slowing down. It cannot detect
seizures without strong wrist movement (for example absence or most focal seizures). It
is a student prototype, not a medical device: do not rely on it in place of supervision
or emergency care.

**Wearing it.** Wear it snugly on the wrist. The first time, open the dashboard, rest your
forearm on a table, palm down, press **Calibrate** and keep still for 15 seconds: the watch
learns how still your arm is at rest.

**When it is sure, it alerts at once.** When its seizure model recognises the jerking of a
seizure, the LED **blinks red** and the phone alarms straight away (about 8 seconds after
the jerking starts).

**When it is less sure, it asks first.** Strong rhythmic movement that the model does not
recognise (brushing teeth, for example) is checked by a backup rule, which waits for what a
seizure does next (the jerks slowing, or stillness afterwards). Then:
1. **The watch asks.** Its LED **blinks blue, fast**, for 15 seconds. The phone stays
   silent.
2. **If you are all right, answer on the watch:** stop moving, then turn your wrist
   **palm up, palm down, palm up, palm down**, holding each position still for about a
   second (within about 10 seconds). A **green** light confirms, the dashboard shows
   "Wearer answered on the watch" in green, and no alert is sent.
3. **If nobody answers,** the LED **blinks red** for 6 seconds and the phone alarms. Someone
   having a tonic–clonic seizure cannot answer.

If strong seizure-like movement goes on for 20 seconds after an answer, the alert goes
out anyway: a seizure can start while the person is still aware.

**On the phone:** the dashboard (`web/index.html`), or nRF Connect: connect to
*SynapSense*, service `C6B1D0E0`, notifications on characteristic `C6B1D0E1` (text/UTF-8).

| Message | Meaning |
|---|---|
| `S,0` / `S,1` / `S,2` / `S,3` / `S,4` | monitoring / checking / alert / after an alert / sensor fault (repeated every 5 s) |
| `P,n` | the watch is asking (number *n*): a backup-rule alert waiting; no alarm |
| `C,n` | the wearer answered on the watch; no alert |
| `E,n,t,c` | alert number *n*, at *t* ms after the device started, confidence *c* (0–100) |

Alerts raised while the phone is not connected are kept (up to 8) and sent when it
reconnects. If the device ever stops responding, it restarts itself within 2 seconds.
The dashboard also shows live values once a second (score, movement, sensor health) and the
battery level, marked ⚡ while charging (approximate; it reads high while charging).
