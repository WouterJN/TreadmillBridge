#!/bin/sh
# Fuzz tests with AddressSanitizer + UndefinedBehaviorSanitizer (needs g++). Usage: scripts/fuzz.sh [rounds]
# Run from firmware/. Stops at the first memory error or undefined behaviour.
set -eu
N=${1:-200000}
OUT=${TMPDIR:-/tmp}/tb-fuzz
mkdir -p "$OUT"
INC=$(for l in lib/*/src; do printf ' -I%s' "$l"; done)
FLAGS="-std=c++17 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer"
# shellcheck disable=SC2086
g++ $FLAGS $INC fuzz/fuzz_parsers.cpp lib/Workout/src/workout.cpp lib/BridgeUtil/src/fit_workout.cpp \
  lib/BridgeUtil/src/fit.cpp lib/Ftms/src/ftms.cpp lib/FitShow/src/fitshow.cpp lib/Safety/src/safety.cpp -o "$OUT/parsers"
# shellcheck disable=SC2086
g++ $FLAGS $INC fuzz/fuzz_brands.cpp lib/Brands/src/brands.cpp lib/FitShow/src/fitshow.cpp -o "$OUT/brands"
"$OUT/parsers" "$N"
"$OUT/brands" "$((N * 2))"
