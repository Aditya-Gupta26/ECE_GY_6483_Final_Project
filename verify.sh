#!/bin/sh
# Run every check that doesn't need a board: unit and tool tests, the detector replay, the
# independent suite (if present), the evaluation against its baselines, the Level 2 safety-net
# parity check, and a build of every environment with no warnings in our own files.
#
#   sh verify.sh            # everything
#   sh verify.sh quick      # skip the slow disco build
set -u
cd "$(dirname "$0")"
PIO="$(command -v pio || echo "$HOME/.platformio/penv/bin/pio")"
LOGDIR="${TMPDIR:-/tmp}/synapsense_verify"
mkdir -p "$LOGDIR"
fail=0

step() { printf '\n== %s\n' "$1"; }

step "C++ unit tests (host_tests)"
if sh host_tests/run_tests.sh > "$LOGDIR/host_tests.log" 2>&1; then
    tail -1 "$LOGDIR/host_tests.log"
else
    cat "$LOGDIR/host_tests.log"; fail=1
fi

step "Python tool tests (tools/test_tools.py)"
if python3 tools/test_tools.py > "$LOGDIR/tools.log" 2>&1; then
    tail -1 "$LOGDIR/tools.log"
else
    cat "$LOGDIR/tools.log"; fail=1
fi

step "Detector replay test (host_tests/test_motion_detector.cpp on data/synthetic)"
if c++ -std=c++14 -Wall -Wextra -Werror -Iinclude -Ilib/imu_core/src \
        host_tests/test_motion_detector.cpp src/motion_detector.cpp \
        lib/imu_core/src/sample_checks.cpp lib/imu_core/src/imu_sample.cpp \
        lib/imu_core/src/features.cpp lib/imu_core/src/seizure_model.cpp \
        -o "$LOGDIR/motion-test" > "$LOGDIR/motion_test.log" 2>&1 &&
   "$LOGDIR/motion-test" data/synthetic/*.csv >> "$LOGDIR/motion_test.log" 2>&1; then
    sed 's|^data/synthetic/||' "$LOGDIR/motion_test.log"
else
    cat "$LOGDIR/motion_test.log"; fail=1
fi

if [ -f tests_independent/run_all.sh ]; then
    step "Independent test suite (tests_independent; fetches ST's register files)"
    if sh tests_independent/run_all.sh > "$LOGDIR/independent.log" 2>&1; then
        tail -3 "$LOGDIR/independent.log"
    else
        tail -40 "$LOGDIR/independent.log"; fail=1
    fi
fi

for level in 1 2; do
    step "Evaluation, Level $level detector (tools/run_eval.py: synthetic set + labelled recordings vs its baseline)"
    if python3 tools/run_eval.py --level $level > "$LOGDIR/eval_$level.log" 2>&1; then
        grep -E 'detected|latency|False alarms|Check episodes|Real recordings|EVALUATION' "$LOGDIR/eval_$level.log"
    else
        cat "$LOGDIR/eval_$level.log"; fail=1
    fi
done

step "Level 2 safety net: firmware vs Python prototype (training/safety_net.py --check)"
if python3 training/safety_net.py --check > "$LOGDIR/sequence.log" 2>&1; then
    cat "$LOGDIR/sequence.log"
else
    cat "$LOGDIR/sequence.log"; fail=1
fi

ENVS=$(sed -n 's/^\[env:\(.*\)\]$/\1/p' platformio.ini)
for env in $ENVS; do
    if [ "${1:-}" = "quick" ] && [ "$env" = "disco" ]; then continue; fi
    step "build: $env"
    if "$PIO" run -e "$env" > "$LOGDIR/build_$env.log" 2>&1; then
        ours=$(grep -E 'warning:|error:' "$LOGDIR/build_$env.log" | grep -v '/.platformio/packages/' | grep -v 'libdeps/' | wc -l | tr -d ' ')
        grep -E 'RAM:|Flash:' "$LOGDIR/build_$env.log"
        if [ "$ours" != "0" ]; then
            echo "  $ours warning(s) in project files:"
            grep -E 'warning:|error:' "$LOGDIR/build_$env.log" | grep -v '/.platformio/packages/' | grep -v 'libdeps/'
            fail=1
        else
            echo "  OK, no warnings in project files"
        fi
    else
        tail -30 "$LOGDIR/build_$env.log"; fail=1
    fi
done

printf '\n'
if [ "$fail" = "0" ]; then echo "ALL CHECKS PASSED"; else echo "SOME CHECKS FAILED (logs in $LOGDIR)"; fi
exit "$fail"
