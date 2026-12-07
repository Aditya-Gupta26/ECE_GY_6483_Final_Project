#!/usr/bin/env python3
"""Tests for the recording tools and the upload wrapper.   Run:  python3 tools/test_tools.py

Pure Python 3 standard library (unittest).
"""

import contextlib
import io
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_recording  # noqa: E402
import imu_csv  # noqa: E402
import synth_imu  # noqa: E402
import synth_eval  # noqa: E402
import random  # noqa: E402
import math  # noqa: E402


def run_check(path, *extra):
    """Run the checker quietly; return (exit code, printed report)."""
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        code = check_recording.main([path, *extra])
    return code, out.getvalue()


class FormulaParity(unittest.TestCase):
    """Same numbers as host_tests/test_main.cpp, so Python and C agree."""

    def test_period(self):
        self.assertEqual(imu_csv.period_us(52), 19231)
        self.assertEqual(imu_csv.period_us(104), 9615)

    def test_missed(self):
        P = 19231
        cases = [(1000, 1019, 0), (1000, 1020, 0), (1000, 1028, 0), (1000, 1029, 1),
                 (1000, 1038, 1), (1000, 1039, 1), (1000, 1192, 9), (1000, 1009, 0),
                 (1000, 1000, 0), (0xFFFFFFF0, 0x00000003, 0), (0xFFFFFFF0, 0x00000016, 1),
                 (0, 0xFFFFFFFF, 223335618)]
        for prev, t, expected in cases:
            self.assertEqual(imu_csv.missed_between(prev, t, P), expected, (prev, t))
        self.assertEqual(imu_csv.missed_between(0, 10, 9615), 0)
        self.assertEqual(imu_csv.missed_between(0, 19, 9615), 1)

    def test_header_matches_firmware(self):
        # Identical to the string the C formatter is tested against.
        expected = ("# synapsense-imu-csv v1\n"
                    "# board=xiao-nrf52840-sense odr_hz=52 acc_ug_per_lsb=488 gyro_mdps_per_lsb=70"
                    " reset_cause=power-on imu_ok=1\n"
                    "# columns=t_ms,ax,ay,az,gx,gy,gz")
        got = "\n".join(imu_csv.header_lines("xiao-nrf52840-sense", 52, "power-on", 1))
        self.assertEqual(got, expected)


