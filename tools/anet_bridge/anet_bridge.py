#!/usr/bin/env python3
"""ANet Card bridge: lets enrolled cards use the local A2A endpoint of an ANet node.

The ANet daemon serves the A2A protocol on a loopback address with a bearer
token of its own (modules/a2a in the data directory). That interface only
sends tasks as a requester; it cannot change the node, read its keys or pay
beyond the agent tier. A card cannot reach a loopback address, and the token
must not leave the machine, so this bridge listens on the network, checks
that each request was signed by an enrolled card, and forwards it unchanged
to the local endpoint with the local token.

Request signing (the card's secret never travels):

    X-ANet-Card:  card id (e.g. AA74)
    X-ANet-Time:  unix seconds
    X-ANet-Nonce: 16 to 64 hex digits, never reused
    X-ANet-Sign:  hex HMAC-SHA256(secret, "ANETCARD-HMAC-SHA256\\n" method "\\n" path
                  "\\n" time "\\n" nonce "\\n" content_length)

Only GET/POST below /a2a/v1/agents are forwarded. /healthz is open;
/v1/whoami (signed) reports the node behind the bridge. A refused signature
answers 401 with the bridge's clock in X-ANet-Time so a card can correct its
own.

Usage:
    anet_bridge.py enroll CARD          create a secret for a card (prints the file to load over serial)
    anet_bridge.py revoke CARD
    anet_bridge.py list
    anet_bridge.py call CARD SKILL ARGS [--url URL]   test a capability call signed as CARD
    anet_bridge.py serve [--listen 0.0.0.0:47300] [--anet-data ~/.anet]

Configuration: ~/.config/anetcard/bridge.json (mode 600). Card secrets are
also written to ~/.config/anetcard/cards/CARD.key (mode 600) for loading with
the card console command "anet key @<file>".
"""
from __future__ import annotations

import argparse
import hashlib
import hmac
import http.client
import json
import os
import re
import secrets
import shutil
import subprocess
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

CONFIG_DIR = Path(os.environ.get("ANETCARD_CONFIG", "~/.config/anetcard")).expanduser()
CONFIG = CONFIG_DIR / "bridge.json"
DEFAULT_LISTEN = "0.0.0.0:47300"
SIGN_PREFIX = "ANETCARD-HMAC-SHA256"
CLOCK_WINDOW_S = 300
MAX_BODY = 64 * 1024 * 1024
MAX_CONCURRENT_PER_CARD = 4
FORWARD_HEADERS = ("Content-Type", "Accept", "A2A-Version", "A2A-Extensions")
CARD_ID = re.compile(r"^[A-Za-z0-9_-]{1,32}$")
NONCE = re.compile(r"^[0-9a-fA-F]{16,64}$")
PATH_OK = re.compile(r"^/a2a/v1/agents(/[A-Za-z0-9._:/-]*)?(\?[A-Za-z0-9._~%&=+,-]*)?$")


def log(msg: str) -> None:
    print(time.strftime("%Y-%m-%d %H:%M:%S ") + msg, flush=True)


# ------------------------------------------------------------------ config --

def load_config() -> dict:
    if not CONFIG.exists():
        return {"cards": {}}
    return json.loads(CONFIG.read_text())


def save_config(cfg: dict) -> None:
    CONFIG_DIR.mkdir(parents=True, exist_ok=True, mode=0o700)
    tmp = CONFIG.with_suffix(".tmp")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        json.dump(cfg, f, indent=2, sort_keys=True)
    os.replace(tmp, CONFIG)


def cmd_enroll(card: str) -> None:
    if not CARD_ID.match(card):
        sys.exit("card id: letters, digits, '-' or '_', at most 32")
    cfg = load_config()
    key = secrets.token_hex(32)
    cfg["cards"][card.upper()] = {"key": key, "enrolled": time.strftime("%Y-%m-%dT%H:%M:%S%z")}
    save_config(cfg)
    cards = CONFIG_DIR / "cards"
    cards.mkdir(exist_ok=True, mode=0o700)
    path = cards / f"{card.upper()}.key"
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write(key + "\n")
    print(f"enrolled {card.upper()}; load the secret on the card with: anet key @{path}")


