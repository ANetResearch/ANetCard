// 服务: every service as a row of one list. The row carries the state, the calls of the last 24 hours, the sharing
// scope and the switch; opened, it shows the engine choice with each engine's readiness, the sharing scope with the
// designated users, the capabilities and a trial form. (Sharing had a page of its own before; the node's resulting
// access policy is under 诊断.)
import * as React from 'react'
import { mutate, useQuery } from '@/api/store'
import type { Scope, Service } from '@/api/types'
import { PERSONAL_DATA_NOT_PUBLIC, SCOPE, SERVICE_ICON, engineTitle } from '@/copy'
import { T, serviceSummary } from '@/text'
import { int, shortAid } from '@/lib/format'
import { cn } from '@/lib/utils'
import { Button } from '@/ui/components/ui/button'
import { Collapsible, CollapsibleContent, CollapsibleTrigger } from '@/ui/components/ui/collapsible'
import { InputGroup, InputGroupAddon, InputGroupButton, InputGroupInput } from '@/ui/components/ui/input-group'
import { RadioGroup, RadioGroupItem } from '@/ui/components/ui/radio-group'
import { Switch } from '@/ui/components/ui/switch'
import { ToggleGroup, ToggleGroupItem } from '@/ui/components/ui/toggle-group'
import { Tooltip, TooltipContent, TooltipTrigger } from '@/ui/components/ui/tooltip'
import { useAction } from '@/ui/common/hooks'
import { CopyButton, ScopeIcon, Section } from '@/ui/common/parts'
import { StatusWord } from '@/ui/common/status'
import { Icon, StateIcon } from '@/ui/icons'
import { staggerStyle, switchInitProps, useStaggerReveal } from '@/ui/motion/motion'
import type { PageProps } from '../Settings'
import { Loaded, PageIntro } from '../shared'
import { CapabilityBadge, TRIABLE, TryPanel } from '../try'

export function ServicesPage({ go }: PageProps) {
  const q = useQuery<{ services: Service[] }>('/api/services')
  const [open, setOpen] = React.useState<string | null>(null)
  const list = React.useRef<HTMLDivElement>(null)
  useStaggerReveal(list, !!q.data)
  return (
    <>
      <PageIntro text={T['services.intro']} />
      <Loaded q={q}>
        {({ services }) => (
          <Section
            title={`${services.filter((x) => x.enabled).length} 项已启用，共 ${services.length} 项`}
            description={T['services.list_desc']}
            flush
          >
            <div ref={list} className="t-stagger flex flex-col divide-y divide-border">
              {services.map((svc, i) => (
                <div key={svc.key} className="t-stagger-line" style={staggerStyle(i)}>
                  <ServiceRow svc={svc} open={open === svc.key} onOpen={(o) => setOpen(o ? svc.key : null)} go={go} />
                </div>
              ))}
            </div>
          </Section>
        )}
      </Loaded>
    </>
  )
}

export function useServicePatch(key: string) {
  return useAction((patch: Partial<Pick<Service, 'enabled' | 'scope' | 'engine' | 'peers'>>) => mutate(`/api/services/${key}`, patch, '/api/services'))
}

export function ScopeToggle({ svc, size = 'default' }: { svc: Service; size?: 'default' | 'sm' }) {
  const [patch, pending] = useServicePatch(svc.key)
  const [want, setWant] = React.useState<Scope | null>(null)
  const value = want ?? svc.scope
  const set = async (scope: Scope) => {
    setWant(scope)
    await patch({ scope })
    setWant(null)
  }
  return (
    <ToggleGroup
      value={[value]}
      onValueChange={(v) => {
        const next = v[0] as Scope | undefined
        if (next && next !== value) void set(next)
      }}
      variant="outline"
      size={size}
      spacing={0}
      disabled={pending}
      aria-label={`${svc.title}的共享范围`}
    >
      {(['mine', 'people', 'public'] as const).map((sc) => {
        const blocked = sc === 'public' && !svc.publicAllowed
        const item = (
          <ToggleGroupItem key={sc} value={sc} disabled={blocked} aria-label={SCOPE[sc].label} className="gap-1.5 px-3">
            <Icon icon={SCOPE[sc].icon} />
            {SCOPE[sc].label}
          </ToggleGroupItem>
        )
        if (!blocked) return item
        return (
          <Tooltip key={sc}>
            <TooltipTrigger render={<span className="inline-flex" />}>{item}</TooltipTrigger>
            <TooltipContent>{`${svc.title}${PERSONAL_DATA_NOT_PUBLIC}`}</TooltipContent>
          </Tooltip>
        )
      })}
    </ToggleGroup>
  )
}

