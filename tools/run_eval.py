#!/usr/bin/env python3
"""Evaluate the detector on the synthetic set and the labelled recordings.

    python3 tools/run_eval.py                    # run, print the summary, compare with the baseline
    python3 tools/run_eval.py --update-baseline  # accept the current results as the new baseline
    python3 tools/run_eval.py --verbose          # also one line per file

What it does:
  1. builds tools/replay/replay_detector from the same sources as the firmware's detector;
  2. generates the synthetic set with tools/synth_eval.py (fixed seeds; cached until the
     generator changes);
  3. replays every synthetic file and every recording listed in data/eval/recordings.csv;
  4. prints detection rate and latency for seizure sequences, false alarms per activity and
     per 24 h of negative time, and alerts inside "check" labels;
  5. compares each file with data/eval/baseline.json and fails (exit 1) on any regression:
     a seizure that was detected and no longer is, a latency more than 1 s longer, or more
     false alarms. Improvements are listed; accept them with --update-baseline.

Synthetic results show whether the logic follows the published seizure pattern; they are
not clinical sensitivity (see tools/synth_eval.py and docs/ROADMAP.md section 7).
"""

import argparse
import hashlib
import json
import os
import statistics
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASELINE = os.path.join(ROOT, "data", "eval", "baseline.json")              # Level 1
BASELINE_L2 = os.path.join(ROOT, "data", "eval", "baseline_level2.json")    # Level 2
# Real everyday-activity recordings (WISDM 2019, converted by ablations/import_wisdm.py). Not
# committed: used when present, with their own baseline (summed per activity).
EXTERNAL = os.path.join(ROOT, "ablations", "external", "wisdm2019", "converted")
BASELINE_EXT = os.path.join(ROOT, "data", "eval", "baseline_wisdm.json")
BASELINE_EXT_L2 = os.path.join(ROOT, "data", "eval", "baseline_wisdm_level2.json")
LEVEL = [2]   # set from --level
RECORDINGS = os.path.join(ROOT, "data", "eval", "recordings.csv")
CACHE = os.path.join(os.environ.get("TMPDIR", tempfile.gettempdir()), "synapsense_eval")

# Detector sources: everything the firmware's detector is built from.
SOURCES = ["tools/replay/replay_detector.cpp", "src/motion_detector.cpp"]
LIB = "lib/imu_core/src"


def sh(cmd, **kw):
    return subprocess.run(cmd, cwd=ROOT, check=True, capture_output=True, text=True, **kw)


def build_replay():
    os.makedirs(CACHE, exist_ok=True)
    exe = os.path.join(CACHE, "replay_detector")
    lib = sorted(os.path.join(LIB, f) for f in os.listdir(os.path.join(ROOT, LIB)) if f.endswith(".cpp"))
    cmd = ["c++", "-std=c++14", "-O2", "-Wall", "-Wextra", "-Werror", "-Wshadow",
           "-Iinclude", "-I" + LIB] + SOURCES + lib + ["-o", exe]
    try:
        sh(cmd)
    except subprocess.CalledProcessError as e:
        sys.stderr.write(e.stdout + e.stderr)
        raise SystemExit("replay_detector failed to build")
    return exe


def synthetic_set(quick):
    gen = os.path.join(ROOT, "tools", "synth_eval.py")
    h = hashlib.sha256()
    for f in (gen, os.path.join(ROOT, "tools", "imu_csv.py")):
        with open(f, "rb") as fh:
            h.update(fh.read())
    h.update(b"quick" if quick else b"full")
    out = os.path.join(CACHE, "synthetic_" + h.hexdigest()[:12])
    if not os.path.exists(os.path.join(out, "manifest.csv")):
        args = [sys.executable, gen, out] + (["--quick"] if quick else [])
        subprocess.run(args, check=True, capture_output=True)
    files = []
    with open(os.path.join(out, "manifest.csv"), encoding="utf-8") as m:
        next(m)
        for line in m:
            name, labels, kind = line.split(",")[:3]
            files.append(("synthetic/" + name, os.path.join(out, name), os.path.join(out, labels), kind))
    return files


