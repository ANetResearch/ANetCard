// Shared pieces of the lieflat ports: the template's deterministic jitter, polar helper, width observer, and the
// four-part chart frame (title that states the conclusion, subtitle with legend and range, chart, source line).
import * as React from 'react'
import { cn } from '@/lib/utils'

/** lieflat rnd(i, k): deterministic jitter in [0, 1); never Math.random */
export const rnd = (i: number, k: number) => Math.abs(((i * 73856093) ^ (k * 19349663)) % 1000) / 1000
export const D2R = Math.PI / 180
export const pol = (cx: number, cy: number, r: number, deg: number): [number, number] => [cx + r * Math.cos(deg * D2R), cy + r * Math.sin(deg * D2R)]

/** Entrance delays (brief §4): dot stagger 12 ms, bar stagger 100 ms. */
export const delay = (s: number): React.CSSProperties => ({ animationDelay: `${Math.round(s * 1000)}ms` })

/** Width of an element, from a ResizeObserver (relay records/Charts.tsx). */
export function useWidth<T extends HTMLElement>(): [(el: T | null) => void, number] {
  const [el, setEl] = React.useState<T | null>(null)
  const [w, setW] = React.useState(0)
  React.useLayoutEffect(() => {
    if (!el) return
    setW(Math.round(el.getBoundingClientRect().width))
    const ro = new ResizeObserver((entries) => setW(Math.round(entries[0].contentRect.width)))
    ro.observe(el)
    return () => ro.disconnect()
  }, [el])
  return [setEl, w]
}

/** Title (conclusion) · subtitle (legend and range, joined by " · ") · chart · source line. */
export function ChartFrame({ title, subtitle, source, right, children, className }: {
  title?: React.ReactNode
  subtitle?: React.ReactNode
  source?: React.ReactNode
  right?: React.ReactNode
  children: React.ReactNode
  className?: string
}) {
  return (
    <figure className={cn('flex min-w-0 flex-col gap-3', className)}>
      {title || subtitle || right ? (
      <figcaption className="flex items-start justify-between gap-4">
        <div className="flex min-w-0 flex-col gap-0.5">
          {title ? <span className="text-hud-title font-[560] text-foreground">{title}</span> : null}
          {subtitle ? <span className="text-hud-sub text-muted-foreground">{subtitle}</span> : null}
        </div>
        {right}
      </figcaption>
      ) : null}
      {children}
      {source ? <span className="text-hud-sub text-[var(--lf-mut)]">{source}</span> : null}
    </figure>
  )
}
