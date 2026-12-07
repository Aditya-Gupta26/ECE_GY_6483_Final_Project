#!/usr/bin/env python3
"""The ML experiments with numpy and scikit-learn (run with the project environment):

    .venv/bin/python ablations/train_sklearn.py            # all models, ablations, unseen activities
    .venv/bin/python ablations/train_sklearn.py --quick    # fewer rows and trees

Same data, targets and evaluation as ablations/train.py (which needs no libraries), so the
numbers compare directly; this one trains on far more rows and adds stronger models:
  * logistic regression, a depth-4 decision tree (both small enough for the board);
  * a random forest, histogram gradient boosting, a small neural network (MLP);
and reports, per model: window AUC, and the event-level result on held-out test
occurrences at the lowest threshold that keeps false alarms at or below --fa-per-hour,
next to the Level 1 detector. Then the ablations (each feature group removed) and the
unseen-activity tests, with gradient boosting.

SYNTHETIC DATA: compares features and models with each other; not clinical sensitivity.
"""

import argparse
import glob
import gzip
import csv
import os
import random
import sys
import time

import numpy as np
from sklearn.ensemble import HistGradientBoostingClassifier, RandomForestClassifier
from sklearn.linear_model import LogisticRegression
from sklearn.metrics import roc_auc_score
from sklearn.neural_network import MLPClassifier
from sklearn.pipeline import make_pipeline
from sklearn.preprocessing import StandardScaler
from sklearn.tree import DecisionTreeClassifier

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import train as T  # noqa: E402  (shared definitions: features, targets, event scoring)


