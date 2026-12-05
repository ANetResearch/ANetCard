#!/bin/sh
# Copy the built image to the Mac that hosts the board, flash it with esptool
# and capture the boot log.
#   ANETCARD_HOST   ssh host of the Mac            (default 100.114.12.111)
#   ANETCARD_PORT   serial port on the Mac         (default: first /dev/cu.wchusbserial*)
#   ANETCARD_LOG_S  seconds of boot log to capture (default 20)
#   ANETCARD_REUSE  1 = flash the package already uploaded (second card)
#   ANETCARD_BOOTANIM  boot-animation pack (default build/bootanim.bin when it
#                   exists; empty = leave the partition untouched)
#   ANETCARD_UIANIM    smiley status animations (default build/uianim.bin)
#                   Packs are uploaded only when their checksum differs from
#                   the Mac copy.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
host=${ANETCARD_HOST:-100.114.12.111}
port=${ANETCARD_PORT:-}
seconds=${ANETCARD_LOG_S:-20}
build="$root/build/firmware"
if [ -z "$port" ]; then
    port=$(ssh -o BatchMode=yes "$host" 'ls /dev/cu.wchusbserial* 2>/dev/null | head -n 1')
    [ -n "$port" ] || { echo "no /dev/cu.wchusbserial* port on $host" >&2; exit 1; }
fi
echo "flashing via $host:$port"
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
    printf ' %s ../%s' "$3" "$2"
}
anim_args="$(pack "${ANETCARD_BOOTANIM-"$root/build/bootanim.bin"}" bootanim.bin 0x320000)"
anim_args="$anim_args$(pack "${ANETCARD_UIANIM-"$root/build/uianim.bin"}" uianim.bin 0xA20000)"
if [ "${ANETCARD_REUSE:-0}" = 1 ]; then
    exec ssh -o BatchMode=yes "$host" "set -e; cd ~/yaka-setup/anet-card && shasum -a 256 -c SHA256SUMS.txt \
      && ~/yaka-tools/bin/esptool --chip esp32c6 --port '$port' --baud 460800 write-flash @flash_args $anim_args 2>&1 | grep -vE '^Writing at' \
      && ~/yaka-tools/bin/python yaka_bootlog.py '$port' '$seconds' boot.log | sed -E 's/\x1b\[[0-9;]*m//g'"
fi
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/anet-card"
cp "$build/bootloader/bootloader.bin" "$build/partition_table/partition-table.bin" \
   "$build/anet_card.bin" "$build/flash_args" "$stage/anet-card/"
sed -i 's#bootloader/##; s#partition_table/##' "$stage/anet-card/flash_args"
cp "$root/tools/mac/yaka_bootlog.py" "$stage/anet-card/"
(cd "$stage/anet-card" && sha256sum bootloader.bin partition-table.bin anet_card.bin > SHA256SUMS.txt)
tar -C "$stage" -czf "$stage/anet-card.tgz" anet-card
scp -q "$stage/anet-card.tgz" "$host:yaka-setup/"
ssh -o BatchMode=yes "$host" "set -e; cd ~/yaka-setup && rm -rf anet-card && tar -xzf anet-card.tgz && cd anet-card \
  && shasum -a 256 -c SHA256SUMS.txt \
  && ~/yaka-tools/bin/esptool --chip esp32c6 --port '$port' --baud 460800 write-flash @flash_args $anim_args 2>&1 | grep -vE '^Writing at' \
  && ~/yaka-tools/bin/python yaka_bootlog.py '$port' '$seconds' boot.log | sed -E 's/\x1b\[[0-9;]*m//g'"
