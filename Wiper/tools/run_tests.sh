#!/bin/sh
# Builds and runs Wiper's unit tests (WipeMath + DirectionsParser). No GL, no
# Resolume, no writes outside build/. Usage: tools/run_tests.sh  (from anywhere)
#
# Default build: UndefinedBehaviorSanitizer + libc++'s debug hardening (bounds
# checks on every std::string / std::vector / std::deque access), which is
# what the parser fuzzing needs. AddressSanitizer is opt-in with WIPER_ASAN=1:
# on the machine this was written on, even an empty `int main(){}` built with
# -fsanitize=address hangs forever inside dyld's initialisers, which would
# make this script look like an infinite loop in the parser.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT="$HERE/build/tests"
mkdir -p "$OUT"
SAN="-fsanitize=undefined -fno-sanitize-recover=undefined"
if [ "${WIPER_ASAN:-0}" = "1" ]; then
  SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
fi
clang++ -std=c++17 -g -O1 -Wall -Wextra $SAN -D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_DEBUG \
  -I"$HERE/src" \
  "$HERE/tools/test_wiper.cpp" "$HERE/src/WipeMath.cpp" "$HERE/src/DirectionsParser.cpp" "$HERE/src/SequenceFileParser.cpp" \
  -o "$OUT/test_wiper"
WIPER_TEST_TMP="$OUT" "$OUT/test_wiper"
