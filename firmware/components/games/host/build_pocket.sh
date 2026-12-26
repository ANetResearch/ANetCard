#!/bin/sh
# Builds the pocket edition of "Tidings" for this computer into $1 (only what has changed), with the checks of the compiler switched on: $1/pocket, see pocket.cc.
# FAST=1 leaves the checks out.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd); o=$1; mkdir -p "$o/obj"; cd "$here/.."
F="-std=gnu++20 -O1 -g -Wall -Wextra -Wno-misleading-indentation -fsanitize=address,undefined"; [ -z "${FAST:-}" ] || F="-std=gnu++20 -O2 -w"
F="$F -DTIDE_POCKET=1 -include $PWD/src/angler/pocket_math.h -DGAMES_HOME='\"$PWD\"' -ffunction-sections -fdata-sections -Iinclude -Isrc"
{ echo "all: $o/pocket"; objs=""; for f in src/angler/*.cc src/*.cc host/pocket.cc; do case $f in */tidings.cc|*/jump.cc|*/arcade.cc|*/shelf.cc) continue;; esac; n="$o/obj/$(echo "$f" | tr / _ | sed 's/cc$/o/')"; objs="$objs $n"; echo "$n: $f; @g++ $F -MMD -MP -c -o \$@ $f"; done
  echo "$o/pocket: $objs; @g++ $F -Wl,--gc-sections -o \$@ $objs"; echo "-include $o/obj/*.d"; } > "$o/Makefile"
exec make -s -k -j "${JOBS:-4}" -f "$o/Makefile"
