// The agents' requests in the menu-bar panel: those of the ANet Inbox on this Mac and of the Inboxes this Mac belongs
// to as a desktop device (GET /api/inbox/panel, polled every 2 s while the panel is visible). The first valid answer
// from any device of the owner decides; the others are told who decided. Allowing a high-risk request takes a press
// and hold. Hidden while no Inbox is installed on this Mac.
import * as React from 'react'
import { errorText } from '@/api/client'
import { mutate, useQuery } from '@/api/store'
import type { InboxAck, InboxItem, InboxPanel } from '@/api/types'
import { ago, countdown } from '@/lib/format'
import { cn } from '@/lib/utils'
import { Button } from '@/ui/components/ui/button'
import { Card } from '@/ui/components/ui/card'
import { Input } from '@/ui/components/ui/input'
import { useNow } from '@/ui/common/hooks'
import { Icon } from '@/ui/icons'

const HOLD_MS = 1200
const RECENT_SHOWN = 3

export function AgentRequests() {
  const { data: p } = useQuery<InboxPanel>('/api/inbox/panel')
  if (!p || !p.installed) return null
  if (p.running === false) {
    return (
      <Card size="sm" className="flex-row items-center gap-2 px-3">
        <Icon icon="agent" className="size-4 text-muted-foreground" />
        <span className="text-ed-value font-medium">智能体</span>
        <span className="flex-1 text-right text-hud-sub text-muted-foreground">ANet Inbox 未运行</span>
      </Card>
    )
  }
  const asks = p.asks ?? []
  const waiting = asks.filter((a) => a.state === 'waiting').length
  return (
    <Card size="sm" className="gap-2 px-3" data-agent-requests="">
      <div className="flex items-center gap-2">
        <Icon icon="agent" className="size-4 text-muted-foreground" />
        <span className="text-ed-value font-[560]">智能体</span>
        <span className="flex-1" />
        <span className="tnum text-hud-sub text-muted-foreground">
          {waiting > 0 ? (
            <>
              <span className="text-foreground">{waiting}</span> 项待处理
            </>
          ) : (
            '无待处理请求'
          )}
        </span>
      </div>
      {asks.map((a) => (
        <RequestItem key={`${a.inbox}:${a.id}`} item={a} />
      ))}
      <Recent items={p.recent ?? []} />
      <Ask panel={p} />
    </Card>
  )
}

function RequestItem({ item }: { item: InboxItem }) {
  const now = useNow(1000)
  const ask = item.message.ask
  const [error, setError] = React.useState<string | null>(null)
  const [busy, setBusy] = React.useState(false)
  if (!ask) return null
  const high = ask.risk >= 2 || ask.kind === 'p0raw'
  const open = item.state === 'waiting'
  const left = ask.expires - now
  const answer = async (choice: number, hold: boolean) => {
    setBusy(true)
    setError(null)
    try {
      const ack = await mutate<InboxAck>('/api/inbox/answer', {
        id: item.id,
        inbox: item.inbox,
        choice,
        hold,
      })
      if (ack.accepted === false) setError(refusal(ack))
    } catch (e) {
      setError(errorText(e))
    } finally {
      setBusy(false)
    }
  }
  return (
    <div className={cn('flex flex-col gap-2 rounded-md bg-muted px-3 py-2.5', !open && 'opacity-70')} data-ask={item.id}>
      <div className="flex items-center gap-1.5 text-hud-sub text-muted-foreground">
        {high ? (
          <span className="flex shrink-0 items-center gap-1 text-foreground">
            <Icon icon="risk.high" className="size-3.5" />
            高风险
          </span>
        ) : null}
        <span className="truncate">
          {item.message.agent || '智能体'} · {item.inbox_name || '本机'}
        </span>
        <span className="flex-1" />
        {open && left > 0 ? (
          <span className="num shrink-0" aria-label="剩余时间">
            {countdown(left)}
          </span>
        ) : null}
      </div>
      <span className="line-clamp-3 text-ed-value text-foreground" data-selectable="">
        {item.message.title || item.message.text}
      </span>
      {ask.detail || ask.preview ? (
        <span className="line-clamp-3 font-mono text-hud-sub break-all text-muted-foreground" data-selectable="">
          {ask.detail || ask.preview}
        </span>
      ) : null}
      {open ? (
        <div className={cn('grid gap-2', ask.options.length === 2 ? 'grid-cols-2' : 'grid-cols-1')}>
          {order(ask.options.length, ask.deny).map((i) =>
            i === ask.deny ? (
              <Button key={i} variant="outline" size="lg" disabled={busy} onClick={() => void answer(i, false)}>
                {ask.options[i]}
              </Button>
            ) : high ? (
              <HoldButton key={i} label={ask.options[i]} disabled={busy} onHeld={() => void answer(i, true)} />
            ) : (
              <Button key={i} size="lg" disabled={busy} onClick={() => void answer(i, false)}>
                {ask.options[i]}
              </Button>
            ),
          )}
        </div>
      ) : (
        <span className="text-hud-sub text-muted-foreground">{outcome(item)}</span>
      )}
      {error ? <span className="text-hud-sub text-destructive">{error}</span> : null}
    </div>
  )
}

