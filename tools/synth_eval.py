#!/usr/bin/env python3
"""Generate the synthetic evaluation set: seizure sequences and everyday activities.

    python3 tools/synth_eval.py OUTDIR            # the standard set (fixed seeds)
    python3 tools/synth_eval.py OUTDIR --quick    # a smaller set for quick checks

Every file is a recording in the firmware's CSV format plus a label file
(<name>.labels.csv: start_ms,end_ms,label) for tools/replay/replay_detector.

THESE ARE SYNTHETIC SIGNALS, NOT CLINICAL DATA. They follow the ranges in
reports/Strengthening tonic clonic detection.md so that the detector logic can be
checked against the published pattern; they cannot show clinical sensitivity.

Seizure sequences (one per seed; ranges from the report's "Validation" section):
  * optional quiet lead-in, then a tonic phase of 4-60 s, absent in about a quarter of
    cases: an orientation step of 20-70 degrees, then a hold with fine trembling;
  * a clonic phase of 15-90 s: jerks whose rate falls from 3.5-6 Hz to 0.7-2 Hz with
    exponentially growing gaps, each jerk a short pulse, wrist amplitude 0.3-3 g RMS;
  * in about a third of cases the jerking stops early on the sensor arm;
  * afterwards stillness for 30-120 s in about nine in ten cases, otherwise agitation.

Everyday activities, the negatives (from the report's brushing and false-alarm sections):
  * brushing: forearm raised, strokes at one rate in 3.4-5.9 Hz with 26% stroke-to-stroke
    spread (230 +/- 60 ms), main axis and wrist angle switching every 2-5 s, pauses to
    rinse; gentle, normal and vigorous amplitudes;
  * a steady hand shake at 4-6 Hz like the team's 2026-12-06 test (voluntary: no tonic
    step, no slowing, normal movement afterwards);
  * clapping bursts, shaking water off the hands, walking, running, hair brushing,
    typing, wrist drops onto a table, rest, scrubbing dishes, stirring, eating (hand to
    mouth), hammering, cycling (handlebar vibration), a car or bus ride, and sleep with
    turning over.

Model: orientation is roll/pitch of the wrist; gravity rotates with it and the gyro reads
the angle rates, so the two sensors agree. Linear acceleration is added in the sensor
frame. Offsets, noise, quantization (0.488 mg, 70 mdps) and 16-bit clipping as the chip.
Pure Python 3 standard library.
"""

import argparse
import math
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import imu_csv  # noqa: E402

ODR = 52
ACC_G_PER_LSB = 0.000488
GYRO_DPS_PER_LSB = 0.070
ACC_NOISE_G = 0.0015
GYRO_NOISE_DPS = 0.15
T0_MS = 100000          # recordings start at board time 100 s


# ---------------------------------------------------------------------------------------
# A timeline is a list of segments. Each segment knows its duration and returns, for a
# local time u (seconds from its start), (roll_deg, pitch_deg, (lx, ly, lz) g) where the
# angles are ABSOLUTE wrist angles. Segments are joined in order.
# ---------------------------------------------------------------------------------------

def smoothstep(x):
    x = min(max(x, 0.0), 1.0)
    return x * x * (3 - 2 * x)


class Segment:
    def __init__(self, duration, fn, label=None):
        self.duration = duration
        self.fn = fn
        self.label = label


def still(duration, roll, pitch, rng, breathing=0.004, label=None):
    ph = rng.uniform(0, 2 * math.pi)

    def fn(u):
        b = breathing * math.sin(2 * math.pi * 0.25 * u + ph)
        return roll, pitch, (b, 0.5 * b, 0.0)
    return Segment(duration, fn, label)


def move_to(duration, a, b, label=None):
    """Smooth change of orientation from a=(roll,pitch) to b."""
    def fn(u):
        s = smoothstep(u / duration)
        return a[0] + (b[0] - a[0]) * s, a[1] + (b[1] - a[1]) * s, (0.0, 0.0, 0.0)
    return Segment(duration, fn, label)


def unit(v):
    n = math.sqrt(sum(a * a for a in v)) or 1.0
    return [a / n for a in v]


