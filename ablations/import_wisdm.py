#!/usr/bin/env python3
"""Convert the WISDM 2019 smartwatch recordings into SynapSense recordings.

    .venv/bin/python -I ablations/import_wisdm.py     # reads ablations/external/wisdm2019/

WISDM 2019 (UCI dataset 507, CC BY 4.0; Weiss, Fordham University): 51 people, 18 activities
of about 3 minutes each, a smartwatch on the dominant wrist, accelerometer (m/s^2) and
gyroscope (rad/s) at 20 Hz, lines "subject,activity,timestamp_ns,x,y,z;".

For every (subject, activity) this writes ablations/external/wisdm2019/converted/
wisdm_<subject>_<activity>.csv in the firmware's CSV format plus a label file:
  * accelerometer and gyroscope aligned on their common time span and resampled to 52 Hz
    by linear interpolation (stretches with a gap over 0.5 s are cut out);
  * units converted to the LSM6DS3TR-C's counts (0.488 mg, 70 mdps), clipped to 16 bits;
  * one label over the whole file, "wisdm_<activity name>".

Caveats when using these as negatives:
  * they were sampled at 20 Hz, so nothing above 10 Hz survives, and jerk-type features are
    smaller than at the board's 52 Hz;
  * a different watch, worn in a different way.
They are real human activity, which no synthetic generator is.

Downloaded data is untrusted: this script only parses numbers, skips any malformed line,
and is meant to be run with python -I.
"""

import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))
import imu_csv  # noqa: E402

SRC = os.path.join(HERE, "external", "wisdm2019", "wisdm-dataset", "raw", "watch")
OUT = os.path.join(HERE, "external", "wisdm2019", "converted")
NAMES = {"A": "walking", "B": "jogging", "C": "stairs", "D": "sitting", "E": "standing", "F": "typing",
         "G": "brushing_teeth", "H": "eating_soup", "I": "eating_chips", "J": "eating_pasta",
         "K": "drinking", "L": "eating_sandwich", "M": "kicking", "O": "playing_catch",
         "P": "dribbling", "Q": "writing", "R": "clapping", "S": "folding_clothes"}
G0 = 9.80665
ODR = 52
T0_MS = 100000


def read(path):
    """{activity: sorted [(t_s, x, y, z)]}, malformed lines skipped."""
    out = {}
    with open(path, encoding="ascii", errors="replace") as f:
        for line in f:
            parts = line.strip().rstrip(";").split(",")
            if len(parts) != 6 or parts[1] not in NAMES:
                continue
            try:
                t = int(parts[2]) / 1e9
                x, y, z = float(parts[3]), float(parts[4]), float(parts[5])
            except ValueError:
                continue
            if not all(math.isfinite(v) for v in (x, y, z)):
                continue
            out.setdefault(parts[1], []).append((t, x, y, z))
    for k in out:
        out[k].sort()
        dedup = []
        for r in out[k]:
            if not dedup or r[0] > dedup[-1][0]:
                dedup.append(r)
        out[k] = dedup
    return out


def interp(series, t):
    """Linear interpolation of a sorted [(t, x, y, z)] list at sorted times t; None in gaps."""
    out, j = [], 0
    for tt in t:
        while j + 1 < len(series) and series[j + 1][0] <= tt:
            j += 1
        if j + 1 >= len(series) or series[j][0] > tt:
            out.append(None)
            continue
        a, b = series[j], series[j + 1]
        if b[0] - a[0] > 0.5:
            out.append(None)
            continue
        w = (tt - a[0]) / (b[0] - a[0])
        out.append(tuple(a[k] + w * (b[k] - a[k]) for k in (1, 2, 3)))
    return out


def q(v, per):
    return max(imu_csv.INT16_MIN, min(imu_csv.INT16_MAX, int(round(v / per))))


def main():
    os.makedirs(OUT, exist_ok=True)
    subjects = sorted(f.split("_")[1] for f in os.listdir(os.path.join(SRC, "accel")) if f.endswith(".txt"))
    n_files, hours = 0, 0.0
    with open(os.path.join(OUT, "manifest.csv"), "w", encoding="utf-8") as m:
        m.write("file,labels,kind\n")
        for s in subjects:
            acc = read(os.path.join(SRC, "accel", f"data_{s}_accel_watch.txt"))
            gyr = read(os.path.join(SRC, "gyro", f"data_{s}_gyro_watch.txt"))
            for code, name in NAMES.items():
                a, g = acc.get(code, []), gyr.get(code, [])
                if len(a) < 200 or len(g) < 200:
                    continue
                start, end = max(a[0][0], g[0][0]), min(a[-1][0], g[-1][0])
                if end - start < 20:
                    continue
                n = int((end - start) * ODR)
                times = [start + i / ODR for i in range(n)]
                ai, gi = interp(a, times), interp(g, times)
                rows, i_out = [], 0
                for k in range(n):
                    if ai[k] is None or gi[k] is None:
                        continue
                    t_ms = T0_MS + int(math.floor(i_out * 1000.0 / ODR))
                    i_out += 1
                    rows.append((t_ms,) + tuple(q(v / G0, 0.000488) for v in ai[k]) +
                                tuple(q(math.degrees(v), 0.070) for v in gi[k]))
                if len(rows) < 20 * ODR:
                    continue
                base = f"wisdm_{s}_{name}"
                with open(os.path.join(OUT, base + ".csv"), "w", encoding="utf-8") as f:
                    for line in imu_csv.header_lines("wisdm2019-watch", ODR, reset_cause="none", imu_ok=1,
                                                     extra=f"wisdm2019 subject={s} activity={name} "
                                                           "resampled-from=20Hz"):
                        f.write(line + "\n")
                    for r in rows:
                        f.write(",".join(str(v) for v in r) + "\n")
                with open(os.path.join(OUT, base + ".labels.csv"), "w", encoding="utf-8") as f:
                    f.write(f"start_ms,end_ms,label\n{rows[0][0]},{rows[-1][0]},wisdm_{name}\n")
                m.write(f"{base}.csv,{base}.labels.csv,wisdm_{name}\n")
                n_files += 1
                hours += len(rows) / ODR / 3600
            print(f"subject {s}: done ({n_files} files, {hours:.1f} h so far)", flush=True)
    print(f"wrote {n_files} recordings, {hours:.1f} h, to {OUT}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
