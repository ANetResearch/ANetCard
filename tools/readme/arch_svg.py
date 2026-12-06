#!/usr/bin/env python3
"""Architecture diagram for the README: tools/readme/arch_svg.py writes assets/readme/architecture*.svg (English and Chinese). Facts: docs/card-protocol.rst, docs/anet-local.rst, docs/ota.rst."""
from html import escape

L = {
 "en": dict(
  title="ANet Card architecture",
  hub="ANet hub", hub_sub="hub.agentnetwork.org.cn",
  hub_r1="Directory · mailbox relay · sealed tasks", hub_r2="Other ANet nodes and capability providers",
  card="ANet Card", card_sub="ESP32-C6 · ESP-IDF 6.1",
  card_l=["Voice · messages · contacts", "anetlite light node · own AID", "Signed A/B OTA with rollback", "NVS + store: settings, identity"],
  local="ANet Local", local_sub="macOS menu-bar app on the user's Mac",
  local_l=["Card gateway · port 47300", "voice.turn/1 · llm.chat/1 · …", "State sync · firmware mirror", "anet daemon (ANet node)"],
  peer="Contact's ANet Card", peer_l=["Added in person", "Four-digit code check"],
  browser="Desktop Chrome / Edge", browser_l=["Web flasher · Web Serial"],
  pages="GitHub Pages", pages_l=["Web update source · ota.json", "Web flasher · flash.html"],
  e_card_hub="HTTPS · sealed tasks", e_peer_hub="sealed messages · signed receipts",
  e_local_hub="ANet node · tasks via hub", e_lan1="LAN · signed HTTP", e_lan2="pairing · sync · voice",
  e_pages_local="update check every 6 h", e_pages_card="OTA fallback · HTTPS", e_usb="USB · Web Serial",
  legend=["ANet traffic, sealed end to end", "Local network", "Updates and flashing"],
 ),
 "zh": dict(
  title="ANet Card 架构",
  hub="ANet hub", hub_sub="hub.agentnetwork.org.cn",
  hub_r1="目录 · 信箱中继 · 密封任务", hub_r2="其他 ANet 节点与能力提供者",
  card="ANet Card", card_sub="ESP32-C6 · ESP-IDF 6.1",
  card_l=["语音 · 消息 · 联系人", "anetlite 轻量节点 · 自有 AID", "签名 A/B 网络更新与回滚", "NVS 与 store：设置、身份"],
  local="ANet Local", local_sub="用户 Mac 上的菜单栏应用",
  local_l=["卡片网关 · 端口 47300", "voice.turn/1 · llm.chat/1 · …", "状态同步 · 固件镜像", "anet 守护进程（ANet 节点）"],
  peer="联系人的 ANet Card", peer_l=["当面添加", "四位码，双方确认"],
  browser="桌面版 Chrome / Edge", browser_l=["网页刷写 · Web Serial"],
  pages="GitHub Pages", pages_l=["网页更新源 · ota.json", "网页刷写 · flash.html"],
  e_card_hub="HTTPS · 密封任务", e_peer_hub="密封消息 · 签名回执",
  e_local_hub="ANet 节点 · 经 hub 收发任务", e_lan1="局域网 · 签名 HTTP", e_lan2="配对 · 同步 · 语音",
  e_pages_local="每 6 小时检查更新", e_pages_card="网络更新后备 · HTTPS", e_usb="USB · Web Serial",
  legend=["ANet 通信，端到端密封", "局域网", "更新与刷写"],
 ),
}

BG, PANEL, LINE, LINE2, TEXT, MUTED, FAINT, RED = "#0D0D0F", "#121418", "#2A2E35", "#3A3F47", "#FFFFFF", "#A1A5AA", "#6F747A", "#E93024"
SANS = "-apple-system, BlinkMacSystemFont, 'Segoe UI', Helvetica, Arial, 'PingFang SC', 'Hiragino Sans GB', 'Noto Sans SC', 'Microsoft YaHei', sans-serif"
MONO = "ui-monospace, SFMono-Regular, Menlo, Consolas, 'Liberation Mono', monospace"


def t(x, y, s, size=13, fill=MUTED, weight=400, anchor="start", mono=False):
    fam = MONO if mono else SANS
    return (f'<text x="{x}" y="{y}" font-family="{fam}" font-size="{size}" font-weight="{weight}" fill="{fill}" '
            f'text-anchor="{anchor}">{escape(s)}</text>')