def perpendicular(v, rng):
    """A random unit vector perpendicular to the unit vector v."""
    r = unit([rng.gauss(0, 1) for _ in range(3)])
    d = sum(a * b for a, b in zip(r, v))
    return unit([a - d * b for a, b in zip(r, v)])


def pulse(x):
    """One jerk over x in [0, 1): the wrist is pushed one way and then brought back, so the
    acceleration is biphasic (a sharp positive lobe, then a weaker negative one)."""
    if x < 0.0 or x >= 1.0:
        return 0.0
    return math.sin(2 * math.pi * x) * math.exp(-2.0 * x)


def seizure_timeline(rng):
    """One seizure sequence. Returns (segments, info)."""
    info = {}
    roll0, pitch0 = rng.uniform(-20, 20), rng.uniform(-15, 15)
    segs = [still(rng.uniform(20, 40), roll0, pitch0, rng, label="rest")]
    roll, pitch = roll0, pitch0
    has_tonic = rng.random() >= 0.25
    info["tonic"] = has_tonic
    seizure_segs = []
    if has_tonic:
        step = rng.uniform(20, 70)
        ang = rng.uniform(0, 2 * math.pi)
        r1, p1 = roll + step * math.cos(ang), pitch + step * math.sin(ang)
        t_dur = rng.uniform(4, 60)
        tremor_g = rng.uniform(0.01, 0.12)
        info["tonic_s"] = round(t_dur, 1)
        seizure_segs.append(move_to(1.5, (roll, pitch), (r1, p1)))
        f_tr = rng.uniform(6, 9)

        def tonic_fn(u, r1=r1, p1=p1, tremor_g=tremor_g, f_tr=f_tr, t_dur=t_dur):
            f = f_tr - (f_tr - 4.0) * (u / t_dur)          # vibratory build-up, 8 -> 4 Hz
            w = 2 * math.pi * f * u
            a = tremor_g * smoothstep(u / 3.0)
            return (r1 + 0.6 * math.sin(w), p1 + 0.4 * math.sin(w + 1.0),
                    (a * math.sin(w), 0.7 * a * math.sin(w + 1.3), 0.5 * a * math.sin(w + 2.1)))
        seizure_segs.append(Segment(t_dur, tonic_fn))
        roll, pitch = r1, p1

    # clonic phase: jerk onsets with exponentially growing intervals
    c_dur = rng.uniform(15, 90)
    f0, f1 = rng.uniform(3.5, 6.0), rng.uniform(0.7, 2.0)
    k = math.log(f0 / f1) / c_dur
    onsets, t = [], 0.0
    while t < c_dur:
        onsets.append(t)
        t += math.exp(k * t) / f0
    target_rms = math.exp(rng.uniform(math.log(0.3), math.log(3.0)))
    truncated = rng.random() < 1.0 / 3.0
    stop_at = c_dur * rng.uniform(0.6, 0.8) if truncated else c_dur
    # A whole arm jerks: every jerk has its own direction, spread around a main axis, plus a
    # smaller sideways part a quarter of a jerk later (the limb also rotates). Not a perfectly
    # one-axis motion, which no real limb makes.
    axis = unit([rng.gauss(0, 1) for _ in range(3)])
    # How much real jerks vary in direction is not published; this covers near-identical
    # (0.05) to clearly varying (0.3) directions. Level 1's rhythm measure depends on it a
    # lot (docs/EVALUATION.md), which is why Level 2 needs a direction-independent rhythm.
    spread = rng.uniform(0.05, 0.3)
    side = rng.uniform(0.1, 0.35)
    dirs = [unit([a + rng.gauss(0, spread) for a in axis]) for _ in onsets]
    perps = [perpendicular(d, rng) for d in dirs]
    info.update(clonic_s=round(c_dur, 1), f_start=round(f0, 2), f_end=round(f1, 2),
                rms_g=round(target_rms, 2), truncated=truncated, spread=round(spread, 2))
    width = 0.12

    def raw_jerk(u):
        """(vector acceleration before scaling, the main-axis component)"""
        v = [0.0, 0.0, 0.0]
        main = 0.0
        for i, o in enumerate(onsets):
            if o > u:
                break
            if u - o < width * 1.25:
                p1 = pulse((u - o) / width)
                p2 = side * pulse((u - o) / width - 0.25)
                for k in range(3):
                    v[k] += p1 * dirs[i][k] + p2 * perps[i][k]
                main += p1
        return v, main
    sample = [raw_jerk(i / ODR)[0] for i in range(int(min(4.0, c_dur) * ODR))]
    m = [sum(x[k] for x in sample) / len(sample) for k in range(3)]
    rms = math.sqrt(sum(sum((x[k] - m[k]) ** 2 for k in range(3)) for x in sample) / len(sample)) or 1.0
    gain = target_rms / rms

    def clonic_fn(u, roll=roll, pitch=pitch):
        if u >= stop_at:
            return roll, pitch, (0.0, 0.0, 0.0)
        v, main = raw_jerk(u)
        fade = 1.0 - 0.3 * u / c_dur
        rel = main * fade                          # -1..1, the jerk's shape
        return (roll + 6.0 * rel * math.copysign(1, axis[0]), pitch + 3.0 * rel,
                tuple(gain * fade * x for x in v))
    clonic = Segment(c_dur, clonic_fn)
    clonic.onsets = onsets          # jerk times, for the tests
    clonic.stop_at = stop_at
    seizure_segs.append(clonic)

    post_still = rng.random() < 0.9
    info["still_after"] = post_still
    if post_still:
        seizure_segs.append(still(rng.uniform(30, 120), roll, pitch, rng))
    else:
        agit_dur = rng.uniform(20, 60)

        def agit(u, roll=roll, pitch=pitch, ph=rng.uniform(0, 6)):
            return (roll + 25 * math.sin(0.7 * u + ph), pitch + 15 * math.sin(0.4 * u),
                    (0.3 * math.sin(1.3 * u + ph), 0.2 * math.sin(0.9 * u), 0.15 * math.sin(2.1 * u)))
        seizure_segs.append(Segment(agit_dur, agit))
    # one label over the whole seizure, and the clonic start point
    seizure_segs[0].label = "seizure"
    segs.extend(seizure_segs)
    segs.append(still(10, roll, pitch, rng))     # tail so the episode can close
    return segs, info, clonic


