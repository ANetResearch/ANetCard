// Pieces shared by the settings pages: page introduction, loading skeleton, load error, empty state, inline results,
// list rows, instrument readouts, segmented tabs and the switch row used by settings that apply at once.
import * as React from 'react'
import type { ApiError } from '@/api/client'
import { cn } from '@/lib/utils'
import { Alert, AlertDescription, AlertTitle } from '@/ui/components/ui/alert'
import { Empty, EmptyDescription, EmptyHeader, EmptyMedia, EmptyTitle } from '@/ui/components/ui/empty'
import { Skeleton } from '@/ui/components/ui/skeleton'
import { Switch } from '@/ui/components/ui/switch'
import { ToggleGroup, ToggleGroupItem } from '@/ui/components/ui/toggle-group'
import { Icon, type IconKey } from '@/ui/icons'
import { switchInitProps } from '@/ui/motion/motion'

/** The first line of a page: what the page is for, and the page's own controls (tabs, filters) on the right. */
export function PageIntro({ text, children }: { text: string; children?: React.ReactNode }) {
  return (
    <div className="-mb-2 flex min-h-8 flex-wrap items-center gap-x-6 gap-y-3">
      <p className="max-w-[720px] min-w-0 flex-1 text-ed-value text-muted-foreground">{text}</p>
      {children ? <div className="flex shrink-0 items-center gap-2">{children}</div> : null}
    </div>
  )
}

/** Tabs of a page, drawn as a segmented control. */
export function Segmented<V extends string>({ value, options, onChange, label, size = 'default' }: {
  value: V
  options: ReadonlyArray<{ id: V; label: string }>
  onChange: (v: V) => void
  label: string
  size?: 'default' | 'sm'
}) {
  return (
    <ToggleGroup
      value={[value]}
      onValueChange={(v) => {
        const next = v[0] as V | undefined
        if (next && next !== value) onChange(next)
      }}
      variant="outline"
      size={size}
      spacing={0}
      aria-label={label}
      className="segmented"
    >
      {options.map((o) => (
        <ToggleGroupItem key={o.id} value={o.id} className="px-3.5">
          {o.label}
        </ToggleGroupItem>
      ))}
    </ToggleGroup>
  )
}

export function PageSkeleton() {
  return (
    <div className="flex flex-col gap-6" aria-busy="true">
      <Skeleton className="h-[96px] rounded-[10px]" />
      <Skeleton className="h-[220px] rounded-[10px]" />
      <Skeleton className="h-[160px] rounded-[10px]" />
    </div>
  )
}

/** A page whose data failed to load. */
export function LoadError({ error }: { error: ApiError }) {
  return (
    <Alert>
      <Icon icon="warning" />
      <AlertTitle>无法读取数据</AlertTitle>
      <AlertDescription>{error.text}</AlertDescription>
    </Alert>
  )
}

/** Wraps a page body: skeleton while loading, the error when there is no data. */
export function Loaded<T>({ q, children }: { q: { data: T | undefined; error: ApiError | null }; children: (data: T) => React.ReactNode }) {
  if (q.data !== undefined && q.data !== null) return <>{children(q.data)}</>
  if (q.error) return <LoadError error={q.error} />
  return <PageSkeleton />
}

export function EmptyState({ icon, title, description, children, className }: { icon: IconKey; title: string; description?: string; children?: React.ReactNode; className?: string }) {
  return (
    <Empty className={cn('gap-3 py-10', className)}>
      <EmptyHeader>
        <EmptyMedia variant="icon">
          <Icon icon={icon} />
        </EmptyMedia>
        <EmptyTitle className="text-ed-value font-[600]">{title}</EmptyTitle>
        {description ? <EmptyDescription className="max-w-[44ch] text-hud-sub">{description}</EmptyDescription> : null}
      </EmptyHeader>
      {children}
    </Empty>
  )
}

/** Inline result of a test or trial: success (check) or failure (warning), never red for status. */
export function ResultAlert({ ok, title, children }: { ok: boolean; title: string; children?: React.ReactNode }) {
  return (
    <Alert data-ok={ok ? '' : undefined}>
      <Icon icon={ok ? 'success' : 'warning'} />
      <AlertTitle>{title}</AlertTitle>
      {children ? <AlertDescription className="text-foreground/80">{children}</AlertDescription> : null}
    </Alert>
  )
}

