// 设备 (page id "cards"): pairing of cards (a window with a countdown; each request confirmed or rejected by its six-digit
// code), pairing offers for phones (a one-time QR code with its expiry), and the paired devices of both kinds (card
// settings for cards, rename, revoke with a destructive confirmation). Manual enrollment over the serial console is a
// dialog (the secret is shown once with the two console commands).
import * as React from 'react'
import { post } from '@/api/client'
import { mutate, useQuery } from '@/api/store'
import type { Card as CardT, CardsInfo, Enrollment, PairOffer, PairOfferItem, PairingSession } from '@/api/types'
import { DEVICE_KIND } from '@/copy'
import { T } from '@/text'
import { ago, code6, countdown, int, stamp } from '@/lib/format'
import {
  AlertDialog, AlertDialogAction, AlertDialogCancel, AlertDialogContent, AlertDialogDescription, AlertDialogFooter,
  AlertDialogHeader, AlertDialogTitle,
} from '@/ui/components/ui/alert-dialog'
import { Alert, AlertDescription, AlertTitle } from '@/ui/components/ui/alert'
import { Button } from '@/ui/components/ui/button'
import { Dialog, DialogContent, DialogDescription, DialogFooter, DialogHeader, DialogTitle } from '@/ui/components/ui/dialog'
import { DropdownMenu, DropdownMenuContent, DropdownMenuItem, DropdownMenuSeparator, DropdownMenuTrigger } from '@/ui/components/ui/dropdown-menu'
import { Field, FieldDescription, FieldLabel } from '@/ui/components/ui/field'
import { Input } from '@/ui/components/ui/input'
import { Select, SelectContent, SelectItem, SelectTrigger, SelectValue } from '@/ui/components/ui/select'
import { useAction, useNow, notify, notifyError } from '@/ui/common/hooks'
import { Aid, CopyButton, Section, appAction } from '@/ui/common/parts'
import { StatusWord } from '@/ui/common/status'
import { Icon } from '@/ui/icons'
import { ThinkingStatus } from '@/ui/motion/motion'
import type { PageProps } from '../Settings'
import { EmptyState, Loaded, PageIntro, Rows } from '../shared'
import { CardSettingsDialog } from './CardSettings'

export function CardsPage(_: PageProps) {
  const q = useQuery<CardsInfo>('/api/cards')
  const [enrolling, setEnrolling] = React.useState(false)
  return (
    <>
      <PageIntro text={T['cards.intro']}>
        <Button variant="outline" size="sm" onClick={() => setEnrolling(true)}>
          <Icon icon="console" data-icon="inline-start" />
          手动登记
        </Button>
      </PageIntro>
      <Loaded q={q}>
        {(c) => (
          <>
            {c.pairing.localNetwork && !c.pairing.localNetwork.ok ? <LocalNetworkNotice /> : null}
            <PairingSection info={c} />
            <PhonePairingSection info={c} />
            <CardList cards={c.cards} />
            <EnrollDialog open={enrolling} url={c.url} onClose={() => setEnrolling(false)} />
          </>
        )}
      </Loaded>
    </>
  )
}

// ---- local network access ----
function LocalNetworkNotice() {
  return (
    <Alert>
      <Icon icon="warning" />
      <AlertTitle>{T['cards.local_network_title']}</AlertTitle>
      <AlertDescription>
        <p>{T['cards.local_network_body']}</p>
        <Button variant="outline" size="sm" className="mt-2" onClick={() => void appAction('open-system-settings', { pane: 'localNetwork' })}>
          打开本地网络设置
        </Button>
      </AlertDescription>
    </Alert>
  )
}

// ---- pairing ----
const DURATIONS = [
  { value: '60', label: '1 分钟' },
  { value: '180', label: '3 分钟' },
  { value: '300', label: '5 分钟' },
  { value: '600', label: '10 分钟' },
]