def brushing_timeline(rng, level):
    amp = {"gentle": (0.25, 0.4), "normal": (0.5, 0.8), "vigorous": (1.0, 2.0)}[level]
    a_peak = rng.uniform(*amp)
    f = rng.uniform(3.4, 5.9)
    dur = rng.uniform(90, 180)
    roll0, pitch0 = rng.uniform(-30, 30), rng.uniform(45, 75)     # forearm raised
    # plan of surfaces: each 2-5 s with a new axis and wrist angle; pauses every 30-40 s
    plan, t = [], 0.0
    next_pause = rng.uniform(30, 40)
    while t < dur:
        if t >= next_pause:
            plan.append(("pause", t, rng.uniform(2, 5)))
            t += plan[-1][2]
            next_pause = t + rng.uniform(30, 40)
            continue
        d = rng.uniform(2, 5)
        axis = unit([rng.gauss(0, 1) for _ in range(3)])
        plan.append(("stroke", t, d, axis, roll0 + rng.uniform(-35, 35), pitch0 + rng.uniform(-20, 20),
                     perpendicular(axis, rng), rng.uniform(0.15, 0.45)))
        t += d
    # stroke phase with 26% stroke-to-stroke spread
    phases, ph, tt = [], 0.0, 0.0
    while tt < dur + 1:
        period = max(0.08, rng.gauss(1.0 / f, 0.26 / f))
        phases.append((tt, period))
        tt += period

    def phase_at(u):
        lo, hi = 0, len(phases) - 1
        while lo < hi:
            mid = (lo + hi + 1) // 2
            if phases[mid][0] <= u:
                lo = mid
            else:
                hi = mid - 1
        t0, p = phases[lo]
        return lo + (u - t0) / p

    def orient(item):
        return (roll0, pitch0 - 30) if item[0] == "pause" else (item[4], item[5])

    def fn(u):
        k = 0
        for i, item in enumerate(plan):
            if item[1] <= u:
                k = i
            else:
                break
        cur = plan[k]
        # the wrist turns to the new surface over 0.4 s instead of jumping
        prev = orient(plan[k - 1]) if k > 0 else (roll0, pitch0)
        tgt = orient(cur)
        b = smoothstep((u - cur[1]) / 0.4)
        r = prev[0] + (tgt[0] - prev[0]) * b
        p = prev[1] + (tgt[1] - prev[1]) * b
        if cur[0] == "pause":
            return r, p, (0.0, 0.0, 0.0)
        _, start, d, axis, _, _, perp, ell = cur
        e = smoothstep((u - start) / 0.3) * smoothstep((start + d - u) / 0.3)
        ph = 2 * math.pi * phase_at(u)
        s, c = math.sin(ph), math.cos(ph)
        a, b = a_peak * e * s, a_peak * e * ell * c          # elliptical, not a straight line
        return (r + 4.0 * e * s, p + 2.0 * e * s,
                tuple(a * axis[k] + b * perp[k] for k in range(3)))
    segs = [still(rng.uniform(5, 15), roll0, pitch0 - 40, rng),
            move_to(1.0, (roll0, pitch0 - 40), (roll0, pitch0)),
            Segment(dur, fn, label="brushing_" + level),
            move_to(1.0, orient(plan[-1]), (roll0, pitch0 - 40)),
            still(10, roll0, pitch0 - 40, rng)]
    return segs, {"f": round(f, 2), "peak_g": round(a_peak, 2), "s": round(dur, 1)}


