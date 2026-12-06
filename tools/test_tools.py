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


if __name__ == "__main__":
    unittest.main(verbosity=2)