/** Rows of a list panel, separated by hairlines. */
export function Rows({ children, className }: { children: React.ReactNode; className?: string }) {
  return <div className={cn('flex flex-col divide-y divide-border', className)}>{children}</div>
}

/** One row: an optional leading icon, a title with a secondary line, and trailing content. */
export function Row({ icon, title, sub, children, className, onClick, ...rest }: {
  icon?: React.ReactNode
  title: React.ReactNode
  sub?: React.ReactNode
  children?: React.ReactNode
  className?: string
  onClick?: () => void
} & Omit<React.HTMLAttributes<HTMLDivElement>, 'title' | 'onClick'>) {
  const body = (
    <>
      {icon ? <span className="flex size-4 shrink-0 items-center justify-center text-muted-foreground">{icon}</span> : null}
      <span className="flex min-w-0 flex-1 flex-col gap-0.5">
        <span className="min-w-0 truncate text-ed-value font-[520] text-foreground">{title}</span>
        {sub ? <span className="min-w-0 truncate text-hud-sub text-muted-foreground">{sub}</span> : null}
      </span>
      {children}
    </>
  )
  const cls = cn('flex min-h-[52px] w-full items-center gap-3.5 px-5 py-2.5 text-left', className)
  if (onClick) {
    return (
      <div {...rest} className={cls}>
        <button type="button" onClick={onClick} className="-my-2.5 -ml-1 flex min-w-0 flex-1 items-center gap-3.5 rounded-md py-2.5 pl-1 text-left outline-none focus-visible:ring-2 focus-visible:ring-ring/30">
          {body}
        </button>
      </div>
    )
  }
  return (
    <div {...rest} className={cls}>
      {body}
    </div>
  )
}

/** Instrument readouts in one panel, divided by hairlines. */
export function Readouts({ children, className, bare = false }: { children: React.ReactNode; className?: string; bare?: boolean }) {
  return <div className={cn(!bare && 'panel', 'grid auto-cols-fr grid-flow-col divide-x divide-border', className)}>{children}</div>
}

/** One readout: caption, value, a quiet line; a button when it leads somewhere. */
export function Readout({ label, value, sub, onClick }: { label: React.ReactNode; value: React.ReactNode; sub?: React.ReactNode; onClick?: () => void }) {
  const body = (
    <>
      <span className="cap flex items-center gap-1.5">{label}</span>
      <span className="text-[17px] leading-6 font-[560] tracking-[-0.01em] text-foreground">{value}</span>
      {sub ? <span className="min-w-0 truncate text-hud-sub text-muted-foreground">{sub}</span> : null}
    </>
  )
  const cls = 'flex min-w-0 flex-col gap-1 px-5 py-4 text-left'
  if (!onClick) return <div className={cls}>{body}</div>
  return (
    <button type="button" onClick={onClick} className={cn(cls, 'readout-link outline-none focus-visible:ring-2 focus-visible:ring-ring/30 focus-visible:ring-inset')}>
      {body}
    </button>
  )
}

/** A setting that applies at once: title, explanation, switch. */
export function SwitchRow({ title, description, checked, disabled, onChange }: { title: string; description?: string; checked: boolean; disabled?: boolean; onChange: (v: boolean) => void }) {
  const id = React.useId()
  return (
    <div className="flex min-h-[60px] items-center gap-6 px-5 py-3">
      <label htmlFor={id} className="flex min-w-0 flex-1 flex-col gap-0.5">
        <span className="text-ed-value font-[520] text-foreground">{title}</span>
        {description ? <span className="text-hud-sub text-muted-foreground">{description}</span> : null}
      </label>
      <Switch id={id} checked={checked} disabled={disabled} onCheckedChange={(v) => onChange(v)} {...switchInitProps} />
    </div>
  )
}

/** Label / value rows inside a panel (definition list). */
export function Facts({ rows, labelWidth = 'w-32' }: { rows: Array<[React.ReactNode, React.ReactNode] | null | false>; labelWidth?: string }) {
  return (
    <dl className="flex flex-col divide-y divide-border">
      {rows.filter(Boolean).map((r, i) => {
        const [k, v] = r as [React.ReactNode, React.ReactNode]
        return (
          <div key={i} className="flex min-h-11 items-center gap-4 px-5 py-2">
            <dt className={cn('shrink-0 text-hud-sub text-muted-foreground', labelWidth)}>{k}</dt>
            <dd className="flex min-w-0 flex-1 items-center gap-1.5 text-ed-value">{v}</dd>
          </div>
        )
      })}
    </dl>
  )
}
