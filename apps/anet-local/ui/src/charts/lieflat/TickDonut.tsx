// F4 Tick Donut (lieflat basics-gallery.html "B4 · tick donut"): a hundred ticks around the dial, one tick = 1 %,
// segments shaded down the Graphite ramp (darkest carries the most), tick length 10 + rnd 6, a dot inside every tenth
// tick, segment labels outside on a dotted hairline, the total and its unit in the centre. Twelve o'clock is zero.
// The width follows the container; a label that would leave the frame is slid back inside along its row.
import { delay, pol, rnd, useWidth } from './core'

export interface DonutPart {
  key: string
  label: string
  value: number
}

const SHADES = ['var(--lf-ramp-5)', 'var(--lf-ramp-3)', 'var(--lf-ramp-2)', 'var(--lf-ramp-1)']

/** Largest-remainder rounding to whole percents; the sum is exactly 100 when the total is positive. */
export function percents(values: number[]): number[] {
  const total = values.reduce((a, b) => a + b, 0)
  if (total <= 0) return values.map(() => 0)
  const raw = values.map((v) => (v / total) * 100)
  const out = raw.map(Math.floor)
  let left = 100 - out.reduce((a, b) => a + b, 0)
  const order = raw.map((r, i) => [r - Math.floor(r), i] as const).sort((a, b) => b[0] - a[0])
  for (const [, i] of order) {
    if (left <= 0) break
    out[i]++
    left--
  }
  return out
}

/** rough advance width at 11 px: CJK full width, Latin and digits about 0.6 em */
const textWidth = (s: string) => [...s].reduce((a, ch) => a + (/[　-鿿＀-￯]/.test(ch) ? 11 : 6.4), 0)

export function TickDonut({ parts, center, centerSub, height = 200, ariaLabel }: {
  parts: DonutPart[]
  center: string
  centerSub: string
  height?: number
  ariaLabel: string
}) {
  const [ref, W] = useWidth<HTMLDivElement>()
  const H = height
  const cx = W / 2
  const cy = H / 2
  const R0 = Math.min(H * 0.26, Math.max(28, (W - 2 * (34 + 70)) / 2))
  const pc = percents(parts.map((p) => p.value))
  let k0 = 0
  return (
    <div ref={ref} className="w-full" style={{ height: H }}>
      {W > 0 ? (
        <svg className="lf-svg" width={W} height={H} viewBox={`0 0 ${W} ${H}`} role="img" aria-label={ariaLabel}>
          {parts.map((part, si) => {
            const v = pc[si]
            const shade = SHADES[Math.min(si, SHADES.length - 1)]
            const marks = Array.from({ length: v }, (_, k) => {
              const idx = k0 + k
              const a = idx * 3.6 - 90
              const len = 10 + rnd(idx + 1, si + 2) * 6
              const [x1, y1] = pol(cx, cy, R0, a)
              const [x2, y2] = pol(cx, cy, R0 + len, a)
              const dot = idx % 10 === 0 ? pol(cx, cy, R0 - 5, a) : null
              return (
                <g key={idx}>
                  <line className="lf-fade" x1={x1} y1={y1} x2={x2} y2={y2} stroke={shade} strokeWidth={1} style={delay(idx * 0.012)} />
                  {dot ? <circle className="lf-fade" cx={dot[0]} cy={dot[1]} r={0.8} fill="var(--lf-faint)" style={delay(idx * 0.012)} /> : null}
                </g>
              )
            })
            const mid = (k0 + v / 2) * 3.6 - 90
            const [lx0, ly] = pol(cx, cy, R0 + 32, mid)
            const [gx, gy] = pol(cx, cy, R0 + 19, mid)
            const cos = Math.cos((mid * Math.PI) / 180)
            const anchor = cos > 0.3 ? 'start' : cos < -0.3 ? 'end' : 'middle'
            const text = `${part.label} · ${v}%`
            const tw = textWidth(text)
            let lx = lx0
            if (anchor === 'start') lx = Math.min(lx0, W - 2 - tw)
            else if (anchor === 'end') lx = Math.max(lx0, 2 + tw)
            else lx = Math.min(Math.max(lx0, 2 + tw / 2), W - 2 - tw / 2)
            k0 += v
            return (
              <g key={part.key}>
                {marks}
                {v > 0 ? (
                  <>
                    <line className="lf-fade" x1={gx} y1={gy} x2={lx0} y2={ly} stroke="var(--lf-faint)" strokeWidth={0.7} strokeDasharray="1 3" style={delay(0.6 + si * 0.1)} />
                    <text className="lf-halo lf-fade" x={lx} y={ly + 4} fontSize={11} fontWeight={700} fill={shade} textAnchor={anchor} style={delay(0.65 + si * 0.1)}>
                      {text}
                    </text>
                  </>
                ) : null}
              </g>
            )
          })}
          <text className="lf-value lf-fade" x={cx} y={cy + 4} fontSize={20} textAnchor="middle" style={delay(0.9)}>
            {center}
          </text>
          <text className="lf-axis lf-fade" x={cx} y={cy + 20} fontSize={11} textAnchor="middle" style={delay(0.9)}>
            {centerSub}
          </text>
        </svg>
      ) : null}
    </div>
  )
}
