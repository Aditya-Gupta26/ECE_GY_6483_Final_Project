#!/usr/bin/env python3
"""Independent tests for tools/imu_csv.py, tools/check_recording.py, tools/synth_imu.py.

    python3 test_tools_indep.py --project <root> --harness <diff_harness binary> --work <dir>
                                [--recorder-out <dir with recorder test outputs>]

Expectations come from the module docstrings and from reference models written
here; the C harness (diff_harness.cpp) exposes the firmware's imu_core functions
for differential tests. Exit code 0 only if every check passed.
"""

import argparse
import contextlib
import io
import math
import os
import random
import subprocess
import sys
from fractions import Fraction

CHECKS = 0
FAILS = []
SECTION = ""


def check(cond, msg):
    global CHECKS
    CHECKS += 1
    if not cond:
        FAILS.append(f"[{SECTION}] {msg}")
        if len(FAILS) <= 60:
            print(f"FAIL [{SECTION}] {msg}")


def section(name):
    global SECTION
    SECTION = name


# ---------------------------------------------------------------- references
def ref_missed(prev, t, per):
    """Missing samples: round(dt/period) - 1, at least 0; ties go up (exact maths)."""
    dt = ((t - prev) % 2**32) * 1000
    q = Fraction(dt, per)
    r = math.floor(q + Fraction(1, 2))
    tie = (q - math.floor(q)) == Fraction(1, 2)
    return max(r - 1, 0), tie


def ref_rate(n, first, last):
    if n < 2:
        return 0, False
    span = (last - first) % 2**32
    if span == 0:
        return 0, False
    q = Fraction((n - 1) * 1000000, span)
    tie = (q - math.floor(q)) == Fraction(1, 2)
    return math.floor(q + Fraction(1, 2)), tie


def header(board="test", odr=52, cause="none", ok=1):
    """Header lines written from the format description in imu_csv's docstring."""
    return ["# synapsense-imu-csv v1",
            f"# board={board} odr_hz={odr} acc_ug_per_lsb=488 gyro_mdps_per_lsb=70 reset_cause={cause} imu_ok={ok}",
            "# columns=t_ms,ax,ay,az,gx,gy,gz"]


def t52(i, t0=1000):
    return t0 + (i * 1000) // 52


def moving_rows(n, t0=1000, start=0):
    """n rows at 52 Hz, all values changing every sample, nothing clipped, |acc| ~ 1 g."""
    rows = []
    for j in range(n):
        i = start + j
        rows.append((t52(i, t0), (i % 40) - 20, -((i * 7) % 30), 2049 + (i % 3) - 1, (i % 5) - 2, (i % 3) - 1, (i % 7) - 3))
    return rows


def lines_of(rows):
    return [",".join(str(v) for v in r) for r in rows]


# ---------------------------------------------------------------- harness
class Harness:
    def __init__(self, path):
        self.path = path

    def run(self, cmds):
        p = subprocess.run([self.path], input="\n".join(cmds) + "\n", capture_output=True, text=True)
        if p.returncode != 0:
            raise RuntimeError(f"harness exit {p.returncode}: {p.stderr}")
        return p.stdout


def run_main(mod, argv):
    """Call mod.main(argv); return (exit_code, stdout)."""
    buf = io.StringIO()
    code = None
    with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(io.StringIO()):
        try:
            code = mod.main(argv)
        except SystemExit as e:
            code = e.code if isinstance(e.code, int) else 1
    return code, buf.getvalue()


def write(path, lines):
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    return path


# ================================================================ tests
def test_imu_csv_basics(imu_csv):
    section("imu_csv.period_us")
    for odr, want in ((26, 38462), (52, 19231), (104, 9615), (208, 4808)):
        check(imu_csv.period_us(odr) == want, f"period_us({odr}) = {imu_csv.period_us(odr)}, want {want}")
        check(imu_csv.period_us(odr) == round(1e6 / odr), f"period_us({odr}) not the nearest microsecond")

    section("imu_csv.missed_between")
    P = 19231
    for prev, t, want in ((1000, 1000, 0), (1000, 1019, 0), (1000, 1028, 0), (1000, 1029, 1), (1000, 1048, 1),
                          (1000, 1049, 2), (0, 10000, 519), (0xFFFFFFF0, 3, 0), (0xFFFFFFFF, 38, 1),
                          (0xFFFFFC18, 0x2328, 519), (0, 0xFFFFFFFF, 223335618)):
        got = imu_csv.missed_between(prev, t, P)
        check(got == want, f"missed_between({prev}, {t}) = {got}, want {want}")
    rnd = random.Random(1)
    bad = 0
    for _ in range(20000):
        per = rnd.choice([4808, 9615, 19231, 38462, rnd.randint(1, 10**6)])
        prev = rnd.randrange(2**32)
        dt = rnd.choice([rnd.randrange(200), rnd.randrange(10**6), rnd.randrange(2**32)])
        t = (prev + dt) % 2**32
        want, tie = ref_missed(prev, t, per)
        got = imu_csv.missed_between(prev, t, per)
        if got != want and not (tie and got == max(want - 1, 0)):
            bad += 1
    check(bad == 0, f"random missed_between mismatches vs reference: {bad}")


