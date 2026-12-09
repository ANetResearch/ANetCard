// The menu-bar panel (/panel, 380 x 580, opaque). Header: smiley, name, node status, settings. Body: the pairing
// request when one waits; the agents' requests (ANet Inbox) when an Inbox is installed; the node, the cards and the local model; the last 24 hours in three numbers; the services
// with their switches. Footer: open settings, quit. Everything comes from GET /api/status, polled every 2 s while the
// panel is visible.
import * as React from 'react'
import { mutate, useQuery } from '@/api/store'
import type { PairingSession, Service, Status } from '@/api/types'
import { LLM_PHASE_LONGEST, LLM_WORD, SERVICE_ICON, engineTitle, hubWord, llmPhase, nodeState } from '@/copy'
import { T } from '@/text'
import { code6, countdown, ms, pct } from '@/lib/format'
import { cn } from '@/lib/utils'
import { Button } from '@/ui/components/ui/button'
import { Card } from '@/ui/components/ui/card'
import { Progress } from '@/ui/components/ui/progress'
import { ScrollArea } from '@/ui/components/ui/scroll-area'
import { Skeleton } from '@/ui/components/ui/skeleton'
import { Switch } from '@/ui/components/ui/switch'
import { Tooltip, TooltipContent, TooltipTrigger } from '@/ui/components/ui/tooltip'
import { useAction, useNow } from '@/ui/common/hooks'
import { AgentRequests } from './AgentRequests'
import { appAction, Smiley } from '@/ui/common/parts'
import { StatusPill, StatusWord } from '@/ui/common/status'
import { Icon, StateIcon } from '@/ui/icons'
import { SubtleNumber, SwapText, ThinkingStatus, staggerStyle, switchInitProps, usePopoverMotion, useStaggerReveal } from '@/ui/motion/motion'

const openSettings = (page?: string) => void appAction('open-settings', page ? { page } : {})

export function Panel() {
  const root = React.useRef<HTMLDivElement>(null)
  usePopoverMotion(root)
  const { data: s, error } = useQuery<Status>('/api/status')
  const node = nodeState(s?.node)

  return (
    <div ref={root} className="t-dropdown panel-root flex h-full flex-col" data-origin="top-center">
      <header className="flex h-11 shrink-0 items-center gap-2.5 px-3 hairline-b">
        <Smiley size={24} />
        <span className="text-hud-title font-[560] text-foreground">ANet Local</span>
        <StatusPill tone={node.tone} word={node.word} reason={s?.node.message || undefined} />
        <span className="flex-1" />
        <Tooltip>
          <TooltipTrigger render={<Button variant="ghost" size="icon" aria-label="打开设置" onClick={() => openSettings()} />}>
            <Icon icon="settings" className="size-4" />
          </TooltipTrigger>
          <TooltipContent side="bottom">打开设置</TooltipContent>
        </Tooltip>
      </header>

      <ScrollArea className="min-h-0 flex-1">
        <div className="flex flex-col gap-2 p-3">
          {error && !s ? <ConnectionError text={error.text} /> : null}
          {s ? <PairingBanner s={s} /> : null}
          {s ? <AgentRequests /> : null}
          {s ? <Health s={s} /> : <PanelSkeleton />}
          {s ? <UsageBlock s={s} /> : null}
          {s ? <ServiceList services={s.services} /> : null}
        </div>
      </ScrollArea>

      <footer className="flex h-11 shrink-0 items-center gap-1 px-2 hairline-t">
        <Button variant="ghost" size="lg" onClick={() => openSettings()}>
          <Icon icon="settings" data-icon="inline-start" />
          打开设置
        </Button>
        <span className="flex-1 truncate text-center text-hud-sub text-muted-foreground">{s ? `v${s.version}` : ''}</span>
        <Button variant="ghost" size="lg" onClick={() => void appAction('quit')}>
          <Icon icon="quit" data-icon="inline-start" />
          退出 ANet Local
        </Button>
      </footer>
    </div>
  )
}

