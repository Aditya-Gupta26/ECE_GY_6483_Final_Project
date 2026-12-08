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
FLAGS="-std=c++14 -g -O1 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -I lib/imu_core/src -I host_tests"
# shellcheck disable=SC2086
"$CXX" $FLAGS host_tests/test_main.cpp lib/imu_core/src/*.cpp -o "$OUT"
"$OUT"
# The motion features (docs/ROADMAP.md L2-1, L2-2): same flags, separate program.
# shellcheck disable=SC2086
"$CXX" $FLAGS host_tests/test_features.cpp lib/imu_core/src/*.cpp -o "${OUT}_features"
"${OUT}_features"
# The Level 2 detector end to end on synthetic motion (src/motion_detector.cpp).
# shellcheck disable=SC2086
"$CXX" $FLAGS -I include host_tests/test_detector_l2.cpp src/motion_detector.cpp lib/imu_core/src/*.cpp -o "${OUT}_l2"
"${OUT}_l2"
"$CXX" $FLAGS -I include host_tests/test_two_stage.cpp src/two_stage.cpp src/motion_detector.cpp lib/imu_core/src/*.cpp -o "${OUT}_two_stage"
"${OUT}_two_stage"
"$CXX" $FLAGS host_tests/test_calibration.cpp lib/imu_core/src/*.cpp -o "${OUT}_calibration"
"${OUT}_calibration"