def load_matrix(path, max_rows=None, seed=1):
    with gzip.open(path, "rt", newline="") as f:
        r = csv.reader(f)
        header = next(r)
        ix = {k: i for i, k in enumerate(header)}
        rows = list(r)
    if max_rows and len(rows) > max_rows:
        rows = random.Random(seed).sample(rows, max_rows)
    X, y, kinds = [], [], []
    for row in rows:
        t = T.target(ix, row)
        if t is None:
            continue
        d = T.derive(ix, row)
        X.append([d[f] for f in T.ALL])
        y.append(t)
        kinds.append(row[ix["kind"]])
    return ix, np.array(X, dtype=np.float64), np.array(y), np.array(kinds), rows


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--quick", action="store_true")
    p.add_argument("--train-rows", type=int, default=0, help="0 = all")
    p.add_argument("--fa-per-hour", type=float, default=0.5)
    p.add_argument("--persist", default="8/10")
    p.add_argument("--dataset")
    args = p.parse_args(argv)
    P, M = (int(v) for v in args.persist.split("/"))
    cache = os.path.join(HERE, "cache")
    trains = sorted(glob.glob(os.path.join(cache, "train_*.csv.gz")), key=os.path.getmtime)
    if args.dataset:
        trains = [t for t in trains if args.dataset in t]
    if not trains:
        raise SystemExit("no dataset: run python3 ablations/build_dataset.py first")
    train_path = trains[-1]
    test_path = train_path.replace("train_", "test_")
    tag = os.path.basename(train_path)[6:-7]
    t0 = time.time()
    ix, X, y, kinds, _ = load_matrix(train_path, args.train_rows or (60000 if args.quick else None))
    _, test_rows = T.load(test_path)
    seqs = T.sequences(ix, test_rows)
    keys = list(seqs)
    print(f"dataset {tag}: {len(y)} training windows ({int(y.sum())} clonic), {len(keys)} test occurrences "
          f"[{time.time() - t0:.0f} s]", flush=True)
    # test windows, flattened once (for AUC and for scoring every model in one call)
    flat_x = np.array([x for k in keys for x in seqs[k]["x"]], dtype=np.float64)
    flat_cls = [c for k in keys for c in seqs[k]["cls"]]
    lens = [len(seqs[k]["x"]) for k in keys]
    auc_mask = np.array([c not in T.NEG_EXCLUDE for c in flat_cls])
    auc_y = np.array([1 if c == "clonic" else 0 for c in flat_cls])[auc_mask]

    def evaluate(model, cols, exclude_kind=None):
        sel = kinds != exclude_kind if exclude_kind else np.ones(len(y), bool)
        model.fit(X[sel][:, cols], y[sel])
        prob = model.predict_proba(flat_x[:, cols])[:, 1]
        a = roc_auc_score(auc_y, prob[auc_mask])
        probs, i = {}, 0
        for k, n in zip(keys, lens):
            probs[k] = prob[i:i + n].tolist()
            i += n
        thr, em = T.operating_point(seqs, probs, args.fa_per_hour, P, M)
        return a, thr, em

    def models(quick):
        bal = "balanced"
        return [
            ("logistic regression", lambda: make_pipeline(StandardScaler(), LogisticRegression(
                class_weight=bal, max_iter=2000))),
            ("decision tree (depth 4)", lambda: DecisionTreeClassifier(max_depth=4, class_weight=bal,
                                                                       min_samples_leaf=50, random_state=1)),
            ("random forest (100 trees, depth 12)", lambda: RandomForestClassifier(
                n_estimators=40 if quick else 100, max_depth=12, class_weight=bal, n_jobs=-1, random_state=1,
                min_samples_leaf=5)),
            ("gradient boosting (histogram)", lambda: HistGradientBoostingClassifier(
                max_iter=100 if quick else 300, learning_rate=0.1, class_weight=bal, random_state=1)),
            ("neural network (MLP 32-16)", lambda: make_pipeline(StandardScaler(), MLPClassifier(
                hidden_layer_sizes=(32, 16), max_iter=60 if quick else 200, early_stopping=True,
                random_state=1))),
        ]

    all_cols = list(range(len(T.ALL)))
    out_dir = os.path.join(HERE, "results", tag)
    os.makedirs(out_dir, exist_ok=True)
    lines = [f"# ML results (scikit-learn), dataset {tag}", "",
             "Synthetic, randomised data (ablations/build_dataset.py). **Not clinical data**: these "
             "numbers compare features and models with each other.", "",
             f"Training: {len(y)} windows ({int(y.sum())} clonic). Test: {len(keys)} held-out occurrences. "
             f"Event rule: alert when the probability is at or above the threshold in {P} of the last {M} "
             f"detector runs; the threshold is the lowest that keeps false alarms at or below "
             f"{args.fa_per_hour}/h on the test activities.", ""]
    base = T.level1_metrics(seqs)
    lines += ["## Level 1 detector on the same test occurrences", "", T.fmt_m(base), "",
              "False alarms by activity: " + (", ".join(f"{k} {v}" for k, v in sorted(base["fa_by"].items()) if v)
                                              or "none"), ""]
    print("Level 1:", T.fmt_m(base), flush=True)

    lines += ["## Models with every feature", "", "| Model | Window AUC | Threshold | Event result | False alarms by activity |",
              "|---|---|---|---|---|"]
    for name, make in models(args.quick):
        t1 = time.time()
        a, thr, em = evaluate(make(), all_cols)
        fa = ", ".join(f"{k} {v}" for k, v in sorted(em["fa_by"].items()) if v) or "none"
        lines.append(f"| {name} | {a:.3f} | {thr} | {T.fmt_m(em)} | {fa} |")
        print(f"{name}: AUC {a:.3f} thr {thr}: {T.fmt_m(em)} [{time.time() - t1:.0f} s]", flush=True)
    lines.append("")

    gb = models(args.quick)[3][1]
    lines += ["## Ablations (gradient boosting): each feature group removed", "",
              "| Removed | Window AUC | Event result |", "|---|---|---|"]
    a, thr, em = evaluate(gb(), all_cols)
    lines.append(f"| nothing | {a:.3f} | {T.fmt_m(em)} |")
    for g, fs in T.GROUPS.items():
        cols = [i for i, f in enumerate(T.ALL) if f not in fs]
        a, thr, em = evaluate(gb(), cols)
        lines.append(f"| {g} | {a:.3f} | {T.fmt_m(em)} |")
        print("without", g, f"AUC {a:.3f}", T.fmt_m(em), flush=True)
    for g, fs in T.GROUPS.items():   # and each group alone
        cols = [i for i, f in enumerate(T.ALL) if f in fs]
        a, thr, em = evaluate(gb(), cols)
        lines.append(f"| only {g} (everything else removed) | {a:.3f} | {T.fmt_m(em)} |")
    lines.append("")

    lines += ["## Unseen activities (gradient boosting trained without one activity)", "",
              "| Left out of training | False alarms on it | Overall event result |", "|---|---|---|"]
    for held in ("brushing_vigorous", "scrubbing", "hand_shake", "hair_brushing", "stirring", "clapping",
                 "running"):
        a, thr, em = evaluate(gb(), all_cols, exclude_kind=held)
        n_occ = len([k for k in keys if k[0] == held])
        lines.append(f"| {held} | {em['fa_by'].get(held, 0)} in {n_occ} occurrences | {T.fmt_m(em)} |")
        print("unseen", held, em["fa_by"].get(held, 0), flush=True)
    lines += ["", f"Run time {time.time() - t0:.0f} s."]
    path = os.path.join(out_dir, "report_sklearn.md")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote", os.path.relpath(path))
    return 0


if __name__ == "__main__":
    sys.exit(main())
