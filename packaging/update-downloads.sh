#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
cmake -S . -B build -DQB_FULL_LAN=ON
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
