#!/usr/bin/env python3
"""Sequence evidence for the Level 2 safety net: the design study behind DetectorL2's paths 2-4.

    python3 ablations/explore_sequence.py                  # the study (about 2 minutes)
    python3 ablations/explore_sequence.py --write-vectors  # also regenerate the C++ test vectors
    python3 ablations/explore_sequence.py --check          # parity only, synthetic + team (verify.sh)

Before this work every false alarm of the Level 2 detector (synthetic activities and 45 h of
real WISDM activity) came from its safety net, which alerted as soon as 16 of 20 seconds had
a Level 1 score >= 70: steady strong rhythm such as a hand shake, jogging or dribbling. The
fix uses what a convulsive seizure does next (research report, ROADMAP L2-3): the safety net
waits, and alerts when
  2  the jerks slow down (the clonic slowing healthy people can't fake),
  3  the rhythm has gone on for 5 minutes (the emergency threshold), or
  4  the movement stops and stillness starts within 30 s of the last strong window (the
     clonic phase ends with jerks too slow for the Level 1 score) and lasts 20 s
     (immobility after the seizure, about 9 in 10 convulsive seizures).
This script replays every evaluation recording through the firmware's code (the replay tool
gives, per second, the model's probability, the Level 1 score, the window features and the
detector's own alerts), runs the same state machine in Python, and
  * checks that the firmware's DetectorL2 raises exactly the alerts, at the same times and
    by the same paths, as this Python copy, with the model on and with it off;
  * compares the frequency signals the slowing test could use;
  * sweeps the slowing test's two thresholds (they were fixed before the sweep was run);
  * scores the rule before and after, with the model on and with it off (what the safety
    net alone still catches: the "never silent" guarantee for seizures the model misses).
"""

import argparse
import csv
import math
import os
import random
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))
import run_eval  # noqa: E402


def load(exe, item, tmp, model_off_too=True):
    key, path, labels, kind = item
    out = os.path.join(tmp, key.replace("/", "_") + ".f.csv")
    subprocess.run([exe, path, "--labels", labels, "--features", out, "--quiet", "--level", "2"],
                   check=True, capture_output=True)
    with open(out, encoding="utf-8") as f:
        rows = list(csv.DictReader(f))
    off = []
    if model_off_too:
        subprocess.run([exe, path, "--labels", labels, "--features", out, "--quiet", "--level", "2", "--no-model"],
                       check=True, capture_output=True)
        with open(out, encoding="utf-8") as f:
            off = list(csv.DictReader(f))
    os.remove(out)
    labs = []
    with open(labels, encoding="utf-8") as f:
        for line in f:
            if line[:1].isdigit():
                a, b, n = line.strip().split(",")[:3]
                labs.append((int(a), int(b), n))
    sec = []
    for r in rows:
        used = r["valid"] == "1" and r["ok"] == "1"       # the detector computed its features
        onset = float(r["onset_rate"]) if used and int(r["onsets"]) >= 4 and float(r["onset_rate"]) > 0 else None
        f_dom = float(r["f_dom"]) if used and float(r["f_dom"]) > 0 else None
        f_mag = float(r["f_mag"]) if used and float(r["f_mag"]) > 0 else None
        sec.append({"t": int(r["t_ms"]), "valid": r["valid"] == "1", "prob": float(r["prob"]), "l1": int(r["l1"]),
                    "still": used and r["still"] == "1",
                    "rate": onset if (onset and f_dom and abs(onset / f_dom - 1) <= RATE_AGREE) else None,
                    "onset": onset, "f_dom": f_dom, "f_mag": f_mag,
                    "cxx_alert": r["new_event"] == "1", "cxx_path": int(r["path"])})
    for x, r in zip(sec, off):
        x["cxx_off_alert"], x["cxx_off_path"] = r["new_event"] == "1", int(r["path"])
    return key, kind, sec, labs


# Vigorous activity followed by rest, from real data: each WISDM subject's recording of an
# activity joined to the same subject's sitting or standing recording (the risk for the
# stillness path: someone stops a run and sits still).
VIGOROUS = ["jogging", "dribbling", "clapping", "kicking", "playing_catch", "brushing_teeth",
            "folding_clothes", "walking", "stairs"]