class Synthetic(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.dir.cleanup()

    def make(self, scenario, faults=(), odr=52):
        path = os.path.join(self.dir.name, f"{scenario}_{'_'.join(sorted(faults)) or 'clean'}.csv")
        rows = synth_imu.inject(synth_imu.simulate(scenario, odr, seed=7), set(faults), odr)
        synth_imu.write(path, scenario, rows, odr, 7, set(faults))
        return path, rows

    def test_clean_scenarios_pass(self):
        for sc in sorted(synth_imu.MODELS):
            path, rows = self.make(sc)
            rec = imu_csv.read(path)
            self.assertEqual(len(rec.segments), 1)
            self.assertEqual(len(rec.segments[0].samples), len(rows))
            self.assertEqual(rec.segments[0].odr_hz, 52)
            extra = ["--rest"] if sc == "rest" else []
            code, report = run_check(path, *extra)
            self.assertEqual(code, 0, f"{sc}:\n{report}")

    def test_104hz(self):
        path, _ = self.make("rest", odr=104)
        code, report = run_check(path, "--rest")
        self.assertEqual(code, 0, report)
        self.assertIn("odr_hz=104", report)

    def test_rest_check_rejects_motion(self):
        path, _ = self.make("walking")
        code, report = run_check(path, "--rest")
        self.assertEqual(code, 1)
        self.assertIn("gyro not quiet at rest", report)

    def test_ranges_stay_inside_sensor_limits(self):
        # The illustrative seizure must not clip at +/-16 g / +/-2000 dps.
        _, rows = self.make("seizure")
        self.assertFalse(any(v in (imu_csv.INT16_MIN, imu_csv.INT16_MAX) for r in rows for v in r[1:]))
        peak_gyro = max(abs(r[4]) for r in rows) * synth_imu.GYRO_DPS_PER_LSB
        self.assertGreater(peak_gyro, 500)          # vigorous, as intended
        self.assertLess(peak_gyro, 2000)

    def test_seizure_has_labels(self):
        path, _ = self.make("seizure")
        rec = imu_csv.read(path)
        self.assertIn("labels", rec.segments[0].header)
        self.assertIn("clonic:20-70s", rec.segments[0].header["labels"])

    def test_each_fault_is_caught(self):
        expectations = {
            "gap": "missed sample(s)",
            "saturate": "clipped sample(s)",
            "duplicate": "non-increasing timestamp(s)",
            "frozen": "frozen data",
        }
        for fault, message in expectations.items():
            path, _ = self.make("rest", faults=(fault,))
            code, report = run_check(path, "--rest")
            self.assertEqual(code, 1, f"{fault} not caught:\n{report}")
            self.assertIn(message, report, fault)

    def test_gap_counted_exactly(self):
        path, _ = self.make("rest", faults=("gap",))
        r = check_recording.analyse_segment(imu_csv.read(path).segments[0])
        self.assertEqual(r["missed"], 26)            # 52 // 2 samples removed
        self.assertEqual(r["saturated"], 0)

    def test_saturation_and_duplicate_counted_exactly(self):
        path, _ = self.make("rest", faults=("saturate", "duplicate"))
        r = check_recording.analyse_segment(imu_csv.read(path).segments[0])
        self.assertEqual(r["saturated"], 3)
        self.assertEqual(r["non_increasing"], 1)


class Parsing(unittest.TestCase):
    HEADER = imu_csv.header_lines("xiao-nrf52840-sense", 52, "power-on", 1)

    def parse_text(self, text):
        return imu_csv.parse(io.StringIO(text))

    def test_monitor_banners_and_status_lines(self):
        text = "\n".join([
            "--- Terminal on /dev/cu.usbmodem1101 | 115200 8-N-1",
            "--- Quit: Ctrl+C | Menu: Ctrl+T | Help: Ctrl+T followed by Ctrl+H",
            *self.HEADER,
            "1000,0,0,2049,0,0,0",
            "1019,1,0,2049,0,0,0",
            "# status t_ms=1019 ok=1 addr=0x6a who=0x6a total=2 missed=0 saturated=0 i2c_errors=0"
            " stalls=0 recoveries=0 frozen=0 spurious=0 gyro_late=0 int1_pulses=2 rate_mhz=52000"
            " recorder_skipped=0",
            "1038,2,0,2049,0,0,0",
        ])
        rec = self.parse_text(text)
        self.assertEqual(rec.other_lines, 2)
        self.assertEqual(rec.bad_lines, 0)
        self.assertEqual(len(rec.segments), 1)
        self.assertEqual(len(rec.segments[0].samples), 3)
        self.assertEqual(rec.status_lines[-1]["rate_mhz"], "52000")
        self.assertEqual(rec.status_lines[-1]["addr"], "0x6a")

    def test_truncated_line_is_flagged(self):
        rec = self.parse_text("\n".join([*self.HEADER, "1000,0,0,2049,0,0,0", "1019,1,0"]))
        self.assertEqual(rec.bad_lines, 1)

    def test_reconnect_starts_new_segment(self):
        # After a reconnect the firmware writes a new header and jumps to the newest
        # sample; that time jump must not count as missed samples.
        text = "\n".join([*self.HEADER, "1000,0,0,2049,0,0,0", "1019,0,1,2049,0,0,0",
                          *self.HEADER, "90000,0,2,2049,0,0,0", "90019,0,3,2049,0,0,0"])
        rec = self.parse_text(text)
        self.assertEqual(len(rec.segments), 2)
        for seg in rec.segments:
            self.assertEqual(check_recording.analyse_segment(seg)["missed"], 0)

    def test_skipped_lines_summed(self):
        rec = self.parse_text("\n".join([*self.HEADER, "1000,0,0,2049,0,0,0",
                                          "# skipped=5", "# skipped=7", "2000,0,0,2049,0,0,0"]))
        self.assertEqual(rec.skipped, 12)

    def test_bad_header_values_are_reported_not_crashing(self):
        # Found by the independent tests: these used to raise a traceback.
        good = imu_csv.header_lines("xiao-nrf52840-sense", 52, "power-on", 1)
        cases = [("odr_hz=52", "odr_hz=abc"), ("odr_hz=52", "odr_hz=0"),
                 ("odr_hz=52", "odr_hz=3000000"),   # period would round to 0
                 ("acc_ug_per_lsb=488", "acc_ug_per_lsb=4.88")]
        for old, new in cases:
            lines = [ln.replace(old, new) for ln in good] + ["1000,0,0,2049,0,0,0", "1019,1,0,2049,0,0,0"]
            with tempfile.NamedTemporaryFile("w", suffix=".csv", delete=False) as f:
                f.write("\n".join(lines) + "\n")
                name = f.name
            try:
                code, report = run_check(name)
                self.assertEqual(code, 1, new)
                self.assertIn("unusable header value", report, new)
            finally:
                os.unlink(name)

    def test_empty_file(self):
        with tempfile.NamedTemporaryFile("w", suffix=".csv", delete=False) as f:
            f.write("--- Terminal on x\n")
            name = f.name
        try:
            code, _ = run_check(name)
            self.assertEqual(code, 2)
        finally:
            os.unlink(name)



class UploadRetry(unittest.TestCase):
    """tools/dfu_upload_retry.py: retries an upload until "Device programmed." appears."""

    def run_wrapper(self, fail_times):
        # A stand-in for adafruit-nrfutil that fails `fail_times` times, then succeeds.
        with tempfile.TemporaryDirectory() as d:
            counter = os.path.join(d, "n")
            fake = os.path.join(d, "fake_nrfutil.py")
            with open(fake, "w") as f:
                f.write(
                    "import os, sys\n"
                    f"p = {counter!r}\n"
                    "n = int(open(p).read()) if os.path.exists(p) else 0\n"
                    "open(p, 'w').write(str(n + 1))\n"
                    f"if n < {fail_times}:\n"
                    "    print('Failed to upgrade target. Error is: write failed: [Errno 6] Device not configured')\n"
                    "else:\n"
                    "    print('Activating new firmware')\n"
                    "    print('Device programmed.')\n"
                    "sys.exit(0)\n")   # like adafruit-nrfutil: status 0 even on failure
            r = subprocess.run([sys.executable, os.path.join(HERE, "dfu_upload_retry.py"), d, "--",
                                sys.executable, fake], capture_output=True, text=True, timeout=60)
            calls = int(open(counter).read())
        return r.returncode, r.stdout, calls

    def test_first_attempt_works(self):
        code, out, calls = self.run_wrapper(0)
        self.assertEqual((code, calls), (0, 1))

    def test_retries_after_a_cut_off_attempt(self):
        code, out, calls = self.run_wrapper(1)
        self.assertEqual((code, calls), (0, 2))
        self.assertIn("Upload attempt 2 of 3", out)

    def test_reports_failure_after_three_attempts(self):
        code, out, calls = self.run_wrapper(5)
        self.assertEqual((code, calls), (1, 3))
        self.assertIn("UPLOAD FAILED", out)


class SyntheticEval(unittest.TestCase):
    """tools/synth_eval.py: the synthetic evaluation set follows the ranges it claims."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = cls.tmp.name
        with contextlib.redirect_stdout(io.StringIO()):
            synth_eval.main([cls.dir, "--quick"])

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def rows(self, name):
        out = []
        with open(os.path.join(self.dir, name), encoding="utf-8") as f:
            for line in f:
                if line[:1].isdigit():
                    out.append([int(v) for v in line.split(",")])
        return out

    def labels(self, name):
        out = []
        with open(os.path.join(self.dir, name), encoding="utf-8") as f:
            for line in f:
                if line[:1].isdigit():
                    a, b, lab = line.strip().split(",")[:3]
                    out.append((int(a), int(b), lab))
        return out

    def test_deterministic(self):
        with tempfile.TemporaryDirectory() as d2:
            with contextlib.redirect_stdout(io.StringIO()):
                synth_eval.main([d2, "--quick"])
            for name in ("seizure_002.csv", "brushing_vigorous_01.csv", "seizure_002.labels.csv"):
                with open(os.path.join(self.dir, name), "rb") as a, open(os.path.join(d2, name), "rb") as b:
                    self.assertEqual(a.read(), b.read(), name)

    def test_every_file_passes_the_checker(self):
        names = [n for n in os.listdir(self.dir) if n.endswith(".csv") and "labels" not in n and n != "manifest.csv"]
        self.assertEqual(len(names), 4 + len(synth_eval.NEGATIVES))
        for n in names:
            code, report = run_check(os.path.join(self.dir, n))
            self.assertEqual(code, 0, n + "\n" + report)

    def test_seizure_labels_inside_the_recording(self):
        for k in range(1, 5):
            rows = self.rows(f"seizure_{k:03d}.csv")
            labs = self.labels(f"seizure_{k:03d}.labels.csv")
            seiz = [l for l in labs if l[2] == "seizure"]
            onset = [l for l in labs if l[2] == "clonic_start"]
            self.assertEqual(len(seiz), 1)
            self.assertEqual(len(onset), 1)
            self.assertTrue(rows[0][0] < seiz[0][0] <= onset[0][0] < seiz[0][1] < rows[-1][0])

    def test_clonic_jerks_slow_down(self):
        for seed in range(1, 40):
            segs, info, clonic = synth_eval.seizure_timeline(random.Random(seed))
            iv = [b - a for a, b in zip(clonic.onsets, clonic.onsets[1:])]
            self.assertTrue(all(y >= x for x, y in zip(iv, iv[1:])), seed)       # never speeds up
            self.assertAlmostEqual(1.0 / iv[0], info["f_start"], delta=0.15 * info["f_start"])
            self.assertLess(1.0 / iv[-1], 1.15 * info["f_end"] + 0.05)

    def test_seizure_parameters_follow_the_published_ranges(self):
        infos = [synth_eval.seizure_timeline(random.Random(s))[1] for s in range(1, 201)]
        no_tonic = sum(not i["tonic"] for i in infos) / len(infos)
        truncated = sum(i["truncated"] for i in infos) / len(infos)
        still = sum(i["still_after"] for i in infos) / len(infos)
        self.assertTrue(0.15 <= no_tonic <= 0.35, no_tonic)       # about a quarter
        self.assertTrue(0.23 <= truncated <= 0.43, truncated)      # about a third
        self.assertTrue(0.82 <= still <= 0.97, still)              # about nine in ten
        for i in infos:
            self.assertTrue(15 <= i["clonic_s"] <= 90)
            self.assertTrue(0.3 <= i["rms_g"] <= 3.0)
            self.assertTrue(3.5 <= i["f_start"] <= 6.0 and 0.7 <= i["f_end"] <= 2.0)
            if i["tonic"]:
                self.assertTrue(4 <= i["tonic_s"] <= 60)

    def test_clonic_amplitude_matches_its_label(self):
        # the generator scales the jerks so the first 4 s of jerking have the stated RMS
        for k in range(1, 5):
            rows = self.rows(f"seizure_{k:03d}.csv")
            onset = [l for l in self.labels(f"seizure_{k:03d}.labels.csv") if l[2] == "clonic_start"][0][0]
            win = [r for r in rows if onset <= r[0] < onset + 4000]
            acc = [[r[1 + j] * 0.000488 for j in range(3)] for r in win]
            mean = [sum(a[j] for a in acc) / len(acc) for j in range(3)]
            rms = math.sqrt(sum(sum((a[j] - mean[j]) ** 2 for j in range(3)) for a in acc) / len(acc))
            with open(os.path.join(self.dir, "manifest.csv"), encoding="utf-8") as f:
                line = [l for l in f if l.startswith(f"seizure_{k:03d}.csv")][0]
            stated = float(line.split("'rms_g': ")[1].split(",")[0])
            self.assertAlmostEqual(rms, stated, delta=0.25 * stated + 0.05, msg=f"seizure_{k:03d}")

    def test_brushing_looks_like_brushing(self):
        rows = self.rows("brushing_vigorous_01.csv")
        lab = [l for l in self.labels("brushing_vigorous_01.labels.csv") if l[2].startswith("brushing")][0]
        win = [r for r in rows if lab[0] <= r[0] < lab[1]]
        ax = sum(r[1] for r in win) / len(win) * 0.000488
        self.assertLess(ax, -0.5)          # forearm raised: gravity mostly along -x
        # stroke rate from zero crossings of the dominant linear motion
        with open(os.path.join(self.dir, "manifest.csv"), encoding="utf-8") as f:
            line = [l for l in f if l.startswith("brushing_vigorous_01.csv")][0]
        f_stated = float(line.split("'f': ")[1].split(",")[0])
        self.assertTrue(3.4 <= f_stated <= 5.9)


if __name__ == "__main__":
    unittest.main(verbosity=2)
