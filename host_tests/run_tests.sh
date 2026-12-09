#!/bin/sh
# Build and run the host unit tests (no board needed).
#   sh host_tests/run_tests.sh
# C++14 like the XIAO core, with strict warnings and the address and UB sanitizers.
set -eu
cd "$(dirname "$0")/.."
CXX="${CXX:-c++}"
OUT="${TMPDIR:-/tmp}/synapsense_host_tests"
FLAGS="-std=c++14 -g -O1 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -I lib/imu_core/src -I host_tests"
# shellcheck disable=SC2086
"$CXX" $FLAGS host_tests/test_main.cpp lib/imu_core/src/*.cpp -o "$OUT"
"$OUT"
# shellcheck disable=SC2086
"$CXX" $FLAGS host_tests/test_features.cpp lib/imu_core/src/*.cpp -o "${OUT}_features"
"${OUT}_features"
# shellcheck disable=SC2086
"$CXX" $FLAGS -I include host_tests/test_detector_l2.cpp src/motion_detector.cpp lib/imu_core/src/*.cpp -o "${OUT}_l2"
"${OUT}_l2"
"$CXX" $FLAGS -I include host_tests/test_two_stage.cpp src/two_stage.cpp src/motion_detector.cpp lib/imu_core/src/*.cpp -o "${OUT}_two_stage"
"${OUT}_two_stage"
"$CXX" $FLAGS host_tests/test_calibration.cpp lib/imu_core/src/*.cpp -o "${OUT}_calibration"
"${OUT}_calibration"