def periodic_timeline(name, rng, f, peak_g, dur, roll, pitch, axis=(1.0, 0.3, 0.1),
                      rot=8.0, after="move"):
    axis = unit(list(axis))
    perp = perpendicular(axis, rng)
    ell = rng.uniform(0.15, 0.4)                     # elliptical, not a straight line

    def fn(u):
        e = smoothstep(u / 0.5) * smoothstep((dur - u) / 0.5)
        s, c = math.sin(2 * math.pi * f * u), math.cos(2 * math.pi * f * u)
        a, b = peak_g * e * s, peak_g * e * ell * c
        return (roll + rot * e * s, pitch + 0.5 * rot * e * s,
                tuple(a * axis[k] + b * perp[k] for k in range(3)))
    segs = [still(10, roll, pitch, rng), Segment(dur, fn, label=name)]
    if after == "move":   # normal voluntary movement afterwards, not stillness
        def mv(u, ph=rng.uniform(0, 6)):
            return (roll + 20 * math.sin(0.8 * u + ph), pitch + 10 * math.sin(0.5 * u),
                    (0.15 * math.sin(1.7 * u), 0.1 * math.sin(1.1 * u + ph), 0.05 * math.sin(2.3 * u)))
        segs.append(Segment(30, mv))
    else:
        segs.append(still(30, roll, pitch, rng))
    return segs


def bursts_timeline(name, rng, f, peak_g, burst_s, gap_s, count, roll, pitch, impulse=False):
    segs = [still(10, roll, pitch, rng)]
    for i in range(count):
        if impulse:
            def fn(u, ph=rng.uniform(0, 0.1)):
                x = (u * f + ph) % 1.0
                a = peak_g * math.exp(-x * 25) * math.sin(2 * math.pi * 18 * x / f)
                return roll, pitch, (0.1 * a, a, 0.05 * a)
        else:
            def fn(u):
                e = smoothstep(u / 0.2) * smoothstep((burst_s - u) / 0.2)
                a = peak_g * e * math.sin(2 * math.pi * f * u)
                return roll + 10 * e * math.sin(2 * math.pi * f * u), pitch, (a, 0.3 * a, 0.1 * a)
        segs.append(Segment(burst_s, fn, label=name))
        segs.append(still(gap_s, roll, pitch, rng))
    return segs


def gait_timeline(name, rng, swing_f, swing_deg, step_g, dur):
    def fn(u):
        s = math.sin(2 * math.pi * swing_f * u)
        step = max(0.0, math.sin(2 * math.pi * 2 * swing_f * u)) ** 6
        return (5 + swing_deg * s, -10 + 0.3 * swing_deg * s,
                (0.3 * swing_deg / 25 * math.cos(2 * math.pi * swing_f * u), 0.05 * s, step_g * step))
    return [still(10, 5, -10, rng), Segment(dur, fn, label=name), still(10, 5, -10, rng)]


