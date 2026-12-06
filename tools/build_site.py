#!/usr/bin/env python3
"""Build the ANet Card preview site (GitHub Pages, branch gh-pages).

Pages:
  index.html       assets: boot animations, smiley status animations, ANet Card marks, display assets
  design.html      product design proposal          (site/design.html, copied)
  interaction.html interaction design PRD           (site/interaction.html, copied)
  services.html    service split: thin terminal and ANet services (site/services.html, copied)
  anet-local.html  ANet Local, the macOS menu bar app (site/anet-local.html and site/media/anet-local, copied)
  prototype.html   two-card interactive prototype   (site/prototype.html, copied)
  flash.html       web flasher (site/flash.html, site/flash, site/vendor, copied; firmware/ from
                   tools/release_firmware.sh)

Inputs:
  --bootanim DIR   make_bootanim.py output (--preview DIR --stats DIR/stats.json)
  --sources DIR    the generated source clips named in stats.json
  --status DIR     make_status.py output
  build/brand/     tools/brand/anet_card.py output
  build/preview/   gen_assets.py previews
  --shots DIR      device screenshots for interaction.html: lock.png, voice.png, pair.png
Media lives only on the gh-pages branch, never in the code history.

Usage:
  tools/build_site.py --bootanim DIR --sources DIR --status DIR [--shots DIR] [--out build/site]
  GH_TOKEN_FILE=... tools/publish_site.sh
"""
from __future__ import annotations

import argparse
import datetime
import html
import json
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

# Boot animations, described for the page: Fade (programmatic) and the ten round-2 clips, all in black, white
# and signal red (tools/make_bootanim.py).
DESCRIPTIONS = {
    "Fade": "笑脸与字标自黑屏平稳渐显，约 1.4 秒后完整呈现；由程序生成。",
    "Pixels": "红色像素块自屏幕边缘涌入，落定为标志。",
    "Streams": "红色光流自中心螺旋收拢，缠绕成标志。",
    "Scanlines": "红色扫描线从两侧交替滑入，锁定成形。",
    "Network": "红色节点自四周向内收拢，汇聚为标志。",
    "Dust": "红色微尘自右侧飘来，凝聚为标志。",
    "Glitch": "红色块状噪点与错位条带逐步收敛为标志。",
    "Vortex": "一点红光闪亮后展开为漩涡，收束为标志。",
    "Shards": "红色碎片从观者身后涌入，拼合为标志。",
    "Liquid": "红色液态金属自下方升起，凝固为标志。",
    "Tiles": "标志沿对角线逐块显现。",
}

DISPLAY_ASSETS = [
    ("boot_320x172.png", "启动页", "Agent Network 徽标，黑色背景；未选择开机动画时显示。"),
    ("splash_320x172.png", "关于页", "笑脸与产品名，关于页使用。"),
    ("icons.png", "模块图标", "22 × 22 A8 图标，4 倍放大显示。"),
    ("font_title.png", "字体：Title", "Archivo，19 px。"),
    ("font_ui.png", "字体：UI", "Archivo，16 px。"),
    ("font_mono.png", "字体：Mono", "DejaVu Sans Mono，17 px。"),
]


def kb(n: int) -> str:
    return f"{n / 1024:.0f} KB" if n < 1024 * 1024 else f"{n / 1024 / 1024:.2f} MB"


def header(active: str) -> str:
    def link(href: str, label: str) -> str:
        return f'<a href="{href}"{" class=\"on\"" if href == active else ""}>{label}</a>'
    return f"""<header class="top"><div class="wrap bar">
  <a class="logo" href="index.html"><img src="smiley.svg" alt="ANet 笑脸"><img class="wm" src="brand/anet-card-wordmark-dark.svg" alt="ANet Card"></a>
  <nav>{link("index.html", "素材")}{link("design.html", "设计方案")}{link("interaction.html", "交互 PRD")}{link("services.html", "服务拆分")}{link("anet-local.html", "ANet Local")}{link("prototype.html", "双卡原型")}{link("flash.html", "固件刷写")}
    <a href="https://github.com/ANetResearch/ANetCard">代码仓库</a></nav>
</div></header>"""


