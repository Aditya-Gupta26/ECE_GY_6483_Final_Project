# PlatformIO extra script: runs the XIAO's DFU upload through tools/dfu_upload_retry.py,
# which retries after watchdog resets and reports real failures.
from os.path import join

Import("env")  # noqa: F821  (provided by PlatformIO/SCons)

if env.subst("$UPLOAD_PROTOCOL") == "nrfutil":  # noqa: F821
    wrapper = join(env.subst("$PROJECT_DIR"), "tools", "dfu_upload_retry.py")  # noqa: F821
    env.Replace(  # noqa: F821
        UPLOADCMD='"$PYTHONEXE" "%s" "$UPLOAD_PORT" -- "$PYTHONEXE" "$UPLOADER" $UPLOADERFLAGS -pkg $SOURCE' % wrapper
    )