function ConnectionError({ text }: { text: string }) {
  return (
    <Card size="sm" className="flex-row items-start gap-2 px-3">
      <Icon icon="warning" className="mt-0.5 size-4" />
      <div className="flex flex-col gap-0.5">
        <span className="text-ed-value font-medium">无法读取状态</span>
        <span className="text-hud-sub text-muted-foreground">{text}</span>
      </div>
    </Card>
  )
}

function PanelSkeleton() {
  return (
    <div className="flex flex-col gap-2">
      <Skeleton className="h-[88px] rounded-lg" />
      <Skeleton className="h-[148px] rounded-lg" />
      <Skeleton className="h-[220px] rounded-lg" />
    </div>
  )
}

// ---- pairing: the critical moment, so the code is large, mono, and the decision is two buttons ----
function PairingBanner({ s }: { s: Status }) {
  const now = useNow(1000)
  const pending = s.pairing.sessions.filter((x) => !x.done && !x.rejected)
  if (pending.length === 0) return null
  const session = pending[pending.length - 1]
  const left = s.pairing.open ? s.pairing.until - now : 0
  return <PairingCard session={session} left={left} more={pending.length - 1} />
}

function PairingCard({ session, left, more }: { session: PairingSession; left: number; more: number }) {
  const [answer, pending] = useAction((accept: boolean) => mutate(`/api/cards/pair/${session.id}`, { accept }))
  return (
    <Card size="sm" className="gap-3 px-3 ring-foreground/25" data-pairing="">
      <div className="flex items-center gap-2">
        <Icon icon="device.card" className="size-4" />
        <span className="text-ed-value font-[560]">配对请求</span>
        <span className="text-hud-sub text-muted-foreground">
          ANet Card <span className="num">{session.card}</span>
        </span>
        <span className="flex-1" />
        {left > 0 ? (
          <span className="num text-hud-sub text-muted-foreground" aria-label="配对窗口剩余时间">
            {countdown(left)}
          </span>
        ) : null}
      </div>
      <div className="flex flex-col items-center gap-1 rounded-md bg-muted px-3 py-3">
        <span className="code-big text-[30px] leading-9 font-semibold text-foreground" data-selectable="" aria-label={`配对码 ${session.code.split('').join(' ')}`}>
          {code6(session.code)}
        </span>
        <span className="text-hud-sub text-muted-foreground">{T['panel.pair_hint']}</span>
      </div>
      {session.confirmed ? (
        <div className="flex h-7 items-center justify-center gap-2 text-hud-sub">
          <ThinkingStatus text="已确认，正在等待卡片确认" longest="已确认，正在等待卡片确认" />
        </div>
      ) : (
        <div className="grid grid-cols-2 gap-2">
          <Button variant="outline" size="lg" disabled={pending} onClick={() => void answer(false)}>
            拒绝
          </Button>
          <Button size="lg" disabled={pending} onClick={() => void answer(true)}>
            <Icon icon="check" data-icon="inline-start" />
            确认配对
          </Button>
        </div>
      )}
      {more > 0 ? (
        <button type="button" className="text-left text-hud-sub text-muted-foreground underline-offset-2 hover:underline" onClick={() => openSettings('cards')}>
          另有 {more} 个配对请求，在设置窗口中处理
        </button>
      ) : null}
    </Card>
  )
}

// ---- status: the node, the cards, the local model ----
function Health({ s }: { s: Status }) {
  const node = nodeState(s.node)
  const online = s.cards.filter((c) => c.online).length
  const gw = s.gateway
  return (
    <Card size="sm" className="gap-0 py-1">
      <Row
        icon={<StateIcon icon="net.online" alt={!s.node.running} spring="smooth" className="size-4" />}
        title="ANet 节点"
        sub={s.node.running ? hubWord(s.node.hubState) : s.node.message || '节点未运行'}
        right={<StatusWord tone={node.tone} word={node.word} reason={s.node.message || undefined} />}
        onClick={() => openSettings('diagnostics.status')}
      />
      <Row
        icon={<Icon icon="device.card" className="size-4" />}
        title="ANet Card"
        sub={gw.listening ? <span>网关 <span className="num">{gw.addresses[0] ?? '127.0.0.1'}:{gw.port}</span></span> : `网关未监听：${gw.error || '端口不可用'}`}
        right={
          <span className="tnum text-hud-sub text-muted-foreground">
            <span className="text-foreground">{online}</span> / {s.cards.length} 在线
          </span>
        }
        onClick={() => openSettings('cards')}
      />
      <ModelRow s={s} />
    </Card>
  )
}

