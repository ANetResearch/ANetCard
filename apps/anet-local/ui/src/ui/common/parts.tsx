// Composites on shadcn parts: honest blank value, copy button, AID, key-value rows, settings sections, brand marks,
// scope icon and the app actions bridge.
import * as React from 'react'
import { isNative, post } from '@/api/client'
import { DASH, shortAid } from '@/lib/format'
import { cn } from '@/lib/utils'
import { Button } from '@/ui/components/ui/button'
import { Tooltip, TooltipContent, TooltipTrigger } from '@/ui/components/ui/tooltip'
import { SCOPES, StateIcon } from '@/ui/icons'
import type { Scope } from '@/api/types'
import { notifyError } from './hooks'

/** App actions (main.swift appActions). In a browser the mock answers; copy falls back to the clipboard API. */
export async function appAction(action: 'open-settings' | 'close-panel' | 'quit' | 'reveal' | 'open-url' | 'open-system-settings' | 'copy', args: Record<string, unknown> = {}) {
  try {
    if (action === 'copy' && !isNative()) {
      await navigator.clipboard?.writeText(String(args.text ?? ''))
      return
    }
    await post(`/api/app/${action}`, args)
  } catch (e) {
    notifyError(e)
  }
}

/** A formatted value, or "—" whose tooltip says why it is missing (relay ui/relay/Value.tsx). */
export function Value({ value, reason, className, mono = true }: { value: React.ReactNode; reason: string; className?: string; mono?: boolean }) {
  if (value !== null && value !== undefined && value !== '' && value !== DASH) return <span className={cn(mono && 'num', className)}>{value}</span>
  return (
    <Tooltip>
      <TooltipTrigger render={<span className={cn('num cursor-help text-muted-foreground', className)} aria-label={reason} />}>{DASH}</TooltipTrigger>
      <TooltipContent>{reason}</TooltipContent>
    </Tooltip>
  )
}

/** Copy to the clipboard; the icon morphs Copy -> Check (snappy) and back after 1.6 s. */
export function CopyButton({ text, label = '复制', size = 'icon-sm' }: { text: string; label?: string; size?: 'icon-xs' | 'icon-sm' | 'icon' }) {
  const [done, setDone] = React.useState(false)
  React.useEffect(() => {
    if (!done) return
    const t = window.setTimeout(() => setDone(false), 1600)
    return () => window.clearTimeout(t)
  }, [done])
  return (
    <Tooltip>
      <TooltipTrigger
        render={
          <Button
            variant="ghost"
            size={size}
            aria-label={label}
            onClick={() => {
              void appAction('copy', { text })
              setDone(true)
            }}
          />
        }
      >
        <StateIcon icon="copy" alt={done} />
      </TooltipTrigger>
      <TooltipContent>{done ? '已复制' : label}</TooltipContent>
    </Tooltip>
  )
}

/** An AID truncated in the middle (full value in the tooltip) with a copy button; "—" with the reason when empty. */
export function Aid({ aid, reason, className }: { aid: string; reason: string; className?: string }) {
  if (!aid) return <Value value={null} reason={reason} className={className} />
  return (
    <span className={cn('inline-flex min-w-0 items-center gap-0.5', className)}>
      <Tooltip>
        <TooltipTrigger render={<span className="num min-w-0 truncate text-[11px] leading-4" data-selectable="" />}>{shortAid(aid)}</TooltipTrigger>
        <TooltipContent className="num max-w-none">{aid}</TooltipContent>
      </Tooltip>
      <CopyButton text={aid} label="复制 AID" size="icon-xs" />
    </span>
  )
}

/** Sharing scope icon: one slot that morphs Lock -> Users -> Globe. */
export function ScopeIcon({ scope, className }: { scope: Scope; className?: string }) {
  return <StateIcon icon="share.scope" node={SCOPES[scope]} className={className} />
}

