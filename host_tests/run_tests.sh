#!/bin/sh
# Build and run the host unit tests for lib/imu_core (no board needed).
#
#   sh host_tests/run_tests.sh
#
# Compiled as C++14 (same as the XIAO core) with strict warnings, and with the
# address and undefined-behaviour sanitizers, so out-of-bounds reads, overflows of
# signed integers and similar bugs fail the run instead of passing silently.
set -eu
cd "$(dirname "$0")/.."
CXX="${CXX:-c++}"
OUT="${TMPDIR:-/tmp}/synapsense_host_tests"
"$CXX" -std=c++14 -g -O1 \
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer \
    -I lib/imu_core/src \
    host_tests/test_main.cpp lib/imu_core/src/*.cpp \
    -o "$OUT"
"$OUT"
