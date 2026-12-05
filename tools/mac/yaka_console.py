"""Send console commands to a running ANet Card without resetting it.

Usage: python yaka_console.py PORT "cmd1;cmd2;..." [SECONDS_PER_COMMAND]
Lines starting with "wait <seconds>" pause without sending anything.
A newline is sent first to wake a card whose screen is off (light sleep).
A word "@<path>" (e.g. "mmkey @~/.config/anetcard/minimax.key") is replaced
by the contents of that file, so secrets stay off the command line; the
card never echoes what it receives.
"""
import os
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
# With the screen off the card light-sleeps; UART input wakes it but the
# first bytes are lost. A bare newline wakes it, then the console stays awake
# for 15 s after any input.
s.write(b"\n")
drain(0.3)
s.write(b"\n")
drain(0.2)
last = time.time()
for command in commands:
    if command.startswith("wait "):
        drain(float(command.split()[1]))
        continue
    if time.time() - last > 8:
        # The card may have gone back to light sleep: wake it again.
        s.write(b"\n")
        drain(0.3)
    last = time.time()
    words = []
    for word in command.split(" "):
        if word.startswith("@~") or word.startswith("@/"):
            with open(os.path.expanduser(word[1:])) as f:
                word = f.read().strip()
        words.append(word)
    s.write((" ".join(words) + "\n").encode())
    drain(pause)
s.close()
sys.stdout.write(out.decode("utf-8", errors="replace"))