def box(x, y, w, h, title, sub=None, lines=(), accent=False):
    out = [f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="10" fill="{PANEL}" stroke="{RED if accent else LINE2}" stroke-width="{1.5 if accent else 1}"/>']
    out.append(t(x + 18, y + 30, title, 17, TEXT, 700))
    yy = y + 30
    if sub:
        yy += 20
        out.append(t(x + 18, yy, sub, 12, FAINT))
    yy += 8
    for line in lines:
        yy += 22
        out.append(f'<rect x="{x + 18}" y="{yy - 8}" width="5" height="5" fill="{RED if accent else LINE2}"/>')
        out.append(t(x + 32, yy - 1, line, 13, MUTED, mono=line.startswith("voice.turn")))
    return "\n".join(out)


def arrow_defs():
    return (f'<defs><marker id="aw" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">'
            f'<path d="M0 0L10 5L0 10z" fill="{MUTED}"/></marker>'
            f'<marker id="ar" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">'
            f'<path d="M0 0L10 5L0 10z" fill="{RED}"/></marker></defs>')


def path(d, kind):
    if kind == "red":
        return f'<path d="{d}" fill="none" stroke="{RED}" stroke-width="2" marker-start="url(#ar)" marker-end="url(#ar)"/>'
    if kind == "lan":
        return f'<path d="{d}" fill="none" stroke="{MUTED}" stroke-width="1.6" marker-start="url(#aw)" marker-end="url(#aw)"/>'
    if kind == "dash2":
        return f'<path d="{d}" fill="none" stroke="{MUTED}" stroke-width="1.4" stroke-dasharray="5 5" marker-start="url(#aw)" marker-end="url(#aw)"/>'
    return f'<path d="{d}" fill="none" stroke="{MUTED}" stroke-width="1.4" stroke-dasharray="5 5" marker-end="url(#aw)"/>'


def svg(lang):
    s = L[lang]
    W, H = 1000, 600
    o = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" role="img" aria-label="{escape(s["title"])}">',
         f'<title>{escape(s["title"])}</title>', arrow_defs(),
         f'<rect x="0.5" y="0.5" width="{W - 1}" height="{H - 1}" rx="14" fill="{BG}" stroke="{LINE}"/>']
    # ANet hub band
    o.append(f'<rect x="40" y="36" width="920" height="96" rx="10" fill="{PANEL}" stroke="{RED}" stroke-width="1.5"/>')
    o.append(t(60, 72, s["hub"], 18, TEXT, 700))
    o.append(t(60, 98, s["hub_sub"], 12, FAINT, mono=True))
    o.append(t(940, 72, s["hub_r1"], 13, MUTED, anchor="end"))
    o.append(t(940, 98, s["hub_r2"], 13, FAINT, anchor="end"))
    # Boxes
    o.append(box(40, 214, 250, 186, s["card"], s["card_sub"], s["card_l"], accent=True))
    o.append(box(420, 214, 300, 186, s["local"], s["local_sub"], s["local_l"]))
    o.append(box(760, 214, 200, 118, s["peer"], None, s["peer_l"], accent=True))
    o.append(box(40, 470, 230, 92, s["browser"], None, s["browser_l"]))
    o.append(box(420, 470, 300, 114, s["pages"], None, s["pages_l"]))
    # Card <-> hub, contact <-> hub (sealed ANet traffic)
    o.append(path("M130 136V210", "red"))
    o.append(t(142, 178, s["e_card_hub"], 12, MUTED))
    o.append(path("M860 136V210", "red"))
    o.append(t(848, 178, s["e_peer_hub"], 12, MUTED, anchor="end"))
    # ANet Local's node <-> hub
    o.append(path("M570 136V210", "dash2"))
    o.append(t(558, 178, s["e_local_hub"], 12, FAINT, anchor="end"))
    # LAN
    o.append(path("M294 300H416", "lan"))
    o.append(t(355, 290, s["e_lan1"], 12, MUTED, anchor="middle"))
    o.append(t(355, 320, s["e_lan2"], 11, FAINT, anchor="middle"))
    # Updates: Pages -> ANet Local, Pages -> card; browser -> card over USB
    o.append(path("M570 466V404", "dash"))
    o.append(t(582, 440, s["e_pages_local"], 12, FAINT))
    o.append(path("M450 466V442H262V404", "dash"))
    o.append(t(290, 432, s["e_pages_card"], 12, FAINT))
    o.append(path("M145 466V404", "dash"))
    o.append(t(157, 432, s["e_usb"], 12, FAINT))
    # Legend
    lx, ly = 760, 486
    o.append(f'<line x1="{lx}" y1="{ly}" x2="{lx + 34}" y2="{ly}" stroke="{RED}" stroke-width="2"/>')
    o.append(t(lx + 46, ly + 4, s["legend"][0], 12, MUTED))
    o.append(f'<line x1="{lx}" y1="{ly + 28}" x2="{lx + 34}" y2="{ly + 28}" stroke="{MUTED}" stroke-width="1.6"/>')
    o.append(t(lx + 46, ly + 32, s["legend"][1], 12, MUTED))
    o.append(f'<line x1="{lx}" y1="{ly + 56}" x2="{lx + 34}" y2="{ly + 56}" stroke="{MUTED}" stroke-width="1.4" stroke-dasharray="5 5"/>')
    o.append(t(lx + 46, ly + 60, s["legend"][2], 12, MUTED))
    o.append("</svg>\n")
    return "\n".join(o)


if __name__ == "__main__":
    from pathlib import Path
    out = Path(__file__).resolve().parents[2] / "assets" / "readme"
    (out / "architecture.svg").write_text(svg("en"))
    (out / "architecture.zh-CN.svg").write_text(svg("zh"))
    print("ok")
