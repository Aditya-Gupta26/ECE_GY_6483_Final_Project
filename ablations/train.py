#!/usr/bin/env python3
"""Train seizure-window classifiers on the ablation dataset, evaluate them as detectors,
and run the ablations.

    python3 ablations/train.py                 # everything; writes ablations/results/<tag>/report.md
    python3 ablations/train.py --quick         # smaller subsample, fewer rounds

Pure Python 3 standard library (no numpy available yet), so the models are small:
  * logistic regression on standardised features (mini-batch SGD, class-balanced);
  * a depth-4 decision tree (CART, Gini, on 32 quantile bins);
  * boosted depth-2 trees (gradient boosting on the logistic loss, 60 rounds).
All three are small enough to export as C for the board.

Targets: a window is positive when it lies in the clonic phase (cls == "clonic"); every
everyday-activity window, idle, rest, tonic and post window is negative; "clonic_onset"
windows (mostly tonic samples) are left out of training.

Evaluation, on the held-out test occurrences (never trained on):
  * window level: AUC;
  * event level: the model's probability is run through a persistence rule like the
    detector's (alert when p >= threshold in at least P of the last M runs; one alert per
    episode, re-armed after 10 s below the threshold). A seizure is detected if an alert
    falls inside its label; latency is measured from the start of the jerking. Any alert in
    an activity file is a false alarm. The operating threshold is the lowest one that keeps
    false alarms at or below --fa-per-hour on the test negatives.
  * the current (Level 1) detector on the same test set, for comparison;
  * ablations: each feature group removed in turn (logistic regression and boosted trees);
  * unseen activities: train without one activity, count false alarms on it.

SYNTHETIC DATA: results compare features and models; they are not clinical sensitivity.
"""

import argparse
import csv
import glob
import gzip
import json
import math
import os
import random
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))

GROUPS = {
    "energy": ["l_acc_rms", "l_gyro_rms", "l_acc_rms_1s", "l_gyro_rms_1s"],
    "amplitude": ["l_acc_p2p", "l_gyro_p2p"],
    "rhythm": ["rhythm", "f_dom"],
    "jerk": ["l_jerk_rms", "l_jerk_peak", "jerk_ratio"],
    "axis": ["axis_share"],
    "coupling": ["coupling"],
    "posture": ["acc_mag_mean", "still"],
    "magnitude_rhythm": ["rhythm_mag", "f_mag"],
    "timing": ["onset_regularity", "onset_rate", "onset_slope", "onsets"],
}
ALL = [f for g in GROUPS.values() for f in g]
NEG_EXCLUDE = {"clonic_onset"}


def load(path, max_rows=None, seed=1):
    rows = []
    with gzip.open(path, "rt", newline="") as f:
        r = csv.reader(f)
        header = next(r)
        ix = {k: i for i, k in enumerate(header)}
        for row in r:
            rows.append(row)
    if max_rows and len(rows) > max_rows:
        rng = random.Random(seed)
        rows = rng.sample(rows, max_rows)
    return ix, rows


def derive(ix, row):
    g = lambda k: float(row[ix[k]])  # noqa: E731
    g0 = lambda k: float(row[ix[k]]) if k in ix else 0.0  # noqa: E731
    lg = lambda v: math.log(v + 1e-3)  # noqa: E731
    acc_rms = g("acc_rms")
    return {
        "l_acc_rms": lg(acc_rms), "l_gyro_rms": lg(g("gyro_rms")),
        "l_acc_rms_1s": lg(g("acc_rms_1s")), "l_gyro_rms_1s": lg(g("gyro_rms_1s")),
        "l_acc_p2p": lg(g("acc_p2p")), "l_gyro_p2p": lg(g("gyro_p2p")),
        "rhythm": g("rhythm"), "f_dom": g("f_dom"),
        "l_jerk_rms": lg(g("jerk_rms")), "l_jerk_peak": lg(g("jerk_peak")),
        "jerk_ratio": g("jerk_peak") / (g("jerk_rms") + 1e-3),
        "axis_share": g("axis_share"), "coupling": g("coupling"),
        "acc_mag_mean": g("acc_mag_mean"), "still": g("still"),
        # Level 2 rhythm features (0 in datasets built before they existed)
        "rhythm_mag": g0("rhythm_mag"), "f_mag": g0("f_mag"),
        "onset_regularity": g0("onset_regularity"), "onset_rate": g0("onset_rate"),
        "onset_slope": g0("onset_slope"), "onsets": g0("onsets"),
    }