def recordings():
    files = []
    with open(RECORDINGS, encoding="utf-8") as m:
        next(m)
        for line in m:
            if not line.strip() or line.startswith("#"):
                continue
            f, labels, kind = line.split(",")[:3]
            files.append((f, os.path.join(ROOT, f), os.path.join(ROOT, labels), kind))
    return files


def external():
    files = []
    man = os.path.join(EXTERNAL, "manifest.csv")
    if not os.path.exists(man):
        return files
    with open(man, encoding="utf-8") as m:
        next(m)
        for line in m:
            f, labels, kind = line.strip().split(",")[:3]
            files.append(("wisdm/" + f, os.path.join(EXTERNAL, f), os.path.join(EXTERNAL, labels), kind))
    return files


def run(exe, files):
    from concurrent.futures import ThreadPoolExecutor

    def one(item):
        key, path, labels, kind = item
        d = json.loads(sh([exe, path, "--labels", labels, "--quiet", "--level", str(LEVEL[0])]).stdout)
        d["kind"] = kind
        return key, d
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        return dict(ex.map(one, files))


def file_summary(d):
    z = d["seizures"]
    return {
        "kind": d["kind"],
        "detected": [s["detected"] for s in z],
        "latency_s": [s["latency_s"] for s in z],
        "false_alarms": d["false_alarms"],
        "check_alerts": d["check_alerts"],
    }


def report(results, verbose):
    lines = []
    seiz = [(k, s) for k, d in results.items() for s in d["seizures"]]
    det = [s for _, s in seiz if s["detected"]]
    lat = sorted(s["latency_s"] for s in det)
    lines.append("Seizure sequences (synthetic; not clinical sensitivity):")
    if seiz:
        lines.append(f"  detected {len(det)} of {len(seiz)} ({100.0 * len(det) / len(seiz):.0f}%)")
        if lat:
            lines.append(f"  latency from the start of jerking: median {statistics.median(lat):.1f} s, "
                         f"max {lat[-1]:.1f} s, within 30 s: {sum(x <= 30 for x in lat)} of {len(det)}")
        missed = [k for k, s in seiz if not s["detected"]]
        if missed:
            lines.append("  missed: " + ", ".join(m.split("/")[-1] for m in missed))
    neg_h = sum(d["negative_hours"] for d in results.values())
    fa = sum(d["false_alarms"] for d in results.values())
    lines.append(f"False alarms: {fa} in {neg_h:.2f} h of negative time "
                 f"({(fa / neg_h * 24) if neg_h else 0:.1f} per 24 h of this mix; the mix is far "
                 f"more active than a normal day)")
    kinds = {}
    for k, d in results.items():
        if d["kind"] in ("seizure",):
            continue
        e = kinds.setdefault(d["kind"], [0, 0])
        e[0] += 1
        e[1] += d["false_alarms"]
    for kind in sorted(kinds):
        files, n = kinds[kind]
        lines.append(f"  {kind:20s} {n} alert(s) in {files} file(s)")
    checks = sum(d["check_alerts"] for d in results.values())
    lines.append(f"Check episodes (e.g. the team's hand shakes): {checks} alert(s)")
    if verbose:
        lines.append("Per file:")
        for k in sorted(results):
            lines.append(f"  {k}: {json.dumps(file_summary(results[k]))}")
    return "\n".join(lines)