function PairingSection({ info }: { info: CardsInfo }) {
  const now = useNow(1000)
  const [seconds, setSeconds] = React.useState('180')
  const [open, opening] = useAction(() => mutate('/api/cards/pair', { seconds: Number(seconds) }, '/api/cards'))
  const [close, closing] = useAction(() => mutate('/api/cards/pair/close', {}, '/api/cards'))
  const left = info.pairing.until - now
  const isOpen = info.pairing.open && left > 0
  const sessions = [...info.pairing.sessions].reverse()
  const waiting = sessions.some((x) => !x.done && !x.rejected)
  return (
    <Section title="卡片配对" description={T['cards.pairing_desc']} action={isOpen ? <StatusWord tone="busy" word="配对已开放" /> : <StatusWord tone="off" word="配对已关闭" />} flush>
      <div className="flex min-h-[64px] items-center gap-4 px-5 py-3">
        {isOpen ? (
          <>
            <span className="flex w-24 flex-col">
              <span className="cap">剩余时间</span>
              <span className="num text-[20px] leading-7 font-[560]" aria-live="polite">
                {countdown(left)}
              </span>
            </span>
            <span className="min-w-0 flex-1 text-ed-value text-muted-foreground">
              {waiting ? T['cards.pairing_request'] : <ThinkingStatus text={T['cards.pairing_waiting']} longest={T['cards.pairing_waiting']} />}
            </span>
            <Button variant="outline" disabled={closing} onClick={() => void close()}>
              关闭配对
            </Button>
          </>
        ) : (
          <>
            <span className="min-w-0 flex-1 text-ed-value text-muted-foreground">{T['cards.pairing_idle']}</span>
            <Select items={DURATIONS} value={seconds} onValueChange={(v) => v && setSeconds(String(v))}>
              <SelectTrigger className="w-28" aria-label="配对窗口时长">
                <SelectValue />
              </SelectTrigger>
              <SelectContent>
                {DURATIONS.map((d) => (
                  <SelectItem key={d.value} value={d.value}>
                    {d.label}
                  </SelectItem>
                ))}
              </SelectContent>
            </Select>
            <Button disabled={opening} onClick={() => void open()}>
              开放配对
            </Button>
          </>
        )}
      </div>
      {sessions.length > 0 ? (
        <Rows className="border-t border-border">
          {sessions.map((s) => (
            <SessionRow key={s.id} s={s} now={now} />
          ))}
        </Rows>
      ) : null}
    </Section>
  )
}

function SessionRow({ s, now }: { s: PairingSession; now: number }) {
  const [answer, pending] = useAction((accept: boolean) => mutate(`/api/cards/pair/${s.id}`, { accept }, '/api/cards'))
  const state = s.done
    ? { tone: 'on' as const, word: '已配对' }
    : s.rejected
      ? { tone: 'off' as const, word: '已拒绝' }
      : s.confirmed
        ? { tone: 'busy' as const, word: '等待卡片确认' }
        : { tone: 'busy' as const, word: '等待确认' }
  const actionable = !s.done && !s.rejected && !s.confirmed
  return (
    <div className="flex min-h-[60px] items-center gap-5 px-5 py-3" data-session={s.id}>
      <span className="flex w-32 flex-col gap-0.5">
        <span className="text-ed-value font-[520]">
          ANet Card <span className="num">{s.card}</span>
        </span>
        <span className="text-hud-sub text-muted-foreground">{ago(s.created, now)}发起</span>
      </span>
      <span
        className={`code-big text-[24px] leading-8 font-semibold ${actionable ? 'text-foreground' : 'text-muted-foreground'}`}
        data-selectable=""
        aria-label={`配对码 ${s.code.split('').join(' ')}`}
      >
        {code6(s.code)}
      </span>
      <span className="flex-1">
        <StatusWord tone={state.tone} word={state.word} />
      </span>
      {actionable ? (
        <span className="flex gap-2">
          <Button variant="outline" disabled={pending} onClick={() => void answer(false)}>
            拒绝
          </Button>
          <Button disabled={pending} onClick={() => void answer(true)}>
            确认配对
          </Button>
        </span>
      ) : null}
    </div>
  )
}