/** Label / value rows of a definition list. */
export function KV({ rows, className, labelWidth = 'w-28' }: { rows: Array<[React.ReactNode, React.ReactNode] | null | false>; className?: string; labelWidth?: string }) {
  return (
    <dl className={cn('flex flex-col', className)}>
      {rows.filter(Boolean).map((r, i) => {
        const [k, v] = r as [React.ReactNode, React.ReactNode]
        return (
          <div key={i} className="flex min-h-8 items-center gap-3 border-b border-dotted border-border py-1.5 last:border-b-0">
            <dt className={cn('shrink-0 text-hud-sub text-muted-foreground', labelWidth)}>{k}</dt>
            <dd className="flex min-w-0 flex-1 items-center gap-1.5 text-ed-value">{v}</dd>
          </div>
        )
      })}
    </dl>
  )
}

/** A settings section: a heading (title, one-line description, actions on the right) above one panel. `flush`
 *  drops the panel's padding for lists whose rows carry their own. */
export function Section({ title, description, action, children, className, contentClassName, flush = false }: {
  title?: React.ReactNode
  description?: React.ReactNode
  action?: React.ReactNode
  children?: React.ReactNode
  className?: string
  contentClassName?: string
  flush?: boolean
}) {
  return (
    <section className={cn('flex min-w-0 flex-col gap-3', className)}>
      {title || description || action ? (
        <div className="flex min-h-7 items-end gap-4 px-0.5">
          <div className="flex min-w-0 flex-1 flex-col gap-1">
            {title ? <h2 className="text-hud-title font-[600] text-foreground">{title}</h2> : null}
            {description ? <p className="max-w-[78ch] text-hud-sub text-muted-foreground">{description}</p> : null}
          </div>
          {action ? <div className="flex shrink-0 items-center gap-2">{action}</div> : null}
        </div>
      ) : null}
      {children ? <div className={cn('panel min-w-0', !flush && 'px-5 py-4', contentClassName)}>{children}</div> : null}
    </section>
  )
}

/** A KPI: caption, large mono number, secondary line. */
export function Kpi({ label, children, sub, className }: { label: string; children: React.ReactNode; sub?: React.ReactNode; className?: string }) {
  return (
    <div className={cn('flex min-w-0 flex-col gap-0.5', className)}>
      <span className="cap">{label}</span>
      <span className="num text-hud-kpi font-medium text-foreground">{children}</span>
      {sub ? <span className="truncate text-hud-sub text-muted-foreground">{sub}</span> : null}
    </div>
  )
}

/** The ANet smiley (brand §8): light face on light backgrounds, dark face (own plate) on dark; never recoloured. */
export function Smiley({ size = 24, className }: { size?: number; className?: string }) {
  return (
    <span className={cn('inline-flex shrink-0', className)} style={{ width: size, height: size * (1210 / 1194) }} aria-label="ANet" role="img">
      <img src="./brand/anet-smiley-light.svg" alt="" width={size} className="block dark:hidden" draggable={false} />
      <img src="./brand/anet-smiley-dark.svg" alt="" width={size} className="hidden dark:block" draggable={false} />
    </span>
  )
}

/** The Agent Network badge (brand §8): at least 160 px wide, a quarter of its height clear on every side. */
export function NetworkBadge({ width = 200 }: { width?: number }) {
  const h = (width * 493) / 2846
  return (
    <span className="inline-flex" style={{ padding: h / 4 }}>
      <img src="./brand/anet-logo.svg" alt="Agent Network" width={width} height={h} draggable={false} className="block" />
    </span>
  )
}

/** "Reveal in Finder" for a path. */
export function RevealButton({ path, label = '在访达中显示' }: { path: string; label?: string }) {
  return (
    <Tooltip>
      <TooltipTrigger render={<Button variant="ghost" size="icon-sm" aria-label={label} onClick={() => void appAction('reveal', { path })} />}>
        <StateIcon icon="reveal" />
      </TooltipTrigger>
      <TooltipContent>{label}</TooltipContent>
    </Tooltip>
  )
}

/** A mono path with copy and reveal buttons. */
export function PathRow({ path, reveal = true }: { path: string; reveal?: boolean }) {
  return (
    <span className="flex min-w-0 flex-1 items-center gap-1">
      <span className="num min-w-0 flex-1 truncate text-ed-value" title={path} data-selectable="">
        {path || DASH}
      </span>
      {path ? <CopyButton text={path} label="复制路径" size="icon-xs" /> : null}
      {path && reveal ? <RevealButton path={path} /> : null}
    </span>
  )
}