def joined_recordings(tmp):
    src = os.path.join(HERE, "external", "wisdm2019", "converted")
    if not os.path.isdir(src):
        return []
    items = []
    for name in sorted(os.listdir(src)):
        m = re.match(r"wisdm_(\d+)_([a-z_]+)\.csv$", name)
        if not m or m.group(2) not in VIGOROUS:
            continue
        for rest in ("sitting", "standing"):
            b = os.path.join(src, f"wisdm_{m.group(1)}_{rest}.csv")
            if not os.path.exists(b):
                continue
            out = os.path.join(tmp, f"wisdm_{m.group(1)}_{m.group(2)}_then_{rest}.csv")
            with open(os.path.join(src, name), encoding="utf-8") as fa, open(b, encoding="utf-8") as fb, \
                    open(out, "w", encoding="utf-8") as fo:
                last = None
                for line in fa:
                    fo.write(line)
                    if line[:1].isdigit():
                        last = int(line.split(",", 1)[0])
                first = None
                for line in fb:
                    if not line[:1].isdigit():
                        continue
                    t, rest_of = line.split(",", 1)
                    first = int(t) if first is None else first
                    fo.write(f"{int(t) - first + last + 19},{rest_of}")   # the next sample, 1/52 s later
            with open(out[:-4] + ".labels.csv", "w", encoding="utf-8") as fl:
                fl.write("start_ms,end_ms,label\n")
            items.append((f"joined/{os.path.basename(out)}", out, out[:-4] + ".labels.csv", "joined"))
    return items


# The rule's constants, as in src/motion_detector.cpp (DetectorL2).
SLOW_WIN = 20             # runs of jerk-rate history the slowing test looks at
SLOW_MIN = 12             # rated runs it needs in that window
RATE_AGREE = 0.25         # a run's jerk rate counts only within 25% of its rhythm frequency f_dom
SLOW_TAU = -0.6           # Kendall's tau at or below this ...
SLOW_CHANGE = 0.85        # ... and the fitted rate change over the window at or below this
LONG_MS = 300000          # waiting this long with the rhythm going on: alert (5 minutes)
WAIT_MS = 30000           # after the last strong window: wait this long for stillness to start
STILL_FOR_MS = 20000      # stillness that lasts this long: alert


