#!/bin/sh
# Builds and runs the host test of the smiley animation player
# (firmware/main/uianim.cc, unchanged) against the uianim pack and damaged
# packs; then the same under AddressSanitizer and UBSan.
#
#   tools/uianim_host/build.sh [uianim.bin]    writes build/uianim_host/
#
# The pack defaults to build/uianim.bin (tools/make_uianim.py writes it; the
# release carries the same file).
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
out="$root/build/uianim_host"
pack=${1:-"$root/build/uianim.bin"}
[ -f "$pack" ] || { echo "no pack at $pack (PYTHONPATH=build/pydeps python3 tools/make_uianim.py --out build/uianim.bin)" >&2; exit 1; }
mkdir -p "$out"
flags="-std=gnu++20 -O2 -g -Wall -Wextra -Werror"
inc="-I$root/tools/uianim_host/stub -I$root/firmware/main"
src="$root/firmware/main/uianim.cc $root/tools/uianim_host/uianim_test.cc"
g++ $flags $inc $src -o "$out/uianim_test"
g++ $flags -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer $inc $src \
    -o "$out/uianim_test_san"
"$out/uianim_test" "$pack"
echo "--- AddressSanitizer and UBSan:"
status=0
"$out/uianim_test_san" "$pack" > "$out/san.log" 2>&1 || status=$?
tail -n 1 "$out/san.log"
exit "$status"
