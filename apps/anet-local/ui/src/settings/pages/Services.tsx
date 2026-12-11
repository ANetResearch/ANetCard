// 服务: every service as a row of one list. The row carries the state, the calls of the last 24 hours, the sharing
// scope and the switch; opened, it shows the engine choice with each engine's readiness, the sharing scope with the
// authorised users (grants: label, expiry, enable, revoke, own limits), the limits per caller class, the capabilities
// and a trial form. (Sharing had a page of its own before; the node's resulting access policy is under 诊断.)
import * as React from 'react'
import { mutate, useQuery } from '@/api/store'
import type { Grant, GrantState, LimitClass, LimitField, LimitSet, Scope, Service } from '@/api/types'
import { PERSONAL_DATA_NOT_PUBLIC, SCOPE, SERVICE_ICON, engineTitle } from '@/copy'
import { T, fill, serviceSummary } from '@/text'
import { int, shortAid, stamp } from '@/lib/format'
import { cn } from '@/lib/utils'
import {
  AlertDialog, AlertDialogAction, AlertDialogCancel, AlertDialogContent, AlertDialogDescription, AlertDialogFooter,
  AlertDialogHeader, AlertDialogTitle,
} from '@/ui/components/ui/alert-dialog'
import { Button } from '@/ui/components/ui/button'
import { Collapsible, CollapsibleContent, CollapsibleTrigger } from '@/ui/components/ui/collapsible'
import { Dialog, DialogContent, DialogDescription, DialogFooter, DialogHeader, DialogTitle } from '@/ui/components/ui/dialog'
import { Input } from '@/ui/components/ui/input'
import { InputGroup, InputGroupAddon, InputGroupButton, InputGroupInput } from '@/ui/components/ui/input-group'
import { RadioGroup, RadioGroupItem } from '@/ui/components/ui/radio-group'
import { Switch } from '@/ui/components/ui/switch'
import { ToggleGroup, ToggleGroupItem } from '@/ui/components/ui/toggle-group'
import { Tooltip, TooltipContent, TooltipTrigger } from '@/ui/components/ui/tooltip'
import { notify, useAction } from '@/ui/common/hooks'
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

type LimitPatch = Partial<Record<LimitClass, Partial<LimitSet> | null>> | null
type ServicePatch = Partial<Pick<Service, 'enabled' | 'scope' | 'engine' | 'peers'>> & { limits?: LimitPatch }

