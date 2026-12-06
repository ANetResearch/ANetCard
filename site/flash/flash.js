// The web flasher (site/flash.html): writes a release from firmware/ to an
// ANet Card over Web Serial with esptool-js. The release's flash.json lists
// the parts of each image (tools/release_firmware.sh); NVS and the store are
// never part of it.
import { ESPLoader, Transport } from "../vendor/esptool-js-0.7.1.js";
import { md5 } from "./md5.js";

const $ = (id) => document.getElementById(id);
const NAMES = {
  "bootloader.bin": "引导程序",
  "partition-table.bin": "分区表",
  "ota_data_initial.bin": "启动选择",
  "bootanim.bin": "开机动画",
  "uianim.bin": "界面动画",
  "readfont.bin": "阅读字体",
};
// USB serial bridges used on ESP32 boards: WCH CH34x, Silicon Labs CP210x, Espressif USB.
const FILTERS = [{ usbVendorId: 0x1a86 }, { usbVendorId: 0x10c4 }, { usbVendorId: 0x303a }];

let release = null;
let variant = "app";
let busy = false;

function partName(part) {
  if (NAMES[part.file]) return NAMES[part.file];
  return part.file.includes("-health-") ? "硬件检测固件" : "应用固件";
}

function size(bytes) {
  return bytes >= 1048576 ? `${(bytes / 1048576).toFixed(2)} MB` : `${Math.max(1, Math.round(bytes / 1024))} KB`;
}

function hex(buffer) {
  return Array.from(new Uint8Array(buffer), (x) => x.toString(16).padStart(2, "0")).join("");
}

function log(line) {
  const pre = $("log");
  pre.textContent += line;
  pre.scrollTop = pre.scrollHeight;
}

function state(text, kind = "") {
  $("state").textContent = text;
  $("state").className = `state ${kind}`;
  $("console").dataset.state = kind || (busy ? "busy" : "idle");
}

// The console header names the selected image and the release.
function target() {
  const title = release?.variants[variant]?.title ?? (variant === "app" ? "应用固件" : "硬件检测固件");
  $("target").textContent = release ? `${title} · ${release.version}` : title;
}

function progress(fraction) {
  $("progress").style.width = `${Math.round(Math.min(1, Math.max(0, fraction)) * 1000) / 10}%`;
}

function renderParts() {
  const body = $("parts");
  body.textContent = "";
  if (!release) return;
  for (const part of release.variants[variant].parts) {
    const row = body.insertRow();
    row.insertCell().textContent = partName(part);
    const offset = row.insertCell();
    offset.textContent = `0x${part.offset.toString(16).toUpperCase().padStart(6, "0")}`;
    offset.className = "num";
    const bytes = row.insertCell();
    bytes.textContent = size(part.size);
    bytes.className = "num";
    const st = row.insertCell();
    st.className = "st";
    st.textContent = "待写入";
    part.cell = st;
  }
}

function select(value) {
  if (busy) return;
  variant = value;
  for (const el of document.querySelectorAll(".choice")) el.classList.toggle("on", el.dataset.variant === value);
  renderParts();
  target();
}

async function loadRelease() {
  try {
    const root = new URL("firmware/", location.href);
    const index = await (await fetch(new URL("index.json", root), { cache: "no-store" })).json();
    const url = new URL(index.flash, root);
    release = await (await fetch(url, { cache: "no-store" })).json();
    release.base = new URL(".", url);
    $("release").textContent = `当前发布版本 ${release.version}，适用于 ${release.chip}。两种固件使用同一分区表与同一签名密钥。`;
    for (const id of ["spec-version", "foot-version"]) $(id).textContent = release.version;
    $("spec-flash").textContent = release.flash?.size ?? "16MB";
    $("sums").href = new URL("SHA256SUMS.txt", release.base).href;
    target();
    for (const key of ["app", "health"]) {
      const image = release.variants[key].parts.find((p) => !NAMES[p.file]);
      $(`size-${key}`).textContent = `${release.version} · 映像 ${size(image.size)} · SHA-256 ${image.sha256.slice(0, 12)}…`;
    }
    renderParts();
    $("start").disabled = !("serial" in navigator);
  } catch (error) {
    $("release").textContent = "暂无可用的发布版本。";
    log(`release: ${error}\n`);
  }
}

async function download(parts) {
  let done = 0;
  const total = parts.reduce((n, p) => n + p.size, 0);
  for (const part of parts) {
    part.cell.textContent = "下载中";
    const response = await fetch(new URL(part.file, release.base), { cache: "no-store" });
    if (!response.ok) throw new Error(`${partName(part)}下载失败（HTTP ${response.status}）`);
    const data = new Uint8Array(await response.arrayBuffer());
    const digest = hex(await crypto.subtle.digest("SHA-256", data));
    if (data.length !== part.size || digest !== part.sha256) throw new Error(`${partName(part)}与发布清单不一致`);
    part.data = data;
    part.cell.textContent = "已校验";
    done += part.size;
    progress((0.15 * done) / total);
  }
}