/** The deny option first (left), then the others in their order. */
function order(n: number, deny: number): number[] {
  const rest = Array.from({ length: n }, (_, i) => i).filter((i) => i !== deny)
  return deny >= 0 && deny < n ? [deny, ...rest] : rest
}

function refusal(ack: InboxAck): string {
  switch (ack.reason) {
    case 'needs_hold':
      return '高风险请求须长按“允许”按钮确认'
    case 'closed':
      return ack.by ? `该请求已由 ${ack.by} 处理` : '该请求已由其他设备处理'
    case 'expired':
      return '该请求已过期，按拒绝处理'
    default:
      return ack.reason ? `未被接受：${ack.reason}` : '未被接受'
  }
}

function outcome(item: InboxItem): string {
  const ask = item.message.ask!
  const v = item.verdict ?? {}
  const option = v.choice !== undefined && v.choice !== null ? ask.options[v.choice] : undefined
  switch (item.state) {
    case 'answering':
      return '正在发送答复'
    case 'answered':
      if (v.accepted === false) return v.by ? `已由 ${v.by} 先行处理` : '已由其他设备先行处理'
      return option ? `已答复：${option}` : '已答复'
    case 'closed':
      if (v.reason === 'expired') return '已过期，按拒绝处理'
      if (v.reason === 'cancelled') return '智能体已撤回该请求'
      return v.by ? `已由 ${v.by} 处理${option ? `：${option}` : ''}` : '已由其他设备处理'
    case 'expired':
      return '已过期，按拒绝处理'
    default:
      return ''
  }
}

/** A button that acts after a press and hold of HOLD_MS (pointer or Space/Enter); releasing early cancels. */
function HoldButton({ label, disabled, onHeld }: { label: string; disabled?: boolean; onHeld: () => void }) {
  const [progress, setProgress] = React.useState(0)
  const timer = React.useRef<number | null>(null)
  const started = React.useRef(0)
  const stop = React.useCallback(() => {
    if (timer.current !== null) window.cancelAnimationFrame(timer.current)
    timer.current = null
    setProgress(0)
  }, [])
  const start = () => {
    if (disabled || timer.current !== null) return
    started.current = performance.now()
    const tick = () => {
      const p = Math.min(1, (performance.now() - started.current) / HOLD_MS)
      setProgress(p)
      if (p >= 1) {
        timer.current = null
        setProgress(0)
        onHeld()
        return
      }
      timer.current = window.requestAnimationFrame(tick)
    }
    timer.current = window.requestAnimationFrame(tick)
  }
  React.useEffect(() => stop, [stop])
  return (
    <Button
      size="lg"
      disabled={disabled}
      className="relative overflow-hidden select-none"
      aria-label={`长按以${label}`}
      onPointerDown={start}
      onPointerUp={stop}
      onPointerLeave={stop}
      onPointerCancel={stop}
      onKeyDown={(e) => {
        if ((e.key === ' ' || e.key === 'Enter') && !e.repeat) {
          e.preventDefault()
          start()
        }
      }}
      onKeyUp={stop}
      onBlur={stop}
    >
      <span aria-hidden className="absolute inset-y-0 left-0 bg-primary-foreground/25" style={{ width: `${progress * 100}%` }} />
      <span className="relative">长按{label}</span>
    </Button>
  )
}