export function useServicePatch(key: string) {
  return useAction((patch: ServicePatch) => mutate(`/api/services/${key}`, patch, '/api/services'))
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
            {svc.scope !== 'mine' ? <GrantEditor svc={svc} /> : null}
          </div>

          <span className="cap pt-1.5">{T['limits.title']}</span>
          <LimitsEditor svc={svc} />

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

// ---- authorised users (grants) and limits; Local Core API 1.0 ----
const validAid = (s: string) => /^bafy[a-z0-9]+$/i.test(s) && s.length > 40 && s.length <= 128
const LIMIT_FIELDS: LimitField[] = ['perCallerPerMinute', 'perCallerPerDay', 'totalPerMinute', 'concurrent']
const LIMIT_MAX = 1_000_000
const GRANT_STATE: Record<GrantState, { tone: 'on' | 'off' | 'idle'; word: string }> = {
  active: { tone: 'on', word: T['grants.state_active'] },
  disabled: { tone: 'off', word: T['grants.state_disabled'] },
  expired: { tone: 'idle', word: T['grants.state_expired'] },
}

/** A limit as typed: '' (not given) or a whole number from 0 to LIMIT_MAX. */
const limitValid = (v: string) => v === '' || (/^\d+$/.test(v) && Number(v) <= LIMIT_MAX)

const pad2 = (n: number) => String(n).padStart(2, '0')
/** unix seconds -> "2026-12-31" (local date, for <input type="date">) */
function dateInput(t: number): string {
  const d = new Date(t * 1000)
  return `${d.getFullYear()}-${pad2(d.getMonth() + 1)}-${pad2(d.getDate())}`
}
/** "2026-12-31" -> unix seconds of 23:59:59 that day (local time) */
const endOfDay = (date: string): number => Math.floor(new Date(`${date}T23:59:59`).getTime() / 1000)

function expiryText(g: Grant): string {
  if (g.expiresAt === null) return T['grants.forever']
  return fill(g.state === 'expired' ? T['grants.expired_at'] : T['grants.expires'], { time: stamp(g.expiresAt) })
}

function useGrantAction(key: string) {
  return useAction((body: Record<string, unknown>) => mutate(`/api/services/${key}/grants`, body))
}

function GrantEditor({ svc }: { svc: Service }) {
  const [put, pending] = useGrantAction(svc.key)
  const [draft, setDraft] = React.useState('')
  const [label, setLabel] = React.useState('')
  const [editing, setEditing] = React.useState<Grant | null>(null)
  const [revoking, setRevoking] = React.useState<Grant | null>(null)
  const aid = draft.trim()
  const invalid = aid.length > 0 && !validAid(aid)
  const dup = svc.grants.some((g) => g.aid === aid)
  const add = async () => {
    if (!validAid(aid) || dup) return
    const r = await put({ aid, label: label.trim() })
    if (r !== undefined) {
      setDraft('')
      setLabel('')
    }
  }
  return (
    <div className="mt-1 flex flex-col gap-2 rounded-md bg-card p-3 ring-1 ring-border">
      <span className="cap">
        {T['grants.title']}（{svc.grants.length}）
      </span>
      {svc.grants.length === 0 ? <span className="text-hud-sub text-muted-foreground">{T['grants.empty']}</span> : null}
      {svc.grants.map((g) => (
        <div key={g.aid} className="flex items-center gap-2.5 rounded-md bg-muted/60 px-2.5 py-1.5" data-grant={g.state}>
          <Icon icon="scope.people" className="size-3.5 shrink-0 text-muted-foreground" />
          <span className="flex min-w-0 flex-1 flex-col gap-0.5">
            <span className="flex min-w-0 items-center gap-2">
              <span className={cn('truncate text-ed-value', g.label ? 'text-foreground' : 'text-muted-foreground')}>{g.label || T['grants.no_label']}</span>
              <StatusWord tone={GRANT_STATE[g.state].tone} word={GRANT_STATE[g.state].word} />
            </span>
            <span className="flex min-w-0 items-center gap-2 text-hud-sub text-muted-foreground">
              <Tooltip>
                <TooltipTrigger render={<span className="num truncate text-[11px]" data-selectable="" />}>{shortAid(g.aid, 12, 8)}</TooltipTrigger>
                <TooltipContent className="num max-w-none">{g.aid}</TooltipContent>
              </Tooltip>
              <span className="shrink-0">{expiryText(g)}</span>
              {g.limits ? <span className="shrink-0">{T['grants.own_limits']}</span> : null}
            </span>
          </span>
          <CopyButton text={g.aid} label="复制 AID" size="icon-xs" />
          <Switch
            size="sm"
            checked={g.enabled}
            disabled={pending}
            onCheckedChange={(v) => void put({ aid: g.aid, enabled: v })}
            aria-label={`${T['grants.enable']}：${g.label || shortAid(g.aid)}`}
            {...switchInitProps}
          />
          <Tooltip>
            <TooltipTrigger render={<Button variant="ghost" size="icon-xs" aria-label={T['grants.edit']} onClick={() => setEditing(g)} />}>
              <Icon icon="rename" />
            </TooltipTrigger>
            <TooltipContent>{T['grants.edit']}</TooltipContent>
          </Tooltip>
          <Tooltip>
            <TooltipTrigger render={<Button variant="ghost" size="icon-xs" aria-label={T['grants.revoke']} onClick={() => setRevoking(g)} />}>
              <Icon icon="close" />
            </TooltipTrigger>
            <TooltipContent>{T['grants.revoke']}</TooltipContent>
          </Tooltip>
        </div>
      ))}
      <div className="grid grid-cols-[minmax(0,1fr)_160px] gap-2">
        <Input
          className="num text-[11px]"
          value={draft}
          onChange={(e) => setDraft(e.target.value)}
          onKeyDown={(e) => e.key === 'Enter' && void add()}
          placeholder={T['grants.add_aid']}
          aria-invalid={invalid || undefined}
          spellCheck={false}
          autoComplete="off"
        />
        <InputGroup>
          <InputGroupInput
            value={label}
            maxLength={60}
            onChange={(e) => setLabel(e.target.value)}
            onKeyDown={(e) => e.key === 'Enter' && void add()}
            placeholder={T['grants.add_label']}
          />
          <InputGroupAddon align="inline-end">
            <InputGroupButton size="xs" disabled={!validAid(aid) || dup || pending} onClick={() => void add()}>
              <Icon icon="add" />
              {T['grants.add']}
            </InputGroupButton>
          </InputGroupAddon>
        </InputGroup>
      </div>
      {invalid || dup ? (
        <span className="flex items-center gap-1.5 text-hud-sub text-foreground">
          <Icon icon="warning" className="size-3" />
          {dup ? T['grants.duplicate'] : T['grants.invalid_aid']}
        </span>
      ) : null}
      <span className="text-hud-sub text-muted-foreground">
        {svc.scope === 'public' ? T['grants.hint_public'] : `${T['grants.hint_people']}${T['services.peers_hint']}`}
      </span>
      <GrantDialog svc={svc} grant={editing} onClose={() => setEditing(null)} />
      <RevokeGrantDialog svc={svc} grant={revoking} onClose={() => setRevoking(null)} />
    </div>
  )
}

/** Label, expiry date and the user's own limits (empty fields: the service's peer limits apply). */
function GrantDialog({ svc, grant, onClose }: { svc: Service; grant: Grant | null; onClose: () => void }) {
  const [label, setLabel] = React.useState('')
  const [date, setDate] = React.useState('')
  const [limits, setLimits] = React.useState<Record<LimitField, string>>(emptyLimits())
  React.useEffect(() => {
    if (!grant) return
    setLabel(grant.label)
    setDate(grant.expiresAt === null ? '' : dateInput(grant.expiresAt))
    setLimits(Object.fromEntries(LIMIT_FIELDS.map((f) => [f, grant.limits?.[f] === undefined ? '' : String(grant.limits[f])])) as Record<LimitField, string>)
  }, [grant])
  const valid = LIMIT_FIELDS.every((f) => limitValid(limits[f]))
  const [save, saving] = useAction(async () => {
    if (!grant || !valid) return
    const own = Object.fromEntries(LIMIT_FIELDS.filter((f) => limits[f] !== '').map((f) => [f, Number(limits[f])]))
    await mutate(`/api/services/${svc.key}/grants`, {
      aid: grant.aid,
      label: label.trim(),
      expiresAt: date ? endOfDay(date) : null,
      limits: Object.keys(own).length > 0 ? own : null,
    })
    onClose()
  })
  return (
    <Dialog open={!!grant} onOpenChange={(o) => !o && onClose()}>
      <DialogContent className="sm:max-w-md">
        <DialogHeader>
          <DialogTitle>{T['grants.edit']}</DialogTitle>
          <DialogDescription>{T['grants.dialog_desc']}</DialogDescription>
        </DialogHeader>
        <div className="grid grid-cols-[96px_minmax(0,1fr)] items-center gap-x-4 gap-y-3">
          <span className="cap">AID</span>
          <span className="num truncate text-[11px]" data-selectable="">
            {grant?.aid}
          </span>
          <span className="cap">{T['grants.label']}</span>
          <Input value={label} maxLength={60} onChange={(e) => setLabel(e.target.value)} placeholder={T['grants.add_label']} />
          <span className="cap">{T['grants.expiry']}</span>
          <div className="flex items-center gap-2">
            <Input type="date" value={date} onChange={(e) => setDate(e.target.value)} className="w-44" />
            {date ? (
              <Button variant="ghost" size="xs" onClick={() => setDate('')}>
                {T['grants.forever']}
              </Button>
            ) : null}
          </div>
          <span />
          <span className="text-hud-sub text-muted-foreground">{T['grants.expiry_hint']}</span>
          <span className="cap self-start pt-2">{T['grants.limits']}</span>
          <div className="grid grid-cols-2 gap-2">
            {LIMIT_FIELDS.map((f) => (
              <label key={f} className="flex flex-col gap-1">
                <span className="text-hud-sub text-muted-foreground">{T[`limits.${f}`]}</span>
                <Input
                  inputMode="numeric"
                  className="tnum"
                  value={limits[f]}
                  placeholder={String(svc.limits.peer[f])}
                  aria-invalid={!limitValid(limits[f]) || undefined}
                  onChange={(e) => setLimits({ ...limits, [f]: e.target.value.trim() })}
                />
              </label>
            ))}
          </div>
        </div>
        {!valid ? <span className="text-hud-sub text-foreground">{T['limits.invalid']}</span> : null}
        <DialogFooter>
          <Button variant="outline" onClick={onClose}>
            取消
          </Button>
          <Button disabled={saving || !valid} onClick={() => void save()}>
            保存
          </Button>
        </DialogFooter>
      </DialogContent>
    </Dialog>
  )
}

function RevokeGrantDialog({ svc, grant, onClose }: { svc: Service; grant: Grant | null; onClose: () => void }) {
  const [revoke, pending] = useAction(async () => {
    if (!grant) return
    await mutate(`/api/services/${svc.key}/grants/${grant.aid}/revoke`)
    onClose()
  })
  return (
    <AlertDialog open={!!grant} onOpenChange={(o) => !o && onClose()}>
      <AlertDialogContent>
        <AlertDialogHeader>
          <AlertDialogTitle>{fill(T['grants.revoke_title'], { name: grant?.label || shortAid(grant?.aid) })}</AlertDialogTitle>
          <AlertDialogDescription>{T['grants.revoke_body']}</AlertDialogDescription>
        </AlertDialogHeader>
        <AlertDialogFooter>
          <AlertDialogCancel>取消</AlertDialogCancel>
          <AlertDialogAction variant="destructive" disabled={pending} onClick={() => void revoke()}>
            {T['grants.revoke']}
          </AlertDialogAction>
        </AlertDialogFooter>
      </AlertDialogContent>
    </AlertDialog>
  )
}

function emptyLimits(): Record<LimitField, string> {
  return { perCallerPerMinute: '', perCallerPerDay: '', totalPerMinute: '', concurrent: '' }
}

const asText = (l: LimitSet): Record<LimitField, string> =>
  Object.fromEntries(LIMIT_FIELDS.map((f) => [f, String(l[f])])) as Record<LimitField, string>

/** The four limits for own cards and for other ANet users; 0 is no limit. */
function LimitsEditor({ svc }: { svc: Service }) {
  const [patch, pending] = useServicePatch(svc.key)
  const server = React.useMemo(() => ({ card: asText(svc.limits.card), peer: asText(svc.limits.peer) }), [svc.limits])
  const [draft, setDraft] = React.useState(server)
  const [touched, setTouched] = React.useState(false)
  // Follows the server's values until the user edits a field.
  React.useEffect(() => {
    if (!touched) setDraft(server)
  }, [server, touched])
  const classes: LimitClass[] = ['card', 'peer']
  const valid = classes.every((c) => LIMIT_FIELDS.every((f) => draft[c][f] !== '' && limitValid(draft[c][f])))
  const changed = classes.some((c) => LIMIT_FIELDS.some((f) => draft[c][f] !== server[c][f]))
  const isDefault = classes.every((c) => LIMIT_FIELDS.every((f) => svc.limits[c][f] === svc.limitDefaults[c][f]))
  const save = async () => {
    if (!valid) return
    const limits = Object.fromEntries(classes.map((c) => [c, Object.fromEntries(LIMIT_FIELDS.map((f) => [f, Number(draft[c][f])]))]))
    const r = await patch({ limits })
    if (r !== undefined) {
      setTouched(false)
      notify(T['limits.saved'])
    }
  }
  const reset = async () => {
    const r = await patch({ limits: null })
    if (r !== undefined) setTouched(false)
  }
  return (
    <div className="flex flex-col gap-2">
      <div className="grid grid-cols-[minmax(0,1fr)_112px_112px] items-center gap-x-3 gap-y-1.5 rounded-md bg-card p-3 ring-1 ring-border">
        <span />
        <span className="cap">{T['limits.card']}</span>
        <span className="cap">{T['limits.peer']}</span>
        {LIMIT_FIELDS.map((f) => (
          <React.Fragment key={f}>
            <span className="text-hud-sub text-muted-foreground">{T[`limits.${f}`]}</span>
            {classes.map((c) => (
              <Input
                key={c}
                inputMode="numeric"
                className="tnum h-7"
                value={draft[c][f]}
                aria-label={`${c === 'card' ? T['limits.card'] : T['limits.peer']}：${T[`limits.${f}`]}`}
                aria-invalid={!limitValid(draft[c][f]) || draft[c][f] === '' || undefined}
                onChange={(e) => {
                  setTouched(true)
                  setDraft({ ...draft, [c]: { ...draft[c], [f]: e.target.value.trim() } })
                }}
              />
            ))}
          </React.Fragment>
        ))}
      </div>
      <span className="text-hud-sub text-muted-foreground">{T['limits.desc']}</span>
      {!valid ? <span className="text-hud-sub text-foreground">{T['limits.invalid']}</span> : null}
      <div className="flex items-center gap-2">
        <Button size="sm" disabled={!changed || !valid || pending} onClick={() => void save()}>
          {T['limits.save']}
        </Button>
        <Button size="sm" variant="outline" disabled={isDefault || pending} onClick={() => void reset()}>
          <Icon icon="reset" />
          {T['limits.reset']}
        </Button>
      </div>
    </div>
  )
}
