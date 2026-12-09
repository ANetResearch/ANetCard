#!/usr/bin/env python3
"""Mock of the ANet Card portal HTTP API, for developing and testing firmware/main/www/index.html.

Run with the isolated interpreter so nothing from the working directory is imported:

    python3 -I tools/portal_mock.py --mode setup            # Wi-Fi setup, opens on the 网络 tab
    python3 -I tools/portal_mock.py --mode files --port 8081
    python3 -I tools/portal_mock.py --mode files --no-tf    # /api/info reports no TF card
    python3 -I tools/portal_mock.py --mode files --tf-removed  # info says present, /api/recordings answers 404 no_tf

Pages: serves the built firmware/main/www/index.html.gz and qr.js.gz with Content-Encoding: gzip, exactly as
the firmware does, when they exist and are not older than the sources; otherwise (or with --source) the sources.

Simulated connection outcomes for POST /api/wifi:
    password "wrongpass"  -> failed / wrong_password after 4 s
    ssid "Missing"        -> failed / not_found after 3 s
    ssid "Timeout"        -> failed / timeout after 8 s
    anything else         -> connected after 5 s; the card is unreachable from 1 s to 5 s while it retunes
                             its radio (--outage hang: requests stall until the link returns, like TCP
                             retransmission; --outage drop: the connection is closed without a reply).
"""

import argparse
import calendar
import json
import math
import os
import re
import struct
import sys
import threading
import time
import urllib.parse
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WWW = os.path.join(ROOT, "firmware", "main", "www")

SAMPLE_RATE = 16000
WAV_HEADER = 44
CSP = ("default-src 'none'; script-src 'self' 'unsafe-inline'; style-src 'unsafe-inline'; "
       "img-src 'self' blob: data:; media-src 'self'; connect-src 'self'; base-uri 'none'; form-action 'none'")


def ts(y, mo, d, h, mi):
    """Unix time for a China Standard Time (UTC+8) wall-clock time."""
    return calendar.timegm((y, mo, d, h, mi, 0)) - 8 * 3600


def wav_size(duration_s):
    return WAV_HEADER + duration_s * SAMPLE_RATE * 2


