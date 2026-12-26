#!/bin/sh
# Builds play, which plays a cartridge on a computer with the code of the card. Needs gcc and zlib.
set -e
cd "$(dirname "$0")/.."
out=${1:-host/play}
sources=$(sed -n 's/^ *"\(upstream\/.*\.c\)"$/\1/p' CMakeLists.txt)
flags=$(sed -n 's/^target_compile_definitions(.* PRIVATE \(.*\))$/\1/p' CMakeLists.txt | sed 's/\([^ ]*\)/-D\1/g')
objects=$(mktemp -d)
i=0
for f in $sources port/cart.c port/unpack.c host/play.c host/system.c; do
    i=$((i + 1))
    gcc $flags -O2 -g -w -fwrapv -Iport -Iupstream/include -Iupstream/src -Iupstream/src/third-party/inih -c "$f" -o "$objects/$i.o" &
    [ $((i % 12)) = 0 ] && wait
done
wait
gcc "$objects"/*.o -o "$out" -lm -lpthread -lz
rm -r "${objects:?}"
echo "$out"
