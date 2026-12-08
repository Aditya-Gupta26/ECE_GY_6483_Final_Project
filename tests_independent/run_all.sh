#!/bin/sh
# run_all.sh - independent test suite for the SynapSense IMU firmware (host only, no pio).
#
#   sh tests_independent/run_all.sh
#
# Environment (all optional):
#   CXX            C++ compiler (default c++)
#   LSM6_REF_DIR   directory holding ST's lsm6ds3tr-c_reg.[ch] and lsm6dsl_reg.[ch]; missing
#                  files are downloaded there (read-only fetch from github.com/STMicroelectronics)
#   TI_BUILD_DIR   where binaries and scratch files go (default: a fresh temp directory)
#   SKIP_LONG=1    skip the ~15 s "24.9 days of uptime" acquisition scenario
#
# Steps: imu_core unit/property tests (26/52/104 Hz builds, ASan+UBSan), compile-time ODR
# guard, register map vs ST drivers, lsm6.cpp driver on a simulated register file, console.cpp,
# imu_acquisition.cpp and recorder.cpp on fake Mbed RTOS objects, Python tools incl.
# C-vs-Python differential tests; then (added for the A+B+C integration) the Task B detector
# (unit tests, characterisation tables, data/synthetic replay), Task C Alerts.cpp on fake
# Arduino/ArduinoBLE, main_xiao.cpp in the xiao_integrated configuration (with fakes, and end
# to end with the real detector and Alerts), and the phone dashboard's packet parser (node)
# against every message the firmware produced. Exit status is non-zero if any step fails.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
# The project path may contain spaces: work from the root with relative paths.
cd "$ROOT" || exit 1
T=tests_independent
CXX="${CXX:-c++}"
BUILD="${TI_BUILD_DIR:-$(mktemp -d "${TMPDIR:-/tmp}/synapsense_indep.XXXXXX")}"
mkdir -p "$BUILD"
REF_DIR="${LSM6_REF_DIR:-$BUILD/st_refs}"
export PYTHONDONTWRITEBYTECODE=1
export UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1"

SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer"
STRICT="-std=c++14 -Wall -Wextra -Werror -g -O1"
CORE_SRC=lib/imu_core/src
INC="-I$T/fakes -I$T/common -Iinclude -I$CORE_SRC"

RESULTS=""
FAILED=0
record() {   # record <name> <status>
    if [ "$2" = "0" ]; then RESULTS="$RESULTS
  PASS  $1"; else RESULTS="$RESULTS
  FAIL  $1"; FAILED=1; fi
}
step() { printf '\n== %s\n' "$1"; }

