#!/usr/bin/env python3
"""Build the compressed portal files that the firmware embeds and serves with Content-Encoding: gzip.

    python3 -I tools/make_portal.py            # writes firmware/main/www/index.html.gz and qr.js.gz
    python3 -I tools/make_portal.py --check    # exits 1 when the .gz files are not up to date

index.html is lightly minified first; the steps are deliberately conservative:
  * HTML: comments are removed; whitespace that contains a line break is removed between two tags and
    reduced to one space elsewhere (the page never relies on a line break between inline elements).
  * CSS: comments are removed and whitespace is collapsed outside string literals.
  * JS: indentation, blank lines and lines that consist only of a // comment are removed. Line breaks are
    kept, so automatic semicolon insertion is unaffected. If any line contains an odd number of backticks
    or ends with a backslash (a string that could span lines), the script is left unchanged.
qr.js (vendored jsQR, already minified) is compressed as is. Output is deterministic: gzip level 9, mtime 0,
no file name in the header. Standard library only.
"""

import argparse
import gzip
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WWW = os.path.join(ROOT, "firmware", "main", "www")
INDEX_GZ_BUDGET = 40 * 1024


def min_css(css):
    parts, i, n, text = [], 0, len(css), []

    def flush():
        if text:
            t = re.sub(r"\s+", " ", "".join(text))
            t = re.sub(r"\s*([{};,>])\s*", r"\1", t)
            t = re.sub(r":\s+", ":", t)
            parts.append(t)
            text.clear()

    while i < n:
        c = css[i]
        if c in "\"'":
            j = i + 1
            while j < n and css[j] != c:
                j += 2 if css[j] == "\\" else 1
            if j >= n:
                raise ValueError("unterminated string in CSS")
            flush()
            parts.append(css[i:j + 1])
            i = j + 1
        elif css.startswith("/*", i):
            j = css.find("*/", i + 2)
            if j < 0:
                raise ValueError("unterminated comment in CSS")
            text.append(" ")
            i = j + 2
        else:
            text.append(c)
            i += 1
    flush()
    return "".join(parts).replace(";}", "}").strip()


def min_js(js):
    lines = js.split("\n")
    if any(line.count("`") % 2 or line.rstrip().endswith("\\") for line in lines):
        sys.stderr.write("make_portal: script left unminified (multi-line string literal)\n")
        return js
    out = []
    for line in lines:
        s = line.strip()
        if not s or s.startswith("//"):
            continue
        out.append(s)
    return "\n" + "\n".join(out) + "\n"


def min_html(html):
    blocks = []

    def keep(m):
        open_tag, body, close_tag = m.group(1), m.group(2), m.group(3)
        tag = open_tag[1:].split(None, 1)[0].rstrip(">").lower()
        if tag == "style":
            body = min_css(body)
        elif tag == "script" and "src=" not in open_tag:
            body = min_js(body)
        blocks.append(open_tag + body + close_tag)
        return "\x00%d\x00" % (len(blocks) - 1)

    if re.search(r"<(pre|textarea)\b", html, re.I):
        raise ValueError("index.html contains <pre> or <textarea>; extend the minifier before using them")
    html = re.sub(r"(<(?:script|style)\b[^>]*>)(.*?)(</(?:script|style)>)", keep, html, flags=re.S | re.I)
    html = re.sub(r"<!--(?!\[).*?-->", "", html, flags=re.S)
    html = re.sub(r">[ \t]*\n\s*<", "><", html)
    html = re.sub(r"[ \t]*\n\s*", " ", html)
    html = re.sub(r"\x00(\d+)\x00", lambda m: blocks[int(m.group(1))], html)
    return html.strip() + "\n"


def gz(data):
    return gzip.compress(data, compresslevel=9, mtime=0)


def main():
    ap = argparse.ArgumentParser(description="Build firmware/main/www/*.gz for the card's portal.")
    ap.add_argument("--check", action="store_true", help="verify that the .gz files are up to date; write nothing")
    ap.add_argument("--min-out", metavar="PATH", help="also write the minified index.html to PATH (for inspection)")
    args = ap.parse_args()

    with open(os.path.join(WWW, "index.html"), "rb") as f:
        index_raw = f.read()
    with open(os.path.join(WWW, "qr.js"), "rb") as f:
        qr_raw = f.read()
    index_min = min_html(index_raw.decode("utf-8")).encode("utf-8")
    for needle in (b"</script>", b"</style>", b"</html>"):
        if needle not in index_min:
            sys.exit("make_portal: minified index.html lost %r" % needle)
    if args.min_out:
        with open(args.min_out, "wb") as f:
            f.write(index_min)

    outputs = {"index.html.gz": gz(index_min), "qr.js.gz": gz(qr_raw)}
    stale = []
    for name, data in outputs.items():
        path = os.path.join(WWW, name)
        current = open(path, "rb").read() if os.path.exists(path) else None
        if current != data:
            stale.append(name)
            if not args.check:
                with open(path, "wb") as f:
                    f.write(data)

    print("index.html  %7d bytes raw  %7d minified  %6d gzip" % (len(index_raw), len(index_min), len(outputs["index.html.gz"])))
    print("qr.js       %7d bytes raw  %7s           %6d gzip" % (len(qr_raw), "", len(outputs["qr.js.gz"])))
    if len(outputs["index.html.gz"]) > INDEX_GZ_BUDGET:
        print("warning: index.html.gz exceeds the %d-byte budget" % INDEX_GZ_BUDGET)
    if args.check:
        if stale:
            print("out of date: " + ", ".join(stale))
            return 1
        print("up to date")
    else:
        print(("wrote " + ", ".join(stale)) if stale else "unchanged")
    return 0


if __name__ == "__main__":
    sys.exit(main())
