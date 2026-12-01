#!/usr/bin/env python3
"""Check a SynapSense IMU recording and print a report.

    python3 tools/check_recording.py recording.csv
    python3 tools/check_recording.py rest.csv --rest            # also check it was still
    python3 tools/check_recording.py run.csv --max-missed 2 --rate-tol 0.05

Checks, per segment (each header starts a new segment):
  * timestamps always increase (no duplicated or reordered lines)
  * measured sample rate is within --rate-tol of the header's odr_hz
  * missed samples from timestamp gaps (same formula as the firmware) <= --max-missed
  * no clipped samples (an axis at +32767 / -32768) unless --allow-saturation
  * no frozen stretch (all six values identical for >= 3 s)
  * with --rest: |acceleration| averages 1 g (+/-0.1 g) and the gyro is quiet
    (mean within +/-10 dps, standard deviation under 1 dps)

Exit code: 0 all checks passed, 1 a check failed, 2 the file has no usable data.
Pure Python 3 standard library.
"""

import argparse
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import imu_csv  # noqa: E402

FROZEN_SECONDS = 3


def mean_std(xs):
    n = len(xs)
    if n == 0:
        return 0.0, 0.0
    m = sum(xs) / n
    var = sum((x - m) ** 2 for x in xs) / n
    return m, math.sqrt(var)


def analyse_segment(seg):
    """Return a dict of measurements for one segment."""
    s = seg.samples
    odr = seg.odr_hz
    per = imu_csv.period_us(odr)
    r = {
        "n": len(s),
        "odr_hz": odr,
        "duration_s": 0.0,
        "rate_hz": 0.0,
        "non_increasing": 0,
        "missed": 0,
        "largest_gap_ms": 0,
        "saturated": 0,
        "frozen_runs": 0,
        "longest_frozen_s": 0.0,
    }
    if len(s) >= 2:
        span = (s[-1][0] - s[0][0]) & 0xFFFFFFFF
        r["duration_s"] = span / 1000.0
        r["rate_hz"] = (len(s) - 1) * 1000.0 / span if span > 0 else 0.0
    frozen_len = odr * FROZEN_SECONDS
    run = 0
    for i, row in enumerate(s):
        if any(v in (imu_csv.INT16_MIN, imu_csv.INT16_MAX) for v in row[1:]):
            r["saturated"] += 1
        if i == 0:
            continue
        prev = s[i - 1]
        dt = (row[0] - prev[0]) & 0xFFFFFFFF
        if dt == 0 or dt >= 0x80000000:
            r["non_increasing"] += 1
        else:
            r["missed"] += imu_csv.missed_between(prev[0], row[0], per)
            r["largest_gap_ms"] = max(r["largest_gap_ms"], dt)
        if row[1:] == prev[1:]:
            run += 1
            if run == frozen_len:
                r["frozen_runs"] += 1
            r["longest_frozen_s"] = max(r["longest_frozen_s"], run / odr)
        else:
            run = 0
    # Physical-unit statistics
    ka, kg = seg.acc_g_per_lsb, seg.gyro_dps_per_lsb
    r["acc_g"] = [mean_std([row[1 + k] * ka for row in s]) for k in range(3)]
    r["gyro_dps"] = [mean_std([row[4 + k] * kg for row in s]) for k in range(3)]
    r["acc_g_minmax"] = [(min(row[1 + k] for row in s) * ka, max(row[1 + k] for row in s) * ka)
                         for k in range(3)] if s else []
    r["gyro_dps_minmax"] = [(min(row[4 + k] for row in s) * kg, max(row[4 + k] for row in s) * kg)
                            for k in range(3)] if s else []
    mags = [math.sqrt(sum((row[1 + k] * ka) ** 2 for k in range(3))) for row in s]
    r["acc_mag_g"] = mean_std(mags)
    return r