def target(ix, row):
    c = row[ix["cls"]]
    if c in NEG_EXCLUDE:
        return None
    return 1 if c == "clonic" else 0


# ---------------------------------------------------------------- models

class Logistic:
    def __init__(self, feats):
        self.feats = feats

    def fit(self, X, y, epochs=8, lr=0.05, l2=1e-4, seed=1):
        n, d = len(X), len(self.feats)
        self.mu = [sum(x[j] for x in X) / n for j in range(d)]
        self.sd = [math.sqrt(sum((x[j] - self.mu[j]) ** 2 for x in X) / n) or 1.0 for j in range(d)]
        Z = [[(x[j] - self.mu[j]) / self.sd[j] for j in range(d)] for x in X]
        pos = sum(y) or 1
        wpos, wneg = n / (2.0 * pos), n / (2.0 * (n - pos or 1))
        self.w, self.b = [0.0] * d, 0.0
        rng = random.Random(seed)
        idx = list(range(n))
        for ep in range(epochs):
            rng.shuffle(idx)
            step = lr / (1 + ep)
            for i in idx:
                z = Z[i]
                s = self.b + sum(wj * zj for wj, zj in zip(self.w, z))
                p = 1.0 / (1.0 + math.exp(-max(-30.0, min(30.0, s))))
                gerr = (p - y[i]) * (wpos if y[i] else wneg)
                for j in range(d):
                    self.w[j] -= step * (gerr * z[j] + l2 * self.w[j])
                self.b -= step * gerr
        return self

    def prob(self, x):
        s = self.b + sum(wj * (x[j] - self.mu[j]) / self.sd[j] for j, wj in enumerate(self.w))
        return 1.0 / (1.0 + math.exp(-max(-30.0, min(30.0, s))))

    def export(self):
        return {"type": "logistic", "features": self.feats, "mean": self.mu, "std": self.sd,
                "weights": self.w, "bias": self.b}


def quantile_edges(X, d, nbins=32):
    edges = []
    for j in range(d):
        v = sorted(x[j] for x in X)
        e = sorted(set(v[int(len(v) * k / nbins)] for k in range(1, nbins)))
        edges.append(e)
    return edges


def to_bins(X, edges):
    import bisect
    return [[bisect.bisect_right(edges[j], x[j]) for j in range(len(edges))] for x in X]


class Tree:
    """CART on binned features. For classification (Gini, weighted) or for regression of
    gradients (boosting). Leaves store a value."""

    def __init__(self, depth, min_leaf=50):
        self.depth, self.min_leaf = depth, min_leaf

    def fit(self, B, target_vals, weights, edges, mode="class", hess=None):
        self.edges = edges
        self.root = self._grow(list(range(len(B))), B, target_vals, weights, 0, mode, hess)
        return self

    def _leaf(self, idx, t, w, mode, hess):
        if mode == "class":
            sw = sum(w[i] for i in idx) or 1e-9
            return {"leaf": sum(w[i] * t[i] for i in idx) / sw}
        g = sum(t[i] for i in idx)
        h = sum(hess[i] for i in idx) + 1.0
        return {"leaf": -g / h}

    def _grow(self, idx, B, t, w, depth, mode, hess):
        if depth >= self.depth or len(idx) < 2 * self.min_leaf:
            return self._leaf(idx, t, w, mode, hess)
        d = len(B[0])
        best = None
        for j in range(d):
            nb = len(self.edges[j]) + 1
            sw = [0.0] * nb
            st = [0.0] * nb
            sh = [0.0] * nb
            cnt = [0] * nb
            for i in idx:
                b = B[i][j]
                cnt[b] += 1
                if mode == "class":
                    sw[b] += w[i]
                    st[b] += w[i] * t[i]
                else:
                    st[b] += t[i]
                    sh[b] += hess[i]
            tot_w, tot_t, tot_h, tot_c = sum(sw), sum(st), sum(sh), len(idx)
            lw = lt = lh = 0.0
            lc = 0
            for b in range(nb - 1):
                lw += sw[b]; lt += st[b]; lh += sh[b]; lc += cnt[b]
                rc = tot_c - lc
                if lc < self.min_leaf or rc < self.min_leaf:
                    continue
                if mode == "class":
                    rw, rt = tot_w - lw, tot_t - lt
                    if lw <= 0 or rw <= 0:
                        continue
                    gain = lt * lt / lw + rt * rt / rw          # weighted Gini reduction (up to constants)
                else:
                    rt, rh = tot_t - lt, tot_h - lh
                    gain = lt * lt / (lh + 1.0) + rt * rt / (rh + 1.0)
                if best is None or gain > best[0]:
                    best = (gain, j, b)
        if best is None:
            return self._leaf(idx, t, w, mode, hess)
        _, j, b = best
        left = [i for i in idx if B[i][j] <= b]
        right = [i for i in idx if B[i][j] > b]
        return {"f": j, "bin": b, "thr": self.edges[j][b],
                "l": self._grow(left, B, t, w, depth + 1, mode, hess),
                "r": self._grow(right, B, t, w, depth + 1, mode, hess)}

    def value(self, x):
        # Training bins with bisect_right, so bin <= b means x < edges[b]: go left if x < thr.
        n = self.root
        while "leaf" not in n:
            n = n["l"] if x[n["f"]] < n["thr"] else n["r"]
        return n["leaf"]