def long_transcript():
    speakers = ["主持人", "产品经理", "研发负责人", "测试负责人", "设计师"]
    lines = [
        "我们先回顾上周的发布情况，0.4.2 版本已经推送到镜像站点，整体反馈比较平稳。",
        "配网流程仍然是用户反馈最多的问题，主要集中在路由器只开启 5 GHz 频段的场景。",
        "新的配网页面会明确说明卡片只支持 2.4 GHz，并且提供导入手机分享码的方式。",
        "录音分析的排队时间需要再压缩一些，目前高峰期平均要等待六分钟左右。",
        "TF 卡容量告警的阈值建议设为百分之十，低于这个值时在卡片上提示用户整理录音。",
        "测试这边补充了弱信号和开放网络的用例，另外还需要覆盖信道切换导致的短暂断连。",
        "设计稿已经按照品牌规范调整，红色只用于主要操作和进度，状态颜色使用浅绿和琥珀色。",
        "下周三之前需要确认固件 0.5.0 的发布清单，并同步给运营和客服团队。",
        "标记功能的使用率比预期高，建议在详情页把标记做成可以直接跳转播放的按钮。",
        "关于文字稿下载，网络登录窗口无法保存文件，需要引导用户在浏览器中打开地址。",
        "好的，这一项由研发负责人跟进，周五前给出评估结果。",
        "还有一个问题是卡片时钟未同步时录音时间显示异常，页面上统一显示为时间未知。",
    ]
    out, t, i = [], 0, 0
    while sum(len(x) for x in out) < 36000:
        sp = speakers[i % len(speakers)]
        text = lines[(i * 7) % len(lines)]
        out.append("[%02d:%02d:%02d] %s：%s" % (t // 3600, t // 60 % 60, t % 60, sp, text))
        t += 11 + (i * 13) % 37
        i += 1
    return "\n".join(out)


def make_recordings():
    tx_long = long_transcript()
    return [
        {"id": "S000015", "started": ts(2026, 12, 7, 10, 0), "duration_s": 1834, "status": "done",
         "title": "产品周会",
         "summary": "回顾 0.4.2 发布情况；确认配网页面改版方案，明确仅支持 2.4 GHz；录音分析排队时间需压缩；"
                    "下周三前确认 0.5.0 发布清单。",
         "transcript": tx_long,
         "todos": [{"title": "确认固件 0.5.0 发布清单并同步运营与客服团队", "due": ts(2026, 12, 9, 18, 0)},
                   {"title": "评估录音分析排队时间的优化方案", "due": ts(2026, 12, 11, 17, 0)},
                   {"title": "补充信道切换断连的测试用例", "due": 0}],
         "marks": [123, 456, 1502]},
        {"id": "S000014", "started": 0, "duration_s": 312, "status": "queued", "title": "", "summary": "",
         "transcript": "", "todos": [], "marks": []},
        {"id": "S000013", "started": ts(2026, 12, 6, 16, 30), "duration_s": 2710, "status": "analyzing",
         "title": "客户需求访谈", "summary": "", "transcript": "", "todos": [], "marks": [600]},
        {"id": "S000012", "started": ts(2026, 12, 5, 14, 5), "duration_s": 945, "status": "failed",
         "title": "", "summary": "", "transcript": "", "todos": [], "marks": [30, 400]},
        {"id": "S000011", "started": ts(2026, 12, 4, 9, 40), "duration_s": 64, "status": "recorded",
         "title": "", "summary": "", "transcript": "", "todos": [], "marks": []},
        {"id": "S000010", "started": ts(2026, 12, 3, 11, 15), "duration_s": 1203, "status": "done",
         "title": "设计评审：配网页面",
         "summary": "确认配网页面的信息结构与文案语气；分享码导入流程保留截图方式。",
         "transcript": "[00:00:05] 设计师：今天评审配网页面的信息结构。\n[00:00:21] 产品经理：分享码导入保留截图方式。",
         "todos": [{"title": "输出配网页面最终稿", "due": ts(2026, 12, 8, 12, 0)}], "marks": []},
    ]


NETWORKS = [
    {"ssid": "Home", "rssi": -48, "secure": True, "channel": 6},
    {"ssid": "ANet-Guest", "rssi": -58, "secure": False, "channel": 1},
    {"ssid": "Office", "rssi": -66, "secure": True, "channel": 11},
    {"ssid": "Home", "rssi": -71, "secure": True, "channel": 1},
    {"ssid": "TP-LINK_8F2A", "rssi": -74, "secure": True, "channel": 1},
    {"ssid": "会议室-2.4G", "rssi": -77, "secure": True, "channel": 6},
    {"ssid": "Very-Long-Network-Name-For-Tests", "rssi": -81, "secure": True, "channel": 13},
    {"ssid": "CMCC-xQ7d", "rssi": -88, "secure": True, "channel": 6},
]


class Card:
    def __init__(self, args):
        self.args = args
        self.lock = threading.Lock()
        self.mode = args.mode
        self.saved = ["Home", "Office"]
        self.link = None if args.mode == "setup" else {"ssid": "Home", "rssi": -52, "ip": "192.168.1.23"}
        self.tf = not args.no_tf
        self.recs = [] if args.empty else make_recordings()
        self.conn = None  # dict(ssid, password, t0, outcome, at, reason)
        self.last = {"state": "connected" if self.link else "idle", "ssid": self.link["ssid"] if self.link else "",
                     "reason": "", "ip": self.link["ip"] if self.link else ""}
        self.done = False
        tone = []
        for i in range(SAMPLE_RATE):  # one second, repeated: a quiet two-tone signal
            v = 0.12 * math.sin(2 * math.pi * 330 * i / SAMPLE_RATE) + 0.06 * math.sin(2 * math.pi * 495 * i / SAMPLE_RATE)
            tone.append(int(v * 32767))
        self.tone = struct.pack("<%dh" % len(tone), *tone)

    def outage_until(self):
        """Monotonic time at which a simulated radio outage ends, or 0."""
        c = self.conn
        if not c or c["outcome"] != "connected":
            return 0
        now = time.monotonic()
        start, end = c["t0"] + 1.0, c["t0"] + 5.0
        return end if start <= now < end else 0

    def wifi_state(self):
        with self.lock:
            c = self.conn
            if c:
                if time.monotonic() >= c["at"]:
                    if c["outcome"] == "connected":
                        self.link = {"ssid": c["ssid"], "rssi": c["rssi"], "ip": "192.168.1.23"}
                        if c["ssid"] not in self.saved:
                            self.saved.append(c["ssid"])
                        self.last = {"state": "connected", "ssid": c["ssid"], "reason": "", "ip": "192.168.1.23"}
                        log("connected to %r; in setup mode the access point would close in about 15 s" % c["ssid"])
                    else:
                        self.last = {"state": "failed", "ssid": c["ssid"], "reason": c["outcome"], "ip": ""}
                    self.conn = None
                else:
                    return {"state": "connecting", "ssid": c["ssid"], "reason": "", "ip": ""}
            return dict(self.last)

    def info(self):
        self.wifi_state()
        with self.lock:
            free = 30436 - 300 - sum(r_bytes(r) for r in self.recs) // (1024 * 1024)
            return {"card": "B008", "name": "ANet Card B008", "version": "0.5.0", "battery": 87, "charging": False,
                    "mode": self.mode, "link": dict(self.link) if self.link else None, "saved": list(self.saved),
                    "tf": {"present": self.tf, "total_mb": 30436, "free_mb": free} if self.tf
                    else {"present": False, "total_mb": 0, "free_mb": 0}}


def r_bytes(r):
    return wav_size(r["duration_s"])


def item(r):
    return {"id": r["id"], "started": r["started"], "duration_s": r["duration_s"], "bytes": r_bytes(r),
            "status": r["status"], "title": r["title"], "summary": r["summary"][:200]}


def log(msg):
    sys.stderr.write("[mock] %s\n" % msg)
    sys.stderr.flush()


class Handler(BaseHTTPRequestHandler):
    server_version = "ANetCardMock/1.0"
    protocol_version = "HTTP/1.1"
    card = None  # set in main()
    pages = {}

    def log_message(self, fmt, *a):
        if self.card.args.verbose:
            log("%s %s" % (self.address_string(), fmt % a))

    # ----- responses -----
    def send_json(self, code, obj, extra=None):
        body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def fail(self, code, err, msg):
        self.send_json(code, {"error": err, "message": msg})

    def read_json(self):
        n = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(n) if n else b""
        if not raw:
            return {}
        return json.loads(raw.decode("utf-8"))

    def gate(self):
        """Apply the simulated outage. Returns False when the request must get no reply."""
        until = self.card.outage_until()
        if not until:
            return True
        if self.card.args.outage == "drop":
            time.sleep(min(0.8, max(0.0, until - time.monotonic())))
            self.close_connection = True
            log("outage: dropped %s %s" % (self.command, self.path))
            return False
        wait = max(0.0, until - time.monotonic())
        log("outage: holding %s %s for %.1f s" % (self.command, self.path, wait))
        time.sleep(wait)
        return True

    # ----- routing -----
    def do_GET(self):
        self.route("GET")

    def do_HEAD(self):
        self.route("GET")

    def do_POST(self):
        self.route("POST")

    def do_DELETE(self):
        self.route("DELETE")

    def route(self, method):
        u = urllib.parse.urlsplit(self.path)
        path = u.path
        try:
            if path.startswith("/api/") or path.startswith("/rec/"):
                if not self.gate():
                    return
            if method == "GET" and path in ("/", "/index.html"):
                return self.page("index.html", "text/html; charset=utf-8")
            if method == "GET" and path == "/qr.js":
                return self.page("qr.js", "application/javascript; charset=utf-8")
            if path == "/api/info" and method == "GET":
                return self.send_json(200, self.card.info())
            if path == "/api/scan" and method == "GET":
                return self.api_scan()
            if path == "/api/wifi":
                return self.api_wifi(method, u)
            if path == "/api/done" and method == "POST":
                self.card.done = True
                log("POST /api/done: the card would close its access point now")
                return self.send_json(200, {})
            if path == "/api/recordings" and method == "GET":
                return self.api_list()
            m = re.fullmatch(r"/api/recordings/([A-Za-z0-9_-]{1,32})", path)
            if m:
                return self.api_rec(method, m.group(1))
            m = re.fullmatch(r"/rec/([A-Za-z0-9_-]{1,32})\.(wav|txt)", path)
            if m and method == "GET":
                return self.rec_file(m.group(1), m.group(2))
            if path.startswith("/api/"):
                return self.fail(404, "not_found", "接口不存在")
            if method == "GET":
                # Captive-portal probes and any other path: redirect to the portal page.
                self.send_response(302)
                self.send_header("Location", "/")
                self.send_header("Cache-Control", "no-store")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            return self.fail(405, "method_not_allowed", "不支持该请求方法")
        except (BrokenPipeError, ConnectionResetError):
            return

    def page(self, name, ctype):
        gz, data = self.pages[name]
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        if gz:
            self.send_header("Content-Encoding", "gzip")
        self.send_header("Cache-Control", "no-cache")
        self.send_header("X-Content-Type-Options", "nosniff")
        if name == "index.html":
            self.send_header("Content-Security-Policy", CSP)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(data)

    def api_scan(self):
        if self.card.wifi_state()["state"] == "connecting":
            return self.fail(503, "busy", "卡片正在连接网络，请稍后再试")
        time.sleep(self.card.args.scan_delay)
        return self.send_json(200, {"networks": sorted(NETWORKS, key=lambda n: -n["rssi"])})

    def api_wifi(self, method, u):
        card = self.card
        if method == "GET":
            return self.send_json(200, card.wifi_state())
        if method == "POST":
            try:
                body = self.read_json()
            except (ValueError, UnicodeDecodeError):
                return self.fail(400, "bad_json", "请求格式错误")
            ssid, pw = body.get("ssid"), body.get("password", "")
            if not isinstance(ssid, str) or not isinstance(pw, str):
                return self.fail(400, "bad_request", "缺少网络名称或密码")
            if not 1 <= len(ssid.encode("utf-8")) <= 32:
                return self.fail(400, "bad_ssid", "网络名称长度应为 1 至 32 字节")
            pl = len(pw.encode("utf-8"))
            if pl and not 8 <= pl <= 63:
                return self.fail(400, "bad_password", "密码长度应为 8 至 63 个字符")
            if card.wifi_state()["state"] == "connecting":
                return self.fail(503, "busy", "卡片正在连接网络，请稍后再试")
            now = time.monotonic()
            net = next((n for n in NETWORKS if n["ssid"] == ssid), None)
            if pw == "wrongpass":
                outcome, at = "wrong_password", now + 4
            elif ssid == "Missing":
                outcome, at = "not_found", now + 3
            elif ssid == "Timeout":
                outcome, at = "timeout", now + 8
            else:
                outcome, at = "connected", now + 5
            with card.lock:
                card.conn = {"ssid": ssid, "t0": now, "at": at, "outcome": outcome, "rssi": net["rssi"] if net else -60}
            log("POST /api/wifi ssid=%r -> %s in %.0f s" % (ssid, outcome, at - now))
            return self.send_json(202, {"state": "connecting"})
        if method == "DELETE":
            ssid = urllib.parse.parse_qs(u.query, keep_blank_values=True).get("ssid", [None])[0]
            with card.lock:
                if ssid is None or ssid not in card.saved:
                    return self.fail(404, "not_found", "未找到该网络")
                card.saved.remove(ssid)
                saved = list(card.saved)
            return self.send_json(200, {"saved": saved})
        return self.fail(405, "method_not_allowed", "不支持该请求方法")

    def find(self, rid):
        return next((r for r in self.card.recs if r["id"] == rid), None)

    def api_list(self):
        if not self.card.tf or self.card.args.tf_removed:
            return self.fail(404, "no_tf", "未检测到 TF 卡")
        return self.send_json(200, {"items": [item(r) for r in self.card.recs]})

    def api_rec(self, method, rid):
        if not self.card.tf or self.card.args.tf_removed:
            return self.fail(404, "no_tf", "未检测到 TF 卡")
        r = self.find(rid)
        if not r:
            return self.fail(404, "not_found", "该录音不存在或已被删除")
        if method == "GET":
            full = item(r)
            full.update({"transcript": r["transcript"], "summary": r["summary"], "todos": r["todos"], "marks": r["marks"]})
            return self.send_json(200, full)
        if method == "DELETE":
            with self.card.lock:
                self.card.recs = [x for x in self.card.recs if x["id"] != rid]
            log("deleted %s" % rid)
            return self.send_json(200, {})
        return self.fail(405, "method_not_allowed", "不支持该请求方法")

    def rec_file(self, rid, ext):
        r = self.find(rid) if self.card.tf else None
        if not r:
            return self.fail(404, "not_found", "该录音不存在或已被删除")
        if ext == "txt":
            body = r["transcript"].encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            if self.command != "HEAD":
                self.wfile.write(body)
            return
        total = r_bytes(r)
        start, end, code = 0, total - 1, 200
        rng = self.headers.get("Range")
        if rng:
            m = re.fullmatch(r"bytes=(\d*)-(\d*)", rng.strip())
            if not m or (not m.group(1) and not m.group(2)):
                return self.range_error(total)
            if m.group(1):
                start = int(m.group(1))
                end = int(m.group(2)) if m.group(2) else total - 1
            else:
                start = max(0, total - int(m.group(2)))
            end = min(end, total - 1)
            if start > end or start >= total:
                return self.range_error(total)
            code = 206
        self.send_response(code)
        self.send_header("Content-Type", "audio/wav")
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(end - start + 1))
        if code == 206:
            self.send_header("Content-Range", "bytes %d-%d/%d" % (start, end, total))
        self.end_headers()
        if self.command == "HEAD":
            return
        self.stream_wav(r["duration_s"], start, end)

    def range_error(self, total):
        self.send_response(416)
        self.send_header("Content-Range", "bytes */%d" % total)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def stream_wav(self, duration_s, start, end):
        data_len = duration_s * SAMPLE_RATE * 2
        header = (b"RIFF" + struct.pack("<I", 36 + data_len) + b"WAVEfmt " +
                  struct.pack("<IHHIIHH", 16, 1, 1, SAMPLE_RATE, SAMPLE_RATE * 2, 2, 16) +
                  b"data" + struct.pack("<I", data_len))
        tone, tl = self.card.tone, len(self.card.tone)
        pos = start
        while pos <= end:
            if pos < WAV_HEADER:
                chunk = header[pos:min(WAV_HEADER, end + 1)]
            else:
                off = (pos - WAV_HEADER) % tl
                n = min(end + 1 - pos, tl - off, 65536)
                chunk = tone[off:off + n]
            self.wfile.write(chunk)
            pos += len(chunk)


def load_pages(source_only):
    pages = {}
    for name in ("index.html", "qr.js"):
        src = os.path.join(WWW, name)
        gz = src + ".gz"
        use_gz = (not source_only and os.path.exists(gz) and os.path.exists(src)
                  and os.path.getmtime(gz) >= os.path.getmtime(src))
        if not source_only and os.path.exists(gz) and not use_gz:
            log("%s.gz is older than %s; serving the source (run tools/make_portal.py)" % (name, name))
        with open(gz if use_gz else src, "rb") as f:
            pages[name] = (use_gz, f.read())
        log("serving %s from %s" % (name, os.path.relpath(gz if use_gz else src, ROOT)))
    return pages


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--mode", choices=("setup", "files"), default="setup")
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--no-tf", action="store_true", help="report no TF card in /api/info")
    ap.add_argument("--tf-removed", action="store_true", help="report a TF card in /api/info but answer 404 no_tf")
    ap.add_argument("--empty", action="store_true", help="start with no recordings")
    ap.add_argument("--outage", choices=("hang", "drop"), default="hang")
    ap.add_argument("--scan-delay", type=float, default=2.5)
    ap.add_argument("--source", action="store_true", help="serve the unbuilt sources instead of the .gz files")
    ap.add_argument("--verbose", action="store_true")
    args = ap.parse_args()
    Handler.card = Card(args)
    Handler.pages = load_pages(args.source)
    srv = ThreadingHTTPServer((args.host, args.port), Handler)
    srv.daemon_threads = True
    log("ANet Card mock (%s mode%s) on http://%s:%d/" % (args.mode, ", no TF card" if args.no_tf else "", args.host, args.port))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
