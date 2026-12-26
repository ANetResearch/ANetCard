#!/bin/sh
# The page behind the code of a certificate: web/build.sh <folder> [zig]     writes index.html, tidings.wasm and tidings.pak there. zig (0.13 or later) brings clang and a C library for WebAssembly.
set -e
cd "$(dirname "$0")/.."; to=$1; zig=${2:-zig}; mkdir -p "$to"
$zig c++ -target wasm32-wasi -mexec-model=reactor -std=c++20 -Oz -w -fno-exceptions -fno-rtti -s -DGAMES_WITH_EXTRA=1 -DGAMES_PACK_GIVEN=1 -DGAMES_WIDEST=1920 -Iinclude -Isrc -o "$to/tidings.wasm" web/poster.cc src/angler/*.cc $(ls src/*.cc | grep -v 'arcade.cc\|shelf.cc\|sound.cc') -Wl,--gc-sections
python3 tools/gen_tidings.py --page "$to/tidings.pak"
cp web/index.html "$to/index.html"
ls -l "$to"
