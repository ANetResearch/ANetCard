#!/bin/sh
# Builds and runs the host test of the avatar renderer (firmware/main/avatar.cc,
# unchanged, against the real gfx.h and a framebuffer stub), then compares its
# renders with the reference previews of tools/make_avatar.py.
#
#   tools/avatar_host/build.sh        writes build/avatar_host/
#
# A second build caps the edge list at 10 entries, which forces the strip
# halving and the row-by-row fallback; its renders must match as well.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
out="$root/build/avatar_host"
mkdir -p "$out/ppm" "$out/ppm-fallback"
[ -f "$root/build/avatar/manifest.txt" ] || python3 "$root/tools/make_avatar.py"
flags="-std=gnu++20 -O2 -Wall -Wextra -Werror -DAVATAR_PROFILE"
inc="-I$root/tools/avatar_host/stub -I$root/firmware/main -I$root/firmware/main/assets"
src="$root/firmware/main/avatar.cc $root/tools/avatar_host/gfx_stub.cc $root/tools/avatar_host/avatar_test.cc"
g++ $flags $inc $src -o "$out/avatar_test"
g++ $flags -DAVATAR_MAX_EDGES=10 $inc $src -o "$out/avatar_test_fallback"
"$out/avatar_test" "$root/build/avatar/manifest.txt" "$out/ppm"
echo "--- edge list capped at 10:"
"$out/avatar_test_fallback" "$root/build/avatar/manifest.txt" "$out/ppm-fallback" | grep -E "worst case|checks"
python3 "$root/tools/avatar_host/compare.py" "$root/build/avatar" "$out" ppm
python3 "$root/tools/avatar_host/compare.py" "$root/build/avatar" "$out" ppm-fallback | tail -1
