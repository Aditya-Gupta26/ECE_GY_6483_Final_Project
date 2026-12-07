#!/usr/bin/env python3
"""Ablation of the confirmation (persistence) rule, before changing the firmware.

    python3 ablations/explore_persistence.py

Replays every evaluation recording (synthetic set, the team's recordings, and WISDM when
present) through the real detector, keeps the detector's per-second score, and applies
different confirmation rules to it:
  * "Level 1": Candidate needs an unbroken run of scores >= 70, alert after 3 s in it
    (4 consecutive runs), then cooldown until the score stays <= 35 for 10 s;
  * "P of M": alert when at least P of the last M runs scored >= 70 (gaps allowed), same
    cooldown, one alert per episode.
Prints, per rule: synthetic seizures detected and latency, false alarms on synthetic
activities, on WISDM (real) and on the team's recordings, and alerts in the hand-shake
checks. The score itself is unchanged here; only the rule that turns scores into alerts.
"""

import json
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))
import run_eval  # noqa: E402


def per_second(exe, item, tmp):
    key, path, labels, kind = item
    out = os.path.join(tmp, key.replace("/", "_") + ".ps.csv")
    subprocess.run([exe, path, "--labels", labels, "--per-second", out, "--quiet"], check=True,
                   capture_output=True)
    rows = []
    with open(out, encoding="utf-8") as f:
        next(f)
        for line in f:
            t, state, score, valid, ev, label = line.rstrip("\n").split(",", 5)
            rows.append((int(t), int(score), int(valid), label))
    os.remove(out)
    labs = []
    with open(labels, encoding="utf-8") as f:
        for line in f:
            if line[:1].isdigit():
                a, b, n = line.strip().split(",")[:3]
                labs.append((int(a), int(b), n))
    return key, kind, rows, labs


def alerts_level1(scores):
    out, state, since, quiet = [], "mon", 0, 0
    for k, s in enumerate(scores):
        if state == "mon":
            if s >= 70:
                state, since = "cand", k
        elif state == "cand":
            if s < 70:
                state = "mon"
            elif k - since >= 3:
                out.append(k)
                state, quiet = "cool", 0
        else:
            quiet = quiet + 1 if s <= 35 else 0
            if quiet >= 10:
                state = "mon"
    return out


def alerts_pm(scores, P, M):
    out, armed, quiet, win = [], True, 0, []
    for k, s in enumerate(scores):
        win.append(s >= 70)
        if len(win) > M:
            win.pop(0)
        if armed and sum(win) >= P:
            out.append(k)
            armed, quiet, win = False, 0, []
        elif not armed:
            quiet = quiet + 1 if s <= 35 else 0
            if quiet >= 10:
                armed = True
    return out


def score(data, rule):
    det, lats, seiz, fa_syn, fa_real, fa_rec, checks, real_h = 0, [], 0, 0, 0, 0, 0, 0.0
    for key, kind, rows, labs in data:
        t = [r[0] for r in rows]
        al = rule([r[1] for r in rows])
        seizure = [l for l in labs if "seizure" in l[2]]
        onset = [l[0] for l in labs if l[2] == "clonic_start"]
        if seizure:
            seiz += 1
            inside = [t[k] for k in al if seizure[0][0] <= t[k] <= seizure[0][1]]
            if inside:
                det += 1
                lats.append((inside[0] - (onset[0] if onset else seizure[0][0])) / 1000.0)
            continue
        check = [l for l in labs if l[2].startswith("check")]
        for k in al:
            if any(a <= t[k] <= b for a, b, _ in check):
                checks += 1
            elif key.startswith("wisdm/"):
                fa_real += 1
            elif key.startswith("synthetic/"):
                fa_syn += 1
            else:
                fa_rec += 1
        if key.startswith("wisdm/") and len(t) > 1:
            real_h += (t[-1] - t[0]) / 3.6e6
    lats.sort()
    med = lats[len(lats) // 2] if lats else float("nan")
    return (f"{det:2d}/{seiz} seizures (latency median {med:4.1f} s) | false alarms: synthetic {fa_syn:3d}, "
            f"real WISDM {fa_real:3d} ({fa_real / real_h if real_h else 0:.2f}/h), team recordings {fa_rec} | "
            f"hand-shake checks {checks}")


def main():
    exe = run_eval.build_replay()
    files = run_eval.synthetic_set(False) + run_eval.recordings() + run_eval.external()
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        data = list(ex.map(lambda it: per_second(exe, it, tmp), files))
    rules = [("Level 1 (4 in a row)", alerts_level1)]
    for P, M in ((4, 5), (6, 8), (8, 10), (12, 15), (16, 20), (20, 25)):
        rules.append((f"{P} of {M}", lambda s, P=P, M=M: alerts_pm(s, P, M)))
    for name, rule in rules:
        print(f"{name:22s} {score(data, rule)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