def test_differential(imu_csv, h):
    section("differential C vs Python: missed")
    rnd = random.Random(2)
    cases = []
    for _ in range(30000):
        per = rnd.choice([4808, 9615, 19231, 38462, rnd.randint(1000, 10**6), rnd.randint(1, 2**32 - 1)])
        prev = rnd.choice([rnd.randrange(2**32), 2**32 - 1 - rnd.randrange(500), rnd.randrange(500)])
        dt = rnd.choice([rnd.randrange(100), rnd.randrange(100000), rnd.randrange(2**32), 2**32 - 1 - rnd.randrange(100)])
        cases.append((prev, (prev + dt) % 2**32, per))
    cases += [(0, 0, 1), (5, 5, 19231), (2**32 - 1, 0, 19231), (0, 2**32 - 1, 4808)]
    out = h.run([f"M {a} {b} {p}" for a, b, p in cases]).split()
    check(len(out) == len(cases), "harness answered every missed case")
    bad_c, bad_py, skipped = 0, 0, 0
    for (a, b, p), c in zip(cases, out):
        want, tie = ref_missed(a, b, p)
        if want > 2**32 - 1:
            skipped += 1      # not representable in the C uint32 result (periods < 1 ms): out of scope
            continue
        c = int(c)
        py = imu_csv.missed_between(a, b, p)
        ok = lambda v: v == want or (tie and v == max(want - 1, 0))
        if not ok(c):
            bad_c += 1
        if not ok(py) or py != c:
            bad_py += 1
    check(bad_c == 0, f"C imu_missed_between disagrees with the reference in {bad_c} cases")
    check(bad_py == 0, f"Python missed_between disagrees with C/reference in {bad_py} cases")

    section("differential C: rate")
    cases = []
    for _ in range(20000):
        n = rnd.choice([0, 1, 2, rnd.randint(2, 600), rnd.randint(2, 2080)])
        first = rnd.randrange(2**32)
        span = rnd.choice([0, 1, rnd.randint(1, 20000), rnd.randrange(2**32)])
        cases.append((n, first, (first + span) % 2**32))
    cases += [(521, 0, 10000), (521, 0xFFFFF000, (0xFFFFF000 + 10000) % 2**32), (2080, 0, 1)]
    out = h.run([f"R {n} {a} {b}" for n, a, b in cases]).split()
    bad = 0
    for (n, a, b), c in zip(cases, out):
        want, tie = ref_rate(n, a, b)
        if want > 2**32 - 1:
            continue
        if int(c) != want and not (tie and int(c) == want - 1):
            bad += 1
    check(bad == 0, f"imu_rate_millihz disagrees with the reference in {bad} cases")

    section("differential: C csv line -> Python parse")
    samples = []
    ext = [-32768, -32767, -1, 0, 1, 32766, 32767]
    for _ in range(5000):
        t = rnd.choice([rnd.randrange(2**32), 0, 2**32 - 1])
        vals = [rnd.choice(ext + [rnd.randint(-32768, 32767)]) for _ in range(6)]
        samples.append(tuple([t] + vals))
    out = h.run([f"C {' '.join(str(v) for v in s)}" for s in samples])
    hdr = h.run(["H xiao-nrf52840-sense 52 power-on 1"]).replace("END\n", "")
    rec = imu_csv.parse((hdr + out).splitlines(True))
    check(len(rec.segments) == 1, "one segment")
    got = rec.segments[0].samples if rec.segments else []
    check(got == samples, f"round trip: {sum(1 for x, y in zip(got, samples) if x != y)} differing samples, "
                          f"{len(got)} parsed of {len(samples)}")
    check(rec.bad_lines == 0 and rec.other_lines == 0, f"bad={rec.bad_lines} other={rec.other_lines}")
    if rec.segments:
        seg = rec.segments[0]
        check(seg.header.get("board") == "xiao-nrf52840-sense", "board from the C header")
        check(seg.odr_hz == 52, "odr from the C header")
        check(abs(seg.acc_g_per_lsb - 0.000488) < 1e-12 and abs(seg.gyro_dps_per_lsb - 0.070) < 1e-12, "factors")
        check(seg.header.get("columns") == "t_ms,ax,ay,az,gx,gy,gz", "columns")

    section("differential: C header == imu_csv.header_lines")
    for board, odr, cause, ok in (("xiao-nrf52840-sense", 52, "power-on", 1), ("disco-l475vg-iot01a", 104, "watchdog", 0),
                                  ("synthetic", 26, "none", 1), ("b", 208, "reset-pin", 0)):
        c = h.run([f"H {board} {odr} {cause} {ok}"]).replace("END\n", "")
        py = "\n".join(imu_csv.header_lines(board, odr, cause, ok)) + "\n"
        check(c == py, f"header differs for {board}: C {c!r} vs Python {py!r}")

    section("differential: C status line -> Python / check_recording")
    vals = [123456, 0, 0x6A, 0x6A, 1001, 2, 3, 12, 4, 5, 6, 7, 8, 9, 1010, 52000, 11]   # ... sat, polled, i2c ...
    line = h.run(["S " + " ".join(str(v) for v in vals)])
    rec = imu_csv.parse(header() + lines_of(moving_rows(60)) + [line.strip()])
    check(len(rec.status_lines) == 1, "status line recognised")
    st = rec.status_lines[0] if rec.status_lines else {}
    check(" saturated=3 polled=12 i2c_errors=4 " in line, f"status field order: {line!r}")
    want = {"ok": "0", "total": "1001", "missed": "2", "saturated": "3", "polled": "12", "i2c_errors": "4", "stalls": "5",
            "recoveries": "6", "frozen": "7", "spurious": "8", "gyro_late": "9", "int1_pulses": "1010",
            "rate_mhz": "52000", "recorder_skipped": "11", "t_ms": "123456"}
    for k, v in want.items():
        check(st.get(k) == v, f"status key {k}: {st.get(k)!r}, want {v!r}")
    return line.strip()