// ---- phones: one-time pairing offers (QR code) ----
const OFFER_STATE: Record<string, { tone: 'on' | 'busy' | 'off'; word: string }> = {
  open: { tone: 'busy', word: '等待扫描' },
  used: { tone: 'on', word: '已配对' },
  expired: { tone: 'off', word: '已失效' },
  withdrawn: { tone: 'off', word: '已撤销' },
}

/** The offer's state as the list reports it, with the expiry applied by the local clock. */
function offerState(o: PairOfferItem | undefined, expiresAt: number, now: number): PairOfferItem['state'] {
  const s = o?.state ?? 'open'
  return s === 'open' && expiresAt <= now ? 'expired' : s
}

function PhonePairingSection({ info }: { info: CardsInfo }) {
  const now = useNow(1000)
  const [composing, setComposing] = React.useState(false)
  const [created, setCreated] = React.useState<PairOffer | null>(null)
  const [withdraw, withdrawing] = useAction((id: string) => mutate(`/api/devices/pair-offer/${id}/withdraw`, {}, '/api/cards'))
  // Offers still open, and those that paired a phone in the last ten minutes.
  const offers = (info.offers ?? []).filter((o) => offerState(o, o.expiresAt, now) === 'open' || (o.state === 'used' && now - (o.usedAt ?? 0) < 600))
  const open = offers.filter((o) => offerState(o, o.expiresAt, now) === 'open').length
  return (
    <Section
      title="手机配对"
      description={T['phones.desc']}
      action={open ? <StatusWord tone="busy" word={`${open} 个配对码有效`} /> : null}
      flush
    >
      <div className="flex min-h-[64px] items-center gap-4 px-5 py-3">
        <span className="min-w-0 flex-1 text-ed-value text-muted-foreground">{T['phones.idle']}</span>
        <Button onClick={() => setComposing(true)}>
          <Icon icon="qr" data-icon="inline-start" />
          创建配对码
        </Button>
      </div>
      {offers.length > 0 ? (
        <Rows className="border-t border-border">
          {offers.map((o) => {
            const st = OFFER_STATE[offerState(o, o.expiresAt, now)]
            return (
              <div key={o.id} className="flex min-h-[56px] items-center gap-5 px-5 py-2.5" data-offer={o.id}>
                <span className="flex w-40 flex-col gap-0.5">
                  <span className="text-ed-value font-[520]">
                    配对码 <span className="num">{o.id}</span>
                  </span>
                  <span className="text-hud-sub text-muted-foreground">{o.name ? `设备名称：${o.name}` : `${ago(o.createdAt, now)}创建`}</span>
                </span>
                <span className="flex-1">
                  <StatusWord tone={st.tone} word={o.state === 'used' && o.device ? `已配对 ${o.device}` : st.word} />
                </span>
                {offerState(o, o.expiresAt, now) === 'open' ? (
                  <>
                    <span className="num text-ed-value text-muted-foreground" aria-label="剩余时间">
                      {countdown(o.expiresAt - now)}
                    </span>
                    <Button variant="outline" size="sm" disabled={withdrawing} onClick={() => void withdraw(o.id)}>
                      撤销配对码
                    </Button>
                  </>
                ) : null}
              </div>
            )
          })}
        </Rows>
      ) : null}
      <ComposeOfferDialog open={composing} onClose={() => setComposing(false)} onCreated={(o) => { setComposing(false); setCreated(o) }} />
      <OfferDialog offer={created} info={info} now={now} onClose={() => setCreated(null)} />
    </Section>
  )
}