def typing_timeline(rng, dur):
    keys = sorted(rng.uniform(0, dur) for _ in range(int(dur * 5)))

    def fn(u):
        a = 0.0
        for k in keys:
            if k > u:
                break
            if u - k < 0.05:
                a += 0.08 * math.exp(-(u - k) * 60)
        return 2 + 2 * math.sin(0.3 * u), -5, (0.02 * math.sin(3 * u), 0.03 * math.sin(2 * u), a)
    return [still(5, 2, -5, rng), Segment(dur, fn, label="typing"), still(5, 2, -5, rng)]


def drops_timeline(rng, count):
    segs = [still(5, 0, 0, rng)]
    for _ in range(count):
        segs.append(move_to(0.4, (0, 0), (0, 70), label="wrist_drop"))

        def impact(u):
            a = 4.0 * math.exp(-u * 40) * math.sin(2 * math.pi * 30 * u)
            return 0, 0, (0.2 * a, 0.1 * a, a)
        segs.append(move_to(0.25, (0, 70), (0, 0)))
        segs.append(Segment(0.4, impact))
        segs.append(still(rng.uniform(3, 6), 0, 0, rng))
    return segs


def irregular_timeline(name, rng, f_lo, f_hi, peak_g, dur, roll, pitch, axis_jitter=0.6, rot=12.0):
    """Rhythmic but irregular hand work (scrubbing dishes, stirring): the rate wanders inside
    [f_lo, f_hi], the direction wanders, with short pauses."""
    knots = [(0.0, rng.uniform(f_lo, f_hi))]
    while knots[-1][0] < dur:
        knots.append((knots[-1][0] + rng.uniform(1.0, 3.0), rng.uniform(f_lo, f_hi)))
    pauses = [rng.uniform(0, dur) for _ in range(int(dur / 15))]
    base = [rng.gauss(0, 1) for _ in range(3)]

    def rate(u):
        for (t0, f0), (t1, f1) in zip(knots, knots[1:]):
            if t0 <= u < t1:
                return f0 + (f1 - f0) * (u - t0) / (t1 - t0)
        return knots[-1][1]
    phase = [0.0]
    last = [0.0]

    def fn(u):
        # integrate the wandering rate (u only moves forward within a render)
        if u < last[0]:
            phase[0], last[0] = 0.0, 0.0
        phase[0] += 2 * math.pi * rate(u) * (u - last[0])
        last[0] = u
        e = smoothstep(u / 0.5) * smoothstep((dur - u) / 0.5)
        for pz in pauses:   # a 1.5 s pause, faded in and out (no instant jump of the wrist)
            if pz - 0.3 <= u < pz + 1.8:
                fade = max(smoothstep((pz - u) / 0.3), smoothstep((u - pz - 1.5) / 0.3))
                e *= 0.1 + 0.9 * fade
        ax = [base[k] + axis_jitter * math.sin(0.3 * u + k) for k in range(3)]
        n = math.sqrt(sum(a * a for a in ax)) or 1.0
        a = peak_g * e * math.sin(phase[0])
        return (roll + rot * e * math.sin(phase[0]), pitch + 0.5 * rot * e * math.cos(phase[0]),
                (a * ax[0] / n, a * ax[1] / n, a * ax[2] / n))
    return [still(5, roll, pitch, rng), Segment(dur, fn, label=name), still(5, roll, pitch, rng)]


def eating_timeline(rng, dur):
    """Hand to mouth every 4-10 s (forearm raised briefly), small movements in between."""
    segs = [still(5, 0, -10, rng)]
    t = 0.0
    while t < dur:
        up = rng.uniform(0.8, 1.5)
        mouth = (rng.uniform(-20, 20), rng.uniform(50, 75))
        segs.append(move_to(up, (0, -10), mouth, label="eating"))
        segs.append(still(rng.uniform(1, 3), mouth[0], mouth[1], rng, breathing=0.02, label="eating"))
        segs.append(move_to(up, mouth, (0, -10), label="eating"))
        gap = rng.uniform(3, 8)
        segs.append(typing_like(gap, rng, label="eating"))
        t += 2 * up + gap + 2
    return segs + [still(5, 0, -10, rng)]


