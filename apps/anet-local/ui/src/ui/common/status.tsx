// Status glyph and word (brief §3; relay ui/relay/status.tsx LinkDot). Every state carries a shape and a word, never
// colour alone, and status never uses red: on = solid dot, busy = dashed ring, off = dim dot, idle = hollow ring,
// error = slashed ring with a bold word and a warning icon.
import * as React from 'react'
import type { Tone } from '@/copy'
import { cn } from '@/lib/utils'
import { Badge } from '@/ui/components/ui/badge'
import { Tooltip, TooltipContent, TooltipTrigger } from '@/ui/components/ui/tooltip'
import { Icon } from '@/ui/icons'
import { SwapText } from '@/ui/motion/motion'

export const StatusGlyph = React.memo(function StatusGlyph({ tone, className }: { tone: Tone; className?: string }) {
  return (
    <svg viewBox="0 0 8 8" className={cn('size-2 shrink-0', className)} aria-hidden="true" data-tone={tone}>
      {tone === 'on' ? <circle cx="4" cy="4" r="3" fill="var(--st-on)" /> : null}
      {tone === 'busy' ? <circle cx="4" cy="4" r="2.75" fill="none" stroke="var(--st-on)" strokeWidth="1" strokeDasharray="1.6 1.2" /> : null}
      {tone === 'off' ? <circle cx="4" cy="4" r="3" fill="var(--st-off)" /> : null}
      {tone === 'idle' ? <circle cx="4" cy="4" r="2.75" fill="none" stroke="var(--st-off)" strokeWidth="1" /> : null}
      {tone === 'error' ? (
        <>
          <circle cx="4" cy="4" r="2.75" fill="none" stroke="var(--foreground)" strokeWidth="1" />
          <path d="M1.6 6.4 6.4 1.6" stroke="var(--foreground)" strokeWidth="1" strokeLinecap="round" />
        </>
      ) : null}
    </svg>
  )
})

/** glyph + word; the word swaps with the 04 Text states swap recipe when it changes */
export function StatusWord({ tone, word, reason, className }: { tone: Tone; word: string; reason?: string; className?: string }) {
  const body = (
    <span
      className={cn(
        'inline-flex items-center gap-1.5 text-hud-sub whitespace-nowrap',
        tone === 'error' ? 'font-semibold text-foreground' : tone === 'on' || tone === 'busy' ? 'text-foreground' : 'text-muted-foreground',
        className,
      )}
      data-tone={tone}
    >
      {tone === 'error' ? <Icon icon="warning" className="size-3.5" /> : <StatusGlyph tone={tone} />}
      <SwapText text={word} />
    </span>
  )
  if (!reason) return body
  return (
    <Tooltip>
      <TooltipTrigger render={<span className="inline-flex cursor-default" />}>{body}</TooltipTrigger>
      <TooltipContent className="max-w-72">{reason}</TooltipContent>
    </Tooltip>
  )
}

/** status in a pill, for headers */
export function StatusPill({ tone, word, reason }: { tone: Tone; word: string; reason?: string }) {
  return (
    <Badge variant="outline" className="h-5 gap-1.5 px-2 text-hud-sub font-normal">
      <StatusWord tone={tone} word={word} reason={reason} />
    </Badge>
  )
}