function Row({ icon, title, sub, right, onClick }: { icon: React.ReactNode; title: React.ReactNode; sub?: React.ReactNode; right?: React.ReactNode; onClick?: () => void }) {
  return (
    <button type="button" onClick={onClick} className="row-hover flex min-h-11 w-full items-center gap-2.5 rounded-md px-3 py-1.5 text-left outline-none focus-visible:ring-2 focus-visible:ring-ring/30">
      <span className="flex size-4 shrink-0 items-center justify-center text-muted-foreground">{icon}</span>
      <span className="flex min-w-0 flex-1 flex-col">
        <span className="text-ed-value font-medium text-foreground">{title}</span>
        {sub ? <span className="truncate text-hud-sub text-muted-foreground">{sub}</span> : null}
      </span>
      {right}
    </button>
  )
}

// ---- the last 24 hours: three numbers ----
function UsageBlock({ s }: { s: Status }) {
  const { totals } = s.usage
  return (
    <Card size="sm" className="gap-2 px-3">
      <div className="flex items-center justify-between">
        <span className="cap">最近 24 小时</span>
        <Button variant="link" size="xs" className="h-auto px-0 text-hud-sub text-muted-foreground" onClick={() => openSettings('diagnostics.usage')}>
          详细用量
        </Button>
      </div>
      <div className="grid grid-cols-3 gap-2">
        <Metric label="调用">
          <SubtleNumber value={totals.calls} />
        </Metric>
        <Metric label="失败" sub={totals.calls ? pct(totals.failures, totals.calls) : undefined}>
          <SubtleNumber value={totals.failures} />
        </Metric>
        <Metric label="平均耗时">
          <SubtleNumber value={totals.avgMs} format={(n) => ms(n)} />
        </Metric>
      </div>
    </Card>
  )
}

function Metric({ label, sub, children }: { label: string; sub?: string; children: React.ReactNode }) {
  return (
    <div className="flex min-w-0 flex-col">
      <span className="cap">{label}</span>
      <span className="flex items-baseline gap-1.5">
        <span className="num text-[17px] leading-6 font-medium text-foreground">{children}</span>
        {sub ? <span className="num text-hud-sub text-muted-foreground">{sub}</span> : null}
      </span>
    </div>
  )
}

// ---- services ----
function ServiceList({ services }: { services: Service[] }) {
  const list = React.useRef<HTMLDivElement>(null)
  useStaggerReveal(list, services.length)
  const enabled = services.filter((x) => x.enabled).length
  return (
    <Card size="sm" className="gap-1 pt-2.5 pb-1">
      <div className="flex items-center justify-between px-3 pb-1">
        <span className="cap">服务</span>
        <span className="tnum text-hud-sub text-muted-foreground">
          {enabled} / {services.length} 项已启用
        </span>
      </div>
      <div ref={list} className="t-stagger flex flex-col">
        {services.map((svc, i) => (
          <ServiceRow key={svc.key} svc={svc} i={i} />
        ))}
      </div>
    </Card>
  )
}

