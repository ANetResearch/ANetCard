// Live row sparkline (anet-relay bench/MiniChart.tsx on lieflat marks): 1 px floor (lf-floor), a zero line when the
// series crosses zero, and the series as an lf-line polyline. Not animated: the data itself is the change.
import * as React from 'react'

export function Sparkline({ values, width = 240, height = 28, ariaLabel }: { values: readonly number[]; width?: number; height?: number; ariaLabel: string }) {
  const s = React.useMemo(() => {
    if (values.length < 2) return null
    const min = Math.min(...values)
    const max = Math.max(...values)
    const span = max - min || 1
    const pts = values.map((v, i) => `${((i / (values.length - 1)) * width).toFixed(1)},${(2 + (1 - (v - min) / span) * (height - 4)).toFixed(1)}`).join(' ')
    const zero = min < 0 && max > 0 ? 2 + (1 - (0 - min) / span) * (height - 4) : null
    return { pts, zero }
  }, [values, width, height])
  return (
    <svg className="lf-svg w-full" width="100%" height={height} viewBox={`0 0 ${width} ${height}`} preserveAspectRatio="none" role="img" aria-label={ariaLabel}>
      <line className="lf-floor" x1={0} y1={height - 0.5} x2={width} y2={height - 0.5} vectorEffect="non-scaling-stroke" />
      {s?.zero != null ? <line className="lf-grid" x1={0} y1={s.zero} x2={width} y2={s.zero} vectorEffect="non-scaling-stroke" /> : null}
      {s ? <polyline className="lf-line" points={s.pts} vectorEffect="non-scaling-stroke" style={{ strokeWidth: 1 }} /> : null}
    </svg>
  )
}
