"""Send console commands to a running ANet Card without resetting it.

Usage: python yaka_console.py PORT "cmd1;cmd2;..." [SECONDS_PER_COMMAND]
Lines starting with "wait <seconds>" pause without sending anything.
"""
import sys
import time

import serial

port = sys.argv[1]
commands = [c.strip() for c in sys.argv[2].split(";") if c.strip()]
pause = float(sys.argv[3]) if len(sys.argv) > 3 else 0.6

s = serial.Serial()
s.port = port
s.baudrate = 115200
s.timeout = 0.1
s.dtr = False  # keep EN and GPIO9 released: do not reset the card
s.rts = False
s.open()
out = bytearray()


def drain(seconds):
    end = time.time() + seconds
    while time.time() < end:
        out.extend(s.read(4096))


drain(0.3)
for command in commands:
    if command.startswith("wait "):
        drain(float(command.split()[1]))
        continue
    s.write((command + "\n").encode())
    drain(pause)
s.close()
sys.stdout.write(out.decode("utf-8", errors="replace"))
