#!/usr/bin/env python3
"""Generate SYNTHETIC IMU recordings in the firmware's exact CSV format.

    python3 tools/synth_imu.py --all data/synthetic            # every scenario at 52 Hz
    python3 tools/synth_imu.py --scenario seizure -o s.csv     # one scenario
    python3 tools/synth_imu.py --scenario rest --inject gap,saturate -o bad.csv

Purpose: let B start writing and testing the detector before real recordings exist,
and give tools/check_recording.py known inputs to be tested against.

IMPORTANT: the motions are ILLUSTRATIVE, NOT CLINICAL DATA. Frequencies and
amplitudes are plausible engineering guesses (for example the "seizure" scenario's
clonic jerks slow from 5 Hz to 1.5 Hz). Detection thresholds must be tuned on real
recordings from the XIAO worn on a wrist.

Model: the wrist tilts by an angle theta(t) about the sensor's x axis. Gravity
rotates with it, (0, sin theta, cos theta) g, and the gyro's x axis reads
d(theta)/dt, so the two sensors agree physically. Linear acceleration from the
motion is added on top. Then sensor offsets and noise are added, and values are
quantized to counts (0.488 mg, 70 mdps) and clipped to 16 bits, like the real chip.

Scenarios: rest, walking, brushing, clapping, seizure.
Pure Python 3 standard library.
"""

import argparse
import math
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import imu_csv  # noqa: E402

ACC_G_PER_LSB = 0.000488
GYRO_DPS_PER_LSB = 0.070
ACC_NOISE_G = 0.0015                  # per-sample noise (illustrative)
GYRO_NOISE_DPS = 0.15
ACC_OFFSET_G = (0.010, -0.008, 0.012)  # small zero-g offsets
GYRO_BIAS_DPS = (0.6, -0.4, 0.3)      # small zero-rate offsets

DURATIONS = {"rest": 60, "walking": 60, "brushing": 60, "clapping": 30, "seizure": 90}

# Seizure scenario timeline in seconds (also written into the file as labels).
SEIZURE_PHASES = [("rest", 0, 8), ("tonic", 8, 20), ("clonic", 20, 70), ("postictal", 70, 90)]


def smoothstep(x):
    x = min(max(x, 0.0), 1.0)
    return x * x * (3 - 2 * x)


# ---- Motion models: return (theta_deg(t), linear_acc_g(t) -> (x, y, z)) -----------

def model_rest(rng):
    def theta(t):
        return 5.0 + 0.5 * math.sin(2 * math.pi * 0.05 * t)

    def lin(t):
        return (0.0, 0.0, 0.0)
    return theta, lin


def model_walking(rng):
    f = 0.9  # arm swing, Hz; steps at 2f

    def theta(t):
        return 10.0 + 25.0 * math.sin(2 * math.pi * f * t)

    def lin(t):
        step = max(0.0, math.sin(2 * math.pi * 2 * f * t)) ** 3
        return (0.25 * math.sin(2 * math.pi * f * t + math.pi / 2),
                0.05 * math.sin(2 * math.pi * 2 * f * t),
                0.35 * step)
    return theta, lin


def model_brushing(rng):
    f = 4.5          # brushing strokes, Hz
    on, off = 4.0, 1.5

    def env(t):
        c = t % (on + off)
        if c > on:
            return 0.0
        return smoothstep(c / 0.3) * smoothstep((on - c) / 0.3)

    def theta(t):
        return 15.0 + 8.0 * env(t) * math.sin(2 * math.pi * f * t)

    def lin(t):
        e = env(t)
        return (0.9 * e * math.sin(2 * math.pi * f * t + 0.3),
                0.2 * e * math.sin(2 * math.pi * f * t + 1.1),
                0.0)
    return theta, lin


def model_clapping(rng):
    claps = []
    tc = 0.5
    while tc < DURATIONS["clapping"]:
        claps.append((tc, rng.uniform(6.0, 10.0)))
        tc += 0.5 + rng.uniform(-0.05, 0.05)

    def theta(t):
        return 20.0 + 15.0 * math.sin(2 * math.pi * 2.0 * t)

    def lin(t):
        y = 0.0
        for c, a in claps:
            d = t - c
            if 0.0 <= d < 0.1:
                y += a * math.exp(-d / 0.012) * math.sin(2 * math.pi * 18.0 * d)
        return (0.1 * math.sin(2 * math.pi * 2.0 * t), y, 0.0)
    return theta, lin


def model_seizure(rng):
    t_tonic, t_clonic, t_post, t_end = 8.0, 20.0, 70.0, 90.0
    f0, f1 = 5.0, 1.5        # clonic jerk rate slows from 5 Hz to 1.5 Hz
    a0, a1 = 5.0, 2.0        # and the jerks weaken from 5 g to 2 g
    dur = t_post - t_clonic

    def clonic_phase(tau):   # 2*pi * integral of a linearly falling frequency
        return 2 * math.pi * (f0 * tau + (f1 - f0) * tau * tau / (2 * dur))

    def theta(t):
        if t < t_tonic:
            return 5.0
        if t < t_clonic:     # stiffening into a held posture, with fine tremor
            return 5.0 + 35.0 * smoothstep((t - t_tonic) / 2.0) + 1.5 * math.sin(2 * math.pi * 9.0 * t)
        if t < t_post:       # rhythmic jerks around the held posture
            tau = t - t_clonic
            return 40.0 + 25.0 * math.sin(clonic_phase(tau)) ** 3
        return 40.0 - 30.0 * smoothstep((t - t_post) / 10.0)   # slow relaxation

    def lin(t):
        if t_tonic <= t < t_clonic:
            w = 2 * math.pi * 9.0 * t
            return (0.15 * math.sin(w), 0.12 * math.sin(w + 1.0), 0.10 * math.sin(w + 2.0))
        if t_clonic <= t < t_post:
            tau = t - t_clonic
            ph = clonic_phase(tau)
            a = a0 + (a1 - a0) * tau / dur
            jerk = math.sin(ph) ** 3 + 0.3 * math.sin(2 * ph)   # sharper than a sine
            return (a * jerk, 0.4 * a * math.sin(ph + 0.5), 0.2 * a * math.sin(2 * ph))
        if t >= t_post:
            return (0.01 * math.sin(2 * math.pi * 0.3 * t), 0.0, 0.0)
        return (0.0, 0.0, 0.0)
    return theta, lin


