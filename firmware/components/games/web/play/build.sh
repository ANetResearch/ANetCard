#!/bin/sh
# The game for a browser: web/play/build.sh <folder> [zig]     writes index.html, sound.js, play.wasm and tidings.pak there. zig as for web/build.sh.
set -e
cd "$(dirname "$0")/../.."; to=$1; zig=${2:-zig}; mkdir -p "$to"
$zig c++ -target wasm32-wasi -mexec-model=reactor -std=c++20 -O2 -w -fno-exceptions -fno-rtti -s -DGAMES_WITH_EXTRA=1 -DGAMES_PACK_GIVEN=1 -Iinclude -Isrc -Wl,--initial-memory=33554432 -Wl,-z,stack-size=1048576 -o "$to/play.wasm" web/play/play.cc src/angler/*.cc $(ls src/*.cc | grep -v 'arcade.cc\|shelf.cc') -Wl,--gc-sections
python3 tools/gen_tidings.py --whole "$to/tidings.pak" | tail -1
cp web/play/index.html web/play/sound.js "$to/"
ls -l "$to"