def typing_like(dur, rng, label=None):
    keys = sorted(rng.uniform(0, dur) for _ in range(int(dur * 2)))

    def fn(u):
        a = 0.0
        for k in keys:
            if k > u:
                break
            if u - k < 0.08:
                a += 0.12 * math.exp(-(u - k) * 40)
        return 0, -10, (0.03 * math.sin(2 * u), a, 0.02 * math.sin(3 * u))
    return Segment(dur, fn, label)


def hammering_timeline(rng, dur):
    f = rng.uniform(1.0, 2.2)

    def fn(u):
        x = (u * f) % 1.0
        swing = math.sin(math.pi * min(x / 0.7, 1.0))
        hit = 6.0 * math.exp(-(x - 0.7) * 60) * math.sin(2 * math.pi * 25 * (x - 0.7)) if x >= 0.7 else 0.0
        return 0 + 40 * swing, 20, (0.8 * swing, 0.1 * swing, hit)
    return [still(5, 0, 20, rng), Segment(dur, fn, label="hammering"), still(5, 0, 20, rng)], {"f": round(f, 2)}


def vibration_timeline(name, rng, f_lo, f_hi, g_rms, dur, roll, pitch, bumps=0.0):
    """Vehicle or handlebar vibration: broadband 8-25 Hz shaking plus occasional bumps."""
    comps = [(rng.uniform(f_lo, f_hi), rng.uniform(0, 6), [rng.gauss(0, 1) for _ in range(3)]) for _ in range(6)]
    bump_t = sorted(rng.uniform(0, dur) for _ in range(int(dur * bumps)))

    def fn(u):
        a = [0.0, 0.0, 0.0]
        for f, ph, d in comps:
            v = math.sin(2 * math.pi * f * u + ph)
            for k in range(3):
                a[k] += g_rms * 0.6 * v * d[k] / 3
        for b in bump_t:
            if 0 <= u - b < 0.3:
                a[2] += 1.5 * math.exp(-(u - b) * 15) * math.sin(2 * math.pi * 6 * (u - b))
        return roll + 2 * math.sin(0.5 * u), pitch, tuple(a)
    return [still(5, roll, pitch, rng), Segment(dur, fn, label=name), still(5, roll, pitch, rng)]


def cycling_timeline(rng, dur):
    cad = rng.uniform(1.0, 1.6)   # pedal cadence, Hz: the hands on the bars rock a little
    vib = vibration_timeline("cycling", rng, 8, 20, rng.uniform(0.1, 0.4), dur, 10, -30, bumps=0.2)
    seg = vib[1]

    def fn(u, inner=seg.fn):
        r, p, a = inner(u)
        rock = 0.15 * math.sin(2 * math.pi * cad * u)
        return r + 4 * math.sin(2 * math.pi * cad * u), p, (a[0] + rock, a[1], a[2])
    vib[1] = Segment(dur, fn, label="cycling")
    return vib, {"cadence": round(cad, 2)}


def sleep_turns_timeline(rng, dur):
    segs, t = [], 0.0
    r, p = 0.0, -5.0
    while t < dur:
        hold = rng.uniform(20, 60)
        segs.append(still(hold, r, p, rng, breathing=0.003, label="sleep"))
        r2, p2 = rng.uniform(-80, 80), rng.uniform(-30, 30)
        segs.append(move_to(rng.uniform(1.5, 3.0), (r, p), (r2, p2), label="sleep"))
        r, p = r2, p2
        t += hold + 3
    return segs


# ---------------------------------------------------------------------------------------
# Rendering a timeline into samples and labels
# ---------------------------------------------------------------------------------------

