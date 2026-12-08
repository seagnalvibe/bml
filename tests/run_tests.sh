#!/bin/sh
# Build and run the exhaustive BML test suite (no external test framework needed).
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${TMPDIR:-/tmp}/bml_test_exhaustive
g++ -std=c++14 -Wall -I"$ROOT" "$ROOT/tests/bml_test_exhaustive.cc" "$ROOT/bml_node.cc" -o "$OUT"
cd "$ROOT" && "$OUT"
