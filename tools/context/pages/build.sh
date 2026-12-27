#!/bin/sh
# Draws the pages of the second brain with the card's own code:  build.sh <build/readfont.bin> <folder> [en]
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd); m="$root/firmware/main"; a="$root/firmware/components/anetlite"; o=$(mktemp -d); mkdir -p "$2"
python3 "$root/tools/pack_fonts.py" "$m/assets/fonts.c" "$o/fonts.c" > /dev/null
gcc -O2 -c -I"$m/assets" "$o/fonts.c" -o "$o/fonts.o"; gcc -O2 -c "$m/assets/icons.c" -o "$o/icons.o"; gcc -O2 -c "$a/third_party/monocypher/monocypher.c" -o "$o/mono.o"; gcc -O2 -c "$a/third_party/monocypher/monocypher-ed25519.c" -o "$o/ed.o"
g++ -std=gnu++20 -O1 -DCONFIG_IDF_TARGET_ESP32C6=1 -DCTX_DRAW -I"$root/tools/context/pages/stub" -I"$m" -iquote "$a/include" -I"$a/include" -I"$a/third_party/monocypher" "$root/tools/context/pages/pages.cc" "$m/ctx_page.cc" "$m/ctx_core.cc" "$m/mind_core.cc" "$m/mind_tf.cc" "$m/mind_move.cc" "$m/gfx.cc" "$m/look.cc" \
    "$m/json.cc" "$a/src/noise.cc" "$a/src/crypto.cc" "$o/ed.o" "$o/fonts.o" "$o/icons.o" "$o/mono.o" -o "$o/pages"
"$o/pages" "$1" "$2" ${3:-}; rm -r "$o"
