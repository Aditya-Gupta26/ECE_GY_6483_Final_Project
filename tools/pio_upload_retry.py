# PlatformIO extra script (platformio.ini: extra_scripts = post:tools/pio_upload_retry.py).
# Wraps the XIAO's serial DFU upload in tools/dfu_upload_retry.py, which retries when the
# running watchdog resets the board half-way through and reports a real failure instead
# of PlatformIO's "SUCCESS" (adafruit-nrfutil exits with 0 even when it fails).
from os.path import join

Import("env")  # noqa: F821  (provided by PlatformIO/SCons)

if env.subst("$UPLOAD_PROTOCOL") == "nrfutil":  # noqa: F821
    wrapper = join(env.subst("$PROJECT_DIR"), "tools", "dfu_upload_retry.py")  # noqa: F821
    env.Replace(  # noqa: F821
        UPLOADCMD='"$PYTHONEXE" "%s" "$UPLOAD_PORT" -- "$PYTHONEXE" "$UPLOADER" $UPLOADERFLAGS -pkg $SOURCE' % wrapper
    )
