#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
out=${1:-build-web}
mkdir -p "$out"
version=$(sed -n 's/^project(QBomber VERSION \([0-9.]*\) .*/\1/p' CMakeLists.txt)
"${EMXX:-em++}" -std=c++20 -O2 -fexceptions -sUSE_SDL=2 -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=134217728 \
    -sSTACK_SIZE=2097152 -DSDL_MAIN_HANDLED -DQB_VERSION="\"$version\"" -DQB_PUBLISHER='"zeilhofer@gmail.com"' \
    src/main.cpp src/ui.cpp src/session.cpp src/game.cpp --preload-file assets -o "$out/qbomber.js"
# The host streams the same assets from its native resource folder.
# Fail packaging if the Emscripten preload order ever changes.
python3 - "$out/qbomber.data" <<'PY'
from pathlib import Path
import re,sys
names=re.findall(r'"([^"]+)"', Path('src/release.hpp').read_text().split('assetNames{')[1].split('};')[0])
if b''.join((Path('assets')/name).read_bytes() for name in names)!=Path(sys.argv[1]).read_bytes():
    sys.exit('Asset layout differs from the browser preload. Update assetNames in src/release.hpp.')
PY
sed "s/@VERSION@/$version/g" web/play.html > "$out/play.html"
cp packaging/qbomber.svg "$out/qbomber.svg"