function ServiceRow({ svc, i }: { svc: Service; i: number }) {
  const [want, setWant] = React.useState<boolean | null>(null)
  const [toggle] = useAction(async (enabled: boolean) => {
    setWant(enabled)
    try {
      await mutate(`/api/services/${svc.key}`, { enabled })
    } finally {
      setWant(null)
    }
  })
  const on = want ?? svc.enabled
  const sub = !svc.enabled ? '未启用' : !svc.ready && svc.note ? svc.note : engineTitle(svc)
  return (
    <div className="t-stagger-line row-hover flex h-10 items-center gap-2.5 rounded-md px-3" style={staggerStyle(i)} data-service={svc.key}>
      <Icon icon={SERVICE_ICON[svc.key] ?? 'service'} className={cn('size-4 shrink-0', on ? 'text-foreground' : 'text-muted-foreground')} />
      <button type="button" className="flex min-w-0 flex-1 flex-col text-left outline-none" onClick={() => openSettings('services')}>
        <span className={cn('text-ed-value', on ? 'text-foreground' : 'text-muted-foreground')}>{svc.title}</span>
        <span className="flex items-center gap-1 truncate text-hud-sub text-muted-foreground">
          {svc.enabled && !svc.ready ? <Icon icon="warning" className="size-3" /> : null}
          <span className="truncate">{sub}</span>
        </span>
      </button>
      <Switch size="sm" checked={on} onCheckedChange={(v) => void toggle(v)} aria-label={`启用${svc.title}`} {...switchInitProps} />
    </div>
  )
}

// ---- local model ----
function ModelRow({ s }: { s: Status }) {
  const l = s.llm
  const word = LLM_WORD[l.state]
  const busy = l.state === 'starting' || l.state === 'installing'
  const live = l.state === 'running' || l.state === 'starting'
  const { phase, amount } = llmPhase(l)
  const [act, pending] = useAction((action: 'start' | 'stop') => mutate(`/api/engines/mlx/${action}`))
  const canToggle = l.state === 'running' || l.state === 'starting' || l.state === 'installed' || (l.state === 'failed' && l.installedModels.includes(l.model.id))
  return (
    <div className="flex flex-col gap-2 px-3 py-1.5" data-llm={l.state}>
      <div className="flex min-h-8 items-center gap-2.5">
        <StateIcon icon="model.state" alt={!live} spring="smooth" className="size-4 shrink-0 text-muted-foreground" />
        <div className="flex min-w-0 flex-1 flex-col">
          <span className="text-ed-value font-medium">本机大模型</span>
          <span className="truncate text-hud-sub text-muted-foreground">
            {busy ? (
              <ThinkingStatus text={phase} longest={LLM_PHASE_LONGEST} />
            ) : l.state === 'failed' ? (
              <span title={l.detail}>{l.detail || '启动失败'}</span>
            ) : (
              <SwapText text={l.state === 'absent' ? '尚未安装模型' : `${l.model.title} · ${l.model.size}`} />
            )}
          </span>
        </div>
        {!busy ? <StatusWord tone={word.tone} word={word.word} /> : null}
        {l.state === 'installing' ? null : l.state === 'absent' ? (
          <Button variant="outline" size="sm" onClick={() => openSettings('models')}>
            安装模型
          </Button>
        ) : (
          <Tooltip>
            <TooltipTrigger
              render={
                <Button
                  variant={live ? 'secondary' : 'default'}
                  size="icon"
                  disabled={!canToggle || pending}
                  aria-label={live ? '停止本机大模型' : '启动本机大模型'}
                  onClick={() => void act(live ? 'stop' : 'start')}
                />
              }
            >
              <StateIcon icon="model.toggle" alt={live} className="size-3.5" />
            </TooltipTrigger>
            <TooltipContent side="left">{live ? '停止' : '启动'}</TooltipContent>
          </Tooltip>
        )}
      </div>
      {l.state === 'installing' ? (
        <div className="flex items-center gap-3 pl-[26px]">
          <Progress value={Math.round(l.progress * 100)} className="flex-1" aria-label="安装进度" />
          <span className="tnum shrink-0 text-right text-hud-sub text-muted-foreground">
            {amount ? `${amount} · ` : ''}
            {Math.round(l.progress * 100)}%
          </span>
        </div>
      ) : null}
    </div>
  )
}

