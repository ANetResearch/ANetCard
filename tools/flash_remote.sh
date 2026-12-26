#!/bin/sh
# Copy the built image to the Mac that hosts the board, flash it with esptool
# and capture the boot log.
#   ANETCARD_HOST   ssh host of the Mac            (default 100.114.12.111)
#   ANETCARD_PORT   serial port on the Mac         (default: first /dev/cu.wchusbserial*)
#   ANETCARD_BOARD  c6 (default), r30 or szpi, as in tools/build.sh
#   ANETCARD_ERASE  1 = erase the whole flash first (a board that held another program)
#   ANETCARD_LOG_S  seconds of boot log to capture (default 20)
#   ANETCARD_REUSE  1 = flash the package already uploaded (second card)
#   ANETCARD_VARIANT  app (default, build/firmware) or health (build/health)
#   ANETCARD_BOOTANIM  boot-animation pack (default build/bootanim.bin when it
#                   exists; empty = leave the partition untouched)
#   ANETCARD_UIANIM    smiley status animations (default build/uianim.bin)
#   ANETCARD_FONTS     reading font (default build/readfont.bin)
#   ANETCARD_PAGER     28 px pager font (default build/pagerfont.bin; 0.5 layout)
#                   Packs are uploaded only when their checksum differs from
#                   the Mac copy.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
host=${ANETCARD_HOST:-100.114.12.111}
port=${ANETCARD_PORT:-}
seconds=${ANETCARD_LOG_S:-20}
board=${ANETCARD_BOARD:-c6}
chip=esp32s3
[ "$board" = c6 ] && chip=esp32c6
case "$board:${ANETCARD_VARIANT:-app}" in
    c6:app) build="$root/build/firmware" ;;
    c6:health) build="$root/build/health" ;;
    r30:app|szpi:app) build="$root/build/$board" ;;
    r30:health|szpi:health) build="$root/build/$board-health" ;;
    *) echo "unknown ANETCARD_BOARD (c6, r30, szpi) or ANETCARD_VARIANT (app, health)" >&2; exit 1 ;;
esac
if [ -z "$port" ]; then
    port=$(ssh -o BatchMode=yes "$host" 'ls /dev/cu.wchusbserial* 2>/dev/null | head -n 1')
    [ -n "$port" ] || { echo "no /dev/cu.wchusbserial* port on $host" >&2; exit 1; }
fi
echo "flashing via $host:$port"
if [ "${ANETCARD_ERASE:-0}" = 1 ]; then
    ssh -o BatchMode=yes "$host" "~/yaka-tools/bin/esptool --chip $chip --port '$port' erase-flash | tail -2; rm -f ~/yaka-setup/flashed-\$(basename '$port').txt"
