# Name and password on stdin -> the board; then its report on stdout and in report.log. Used by wifi.command.
import serial, sys, time
name, word = sys.stdin.readline().rstrip('\n'), sys.stdin.readline().rstrip('\n')
d = serial.Serial(); d.port = sys.argv[1]; d.baudrate = 115200; d.timeout = 0.2; d.dtr = False; d.rts = False; d.open(); time.sleep(0.3); d.reset_input_buffer()
def until(mark, s):
    b, t = b'', time.time()
    while time.time() - t < s:
        n = d.read(4096); b += n; yield n
        if mark in b: return
if not name: sys.exit('no name given')
for c in f'wifi {name}|{word}\n'.encode(): d.write(bytes([c])); time.sleep(0.002)
if b'network kept' not in b''.join(until(b'network kept', 4)): sys.exit('the board does not listen: press its reset key, wait for "S3 end", then try again')
time.sleep(0.2); d.write(b'run\n'); line = b''
with open('report.log', 'wb') as f:
    for n in until(b' skipped', 170):
        f.write(n); line += n
        *whole, line = line.split(b'\n')
        for l in whole:
            if l.startswith(b'S3 '): print(l.decode('utf-8', 'replace').strip(), flush=True)
    print(line.decode('utf-8', 'replace').strip())
