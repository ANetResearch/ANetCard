#!/bin/bash
# build.sh <folder>: the card's context server for this computer, with the address and undefined-behaviour checkers.
set -euo pipefail
cd "$(dirname "$0")/../../.."; d=$1; a=firmware/components/anetlite; m=$a/third_party/monocypher; f="-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$a/include -I$a/src -I$m -Ifirmware/main"
python3 tools/context/make_tools.py --check
for c in monocypher monocypher-ed25519; do gcc $f -c $m/$c.c -o "$d/$c.o"; done
for c in $a/src/crypto.cc $a/src/noise.cc; do g++ -std=c++20 -Wall -Wextra $f -c $c -o "$d/$(basename $c).o"; done
# anetlite has a json.h of its own: the card's one first
for c in firmware/main/ctx_core.cc firmware/main/mind_core.cc firmware/main/mind_tf.cc firmware/main/json.cc tools/context/test/sim.cc; do g++ -std=c++20 -Wall -Wextra -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined -Ifirmware/main -I$a/include -I$m -c $c -o "$d/$(basename $c).o"; done
g++ -fsanitize=address,undefined "$d"/*.o -o "$d/sim" -lpthread -lutil
g++ -std=c++20 -Wall -Wextra $f tools/context/test/noise.cc "$d/noise.cc.o" "$d/crypto.cc.o" "$d/monocypher.o" "$d/monocypher-ed25519.o" -o "$d/noise"