def cmd_revoke(card: str) -> None:
    cfg = load_config()
    if cfg["cards"].pop(card.upper(), None) is None:
        sys.exit(f"{card.upper()} is not enrolled")
    save_config(cfg)
    (CONFIG_DIR / "cards" / f"{card.upper()}.key").unlink(missing_ok=True)
    print(f"revoked {card.upper()}")


def cmd_list() -> None:
    for card, entry in sorted(load_config()["cards"].items()):
        print(f"{card}  enrolled {entry.get('enrolled', '?')}")


# ------------------------------------------------------------------- node --

class Node:
    """The local A2A endpoint of the ANet daemon; address and token are re-read so rotations apply at once."""

    def __init__(self, data_dir: Path):
        self.state = data_dir / "modules" / "a2a"
        self._status: tuple[float, dict] = (0.0, {})
        self._lock = threading.Lock()

    def endpoint(self) -> tuple[str, int, str]:
        addr = (self.state / "a2a_addr.txt").read_text().strip()
        token = (self.state / "a2a_token.txt").read_text().strip()
        host, port = addr.rsplit(":", 1)
        if host not in ("127.0.0.1", "localhost", "[::1]"):
            raise RuntimeError("the local A2A address is not a loopback address")
        return host.strip("[]"), int(port), token

    def status(self) -> dict:
        with self._lock:
            at, cached = self._status
            if time.time() - at < 30 and cached:
                return cached
            anet = shutil.which("anet") or str(Path("~/.local/bin/anet").expanduser())
            info: dict = {}
            try:
                out = subprocess.run([anet, "status", "--json"], capture_output=True, text=True, timeout=15).stdout
                d = json.loads(out)
                hub = d.get("hub") or {}
                info = {
                    "aid": d.get("aid"),
                    "name": d.get("name"),
                    "hub": hub.get("url") or d.get("hub_url"),
                    "hub_state": hub.get("state"),
                    "version": d.get("version"),
                }
            except Exception as e:  # noqa: BLE001 - reported to the card as text
                info = {"error": f"anet status: {e}"}
            self._status = (time.time(), info)
            return info


# ------------------------------------------------------------------ server --

class Bridge(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, listen: tuple[str, int], node: Node):
        super().__init__(listen, Handler)
        self.node = node
        self.nonces: dict[str, float] = {}
        self.active: dict[str, int] = {}
        self.lock = threading.Lock()

    def cards(self) -> dict:
        return load_config()["cards"]


