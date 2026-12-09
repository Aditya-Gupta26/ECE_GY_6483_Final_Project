"""Read and write SynapSense IMU recordings (the CSV format written by src/recorder.cpp).

Data rows are raw counts t_ms,ax,ay,az,gx,gy,gz; '#' lines carry the header (with the scale
factors), status and skip counts. Each header starts a new segment.
"""

import re

COLUMNS = ["t_ms", "ax", "ay", "az", "gx", "gy", "gz"]
INT16_MIN, INT16_MAX = -32768, 32767

_KV = re.compile(r"([A-Za-z0-9_]+)=(\S+)")


def period_us(odr_hz):
    """Sample period in whole microseconds, rounded like the firmware."""
    return (1000000 + odr_hz // 2) // odr_hz


MAX_ODR_HZ = 10000   # above the IMU's 6.66 kHz; keeps the period >= 100 us


def missed_between(prev_t_ms, t_ms, per_us):
    """Same formula as the firmware's imu_missed_between()."""
    if per_us <= 0:
        return 0
    dt_ms = (t_ms - prev_t_ms) & 0xFFFFFFFF
    periods = (dt_ms * 1000 + per_us // 2) // per_us
    return periods - 1 if periods > 1 else 0


class HeaderError(ValueError):
    """An unusable header value (e.g. odr_hz=abc or odr_hz=0)."""


def _positive_int(header, key, default, maximum=None):
    raw = header.get(key, default)
    try:
        value = int(raw)
    except ValueError:
        raise HeaderError(f"{key}={raw} is not a whole number") from None
    if value <= 0:
        raise HeaderError(f"{key}={raw} must be greater than 0")
    if maximum is not None and value > maximum:
        raise HeaderError(f"{key}={raw} is larger than {maximum}")
    return value


class Segment:
    """Samples recorded under one header."""

    def __init__(self, header):
        self.header = header          # dict of key -> str
        self.samples = []             # list of 7-tuples of ints

    # These raise HeaderError on an unusable header value.
    @property
    def odr_hz(self):
        return _positive_int(self.header, "odr_hz", "52", MAX_ODR_HZ)

    @property
    def acc_g_per_lsb(self):
        return _positive_int(self.header, "acc_ug_per_lsb", "488") / 1e6

    @property
    def gyro_dps_per_lsb(self):
        return _positive_int(self.header, "gyro_mdps_per_lsb", "70") / 1e3

    def header_problem(self):
        """None if the header values are usable, else a description of the problem."""
        try:
            self.odr_hz, self.acc_g_per_lsb, self.gyro_dps_per_lsb  # noqa: B018
        except HeaderError as e:
            return str(e)
        return None


class Recording:
    def __init__(self):
        self.segments = []
        self.status_lines = []        # dicts from "# status ..." lines
        self.skipped = 0              # sum of "# skipped=N"
        self.other_lines = 0          # neither data nor '#', e.g. monitor banners
        self.bad_lines = 0            # lines that look like data but don't parse


def parse(lines):
    """Parse an iterable of text lines into a Recording."""
    rec = Recording()
    pending = {}                      # header fields collected since the last data line
    current = None
    for raw in lines:
        line = raw.strip()
        if not line:
            continue
        if line.startswith("#"):
            body = line[1:].strip()
            if body.startswith("synapsense-imu-csv"):
                pending = {"format": body}
                current = None        # the next data line starts a new segment
            elif body.startswith("status"):
                rec.status_lines.append(dict(_KV.findall(body)))
            elif body.startswith("skipped="):
                try:
                    rec.skipped += int(body.split("=", 1)[1])
                except ValueError:
                    rec.bad_lines += 1
            else:
                pending.update(_KV.findall(body))
            continue
        parts = line.split(",")
        if len(parts) != 7 or not all(re.fullmatch(r"-?\d+", p.strip()) for p in parts):
            # A damaged data line, or other text such as the `pio device monitor` banner.
            if re.match(r"-?\d+,", line):
                rec.bad_lines += 1
            else:
                rec.other_lines += 1
            continue
        values = tuple(int(p) for p in parts)
        if current is None:
            current = Segment(dict(pending))
            rec.segments.append(current)
        current.samples.append(values)
    return rec


def read(path):
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        return parse(f)


def header_lines(board, odr_hz, reset_cause="none", imu_ok=1, extra=None):
    """The header lines exactly as the firmware writes them, plus optional extras."""
    out = [
        "# synapsense-imu-csv v1",
        f"# board={board} odr_hz={odr_hz} acc_ug_per_lsb=488 gyro_mdps_per_lsb=70"
        f" reset_cause={reset_cause} imu_ok={imu_ok}",
    ]
    if extra:
        out.append("# " + extra)
    out.append("# columns=" + ",".join(COLUMNS))
    return out
