#!/bin/bash
# Loss of power while the internal flash is written. FF: folder with ff.c ff.h ffconf.h ffunicode.c diskio.h of ESP-IDF 6.1 (components/fatfs/src), MONO: monocypher.c
set -e; cd "$(dirname "$0")/../.."; d=$(mktemp -d); trap 'rm -rf "$d"' EXIT; f="-g -O1 -fsanitize=address,undefined"
g++ -std=c++20 -Wall -Wextra -O2 tools/store/test_safe.cc firmware/main/safe_block.cc -o "$d/safe"; "$d/safe"
grep "CONFIG_FATFS\|CONFIG_WL" "${CONF:-build/firmware/config/sdkconfig.h}" > "$d/sdkconfig.h"; i="-I$d -Itools/store/stub -I$FF"
for c in ff ffunicode; do gcc -w -O1 -g $i -c "$FF/$c.c" -o "$d/$c.o"; done; gcc -O2 -w -c "$MONO" -o "$d/mono.o"
g++ -std=c++20 -w $f $i -I"$(dirname "$MONO")" -include tools/store/fat_files.h tools/store/test_flash.cc firmware/main/mind_core.cc $(ls firmware/main/mind_tf.cc 2>/dev/null) firmware/main/safe_block.cc "$d"/*.o -o "$d/flash"
"$d/flash" plain old "${1:-1000}"; "$d/flash" safe old "${1:-1000}"; "$d/flash" safe new "${1:-1000}"
