// F5 Tick Rows (lieflat basics-gallery.html "C1 · tick rows"): one row per category, one tick per honest unit
// (the unit is stated by the caller's subtitle), tick height 9 + rnd 6, opacity .55 + rnd .45, a dot under every fifth
// tick, the count at the row end at weight 800. The template's 6.9 px pitch shrinks only when a row would not fit.
import * as React from 'react'
import { Tooltip, TooltipContent, TooltipTrigger } from '@/ui/components/ui/tooltip'
import { delay, rnd, useWidth } from './core'

export interface TickRow {
  key: string
  label: string
  value: number
  /** shown at the row end; default the value */
  display?: string
  tip?: string
  /** the one row that carries the conclusion: full ink, no opacity jitter */
  hero?: boolean
}

/** A unit of 1, 2 or 5 x 10^k such that the longest row has at most `maxTicks` ticks. */
export function tickUnit(max: number, maxTicks: number): number {
  if (max <= maxTicks) return 1
  const steps = [1, 2, 5]
  for (let p = 1; ; p *= 10) for (const s of steps) if (max / (s * p) <= maxTicks) return s * p
}

export function TickRows({ rows, unit, labelWidth = 96, pitch = 30, mono = false, ariaLabel }: {
  rows: TickRow[]
  unit: number
  labelWidth?: number
  pitch?: number
  mono?: boolean
  ariaLabel: string
}) {
  const [ref, w] = useWidth<HTMLDivElement>()
  const X0 = labelWidth + 10
  const maxTicks = Math.max(1, ...rows.map((r) => Math.round(r.value / unit)))
  const PX = Math.min(6.9, Math.max(2.4, (w - X0 - 56) / maxTicks))
  const height = rows.length * pitch + 6
  return (
    <div ref={ref} className="w-full" style={{ height }}>
      {w > 0 ? (
        <svg className="lf-svg" width={w} height={height} viewBox={`0 0 ${w} ${height}`} role="img" aria-label={ariaLabel}>
          {rows.map((r, i) => {
            const y = 8 + i * pitch
            const ticks = Math.round(r.value / unit)
            const label = (
              <text x={labelWidth} y={y + 8} fontSize={11} textAnchor="end" className="lf-label lf-fade" fontFamily={mono ? 'var(--font-mono)' : undefined} style={delay(i * 0.1)}>
                {r.label}
              </text>
            )
            return (
              <g key={r.key}>
                {r.tip ? (
                  <Tooltip>
                    <TooltipTrigger render={<g />}>{label}</TooltipTrigger>
                    <TooltipContent side="left">{r.tip}</TooltipContent>
                  </Tooltip>
                ) : (
                  label
                )}
                <line x1={X0} y1={y + 9} x2={X0 + maxTicks * PX} y2={y + 9} stroke="var(--lf-grid)" strokeWidth={0.6} className="lf-fade" style={delay(i * 0.1)} />
                {Array.from({ length: ticks }, (_, k) => {
                  const x = X0 + k * PX + PX / 2
                  const h = 9 + rnd(k + 1, i + 2) * 6
                  return (
                    <React.Fragment key={k}>
                      <line
                        className="lf-fade"
                        x1={x}
                        y1={y + 9}
                        x2={x}
                        y2={y + 9 - h}
                        stroke="var(--lf-data)"
                        strokeWidth={0.9}
                        opacity={r.hero ? 1 : 0.55 + rnd(k + 3, i + 5) * 0.45}
                        style={delay(i * 0.1 + k * 0.012)}
                      />
                      {k % 5 === 4 ? <circle className="lf-fade" cx={x} cy={y + 13} r={0.8} fill="var(--lf-faint)" style={delay(i * 0.1 + k * 0.012)} /> : null}
                    </React.Fragment>
                  )
                })}
                <text x={X0 + ticks * PX + 8} y={y + 8} fontSize={11} className="lf-value lf-fade" style={delay(0.4 + i * 0.1)}>
                  {r.display ?? r.value}
                </text>
              </g>
            )
          })}
        </svg>
      ) : null}
    </div>
  )
}
