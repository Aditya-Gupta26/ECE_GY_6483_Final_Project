"""Run the XIAO's serial DFU upload, and retry it when the board resets half-way.

    python dfu_upload_retry.py PORT -- <adafruit-nrfutil command ...>

Why (measured on the XIAO, 2026-12-05; docs/INTEGRATION.md): with the hardware watchdog
on, the firmware's watchdog keeps running into the bootloader, because the upload
trigger is a soft reset and a soft reset does not stop the nRF52840 watchdog (Product
Specification v1.1, 5.3.6.8). The bootloader feeds it while it handles USB, but not while
it erases the flash for the new firmware (~7 s), so the first attempt is cut off by a
watchdog reset ("write failed: Device not configured"). That reset stops the watchdog and
leaves the board waiting in the bootloader (its old firmware is already erased), so the
next attempt succeeds. adafruit-nrfutil also exits with status 0 when it fails, so this
wrapper looks for "Device programmed." instead and fails loudly if it never appears.
Used by tools/pio_upload_retry.py (extra_scripts in platformio.ini).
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
