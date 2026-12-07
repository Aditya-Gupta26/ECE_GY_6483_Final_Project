#!/usr/bin/env python3
"""Validate the JSON status lines main_xiao.cpp printed in the end-to-end glue runs.

    python3 -I check_json.py <file>...

Format from docs/PART_B.md: {"newEvent":true,"state":"Alert","score":92,"valid":true,"t":24082},
one object per line; state is one of the four detector states; score an integer 0-100;
newEvent only together with state Alert; "t" (added 2026-12-07) is the IMU time in ms the
detector ran at, a non-negative integer, last. Lines without "t" (older firmware) are valid.
"""
import json
import sys

STATES = {"Monitoring", "Candidate", "Alert", "Cooldown"}
KEYS = ["newEvent", "state", "score", "valid"]
KEYS_T = KEYS + ["t"]


def main(paths):
    checks = fails = 0

    def check(cond, msg):
        nonlocal checks, fails
        checks += 1
        if not cond:
            fails += 1
            if fails <= 20:
                print("FAIL " + msg)

    for path in paths:
        with open(path, encoding="utf-8") as f:
            text = f.read()
        check(text.endswith("\n"), path + ": ends with a newline")
        lines = text.splitlines()
        check(len(lines) > 0, path + ": has lines")
        for i, line in enumerate(lines, 1):
            where = "%s:%d %r" % (path, i, line)
            try:
                obj = json.loads(line)
            except ValueError as e:
                check(False, where + " not JSON: " + str(e))
                continue
            check(isinstance(obj, dict) and list(obj.keys()) in (KEYS, KEYS_T), where + " keys/order")
            if isinstance(obj, dict) and "t" in obj:
                check(type(obj["t"]) is int and 0 <= obj["t"] <= 4294967295, where + " t is a uint32 ms time")
            check(type(obj.get("newEvent")) is bool, where + " newEvent bool")
            check(type(obj.get("valid")) is bool, where + " valid bool")
            check(obj.get("state") in STATES, where + " state name")
            check(type(obj.get("score")) is int and 0 <= obj["score"] <= 100, where + " score 0..100")
            if obj.get("newEvent"):
                check(obj.get("state") == "Alert", where + " newEvent only with Alert")
            check(line == json.dumps(obj, separators=(",", ":")), where + " compact form as in PART_B.md")
    print("json lines: %d checks, %d failures" % (checks, fails))
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
