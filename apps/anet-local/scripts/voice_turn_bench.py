#!/usr/bin/env python3
"""Replays recorded utterances against ANet Local's POST /v2/voice/turn as an
ANet Card would: HMAC-signed, the mu-law body streamed in chunks at real-time
pace, the framed answer read as it arrives. Reports, per turn and as a
distribution, the time from the end of the body to the first "asr" event, the
first "sentence", the first audio frame and "done".

  voice_turn_bench.py synth --text TEXT --out FILE.ulaw [--socket API_SOCK]
      makes a test utterance with this Mac's own speech synthesis
      (speech.tts/1 through the operator API), converted to G.711 mu-law
      16 kHz, with 200 ms of silence before and 300 ms after.

  voice_turn_bench.py run --url http://127.0.0.1:47300 --card ID --key-file F
      --audio A.ulaw [B.wav …] [--runs 10] [--readout 1] [--mode talk]
      [--chunk-ms 100] [--json OUT]

Card simulator for the other /v2 requests (same signing):

  voice_turn_bench.py text --card ID --key-file F --text TEXT [--readout 1]
      POST /v2/text/turn; prints every event.
  voice_turn_bench.py call --card ID --key-file F --method GET|PUT|POST --path P [--body JSON]
      any signed request (GET/PUT /v2/card/state, GET /v1/whoami, …).
  voice_turn_bench.py archive --card ID --key-file F --header JSON [--audio A.ulaw] [--chunked]
      POST /v2/archive: the header line, then the audio bytes.

The key file holds the card's secret as hex (mode 600); it is never printed.
Standard library only.
"""
import argparse, base64, hashlib, hmac, http.client, json, os, secrets, socket, statistics, struct, sys, time
from urllib.parse import quote, urlsplit

# ---------------------------------------------------------------- mu-law ----

def mulaw_byte(s):
    bias, clip = 0x84, 32635
    sign = 0x80 if s < 0 else 0
    v = min(-s if s < 0 else s, clip) + bias
    exp, mask = 7, 0x4000
    while exp > 0 and not v & mask:
        exp -= 1
        mask >>= 1
    mant = (v >> (exp + 3)) & 0x0F
    return ~(sign | (exp << 4) | mant) & 0xFF


def pcm16_to_mulaw(pcm):
    n = len(pcm) // 2
    return bytes(mulaw_byte(v) for v in struct.unpack("<%dh" % n, pcm[: n * 2]))


def read_audio(path):
    """Raw mu-law (.ulaw/.mulaw/.raw) or a 16 kHz mono WAV (PCM16 or mu-law): mu-law bytes."""
    data = open(path, "rb").read()
    if data[:4] != b"RIFF":
        return data
    fmt, bits, rate, chans, payload = 1, 16, 16000, 1, b""
    off = 12
    while off + 8 <= len(data):
        cid, size = data[off:off + 4], struct.unpack("<I", data[off + 4:off + 8])[0]
        body = data[off + 8:off + 8 + size] if size != 0xFFFFFFFF else data[off + 8:]
        if cid == b"fmt ":
            fmt, chans, rate = struct.unpack("<HHI", body[:8])
            bits = struct.unpack("<H", body[14:16])[0]
        elif cid == b"data":
            payload = body
            break
        off += 8 + size + (size & 1)
    if rate != 16000 or chans != 1:
        sys.exit(f"{path}: need 16 kHz mono, got {rate} Hz × {chans}")
    if fmt == 7 and bits == 8:
        return payload
    if fmt == 1 and bits == 16:
        return pcm16_to_mulaw(payload)
    sys.exit(f"{path}: unsupported WAV format {fmt}/{bits}")

# ------------------------------------------------------------------ synth ----

class UnixHTTP(http.client.HTTPConnection):
    def __init__(self, path):
        super().__init__("localhost", timeout=300)
        self.path = path

    def connect(self):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.connect(self.path)


def synth(args):
    conn = UnixHTTP(os.path.expanduser(args.socket))
    body = json.dumps({"capability": "speech.tts/1", "args": {"text": args.text}}).encode()
    conn.request("POST", "/api/try", body, {"Content-Type": "application/json"})
    r = conn.getresponse()
    reply = json.loads(r.read())
    if r.status != 200:
        sys.exit(f"synth: {r.status} {reply}")
    pcm = base64.b64decode(reply["result"]["audio_b64"])
    silence = b"\x00\x00"
    audio = silence * 3200 + pcm + silence * 4800
    open(args.out, "wb").write(pcm16_to_mulaw(audio))
    print(f"synth: {args.out}: {len(audio) // 32} ms ({reply['result'].get('engine', '?')}, {reply.get('ms')} ms to make)")

# -------------------------------------------------------------------- run ----