def trend(rates):
    """(n, tau, change) of the rated values among the last SLOW_WIN: Kendall's tau of rate
    against time (-1 = every later value lower) and the Theil-Sen slope of log(rate) turned
    into the fitted change over the window (0.8 = 20% slower at the end). Both are rank or
    median based, so one odd value (a missed jerk) can't make or break the test."""
    pts = [(i, r) for i, r in enumerate(rates[-SLOW_WIN:]) if r is not None and r > 0]
    n = len(pts)
    if n < 2:
        return n, 0.0, 1.0
    conc = disc = 0
    slopes = []
    for a in range(n):
        for b in range(a + 1, n):
            (i, ri), (j, rj) = pts[a], pts[b]
            conc += rj > ri
            disc += rj < ri
            slopes.append((math.log(rj) - math.log(ri)) / (j - i))
    slopes.sort()
    m = len(slopes)
    med = slopes[m // 2] if m % 2 else 0.5 * (slopes[m // 2 - 1] + slopes[m // 2])
    return n, (conc - disc) / (n * (n - 1) / 2), math.exp(med * (SLOW_WIN - 1))


def slowing(rates, tau_max=SLOW_TAU, change_max=SLOW_CHANGE):
    n, tau, change = trend(rates)
    return n >= SLOW_MIN and tau <= tau_max and change <= change_max


def confirmed(fdoms, confirm):
    """Does the rhythm frequency f_dom agree that the movement is slowing?"""
    if confirm is None:
        return True
    n, tau, change = trend(fdoms)
    if confirm == "same":
        return n >= SLOW_MIN and tau <= SLOW_TAU and change <= SLOW_CHANGE
    return n >= SLOW_MIN and tau < 0 and change < 1.0      # "direction": f_dom falling at all


def run_rule(sec, gate, model_on=True, tau_max=SLOW_TAU, change_max=SLOW_CHANGE, confirm="direction"):
    """The Level 2 state machine over one recording, step for step as DetectorL2 runs it.
    Returns ([(index, path)] of alerts, seconds the safety net had been waiting if it still
    was when the recording ended). gate=False: the rule before the sequence work (the net
    alerts as soon as 16 of 20 runs are strong). gate=True: the net then waits for slowing
    (path 2), 5 minutes (3) or stillness right after the rhythm (4)."""
    alerts = []
    mh, nh = [], []
    state, since, quiet_since = "mon", 0, None
    waiting, wait_since, last_hit, still_since = False, 0, None, None
    rates, fdoms = [], []
    for k, s in enumerate(sec):
        t = s["t"]
        m = model_on and s["valid"] and s["prob"] >= 0.5
        n = s["valid"] and s["l1"] >= 70
        mh = (mh + [m])[-10:]
        nh = (nh + [n])[-20:]
        rates = (rates + [s["rate"]])[-SLOW_WIN:]
        fdoms = (fdoms + [s.get("f_dom")])[-SLOW_WIN:]
        if n:
            last_hit, still_since = t, None
        elif s["still"]:
            if still_since is None:
                still_since = t
        else:
            still_since = None
        nxt = state
        if state == "mon":
            if m or n:
                nxt = "cand"
        elif state == "cand":
            if sum(mh) >= 8:
                nxt, path = "alert", 1
            elif not gate:
                if sum(nh) >= 16:
                    nxt, path = "alert", 2
                elif not any(mh[-5:]) and not any(nh[-5:]):
                    nxt = "mon"
            else:
                if sum(nh) >= 16 and not waiting:
                    waiting, wait_since = True, t
                if waiting:
                    if n and slowing(rates, tau_max, change_max) and confirmed(fdoms, confirm):
                        nxt, path = "alert", 2
                    elif t - wait_since >= LONG_MS:
                        nxt, path = "alert", 3
                    else:
                        # stillness that began while the net was still waiting
                        still_after = still_since is not None and still_since - last_hit <= WAIT_MS
                        if still_after and t - still_since >= STILL_FOR_MS:
                            nxt, path = "alert", 4
                        elif not still_after and t - last_hit > WAIT_MS:
                            waiting = False
                if nxt == state and not waiting and not any(mh[-5:]) and not any(nh[-5:]):
                    nxt = "mon"
        elif state == "alert":
            if t - since >= 2000:
                nxt = "cool"
        else:  # cooldown: one alert per episode
            if s["valid"] and not m and not n and s["l1"] <= 35:
                if quiet_since is None:
                    quiet_since = t
                elif t - quiet_since >= 10000:
                    nxt = "mon"
            else:
                quiet_since = None
        if nxt == "alert" and state != "alert":
            alerts.append((k, path))
            waiting = False
        if nxt != state:
            since, quiet_since = t, None
            if nxt == "mon":
                mh, nh, waiting = [], [], False
        state = nxt
    open_len = (sec[-1]["t"] - wait_since) // 1000 if waiting else 0
    return alerts, open_len


GRACE_MS = 40000   # an alert up to 40 s after a labelled event still belongs to it


def score(data, gate, model_on=True, **kw):
    det, lats, seiz, checks, paths = 0, [], 0, 0, {}
    fa = {"synthetic": [], "wisdm": [], "team": [], "joined": []}
    long_open = []
    for key, kind, sec, labs in data:
        al, open_len = run_rule(sec, gate, model_on, **kw)
        t = [s["t"] for s in sec]
        seizure = [l for l in labs if "seizure" in l[2]]
        onset = [l[0] for l in labs if l[2] == "clonic_start"]
        if seizure:
            seiz += 1
            inside = [(t[k], p) for k, p in al if seizure[0][0] <= t[k] <= seizure[0][1] + GRACE_MS]
            if inside:
                det += 1
                lats.append((inside[0][0] - (onset[0] if onset else seizure[0][0])) / 1000.0)
                paths[inside[0][1]] = paths.get(inside[0][1], 0) + 1
            continue
        if open_len >= 60:
            long_open.append(f"{os.path.basename(key)[:-4]} ({open_len} s)")
        for k, p in al:
            if any(a <= t[k] <= b + GRACE_MS for a, b, n in labs if n.startswith("check")):
                checks += 1
            else:
                group = key.split("/")[0] if key.split("/")[0] in ("wisdm", "synthetic", "joined") else "team"
                fa[group].append(f"{os.path.basename(key)[:-4]}@{t[k] // 1000}s:p{p}")
    lats.sort()
    med = lats[len(lats) // 2] if lats else float("nan")
    mx = lats[-1] if lats else float("nan")
    return {"det": det, "seiz": seiz, "med": med, "max": mx, "paths": dict(sorted(paths.items())),
            "fa": fa, "checks": checks, "long_open": long_open}


def line(r):
    return (f"{r['det']:2d}/{r['seiz']} seizures (latency median {r['med']:5.1f} s, max {r['max']:5.1f} s, "
            f"by path {r['paths']}) | false alarms: synthetic {len(r['fa']['synthetic'])}, "
            f"real WISDM {len(r['fa']['wisdm'])}, team {len(r['fa']['team'])} | hand-shake checks {r['checks']}")


def clonic_study(data, tau_max=SLOW_TAU, change_max=SLOW_CHANGE, confirm="direction"):
    """Independent of the model and of Level 1: in how many clonic phases does the slowing
    test pass at all, and how many seconds after the clonic phase starts?"""
    passed, delays, total = 0, [], 0
    for key, kind, sec, labs in data:
        c0 = [l[0] for l in labs if l[2] == "clonic_start"]
        c1 = [l[0] for l in labs if l[2] == "clonic_end"]
        if not (c0 and c1):
            continue
        total += 1
        for k, s in enumerate(sec):
            if c0[0] <= s["t"] <= c1[0] + 4000:
                lo = max(0, k - SLOW_WIN + 1)
                if (slowing([x["rate"] for x in sec[lo:k + 1]], tau_max, change_max)
                        and confirmed([x["f_dom"] for x in sec[lo:k + 1]], confirm)):
                    passed += 1
                    delays.append((s["t"] - c0[0]) / 1000.0)
                    break
    delays.sort()
    med = delays[len(delays) // 2] if delays else float("nan")
    return f"slowing seen in {passed:2d}/{total} clonic phases (median {med:4.1f} s after the clonic start)"


# Frequency signals the slowing test could use: (name, rate per run, f_dom confirmation)
SIGNALS = [
    ("jerk onset rate", lambda s: s["onset"], None),
    ("rhythm frequency f_dom", lambda s: s["f_dom"], None),
    ("magnitude rhythm frequency f_mag", lambda s: s["f_mag"], None),
    ("onset rate within 25% of f_dom", lambda s: s["rate"], None),
    ("  ... and f_dom falling (chosen)", lambda s: s["rate"], "direction"),
]


def write_vectors(data, path):
    """Jerk-rate and f_dom histories from the real replays, with the trend and decisions the
    Python gives, for the host test of jerk_rate_trend() and the two tests built on it."""
    rng = random.Random(7)
    yes, near, other, fd = [], [], [], []
    for key, kind, sec, labs in data:
        for k in range(len(sec)):
            lo = max(0, k - SLOW_WIN + 1)
            for field in ("rate", "f_dom"):
                vals = [x[field] for x in sec[lo:k + 1]]
                if sum(v is not None for v in vals) < 6:
                    continue
                n, tau, change = trend(vals)
                padded = [0.0] * (SLOW_WIN - len(vals)) + [v if v is not None else 0.0 for v in vals]
                row = (padded, tau, change, int(slowing(vals)), int(confirmed(vals, "direction")))
                if field == "f_dom":
                    fd.append(row)
                else:
                    (yes if row[3] else near if (n >= SLOW_MIN and tau < 0) else other).append(row)
    pick = (rng.sample(yes, min(80, len(yes))) + rng.sample(near, min(60, len(near))) +
            rng.sample(other, min(30, len(other))) + rng.sample(fd, min(50, len(fd))))
    with open(path, "w", encoding="utf-8") as f:
        f.write("// rate_trend_vectors.h - GENERATED by ablations/explore_sequence.py --write-vectors:\n"
                "// jerk-rate and f_dom histories (Hz per run, oldest first, 0 = none) from the evaluation\n"
                "// replays, with the Kendall tau, fitted change and the two decisions (slowing; falling)\n"
                "// the Python prototype gives.\n#pragma once\n")
        f.write(f"struct RateVector {{ float rates[{SLOW_WIN}]; double tau; double change; int slowing; int falling; }};\n")
        f.write(f"static const RateVector kRateVectors[{len(pick)}] = {{\n")
        for padded, tau, change, slow, fall in pick:
            f.write("    {{" + ", ".join(f"{v:.6g}f" if v else "0.0f" for v in padded) +
                    f"}}, {tau:.9g}, {change:.9g}, {slow}, {fall}}},\n")
        f.write("};\n")
    print(f"wrote {os.path.relpath(path, ROOT)}: {len(pick)} histories "
          f"({sum(p[3] for p in pick)} slowing, {sum(p[4] for p in pick)} falling)")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--write-vectors", action="store_true",
                    help="also write host_tests/rate_trend_vectors.h for the C++ parity test")
    ap.add_argument("--check", action="store_true",
                    help="only the firmware-vs-Python check on the synthetic set and the team's "
                         "recordings (fast; verify.sh runs it)")
    args = ap.parse_args(argv)
    exe = run_eval.build_replay()
    files = run_eval.synthetic_set(False) + run_eval.recordings() + ([] if args.check else run_eval.external())
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        data = list(ex.map(lambda it: load(exe, it, tmp), files))
        joined = [] if args.check else list(ex.map(lambda it: load(exe, it, tmp, model_off_too=False),
                                                     joined_recordings(tmp)))
    # The firmware's DetectorL2 (run by the replay) must raise exactly the alerts, by the same
    # paths, that this Python copy of its state machine raises.
    bad = {True: [], False: []}
    for key, kind, sec, labs in data:
        for model_on, a, p in ((True, "cxx_alert", "cxx_path"), (False, "cxx_off_alert", "cxx_off_path")):
            if run_rule(sec, True, model_on)[0] != [(k, s[p]) for k, s in enumerate(sec) if s[a]]:
                bad[model_on].append(key)
    for model_on in (True, False):
        print(f"firmware DetectorL2 vs this Python rule, model {'on' if model_on else 'off'}: alert times and paths "
              f"identical in {len(data) - len(bad[model_on])} of {len(data)} recordings {bad[model_on][:5]}")
    if args.check:
        paths = sorted({s["cxx_off_path"] for _, _, sec, _ in data for s in sec if s["cxx_off_alert"]})
        print(f"safety-net paths exercised with the model off: {paths}")
        return 1 if (bad[True] or bad[False]) else 0
    print("paths: 1 model, 2 safety net with slowing, 3 safety net after 5 minutes, 4 safety net after stillness")
    print("(an alert up to 40 s after a labelled seizure or hand-shake check counts for it)\n")

    print(f"Slowing signal (tau <= {SLOW_TAU}, change <= {SLOW_CHANGE} over the last {SLOW_WIN} runs):")
    for name, fn, confirm in SIGNALS:
        d2 = [(k, kind, [dict(x, rate=fn(x)) for x in sec], labs) for k, kind, sec, labs in data]
        off = score(d2, True, False, confirm=confirm)
        on = score(d2, True, True, confirm=confirm)
        print(f"  {name:34s} {clonic_study(d2, confirm=confirm)}; model off: false alarms "
              f"{sum(len(v) for v in off['fa'].values())}; model on: {on['det']}/{on['seiz']}, false alarms "
              f"{sum(len(v) for v in on['fa'].values())}")
    print("\nSlowing thresholds (chosen signal):")
    for tau_max in (-0.4, -0.5, -0.6, -0.7):
        for change_max in (0.9, 0.85, 0.8):
            r = score(data, True, False, tau_max=tau_max, change_max=change_max)
            mark = "  <- chosen before the sweep" if (tau_max, change_max) == (SLOW_TAU, SLOW_CHANGE) else ""
            print(f"  tau <= {tau_max:+.1f}, change <= {change_max:.2f}: {clonic_study(data, tau_max, change_max)}; "
                  f"model off: {r['det']:2d}/{r['seiz']} detected, false alarms {sum(len(v) for v in r['fa'].values())}{mark}")
    print()
    for name, gate, model_on in (("before (net alerts at 16/20)", False, True), ("with the sequence gate", True, True),
                                 ("before, MODEL OFF", False, False), ("with the gate, MODEL OFF", True, False)):
        r = score(data, gate, model_on)
        print(f"{name:30s} {line(r)}")
        for g, v in r["fa"].items():
            if v:
                print(f"{'':32s}{g}: {', '.join(v)}")
        if r["long_open"]:
            print(f"{'':32s}net still waiting when the recording ended (>= 60 s): {', '.join(r['long_open'])}")
    if joined:
        hours = sum((sec[-1]["t"] - sec[0]["t"]) / 3.6e6 for _, _, sec, _ in joined)
        print(f"\nVigorous activity then rest: each WISDM subject's {', '.join(VIGOROUS)} joined to the "
              f"same subject's sitting or standing ({len(joined)} recordings, {hours:.0f} h):")
        for name, gate, model_on in (("before (net alerts at 16/20)", False, True), ("with the sequence gate", True, True),
                                     ("with the gate, MODEL OFF", True, False)):
            fa = score(joined, gate, model_on)["fa"]["joined"]
            print(f"  {name:30s} false alarms {len(fa):3d} {fa if len(fa) <= 6 else ''}")
        bad_j = [k for k, _, sec, _ in joined
                 if run_rule(sec, True)[0] != [(i, x["cxx_path"]) for i, x in enumerate(sec) if x["cxx_alert"]]]
        print(f"  firmware vs Python on these: identical in {len(joined) - len(bad_j)} of {len(joined)}")
        bad[True] += bad_j
    if args.write_vectors:
        write_vectors(data, os.path.join(ROOT, "host_tests", "rate_trend_vectors.h"))
    return 1 if (bad[True] or bad[False]) else 0


if __name__ == "__main__":
    sys.exit(main())
