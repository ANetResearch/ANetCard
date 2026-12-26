#!/bin/sh
# Writes the built core check to a board at another machine (ssh, esptool there) and records its report from the UART port.
#   ANETCARD_HOST   ssh host (default 100.114.12.111)      ANETCARD_PORT  UART port there (default: first /dev/cu.wchusbserial*)
#   CHECK_SECONDS   how long to record (default 150)       CHECK_ONLY=1   record only, after a reset
# The first 16 MB of a board that is not ours belong to its owner: read them out before the first use (esptool read-flash 0 0x1000000).
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd); host=${ANETCARD_HOST:-100.114.12.111}; b="$here/build"
if [ "${CHECK_ONLY:-0}" != 1 ]; then
    ssh -o BatchMode=yes "$host" 'mkdir -p yaka-setup/s3/core-check'
    tar -C "$b" -czf - bootloader/bootloader.bin partition_table/partition-table.bin ota_data_initial.bin anetcard_s3_core_check.bin | ssh -o BatchMode=yes "$host" 'tar -C yaka-setup/s3/core-check -xzf -'
fi
ssh -o BatchMode=yes "$host" "PORT='${ANETCARD_PORT:-}' SECONDS_='${CHECK_SECONDS:-150}' ONLY='${CHECK_ONLY:-0}' /bin/bash -s" <<'M'
set -eu; cd ~/yaka-setup/s3/core-check; [ -n "$PORT" ] || PORT=$(ls /dev/cu.wchusbserial* | head -1)
[ "$ONLY" = 1 ] || ~/yaka-tools/bin/esptool --port "$PORT" -b 921600 --after no-reset write-flash 0x0 bootloader/bootloader.bin 0x8000 partition_table/partition-table.bin 0xd000 ota_data_initial.bin 0x20000 anetcard_s3_core_check.bin 2>&1 | grep -E "verified|rror|Wrote" || true
~/yaka-tools/bin/python - "$PORT" "$SECONDS_" <<'P'
import serial,sys,time
d=serial.Serial(); d.port=sys.argv[1]; d.baudrate=115200; d.timeout=0.2; d.dtr=False; d.rts=False; d.open(); d.rts=True; time.sleep(0.15); d.rts=False
t=time.time(); b=b''; f=open('report.log','wb')
while time.time()-t<float(sys.argv[2]):
    n=d.read(4096); b=(b+n)[-400:]; f.write(n); f.flush(); sys.stdout.write(n.decode('utf-8','replace')); sys.stdout.flush()
    if b'S3 end ' in b and b.rstrip().endswith(b'skipped'): break
P
M