class TreeModel:
    def __init__(self, feats, depth=4):
        self.feats, self.depth = feats, depth

    def fit(self, X, y, **_):
        self.edges = quantile_edges(X, len(self.feats))
        B = to_bins(X, self.edges)
        pos = sum(y) or 1
        n = len(y)
        w = [n / (2.0 * pos) if yi else n / (2.0 * (n - pos or 1)) for yi in y]
        self.tree = Tree(self.depth).fit(B, y, w, self.edges, mode="class")
        return self

    def prob(self, x):
        return self.tree.value(x)

    def export(self):
        return {"type": "tree", "rule": "left if x < thr", "features": self.feats, "tree": self.tree.root}


class Boosted:
    def __init__(self, feats, rounds=60, depth=2, lr=0.3):
        self.feats, self.rounds, self.depth, self.lr = feats, rounds, depth, lr

    def fit(self, X, y, **_):
        self.edges = quantile_edges(X, len(self.feats))
        B = to_bins(X, self.edges)
        n = len(y)
        pos = sum(y) or 1
        cw = [n / (2.0 * pos) if yi else n / (2.0 * (n - pos or 1)) for yi in y]
        F = [0.0] * n
        self.trees = []
        for _ in range(self.rounds):
            p = [1.0 / (1.0 + math.exp(-max(-30.0, min(30.0, f)))) for f in F]
            g = [cw[i] * (p[i] - y[i]) for i in range(n)]
            h = [cw[i] * p[i] * (1 - p[i]) for i in range(n)]
            t = Tree(self.depth, min_leaf=100).fit(B, g, None, self.edges, mode="grad", hess=h)
            self.trees.append(t)
            for i in range(n):
                F[i] += self.lr * t.value(X[i])
        return self

    def prob(self, x):
        f = sum(self.lr * t.value(x) for t in self.trees)
        return 1.0 / (1.0 + math.exp(-max(-30.0, min(30.0, f))))

    def export(self):
        return {"type": "boosted", "rule": "left if x < thr", "features": self.feats, "lr": self.lr,
                "trees": [t.root for t in self.trees]}


# ---------------------------------------------------------------- evaluation

def auc(scores, labels):
    pairs = sorted(zip(scores, labels))
    pos = sum(labels)
    neg = len(labels) - pos
    if not pos or not neg:
        return float("nan")
    rank_sum, i = 0.0, 0
    while i < len(pairs):
        j = i
        while j < len(pairs) and pairs[j][0] == pairs[i][0]:
            j += 1
        avg = (i + j + 1) / 2.0
        rank_sum += avg * sum(l for _, l in pairs[i:j])
        i = j
    return (rank_sum - pos * (pos + 1) / 2.0) / (pos * neg)


def sequences(ix, rows):
    """Test occurrences, in time order: key -> dict of feature rows (all features), classes,
    times and the Level 1 detector's states."""
    seqs = {}
    for r in rows:
        seqs.setdefault((r[ix["kind"]], r[ix["occ"]]), []).append(r)
    out = {}
    for key, v in seqs.items():
        v.sort(key=lambda r: float(r[ix["t_rel_s"]]))
        ds = [derive(ix, r) for r in v]
        out[key] = {"x": [[d[f] for f in ALL] for d in ds],
                    "cls": [r[ix["cls"]] for r in v],
                    "t": [float(r[ix["t_rel_s"]]) for r in v],
                    "state": [r[ix["state"]] for r in v]}
    return out


def events(probs, thr, P, M, quiet_s=10):
    """Alert indices for one sequence of per-run probabilities (one run per second)."""
    alerts, armed, quiet, window = [], True, 0, []
    for k, p in enumerate(probs):
        window.append(p >= thr)
        if len(window) > M:
            window.pop(0)
        if armed and sum(window) >= P:
            alerts.append(k)
            armed, quiet = False, 0
        if not armed:
            quiet = quiet + 1 if p < thr else 0
            if quiet >= quiet_s:
                armed = True
    return alerts


