#!/usr/bin/env bash
# Host tests for the microphone component, with g++.
#  - LevelMeterTest: the level meter
#  - WakeWordTest is compiled here; it needs a model and test vectors to run (devdocs/tools/kws/README.md)
# Usage: run_tests.sh [output folder] (default: a temporary folder)
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${1:-$(mktemp -d)}"
mkdir -p "$OUT"
FLAGS="-std=c++17 -O2 -Wall -Wextra"
g++ $FLAGS -I"$HERE/.." "$HERE/LevelMeterTest.cpp" "$HERE/../LevelMeter.cpp" -o "$OUT/LevelMeterTest"
"$OUT/LevelMeterTest"
g++ $FLAGS -I"$HERE/.." "$HERE/WakeWordTest.cpp" "$HERE/../WakeWord.cpp" -o "$OUT/WakeWordTest"
echo "WakeWordTest built: $OUT/WakeWordTest"