class Handler(BaseHTTPRequestHandler):
    server: Bridge
    protocol_version = "HTTP/1.0"  # close-delimited bodies stream server-sent events without chunking
    server_version = "anetcard-bridge/1"

    def log_message(self, fmt: str, *args) -> None:  # the bridge logs its own lines
        pass

    def reply(self, status: int, obj: dict, extra: dict | None = None) -> None:
        body = json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("X-ANet-Time", str(int(time.time())))
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def authenticate(self, length: int) -> str | None:
        h = self.headers
        card = (h.get("X-ANet-Card") or "").upper()
        ts, nonce, sign = h.get("X-ANet-Time") or "", h.get("X-ANet-Nonce") or "", (h.get("X-ANet-Sign") or "").lower()
        entry = self.server.cards().get(card) if CARD_ID.match(card) else None
        why = None
        if entry is None:
            why = "card not enrolled"
        elif not ts.isdigit() or abs(int(ts) - time.time()) > CLOCK_WINDOW_S:
            why = "clock"
        elif not NONCE.match(nonce):
            why = "nonce"
        else:
            msg = "\n".join((SIGN_PREFIX, self.command, self.path, ts, nonce.lower(), str(length)))
            want = hmac.new(bytes.fromhex(entry["key"]), msg.encode(), hashlib.sha256).hexdigest()
            if not hmac.compare_digest(want, sign):
                why = "signature"
        if why is None:
            with self.server.lock:
                now = time.time()
                for k in [k for k, exp in self.server.nonces.items() if exp < now]:
                    del self.server.nonces[k]
                key = card + ":" + nonce.lower()
                if key in self.server.nonces:
                    why = "nonce reused"
                else:
                    self.server.nonces[key] = now + 2 * CLOCK_WINDOW_S
        if why is not None:
            log(f"refused card={card or '-'} path={self.path[:60]} why={why} from={self.client_address[0]}")
            self.reply(401, {"error": "unauthorized", "reason": why, "time": int(time.time())})
            return None
        return card

    def handle_any(self) -> None:
        t0 = time.time()
        if self.path == "/healthz":
            self.reply(200, {"ok": True, "service": "anetcard-bridge"})
            return
        if self.headers.get("Transfer-Encoding"):
            self.reply(411, {"error": "length required"})
            return
        try:
            length = int(self.headers.get("Content-Length") or 0)
        except ValueError:
            length = -1
        if length < 0 or length > MAX_BODY:
            self.reply(413, {"error": "body size"})
            return
        if self.path != "/v1/whoami" and not PATH_OK.match(self.path):
            self.reply(404, {"error": "not found"})
            return
        card = self.authenticate(length)
        if card is None:
            return
        if self.path == "/v1/whoami":
            self.reply(200, {"card": card, "node": self.server.node.status()})
            log(f"card={card} whoami")
            return
        with self.server.lock:
            if self.server.active.get(card, 0) >= MAX_CONCURRENT_PER_CARD:
                busy = True
            else:
                busy = False
                self.server.active[card] = self.server.active.get(card, 0) + 1
        if busy:
            self.reply(429, {"error": "too many concurrent requests"})
            return
        status, sent = 0, 0
        try:
            status, sent = self.forward(length)
        finally:
            with self.server.lock:
                self.server.active[card] -= 1
            short = re.sub(r"bafy[a-z0-9]{50,}", lambda m: m.group(0)[:10] + "…", self.path)
            log(f"card={card} {self.command} {short} in={length} status={status} out={sent} ms={int((time.time() - t0) * 1000)}")

    def forward(self, length: int) -> tuple[int, int]:
        try:
            host, port, token = self.server.node.endpoint()
        except Exception as e:  # noqa: BLE001
            self.reply(502, {"error": "node unavailable", "reason": str(e)})
            return 502, 0
        up = http.client.HTTPConnection(host, port, timeout=330)
        try:
            up.putrequest(self.command, self.path, skip_host=True, skip_accept_encoding=True)
            up.putheader("Host", f"{host}:{port}")
            up.putheader("Authorization", f"Bearer {token}")
            for name in FORWARD_HEADERS:
                if self.headers.get(name):
                    up.putheader(name, self.headers[name])
            up.putheader("Content-Length", str(length))
            up.endheaders()
            left = length
            while left > 0:
                chunk = self.rfile.read(min(65536, left))
                if not chunk:
                    raise ConnectionError("card closed the request early")
                up.send(chunk)
                left -= len(chunk)
            resp = up.getresponse()
        except Exception as e:  # noqa: BLE001
            up.close()
            self.reply(502, {"error": "node unavailable", "reason": str(e)})
            return 502, 0
        self.send_response(resp.status)
        for name in ("Content-Type", "Content-Length", "Cache-Control"):
            if resp.getheader(name):
                self.send_header(name, resp.getheader(name))
        self.send_header("X-ANet-Time", str(int(time.time())))
        self.end_headers()
        sent = 0
        stream = (resp.getheader("Content-Type") or "").startswith("text/event-stream")
        try:
            while True:
                chunk = resp.read1(8192) if stream else resp.read(65536)
                if not chunk:
                    break
                self.wfile.write(chunk)
                if stream:
                    self.wfile.flush()
                sent += len(chunk)
        except (BrokenPipeError, ConnectionResetError):
            pass
        finally:
            up.close()
        return resp.status, sent

    do_GET = handle_any
    do_POST = handle_any


