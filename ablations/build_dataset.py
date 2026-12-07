#!/usr/bin/env python3
"""Build the ablation / ML dataset: thousands of randomised occurrences of every activity.

    python3 ablations/build_dataset.py                       # 1000 training occurrences per kind
    python3 ablations/build_dataset.py --per-kind 3000       # more
    python3 ablations/build_dataset.py --per-kind 50 --test-per-kind 10   # a quick one

Each occurrence is one synthetic recording from tools/synth_eval.py (a seizure sequence, or
one of its everyday activities) with its own seed, and then randomised:
  * the watch sits on the wrist at a random angle (a random 3-D rotation of both sensors);
  * different zero-g and zero-rate offsets (+/-0.03 g, +/-2 deg/s);
It is then replayed through the real detector code (tools/replay/replay_detector
--features), so every row holds exactly the features lib/imu_core/src/features.cpp computes
on the board, plus the detector's own state and score.

Output (in ablations/cache/, not committed):
  train_<hash>.csv.gz  every 2nd detector run of each training occurrence, at most --cap rows
                       per occurrence (enough variety, a manageable size);
  test_<hash>.csv.gz   every detector run of the held-out test occurrences, in order, so a
                       model can be replayed as a detector would run it (alerts, latency,
                       false alarms per occurrence).

Window classes (column "cls"), from the labels:
  seizure files: lead_in, tonic, clonic (2 s after the jerking starts until it stops), post
  activity files: the activity's name for windows inside its label, idle elsewhere.

SYNTHETIC DATA IS NOT CLINICAL DATA. A model trained here learns the generator's picture of
a seizure (the published ranges in reports/Strengthening tonic clonic detection.md). Use it
to compare features and models against each other, not to claim sensitivity.
"""

import argparse
import csv
import gzip
import hashlib
import math
import multiprocessing
import os
import random
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))
import imu_csv  # noqa: E402
import run_eval  # noqa: E402
import synth_eval  # noqa: E402

KINDS = ["seizure"] + synth_eval.NEGATIVES
CACHE = os.path.join(HERE, "cache")


