// The web flasher (site/flash.html): writes a release to an ANet Card over Web
// Serial with esptool-js. flash.js passes in esptool-js and navigator.serial; a
// local test harness may pass mocks instead. The release's flash.json lists the
// parts of each image (tools/release_firmware.sh); NVS and the store are never
// part of it.
//
// Firmware sources, in order: the mainland mirror, then GitHub Pages. The
// release is read from the first source whose index.json answers within
// INDEX_TIMEOUT_MS; a part that fails there (network error, HTTP error, stalled
// transfer or SHA-256 mismatch) is fetched again from the next source. Every
// file is checked against the SHA-256 in flash.json whatever its source.
import { md5 } from "./md5.js";
import { FlashConsole, size } from "./console.js";

export const ROOTS = ["https://agentnetwork.org.cn/card/firmware/", "https://anetresearch.github.io/ANetCard/firmware/"];
const INDEX_TIMEOUT_MS = 6000;
const FIRST_BYTE_MS = 10000;   // a part request with no response within this time moves to the next source
const STALL_MS = 20000;        // as does a transfer that receives nothing for this long

const NAMES = {
  "bootloader.bin": "引导程序",
  "partition-table.bin": "分区表",
  "ota_data_initial.bin": "启动选择",
  "bootanim.bin": "开机动画",
  "pagerfont.bin": "大字体",
  "uianim.bin": "界面动画",
  "readfont.bin": "阅读字体",
};
// USB serial bridges used on ESP32 boards: WCH CH34x, Silicon Labs CP210x, Espressif USB.
const FILTERS = [{ usbVendorId: 0x1a86 }, { usbVendorId: 0x10c4 }, { usbVendorId: 0x303a }];

const $ = (id) => document.getElementById(id);

// The firmware roots for this page. A copy served from one of ROOTS uses its own
// firmware/ in ROOTS order; a copy served elsewhere (development, a private
// mirror) reads its own firmware/ first.
export function firmwareRoots(list = ROOTS, here = location.href) {
  const own = new URL("firmware/", here).href;
  const known = list.map((r) => new URL(r, here).href);
  return [...new Set(known.includes(own) ? known : [own, ...known])];
}

export function sourceName(root) {
  const host = new URL(root).host;
  if (host === "anetresearch.github.io") return "GitHub";
  return host;
}

function partName(part) {
  if (NAMES[part.file]) return NAMES[part.file];
  return part.file.includes("-health-") ? "硬件检测固件" : "应用固件";
}

function hex(buffer) {
  return Array.from(new Uint8Array(buffer), (x) => x.toString(16).padStart(2, "0")).join("");
}

// esptool-js pads each image to 4 bytes with 0xFF before writing.
function padded(data) {
  if (data.length % 4 === 0) return data;
  const out = new Uint8Array(data.length + 4 - (data.length % 4)).fill(0xff);
  out.set(data);
  return out;
}

class HttpError extends Error {
  constructor(status) { super(`HTTP ${status}`); this.status = status; }
}
class DigestError extends Error {}

async function getJSON(url, ms) {
  const abort = new AbortController();
  const timer = setTimeout(() => abort.abort(), ms);
  try {
    const response = await fetch(url, { cache: "no-store", signal: abort.signal });
    if (!response.ok) throw new HttpError(response.status);
    return await response.json();
  } finally {
    clearTimeout(timer);
  }
}

// One file, streamed so that progress is visible; aborted when the server does
// not answer within FIRST_BYTE_MS or the transfer stalls for STALL_MS.
async function fetchBytes(url, expected, onBytes) {
  const abort = new AbortController();
  let timer = setTimeout(() => abort.abort(), FIRST_BYTE_MS);
  const alive = () => { clearTimeout(timer); timer = setTimeout(() => abort.abort(), STALL_MS); };
  try {
    const response = await fetch(url, { cache: "no-store", signal: abort.signal });
    if (!response.ok) throw new HttpError(response.status);
    alive();
    if (!response.body) {
      const data = new Uint8Array(await response.arrayBuffer());
      onBytes(data.length);
      return data;
    }
    const out = new Uint8Array(expected);
    const reader = response.body.getReader();
    let at = 0;
    for (;;) {
      const { done, value } = await reader.read();
      if (done) break;
      alive();
      if (at + value.length > expected) throw new DigestError("larger than the manifest");
      out.set(value, at);
      at += value.length;
      onBytes(at);
    }
    if (at !== expected) throw new DigestError("size differs from the manifest");
    return out;
  } finally {
    clearTimeout(timer);
  }
}

