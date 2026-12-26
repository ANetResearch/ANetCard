// Plays what the page sends: pieces of 16-bit samples, 16 kHz, in the order in which they come. Tells the page how much is waiting.
class Ring extends AudioWorkletProcessor {
  constructor() { super(); this.d = new Float32Array(16384); this.r = this.w = 0; this.on = false; this.k = 0; this.port.onmessage = e => { const s = new Int16Array(e.data); for (let i = 0; i < s.length; i++) this.d[this.w++ & 16383] = s[i] / 32768; }; }
  process(_, [[out]]) {
    const n = out.length, have = this.w - this.r;
    if (!this.on && have > 900) this.on = true;           // after a gap it waits until there is enough again
    if (this.on && have < n) this.on = false;
    if (this.on) for (let i = 0; i < n; i++) out[i] = this.d[this.r++ & 16383];
    if (++this.k % 4 === 0) this.port.postMessage(this.w - this.r);
    return true;
  }
}
registerProcessor('ring', Ring);
