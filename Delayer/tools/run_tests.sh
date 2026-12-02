#!/bin/sh
# Builds and runs Delayer's unit tests (DelayMath: step -> delay, units, the
# history ring, the VRAM budget). No GL, no Resolume, no writes outside build/.
# Usage: tools/run_tests.sh  (from anywhere)
#
# Default build: UndefinedBehaviorSanitizer + libc++'s debug hardening (bounds
# checks on every std::deque / std::vector access). AddressSanitizer is opt-in
# with DELAYER_ASAN=1: on the machine this was written on, even an empty
# `int main(){}` built with -fsanitize=address hangs forever inside dyld's
# initialisers (see ../Wiper/CLAUDE.md), which would look like a hang in the
# code under test.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT="$HERE/build/tests"
mkdir -p "$OUT"
SAN="-fsanitize=undefined -fno-sanitize-recover=undefined"
if [ "${DELAYER_ASAN:-0}" = "1" ]; then
  SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
fi
clang++ -std=c++17 -g -O1 -Wall -Wextra $SAN -D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_DEBUG \
  -I"$HERE/src" \
  "$HERE/tools/test_delayer.cpp" "$HERE/src/DelayMath.cpp" \
  -o "$OUT/test_delayer"
"$OUT/test_delayer"
