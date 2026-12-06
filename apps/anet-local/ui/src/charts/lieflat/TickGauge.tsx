// F11 Tick Gauge (lieflat basics-gallery.html "C7 · tick gauge"): a hundred ticks bent over 210°, one tick = 1 %,
// inked ticks 13 + rnd 6 long at 1 px, the rest 5 + rnd 2.5 at 0.6 px, milestone dots at 25 / 50 / 75 / 100, a bead
// at the inked tip, the value large in the centre and the remainder under it. Every length keeps the template's ratio
// to its 104-unit radius, so the dial scales without its labels colliding. Used for a download in progress.
import { delay, pol, rnd } from './core'

export function TickGauge({ value, center, sub, size = 200, ariaLabel }: {
  /** 0..100 */
  value: number
  center: string
  sub: string
  /** width in px */
  size?: number
  ariaLabel: string
}) {
  const R0 = size * 0.26 // template: 104 of 400
  const k = R0 / 104 // template unit
  const W = size
  const cx = W / 2
  const cy = R0 + 24 * k + 8
  const H = cy + Math.max(R0 * 0.42, 34) // room under the open end for the remainder line
  const A0 = -195
  const SW = 210
  const goal = Math.max(0, Math.min(100, Math.round(value)))
  const [ex, ey] = pol(cx, cy, R0 + 20 * k, A0 + (goal / 100) * SW)
  return (
    <svg className="lf-svg shrink-0" width={W} height={H} viewBox={`0 0 ${W} ${H}`} role="img" aria-label={ariaLabel}>
      {Array.from({ length: 100 }, (_, i) => {
        const a = A0 + (i / 100) * SW
        const inked = i < goal
        const len = (inked ? 13 + rnd(i + 1, 3) * 6 : 5 + rnd(i + 1, 7) * 2.5) * k
        const [x1, y1] = pol(cx, cy, R0, a)
        const [x2, y2] = pol(cx, cy, R0 + len, a)
        return (
          <line
            key={i}
            className="lf-fade"
            x1={x1}
            y1={y1}
            x2={x2}
            y2={y2}
            stroke={inked ? 'var(--lf-data)' : 'var(--lf-floor)'}
            strokeWidth={inked ? 1 : 0.6}
            style={delay(i * 0.012)}
          />
        )
      })}
      {[25, 50, 75, 100].map((m) => {
        const a = A0 + (m / 100) * SW
        const [dx, dy] = pol(cx, cy, R0 - 7 * k, a)
        const [tx, ty] = pol(cx, cy, R0 - 19 * k - 4, a)
        return (
          <g key={m}>
            <circle cx={dx} cy={dy} r={1} fill="var(--lf-faint)" />
            <text x={tx} y={ty + 3.5} fontSize={10} textAnchor="middle" className="lf-axis">
              {m}
            </text>
          </g>
        )
      })}
      {goal > 0 ? <circle className="lf-pop" cx={ex} cy={ey} r={2.4} fill="var(--lf-data)" style={delay(1.1)} /> : null}
      <text className="lf-value" x={cx} y={cy - 2} fontSize={Math.max(16, 34 * k)} textAnchor="middle">
        {center}
      </text>
      <text className="lf-axis" x={cx} y={H - 6} fontSize={10} textAnchor="middle">
        {sub}
      </text>
    </svg>
  )
}