function ComposeOfferDialog({ open, onClose, onCreated }: { open: boolean; onClose: () => void; onCreated: (o: PairOffer) => void }) {
  const [name, setName] = React.useState('')
  React.useEffect(() => { if (open) setName('') }, [open])
  const [create, pending] = useAction(async () => {
    try {
      const r = await mutate<{ offer: PairOffer }>('/api/devices/pair-offer', { kind: 'phone', ...(name.trim() ? { name: name.trim() } : {}) })
      onCreated(r.offer)
    } catch (e) {
      notifyError(e, '未能创建配对码')
    }
  })
  return (
    <Dialog open={open} onOpenChange={(o) => !o && onClose()}>
      <DialogContent className="sm:max-w-sm">
        <DialogHeader>
          <DialogTitle>配对手机</DialogTitle>
          <DialogDescription>{T['phones.desc']}</DialogDescription>
        </DialogHeader>
        <Field className="gap-1.5">
          <FieldLabel className="cap">设备名称（可选）</FieldLabel>
          <Input value={name} maxLength={40} onChange={(e) => setName(e.target.value)} placeholder="例如：工作手机" autoFocus onKeyDown={(e) => e.key === 'Enter' && void create()} />
          <FieldDescription className="text-hud-sub">{T['phones.name_hint']}</FieldDescription>
        </Field>
        <DialogFooter>
          <Button variant="outline" onClick={onClose}>
            取消
          </Button>
          <Button disabled={pending} onClick={() => void create()}>
            创建配对码
          </Button>
        </DialogFooter>
      </DialogContent>
    </Dialog>
  )
}

function OfferDialog({ offer, info, now, onClose }: { offer: PairOffer | null; info: CardsInfo; now: number; onClose: () => void }) {
  const listed = offer ? (info.offers ?? []).find((o) => o.id === offer.id) : undefined
  const state = offer ? offerState(listed, offer.expiresAt, now) : 'open'
  const [withdraw, withdrawing] = useAction(async () => {
    if (!offer) return
    await mutate(`/api/devices/pair-offer/${offer.id}/withdraw`, {}, '/api/cards')
  })
  const qr = offer?.qr ? `data:image/svg+xml;charset=utf-8,${encodeURIComponent(offer.qr)}` : ''
  const device = listed?.device ? info.cards.find((c) => c.id === listed.device) : undefined
  return (
    <Dialog open={!!offer} onOpenChange={(o) => !o && onClose()}>
      <DialogContent className="sm:max-w-md">
        <DialogHeader>
          <DialogTitle>配对手机</DialogTitle>
          <DialogDescription>{T['phones.dialog_desc']}</DialogDescription>
        </DialogHeader>
        {offer ? (
          <div className="flex flex-col items-center gap-3">
            <div className={`rounded-lg border border-border bg-white p-2 ${state === 'open' ? '' : 'opacity-25'}`} aria-hidden={state !== 'open'}>
              {qr ? <img src={qr} width={224} height={224} alt="配对二维码" className="block size-56" draggable={false} /> : null}
            </div>
            {state === 'open' ? (
              <span className="flex items-baseline gap-2 text-ed-value text-muted-foreground" aria-live="polite">
                剩余时间 <span className="num text-[20px] leading-7 font-[560] text-foreground">{countdown(offer.expiresAt - now)}</span>
              </span>
            ) : (
              <StatusWord tone={OFFER_STATE[state].tone} word={state === 'used' ? `已与 ${device?.name || listed?.device || '手机'} 配对` : OFFER_STATE[state].word} />
            )}
            <span className="text-center text-hud-sub text-muted-foreground">
              {state === 'used' ? T['phones.used'] : state === 'expired' ? T['phones.expired'] : state === 'withdrawn' ? T['phones.withdrawn'] : (
                <>
                  这台 Mac：<span className="num">{offer.gateway.addresses.length ? offer.gateway.addresses.map((a) => `${a}:${offer.gateway.port}`).join('、') : offer.gateway.host || offer.gateway.service}</span>
                </>
              )}
            </span>
            {state === 'open' && offer.gateway.addresses.length === 0 ? (
              <Alert>
                <Icon icon="warning" />
                <AlertDescription>{T['phones.no_address']}</AlertDescription>
              </Alert>
            ) : null}
            {state === 'open' && !offer.node.aid ? (
              <Alert>
                <Icon icon="info" />
                <AlertDescription>{T['phones.no_node']}</AlertDescription>
              </Alert>
            ) : null}
          </div>
        ) : null}
        <DialogFooter>
          {state === 'open' ? (
            <>
              <Button variant="outline" disabled={withdrawing} onClick={() => void withdraw().then(onClose)}>
                撤销配对码
              </Button>
              <Button onClick={onClose}>关闭</Button>
            </>
          ) : (
            <Button onClick={onClose}>完成</Button>
          )}
        </DialogFooter>
      </DialogContent>
    </Dialog>
  )
}