def test_parse(imu_csv):
    section("imu_csv.parse")
    doc = ["# synapsense-imu-csv v1",
           "# board=xiao-nrf52840-sense odr_hz=52 acc_ug_per_lsb=488 gyro_mdps_per_lsb=70 reset_cause=power-on imu_ok=1",
           "# columns=t_ms,ax,ay,az,gx,gy,gz",
           "123456,12,-40,2049,-3,0,7",
           "# status t_ms=123456 ok=1 missed=0",
           "# skipped=5"]
    r = imu_csv.parse(doc)
    check(len(r.segments) == 1 and r.segments[0].samples == [(123456, 12, -40, 2049, -3, 0, 7)], "docstring example")
    check(r.skipped == 5 and len(r.status_lines) == 1 and r.status_lines[0].get("ok") == "1", "status/skipped")
    check(r.segments[0].header.get("reset_cause") == "power-on", "header field")
    # Two headers -> two segments, header fields do not leak between segments.
    lines = header("a", 52) + ["# synthetic scenario=rest seed=1"] + lines_of(moving_rows(3)) + \
        header("b", 104) + lines_of(moving_rows(2, t0=50000))
    r = imu_csv.parse(lines)
    check(len(r.segments) == 2, "two segments")
    if len(r.segments) == 2:
        check(r.segments[0].header.get("board") == "a" and r.segments[1].header.get("board") == "b", "board per segment")
        check(r.segments[1].odr_hz == 104 and r.segments[0].odr_hz == 52, "odr per segment")
        check("scenario" not in r.segments[1].header, "segment 1's extra header field leaked into segment 2")
        check(len(r.segments[0].samples) == 3 and len(r.segments[1].samples) == 2, "samples per segment")
    # Header without data: no segment. Data before any header: a segment without 'format'.
    r = imu_csv.parse(header())
    check(len(r.segments) == 0, "header only -> no segment")
    r = imu_csv.parse(lines_of(moving_rows(3)) + header() + lines_of(moving_rows(2)))
    check(len(r.segments) == 2 and "format" not in r.segments[0].header and "format" in r.segments[1].header,
          "data before header")
    # Whitespace, CRLF, blank lines, monitor banners, damaged lines.
    r = imu_csv.parse(["", "--- Terminal on /dev/cu.usbmodem1101 | 115200 8-N-1", "--- Quit: Ctrl+C",
                       "\r\n", " 1000, 1, 2, 3, 4, 5, 6 \r\n", "1019,1,2,3,4,5,6\r\n", "1038,1,2,3\n",
                       "1057,1,2,3,4,5,6,7\n", "1076,1,2,3,4,5,x\n", "1095,1,2,3,4,5,\n", "1,2,3,4,5,6,7.5",
                       "hello world", "\x00\xff garbage", "-5,1,2,3,4,5,6"])
    total = sum(len(s.samples) for s in r.segments)
    check(total == 3, f"valid data lines parsed: {total}, want 3 (incl. the padded one and '-5,...')")
    check(r.bad_lines == 5, f"bad_lines = {r.bad_lines}, want 5 (truncated, extra field, non-numeric, trailing comma, 7.5)")
    check(r.other_lines == 4, f"other_lines = {r.other_lines}, want 4 (2 banners, text, garbage)")
    r = imu_csv.parse(["# skipped=3", "# skipped=4", "# skipped=x"])
    check(r.skipped == 7 and r.bad_lines == 1, "skipped sum / malformed skipped")
    # Extremes.
    r = imu_csv.parse(lines_of([(4294967295, -32768, 32767, 0, -32768, 32767, -1)]))
    check(r.segments and r.segments[0].samples[0] == (4294967295, -32768, 32767, 0, -32768, 32767, -1), "extremes")
    # Defaults when the header lacks factors.
    seg = imu_csv.Segment({})
    check(seg.odr_hz == 52 and abs(seg.acc_g_per_lsb - 0.000488) < 1e-12 and abs(seg.gyro_dps_per_lsb - 0.07) < 1e-12,
          "segment defaults")