def sign(key, method, target, length):
    ts = str(int(time.time()))
    nonce = secrets.token_hex(16)
    msg = "\n".join(["ANETCARD-HMAC-SHA256", method, target, ts, nonce, str(length)])
    return ts, nonce, hmac.new(key, msg.encode(), hashlib.sha256).hexdigest()


def read_exact(resp, n):
    out = b""
    while len(out) < n:
        piece = resp.read(n - len(out))
        if not piece:
            raise EOFError("answer ended inside a frame")
        out += piece
    return out


def one_turn(args, key, audio, session):
    u = urlsplit(args.url)
    target = (f"/v2/voice/turn?mode={args.mode}&readout={args.readout}&session={session}"
              f"&tz={quote(args.tz, safe=':')}&now={int(time.time())}")
    ts, nonce, sig = sign(key, "POST", target, -1)
    conn = http.client.HTTPConnection(u.hostname, u.port or 47300, timeout=120)
    conn.putrequest("POST", target, skip_accept_encoding=True)
    for k, v in [("X-ANet-Card", args.card), ("X-ANet-Time", ts), ("X-ANet-Nonce", nonce), ("X-ANet-Sign", sig),
                 ("Transfer-Encoding", "chunked"), ("Content-Type", "audio/basic")]:
        conn.putheader(k, v)
    conn.endheaders()
    conn.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    step = 16 * args.chunk_ms            # mu-law bytes per chunk
    start = time.monotonic()
    for i in range(0, len(audio), step):
        if not args.fast:
            delay = start + (i // step) * args.chunk_ms / 1000 - time.monotonic()
            if delay > 0:
                time.sleep(delay)
        piece = audio[i:i + step]
        conn.send(b"%x\r\n" % len(piece) + piece + b"\r\n")
    conn.send(b"0\r\n\r\n")
    t_end = time.monotonic()
    resp = conn.getresponse()
    if resp.status != 200:
        return {"error": f"HTTP {resp.status} {resp.read()[:200]!r}"}
    ms = lambda: round((time.monotonic() - t_end) * 1000)
    res = {"asr": None, "route": None, "first_sentence": None, "first_audio": None, "done": None,
           "sentences": [], "audio_ms": 0, "transcript": "", "decision": "", "server": None, "error": None}
    while True:
        try:
            head = read_exact(resp, 4)
        except EOFError:
            break
        kind, length = head[0], int.from_bytes(head[1:4], "big")
        payload = read_exact(resp, length)
        if kind == 2:
            if res["first_audio"] is None:
                res["first_audio"] = ms()
            res["audio_ms"] += length // 32
            continue
        ev = json.loads(payload)
        t = ev.get("t")
        if t == "asr":
            res["asr"], res["transcript"] = ms(), ev.get("text", "")
        elif t == "route":
            res["route"], res["decision"] = ms(), ev.get("decision")
        elif t == "sentence":
            if res["first_sentence"] is None:
                res["first_sentence"] = ms()
            res["sentences"].append(ev.get("text", ""))
        elif t == "todo":
            res["todo"] = ev
        elif t == "done":
            res["done"], res["server"] = ms(), ev.get("ms")
        elif t == "error":
            res["error"] = f"{ev.get('code')}: {ev.get('message')}"
    conn.close()
    return res


def signed_request(args, key, method, target, body=None, chunked=False):
    u = urlsplit(args.url)
    ts, nonce, sig = sign(key, method, target, -1 if chunked else len(body or b""))
    conn = http.client.HTTPConnection(u.hostname, u.port or 47300, timeout=120)
    conn.putrequest(method, target, skip_accept_encoding=True)
    for k, v in [("X-ANet-Card", args.card), ("X-ANet-Time", ts), ("X-ANet-Nonce", nonce), ("X-ANet-Sign", sig)]:
        conn.putheader(k, v)
    if chunked:
        conn.putheader("Transfer-Encoding", "chunked")
    elif body is not None:
        conn.putheader("Content-Length", str(len(body)))
    conn.endheaders()
    if body is not None:
        if chunked:
            for i in range(0, len(body), 4096):
                piece = body[i:i + 4096]
                conn.send(b"%x\r\n" % len(piece) + piece + b"\r\n")
            conn.send(b"0\r\n\r\n")
        else:
            conn.send(body)
    return conn, conn.getresponse()


def frames(resp):
    """Yields (type, payload) of a framed answer."""
    while True:
        try:
            head = read_exact(resp, 4)
        except EOFError:
            return
        yield head[0], read_exact(resp, int.from_bytes(head[1:4], "big"))


def text_turn(args):
    key = bytes.fromhex(open(os.path.expanduser(args.key_file)).read().strip())
    body = json.dumps({"text": args.text, "mode": args.mode, "readout": int(args.readout), "session": args.session,
                       "tz": args.tz, "now": int(time.time())}, ensure_ascii=False).encode()
    t0 = time.monotonic()
    conn, resp = signed_request(args, key, "POST", "/v2/text/turn", body)
    if resp.status != 200:
        sys.exit(f"HTTP {resp.status} {resp.read()[:300]!r}")
    audio = 0
    for kind, payload in frames(resp):
        t = round((time.monotonic() - t0) * 1000)
        if kind == 2:
            audio += len(payload)
            continue
        if audio:
            print(f"{t:6d} ms  (audio frames: {audio} bytes = {audio // 32} ms)")
            audio = 0
        print(f"{t:6d} ms  {payload.decode()}")
    conn.close()


def call(args):
    key = bytes.fromhex(open(os.path.expanduser(args.key_file)).read().strip())
    body = args.body.encode() if args.body is not None else None
    conn, resp = signed_request(args, key, args.method, args.path, body)
    print(resp.status, resp.read().decode(errors="replace"))
    conn.close()


def archive(args):
    key = bytes.fromhex(open(os.path.expanduser(args.key_file)).read().strip())
    body = json.dumps(json.loads(args.header), ensure_ascii=False).encode() + b"\n"
    if args.audio:
        body += read_audio(args.audio)
    conn, resp = signed_request(args, key, "POST", "/v2/archive", body, chunked=args.chunked)
    print(resp.status, resp.read().decode(errors="replace"))
    conn.close()


def dist(values):
    v = [x for x in values if x is not None]
    if not v:
        return "—"
    return f"median {statistics.median(v):.0f}  min {min(v)}  max {max(v)}  (n={len(v)})"


def run(args):
    key = bytes.fromhex(open(os.path.expanduser(args.key_file)).read().strip())
    clips = [(p, read_audio(p)) for p in args.audio]
    results = []
    for n in range(args.runs):
        path, audio = clips[n % len(clips)]
        session = f"bench{int(time.time())}{n}"
        r = one_turn(args, key, audio, session)
        r["clip"], r["speech_ms"] = os.path.basename(path), len(audio) // 16
        results.append(r)
        if r.get("error") and r.get("done") is None:
            print(f"#{n + 1:02d} {r['clip']}: {r['error']}")
            continue
        print(f"#{n + 1:02d} {r['clip']} ({r['speech_ms']} ms): asr {r['asr']}  first sentence {r['first_sentence']}  "
              f"first audio {r['first_audio']}  done {r['done']}  [{r['decision']}] {r['transcript']} → "
              f"{' | '.join(r['sentences'])[:80]}  server {r['server']}")
        time.sleep(args.pause)
    print()
    print("from the end of the body (ms):")
    for k, label in [("asr", "asr"), ("first_sentence", "first sentence"), ("first_audio", "first audio frame"), ("done", "done")]:
        print(f"  {label:18} {dist([r.get(k) for r in results])}")
    if args.json:
        json.dump(results, open(args.json, "w"), ensure_ascii=False, indent=1)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("synth")
    s.add_argument("--text", required=True)
    s.add_argument("--out", required=True)
    s.add_argument("--socket", default="~/.anet-local/run/api.sock")
    r = sub.add_parser("run")
    r.add_argument("--url", default="http://127.0.0.1:47300")
    r.add_argument("--card", required=True)
    r.add_argument("--key-file", required=True)
    r.add_argument("--audio", nargs="+", required=True)
    r.add_argument("--runs", type=int, default=10)
    r.add_argument("--readout", default="1")
    r.add_argument("--mode", default="talk")
    r.add_argument("--tz", default="+08:00")
    r.add_argument("--chunk-ms", type=int, default=100)
    r.add_argument("--fast", action="store_true", help="send the body at once instead of in real time")
    r.add_argument("--pause", type=float, default=1.0)
    r.add_argument("--json")
    for name in ("text", "call", "archive"):
        c = sub.add_parser(name)
        c.add_argument("--url", default="http://127.0.0.1:47300")
        c.add_argument("--card", required=True)
        c.add_argument("--key-file", required=True)
        if name == "text":
            c.add_argument("--text", required=True)
            c.add_argument("--readout", default="0")
            c.add_argument("--mode", default="talk")
            c.add_argument("--session", default="1")
            c.add_argument("--tz", default="+08:00")
        elif name == "call":
            c.add_argument("--method", default="GET")
            c.add_argument("--path", required=True)
            c.add_argument("--body")
        else:
            c.add_argument("--header", required=True)
            c.add_argument("--audio")
            c.add_argument("--chunked", action="store_true")
    a = ap.parse_args()
    {"synth": synth, "run": run, "text": text_turn, "call": call, "archive": archive}[a.cmd](a)


if __name__ == "__main__":
    main()