// ---- paired devices ----
function CardList({ cards }: { cards: CardT[] }) {
  const now = useNow(5000)
  const [editing, setEditing] = React.useState<CardT | null>(null)
  const [renaming, setRenaming] = React.useState<CardT | null>(null)
  const [revoking, setRevoking] = React.useState<CardT | null>(null)
  const online = cards.filter((c) => c.online).length
  return (
    <Section title="已配对的设备" description={cards.length ? `${online} 台在线，共 ${cards.length} 台。${T['cards.list_desc']}` : undefined} flush>
      {cards.length === 0 ? (
        <EmptyState icon="device.card" title={T['cards.empty_title']} description={T['cards.empty_desc']} />
      ) : (
        <Rows>
          {cards.map((c) => {
            const phone = c.kind === 'phone'
            const kind = DEVICE_KIND[c.kind ?? 'card'] ?? 'ANet Card'
            return (
            <div key={c.id} className="grid min-h-[64px] grid-cols-[minmax(0,1.5fr)_88px_minmax(0,1fr)_72px_112px] items-center gap-4 px-5 py-3" data-card={c.id} data-kind={c.kind ?? 'card'}>
              <span className="flex min-w-0 items-center gap-3.5">
                <Icon icon={phone ? 'device.phone' : 'device.card'} className="size-4 shrink-0 text-muted-foreground" />
                <span className="flex min-w-0 flex-col gap-0.5">
                  <span className="flex min-w-0 items-baseline gap-2 text-ed-value">
                    <span className="truncate font-[520]">{c.name || kind}</span>
                    <span className="num shrink-0 text-muted-foreground">{c.id}</span>
                  </span>
                  {c.aid ? (
                    <span className="flex h-5 min-w-0 items-center gap-1.5 text-muted-foreground">
                      <span className="shrink-0 text-hud-sub">{kind}</span>
                      <Aid aid={c.aid} reason={phone ? '手机未提供 AID' : '卡片尚未提供 AID'} className="text-hud-sub" />
                    </span>
                  ) : (
                    <span className="text-hud-sub text-muted-foreground">{phone ? '手机 · 未提供 AID，仅限局域网' : c.name ? `ANet Card ${c.id}` : '尚未命名'}</span>
                  )}
                </span>
              </span>
              <span className="flex flex-col gap-0.5">
                <StatusWord tone={c.online ? 'on' : 'off'} word={c.online ? '在线' : '离线'} />
                {c.pending ? <span className="text-hud-sub text-muted-foreground">待同步</span> : null}
              </span>
              <span className="flex min-w-0 flex-col gap-0.5">
                <span className="num truncate text-ed-value">{c.address || '—'}</span>
                <span className="truncate text-hud-sub text-muted-foreground">
                  {c.lastSeen ? (c.online ? `${ago(c.lastSeen, now)}通信` : `最近在线 ${stamp(c.lastSeen)}`) : '尚未连接过网关'}
                </span>
              </span>
              <span className="flex flex-col items-end gap-0.5">
                <span className="tnum text-ed-value">{int(c.calls24h)}</span>
                <span className="text-hud-sub text-muted-foreground">次 / 24 小时</span>
              </span>
              <span className="flex items-center justify-end gap-1">
                {phone ? null : (
                  <Button variant="outline" size="sm" onClick={() => setEditing(c)}>
                    卡片设置
                  </Button>
                )}
                <DropdownMenu>
                  <DropdownMenuTrigger render={<Button variant="ghost" size="icon-sm" aria-label={`${c.name || c.id} 的更多操作`} />}>
                    <Icon icon="more" />
                  </DropdownMenuTrigger>
                  <DropdownMenuContent align="end" className="w-36">
                    <DropdownMenuItem onClick={() => setRenaming(c)}>
                      <Icon icon="rename" />
                      重命名
                    </DropdownMenuItem>
                    <DropdownMenuSeparator />
                    <DropdownMenuItem onClick={() => setRevoking(c)}>
                      <Icon icon="remove" />
                      撤销授权
                    </DropdownMenuItem>
                  </DropdownMenuContent>
                </DropdownMenu>
              </span>
            </div>
            )
          })}
        </Rows>
      )}
      <CardSettingsDialog card={editing} onClose={() => setEditing(null)} />
      <RenameDialog card={renaming} onClose={() => setRenaming(null)} />
      <RevokeDialog card={revoking} onClose={() => setRevoking(null)} />
    </Section>
  )
}

