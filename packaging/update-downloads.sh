#!/bin/sh
# Pair the Linux and MinGW builds with the browser client and export the
# same two archives that a running LAN host will offer.
set -eu
cd "$(dirname "$0")/.."
web/build.sh
for dir in build build-win; do
    cmake -S . -B "$dir"
    cmake --build "$dir" --parallel 4
done
cmake --build build --target qb_export --parallel 4
install -m644 build-win/qbomber.exe build-win/SDL2.dll build/
install -m755 build/qbomber build-win/
mkdir -p dist
build/qb_export build dist
