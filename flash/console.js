// The flashing console of the web flasher (site/flash.html): step rail, overall
// meter with a large percentage, elapsed time, throughput, partition tiles and
// the technical log. app.js drives it; it holds no flashing logic.
const $ = (id) => document.getElementById(id);
const STEPS = ["download", "connect", "compare", "write", "reset"];
const still = matchMedia("(prefers-reduced-motion: reduce)");

export function size(bytes) {
  return bytes >= 1048576 ? `${(bytes / 1048576).toFixed(2)} MB` : `${Math.max(1, Math.round(bytes / 1024))} KB`;
}

const rate = (bps) => (bps >= 1048576 ? `${(bps / 1048576).toFixed(2)} MB/s` : `${Math.max(0, Math.round(bps / 1024))} KB/s`);
const mb = (bytes) => (bytes / 1048576).toFixed(2);
const clock = (ms) => {
  const s = Math.floor(ms / 1000);
  return `${String(Math.floor(s / 60)).padStart(2, "0")}:${String(s % 60).padStart(2, "0")}`;
};

export class FlashConsole {
  constructor() {
    this.el = $("console");
    this.tiles = [];
    this.shown = 0;
    this.target = 0;
    this.raf = 0;
    this.timer = 0;
    this.samples = [];
    this.phase = null;
    this.span = null;   // [start, bytes at start, last update, bytes since start, label] of the latest phase
  }

  // Partition tiles for the selected image.
  parts(list, nameOf) {
    const host = $("parts");
    host.textContent = "";
    this.tiles = list.map((part) => {
      const li = document.createElement("li");
      li.className = "part";
      li.dataset.status = "pending";
      li.innerHTML = '<span class="part-head"><b></b><span class="part-size"></span></span>' +
        '<span class="part-addr"></span><span class="part-state"></span><span class="mini"><i></i></span>';
      li.querySelector("b").textContent = nameOf(part);
      li.querySelector(".part-size").textContent = size(part.size);
      li.querySelector(".part-addr").textContent = `0x${part.offset.toString(16).toUpperCase().padStart(6, "0")}`;
      li.querySelector(".part-state").textContent = "待写入";
      host.append(li);
      return li;
    });
  }

  part(i, status, text, fraction) {
    const li = this.tiles[i];
    if (!li) return;
    li.dataset.status = status;
    li.querySelector(".part-state").textContent = text;
    if (fraction !== undefined) li.querySelector(".mini i").style.width = `${Math.round(fraction * 1000) / 10}%`;
  }

  // A new run: everything back to pending, the clock starts.
  begin() {
    this.el.dataset.state = "busy";
    $("start").textContent = "刷写进行中";
    for (const li of $("rail").children) li.dataset.status = "";
    this.tiles.forEach((_, i) => this.part(i, "pending", "待写入", 0));
    this.overall(0, true);
    this.started = performance.now();
    this.samples = [];
    this.span = null;
    $("elapsed").textContent = "00:00";
    $("rate").textContent = "—";
    $("amount").textContent = "—";
    clearInterval(this.timer);
    this.timer = setInterval(() => this.tick(), 250);
  }

  // The run ended: "done", "error" or "" (cancelled before anything was written).
  end(kind) {
    clearInterval(this.timer);
    this.timer = 0;
    this.tick();
    if (kind === "error") {
      for (const li of $("rail").children) if (li.dataset.status === "active") li.dataset.status = "error";
      for (const li of this.tiles) if (["download", "compare", "write"].includes(li.dataset.status)) li.dataset.status = "error";
    }
    if (kind === "done") for (const li of $("rail").children) li.dataset.status = "done";
    if (!kind) for (const li of $("rail").children) li.dataset.status = "";
    this.el.dataset.state = kind || "idle";
    $("start").textContent = kind === "done" ? "再次刷写" : "连接卡片并刷写";
    // After a completed run the rate shows the average of the last phase (the write, or the download).
    const span = this.span;
    $("rate").textContent = kind === "done" && span && span[2] > span[0] ? rate(span[3] / ((span[2] - span[0]) / 1000)) : "—";
  }

  step(name) {
    const at = STEPS.indexOf(name);
    for (const li of $("rail").children) {
      const i = STEPS.indexOf(li.dataset.step);
      li.dataset.status = i < at ? "done" : i === at ? "active" : "";
    }
    this.phase = name;
    this.samples = [];
  }

  // Bytes moved in the current phase, for the throughput and amount readouts.
  bytes(done, total, label) {
    const now = performance.now();
    if (!this.span || this.span[4] !== label) this.span = [now, done, now, 0, label];
    this.span[2] = now;
    this.span[3] = done - this.span[1];
    this.samples.push([now, done]);
    while (this.samples.length > 2 && now - this.samples[0][0] > 2500) this.samples.shift();
    $("amount").textContent = `${mb(done)} / ${mb(total)} MB`;
    $("rate-label").textContent = label;
  }

  tick() {
    if (this.started) $("elapsed").textContent = clock(performance.now() - this.started);
    const s = this.samples;
    if (s.length > 1) {
      const dt = (s[s.length - 1][0] - s[0][0]) / 1000;
      if (dt > 0.4) $("rate").textContent = rate((s[s.length - 1][1] - s[0][1]) / dt);
    }
  }

  overall(fraction, instant = false) {
    this.target = Math.min(100, Math.max(0, fraction * 100));
    $("progress").style.width = `${Math.round(this.target * 10) / 10}%`;
    $("meter").style.setProperty("--head", `${Math.round(this.target * 10) / 10}%`);
    $("meter").setAttribute("aria-valuenow", String(Math.floor(this.target)));
    if (instant || still.matches) {
      this.shown = this.target;
      $("pct").textContent = String(Math.floor(this.shown));
      return;
    }
    if (!this.raf) this.raf = requestAnimationFrame(() => this.ease());
  }

  // The large percentage counts towards the meter instead of jumping.
  ease() {
    this.raf = 0;
    const d = this.target - this.shown;
    this.shown = Math.abs(d) < 0.2 ? this.target : this.shown + d * 0.2;
    $("pct").textContent = String(Math.floor(this.shown));
    if (this.shown !== this.target) this.raf = requestAnimationFrame(() => this.ease());
  }

  state(text, kind = "") {
    $("state").textContent = text;
    $("state").className = `state ${kind}`;
  }

  source(text) {
    $("source").textContent = text;
  }
}