def signed_request(url: str, card: str, method: str, path: str, body: bytes) -> tuple[int, bytes]:
    """One request signed as an enrolled card (for testing a bridge from a shell)."""
    key = bytes.fromhex(load_config()["cards"][card.upper()]["key"])
    ts, nonce = str(int(time.time())), secrets.token_hex(16)
    msg = "\n".join((SIGN_PREFIX, method, path, ts, nonce, str(len(body))))
    sign = hmac.new(key, msg.encode(), hashlib.sha256).hexdigest()
    host = url.split("//", 1)[1].rstrip("/")
    conn = http.client.HTTPConnection(host, timeout=120)
    headers = {"X-ANet-Card": card.upper(), "X-ANet-Time": ts, "X-ANet-Nonce": nonce, "X-ANet-Sign": sign,
               "Content-Type": "application/json", "A2A-Version": "1.0"}
    conn.request(method, path, body=body, headers=headers)
    resp = conn.getresponse()
    return resp.status, resp.read()


def cmd_call(url: str, card: str, skill: str, args: str) -> None:
    status, data = signed_request(url, card, "GET", "/a2a/v1/agents?skill=" + skill, b"")
    agents = json.loads(data).get("agents", []) if status == 200 else []
    if not agents:
        sys.exit(f"no provider of {skill} (status {status}: {data[:200]!r})")
    for agent in agents:
        body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": "SendMessage", "params": {
            "message": {"role": "ROLE_USER", "messageId": "bridge-" + secrets.token_hex(8),
                        "parts": [{"data": {"skill": skill, "args": json.loads(args)}}]},
            "configuration": {"historyLength": 0}}}).encode()
        t0 = time.time()
        status, data = signed_request(url, card, "POST", f"/a2a/v1/agents/{agent['aid']}/jsonrpc", body)
        ms = int((time.time() - t0) * 1000)
        task = (json.loads(data).get("result") or {}).get("task") or {} if status == 200 else {}
        state = (task.get("status") or {}).get("state")
        print(f"{agent.get('name')}: status={status} state={state} ms={ms}")
        for art in task.get("artifacts", []):
            for part in art.get("parts", []):
                d = part.get("data") or {}
                print(" ", (d.get("evidence") or {}).get("observed_state") or json.dumps(d, ensure_ascii=False)[:400])
        if state == "TASK_STATE_COMPLETED":
            return
    sys.exit("no provider completed the call")


def cmd_serve(listen: str, data_dir: str) -> None:
    host, port = listen.rsplit(":", 1)
    node = Node(Path(data_dir).expanduser())
    node.endpoint()  # fail early when the daemon has no local A2A endpoint
    server = Bridge((host, int(port)), node)
    log(f"anetcard bridge on {listen}, node endpoint {node.endpoint()[0]}:{node.endpoint()[1]}, "
        f"{len(server.cards())} card(s) enrolled")
    server.serve_forever()


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    e = sub.add_parser("enroll")
    e.add_argument("card")
    r = sub.add_parser("revoke")
    r.add_argument("card")
    sub.add_parser("list")
    c = sub.add_parser("call", help="call a capability as an enrolled card, through a running bridge")
    c.add_argument("card")
    c.add_argument("skill")
    c.add_argument("args", help="JSON object")
    c.add_argument("--url", default="http://127.0.0.1:47300")
    s = sub.add_parser("serve")
    s.add_argument("--listen", default=DEFAULT_LISTEN)
    s.add_argument("--anet-data", default=os.environ.get("ANET_DATA_DIR", "~/.anet"))
    a = p.parse_args()
    if a.cmd == "enroll":
        cmd_enroll(a.card)
    elif a.cmd == "revoke":
        cmd_revoke(a.card)
    elif a.cmd == "list":
        cmd_list()
    elif a.cmd == "call":
        cmd_call(a.url, a.card, a.skill, a.args)
    else:
        cmd_serve(a.listen, a.anet_data)


if __name__ == "__main__":
    main()