MODELS = {"rest": model_rest, "walking": model_walking, "brushing": model_brushing,
          "clapping": model_clapping, "seizure": model_seizure}


# ---- Sensor simulation --------------------------------------------------------------

def quantize(value, per_lsb):
    c = int(round(value / per_lsb))
    return max(imu_csv.INT16_MIN, min(imu_csv.INT16_MAX, c))


def simulate(scenario, odr_hz=52, seconds=None, seed=1, t0_ms=1000):
    """Return a list of (t_ms, ax, ay, az, gx, gy, gz) rows in counts."""
    rng = random.Random(seed)
    theta, lin = MODELS[scenario](rng)
    seconds = seconds if seconds is not None else DURATIONS[scenario]
    n = int(seconds * odr_hz)
    h = 1e-4
    rows = []
    for i in range(n):
        t = i / odr_hz
        th = math.radians(theta(t))
        dth = (theta(t + h) - theta(t - h)) / (2 * h)      # deg/s
        lx, ly, lz = lin(t)
        acc = (lx, math.sin(th) + ly, math.cos(th) + lz)
        gyr = (dth, 0.05 * dth, 0.0)
        acc = [acc[k] + ACC_OFFSET_G[k] + rng.gauss(0, ACC_NOISE_G) for k in range(3)]
        gyr = [gyr[k] + GYRO_BIAS_DPS[k] + rng.gauss(0, GYRO_NOISE_DPS) for k in range(3)]
        # Timestamp as the firmware takes it: ms clock read just after each sample,
        # with up to ~1 ms of scheduling delay.
        t_ms = t0_ms + int(math.floor(i * 1000.0 / odr_hz + rng.uniform(0.0, 0.9)))
        rows.append((t_ms,) + tuple(quantize(a, ACC_G_PER_LSB) for a in acc)
                    + tuple(quantize(g, GYRO_DPS_PER_LSB) for g in gyr))
    return rows


def inject(rows, faults, odr_hz):
    """Insert known faults (for testing check_recording.py)."""
    rows = list(rows)
    n = len(rows)
    if "gap" in faults:              # lose 0.5 s of samples in the middle
        a = n // 2
        del rows[a:a + odr_hz // 2]
    if "saturate" in faults:         # three clipped samples
        for i in range(n // 4, n // 4 + 3):
            r = list(rows[i]); r[1] = imu_csv.INT16_MAX; rows[i] = tuple(r)
    if "duplicate" in faults:        # one line repeated
        i = n // 3
        rows.insert(i, rows[i])
    if "frozen" in faults:           # 4 s of identical values
        i = (3 * len(rows)) // 4
        for k in range(i + 1, min(len(rows), i + 4 * odr_hz)):
            rows[k] = (rows[k][0],) + rows[i][1:]
    return rows


def write(path, scenario, rows, odr_hz, seed, faults=()):
    extra = (f"synthetic scenario={scenario} seed={seed} "
             f"note=illustrative-motion-NOT-clinical-data")
    if faults:
        extra += " injected=" + ",".join(sorted(faults))
    lines = imu_csv.header_lines("synthetic", odr_hz, reset_cause="none", imu_ok=1, extra=extra)
    if scenario == "seizure":
        lines.insert(-1, "# labels=" + ",".join(f"{p}:{a}-{b}s" for p, a, b in SEIZURE_PHASES))
    with open(path, "w", encoding="utf-8") as f:
        for line in lines:
            f.write(line + "\n")
        for r in rows:
            f.write(",".join(str(v) for v in r) + "\n")


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    g = p.add_mutually_exclusive_group(required=True)
    g.add_argument("--scenario", choices=sorted(MODELS))
    g.add_argument("--all", metavar="DIR", help="write every scenario into DIR")
    p.add_argument("-o", "--output", help="output file (with --scenario)")
    p.add_argument("--odr", type=int, default=52, choices=[26, 52, 104])
    p.add_argument("--seconds", type=float, help="override the scenario's default duration")
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--inject", default="", help="comma list: gap,saturate,duplicate,frozen")
    args = p.parse_args(argv)
    faults = {f for f in args.inject.split(",") if f}
    unknown = faults - {"gap", "saturate", "duplicate", "frozen"}
    if unknown:
        p.error("unknown fault(s): " + ",".join(sorted(unknown)))

    if args.all:
        os.makedirs(args.all, exist_ok=True)
        for sc in sorted(MODELS):
            rows = inject(simulate(sc, args.odr, args.seconds, args.seed), faults, args.odr)
            path = os.path.join(args.all, f"synthetic_{sc}_{args.odr}hz.csv")
            write(path, sc, rows, args.odr, args.seed, faults)
            print(f"wrote {path} ({len(rows)} samples)")
        return 0
    if not args.output:
        p.error("--scenario needs -o/--output")
    rows = inject(simulate(args.scenario, args.odr, args.seconds, args.seed), faults, args.odr)
    write(args.output, args.scenario, rows, args.odr, args.seed, faults)
    print(f"wrote {args.output} ({len(rows)} samples)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