export function init({ ESPLoader, Transport, serial, roots = firmwareRoots() }) {
  const ui = new FlashConsole();
  const supported = Boolean(serial);
  let release = null;     // flash.json of the release in use
  let flashPath = "";     // index.json's path of flash.json, relative to a root
  let order = roots;      // roots, starting with the one the release was read from
  let variant = "app";
  let busy = false;

  const log = (line) => {
    const pre = $("log");
    pre.textContent += line;
    pre.scrollTop = pre.scrollHeight;
  };
  const base = (root) => new URL(".", new URL(flashPath, root));
  const title = () => release?.variants[variant]?.title ?? (variant === "app" ? "应用固件" : "硬件检测固件");
  const target = () => ($("target").textContent = release ? `${title()} · ${release.version}` : title());

  function renderParts() {
    if (release) ui.parts(release.variants[variant].parts, partName);
  }

  function select(value) {
    if (busy) return;
    variant = value;
    for (const el of document.querySelectorAll(".choice")) el.classList.toggle("on", el.dataset.variant === value);
    renderParts();
    target();
  }

  async function loadRelease() {
    for (const [i, root] of roots.entries()) {
      try {
        const index = await getJSON(new URL("index.json", root), INDEX_TIMEOUT_MS);
        release = await getJSON(new URL(index.flash, root), INDEX_TIMEOUT_MS);
        flashPath = index.flash;
        order = [root, ...roots.slice(0, i), ...roots.slice(i + 1)];
        break;
      } catch (error) {
        log(`release: ${sourceName(root)}: ${error.name === "AbortError" ? "timeout" : error.message}\n`);
      }
    }
    if (!release) {
      $("release").textContent = "暂时无法读取发布信息，请稍后重试。";
      ui.source("来源：不可用");
      return;
    }
    ui.source(`来源：${sourceName(order[0])}`);
    $("release").textContent = `当前发布版本 ${release.version} · ${release.chip}`;
    for (const el of document.querySelectorAll("[data-version]")) el.textContent = release.version;
    for (const key of ["app", "health"]) {
      const image = release.variants[key].parts.find((p) => !NAMES[p.file]);
      $(`size-${key}`).textContent = `${release.version} · ${size(image.size)} · SHA-256 ${image.sha256.slice(0, 12)}…`;
      const link = $(`dl-${key}`);
      if (link) link.href = new URL(image.file, base(ROOTS[0])).href;
    }
    const sums = $("dl-sums");
    if (sums) sums.href = new URL("SHA256SUMS.txt", base(ROOTS[0])).href;
    renderParts();
    target();
    $("start").disabled = !supported;
  }

  // Every part of the image, from the first source that delivers it intact.
  async function download(parts) {
    const total = parts.reduce((n, p) => n + p.size, 0);
    const used = new Set();
    let done = 0;
    for (const [i, part] of parts.entries()) {
      let failure = null;
      for (const root of order) {
        ui.source(`来源：${sourceName(root)}`);
        ui.part(i, "download", "下载中", 0);
        try {
          const data = await fetchBytes(new URL(part.file, base(root)), part.size, (n) => {
            ui.part(i, "download", `下载中 ${Math.floor((n / part.size) * 100)}%`, n / part.size);
            ui.bytes(done + n, total, "下载速率");
            ui.overall((0.15 * (done + n)) / total);
          });
          ui.part(i, "download", "校验中", 1);
          const digest = hex(await crypto.subtle.digest("SHA-256", data));
          if (digest !== part.sha256) throw new DigestError("SHA-256 differs from the manifest");
          part.data = data;
          used.add(sourceName(root));
          failure = null;
          break;
        } catch (error) {
          failure = error;
          log(`${part.file}: ${sourceName(root)}: ${error.name === "AbortError" ? "timeout" : error.message}\n`);
        }
      }
      if (failure instanceof HttpError) throw new Error(`${partName(part)}下载失败（${failure.message}）`);
      if (failure instanceof DigestError) throw new Error(`${partName(part)}与发布清单不一致`);
      if (failure) throw new Error(`${partName(part)}下载失败（网络错误）`);
      ui.part(i, "verified", "已校验", 1);
      done += part.size;
      ui.overall((0.15 * done) / total);
    }
    ui.source(`来源：${[...used].join(" · ")}`);
  }

  async function run() {
    if (busy || !release) return;
    const parts = release.variants[variant].parts.map((p) => ({ ...p }));
    renderParts();
    busy = true;
    $("start").disabled = true;
    $("log").textContent = "";
    ui.begin();
    let transport = null;
    let lock = null;
    let outcome = "";
    try {
      // The port is chosen first: the browser shows its chooser only within a
      // few seconds of the click, and a download can take longer than that.
      ui.state("请在浏览器弹出的列表中选择卡片的串口。");
      const port = await serial.requestPort({ filters: FILTERS });
      lock = await navigator.wakeLock?.request("screen").catch(() => null);

      ui.step("download");
      ui.state("正在下载并校验固件文件。");
      await download(parts);

      ui.step("connect");
      transport = new Transport(port, false);
      const terminal = { clean() {}, writeLine: (s) => log(`${s}\n`), write: (s) => log(s) };
      const loader = new ESPLoader({ transport, baudrate: Number($("baud").value), romBaudrate: 115200, terminal });
      ui.state("正在连接卡片。");
      const chip = await loader.main();
      if (!/ESP32-C6/i.test(chip)) throw new Error(`检测到的芯片为 ${chip}，此固件仅适用于 ESP32-C6`);
      ui.overall(0.17);

      ui.step("compare");
      ui.state("正在比对卡片上的现有内容。");
      const todo = [];
      for (const [i, part] of parts.entries()) {
        ui.part(i, "compare", "比对中");
        const local = md5(padded(part.data));
        const remote = await loader.flashMd5sum(part.offset, padded(part.data).length);
        if (remote === local) {
          ui.part(i, "skip", "一致，已跳过", 1);
        } else {
          ui.part(i, "queued", "待写入", 0);
          part.index = i;
          todo.push(part);
        }
        ui.overall(0.17 + (0.05 * (i + 1)) / parts.length);
      }

      const total = todo.reduce((n, p) => n + p.size, 0) || 1;
      if (todo.length) {
        ui.step("write");
        ui.state(`正在写入 ${todo.length} 个分区，请勿断开连接。`);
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
            for (let i = 0; i < index; i++) ui.part(todo[i].index, "done", "已写入并核对", 1);
            const before = todo.slice(0, index).reduce((n, p) => n + p.size, 0);
            const fraction = length ? written / length : 1;
            ui.part(part.index, "write", `写入中 ${Math.floor(fraction * 100)}%`, fraction);
            ui.bytes(before + fraction * part.size, total, "写入速率");
            ui.overall(0.22 + (0.76 * (before + fraction * part.size)) / total);
          },
        });
        for (const part of todo) ui.part(part.index, "done", "已写入并核对", 1);
      }
      ui.overall(0.98);
      ui.step("reset");
      ui.state("正在重新启动卡片。");
      await loader.after("hard_reset");
      ui.overall(1);
      outcome = "done";
      ui.state(todo.length ? `刷写完成：${title()} ${release.version}，卡片已重新启动。`
                           : `卡片已是 ${title()} ${release.version}，无需写入；卡片已重新启动。`, "done");
    } catch (error) {
      const text = String(error?.message ?? error);
      log(`\nerror: ${text}\n`);
      if (error?.name === "NotFoundError") {
        ui.state("未选择串口，刷写未开始。");
      } else {
        outcome = "error";
        if (/open|busy|in use/i.test(text) && !/MD5/.test(text)) ui.state("无法打开串口：请关闭占用该串口的程序后重试。", "error");
        else if (/MD5/.test(text)) ui.state("写入后核对不一致，请重新执行刷写。", "error");
        else ui.state(`刷写未完成：${text}`, "error");
      }
    } finally {
      if (transport) await transport.disconnect().catch(() => {});
      await lock?.release().catch(() => {});
      busy = false;
      ui.end(outcome);
      $("start").disabled = !supported || !release;
    }
  }

  for (const el of document.querySelectorAll(".choice input")) el.addEventListener("change", () => select(el.value));
  $("start").addEventListener("click", run);
  $("unsupported").hidden = supported;
  document.documentElement.classList.toggle("no-serial", !supported);
  // The header gains a solid background once the page leaves the hero image.
  const header = $("top-bar");
  const solid = () => header.classList.toggle("solid", window.scrollY > 24);
  window.addEventListener("scroll", solid, { passive: true });
  solid();
  loadRelease();
}