def render(segments, seed):
    rng = random.Random(seed * 7919 + 17)
    total = sum(s.duration for s in segments)
    starts, t = [], 0.0
    for s in segments:
        starts.append(t)
        t += s.duration

    def at(tt):
        for i in range(len(segments) - 1, -1, -1):
            if tt >= starts[i]:
                u = min(tt - starts[i], segments[i].duration)
                return segments[i].fn(u)
        return segments[0].fn(0.0)

    rows = []
    h = 1e-3
    n = int(total * ODR)
    for i in range(n):
        tt = i / ODR
        r, p, lin = at(tt)
        r2, p2, _ = at(tt + h)
        rr, pp = math.radians(r), math.radians(p)
        g = (-math.sin(pp), math.sin(rr) * math.cos(pp), math.cos(rr) * math.cos(pp))
        acc = [g[k] + lin[k] for k in range(3)]
        gyr = [(r2 - r) / h, (p2 - p) / h, 0.0]
        acc = [acc[k] + 0.01 * (k - 1) + rng.gauss(0, ACC_NOISE_G) for k in range(3)]
        gyr = [gyr[k] + (0.6, -0.4, 0.3)[k] + rng.gauss(0, GYRO_NOISE_DPS) for k in range(3)]
        t_ms = T0_MS + int(math.floor(i * 1000.0 / ODR + rng.uniform(0.0, 0.9)))
        rows.append((t_ms,) + tuple(_q(a, ACC_G_PER_LSB) for a in acc) + tuple(_q(x, GYRO_DPS_PER_LSB) for x in gyr))
    labels = []
    for s, st in zip(segments, starts):
        if s.label:
            labels.append([s.label, T0_MS + int(st * 1000), None, s, st])
    return rows, labels, starts, total


def _q(v, per):
    c = int(round(v / per))
    return max(imu_csv.INT16_MIN, min(imu_csv.INT16_MAX, c))


# Optional hook: a function rows -> rows applied just before a file is written (the
# ablation dataset builder uses it to rotate the watch on the wrist, add offsets, ...).
ROW_TRANSFORM = None


def write(outdir, name, rows, labels, note):
    if ROW_TRANSFORM is not None:
        rows = ROW_TRANSFORM(rows)
    path = os.path.join(outdir, name + ".csv")
    lines = imu_csv.header_lines("synthetic", ODR, reset_cause="none", imu_ok=1,
                                 extra="synthetic-eval " + note + " note=NOT-clinical-data")
    with open(path, "w", encoding="utf-8") as f:
        for line in lines:
            f.write(line + "\n")
        for r in rows:
            f.write(",".join(str(v) for v in r) + "\n")
    with open(os.path.join(outdir, name + ".labels.csv"), "w", encoding="utf-8") as f:
        f.write("start_ms,end_ms,label\n")
        for lab in labels:
            f.write(f"{lab[0]},{lab[1]},{lab[2]}\n")
    return path


def make_seizure(outdir, seed):
    rng = random.Random(seed)
    segs, info, clonic = seizure_timeline(rng)
    rows, labs, starts, total = render(segs, seed)
    # the seizure label spans from its first segment to the end of the stillness/agitation
    idx0 = next(i for i, s in enumerate(segs) if s.label == "seizure")
    idx_c = segs.index(clonic)
    t_start = T0_MS + int(starts[idx0] * 1000)
    t_clonic = T0_MS + int(starts[idx_c] * 1000)
    t_end = T0_MS + int((starts[-1]) * 1000)          # start of the closing tail
    note = " ".join(f"{k}={v}" for k, v in info.items())
    t_clonic_end = T0_MS + int((starts[idx_c] + clonic.stop_at) * 1000)   # the jerking stops
    labels = [(t_start, t_end, "seizure"), (t_clonic, t_clonic, "clonic_start"),
              (t_clonic_end, t_clonic_end, "clonic_end")]
    return write(outdir, f"seizure_{seed:03d}", rows, labels, note), info