// esptool-js pads each image to 4 bytes with 0xFF before writing.
function padded(data) {
  if (data.length % 4 === 0) return data;
  const out = new Uint8Array(data.length + 4 - (data.length % 4)).fill(0xff);
  out.set(data);
  return out;
}

async function run() {
  if (busy || !release) return;
  const parts = release.variants[variant].parts.map((p) => ({ ...p }));
  renderParts();
  const cells = Array.from($("parts").rows, (row) => row.cells[3]);
  parts.forEach((p, i) => (p.cell = cells[i]));
  busy = true;
  $("console").dataset.state = "busy";
  $("start").disabled = true;
  $("log").textContent = "";
  progress(0);
  let transport = null;
  let lock = null;
  try {
    state("正在下载并校验固件文件。");
    await download(parts);

    state("请在浏览器弹出的列表中选择卡片的串口。");
    const port = await navigator.serial.requestPort({ filters: FILTERS });
    lock = await navigator.wakeLock?.request("screen").catch(() => null);
    transport = new Transport(port, false);
    const terminal = { clean() {}, writeLine: (s) => log(`${s}\n`), write: (s) => log(s) };
    const loader = new ESPLoader({ transport, baudrate: Number($("baud").value), romBaudrate: 115200, terminal });
    state("正在连接卡片。");
    const chip = await loader.main();
    if (!/ESP32-C6/i.test(chip)) throw new Error(`检测到的芯片为 ${chip}，此固件仅适用于 ESP32-C6`);

    state("正在比对卡片上的现有内容。");
    const todo = [];
    for (const part of parts) {
      const local = md5(padded(part.data));
      const remote = await loader.flashMd5sum(part.offset, padded(part.data).length);
      if (remote === local) {
        part.cell.textContent = "一致，已跳过";
      } else {
        part.cell.textContent = "待写入";
        todo.push(part);
      }
    }

    const total = todo.reduce((n, p) => n + p.size, 0) || 1;
    let before = 0;
    if (todo.length) {
      state(`正在写入 ${todo.length} 个分区，请勿断开连接。`);
      await loader.writeFlash({
        fileArray: todo.map((p) => ({ data: p.data, address: p.offset })),
        flashMode: "keep",
        flashFreq: "keep",
        flashSize: "keep",
        eraseAll: false,
        compress: true,
        calculateMD5Hash: md5,
        reportProgress: (index, written, length) => {
          const part = todo[index];
          for (let i = 0; i < index; i++) if (todo[i].cell.textContent !== "已写入并核对") todo[i].cell.textContent = "已写入并核对";
          before = todo.slice(0, index).reduce((n, p) => n + p.size, 0);
          const fraction = length ? written / length : 1;
          part.cell.textContent = `写入中 ${Math.floor(fraction * 100)}%`;
          progress(0.15 + (0.85 * (before + fraction * part.size)) / total);
        },
      });
      for (const part of todo) part.cell.textContent = "已写入并核对";
    }
    progress(1);
    state("正在重新启动卡片。");
    await loader.after("hard_reset");
    state(todo.length ? `刷写完成：${release.variants[variant].title} ${release.version}，卡片已重新启动。`
                      : `卡片已是 ${release.variants[variant].title} ${release.version}，无需写入；卡片已重新启动。`, "done");
  } catch (error) {
    const text = String(error?.message ?? error);
    log(`\nerror: ${text}\n`);
    if (error?.name === "NotFoundError") state("未选择串口，刷写未开始。");
    else if (/open|busy|in use/i.test(text) && !/MD5/.test(text)) state("无法打开串口：请关闭占用该串口的程序后重试。", "error");
    else if (/MD5/.test(text)) state("写入后核对不一致，请重新执行刷写。", "error");
    else state(`刷写未完成：${text}`, "error");
  } finally {
    if (transport) await transport.disconnect().catch(() => {});
    await lock?.release().catch(() => {});
    busy = false;
    if ($("console").dataset.state === "busy") $("console").dataset.state = "idle";
    $("start").disabled = !("serial" in navigator) || !release;
  }
}

for (const el of document.querySelectorAll(".choice input")) el.addEventListener("change", () => select(el.value));
$("start").addEventListener("click", run);
$("unsupported").hidden = "serial" in navigator;
document.documentElement.classList.toggle("no-serial", !("serial" in navigator));
// The header gains a solid background once the page leaves the hero image.
const header = $("top-bar");
const solid = () => header.classList.toggle("solid", window.scrollY > 24);
window.addEventListener("scroll", solid, { passive: true });
solid();
loadRelease();
