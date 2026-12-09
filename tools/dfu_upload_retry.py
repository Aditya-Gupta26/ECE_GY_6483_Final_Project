"""Run the XIAO's serial DFU upload, and retry it when the board resets half-way.

    python dfu_upload_retry.py PORT -- <adafruit-nrfutil command ...>

A soft reset doesn't stop the nRF52840 watchdog (PS v1.1, 5.3.6.8), so it can reset the board
during the flash erase; the retry then finds the bootloader waiting. adafruit-nrfutil exits 0
even on failure, so success means seeing "Device programmed.".
"""
import os
import subprocess
import sys
import time

ATTEMPTS = 3


def main() -> int:
    if "--" not in sys.argv or sys.argv.index("--") != 2:
        print("usage: dfu_upload_retry.py PORT -- COMMAND ...")
        return 2
    port = sys.argv[1]
    cmd = sys.argv[3:]
    for attempt in range(1, ATTEMPTS + 1):
        if attempt > 1:
            print(f"Upload attempt {attempt} of {ATTEMPTS}: the board reset during the upload "
                  "(watchdog, see tools/dfu_upload_retry.py); its bootloader is waiting.", flush=True)
            deadline = time.time() + 15
            while not os.path.exists(port) and time.time() < deadline:
                time.sleep(0.25)
            time.sleep(1.0)
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, errors="replace", bufsize=1)
        programmed = False
        for line in proc.stdout:
            sys.stdout.write(line)
            sys.stdout.flush()
            if "Device programmed" in line:
                programmed = True
        proc.wait()
        if programmed:
            return 0
    print(f"UPLOAD FAILED after {ATTEMPTS} attempts. Double-press the XIAO's reset button "
          "(the bootloader starts, with the watchdog stopped), then upload again.", flush=True)
    return 1


if __name__ == "__main__":
    sys.exit(main())
