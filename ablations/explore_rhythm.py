#!/usr/bin/env python3
"""Which rhythm measure should the Level 2 score use? An ablation on real feature values.

    python3 ablations/explore_rhythm.py

Replays every evaluation recording (24 synthetic seizure sequences, the synthetic activities,
the team's recordings and, when present, 45 h of real WISDM activity) through the real code
with --features, then compares candidate scores built like Level 1's
(score = 100 x intensity x rhythm, intensity unchanged) but with different rhythm measures:
  * axis      Level 1: autocorrelation peak of the three axes, 1.5-6 Hz
  * magnitude autocorrelation peak of the acceleration magnitude, 0.75-6 Hz
  * timing    regularity of the jerk gaps around their trend, if the jerk rate is 0.75-6 Hz
  * best      the largest of the three
For each: how many clonic windows reach 70, and, as detectors with 8-of-10 and 16-of-20
confirmation, synthetic seizures detected and false alarms (synthetic, team, real WISDM).
"""

import csv
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, HERE)
import explore_persistence as EP  # noqa: E402
import run_eval  # noqa: E402


def ramp(v, lo, hi):
    return max(0.0, min(1.0, (v - lo) / (hi - lo)))


def intensity(r):
    def lvl(acc, gyro):
        return 0.65 * ramp(acc, 0.20, 0.95) + 0.35 * ramp(gyro, 30.0, 145.0)
    return min(lvl(float(r["acc_rms"]), float(r["gyro_rms"])), lvl(float(r["acc_rms_1s"]), float(r["gyro_rms_1s"])))


def rh_axis(r):
    return ramp(float(r["rhythm"]), 0.25, 0.72)


def rh_mag(r):
    return ramp(float(r["rhythm_mag"]), 0.25, 0.72)


def rh_timing(r):
    rate = float(r["onset_rate"])
    if not (0.75 <= rate <= 6.0) or int(r["onsets"]) < 4:
        return 0.0
    return ramp(float(r["onset_regularity"]), 0.5, 0.9)


CANDIDATES = {"axis (Level 1)": rh_axis, "magnitude": rh_mag, "timing": rh_timing,
              "best of the three": lambda r: max(rh_axis(r), rh_mag(r), rh_timing(r))}


def features(exe, item, tmp):
    key, path, labels, kind = item
    out = os.path.join(tmp, key.replace("/", "_") + ".f.csv")
    subprocess.run([exe, path, "--labels", labels, "--features", out, "--quiet"], check=True, capture_output=True)
    with open(out, encoding="utf-8") as f:
        rows = list(csv.DictReader(f))
    os.remove(out)
    labs = []
    with open(labels, encoding="utf-8") as f:
        for line in f:
            if line[:1].isdigit():
                a, b, n = line.strip().split(",")[:3]
                labs.append((int(a), int(b), n))
    return key, kind, rows, labs


def main():
    exe = run_eval.build_replay()
    files = run_eval.synthetic_set(False) + run_eval.recordings() + run_eval.external()
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        data = list(ex.map(lambda it: features(exe, it, tmp), files))
    print(f"{len(data)} recordings replayed")
    for name, rh in CANDIDATES.items():
        clonic_hi = clonic_n = 0
        per_file = []
        for key, kind, rows, labs in data:
            scores = [100.0 * intensity(r) * rh(r) if r["ok"] == "1" else 0.0 for r in rows]
            c0 = [l[0] for l in labs if l[2] == "clonic_start"]
            c1 = [l[0] for l in labs if l[2] == "clonic_end"]
            if c0 and c1:
                for r, s in zip(rows, scores):
                    if c0[0] + 2000 <= int(r["t_ms"]) <= c1[0]:
                        clonic_n += 1
                        clonic_hi += s >= 70
            # explore_persistence.score() expects (key, kind, [(t, score, valid, label)], labs)
            per_file.append((key, kind, [(int(r["t_ms"]), int(s), 1, r["label"]) for r, s in zip(rows, scores)], labs))
        print(f"\n== rhythm: {name}: {clonic_hi}/{clonic_n} clonic windows score >= 70 "
              f"({100.0 * clonic_hi / max(clonic_n, 1):.0f}%)")
        for rule_name, rule in (("8 of 10", lambda s: EP.alerts_pm(s, 8, 10)),
                                ("16 of 20", lambda s: EP.alerts_pm(s, 16, 20))):
            print(f"   {rule_name:9s} {EP.score(per_file, rule)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
