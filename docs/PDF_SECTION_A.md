# One-page PDF: Task A section (sensors, sampling rate, window length)

Draft text for C to merge into the one-page PDF (about 150 words).

---

**Sensing.** SynapSense uses the motion sensor built into the XIAO nRF52840 Sense
(LSM6DS3TR-C): a 3-axis accelerometer (±16 g) and a 3-axis gyroscope (±2000 °/s). These
wide ranges keep even violent convulsive movement from being cut off: hard shaking of
the device by hand peaked at 11.8 g and about 2,060 °/s with no clipped readings
(2026-12-06). The microphone is not used.

**Sampling rate.** Both sensors are read 52 times per second. Convulsive jerks happen a
few times per second (the vigorous shaking we measured was at 4.7 Hz, with 99% of its
energy below 10 Hz), so 52 Hz captures about ten readings per jerk and stays well above
the Nyquist limit, while using half the power of 104 Hz. The sensor signals each new
reading with an interrupt, so every reading is captured exactly once and time-stamped.

**Window.** The device keeps the last 10 seconds of readings in memory. Every second the
detector analyses the most recent 4 seconds, so each decision is based on several
seconds of movement rather than a single reading. Lost or clipped readings and sensor
faults are detected and reported separately from seizure alerts, and the 4 seconds of
readings behind every alert are saved with its time.