def compare(results, baseline):
    worse, better = [], []
    for key, d in sorted(results.items()):
        now = file_summary(d)
        old = baseline.get(key)
        if old is None:
            better.append(f"{key}: new file")
            continue
        for i, (dn, do) in enumerate(zip(now["detected"], old["detected"])):
            if do and not dn:
                worse.append(f"{key}: seizure {i} no longer detected")
            elif dn and not do:
                better.append(f"{key}: seizure {i} now detected")
            elif dn and do:
                ln, lo = now["latency_s"][i], old["latency_s"][i]
                if ln > lo + 1.0:
                    worse.append(f"{key}: latency {lo:.1f} -> {ln:.1f} s")
                elif ln < lo - 1.0:
                    better.append(f"{key}: latency {lo:.1f} -> {ln:.1f} s")
        if now["false_alarms"] > old["false_alarms"]:
            worse.append(f"{key}: false alarms {old['false_alarms']} -> {now['false_alarms']}")
        elif now["false_alarms"] < old["false_alarms"]:
            better.append(f"{key}: false alarms {old['false_alarms']} -> {now['false_alarms']}")
        if now["check_alerts"] != old["check_alerts"]:
            better.append(f"{key}: check alerts {old['check_alerts']} -> {now['check_alerts']} (informational)")
    for key in baseline:
        if key not in results:
            worse.append(f"{key}: missing from this run")
    return worse, better


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--update-baseline", action="store_true")
    p.add_argument("--quick", action="store_true", help="small synthetic set, no baseline comparison")
    p.add_argument("--verbose", action="store_true")
    p.add_argument("--json", help="also write all results to this file")
    p.add_argument("--level", type=int, default=2, choices=[1, 2],
                   help="which detector: 1 = Level 1, 2 = Level 2 (default); each has its own baseline")
    args = p.parse_args(argv)
    global BASELINE, BASELINE_EXT
    LEVEL[0] = args.level
    if args.level == 2:
        BASELINE, BASELINE_EXT = BASELINE_L2, BASELINE_EXT_L2
    print(f"Detector: Level {args.level}")

    exe = build_replay()
    files = synthetic_set(args.quick) + recordings()
    results = run(exe, files)
    print(report(results, args.verbose))
    ext_worse = []
    ext = external()
    if ext:
        er = run(exe, ext)
        by = {}
        hours = sum(d["negative_hours"] for d in er.values())
        for d in er.values():
            by[d["kind"]] = by.get(d["kind"], 0) + d["false_alarms"]
        total = sum(by.values())
        print(f"Real recordings (WISDM 2019, {len(er)} files, {hours:.1f} h): {total} false alarm(s), "
              f"{total / hours:.2f} per hour" + ("; " + ", ".join(f"{k.replace('wisdm_', '')} {v}"
                                                               for k, v in sorted(by.items()) if v) if total else ""))
        if not args.quick:
            if args.update_baseline or not os.path.exists(BASELINE_EXT):
                with open(BASELINE_EXT, "w", encoding="utf-8") as f:
                    json.dump(by, f, indent=1, sort_keys=True)
                    f.write("\n")
            else:
                with open(BASELINE_EXT, encoding="utf-8") as f:
                    old_by = json.load(f)
                for k in sorted(set(by) | set(old_by)):
                    if by.get(k, 0) > old_by.get(k, 0):
                        ext_worse.append(f"WISDM {k}: false alarms {old_by.get(k, 0)} -> {by.get(k, 0)}")
                    elif by.get(k, 0) < old_by.get(k, 0):
                        print(f"  better: WISDM {k}: false alarms {old_by.get(k, 0)} -> {by.get(k, 0)}")
    else:
        print("Real recordings (WISDM): not present (see ablations/README.md); skipped")
    if args.json:
        with open(args.json, "w", encoding="utf-8") as f:
            json.dump(results, f, indent=1)
    if args.quick:
        return 0
    summary = {k: file_summary(d) for k, d in results.items()}
    if args.update_baseline or not os.path.exists(BASELINE):
        with open(BASELINE, "w", encoding="utf-8") as f:
            json.dump(summary, f, indent=1, sort_keys=True)
            f.write("\n")
        print(f"baseline written: {os.path.relpath(BASELINE, ROOT)} ({len(summary)} files)")
        return 0
    with open(BASELINE, encoding="utf-8") as f:
        baseline = json.load(f)
    worse, better = compare(results, baseline)
    worse += ext_worse
    for b in better:
        print("  better: " + b)
    for w in worse:
        print("  WORSE:  " + w)
    if worse:
        print(f"EVALUATION: {len(worse)} regression(s) against the baseline")
        return 1
    print("EVALUATION: no regressions against the baseline"
          + (f" ({len(better)} change(s) to accept with --update-baseline)" if better else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