function serviceState(svc: Service): { tone: 'on' | 'off' | 'idle'; word: string; reason?: string } {
  if (!svc.enabled) return { tone: 'off', word: '未启用' }
  if (!svc.ready) return { tone: 'idle', word: '未就绪', reason: svc.note || undefined }
  return { tone: 'on', word: '可用' }
}

function ServiceRow({ svc, open, onOpen, go }: { svc: Service; open: boolean; onOpen: (o: boolean) => void; go: (to: string) => void }) {
  const [patch] = useServicePatch(svc.key)
  const [want, setWant] = React.useState<boolean | null>(null)
  const on = want ?? svc.enabled
  const state = serviceState(svc)
  const toggle = async (enabled: boolean) => {
    setWant(enabled)
    await patch({ enabled })
    setWant(null)
  }
  const trial = svc.capabilities.find((c) => TRIABLE.has(c))
  return (
    <Collapsible open={open} onOpenChange={onOpen} data-service={svc.key}>
      <div className="flex min-h-[60px] items-center gap-4 px-5 py-2.5">
        <CollapsibleTrigger className="-my-2.5 flex min-w-0 flex-1 items-center gap-4 py-2.5 text-left outline-none focus-visible:ring-2 focus-visible:ring-ring/30">
          <Icon icon={SERVICE_ICON[svc.key] ?? 'service'} className={cn('size-4 shrink-0', on ? 'text-foreground' : 'text-muted-foreground')} />
          <span className="flex min-w-0 flex-1 flex-col gap-0.5">
            <span className="flex items-center gap-2.5">
              <span className={cn('text-ed-value font-[560]', on ? 'text-foreground' : 'text-muted-foreground')}>{svc.title}</span>
              <StatusWord tone={state.tone} word={state.word} reason={state.reason} />
            </span>
            <span className="truncate text-hud-sub text-muted-foreground">
              {svc.enabled && !svc.ready && svc.note ? `${engineTitle(svc)}：${svc.note}` : serviceSummary(svc.key, svc.summary)}
            </span>
          </span>
          <span className="flex w-16 shrink-0 flex-col items-end">
            <span className="tnum text-ed-value text-foreground">{int(svc.calls24h)}</span>
            <span className="text-hud-sub text-muted-foreground">次 / 24 时</span>
          </span>
          <span className="flex w-[88px] shrink-0 items-center gap-1.5 text-hud-sub text-muted-foreground">
            <ScopeIcon scope={svc.scope} className="size-3.5" />
            {SCOPE[svc.scope].short}
          </span>
          <StateIcon icon="chevron.down" alt={open} className="size-4 shrink-0 text-muted-foreground" />
        </CollapsibleTrigger>
        <Switch checked={on} onCheckedChange={(v) => void toggle(v)} aria-label={`启用${svc.title}`} {...switchInitProps} />
      </div>
      <CollapsibleContent>
        <div className="grid grid-cols-[88px_minmax(0,1fr)] gap-x-6 gap-y-5 border-t border-border bg-muted/35 px-5 py-5 pl-[52px]">
          <span className="cap pt-1.5">引擎</span>
          <EngineChoice svc={svc} go={go} />

          <span className="cap pt-1.5">共享范围</span>
          <div className="flex flex-col gap-2">
            <ScopeToggle svc={svc} size="sm" />
            <span className="text-hud-sub text-muted-foreground">
              {svc.publicAllowed ? SCOPE[svc.scope].explain : `${SCOPE[svc.scope].explain} ${svc.title}${PERSONAL_DATA_NOT_PUBLIC}。`}
            </span>
            {svc.scope === 'people' ? <PeerEditor svc={svc} /> : null}
          </div>

          <span className="cap pt-0.5">能力</span>
          <div className="flex flex-wrap gap-1.5">
            {svc.capabilities.map((c) => (
              <CapabilityBadge key={c} id={c} />
            ))}
          </div>

          <span className="cap pt-1.5">试用</span>
          {trial ? (
            svc.enabled ? (
              <TryPanel capability={trial} />
            ) : (
              <span className="pt-1 text-hud-sub text-muted-foreground">{T['services.trial_disabled']}</span>
            )
          ) : svc.key === 'recordings' ? (
            <span className="flex items-center gap-2 pt-1 text-hud-sub text-muted-foreground">
              {T['services.trial_recordings']}
              <Button variant="link" size="xs" className="h-auto px-0 text-hud-sub" onClick={() => go('data')}>
                前往数据
              </Button>
            </span>
          ) : (
            <span className="pt-1 text-hud-sub text-muted-foreground">{T['services.trial_card_only']}</span>
          )}
        </div>
      </CollapsibleContent>
    </Collapsible>
  )
}

