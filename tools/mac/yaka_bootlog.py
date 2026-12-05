"""Reset a Yaka (ESP32-C6 via CH34x) and capture the boot log.

Usage: python yaka_bootlog.py PORT [SECONDS] [OUTFILE]
The reset reuses esptool's HardReset sequence so behaviour matches flashing.
"""
import sys, time, serial
from esptool.reset import HardReset

port = sys.argv[1]
seconds = float(sys.argv[2]) if len(sys.argv) > 2 else 12.0
out = sys.argv[3] if len(sys.argv) > 3 else None

s = serial.Serial()
s.port = port
s.baudrate = 115200
s.timeout = 0.2
s.dtr = False   # set before open so the line is not pulsed on open
s.rts = False
s.open()
idle = s.read(4096)
HardReset(s)()
buf = bytearray()
end = time.time() + seconds
while time.time() < end:
    buf += s.read(4096)
s.close()
text = buf.decode("utf-8", errors="replace")
if out:
    open(out, "w").write(text)
sys.stdout.write(f"[pre-reset bytes={len(idle)} post-reset bytes={len(buf)}]\n")
sys.stdout.write(text)