SEIZURE_CLS = ("tonic", "clonic_onset", "clonic", "post")


def score_alerts(seqs, alerts_by_key):
    det, lats, seiz, fa, neg_s, fa_by = 0, [], 0, 0, 0.0, {}
    for key, sq in seqs.items():
        kind = key[0]
        al, t, cls = alerts_by_key[key], sq["t"], sq["cls"]
        if kind == "seizure":
            seiz += 1
            onset = next((t[k] for k, c in enumerate(cls) if c in ("clonic_onset", "clonic")), None)
            inside = [k for k in al if cls[k] in SEIZURE_CLS]
            if inside and onset is not None:
                det += 1
                lats.append(t[inside[0]] - onset)
        else:
            fa += len(al)
            fa_by[kind] = fa_by.get(kind, 0) + len(al)
            neg_s += (t[-1] - t[0]) if len(t) > 1 else 0
    lats.sort()
    return {"detected": det, "seizures": seiz, "det_rate": det / seiz if seiz else float("nan"),
            "latency_median": lats[len(lats) // 2] if lats else float("nan"),
            "latency_p90": lats[int(len(lats) * 0.9)] if lats else float("nan"),
            "false_alarms": fa, "neg_hours": neg_s / 3600.0,
            "fa_per_hour": fa / (neg_s / 3600.0) if neg_s else float("nan"), "fa_by": fa_by}


def operating_point(seqs, probs_by_key, fa_target, P, M):
    """Lowest threshold (on a grid) with false alarms per hour <= target."""
    for thr in [0.5, 0.6, 0.7, 0.8, 0.85, 0.9, 0.93, 0.95, 0.97, 0.98, 0.99, 0.995]:
        m = score_alerts(seqs, {k: events(p, thr, P, M) for k, p in probs_by_key.items()})
        if m["fa_per_hour"] <= fa_target:
            return thr, m
    return 0.995, m


def level1_metrics(seqs):
    """The current detector on the same test set: an alert when its state enters Alert."""
    al = {}
    for key, sq in seqs.items():
        st = sq["state"]
        al[key] = [k for k in range(len(st)) if st[k] == "Alert" and (k == 0 or st[k - 1] != "Alert")]
    return score_alerts(seqs, al)


# ---------------------------------------------------------------- main

def train_matrix(ix, rows):
    """All features once; returns (X with ALL features, y, kinds)."""
    X, y, kinds = [], [], []
    for r in rows:
        t = target(ix, r)
        if t is None:
            continue
        d = derive(ix, r)
        X.append([d[f] for f in ALL])
        y.append(t)
        kinds.append(r[ix["kind"]])
    return X, y, kinds


def fmt_m(m):
    return (f"{m['detected']}/{m['seizures']} detected ({100 * m['det_rate']:.0f}%), latency median "
            f"{m['latency_median']:.0f} s (90%: {m['latency_p90']:.0f} s), {m['false_alarms']} false alarms "
            f"in {m['neg_hours']:.1f} h ({m['fa_per_hour']:.2f}/h)")


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--quick", action="store_true")
    p.add_argument("--train-rows", type=int, default=60000)
    p.add_argument("--fa-per-hour", type=float, default=0.5)
    p.add_argument("--persist", default="8/10", help="P/M: alert when P of the last M runs are positive")
    p.add_argument("--dataset", help="tag of the dataset in ablations/cache (default: newest)")
    args = p.parse_args(argv)
    P, M = (int(v) for v in args.persist.split("/"))
    if args.quick:
        args.train_rows = 12000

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
    ix, train_rows = load(train_path, args.train_rows)
    _, test_rows = load(test_path)
    test_seqs = sequences(ix, test_rows)
    print(f"dataset {tag}: {len(train_rows)} training rows (subsample), {len(test_rows)} test rows, "
          f"{len(test_seqs)} test occurrences", flush=True)

    out_dir = os.path.join(HERE, "results", tag)
    os.makedirs(out_dir, exist_ok=True)
    lines = [f"# Ablation and ML results, dataset {tag}", "",
             "Synthetic data from tools/synth_eval.py, randomised (watch angle, offsets) by "
             "ablations/build_dataset.py. **Not clinical data**: these numbers compare features and "
             "models with each other.", "",
             f"Training: {len(train_rows)} windows (subsample). Test: {len(test_seqs)} held-out occurrences. "
             f"Event rule: alert when the probability is at or above the threshold in {P} of the last "
             f"{M} detector runs; the threshold is the lowest that keeps false alarms at or below "
             f"{args.fa_per_hour}/h on the test activities.", ""]

    base = level1_metrics(test_seqs)
    lines += ["## The current detector (Level 1) on the same test set", "", fmt_m(base), "",
              "False alarms by activity: " + ", ".join(f"{k} {v}" for k, v in sorted(base["fa_by"].items()) if v),
              ""]
    print("Level 1:", fmt_m(base), flush=True)

    XA, yA, kA = train_matrix(ix, train_rows)
    test_flat = [(key, k) for key, sq in test_seqs.items() for k in range(len(sq["x"]))]

    def run_model(cls, feats, exclude_kind=None, **kw):
        cols = [ALL.index(f) for f in feats]
        X = [[x[j] for j in cols] for x, kd in zip(XA, kA) if kd != exclude_kind]
        y = [yy for yy, kd in zip(yA, kA) if kd != exclude_kind]
        m = cls(feats, **kw).fit(X, y)
        probs = {key: [m.prob([x[j] for j in cols]) for x in sq["x"]] for key, sq in test_seqs.items()}
        sc, lab = [], []
        for key, k in test_flat:
            c = test_seqs[key]["cls"][k]
            if c in NEG_EXCLUDE:
                continue
            sc.append(probs[key][k])
            lab.append(1 if c == "clonic" else 0)
        thr, em = operating_point(test_seqs, probs, args.fa_per_hour, P, M)
        return m, auc(sc, lab), thr, em

    lines += ["## Models with every feature", "", "| Model | Window AUC | Threshold | Event result |",
              "|---|---|---|---|"]
    models = {}
    for name, cls, kw in (("logistic regression", Logistic, {}),
                          ("decision tree (depth 4)", TreeModel, {}),
                          ("boosted trees (60 x depth 2)", Boosted, {"rounds": 20 if args.quick else 60})):
        t1 = time.time()
        m, a, thr, em = run_model(cls, ALL, **kw)
        models[name] = m
        lines.append(f"| {name} | {a:.3f} | {thr} | {fmt_m(em)} |")
        print(f"{name}: AUC {a:.3f}, thr {thr}: {fmt_m(em)}  [{time.time() - t1:.0f} s]", flush=True)
        with open(os.path.join(out_dir, name.split(" ")[0] + ".json"), "w", encoding="utf-8") as f:
            json.dump(m.export(), f)
        if name.startswith("boosted"):
            lines += ["", "Boosted trees, false alarms by activity: " +
                      (", ".join(f"{k} {v}" for k, v in sorted(em["fa_by"].items()) if v) or "none")]
    lines.append("")

    lines += ["## Ablations: each feature group removed", "",
              "| Removed | Features left | Logistic: AUC / event result | Boosted: AUC / event result |",
              "|---|---|---|---|"]
    for g, fs in GROUPS.items():
        feats = [f for f in ALL if f not in fs]
        row = [g, str(len(feats))]
        for cls, kw in ((Logistic, {}), (Boosted, {"rounds": 15 if args.quick else 40})):
            _, a, thr, em = run_model(cls, feats, **kw)
            row.append(f"{a:.3f} / {em['det_rate'] * 100:.0f}% at {em['fa_per_hour']:.2f} FA/h, "
                       f"latency {em['latency_median']:.0f} s")
        lines.append("| " + " | ".join(row) + " |")
        print("without", g, row[2:], flush=True)
    lines.append("")

    lines += ["## Unseen activities: trained without one activity, false alarms on it", "",
              "| Left out of training | False alarms on it (boosted trees, at the operating threshold) |",
              "|---|---|"]
    for held in ("brushing_vigorous", "scrubbing", "hand_shake", "hair_brushing", "stirring"):
        _, a, thr, em = run_model(Boosted, ALL, exclude_kind=held, rounds=15 if args.quick else 40)
        lines.append(f"| {held} | {em['fa_by'].get(held, 0)} (in {len([k for k in test_seqs if k[0] == held])} "
                     f"test occurrences); overall {fmt_m(em)} |")
        print("unseen", held, em["fa_by"].get(held, 0), flush=True)
    lines.append("")
    lines.append(f"Run time {time.time() - t0:.0f} s.")
    with open(os.path.join(out_dir, "report.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print(f"wrote {os.path.relpath(os.path.join(out_dir, 'report.md'))}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
