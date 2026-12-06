// F2 Hairline Line (lieflat basics-gallery.html "B2 · hairline line"): a calendar floor of one 0.6 px tick per
// bucket, a 1 px hairline drawn in, a 2.1 px dot per bucket (hollow for weekends in daily data), and the two highest
// separated peaks at r 4.2 labelled at weight 800 with a halo. Every dot is a real bucket, so every column carries a
// shadcn Tooltip with that bucket's reading.
import * as React from 'react'
import { Tooltip, TooltipContent, TooltipTrigger } from '@/ui/components/ui/tooltip'
import { delay, useWidth } from './core'

export interface LinePoint {
  v: number
  /** tooltip text of this bucket */
  tip: string
  /** daily data: weekend buckets are drawn hollow */
  hollow?: boolean
}

export function HairlineLine({ points, height = 168, xLabels = [], peaks = 2, valueLabel = (v) => String(v), compact = false, ariaLabel }: {
  points: LinePoint[]
  height?: number
  /** [index, text] under the floor */
  xLabels?: Array<[number, string]>
  peaks?: number
  valueLabel?: (v: number) => string
  compact?: boolean
  ariaLabel: string
}) {
  const [ref, w] = useWidth<HTMLDivElement>()
  const [hover, setHover] = React.useState<number | null>(null)
  const n = points.length
  const padX = compact ? 6 : 14
  const top = compact ? 16 : 22
  const base = height - (xLabels.length ? (compact ? 16 : 22) : 6)
  const step = n > 1 ? (w - padX * 2) / (n - 1) : 0
  const x = (d: number) => padX + d * step
  const max = Math.max(1, ...points.map((p) => p.v))
  const y = (v: number) => base - (v / max) * (base - top)
  // top-N peaks, at least a sixth of the span apart (the template's 5 of 30)
  const top2 = React.useMemo(() => {
    const out: number[] = []
    const gap = Math.max(2, Math.round(n / 6))
    for (const d of [...points.keys()].sort((a, b) => points[b].v - points[a].v)) {
      if (points[d].v <= 0) break
      if (out.every((t) => Math.abs(t - d) >= gap)) out.push(d)
      if (out.length === peaks) break
    }
    return out
  }, [points, n, peaks])
  const path = points.map((p, d) => `${d ? 'L' : 'M'}${x(d).toFixed(1)} ${y(p.v).toFixed(1)}`).join(' ')

  return (
    <div ref={ref} className="w-full" style={{ height }}>
      {w > 0 && n > 0 ? (
        <svg className="lf-svg" width={w} height={height} viewBox={`0 0 ${w} ${height}`} role="img" aria-label={ariaLabel}>
          {points.map((_, d) => (
            <line key={`f${d}`} className="lf-fade" x1={x(d)} y1={base} x2={x(d)} y2={base - 7} stroke="var(--lf-floor)" strokeWidth={0.6} style={delay(d * 0.008)} />
          ))}
          <line x1={padX - 6} y1={base + 0.5} x2={w - padX + 6} y2={base + 0.5} stroke="var(--lf-grid)" strokeWidth={0.8} />
          <path d={path} className="lf-draw" fill="none" stroke="var(--lf-data)" strokeWidth={1} strokeLinejoin="round" pathLength={1} />
          {points.map((p, d) => {
            const big = top2.includes(d)
            const on = hover === d
            return (
              <circle
                key={`d${d}`}
                className="lf-pop"
                cx={x(d)}
                cy={y(p.v)}
                r={big ? 4.2 : on ? 3.2 : 2.1}
                fill={p.hollow && !big ? 'var(--lf-bg)' : 'var(--lf-data)'}
                stroke="var(--lf-data)"
                strokeWidth={p.hollow && !big ? 1 : 0}
                style={delay(0.2 + d * 0.012)}
              />
            )
          })}
          {top2.map((d) => (
            <text key={`p${d}`} className="lf-value lf-halo lf-fade" x={x(d)} y={y(points[d].v) - 9} fontSize={10} textAnchor="middle" style={delay(0.9)}>
              {valueLabel(points[d].v)}
            </text>
          ))}
          {xLabels.map(([d, label], i) => (
            <text
              key={`x${d}`}
              className="lf-axis"
              x={x(Math.min(d, n - 1))}
              y={base + (compact ? 13 : 16)}
              fontSize={10}
              textAnchor={i === 0 && d === 0 ? 'start' : d >= n - 1 ? 'end' : 'middle'}
            >
              {label}
            </text>
          ))}
          {hover !== null ? <line x1={x(hover)} x2={x(hover)} y1={top - 6} y2={base} className="lf-ref" /> : null}
          {points.map((p, d) => (
            <Tooltip key={`t${d}`} onOpenChange={(open) => setHover((h) => (open ? d : h === d ? null : h))}>
              <TooltipTrigger
                render={<rect x={x(d) - step / 2} y={0} width={Math.max(step, 6)} height={base} fill="transparent" aria-label={p.tip} />}
              />
              <TooltipContent side="top">{p.tip}</TooltipContent>
            </Tooltip>
          ))}
        </svg>
      ) : null}
    </div>
  )
}
