#!/usr/bin/env python3
"""False alarms on REAL recordings: the Level 1 detector and the synthetic-trained models on
the converted WISDM 2019 smartwatch data (45 h, 51 people, 18 activities).

    .venv/bin/python -I ablations/eval_external.py                     # newest synthetic dataset
    .venv/bin/python -I ablations/eval_external.py --dataset cc741c00bb

Every converted recording (ablations/import_wisdm.py) is replayed through the real detector
(replay_detector --features). The Level 1 detector's alerts come from that replay. The
models are trained on the synthetic training set (as in train_sklearn.py) and run on the
replayed features with the same persistence rule (8 of the last 10 runs) at the threshold
each one used on the synthetic test set (0.5). Every alert here is a false alarm: nobody
in WISDM had a seizure.

Caveat: WISDM was sampled at 20 Hz and resampled to 52 Hz, so features of fast detail
(jerk) are weaker than the board would measure; a smartwatch, not our watch.
"""

import argparse
import csv
import glob
import os
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))
import run_eval  # noqa: E402
import train as T  # noqa: E402
import train_sklearn as S  # noqa: E402

CONV = os.path.join(HERE, "external", "wisdm2019", "converted")


def replay_one(args):
    exe, path, labels, tmp = args
    out = os.path.join(tmp, os.path.basename(path) + ".f.csv")
    subprocess.run([exe, path, "--labels", labels, "--features", out, "--quiet"], check=True,
                   capture_output=True)
    with open(out, encoding="utf-8") as f:
        rows = list(csv.reader(f))
    os.remove(out)
    return path, rows


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--dataset")
    p.add_argument("--threshold", type=float, default=0.5)
    p.add_argument("--persist", default="8/10")
    args = p.parse_args(argv)
    P, M = (int(v) for v in args.persist.split("/"))
    t0 = time.time()
    exe = run_eval.build_replay()
    files = []
    with open(os.path.join(CONV, "manifest.csv"), encoding="utf-8") as m:
        next(m)
        for line in m:
            f, lab, kind = line.strip().split(",")
            files.append((os.path.join(CONV, f), os.path.join(CONV, lab), kind))
    seqs = {}
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        for path, rows in ex.map(replay_one, [(exe, f, lab, tmp) for f, lab, _ in files]):
            header, body = rows[0], rows[1:]
            ix = {k: i for i, k in enumerate(header)}
            body = [r for r in body if r[ix["ok"]] == "1"]
            ds = [T.derive(ix, r) for r in body]
            seqs[path] = {"x": [[d[f] for f in T.ALL] for d in ds],
                          "state": [r[ix["state"]] for r in body],
                          "t": [int(r[ix["t_ms"]]) / 1000.0 for r in body]}
    kind_of = {f: k for f, _, k in files}
    hours = {}
    for path, s in seqs.items():
        dt = (s["t"][-1] - s["t"][0]) / 3600.0 if len(s["t"]) > 1 else 0.0
        hours[kind_of[path]] = hours.get(kind_of[path], 0.0) + dt
    print(f"replayed {len(seqs)} WISDM recordings ({sum(hours.values()):.1f} h) [{time.time() - t0:.0f} s]", flush=True)

    # Level 1: alerts = entries into Alert
    results = {"Level 1 detector": {}}
    for path, s in seqs.items():
        st = s["state"]
        n = sum(1 for k in range(len(st)) if st[k] == "Alert" and (k == 0 or st[k - 1] != "Alert"))
        results["Level 1 detector"][kind_of[path]] = results["Level 1 detector"].get(kind_of[path], 0) + n

    # the models, trained on the synthetic training set
    trains = sorted(glob.glob(os.path.join(HERE, "cache", "train_*.csv.gz")), key=os.path.getmtime)
    if args.dataset:
        trains = [t for t in trains if args.dataset in t]
    tag = os.path.basename(trains[-1])[6:-7]
    _, X, y, _, _ = S.load_matrix(trains[-1])
    flat = np.array([x for s in seqs.values() for x in s["x"]], dtype=np.float64)
    lens = [len(s["x"]) for s in seqs.values()]
    for name, make in S_models():
        t1 = time.time()
        model = make().fit(X, y)
        prob = model.predict_proba(flat)[:, 1]
        res, i = {}, 0
        for (path, s), n in zip(seqs.items(), lens):
            al = T.events(prob[i:i + n].tolist(), args.threshold, P, M)
            i += n
            res[kind_of[path]] = res.get(kind_of[path], 0) + len(al)
        results[name] = res
        print(f"{name}: {sum(res.values())} false alarms [{time.time() - t1:.0f} s]", flush=True)

    kinds = sorted(hours)
    lines = [f"# False alarms on real recordings (WISDM 2019), models trained on synthetic dataset {tag}", "",
             f"{len(seqs)} recordings, {sum(hours.values()):.1f} h, 51 people, 18 activities (smartwatch, "
             "20 Hz resampled to 52 Hz). Nobody had a seizure: every alert is a false alarm. Models use the "
             f"threshold {args.threshold} and the {P}-of-{M} persistence rule.", "",
             "| Activity | Hours | " + " | ".join(results) + " |",
             "|---|---|" + "---|" * len(results)]
    for k in kinds:
        lines.append(f"| {k.replace('wisdm_', '')} | {hours[k]:.1f} | " +
                     " | ".join(str(results[m].get(k, 0)) for m in results) + " |")
    tot_h = sum(hours.values())
    lines.append("| **all, per hour** | " + f"{tot_h:.1f} | " +
                 " | ".join(f"**{sum(results[m].values())}** ({sum(results[m].values()) / tot_h:.2f}/h)"
                            for m in results) + " |")
    lines += ["", f"Run time {time.time() - t0:.0f} s."]
    out = os.path.join(HERE, "results", tag, "real_false_alarms_wisdm.md")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 0


def S_models():
    """The models of train_sklearn.py, full size."""
    from sklearn.ensemble import HistGradientBoostingClassifier, RandomForestClassifier
    from sklearn.linear_model import LogisticRegression
    from sklearn.neural_network import MLPClassifier
    from sklearn.pipeline import make_pipeline
    from sklearn.preprocessing import StandardScaler
    bal = "balanced"
    return [
        ("logistic regression", lambda: make_pipeline(StandardScaler(), LogisticRegression(class_weight=bal,
                                                                                           max_iter=2000))),
        ("random forest", lambda: RandomForestClassifier(n_estimators=100, max_depth=12, class_weight=bal,
                                                         n_jobs=-1, random_state=1, min_samples_leaf=5)),
        ("gradient boosting", lambda: HistGradientBoostingClassifier(max_iter=300, learning_rate=0.1,
                                                                     class_weight=bal, random_state=1)),
        ("neural network", lambda: make_pipeline(StandardScaler(), MLPClassifier(
            hidden_layer_sizes=(32, 16), max_iter=200, early_stopping=True, random_state=1))),
    ]


if __name__ == "__main__":
    sys.exit(main())
