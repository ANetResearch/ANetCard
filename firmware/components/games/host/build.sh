#!/bin/sh
# Builds the tools of this folder into $1 (only what has changed), with the checks of the compiler switched on.   build.sh <folder> [look|sounds|arcade]...
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd); o=$1; shift; mkdir -p "$o/obj"; cd "$here/.."
F="-std=gnu++20 -O1 -g -Wall -Wextra -Wno-misleading-indentation -fsanitize=address,undefined ${DEFS:--DGAMES_WITH_EXTRA=1} -DGAMES_JUMP=1 -DGAMES_HOME='\"$PWD\"' -Iinclude -Isrc"
{ echo "all: $(for t in "$@"; do printf '%s/%s ' "$o" "$t"; done)"; objs=""
  for f in $(find src -name '*.cc'); do case $f in *) n="$o/obj/$(echo "$f" | tr / _ | sed 's/cc$/o/')"; objs="$objs $n"; echo "$n: $f; @g++ $F -MMD -MP -c -o \$@ $f";; esac; done
  for t in "$@"; do echo "$o/$t: host/$t.cc $objs; @g++ $F -o \$@ host/$t.cc $objs"; done; echo "-include $o/obj/*.d"; } > "$o/Makefile"
exec make -s -k -j "${JOBS:-8}" -f "$o/Makefile"