function Recent({ items }: { items: InboxItem[] }) {
  const now = useNow(30000)
  if (items.length === 0) return null
  return (
    <div className="flex flex-col gap-1 pt-1">
      <span className="text-hud-sub text-muted-foreground">最近结果</span>
      {items.slice(0, RECENT_SHOWN).map((r) => (
        <div key={`${r.inbox}:${r.id}`} className="flex items-baseline gap-2 text-hud-sub">
          <span className={cn('size-1.5 shrink-0 translate-y-[-1px] rounded-full', dot(r))} aria-hidden />
          <span className="line-clamp-2 min-w-0 flex-1 text-foreground" data-selectable="">
            {r.message.title || r.message.text}
          </span>
          <span className="shrink-0 text-muted-foreground">{ago(r.received, now)}</span>
        </div>
      ))}
    </div>
  )
}

function dot(r: InboxItem): string {
  const st = r.message.result?.state
  if (st === 'failed' || st === 'cancelled') return 'bg-destructive'
  if (st === 'done') return 'bg-foreground'
  return 'bg-muted-foreground'
}

/** A one-line request to an agent: to this Mac's Inbox, or to the Inbox this Mac belongs to. */
function Ask({ panel }: { panel: InboxPanel }) {
  const targets = React.useMemo(() => {
    const t = [{ aid: '', name: panel.name || '本机' }]
    for (const u of panel.inboxes ?? []) t.push({ aid: u.aid, name: u.name })
    return t
  }, [panel.name, panel.inboxes])
  // Default: the first Inbox this Mac belongs to (where the agents run), else this Mac's own.
  const [target, setTarget] = React.useState<string | null>(null)
  const chosen = target ?? (targets.length > 1 ? targets[1].aid : '')
  const [text, setText] = React.useState('')
  const [note, setNote] = React.useState<{ ok: boolean; text: string } | null>(null)
  const [busy, setBusy] = React.useState(false)
  const send = async () => {
    const t = text.trim()
    if (!t || busy) return
    setBusy(true)
    setNote(null)
    try {
      await mutate('/api/inbox/send', { inbox: chosen, text: t })
      setText('')
      setNote({
        ok: true,
        text: `已发送至 ${targets.find((x) => x.aid === chosen)?.name ?? '智能体'}`,
      })
    } catch (e) {
      setNote({ ok: false, text: errorText(e) })
    } finally {
      setBusy(false)
    }
  }
  return (
    <div className="flex flex-col gap-1 pt-1">
      <form
        className="flex items-center gap-1.5"
        onSubmit={(e) => {
          e.preventDefault()
          void send()
        }}
      >
        <Input
          value={text}
          maxLength={2000}
          placeholder="向智能体提出请求"
          aria-label="向智能体提出请求"
          onChange={(e) => setText(e.target.value)}
          className="h-8 min-w-0 flex-1"
        />
        <Button type="submit" variant="ghost" size="icon" disabled={busy || !text.trim()} aria-label="发送">
          <Icon icon="send" className="size-4" />
        </Button>
      </form>
      {targets.length > 1 ? (
        <div className="flex flex-wrap gap-1" role="radiogroup" aria-label="发送至">
          {targets.map((t) => (
            <button
              key={t.aid || 'self'}
              type="button"
              role="radio"
              aria-checked={t.aid === chosen}
              onClick={() => setTarget(t.aid)}
              className={cn(
                'rounded-sm px-1.5 py-0.5 text-hud-sub outline-none focus-visible:ring-2 focus-visible:ring-ring/30',
                t.aid === chosen ? 'bg-muted text-foreground' : 'text-muted-foreground hover:text-foreground',
              )}
            >
              {t.name}
            </button>
          ))}
        </div>
      ) : null}
      {note ? <span className={cn('text-hud-sub', note.ok ? 'text-muted-foreground' : 'text-destructive')}>{note.text}</span> : null}
    </div>
  )
}