# ---------------------------------------------------------------- 1. imu_core
for odr in 52 26 104; do
    step "imu_core unit/property tests, IMU_ODR_HZ=$odr (ASan+UBSan)"
    if $CXX $STRICT $SAN -DIMU_ODR_HZ=$odr -I$T/common -I$CORE_SRC \
        $T/core/test_core.cpp $CORE_SRC/*.cpp -o "$BUILD/test_core_$odr"; then
        "$BUILD/test_core_$odr"; record "imu_core @ $odr Hz" $?
    else record "imu_core @ $odr Hz (build)" 1; fi
done

step "unsupported IMU_ODR_HZ must not compile (imu_config.h static_assert)"
printf '#include "imu_config.h"\nint main(){return (int)imu::kOdrHz;}\n' > "$BUILD/odr_guard.cpp"
guard=0
for odr in 0 12 50 100 208 416 833; do
    if $CXX -std=c++14 -DIMU_ODR_HZ=$odr -I$CORE_SRC "$BUILD/odr_guard.cpp" -o "$BUILD/odr_guard" 2>/dev/null; then
        echo "  FAIL: IMU_ODR_HZ=$odr compiled"; guard=1
    else echo "  ok: IMU_ODR_HZ=$odr rejected"; fi
done
for odr in 26 52 104; do
    if ! $CXX -std=c++14 -DIMU_ODR_HZ=$odr -I$CORE_SRC "$BUILD/odr_guard.cpp" -o "$BUILD/odr_guard" 2>/dev/null; then
        echo "  FAIL: IMU_ODR_HZ=$odr rejected"; guard=1
    fi
done
record "ODR compile-time guard" $guard

# ---------------------------------------------------------------- 2. register map vs ST
step "lsm6_regs.h / imu_config.h vs ST drivers"
mkdir -p "$REF_DIR"
fetch_ok=0
for f in lsm6ds3tr-c-pid/master/lsm6ds3tr-c_reg.h lsm6ds3tr-c-pid/master/lsm6ds3tr-c_reg.c \
         lsm6dsl-pid/master/lsm6dsl_reg.h lsm6dsl-pid/master/lsm6dsl_reg.c; do
    dst="$REF_DIR/$(basename "$f")"
    if [ ! -s "$dst" ]; then
        curl -sSfL --max-time 60 -o "$dst" "https://raw.githubusercontent.com/STMicroelectronics/$f" || fetch_ok=1
    fi
done
if [ "$fetch_ok" = "0" ]; then
    mkdir -p "$BUILD/regs"
    python3 -I $T/regs/check_regs.py --project "$ROOT" --refs "$REF_DIR" --cxx "$CXX" --work "$BUILD/regs"
    record "register map vs ST drivers" $?
else
    echo "  could not download ST's drivers into $REF_DIR"; record "register map vs ST drivers (no reference files)" 1
fi

# ---------------------------------------------------------------- 3. lsm6.cpp driver
step "src/lsm6.cpp driver on a simulated LSM6 (ASan+UBSan)"
FAKES="$T/fakes/sim.cpp $T/fakes/lsm6_sim.cpp"
if $CXX $STRICT $SAN $INC $T/driver/test_lsm6.cpp src/lsm6.cpp $FAKES -o "$BUILD/test_lsm6"; then
    "$BUILD/test_lsm6"; record "lsm6 driver" $?
else record "lsm6 driver (build)" 1; fi

step "src/console.cpp (console_write / console_printf) (ASan+UBSan)"
if $CXX $STRICT $SAN $INC $T/console/test_console.cpp src/console.cpp $T/fakes/sim.cpp -o "$BUILD/test_console"; then
    "$BUILD/test_console"; record "console" $?
else record "console (build)" 1; fi

step "include/bounded_write.h (XIAO USB console write: never stuck on a stopped link) (ASan+UBSan)"
if $CXX $STRICT $SAN -Iinclude -I$T/common $T/console/test_bounded_write.cpp -o "$BUILD/test_bounded_write"; then
    "$BUILD/test_bounded_write"; record "bounded USB write" $?
else record "bounded USB write (build)" 1; fi

# ---------------------------------------------------------------- 4. acquisition + recorder
step "src/imu_acquisition.cpp scenarios (ASan+UBSan)"
if $CXX $STRICT $SAN $INC $T/acq/test_acquisition.cpp src/lsm6.cpp $FAKES $CORE_SRC/*.cpp \
        -o "$BUILD/test_acq"; then
    for sc in $("$BUILD/test_acq" --list); do
        [ "$sc" = "long_uptime" ] && continue
        "$BUILD/test_acq" "$sc"; record "acquisition: $sc" $?
    done
else record "acquisition (build)" 1; fi
if [ "${SKIP_LONG:-0}" != "1" ]; then
    step "src/imu_acquisition.cpp: 2^31 ms of uptime then a fault (optimised build, ~15 s)"
    if $CXX -std=c++14 -Wall -Wextra -Werror -O2 $INC $T/acq/test_acquisition.cpp src/lsm6.cpp $FAKES \
            $CORE_SRC/*.cpp -o "$BUILD/test_acq_fast"; then
        "$BUILD/test_acq_fast" long_uptime; record "acquisition: long_uptime" $?
    else record "acquisition long_uptime (build)" 1; fi
fi

step "src/recorder.cpp scenarios (ASan+UBSan)"
mkdir -p "$BUILD/recout"
if $CXX $STRICT $SAN -DSYNAPSENSE_RECORDER_FORMAT=0 $INC $T/rec/test_recorder.cpp src/console.cpp $T/fakes/sim.cpp \
        $CORE_SRC/*.cpp -o "$BUILD/test_rec_csv" &&
   $CXX $STRICT $SAN -DSYNAPSENSE_RECORDER_FORMAT=1 $INC $T/rec/test_recorder.cpp src/console.cpp $T/fakes/sim.cpp \
        $CORE_SRC/*.cpp -o "$BUILD/test_rec_tp"; then
    for sc in normal reconnect fall_behind partial_info status_outage uart_header_repeat; do
        "$BUILD/test_rec_csv" "$sc" "$BUILD/recout/rec_$sc.csv"; record "recorder: $sc" $?
    done
    "$BUILD/test_rec_tp" teleplot; record "recorder: teleplot" $?
else record "recorder (build)" 1; fi

# ---------------------------------------------------------------- 5. Python tools
step "tools/*.py (incl. differential tests against the C functions)"
if $CXX $STRICT $SAN -I$CORE_SRC $T/py/diff_harness.cpp $CORE_SRC/*.cpp -o "$BUILD/diff_harness"; then
    python3 $T/py/test_tools_indep.py --project "$ROOT" --harness "$BUILD/diff_harness" \
        --work "$BUILD/pywork" --recorder-out "$BUILD/recout"
    record "python tools" $?
else record "python tools (harness build)" 1; fi

# ---------------------------------------------------------------- 6. Task B detector
DET_SRC="src/motion_detector.cpp $CORE_SRC/sample_checks.cpp $CORE_SRC/imu_sample.cpp $CORE_SRC/features.cpp $CORE_SRC/seizure_model.cpp"
DET_INC="-I$T/common -I$T/detector -Iinclude -I$CORE_SRC"
step "src/motion_detector.cpp: validity, score, state machine, wrap-around (ASan+UBSan)"
if $CXX $STRICT $SAN $DET_INC $T/detector/test_detector.cpp $DET_SRC -o "$BUILD/test_detector"; then
    "$BUILD/test_detector"; record "detector: unit tests" $?
else record "detector unit tests (build)" 1; fi

step "detector characterisation + data/synthetic replay (optimised build; tables also in \$BUILD/detector_characterisation.md)"
if $CXX -std=c++14 -Wall -Wextra -Werror -O2 $DET_INC $T/detector/characterize.cpp $DET_SRC -o "$BUILD/characterize"; then
    "$BUILD/characterize" data/synthetic/*.csv > "$BUILD/detector_characterisation.md"; rc=$?
    cat "$BUILD/detector_characterisation.md"
    record "detector: synthetic replay + documented must/must-not alert cases" $rc
else record "detector characterisation (build)" 1; fi

# ---------------------------------------------------------------- 7. Task C alerts
ARD_INC="-I$T/fakes/arduino -I$T/common -Iinclude"
step "src/Alerts.cpp on fake Arduino / ArduinoBLE / console (ASan+UBSan)"
if $CXX $STRICT $SAN -DSYNAPSENSE_BLE=1 $ARD_INC $T/alerts/test_alerts.cpp src/Alerts.cpp \
        $T/fakes/arduino/arduino_fake.cpp -o "$BUILD/test_alerts"; then
    for sc in $("$BUILD/test_alerts" --list); do
        if [ "$sc" = "sequence" ]; then "$BUILD/test_alerts" "$sc" "$BUILD/fw_messages.jsonl"
        else "$BUILD/test_alerts" "$sc"; fi
        record "alerts: $sc" $?
    done
else record "alerts (build)" 1; fi

# ---------------------------------------------------------------- 8. integration glue
# The glue tests run main_xiao.cpp with the Level 1 detector type: test_glue.cpp replaces
# Detector::update with a scripted fake, and the end-to-end scenarios were written for Level 1.
# The glue code itself is the same for both levels; Level 2 has its own tests (host_tests).
GLUE_DEFS="-DIMU_ODR_HZ=52 -DSYNAPSENSE_RECORDER=0 -DSYNAPSENSE_WATCHDOG=1 -DSYNAPSENSE_DETECTION=1 -DSYNAPSENSE_BLE=1 -DSYNAPSENSE_DETECTOR_LEVEL=1 -DSYNAPSENSE_CALIBRATION=0"
GLUE_INC="-I$T/fakes/arduino -I$T/fakes -I$T/common -I$T/detector -Iinclude -I$CORE_SRC"
step "src/main_xiao.cpp (xiao_integrated flags) with fake IMU / detector / Alerts (ASan+UBSan)"
if $CXX $STRICT $SAN $GLUE_DEFS $GLUE_INC $T/glue/test_glue.cpp src/main_xiao.cpp $CORE_SRC/imu_format.cpp \
        $CORE_SRC/live_values.cpp $CORE_SRC/battery.cpp $T/fakes/arduino/arduino_fake.cpp -o "$BUILD/test_glue"; then
    for sc in $("$BUILD/test_glue" --list); do
        "$BUILD/test_glue" "$sc"; record "glue: $sc" $?
    done
else record "glue (build)" 1; fi

step "src/main_xiao.cpp with the two-stage alert and the calibration on, fakes as above"
if $CXX $STRICT $SAN $GLUE_DEFS -DSYNAPSENSE_TWO_STAGE=1 -USYNAPSENSE_CALIBRATION -DSYNAPSENSE_CALIBRATION=1 $GLUE_INC \
        $T/glue/test_glue.cpp src/main_xiao.cpp src/two_stage.cpp $CORE_SRC/imu_format.cpp $CORE_SRC/live_values.cpp $CORE_SRC/battery.cpp \
        $CORE_SRC/rest_calibration.cpp $CORE_SRC/features.cpp $T/fakes/arduino/arduino_fake.cpp \
        -o "$BUILD/test_glue_two_stage"; then
    for sc in $("$BUILD/test_glue_two_stage" --list); do
        "$BUILD/test_glue_two_stage" "$sc"; record "glue two-stage: $sc" $?
    done
else record "glue two-stage (build)" 1; fi

step "src/main_xiao.cpp + real detector + real Alerts, generated IMU stream (ASan+UBSan)"
rm -f "$BUILD"/glue_json_*.txt
if $CXX $STRICT $SAN $GLUE_DEFS $GLUE_INC $T/glue/test_glue_e2e.cpp src/main_xiao.cpp src/Alerts.cpp $DET_SRC $CORE_SRC/imu_format.cpp \
        $CORE_SRC/live_values.cpp $CORE_SRC/battery.cpp $T/fakes/arduino/arduino_fake.cpp -o "$BUILD/test_glue_e2e"; then
    for sc in $("$BUILD/test_glue_e2e" --list); do
        "$BUILD/test_glue_e2e" "$sc" "$BUILD/glue_json_$sc.txt"; record "glue end-to-end: $sc" $?
    done
    python3 -I $T/glue/check_json.py "$BUILD"/glue_json_*.txt; record "glue: JSON status lines parse (python json)" $?
else record "glue end-to-end (build)" 1; fi

# ---------------------------------------------------------------- 9. phone dashboard protocol
step "web/index.html parsePacket vs every firmware message (node)"
if command -v node >/dev/null 2>&1; then
    if [ -s "$BUILD/fw_messages.jsonl" ]; then
        node $T/protocol/test_protocol.js "$ROOT" "$BUILD/fw_messages.jsonl"; record "protocol parity (dashboard)" $?
    else
        echo "  no firmware message dump (alerts: sequence failed to build or run)"; record "protocol parity (no message dump)" 1
    fi
else
    echo "  node not found"; record "protocol parity (node not found)" 1
fi

printf '\n== summary (build dir: %s)%s\n' "$BUILD" "$RESULTS"
if [ "$FAILED" = "0" ]; then echo "ALL INDEPENDENT TESTS PASSED"; else echo "SOME INDEPENDENT TESTS FAILED"; fi
exit "$FAILED"