def test_check_recording(cr, imu_csv, work, status_not_ok_line):
    section("check_recording exit codes")
    p = write(os.path.join(work, "good.csv"), header() + lines_of(moving_rows(52 * 20)))
    code, out = run_main(cr, [p])
    check(code == 0, f"clean 20 s recording -> exit {code}, want 0\n{out}")
    code, _ = run_main(cr, [write(os.path.join(work, "empty.csv"), [])])
    check(code == 2, f"empty file -> {code}, want 2")
    code, _ = run_main(cr, [write(os.path.join(work, "hdr.csv"), header())])
    check(code == 2, f"header only -> {code}, want 2")
    code, _ = run_main(cr, [write(os.path.join(work, "one.csv"), header() + lines_of(moving_rows(1)))])
    check(code == 2, f"one sample -> {code}, want 2")
    code, _ = run_main(cr, [os.path.join(work, "does-not-exist.csv")])
    check(code == 2, f"missing file -> {code}, want 2")
    code, _ = run_main(cr, [write(os.path.join(work, "nohdr.csv"), lines_of(moving_rows(100)))])
    check(code == 1, f"data before any header -> {code}, want 1")
    code, _ = run_main(cr, [write(os.path.join(work, "bad.csv"), header() + lines_of(moving_rows(100)) + ["1,2,3"])])
    check(code == 1, f"unparsed data line -> {code}, want 1")
    code, _ = run_main(cr, [write(os.path.join(work, "skip.csv"), header() + lines_of(moving_rows(100)) + ["# skipped=3"])])
    check(code == 1, f"recorder skipped -> {code}, want 1")
    code, _ = run_main(cr, [os.path.join(work, "skip.csv"), "--allow-skipped"])
    check(code == 0, f"recorder skipped with --allow-skipped -> {code}, want 0")
    code, out = run_main(cr, [write(os.path.join(work, "notok.csv"), header() + lines_of(moving_rows(100)) + [status_not_ok_line])])
    check(code == 1 and "not OK" in out, f"firmware status ok=0 (C-formatted line) -> {code}, want 1")
    okline = status_not_ok_line.replace(" ok=0 ", " ok=1 ")
    code, _ = run_main(cr, [write(os.path.join(work, "ok_last.csv"),
                                  header() + [status_not_ok_line] + lines_of(moving_rows(100)) + [okline])])
    check(code == 0, f"only the last status counts -> {code}, want 0")

    section("check_recording counting (hand-built)")

    def analyse(rows, odr=52):
        rec = imu_csv.parse(header(odr=odr) + lines_of(rows))
        return cr.analyse_segment(rec.segments[0])

    base = moving_rows(300)
    r = analyse(base)
    check((r["missed"], r["saturated"], r["frozen_runs"], r["non_increasing"]) == (0, 0, 0, 0), f"clean: {r}")
    check(abs(r["rate_hz"] - 52.0) < 0.05, f"rate {r['rate_hz']}")
    # Gap of exactly 29 ms (1.508 periods) -> 1 missed; 28 ms -> 0.
    for dt, want in ((28, 0), (29, 1), (48, 1), (49, 2), (77, 3)):
        rows = [list(x) for x in moving_rows(10)]
        for i in range(5, 10):
            rows[i][0] = rows[4][0] + dt + (rows[i][0] - rows[5][0])
        r = analyse([tuple(x) for x in rows])
        check(r["missed"] == want, f"gap {dt} ms -> missed {r['missed']}, want {want}")
        check(r["largest_gap_ms"] == max(dt, 20), f"largest gap {r['largest_gap_ms']} for {dt}")
    # Clipping: exactly the +32767 / -32768 values on any axis.
    for axis in range(1, 7):
        for v, want in ((32767, 1), (-32768, 1), (32766, 0), (-32767, 0)):
            rows = [list(x) for x in moving_rows(20)]
            rows[7][axis] = v
            r = analyse([tuple(x) for x in rows])
            check(r["saturated"] == want, f"axis {axis} value {v} -> saturated {r['saturated']}, want {want}")
    # Frozen: 3 s = 156 repeats at 52 Hz (157 identical samples) is frozen, 155 repeats is not.
    for repeats, want in ((155, 0), (156, 1), (400, 1)):
        rows = [list(x) for x in moving_rows(600)]
        for i in range(101, 101 + repeats):
            rows[i][1:] = rows[100][1:]
        r = analyse([tuple(x) for x in rows])
        check(r["frozen_runs"] == want, f"{repeats} repeats -> frozen_runs {r['frozen_runs']}, want {want}")
        check(abs(r["longest_frozen_s"] - repeats / 52) < 1e-9, f"longest frozen {r['longest_frozen_s']} for {repeats}")
    # Two frozen stretches separated by a change -> 2.
    rows = [list(x) for x in moving_rows(900)]
    for i in range(101, 301):
        rows[i][1:] = rows[100][1:]
    for i in range(501, 701):
        rows[i][1:] = rows[500][1:]
    check(analyse([tuple(x) for x in rows])["frozen_runs"] == 2, "two frozen stretches")
    # Non-increasing timestamps: duplicate line, equal, decreasing.
    rows = list(base)
    rows.insert(50, rows[50])
    r = analyse(rows)
    check(r["non_increasing"] == 1 and r["missed"] == 0, f"duplicate line: {r['non_increasing']}, missed {r['missed']}")
    rows = [list(x) for x in base]
    rows[60][0] = rows[59][0] - 5
    r = analyse([tuple(x) for x in rows])
    check(r["non_increasing"] == 1, f"decreasing timestamp: {r['non_increasing']}")
    # Wrap-around of t_ms inside a segment.
    rows = [((x[0] % 2**32),) + tuple(x[1:]) for x in moving_rows(200, t0=2**32 - 1500)]
    check(any(rows[i][0] < rows[i - 1][0] for i in range(1, len(rows))), "wrap test data does wrap")
    r = analyse(rows)
    check(r["non_increasing"] == 0 and r["missed"] == 0 and abs(r["rate_hz"] - 52) < 0.1,
          f"wrap: non_inc {r['non_increasing']} missed {r['missed']} rate {r['rate_hz']}")
    # The jump between two segments is not data loss.
    lines = header() + lines_of(moving_rows(200)) + header() + lines_of(moving_rows(200, t0=900000))
    code, out = run_main(cr, [write(os.path.join(work, "twoseg.csv"), lines)])
    check(code == 0, f"two clean segments -> {code}\n{out}")

    section("check_recording thresholds")
    # Rate tolerance: data at 50.5 Hz labelled 52 Hz (2.9 % off) passes, 50 Hz (3.8 %) fails.
    def at_rate(hz, n=1000):
        return [(1000 + (i * 1000) // hz,) + tuple(moving_rows(1, start=i)[0][1:]) for i in range(n)]
    p = write(os.path.join(work, "r50.csv"), header() + lines_of(at_rate(50)))
    code, _ = run_main(cr, [p])
    check(code == 1, f"50 Hz labelled 52 -> {code}, want 1")
    code, _ = run_main(cr, [p, "--rate-tol", "0.05"])
    check(code == 0, f"50 Hz with --rate-tol 0.05 -> {code}, want 0")
    rows505 = [(1000 + (i * 2000) // 101,) + tuple(moving_rows(1, start=i)[0][1:]) for i in range(1000)]
    code, _ = run_main(cr, [write(os.path.join(work, "r505.csv"), header() + lines_of(rows505))])
    check(code == 0, f"50.5 Hz labelled 52 -> {code}, want 0")
    # --max-missed
    rows = [list(x) for x in moving_rows(300)]
    for i in range(150, 300):
        rows[i][0] += 5 * 19231 // 1000 + 1   # ~5 periods later -> 5 missed
    p = write(os.path.join(work, "gap5.csv"), header() + lines_of([tuple(x) for x in rows]))
    r = cr.analyse_segment(imu_csv.read(p).segments[0])
    m = r["missed"]
    check(m == 5, f"inserted ~5-period gap -> missed {m}")
    check(run_main(cr, [p, "--max-missed", str(m)])[0] == 0, "--max-missed equal passes")
    check(run_main(cr, [p, "--max-missed", str(m - 1)])[0] == 1, "--max-missed below fails")
    # --rest
    rest = [(t52(i), (i % 5) - 2, (i % 3) - 1, 2049 + (i % 5) - 2, (i % 3) - 1, (i % 5) - 2, 1 - (i % 3)) for i in range(600)]
    p = write(os.path.join(work, "rest.csv"), header() + lines_of(rest))
    check(run_main(cr, [p, "--rest"])[0] == 0, "still board, ~1 g -> --rest passes")
    heavy = [(t, ax, ay, 2300 + (i % 3), gx, gy, gz) for i, (t, ax, ay, az, gx, gy, gz) in enumerate(rest)]
    p = write(os.path.join(work, "heavy.csv"), header() + lines_of(heavy))
    check(run_main(cr, [p, "--rest"])[0] == 1, "1.12 g at rest -> --rest fails")
    check(run_main(cr, [p])[0] == 0, "1.12 g without --rest passes")
    spin = [(t, ax, ay, az, 200 + (i % 2) * 2, gy, gz) for i, (t, ax, ay, az, gx, gy, gz) in enumerate(rest)]   # 14 dps mean
    check(run_main(cr, [write(os.path.join(work, "spin.csv"), header() + lines_of(spin)), "--rest"])[0] == 1,
          "14 dps gyro mean -> --rest fails")
    shaky = [(t, ax, ay, az, (30 if i % 2 else -30), gy, gz) for i, (t, ax, ay, az, gx, gy, gz) in enumerate(rest)]  # 2.1 dps std
    check(run_main(cr, [write(os.path.join(work, "shaky.csv"), header() + lines_of(shaky)), "--rest"])[0] == 1,
          "2.1 dps gyro std -> --rest fails")
    # --allow-saturation
    rows = [list(x) for x in moving_rows(300)]
    rows[10][3] = 32767
    p = write(os.path.join(work, "sat.csv"), header() + lines_of([tuple(x) for x in rows]))
    check(run_main(cr, [p])[0] == 1, "clipped sample fails")
    check(run_main(cr, [p, "--allow-saturation"])[0] == 0, "--allow-saturation passes")

    section("check_recording: unusable header values (spec 13)")
    tools = os.path.dirname(cr.__file__)

    def run_cli(lines):
        p = write(os.path.join(work, "hdrval.csv"), lines)
        proc = subprocess.run([sys.executable, os.path.join(tools, "check_recording.py"), p],
                              capture_output=True, text=True, env=dict(os.environ, PYTHONDONTWRITEBYTECODE="1"))
        crashed = "Traceback" in proc.stderr
        last = proc.stderr.strip().splitlines()[-1] if crashed else ""
        return proc.returncode, proc.stdout, crashed, last

    base = {"odr_hz": "52", "acc_ug_per_lsb": "488", "gyro_mdps_per_lsb": "70"}
    bad_values = {"odr_hz": ["abc", "0", "-52", "52.0", "1e3", "0x34", "5x"],
                  "acc_ug_per_lsb": ["4.88", "0", "-488", "x"],
                  "gyro_mdps_per_lsb": ["70.0", "0", "-70", "seventy"]}
    for key, values in bad_values.items():
        for v in values:
            h = dict(base, **{key: v})
            hdr = [f"# synapsense-imu-csv v1",
                   f"# board=x odr_hz={h['odr_hz']} acc_ug_per_lsb={h['acc_ug_per_lsb']} gyro_mdps_per_lsb={h['gyro_mdps_per_lsb']}",
                   "# columns=t_ms,ax,ay,az,gx,gy,gz"]
            code, out, crashed, last = run_cli(hdr + lines_of(moving_rows(100)))
            check(not crashed, f"{key}={v}: crashed: {last}")
            check(code == 1, f"{key}={v}: exit {code}, want 1")
            check("unusable header value" in out, f"{key}={v}: no 'unusable header value' in the report")
    # Only the bad segment is flagged; a good segment before it still gets analysed.
    lines = header() + lines_of(moving_rows(100)) + \
        ["# synapsense-imu-csv v1", "# board=x odr_hz=zero acc_ug_per_lsb=488 gyro_mdps_per_lsb=70"] + \
        lines_of(moving_rows(100, t0=500000))
    code, out, crashed, last = run_cli(lines)
    check(not crashed and code == 1 and "unusable header value" in out and "segment 2" in out,
          f"second segment with odr_hz=zero: exit {code}, crashed={crashed}")
    # Positive whole numbers are usable.
    for key, v in (("odr_hz", "104"), ("acc_ug_per_lsb", "244"), ("gyro_mdps_per_lsb", "35")):
        h = dict(base, **{key: v})
        rows = moving_rows(300) if key != "odr_hz" else \
            [(1000 + (i * 1000) // 104,) + tuple(moving_rows(1, start=i)[0][1:]) for i in range(600)]
        hdr = ["# synapsense-imu-csv v1",
               f"# board=x odr_hz={h['odr_hz']} acc_ug_per_lsb={h['acc_ug_per_lsb']} gyro_mdps_per_lsb={h['gyro_mdps_per_lsb']}",
               "# columns=t_ms,ax,ay,az,gx,gy,gz"]
        code, out, crashed, last = run_cli(hdr + lines_of(rows))
        check(not crashed and code == 0 and "unusable" not in out, f"{key}={v} (valid): exit {code}, crashed={crashed} {last}")
    # Spec is silent on absurd-but-positive values; a traceback is still not an exit code.
    hdr = ["# synapsense-imu-csv v1", "# board=x odr_hz=3000000 acc_ug_per_lsb=488 gyro_mdps_per_lsb=70"]
    code, out, crashed, last = run_cli(hdr + lines_of(moving_rows(100)))
    check(not crashed, f"odr_hz=3000000 (positive whole number, period rounds to 0 us): crashed: {last}")
    # The last firmware status line printed by the report includes the new polled counter.
    code, out = run_main(cr, [write(os.path.join(work, "polled.csv"), header() + lines_of(moving_rows(100)) +
                                    [status_not_ok_line.replace(" ok=0 ", " ok=1 ")])])
    check("polled=12" in out, "report shows polled= from the status line")


def test_synth(synth, cr, imu_csv, work, project):
    section("synth_imu.simulate")
    rows = synth.simulate("rest", 52, 10, seed=3)
    check(len(rows) == 520, f"10 s at 52 Hz -> {len(rows)} rows")
    check(rows == synth.simulate("rest", 52, 10, seed=3), "same seed -> same data")
    check(rows != synth.simulate("rest", 52, 10, seed=4), "different seed -> different data")
    ok_t = all(1000 + math.floor(i * 1000 / 52) <= r[0] <= 1000 + math.floor(i * 1000 / 52 + 0.9) for i, r in enumerate(rows))
    check(ok_t, "timestamps = ms clock read up to ~1 ms after each sample")
    check(all(rows[i][0] < rows[i + 1][0] for i in range(len(rows) - 1)), "timestamps increase")
    for sc in synth.MODELS:
        for odr in (26, 52, 104):
            rr = synth.simulate(sc, odr, 4, seed=1)
            check(len(rr) == 4 * odr, f"{sc}@{odr}: {len(rr)} rows")
            check(all(-32768 <= v <= 32767 for r in rr for v in r[1:]), f"{sc}@{odr}: int16 range")

    section("synth_imu model (noise and offsets off)")
    saved = (synth.ACC_NOISE_G, synth.GYRO_NOISE_DPS, synth.ACC_OFFSET_G, synth.GYRO_BIAS_DPS)
    synth.ACC_NOISE_G, synth.GYRO_NOISE_DPS, synth.ACC_OFFSET_G, synth.GYRO_BIAS_DPS = 0.0, 0.0, (0, 0, 0), (0, 0, 0)
    try:
        for sc in ("rest", "walking", "brushing", "seizure"):
            rr = synth.simulate(sc, 52, 30 if sc != "seizure" else 90, seed=1)
            theta, lin = synth.MODELS[sc](random.Random(1))
            worst_acc = worst_gyro = 0
            for i, r in enumerate(rr):
                t = i / 52
                th = math.radians(theta(t))
                lx, ly, lz = lin(t)
                d = (theta(t + 1e-6) - theta(t - 1e-6)) / 2e-6     # deg/s, own derivative
                exp = (lx / 0.000488, (math.sin(th) + ly) / 0.000488, (math.cos(th) + lz) / 0.000488, d / 0.070)
                got = (r[1], r[2], r[3], r[4])
                for k, (e, g) in enumerate(zip(exp, got)):
                    e = max(-32768, min(32767, e))
                    if k < 3:
                        worst_acc = max(worst_acc, abs(e - g))
                    else:
                        worst_gyro = max(worst_gyro, abs(e - g))
            check(worst_acc <= 0.5 + 1e-9, f"{sc}: acc = (lx, sin th + ly, cos th + lz) g; worst error {worst_acc:.3f} counts")
            check(worst_gyro <= 1.5, f"{sc}: gyro x = d(theta)/dt; worst error {worst_gyro:.3f} counts")
        # Clipping to 16 bits.
        synth.MODELS["_big"] = lambda rng: ((lambda t: 3000.0 * t), (lambda t: (20.0, -20.0, 0.0)))
        rr = synth.simulate("_big", 52, 1, seed=1)
        check(all(r[1] == 32767 and r[2] == -32768 and r[4] == 32767 for r in rr), "clipped to +32767/-32768")
    finally:
        synth.MODELS.pop("_big", None)
        synth.ACC_NOISE_G, synth.GYRO_NOISE_DPS, synth.ACC_OFFSET_G, synth.GYRO_BIAS_DPS = saved

    section("synth_imu.inject")
    base = synth.simulate("rest", 52, 60, seed=1)
    n = len(base)
    g = synth.inject(base, {"gap"}, 52)
    check(len(g) == n - 26, f"gap removes 0.5 s = 26 rows: {n - len(g)}")
    check(g[: n // 2] == base[: n // 2] and g[n // 2:] == base[n // 2 + 26:], "gap is in the middle")
    s = synth.inject(base, {"saturate"}, 52)
    check(sum(1 for r in s if 32767 in r[1:] or -32768 in r[1:]) == 3 + sum(1 for r in base if 32767 in r[1:] or -32768 in r[1:]),
          "saturate adds exactly 3 clipped rows")
    d = synth.inject(base, {"duplicate"}, 52)
    check(len(d) == n + 1 and sum(1 for i in range(len(d) - 1) if d[i] == d[i + 1]) == 1, "one duplicated line")
    f = synth.inject(base, {"frozen"}, 52)
    run = best = 0
    for i in range(1, len(f)):
        run = run + 1 if f[i][1:] == f[i - 1][1:] else 0
        best = max(best, run)
    check(best + 1 >= 4 * 52 - 1 and best + 1 <= 4 * 52, f"frozen: {best + 1} identical samples, want ~4 s (208)")
    check([r[0] for r in f] == [r[0] for r in base], "frozen keeps timestamps")

    section("check_recording on synthetic data with injected faults")
    def chk_file(path, extra=()):
        rec = imu_csv.read(path)
        return run_main(cr, [path] + list(extra))[0], cr.analyse_segment(rec.segments[0])
    for sc in sorted(synth.MODELS):
        p = os.path.join(work, f"clean_{sc}.csv")
        synth.write(p, sc, synth.simulate(sc, 52, None, 1), 52, 1)
        code, r = chk_file(p)
        check(code == 0, f"{sc}: clean synthetic file -> exit {code}, {r['missed']} missed, {r['saturated']} clipped")
    p = os.path.join(work, "rest_rest.csv")
    synth.write(p, "rest", synth.simulate("rest", 52, None, 1), 52, 1)
    check(run_main(cr, [p, "--rest"])[0] == 0, "synthetic rest passes --rest")
    p = os.path.join(work, "walk_rest.csv")
    synth.write(p, "walking", synth.simulate("walking", 52, None, 1), 52, 1)
    check(run_main(cr, [p, "--rest"])[0] == 1, "synthetic walking fails --rest")
    expect = {"gap": ("missed", 26), "saturate": ("saturated", 3), "duplicate": ("non_increasing", 1), "frozen": ("frozen_runs", 1)}
    for fault, (key, val) in expect.items():
        for sc in ("rest", "seizure"):
            rows = synth.inject(synth.simulate(sc, 52, None, 1), {fault}, 52)
            p = os.path.join(work, f"{sc}_{fault}.csv")
            synth.write(p, sc, rows, 52, 1, {fault})
            code, r = chk_file(p)
            check(r[key] == val, f"{sc} + {fault}: {key} = {r[key]}, want {val}")
            check(code == 1, f"{sc} + {fault}: exit {code}, want 1")
    rows = synth.inject(synth.simulate("rest", 52, None, 1), {"gap", "saturate", "duplicate", "frozen"}, 52)
    p = os.path.join(work, "rest_all.csv")
    synth.write(p, "rest", rows, 52, 1, {"gap", "saturate", "duplicate", "frozen"})
    code, r = chk_file(p)
    check((r["missed"], r["saturated"], r["non_increasing"], r["frozen_runs"]) == (26, 3, 1, 1),
          f"all faults at once: missed {r['missed']} saturated {r['saturated']} non_inc {r['non_increasing']} frozen {r['frozen_runs']}")
    hdr = imu_csv.read(p).segments[0].header
    check(hdr.get("injected") == "duplicate,frozen,gap,saturate", f"injected= header: {hdr.get('injected')}")

    section("synth_imu CLI")
    p = os.path.join(work, "cli_rest.csv")
    code, _ = run_main(synth, ["--scenario", "rest", "-o", p])
    check(code == 0 and os.path.exists(p), f"--scenario rest -o -> {code}")
    rec = imu_csv.read(p)
    check(len(rec.segments) == 1 and len(rec.segments[0].samples) == 60 * 52, "60 s of rest")
    h = rec.segments[0].header
    check(h.get("board") == "synthetic" and h.get("odr_hz") == "52" and h.get("scenario") == "rest" and h.get("seed") == "1",
          f"header fields {h}")
    with open(p) as fh:
        first = [next(fh).rstrip("\n") for _ in range(4)]
    check(first[0] == "# synapsense-imu-csv v1" and first[1] == header("synthetic", 52, "none", 1)[1]
          and first[3] == "# columns=t_ms,ax,ay,az,gx,gy,gz", f"header lines {first}")
    check(run_main(synth, ["--scenario", "rest"])[0] == 2, "--scenario without -o is a usage error")
    check(run_main(synth, ["--scenario", "rest", "-o", p, "--inject", "gap,bogus"])[0] == 2, "unknown fault rejected")
    for bad in ("50", "208", "416", "12"):
        check(run_main(synth, ["--scenario", "rest", "-o", os.path.join(work, "x.csv"), "--odr", bad])[0] == 2,
              f"--odr {bad} rejected (spec: 26, 52 or 104 only)")
    for good in ("26", "52", "104"):
        pg = os.path.join(work, f"odr{good}.csv")
        code, _ = run_main(synth, ["--scenario", "rest", "-o", pg, "--odr", good, "--seconds", "2"])
        check(code == 0 and len(imu_csv.read(pg).segments[0].samples) == 2 * int(good), f"--odr {good} accepted")
    p104 = os.path.join(work, "cli_walk104.csv")
    code, _ = run_main(synth, ["--scenario", "walking", "-o", p104, "--odr", "104", "--seconds", "3"])
    rec = imu_csv.read(p104)
    check(code == 0 and len(rec.segments[0].samples) == 312 and rec.segments[0].odr_hz == 104, "104 Hz, 3 s")
    check(run_main(cr, [p104])[0] == 0, "104 Hz synthetic passes check_recording")
    pz = os.path.join(work, "cli_seiz.csv")
    run_main(synth, ["--scenario", "seizure", "-o", pz])
    with open(pz) as fh:
        head = [next(fh).rstrip("\n") for _ in range(5)]
    check(head[3].startswith("# labels=rest:0-8s,tonic:8-20s,clonic:20-70s,postictal:70-90s") and head[4].startswith("# columns="),
          f"seizure labels line before columns: {head}")
    alld = os.path.join(work, "all")
    code, _ = run_main(synth, ["--all", alld])
    names = sorted(os.listdir(alld)) if os.path.isdir(alld) else []
    check(code == 0 and names == sorted(f"synthetic_{s}_52hz.csv" for s in synth.MODELS), f"--all wrote {names}")

    section("committed data/synthetic files")
    data = os.path.join(project, "data", "synthetic")
    for nm in names:
        committed = os.path.join(data, nm)
        if not os.path.exists(committed):
            check(False, f"{nm} missing from data/synthetic")
            continue
        with open(committed, "rb") as a, open(os.path.join(alld, nm), "rb") as b:
            check(a.read() == b.read(), f"{nm}: committed file is not what synth_imu.py --all regenerates")
        check(run_main(cr, [committed])[0] == 0, f"{nm}: check_recording passes")


def test_recorder_outputs(cr, imu_csv, rec_dir):
    section("check_recording on the C++ recorder's output")
    for nm, args, want, nseg in (("rec_normal.csv", ["--allow-saturation"], 0, 1),
                                 ("rec_reconnect.csv", ["--allow-saturation"], 0, 2),
                                 ("rec_fall_behind.csv", ["--allow-saturation"], 1, 1),
                                 ("rec_fall_behind.csv", ["--allow-saturation", "--allow-skipped", "--max-missed", "200", "--rate-tol", "0.1"], 0, 1)):
        p = os.path.join(rec_dir, nm)
        if not os.path.exists(p):
            check(False, f"{nm} not produced by the recorder test")
            continue
        rec = imu_csv.read(p)
        check(len(rec.segments) == nseg and rec.bad_lines == 0 and rec.other_lines == 0,
              f"{nm}: {len(rec.segments)} segments, bad {rec.bad_lines}, other {rec.other_lines}")
        code, out = run_main(cr, [p] + args)
        check(code == want, f"{nm} {args}: exit {code}, want {want}\n{out[-400:]}")
    p = os.path.join(rec_dir, "rec_fall_behind.csv")
    if os.path.exists(p):
        rec = imu_csv.read(p)
        last = rec.status_lines[-1] if rec.status_lines else {}
        check(str(rec.skipped) == last.get("recorder_skipped"), "sum of '# skipped=' equals recorder_skipped")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--project", required=True)
    ap.add_argument("--harness", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--recorder-out")
    a = ap.parse_args()
    sys.path.insert(0, os.path.join(a.project, "tools"))
    import imu_csv  # noqa: E402
    import check_recording  # noqa: E402
    import synth_imu  # noqa: E402
    os.makedirs(a.work, exist_ok=True)
    h = Harness(a.harness)
    test_imu_csv_basics(imu_csv)
    status_line = test_differential(imu_csv, h)
    test_parse(imu_csv)
    test_check_recording(check_recording, imu_csv, a.work, status_line)
    test_synth(synth_imu, check_recording, imu_csv, a.work, a.project)
    if a.recorder_out:
        test_recorder_outputs(check_recording, imu_csv, a.recorder_out)
    print(f"python tools: {CHECKS} checks, {len(FAILS)} failures")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