function RenameDialog({ card, onClose }: { card: CardT | null; onClose: () => void }) {
  const [name, setName] = React.useState('')
  React.useEffect(() => setName(card?.name ?? ''), [card])
  const [save, saving] = useAction(async () => {
    if (!card) return
    await mutate(`/api/devices/${card.id}/rename`, { name: name.trim() }, '/api/cards')
    onClose()
  })
  return (
    <Dialog open={!!card} onOpenChange={(o) => !o && onClose()}>
      <DialogContent className="sm:max-w-sm">
        <DialogHeader>
          <DialogTitle>{card?.kind === 'phone' ? '重命名手机' : '重命名卡片'}</DialogTitle>
          <DialogDescription>{T['cards.rename_desc']}</DialogDescription>
        </DialogHeader>
        <Input value={name} maxLength={40} onChange={(e) => setName(e.target.value)} placeholder={card?.kind === 'phone' ? '例如：工作手机' : '例如：书房卡片'} autoFocus onKeyDown={(e) => e.key === 'Enter' && void save()} />
        <DialogFooter>
          <Button variant="outline" onClick={onClose}>
            取消
          </Button>
          <Button disabled={saving} onClick={() => void save()}>
            保存
          </Button>
        </DialogFooter>
      </DialogContent>
    </Dialog>
  )
}

function RevokeDialog({ card, onClose }: { card: CardT | null; onClose: () => void }) {
  const [revoke, pending] = useAction(async () => {
    if (!card) return
    await mutate(`/api/devices/${card.id}/revoke`, {}, '/api/cards')
    notify('已撤销授权', `${DEVICE_KIND[card.kind ?? 'card'] ?? 'ANet Card'} ${card.id} 需重新配对才可访问这台 Mac。`)
    onClose()
  })
  return (
    <AlertDialog open={!!card} onOpenChange={(o) => !o && onClose()}>
      <AlertDialogContent>
        <AlertDialogHeader>
          <AlertDialogTitle>撤销“{card?.name || `${DEVICE_KIND[card?.kind ?? 'card'] ?? 'ANet Card'} ${card?.id ?? ''}`}”的授权</AlertDialogTitle>
          <AlertDialogDescription>{card?.kind === 'phone' ? T['phones.revoke_body'] : T['cards.revoke_body']}</AlertDialogDescription>
        </AlertDialogHeader>
        <AlertDialogFooter>
          <AlertDialogCancel>取消</AlertDialogCancel>
          <AlertDialogAction variant="destructive" disabled={pending} onClick={() => void revoke()}>
            撤销授权
          </AlertDialogAction>
        </AlertDialogFooter>
      </AlertDialogContent>
    </AlertDialog>
  )
}