fi
# Data packs: uploaded only when the checksum differs from the Mac copy.
pack() {  # local file, name on the Mac, flash offset
    [ -n "$1" ] && [ -f "$1" ] || return 0
    sum=$(sha256sum "$1" | cut -d' ' -f1)
    remote=$(ssh -o BatchMode=yes "$host" "shasum -a 256 ~/yaka-setup/$2 2>/dev/null | cut -d' ' -f1" || true)
    if [ "$sum" != "$remote" ]; then
        echo "uploading $2 ($(wc -c < "$1") bytes)" >&2
        gzip -9c "$1" > "${TMPDIR:-/tmp}/$2.gz.$$"
        scp -q "${TMPDIR:-/tmp}/$2.gz.$$" "$host:yaka-setup/$2.gz"
        rm -f "${TMPDIR:-/tmp}/$2.gz.$$"
        ssh -o BatchMode=yes "$host" "cd ~/yaka-setup && gunzip -f $2.gz && echo '$sum  $2' | shasum -a 256 -c - >&2"
    fi
    # Written to this card only when it differs from what was last written there.
    if [ "${ANETCARD_FORCE_DATA:-0}" != 1 ] && ssh -o BatchMode=yes "$host" \
        "grep -qx '$3 $2 $sum' ~/yaka-setup/flashed-\$(basename '$port').txt 2>/dev/null"; then
        echo "skipping $2 (unchanged on this card)" >&2
        return 0
    fi
    printf ' %s ../%s' "$3" "$2"
    echo "$3 $2 $sum" >> "$records"
}
records=$(mktemp)
# After a successful flash: remember what each data region of this card now holds.
remember() {
    [ -s "$records" ] || return 0
    ssh -o BatchMode=yes "$host" "f=~/yaka-setup/flashed-\$(basename '$port').txt; touch \$f; \
        while read -r off name sum; do grep -v \"^\$off \" \$f > \$f.tmp; echo \"\$off \$name \$sum\" >> \$f.tmp; mv \$f.tmp \$f; done" < "$records"
}
# Where the packs lie: from the partition table of the board, which the S3 boards have for themselves.
table="$root/firmware/partitions.csv"
packs=""      # the S3 boards take the packed fonts
[ "$chip" = esp32s3 ] && { table="$root/firmware/partitions-s3.csv"; packs="-s3"; }
offset() { awk -F'[, ]+' -v n="$1" '$1 == n { print $4 }' "$table" | grep -E '^0x[0-9A-Fa-f]+$' || { echo "no partition $1 in $table" >&2; exit 1; }; }
anim_args="$(pack "${ANETCARD_BOOTANIM-"$root/build/bootanim.bin"}" bootanim.bin "$(offset bootanim)")"
anim_args="$anim_args$(pack "${ANETCARD_UIANIM-"$root/build/uianim.bin"}" uianim.bin "$(offset uianim)")"
anim_args="$anim_args$(pack "${ANETCARD_FONTS-"$root/build/readfont$packs.bin"}" readfont$packs.bin "$(offset fonts)")"
anim_args="$anim_args$(pack "${ANETCARD_PAGER-"$root/build/pagerfont$packs.bin"}" pagerfont$packs.bin "$(offset pagerfont)")"
if [ "${ANETCARD_REUSE:-0}" = 1 ]; then
    ssh -o BatchMode=yes "$host" "set -e; set -o pipefail; cd ~/yaka-setup/anet-card && shasum -a 256 -c SHA256SUMS.txt \
      && ~/yaka-tools/bin/esptool --chip $chip --port '$port' --baud 460800 write-flash @flash_args $anim_args 2>&1 | grep -vE '^Writing at' \
      && ~/yaka-tools/bin/python yaka_bootlog.py '$port' '$seconds' boot.log | sed -E 's/\x1b\[[0-9;]*m//g'"
    status=$?
    [ "$status" -ne 0 ] || remember
    rm -f "$records"
    exit "$status"
fi
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/anet-card"
cp "$build/bootloader/bootloader.bin" "$build/partition_table/partition-table.bin" \
   "$build/ota_data_initial.bin" "$build/anet_card.bin" "$build/flash_args" "$stage/anet-card/"
sed -i 's#bootloader/##; s#partition_table/##' "$stage/anet-card/flash_args"
cp "$root/tools/mac/yaka_bootlog.py" "$stage/anet-card/"
(cd "$stage/anet-card" && sha256sum bootloader.bin partition-table.bin ota_data_initial.bin anet_card.bin > SHA256SUMS.txt)
tar -C "$stage" -czf "$stage/anet-card.tgz" anet-card
scp -q "$stage/anet-card.tgz" "$host:yaka-setup/"
ssh -o BatchMode=yes "$host" "set -e; set -o pipefail; cd ~/yaka-setup && rm -rf anet-card && tar -xzf anet-card.tgz && cd anet-card \
  && shasum -a 256 -c SHA256SUMS.txt \
  && ~/yaka-tools/bin/esptool --chip $chip --port '$port' --baud 460800 write-flash @flash_args $anim_args 2>&1 | grep -vE '^Writing at' \
  && ~/yaka-tools/bin/python yaka_bootlog.py '$port' '$seconds' boot.log | sed -E 's/\x1b\[[0-9;]*m//g'"
status=$?
[ "$status" -ne 0 ] || remember
rm -f "$records"
exit "$status"