def web_clip(src: Path, dst: Path) -> None:
    """The generated clip at 960 x 540 for the page."""
    if dst.exists():
        return
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(src), "-vf", "scale=960:540:flags=lanczos", "-c:v",
                    "libx264", "-crf", "24", "-preset", "slow", "-pix_fmt", "yuv420p", "-movflags", "+faststart",
                    "-an", str(dst)], check=True)


SHOTS = ("lock.png", "voice.png", "pair.png")


def build(bootanim: Path, sources: Path, status: Path, out: Path, shots: Path | None = None) -> None:
    stats = json.loads((bootanim / "stats.json").read_text())
    states = json.loads((status / "status.json").read_text())
    # The firmware mirror (tools/release_firmware.sh) survives a rebuild.
    kept = out.parent / f".{out.name}-firmware"
    if (out / "firmware").exists():
        shutil.rmtree(kept, ignore_errors=True)
        shutil.move(str(out / "firmware"), kept)
    if out.exists():
        shutil.rmtree(out)
    for sub in ("media/bootanim", "media/source", "media/display", "media/status", "media/interaction", "fonts", "brand"):
        (out / sub).mkdir(parents=True)
    shutil.copy(ROOT / "assets" / "fonts" / "Archivo[wdth,wght].ttf", out / "fonts" / "Archivo.ttf")
    shutil.copy(ROOT / "assets" / "fonts" / "Archivo-Italic[wdth,wght].ttf", out / "fonts" / "Archivo-Italic.ttf")
    shutil.copy(ROOT / "assets" / "fonts" / "Archivo-OFL.txt", out / "fonts" / "OFL.txt")
    shutil.copy(ROOT / "assets" / "brand" / "anet-smiley-dark.svg", out / "smiley.svg")
    for f in (ROOT / "build" / "brand").iterdir():
        shutil.copy(f, out / "brand" / f.name)
    for page in ("site.css", "design.html", "interaction.html", "services.html", "anet-local.html", "prototype.html",
                 "flash.html"):
        shutil.copy(ROOT / "site" / page, out / page)
    # The web flasher's scripts; the firmware itself is mirrored into
    # out/firmware by tools/release_firmware.sh and kept across rebuilds.
    for folder in ("flash", "vendor"):
        shutil.copytree(ROOT / "site" / folder, out / folder, dirs_exist_ok=True)
    if kept.exists():
        shutil.move(str(kept), out / "firmware")
    # Screenshots of the ANet Local app, taken from the real app (anetlocal snapshot action).
    app_shots = ROOT / "site" / "media" / "anet-local"
    if app_shots.is_dir():
        (out / "media" / "anet-local").mkdir(parents=True, exist_ok=True)
        for f in app_shots.iterdir():
            shutil.copy(f, out / "media" / "anet-local" / f.name)
    for shot in SHOTS:
        if shots is not None and (shots / shot).exists():
            shutil.copy(shots / shot, out / "media" / "interaction" / shot)
        else:
            print(f"warning: no screenshot {shot}; interaction.html will show an empty frame")
    shutil.copytree(status, out / "media" / "status", dirs_exist_ok=True)
    (out / ".nojekyll").write_text("")

    cards = []
    for a in stats["animations"]:
        slug = a["name"].lower().replace(" ", "-")
        shutil.copy(bootanim / f"{slug}.mp4", out / "media" / "bootanim" / f"{slug}.mp4")
        shutil.copy(bootanim / f"{slug}.png", out / "media" / "bootanim" / f"{slug}.png")
        source_html = ""
        for clip in a["sources"]:
            src = sources / clip
            if src.exists():
                web = out / "media" / "source" / f"{Path(clip).stem}.mp4"
                web_clip(src, web)
                source_html += (f'<details><summary>生成素材（Seedance 2.5 图生视频，首帧为结尾画面，倒放使用）</summary>'
                                f'<video src="media/source/{web.name}" controls loop muted playsinline '
                                f'preload="none"></video></details>')
        cards.append(f"""
<article class="card" id="{slug}">
  <div class="screen"><video src="media/bootanim/{slug}.mp4" poster="media/bootanim/{slug}.png" autoplay loop muted
    playsinline preload="auto"></video></div>
  <div class="meta"><span class="idx">{a["index"] + 1:02d}</span><h3>{html.escape(a["name"])}</h3>
    <span class="tag">{a["duration_ms"] / 1000:.1f} s</span></div>
  <p class="desc">{html.escape(DESCRIPTIONS.get(a["name"], a.get("description", "")))}</p>
  <dl class="stats">
    <div><dt>动态帧率</dt><dd>{a["motion_fps"]:.0f} fps</dd></div>
    <div><dt>每帧耗时</dt><dd>{a["frame_ms_mean"]:.1f} ms</dd></div>
    <div><dt>帧数 / 丢帧</dt><dd>{a["frames"]} / {a["dropped"]}</dd></div>
    <div><dt>占用闪存</dt><dd>{kb(a["bytes"])}</dd></div>
  </dl>
  {source_html}
</article>""")

    tiles = []
    for s in states:
        tiles.append(f"""<div class="status" data-key="{s["key"]}">
  <video class="clear" src="media/status/clear/{s["key"]}.mp4" poster="media/status/still/{s["key"]}.png" autoplay loop
    muted playsinline></video>
  <b>{html.escape(s["zh"])}</b><span>{html.escape(s["name"])} · {s["seconds"]:.1f} s 循环</span></div>""")

    assets = []
    for file, title, text in DISPLAY_ASSETS:
        src = ROOT / "build" / "preview" / file
        if src.exists():
            shutil.copy(src, out / "media" / "display" / file)
            assets.append(f'<div class="asset"><img src="media/display/{file}" alt="{html.escape(title)}" loading="lazy">'
                          f'<h3>{html.escape(title)}</h3><p>{html.escape(text)}</p></div>')

    today = datetime.date.today().isoformat()
    page = f"""<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>ANet Card · 素材</title>
<link rel="icon" href="smiley.svg">
<link rel="stylesheet" href="site.css">
</head>
<body>
{header("index.html")}
<main class="wrap">
  <div class="hero">
    <div class="eyebrow">ANet Card Firmware · 素材</div>
    <h1>开机动画、状态动画与品牌标志</h1>
    <p class="lead">本页集中展示 ANet Card 使用的动画与图形素材，供评审与选定。开机动画预览按卡片屏幕的实际分辨率与刷新时序生成；
      产品设计、交互规范、服务拆分、Mac 端应用与交互演示见 <a href="design.html">设计方案</a>、<a href="interaction.html">交互 PRD</a>、<a href="services.html">服务拆分</a>、<a href="anet-local.html">ANet Local</a> 与 <a href="prototype.html">交互原型</a>。</p>
    <dl class="facts">
      <div><dt>开机动画</dt><dd>{len(stats["animations"])} 个 · 第二轮</dd></div>
      <div><dt>状态动画</dt><dd>{len(states)} 个 × 2 套</dd></div>
      <div><dt>动画包</dt><dd>{kb(stats["pack_bytes"])}</dd></div>
      <div><dt>屏幕</dt><dd>320 × 172</dd></div>
    </dl>
  </div>

  <section id="bootanim">
    <div class="section-head"><h2>开机动画 · 第二轮</h2>
      <p>每个动画先保持约 0.3 秒全黑，再以 ANet 笑脸与 ANet Card 字标收束。Fade 由程序生成；其余十个的素材由 Seedance 2.5
        以结尾画面为首帧生成“消散”，倒放后得到“汇聚”。全程只使用黑、白与标志红三种颜色，没有灰色与中间色（Fade 的渐显过程除外）；
        白色只出现在标志的白色部分，其余发光区域一律为红色。结尾画面为品牌结尾画面的三色版本。</p></div>
    <p class="note">运动部分以 2×2 像素块渲染，结尾聚焦为全分辨率。屏幕只刷新发生变化的区域；预览时序取自编码器的屏幕传输模型，
      该模型与实机测得的每帧耗时相差不超过 5%。第一轮候选已由本轮替换。选定时请注明编号或名称；卡上可在主页“Boot”中预览并设为开机动画。</p>
    <div class="grid">{''.join(cards)}</div>
  </section>

  <section id="status">
    <div class="section-head"><h2>笑脸状态动画</h2>
      <p>由 gpt-image-2 以品牌笑脸为底图迁移出十种表情，保持外框、节点与连线风格；再由 Seedance 2.5 以静帧为首帧补全动作，
        截取片段并首尾交叉过渡为无缝循环。</p></div>
    <div class="toggle" id="setToggle"><button class="on" data-set="clear">清晰版 480 px</button><button data-set="pixel">像素版 64 px</button></div>
    <p class="note" style="margin-top:16px">像素版为 64 × 64，仅用标志红、深红、白、黑四色，12 fps，按 6 倍硬边放大显示；每个状态另附精灵图，供固件使用。</p>
    <div class="grid5" id="statusGrid">{''.join(tiles)}</div>
  </section>

  <section id="brand">
    <div class="section-head"><h2>ANet Card 标志</h2>
      <p>按 ANet 品牌标准的条带字形绘制：字母先画在 10 单位网格上，再由四条水平带切出条纹并统一斜切约 10°；前段为浅色或墨色，后段为标志红，
        与 TokenHub、TokenBox 同一构造。生成脚本：tools/brand/anet_card.py。</p></div>
    <div class="assets">
      <div class="asset"><img src="brand/anet-card-wordmark-dark.svg" alt="ANet Card 字标 深底版" style="padding:28px;image-rendering:auto">
        <h3>字标 · 深底版</h3><p>ANet 为浅色 #F9FAFB，Card 为标志红 #E93024。</p></div>
      <div class="asset light"><img src="brand/anet-card-wordmark-light.svg" alt="ANet Card 字标 浅底版" style="padding:28px">
        <h3>字标 · 浅底版</h3><p>ANet 为墨色 #1A1C1F；按规范合并最下一道缝。</p></div>
      <div class="asset"><img src="brand/anet-card-mark.svg" alt="ANet Card 图形标" style="padding:28px;image-rendering:auto;max-height:260px;object-fit:contain">
        <h3>图形标</h3><p>黑色圆角方块、红色缝线，内嵌条带字形 C；用于方形或小尺寸位置。</p></div>
      <div class="asset"><img src="brand/anet-card-lockup-320x172.png" alt="开机动画结尾画面">
        <h3>开机动画结尾画面</h3><p>笑脸 80 px 与字标（字高 22 px）上下并列，各自保留留白，不组合为联合标志。</p></div>
    </div>
  </section>

  <section id="display">
    <div class="section-head"><h2>显示素材</h2><p>由 tools/gen_assets.py 生成并编译进固件的图像、图标与字体，按屏幕像素放大显示。</p></div>
    <div class="assets">{''.join(assets)}</div>
  </section>
</main>
<footer><div class="wrap">ANet Card Firmware 0.2.0 · 更新于 {today} ·
  源代码 <a href="https://github.com/ANetResearch/ANetCard">ANetResearch/ANetCard</a> · 字体 Archivo（SIL Open Font License）</div></footer>
<script>
document.querySelectorAll("#setToggle button").forEach(b => b.onclick = () => {{
  document.querySelectorAll("#setToggle button").forEach(x => x.classList.toggle("on", x === b));
  const pixel = b.dataset.set === "pixel";
  document.querySelectorAll("#statusGrid .status").forEach(t => {{
    t.classList.toggle("pixel", pixel);
    const v = t.querySelector("video");
    v.poster = pixel ? `media/status/pixel/${{t.dataset.key}}.png` : `media/status/still/${{t.dataset.key}}.png`;
    v.src = `media/status/${{pixel ? "pixel" : "clear"}}/${{t.dataset.key}}.mp4`;
    v.play().catch(() => {{}});
  }});
}});
</script>
</body>
</html>
"""
    (out / "index.html").write_text(page)
    total = sum(f.stat().st_size for f in out.rglob("*") if f.is_file())
    print(f"site {out}: {total / 1024 / 1024:.1f} MB")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bootanim", type=Path, required=True)
    parser.add_argument("--sources", type=Path, required=True)
    parser.add_argument("--status", type=Path, required=True)
    parser.add_argument("--shots", type=Path)
    parser.add_argument("--out", type=Path, default=ROOT / "build" / "site")
    args = parser.parse_args()
    build(args.bootanim, args.sources, args.status, args.out, args.shots)


if __name__ == "__main__":
    main()