def check(rec, args):
    """Print the report; return the exit code."""
    failures = []
    total = sum(len(seg.samples) for seg in rec.segments)
    print(f"segments: {len(rec.segments)}   samples: {total}   "
          f"skipped by recorder: {rec.skipped}   unparsed data lines: {rec.bad_lines}   "
          f"other lines ignored: {rec.other_lines}")
    if total < 2:
        print("RESULT: no usable data")
        return 2
    if rec.bad_lines:
        failures.append(f"{rec.bad_lines} data line(s) could not be parsed")
    if rec.skipped and not args.allow_skipped:
        failures.append(f"recorder fell behind and skipped {rec.skipped} sample(s)")

    for idx, seg in enumerate(rec.segments, 1):
        problem = seg.header_problem()
        if problem:
            print(f"\n--- segment {idx}: unusable header ({problem}); segment not analysed")
            failures.append(f"segment {idx}: unusable header value: {problem}")
            continue
        r = analyse_segment(seg)
        hdr = seg.header
        print(f"\n--- segment {idx}: board={hdr.get('board', '?')} odr_hz={r['odr_hz']} "
              f"reset_cause={hdr.get('reset_cause', '?')} imu_ok={hdr.get('imu_ok', '?')}")
        if "format" not in hdr:
            failures.append(f"segment {idx}: data before any header")
        print(f"  samples {r['n']}, {r['duration_s']:.2f} s, measured rate {r['rate_hz']:.3f} Hz")
        print(f"  missed (from gaps) {r['missed']}, largest gap {r['largest_gap_ms']} ms, "
              f"non-increasing timestamps {r['non_increasing']}")
        print(f"  clipped samples {r['saturated']}, frozen stretches >= {FROZEN_SECONDS} s: "
              f"{r['frozen_runs']} (longest {r['longest_frozen_s']:.2f} s)")
        names = "xyz"
        for k in range(3):
            (m, sd), (lo, hi) = r["acc_g"][k], r["acc_g_minmax"][k]
            print(f"  acc {names[k]}: mean {m:+.3f} g  std {sd:.3f}  min {lo:+.3f}  max {hi:+.3f}")
        for k in range(3):
            (m, sd), (lo, hi) = r["gyro_dps"][k], r["gyro_dps_minmax"][k]
            print(f"  gyro {names[k]}: mean {m:+.2f} dps  std {sd:.2f}  min {lo:+.1f}  max {hi:+.1f}")
        mag_m, mag_sd = r["acc_mag_g"]
        print(f"  |acc|: mean {mag_m:.3f} g  std {mag_sd:.3f}")

        if r["n"] >= 2:
            if r["rate_hz"] <= 0 or abs(r["rate_hz"] - r["odr_hz"]) > args.rate_tol * r["odr_hz"]:
                failures.append(f"segment {idx}: rate {r['rate_hz']:.3f} Hz not within "
                                f"{args.rate_tol * 100:.0f}% of {r['odr_hz']} Hz")
        if r["non_increasing"]:
            failures.append(f"segment {idx}: {r['non_increasing']} non-increasing timestamp(s)")
        if r["missed"] > args.max_missed:
            failures.append(f"segment {idx}: {r['missed']} missed sample(s) (allowed {args.max_missed})")
        if r["saturated"] and not args.allow_saturation:
            failures.append(f"segment {idx}: {r['saturated']} clipped sample(s)")
        if r["frozen_runs"]:
            failures.append(f"segment {idx}: frozen data for >= {FROZEN_SECONDS} s")
        if args.rest:
            if abs(mag_m - 1.0) > 0.1:
                failures.append(f"segment {idx}: at rest |acc| should be ~1 g, got {mag_m:.3f} g")
            gyro_mean_max = max(abs(r["gyro_dps"][k][0]) for k in range(3))
            gyro_std_max = max(r["gyro_dps"][k][1] for k in range(3))
            if gyro_mean_max > args.rest_gyro_bias or gyro_std_max > args.rest_gyro_std:
                failures.append(f"segment {idx}: gyro not quiet at rest (|mean| up to "
                                f"{gyro_mean_max:.2f} dps, std up to {gyro_std_max:.2f} dps)")

    if rec.status_lines:
        last = rec.status_lines[-1]
        keys = ["ok", "total", "missed", "saturated", "polled", "i2c_errors", "stalls", "recoveries",
                "frozen", "spurious", "gyro_late", "int1_pulses", "rate_mhz", "recorder_skipped"]
        print("\nlast firmware status: " + "  ".join(f"{k}={last.get(k, '?')}" for k in keys))
        if last.get("ok") == "0":
            failures.append("firmware reports the IMU is not OK")

    print()
    if failures:
        print("RESULT: FAIL")
        for f in failures:
            print("  - " + f)
        return 1
    print("RESULT: PASS")
    return 0


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("file")
    p.add_argument("--rate-tol", type=float, default=0.03,
                   help="allowed relative error of the measured rate (default 0.03 = 3%%)")
    p.add_argument("--max-missed", type=int, default=0, help="allowed missed samples (default 0)")
    p.add_argument("--allow-saturation", action="store_true", help="don't fail on clipped samples")
    p.add_argument("--allow-skipped", action="store_true", help="don't fail if the recorder skipped")
    p.add_argument("--rest", action="store_true", help="the board was still: check gravity and gyro")
    p.add_argument("--rest-gyro-bias", type=float, default=10.0,
                   help="max |gyro mean| at rest in dps (default 10: a loose sanity bound; "
                        "the real zero-rate offset is measured at bring-up)")
    p.add_argument("--rest-gyro-std", type=float, default=1.0,
                   help="max gyro std at rest in dps (default 1)")
    args = p.parse_args(argv)
    try:
        rec = imu_csv.read(args.file)
    except OSError as e:
        print(f"cannot read {args.file}: {e}")
        return 2
    return check(rec, args)


if __name__ == "__main__":
    sys.exit(main())
