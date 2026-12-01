#!/bin/sh
# Re-run every check that doesn't need a board:
#   1. C++ unit tests for lib/imu_core (strict warnings + sanitizers)
#   2. Python tests for the recording tools
#   3. The independent test suite in tests_independent/ (if present)
#   4. Build every PlatformIO environment and make sure none of OUR files has a warning
#
#   sh verify.sh            # everything
#   sh verify.sh quick      # skip the slow course-board (disco) build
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

if [ -f tests_independent/run_all.sh ]; then
    step "Independent test suite (tests_independent; fetches ST's register files)"
    if sh tests_independent/run_all.sh > "$LOGDIR/independent.log" 2>&1; then
        tail -3 "$LOGDIR/independent.log"
    else
        tail -40 "$LOGDIR/independent.log"; fail=1
    fi
fi

ENVS=$(sed -n 's/^\[env:\(.*\)\]$/\1/p' platformio.ini)
for env in $ENVS; do
    if [ "${1:-}" = "quick" ] && [ "$env" = "disco" ]; then continue; fi
    step "build: $env"
    if "$PIO" run -e "$env" > "$LOGDIR/build_$env.log" 2>&1; then
        ours=$(grep -E 'warning:|error:' "$LOGDIR/build_$env.log" | grep -v '/.platformio/packages/' | wc -l | tr -d ' ')
        grep -E 'RAM:|Flash:' "$LOGDIR/build_$env.log"
        if [ "$ours" != "0" ]; then
            echo "  $ours warning(s) in project files:"
            grep -E 'warning:|error:' "$LOGDIR/build_$env.log" | grep -v '/.platformio/packages/'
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