def random_rotation(rng):
    """A uniformly random 3-D rotation matrix (from a random unit quaternion)."""
    u1, u2, u3 = rng.random(), rng.random(), rng.random()
    a, b = math.sqrt(1 - u1), math.sqrt(u1)
    w, x = a * math.sin(2 * math.pi * u2), a * math.cos(2 * math.pi * u2)
    y, z = b * math.sin(2 * math.pi * u3), b * math.cos(2 * math.pi * u3)
    return [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
            [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
            [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]


def make_transform(rng):
    R = random_rotation(rng)
    acc_off = [rng.uniform(-0.03, 0.03) / 0.000488 for _ in range(3)]
    gyr_off = [rng.uniform(-2.0, 2.0) / 0.070 for _ in range(3)]

    def clamp(v):
        return max(imu_csv.INT16_MIN, min(imu_csv.INT16_MAX, int(round(v))))

    def transform(rows):
        out = []
        for r in rows:
            a, g = r[1:4], r[4:7]
            ra = [sum(R[i][j] * a[j] for j in range(3)) + acc_off[i] for i in range(3)]
            rg = [sum(R[i][j] * g[j] for j in range(3)) + gyr_off[i] for i in range(3)]
            out.append((r[0],) + tuple(clamp(v) for v in ra) + tuple(clamp(v) for v in rg))
        return out
    return transform


def window_class(t, labels, kind):
    if kind == "seizure":
        seiz = next(l for l in labels if l[2] == "seizure")
        c0 = next(l[0] for l in labels if l[2] == "clonic_start")
        c1 = next(l[0] for l in labels if l[2] == "clonic_end")
        if t < seiz[0]:
            return "lead_in"
        if t < c0:
            return "tonic"
        if t < c0 + 2000:
            return "clonic_onset"   # the window still holds mostly tonic samples
        if t <= c1:
            return "clonic"
        return "post"
    for a, b, name in labels:
        if a <= t <= b:
            return name
    return "idle"


def one_occurrence(task):
    kind, seed, split, replay = task
    rng = random.Random(f"ablation-{kind}-{seed}-{split}")
    synth_eval.ROW_TRANSFORM = make_transform(rng)
    with tempfile.TemporaryDirectory() as d:
        if kind == "seizure":
            path, info = synth_eval.make_seizure(d, 10000 * (2 if split == "test" else 1) + seed)
        else:
            path, info = synth_eval.make_negative(d, kind, 10000 * (2 if split == "test" else 1) + seed)
        lab_path = path[:-4] + ".labels.csv"
        labels = []
        with open(lab_path, encoding="utf-8") as f:
            for line in f:
                if line[:1].isdigit():
                    a, b, name = line.strip().split(",")[:3]
                    labels.append((int(a), int(b), name))
        feat = os.path.join(d, "f.csv")
        subprocess.run([replay, path, "--labels", lab_path, "--features", feat, "--quiet"],
                       check=True, capture_output=True)
        with open(feat, encoding="utf-8") as f:
            rows = list(csv.reader(f))
    header, rows = rows[0], rows[1:]
    out = []
    t0 = int(rows[0][0]) if rows else 0
    for r in rows:
        if r[header.index("ok")] != "1":
            continue
        t = int(r[0])
        out.append([split, kind, str(seed), f"{(t - t0) / 1000.0:.2f}", window_class(t, labels, kind)] + r)
    return split, kind, seed, header, out


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--per-kind", type=int, default=1000, help="training occurrences per kind")
    p.add_argument("--test-per-kind", type=int, default=100, help="held-out test occurrences per kind")
    p.add_argument("--cap", type=int, default=30, help="training rows kept per occurrence")
    p.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1))
    args = p.parse_args(argv)

    os.makedirs(CACHE, exist_ok=True)
    replay = run_eval.build_replay()
    h = hashlib.sha256()
    for f in ("tools/synth_eval.py", "tools/replay/replay_detector.cpp", "lib/imu_core/src/features.cpp",
              "src/motion_detector.cpp", "ablations/build_dataset.py"):
        with open(os.path.join(ROOT, f), "rb") as fh:
            h.update(fh.read())
    h.update(f"{args.per_kind}-{args.test_per_kind}-{args.cap}".encode())
    tag = h.hexdigest()[:10]
    train_path = os.path.join(CACHE, f"train_{tag}.csv.gz")
    test_path = os.path.join(CACHE, f"test_{tag}.csv.gz")
    if os.path.exists(train_path) and os.path.exists(test_path):
        print(f"up to date: {train_path}\n            {test_path}")
        return 0

    tasks = [(k, s, "train", replay) for k in KINDS for s in range(1, args.per_kind + 1)]
    tasks += [(k, s, "test", replay) for k in KINDS for s in range(1, args.test_per_kind + 1)]
    print(f"{len(tasks)} occurrences ({len(KINDS)} kinds), {args.jobs} worker processes ...", flush=True)
    header_written = {"train": False, "test": False}
    files = {"train": gzip.open(train_path + ".part", "wt", newline=""),
             "test": gzip.open(test_path + ".part", "wt", newline="")}
    writers = {k: csv.writer(v) for k, v in files.items()}
    counts = {}
    done = 0
    with multiprocessing.Pool(args.jobs) as pool:
        for split, kind, seed, header, rows in pool.imap_unordered(one_occurrence, tasks, chunksize=4):
            if not header_written[split]:
                writers[split].writerow(["split", "kind", "occ", "t_rel_s", "cls"] + header)
                header_written[split] = True
            if split == "train":
                rows = rows[::2]
                if len(rows) > args.cap:
                    rng = random.Random(f"cap-{kind}-{seed}")
                    rows = sorted(rng.sample(rows, args.cap), key=lambda r: float(r[3]))
            writers[split].writerows(rows)
            for r in rows:
                key = (split, r[4])
                counts[key] = counts.get(key, 0) + 1
            done += 1
            if done % 500 == 0:
                print(f"  {done}/{len(tasks)}", flush=True)
    for f in files.values():
        f.close()
    os.replace(train_path + ".part", train_path)
    os.replace(test_path + ".part", test_path)
    print(f"wrote {train_path}\n      {test_path}")
    for split in ("train", "test"):
        line = ", ".join(f"{c}={n}" for (s, c), n in sorted(counts.items()) if s == split)
        print(f"  {split}: {line}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