def make_negative(outdir, kind, seed):
    rng = random.Random(f"{kind}-{seed}")   # its own draws for every kind
    if kind.startswith("brushing_"):
        segs, info = brushing_timeline(rng, kind.split("_", 1)[1])
    elif kind == "hand_shake":
        f = rng.uniform(4.0, 6.0)
        segs, info = periodic_timeline("hand_shake", rng, f, rng.uniform(4.0, 7.0), rng.uniform(10, 30),
                                       0, 10, axis=(1, 0.4, 0.2), rot=20), {"f": round(f, 2)}
    elif kind == "clapping":
        segs, info = bursts_timeline("clapping", rng, rng.uniform(2.5, 4.2), 6.0, 6.0, 5.0, 3, 20, 30,
                                     impulse=True), {}
    elif kind == "water_off":
        segs, info = bursts_timeline("water_off", rng, rng.uniform(4, 6), 3.0, 1.5, 3.0, 3, 0, 20), {}
    elif kind == "walking":
        segs, info = gait_timeline("walking", rng, 0.95, 25, 0.35, 90), {}
    elif kind == "running":
        segs, info = gait_timeline("running", rng, 1.5, 45, 1.2, 90), {}
    elif kind == "hair_brushing":
        segs, info = periodic_timeline("hair_brushing", rng, rng.uniform(1.2, 2.0), 1.0, 60, 30, 70,
                                       axis=(0.2, 1, 0.3), rot=25), {}
    elif kind == "typing":
        segs, info = typing_timeline(rng, 90), {}
    elif kind == "wrist_drops":
        segs, info = drops_timeline(rng, 6), {}
    elif kind == "rest":
        segs, info = [still(300, 3, -5, rng, label="rest")], {}
    elif kind == "scrubbing":           # washing dishes, scrubbing a surface
        segs, info = irregular_timeline("scrubbing", rng, 2.0, 4.5, rng.uniform(0.5, 1.5), 90, 0, 10), {}
    elif kind == "stirring":            # stirring or whisking in a bowl
        segs, info = irregular_timeline("stirring", rng, 1.5, 4.0, rng.uniform(0.3, 1.2), 60, 0, 0,
                                        axis_jitter=1.5, rot=20), {}
    elif kind == "eating":
        segs, info = eating_timeline(rng, 120), {}
    elif kind == "hammering":
        segs, info = hammering_timeline(rng, 45)
    elif kind == "cycling":
        segs, info = cycling_timeline(rng, 120)
    elif kind == "car_ride":
        segs, info = vibration_timeline("car_ride", rng, 10, 25, rng.uniform(0.03, 0.12), 180, 0, -20,
                                        bumps=0.1), {}
    elif kind == "sleep":
        segs, info = sleep_turns_timeline(rng, 300), {}
    else:
        raise ValueError(kind)
    rows, labs, starts, total = render(segs, 1000 + seed * 31 + NEGATIVES.index(kind))
    labels = []
    for lab in labs:
        seg, st = lab[3], lab[4]
        labels.append((lab[1], lab[1] + int(seg.duration * 1000), lab[0]))
    note = " ".join(f"{k}={v}" for k, v in info.items())
    return write(outdir, f"{kind}_{seed:02d}", rows, labels, note), info


NEGATIVES = ["brushing_gentle", "brushing_normal", "brushing_vigorous", "hand_shake", "clapping",
             "water_off", "walking", "running", "hair_brushing", "typing", "wrist_drops", "rest",
             "scrubbing", "stirring", "eating", "hammering", "cycling", "car_ride", "sleep"]


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("outdir")
    p.add_argument("--quick", action="store_true", help="4 seizures, 1 of each negative")
    p.add_argument("--seizures", type=int, default=24)
    p.add_argument("--per-negative", type=int, default=3)
    args = p.parse_args(argv)
    os.makedirs(args.outdir, exist_ok=True)
    n_seiz = 4 if args.quick else args.seizures
    n_neg = 1 if args.quick else args.per_negative
    with open(os.path.join(args.outdir, "manifest.csv"), "w", encoding="utf-8") as m:
        m.write("file,labels,kind,info\n")
        for s in range(1, n_seiz + 1):
            path, info = make_seizure(args.outdir, s)
            m.write(f"{os.path.basename(path)},{os.path.basename(path)[:-4]}.labels.csv,seizure,"
                    f"\"{info}\"\n")
        for kind in NEGATIVES:
            for s in range(1, n_neg + 1):
                path, info = make_negative(args.outdir, kind, s)
                m.write(f"{os.path.basename(path)},{os.path.basename(path)[:-4]}.labels.csv,{kind},"
                        f"\"{info}\"\n")
    print(f"wrote {n_seiz} seizure sequences and {n_neg} x {len(NEGATIVES)} activities to {args.outdir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
