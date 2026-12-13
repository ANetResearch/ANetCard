// Background for the web flasher (site/flash.html): an isometric field of voxel
// columns drawn on a 2D canvas. The field drifts with the scroll position and
// undulates slowly; a few red voxels travel along the grid lines.
// Budget: at most 30 frames per second while scrolling and 12 when idle, a
// device pixel ratio of at most 1.25, nothing while the tab is hidden, and a
// single still frame when the reader prefers reduced motion.
(() => {
  const canvas = document.getElementById("voxels");
  if (!canvas || !canvas.getContext) return;
  const ctx = canvas.getContext("2d", { alpha: false });
  const still = matchMedia("(prefers-reduced-motion: reduce)");

  const BG = [13, 13, 15];
  // Faces of a graphite column: top, left (shadow side), right (lit side); low and high ends.
  const TOP = [[24, 26, 31], [62, 67, 76]];
  const LEFT = [[15, 16, 19], [28, 30, 35]];
  const RIGHT = [[20, 22, 26], [42, 45, 52]];
  const RED = { top: "#E93024", left: "#7A1A14", right: "#A8241B" };

  let W = 0, H = 0, dpr = 1, a = 30, b = 15, unit = 18, N = 0;
  let raf = 0, last = 0, lastScroll = -1, scrolledAt = 0, t0 = performance.now();
  let A, B, C, cx, cy, cl, cr, ch, cg;           // per-frame tables and the cells of one diagonal
  const packets = [];
  const LEVELS = 6;                               // heights are whole voxels, 0 to 5
  const mix = (c, k) => `rgb(${c[0][0] + (c[1][0] - c[0][0]) * k | 0},${c[0][1] + (c[1][1] - c[0][1]) * k | 0},` +
    `${c[0][2] + (c[1][2] - c[0][2]) * k | 0})`;
  const shades = (c) => Array.from({ length: LEVELS + 1 }, (_, h) => mix(c, Math.min(1, h / 4)));
  const TOPS = shades(TOP), LEFTS = shades(LEFT), RIGHTS = shades(RIGHT);

  function resize() {
    dpr = Math.min(window.devicePixelRatio || 1, 1.25);
    W = window.innerWidth;
    H = window.innerHeight;
    canvas.width = Math.round(W * dpr);
    canvas.height = Math.round(H * dpr);
    a = W < 720 ? 22 : 32;          // half the width of a voxel on screen
    b = a / 2;
    unit = a * 0.72;                // screen height of one voxel step
    N = Math.ceil((W / a + H / b) / 2) + 6;
    A = new Float32Array(N + 1); B = new Float32Array(N + 1); C = new Float32Array(2 * N + 2);
    cx = new Float32Array(N); cy = new Float32Array(N); cl = new Float32Array(N); cr = new Float32Array(N);
    ch = new Uint8Array(N); cg = new Float32Array(N);
    packets.length = 0;
    const count = W < 720 ? 2 : 4;
    for (let p = 0; p < count; p++) {
      packets.push({ lane: 4 + Math.floor(Math.random() * (N - 8)), axis: p % 2, speed: 5 + Math.random() * 4,
                     phase: Math.random() * 1000 });
    }
    draw(performance.now());
  }

  // Height of cell (i, j): a slow swell built from three separable waves, quantised to whole voxels.
  const height = (i, j) => Math.min(LEVELS - 1, Math.max(0, Math.round(1.6 + A[i] + B[j] + C[i + j])));

  function quad(x0, y0, x1, y1, x2, y2, x3, y3) {
    ctx.moveTo(x0, y0); ctx.lineTo(x1, y1); ctx.lineTo(x2, y2); ctx.lineTo(x3, y3); ctx.closePath();
  }

  function draw(now) {
    const t = still.matches ? 0 : (now - t0) / 1000;
    const scroll = still.matches ? 0 : window.scrollY;
    const drift = scroll * 0.28;               // the field moves at about a quarter of the page speed
    const k = Math.floor(drift / (2 * b));     // whole rows scrolled: world offset along both axes
    const frac = drift - k * 2 * b;
    for (let i = 0; i <= N; i++) {
      A[i] = 1.1 * Math.sin((i + k) * 0.21 + t * 0.35);
      B[i] = 0.9 * Math.sin((i + k) * 0.17 - t * 0.27);
    }
    for (let d = 0; d <= 2 * N + 1; d++) C[d] = 0.6 * Math.sin((d + 2 * k) * 0.09 + t * 0.18);
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.globalAlpha = 1;
    ctx.fillStyle = `rgb(${BG})`;
    ctx.fillRect(0, 0, W, H);

    // Red voxels: one per packet, with a fading trail, stepping one cell at a time (screen grid coordinates).
    const lit = new Map();
    for (const p of packets) {
      const head = Math.floor(p.phase + t * p.speed) % (N + 12) - 6;
      for (let s = 0; s < 4; s++) {
        const pos = head - s;
        const key = p.axis ? p.lane * 4096 + pos : pos * 4096 + p.lane;
        lit.set(key, Math.max(lit.get(key) || 0, 1 - s * 0.3));
      }
    }

    const ox = W / 2;
    const oy = -H * 0.35 - frac;
    for (let d = 0; d < 2 * N - 1; d++) {          // back to front: i + j = d
      const yBase = oy + d * b;
      if (yBase < -unit * 6 || yBase > H + 3 * b) continue;
      // Cells on one diagonal never overlap, so their faces are filled in batches by colour.
      let n = 0;
      const iMin = Math.max(0, d - N + 1), iMax = Math.min(d, N - 1);
      for (let i = iMin; i <= iMax; i++) {
        const j = d - i;
        const x = ox + (i - j) * a;
        if (x < -a || x > W + a) continue;
        const glow = lit.get(i * 4096 + j) || 0;
        const h = height(i, j) + (glow ? 1 : 0);
        cx[n] = x; cy[n] = yBase - h * unit; ch[n] = h; cg[n] = glow;
        cl[n] = (h - height(i, j + 1)) * unit;   // exposed depth of the left face
        cr[n] = (h - height(i + 1, j)) * unit;   // exposed depth of the right face
        n++;
      }
      // Depth fog: rows near the top of the screen fade into the background.
      const fog = Math.min(1, Math.max(0.25, (yBase + H * 0.1) / (H * 0.9)));
      ctx.globalAlpha = fog;
      for (let level = 0; level <= LEVELS; level++) {
        let any = false;
        ctx.beginPath();
        for (let c = 0; c < n; c++) {
          if (cg[c] || ch[c] !== level || cl[c] < 0.5) continue;
          quad(cx[c] - a, cy[c] + b, cx[c], cy[c] + 2 * b, cx[c], cy[c] + 2 * b + cl[c], cx[c] - a, cy[c] + b + cl[c]);
          any = true;
        }
        if (any) { ctx.fillStyle = LEFTS[level]; ctx.fill(); }
        any = false;
        ctx.beginPath();
        for (let c = 0; c < n; c++) {
          if (cg[c] || ch[c] !== level || cr[c] < 0.5) continue;
          quad(cx[c] + a, cy[c] + b, cx[c], cy[c] + 2 * b, cx[c], cy[c] + 2 * b + cr[c], cx[c] + a, cy[c] + b + cr[c]);
          any = true;
        }
        if (any) { ctx.fillStyle = RIGHTS[level]; ctx.fill(); }
        any = false;
        ctx.beginPath();
        for (let c = 0; c < n; c++) {
          if (cg[c] || ch[c] !== level) continue;
          quad(cx[c], cy[c], cx[c] + a, cy[c] + b, cx[c], cy[c] + 2 * b, cx[c] - a, cy[c] + b);
          any = true;
        }
        if (any) { ctx.fillStyle = TOPS[level]; ctx.fill(); }
      }
      for (let c = 0; c < n; c++) {
        if (!cg[c]) continue;
        ctx.globalAlpha = fog * (0.2 + 0.4 * cg[c]);
        if (cl[c] >= 0.5) {
          ctx.beginPath();
          quad(cx[c] - a, cy[c] + b, cx[c], cy[c] + 2 * b, cx[c], cy[c] + 2 * b + cl[c], cx[c] - a, cy[c] + b + cl[c]);
          ctx.fillStyle = RED.left; ctx.fill();
        }
        if (cr[c] >= 0.5) {
          ctx.beginPath();
          quad(cx[c] + a, cy[c] + b, cx[c], cy[c] + 2 * b, cx[c], cy[c] + 2 * b + cr[c], cx[c] + a, cy[c] + b + cr[c]);
          ctx.fillStyle = RED.right; ctx.fill();
        }
        ctx.beginPath();
        quad(cx[c], cy[c], cx[c] + a, cy[c] + b, cx[c], cy[c] + 2 * b, cx[c] - a, cy[c] + b);
        ctx.fillStyle = RED.top; ctx.fill();
      }
    }
    ctx.globalAlpha = 1;
  }

  function frame(now) {
    raf = 0;
    if (document.hidden || still.matches) return;
    const scroll = window.scrollY;
    if (scroll !== lastScroll) { lastScroll = scroll; scrolledAt = now; }
    const interval = now - scrolledAt < 400 ? 1000 / 30 : 1000 / 12;
    if (now - last >= interval) { last = now; draw(now); }
    raf = requestAnimationFrame(frame);
  }

  function start() {
    if (!raf && !document.hidden && !still.matches) raf = requestAnimationFrame(frame);
  }

  function stop() {
    if (raf) cancelAnimationFrame(raf);
    raf = 0;
  }

  window.addEventListener("resize", () => { resize(); start(); }, { passive: true });
  document.addEventListener("visibilitychange", () => (document.hidden ? stop() : start()));
  still.addEventListener?.("change", () => { stop(); draw(performance.now()); start(); });
  resize();
  start();
})();