// ---- manual enrollment ----
function EnrollDialog({ open, url, onClose }: { open: boolean; url: string; onClose: () => void }) {
  const [id, setId] = React.useState('')
  const [name, setName] = React.useState('')
  const [result, setResult] = React.useState<Enrollment | null>(null)
  const valid = /^[A-Za-z0-9_-]{1,32}$/.test(id)
  const [enroll, pending] = useAction(async () => {
    try {
      const r = await post<Enrollment>('/api/cards/enroll', { id: id.trim(), ...(name.trim() ? { name: name.trim() } : {}) })
      setResult(r)
      setId('')
      setName('')
      onClose()
    } catch (e) {
      notifyError(e, '登记未完成')
    }
  })
  return (
    <>
      <Dialog open={open} onOpenChange={(o) => !o && onClose()}>
        <DialogContent className="sm:max-w-md">
          <DialogHeader>
            <DialogTitle>手动登记卡片</DialogTitle>
            <DialogDescription>{T['cards.enroll_desc']}</DialogDescription>
          </DialogHeader>
          <div className="grid grid-cols-2 gap-3">
            <Field className="gap-1.5">
              <FieldLabel className="cap">卡片 ID</FieldLabel>
              <Input className="num uppercase" value={id} onChange={(e) => setId(e.target.value.toUpperCase())} placeholder="例如 AA74" maxLength={32} spellCheck={false} autoFocus />
            </Field>
            <Field className="gap-1.5">
              <FieldLabel className="cap">名称（可选）</FieldLabel>
              <Input value={name} onChange={(e) => setName(e.target.value)} maxLength={40} />
            </Field>
          </div>
          {id && !valid ? <FieldDescription className="text-hud-sub">卡片 ID 只能包含字母、数字、下划线和连字符。</FieldDescription> : null}
          <DialogFooter>
            <Button variant="outline" onClick={onClose}>
              取消
            </Button>
            <Button disabled={!valid || pending} onClick={() => void enroll()}>
              登记并生成密钥
            </Button>
          </DialogFooter>
        </DialogContent>
      </Dialog>
      <SecretDialog result={result} fallbackUrl={url} onClose={() => setResult(null)} />
    </>
  )
}

function SecretDialog({ result, fallbackUrl, onClose }: { result: Enrollment | null; fallbackUrl: string; onClose: () => void }) {
  const url = result?.url || fallbackUrl
  const commands = result ? [`anet url ${url}`, `anet key ${result.secret}`] : []
  return (
    <Dialog open={!!result} onOpenChange={(o) => !o && onClose()} disablePointerDismissal>
      <DialogContent className="sm:max-w-lg" showCloseButton={false}>
        <DialogHeader>
          <DialogTitle>
            ANet Card <span className="num">{result?.id}</span> 已登记
          </DialogTitle>
          <DialogDescription>{T['cards.secret_desc']}</DialogDescription>
        </DialogHeader>
        <div className="flex flex-col gap-1.5">
          {commands.map((c) => (
            <div key={c} className="flex items-center gap-2 rounded-md bg-muted px-2.5 py-1.5">
              <Icon icon="console" className="size-3.5 text-muted-foreground" />
              <code className="num min-w-0 flex-1 text-[11px] leading-4 break-all" data-selectable="">
                {c}
              </code>
              <CopyButton text={c} label="复制命令" size="icon-xs" />
            </div>
          ))}
        </div>
        <Alert>
          <Icon icon="key" />
          <AlertTitle>密钥仅显示一次</AlertTitle>
          <AlertDescription>{T['cards.secret_once']}</AlertDescription>
        </Alert>
        <DialogFooter>
          <Button onClick={onClose}>完成</Button>
        </DialogFooter>
      </DialogContent>
    </Dialog>
  )
}
