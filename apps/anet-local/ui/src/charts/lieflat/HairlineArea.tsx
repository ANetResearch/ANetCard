// F3 Hairline Area (lieflat basics-gallery.html "B3 · hairline area"): the fill is not a block of colour but one
// hairline per bucket standing from the floor to its value (0.55 px, opacity jitter .5 + rnd .45), a 1.2 px outline
// drawn in, and the peak bucket inked at 1.1 px with an r 4.2 dot and its value. Axes are never broken.
import * as React from 'react'
import { Tooltip, TooltipContent, TooltipTrigger } from '@/ui/components/ui/tooltip'
import { delay, rnd, useWidth } from './core'
import type { LinePoint } from './HairlineLine'

export function HairlineArea({ points, height = 168, xLabels = [], valueLabel = (v) => String(v), ariaLabel }: {
  points: LinePoint[]
  height?: number
  xLabels?: Array<[number, string]>
  valueLabel?: (v: number) => string
  ariaLabel: string
}) {
  const [ref, w] = useWidth<HTMLDivElement>()
  const [hover, setHover] = React.useState<number | null>(null)
  const n = points.length
  const padX = 14
  const top = 22
  const base = height - (xLabels.length ? 22 : 6)
  const step = n > 1 ? (w - padX * 2) / (n - 1) : 0
  const x = (d: number) => padX + d * step
  const max = Math.max(1, ...points.map((p) => p.v))
  const y = (v: number) => base - (v / max) * (base - top)
  const peak = points.reduce((best, p, i) => (p.v > points[best].v ? i : best), 0)
  const path = points.map((p, d) => `${d ? 'L' : 'M'}${x(d).toFixed(1)} ${y(p.v).toFixed(1)}`).join(' ')

  return (
    <div ref={ref} className="w-full" style={{ height }}>
      {w > 0 && n > 0 ? (
        <svg className="lf-svg" width={w} height={height} viewBox={`0 0 ${w} ${height}`} role="img" aria-label={ariaLabel}>
          <line x1={padX - 6} y1={base + 0.5} x2={w - padX + 6} y2={base + 0.5} stroke="var(--lf-grid)" strokeWidth={0.8} />
          {points.map((p, d) => (
            <line
              key={`h${d}`}
              className="lf-fade"
              x1={x(d)}
              y1={base}
              x2={x(d)}
              y2={y(p.v)}
              stroke={d === peak || d === hover ? 'var(--lf-data)' : 'var(--lf-data2)'}
              strokeWidth={d === peak ? 1.1 : 0.55}
              opacity={d === peak || d === hover ? 1 : 0.5 + rnd(d + 1, 7) * 0.45}
              style={delay(d * 0.014)}
            />
          ))}
          <path d={path} className="lf-draw" fill="none" stroke="var(--lf-data)" strokeWidth={1.2} strokeLinejoin="round" pathLength={1} style={delay(0.4)} />
          {points[peak].v > 0 ? (
            <>
              <circle className="lf-pop" cx={x(peak)} cy={y(points[peak].v)} r={4.2} fill="var(--lf-data)" style={delay(1.2)} />
              <text className="lf-value lf-halo lf-fade" x={x(peak)} y={y(points[peak].v) - 10} fontSize={10} textAnchor="middle" style={delay(1.3)}>
                {valueLabel(points[peak].v)}
              </text>
            </>
          ) : null}
          {xLabels.map(([d, label], i) => (
            <text key={`x${d}`} className="lf-axis" x={x(Math.min(d, n - 1))} y={base + 16} fontSize={10} textAnchor={i === 0 && d === 0 ? 'start' : d >= n - 1 ? 'end' : 'middle'}>
              {label}
            </text>
          ))}
          {points.map((p, d) => (
            <Tooltip key={`t${d}`} onOpenChange={(open) => setHover((h) => (open ? d : h === d ? null : h))}>
              <TooltipTrigger render={<rect x={x(d) - step / 2} y={0} width={Math.max(step, 4)} height={base} fill="transparent" aria-label={p.tip} />} />
              <TooltipContent side="top">{p.tip}</TooltipContent>
            </Tooltip>
          ))}
        </svg>
      ) : null}
    </div>
  )
}