function EngineChoice({ svc, go }: { svc: Service; go: (to: string) => void }) {
  const [patch, pending] = useServicePatch(svc.key)
  const [want, setWant] = React.useState<string | null>(null)
  const value = want ?? svc.engine
  if (svc.engines.length === 1) {
    const e = svc.engines[0]
    return (
      <div className="flex items-center gap-2.5 pt-1 text-ed-value">
        {e.title}
        <StatusWord tone={e.ready ? 'on' : 'idle'} word={e.ready ? '可用' : '未就绪'} reason={e.note || undefined} />
      </div>
    )
  }
  return (
    <RadioGroup
      value={value}
      onValueChange={async (v) => {
        setWant(String(v))
        await patch({ engine: String(v) })
        setWant(null)
      }}
      disabled={pending}
      className="grid-cols-2 gap-2"
      aria-label={`${svc.title}的引擎`}
    >
      {svc.engines.map((e) => (
        <label
          key={e.id}
          className={cn(
            'flex items-start gap-2.5 rounded-md bg-card px-3 py-2.5 ring-1 ring-border transition-colors',
            value === e.id ? 'ring-foreground/35' : 'hover:ring-foreground/20',
          )}
        >
          <RadioGroupItem value={e.id} className="mt-0.5" />
          <span className="flex min-w-0 flex-col gap-0.5">
            <span className="text-ed-value font-[520]">{e.title}</span>
            <span className="flex items-center gap-1 text-hud-sub text-muted-foreground">
              {e.ready ? (
                e.note || '可用'
              ) : (
                <>
                  <Icon icon="warning" className="size-3" />
                  <span className="truncate">{e.note || '未就绪'}</span>
                  {['minimax', 'openai', 'mlx'].includes(e.id) ? (
                    <Button variant="link" size="xs" className="h-auto px-0.5 text-hud-sub" onClick={(ev) => { ev.preventDefault(); go('models') }}>
                      配置
                    </Button>
                  ) : null}
                </>
              )}
            </span>
          </span>
        </label>
      ))}
    </RadioGroup>
  )
}

// ---- designated users (scope 指定用户) ----
const validAid = (s: string) => s.startsWith('bafy') && s.length > 40

function PeerEditor({ svc }: { svc: Service }) {
  const [patch, pending] = useServicePatch(svc.key)
  const [draft, setDraft] = React.useState('')
  const aid = draft.trim()
  const invalid = aid.length > 0 && !validAid(aid)
  const dup = svc.peers.includes(aid)
  const add = async () => {
    if (!validAid(aid) || dup) return
    await patch({ peers: [...svc.peers, aid] })
    setDraft('')
  }
  return (
    <div className="mt-1 flex flex-col gap-2 rounded-md bg-card p-3 ring-1 ring-border">
      <span className="cap">指定用户（{svc.peers.length}）</span>
      {svc.peers.map((p) => (
        <div key={p} className="flex items-center gap-2 rounded-md bg-muted/60 px-2.5 py-1">
          <Icon icon="scope.people" className="size-3.5 text-muted-foreground" />
          <Tooltip>
            <TooltipTrigger render={<span className="num min-w-0 flex-1 truncate text-[11px]" data-selectable="" />}>{p}</TooltipTrigger>
            <TooltipContent className="num max-w-none">{p}</TooltipContent>
          </Tooltip>
          <CopyButton text={p} label="复制 AID" size="icon-xs" />
          <Tooltip>
            <TooltipTrigger
              render={<Button variant="ghost" size="icon-xs" aria-label={`移除 ${shortAid(p)}`} disabled={pending} onClick={() => void patch({ peers: svc.peers.filter((x) => x !== p) })} />}
            >
              <Icon icon="close" />
            </TooltipTrigger>
            <TooltipContent>移除</TooltipContent>
          </Tooltip>
        </div>
      ))}
      <InputGroup>
        <InputGroupInput
          className="num text-[11px]"
          value={draft}
          onChange={(e) => setDraft(e.target.value)}
          onKeyDown={(e) => e.key === 'Enter' && void add()}
          placeholder="对方的 AID，以 bafy 开头"
          aria-invalid={invalid || undefined}
          spellCheck={false}
          autoComplete="off"
        />
        <InputGroupAddon align="inline-end">
          <InputGroupButton size="xs" disabled={!validAid(aid) || dup || pending} onClick={() => void add()}>
            <Icon icon="add" />
            添加
          </InputGroupButton>
        </InputGroupAddon>
      </InputGroup>
      {invalid || dup ? (
        <span className="flex items-center gap-1.5 text-hud-sub text-foreground">
          <Icon icon="warning" className="size-3" />
          {dup ? '此用户已在列表中' : 'AID 以 bafy 开头，长度超过 40 个字符'}
        </span>
      ) : null}
      <span className="text-hud-sub text-muted-foreground">{T['services.peers_hint']}</span>
    </div>
  )
}
