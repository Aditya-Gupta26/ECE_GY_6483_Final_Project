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
# C-vs-Python differential tests. Exit status is non-zero if any step fails.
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

printf '\n== summary (build dir: %s)%s\n' "$BUILD" "$RESULTS"
if [ "$FAILED" = "0" ]; then echo "ALL INDEPENDENT TESTS PASSED"; else echo "SOME INDEPENDENT TESTS FAILED"; fi
exit "$FAILED"
