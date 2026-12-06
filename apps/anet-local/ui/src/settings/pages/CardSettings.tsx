// 卡片设置: the card state document of one paired card (display name, the four home slots, quick phrases, card
// settings), edited on this Mac. Saving posts only what changed since the dialog opened; the Mac keeps it at once and
// the card applies it at its next sync (Mac edits win over simultaneous card edits). Sync state and the per-feature
// open counts are read only.
import * as React from 'react'
import { ApiError } from '@/api/client'
import { fetchPath, mutate, useQuery } from '@/api/store'
import type { Card as CardT, CardSettings, CardState, CardStatePatch, HomeItem } from '@/api/types'
import {
  AUTO_LOCK_OPTIONS, DEFAULT_HOME, DEFAULT_PHRASES, HOME_ITEMS, HOME_SLOTS, HOME_TITLE, NAME_MAX, NETWORK_OPTIONS, PHRASE_MAX,
  PHRASES_MAX, READOUT_OPTIONS, SCREEN_OFF_OPTIONS, isHomeItem,
} from '@/copy'
import { T } from '@/text'
import { int, stamp } from '@/lib/format'
import { cn } from '@/lib/utils'
import { Button } from '@/ui/components/ui/button'
import { Dialog, DialogContent, DialogDescription, DialogFooter, DialogHeader, DialogTitle } from '@/ui/components/ui/dialog'
import { Input } from '@/ui/components/ui/input'
import { Select, SelectContent, SelectItem, SelectTrigger, SelectValue } from '@/ui/components/ui/select'
import { Skeleton } from '@/ui/components/ui/skeleton'
import { ToggleGroup, ToggleGroupItem } from '@/ui/components/ui/toggle-group'
import { notify, useAction } from '@/ui/common/hooks'
import { StatusWord } from '@/ui/common/status'
import { Icon } from '@/ui/icons'
import { LoadError } from '../shared'

const chars = (s: string) => [...s].length
const statePath = (id: string) => `/api/cards/${encodeURIComponent(id)}/state`
const sameList = <T,>(a: readonly T[], b: readonly T[]) => a.length === b.length && a.every((x, i) => x === b[i])

/** four distinct valid items: the card's own first, then the defaults, then the rest */
function normalHome(home: readonly string[]): HomeItem[] {
  const out: HomeItem[] = []
  for (const h of [...home, ...DEFAULT_HOME, ...HOME_ITEMS]) if (isHomeItem(h) && !out.includes(h) && out.length < HOME_SLOTS) out.push(h)
  return out
}

let phraseSeq = 0
type Phrase = { id: number; text: string }
const phrasesOf = (list: readonly string[]): Phrase[] => list.map((text) => ({ id: ++phraseSeq, text }))

interface Draft {
  name: string
  home: HomeItem[]
  phrases: Phrase[]
  settings: CardSettings
}
const draftOf = (st: CardState): Draft => ({
  name: st.name,
  home: normalHome(st.home),
  phrases: phrasesOf(st.phrases.length ? st.phrases : DEFAULT_PHRASES),
  // a state saved before screen_off_ac_s existed shows the default
  settings: { ...st.settings, screen_off_ac_s: st.settings.screen_off_ac_s ?? 30 },
})

type Group = 'name' | 'home' | 'phrases' | 'settings'
const ERROR_GROUP: Record<string, Group> = { bad_name: 'name', bad_home: 'home', bad_phrases: 'phrases', bad_settings: 'settings' }

export function CardSettingsDialog({ card, onClose }: { card: CardT | null; onClose: () => void }) {
  // The card stays shown while the dialog closes. Each opening starts a fresh draft from a state fetched after the
  // dialog opened, never from an older cached copy.
  const sessions = React.useRef(0)
  const [session, setSession] = React.useState<{ card: CardT; n: number } | null>(null)
  const [ready, setReady] = React.useState(0)
  React.useEffect(() => {
    if (!card) return
    const n = ++sessions.current
    setSession({ card, n })
    void fetchPath(statePath(card.id)).then(() => setReady(n))
  }, [card])
  const shown = card ?? session?.card ?? null
  const q = useQuery<CardState>(shown ? statePath(shown.id) : null, card ? 5000 : 0)
  return (
    <Dialog open={!!card} onOpenChange={(o) => !o && onClose()}>
      <DialogContent className="flex max-h-[calc(100dvh-2rem)] flex-col gap-0 p-0 sm:max-w-[640px]">
        <DialogHeader className="gap-1 px-5 pt-4 pb-3 hairline-b">
          <DialogTitle>
            卡片设置 · {shown?.name || 'ANet Card'} <span className="num font-normal text-muted-foreground">{shown?.id}</span>
          </DialogTitle>
          <DialogDescription>{T['card_settings.desc']}</DialogDescription>
        </DialogHeader>
        {q.data && shown && session && ready === session.n ? (
          <Editor key={`${shown.id}:${session.n}`} id={shown.id} state={q.data} onClose={onClose} />
        ) : q.error ? (
          <div className="p-5">
            <LoadError error={q.error} />
          </div>
        ) : (
          <div className="flex flex-col gap-3 px-5 py-4" aria-busy="true">
            <Skeleton className="h-7 w-2/3" />
            <Skeleton className="h-7 w-full" />
            <Skeleton className="h-32 w-full" />
          </div>
        )}
      </DialogContent>
    </Dialog>
  )
}

function Editor({ id, state, onClose }: { id: string; state: CardState; onClose: () => void }) {
  const [initial] = React.useState(() => draftOf(state))
  const [draft, setDraft] = React.useState(initial)
  const [serverError, setServerError] = React.useState<{ group: Group; text: string } | null>(null)
  const set = (patch: Partial<Draft>) => {
    setDraft((d) => ({ ...d, ...patch }))
    setServerError(null)
  }
  const setSetting = <K extends keyof CardSettings>(k: K, v: CardSettings[K]) => set({ settings: { ...draft.settings, [k]: v } })

  // what changed since the dialog opened
  const name = draft.name.trim()
  const phrases = draft.phrases.map((p) => p.text.trim())
  const patch: CardStatePatch = {}
  if (name !== initial.name.trim()) patch.name = name
  if (!sameList(draft.home, initial.home)) patch.home = draft.home
  if (!sameList(phrases, initial.phrases.map((p) => p.text.trim()))) patch.phrases = phrases
  const changedSettings = (Object.keys(draft.settings) as Array<keyof CardSettings>).filter((k) => draft.settings[k] !== initial.settings[k])
  if (changedSettings.length) patch.settings = Object.fromEntries(changedSettings.map((k) => [k, draft.settings[k]])) as Partial<CardSettings>
  const dirty = Object.keys(patch).length > 0

  // inline validation
  const nameError = patch.name === undefined ? null : !name ? '请填写显示名' : chars(name) > NAME_MAX ? `显示名最长 ${NAME_MAX} 个字符` : null
  const phraseErrors = draft.phrases.map((p) => {
    const t = p.text.trim()
    return !t ? '短语不能为空' : chars(t) > PHRASE_MAX ? `最长 ${PHRASE_MAX} 个字符` : null
  })
  const invalid = !!nameError || phraseErrors.some(Boolean) || draft.phrases.length < 1 || draft.phrases.length > PHRASES_MAX

  const [save, saving] = useAction(
    async () => {
      if (!dirty || invalid) return
      try {
        await mutate<CardState>(statePath(id), patch, statePath(id))
      } catch (e) {
        if (e instanceof ApiError && ERROR_GROUP[e.code]) setServerError({ group: ERROR_GROUP[e.code], text: e.text })
        throw e
      }
      notify('卡片设置已保存', '卡片在下次同步时应用。')
      onClose()
    },
    { errorTitle: '卡片设置未保存' },
  )
  const groupError = (g: Group) => (serverError?.group === g ? <InlineError text={serverError.text} /> : null)

  const movePhrase = (i: number, by: -1 | 1) => {
    const next = [...draft.phrases]
    ;[next[i], next[i + by]] = [next[i + by], next[i]]
    set({ phrases: next })
  }

  return (
    <>
      <div className="min-h-0 flex-1 overflow-y-auto px-5 py-1">
        <Row label="显示名" htmlFor="card-name">
          <span className="flex items-center gap-2">
            <Input
              id="card-name"
              className="h-7 w-56"
              value={draft.name}
              maxLength={NAME_MAX}
              onChange={(e) => set({ name: e.target.value })}
              aria-invalid={nameError ? true : undefined}
              placeholder="例如：林舟"
              autoComplete="off"
              spellCheck={false}
            />
            <Counter n={chars(name)} max={NAME_MAX} />
          </span>
          <Hint>{T['card_settings.name_hint']}</Hint>
          {nameError ? <InlineError text={nameError} /> : null}
          {groupError('name')}
        </Row>

        <Row
          label="主页首屏"
          action={
            <ResetButton disabled={sameList(draft.home, DEFAULT_HOME)} onClick={() => set({ home: [...DEFAULT_HOME] })} />
          }
        >
          <div className="grid grid-cols-4 gap-1.5">
            {draft.home.map((h, slot) => (
              <HomeSlot key={slot} slot={slot} value={h} home={draft.home} onChange={(v) => set({ home: draft.home.map((x, i) => (i === slot ? v : x)) })} />
            ))}
          </div>
          <Hint>{T['card_settings.home_hint']}</Hint>
          {groupError('home')}
        </Row>

        <Row
          label="快捷短语"
          action={
            <ResetButton
              disabled={sameList(phrases, DEFAULT_PHRASES)}
              onClick={() => set({ phrases: phrasesOf(DEFAULT_PHRASES) })}
            />
          }
        >
          <ol className="flex flex-col gap-1">
            {draft.phrases.map((p, i) => (
              <li key={p.id} className="flex flex-col gap-0.5">
                <span className="flex items-center gap-1.5">
                  <span className="num w-4 shrink-0 text-right text-hud-sub text-muted-foreground">{i + 1}</span>
                  <Input
                    className="h-7 min-w-0 flex-1"
                    value={p.text}
                    maxLength={PHRASE_MAX}
                    onChange={(e) => set({ phrases: draft.phrases.map((x) => (x.id === p.id ? { ...x, text: e.target.value } : x)) })}
                    aria-label={`快捷短语 ${i + 1}`}
                    aria-invalid={phraseErrors[i] ? true : undefined}
                    autoComplete="off"
                    spellCheck={false}
                  />
                  <Counter n={chars(p.text.trim())} max={PHRASE_MAX} />
                  <Button variant="ghost" size="icon-sm" aria-label={`上移第 ${i + 1} 条`} disabled={i === 0} onClick={() => movePhrase(i, -1)}>
                    <Icon icon="move.up" />
                  </Button>
                  <Button variant="ghost" size="icon-sm" aria-label={`下移第 ${i + 1} 条`} disabled={i === draft.phrases.length - 1} onClick={() => movePhrase(i, 1)}>
                    <Icon icon="move.down" />
                  </Button>
                  <Button
                    variant="ghost"
                    size="icon-sm"
                    aria-label={`删除第 ${i + 1} 条`}
                    disabled={draft.phrases.length <= 1}
                    onClick={() => set({ phrases: draft.phrases.filter((x) => x.id !== p.id) })}
                  >
                    <Icon icon="remove" />
                  </Button>
                </span>
                {phraseErrors[i] ? <InlineError text={phraseErrors[i]!} className="pl-[22px]" /> : null}
              </li>
            ))}
          </ol>
          <span className="flex items-center gap-2 pl-[22px]">
            <Button
              variant="outline"
              size="sm"
              disabled={draft.phrases.length >= PHRASES_MAX}
              onClick={() => set({ phrases: [...draft.phrases, ...phrasesOf([''])] })}
            >
              <Icon icon="add" data-icon="inline-start" />
              添加短语
            </Button>
            <Hint>
              <span className="tnum">{draft.phrases.length}</span> / {PHRASES_MAX} 条，每条最长 {PHRASE_MAX} 个字符
            </Hint>
          </span>
          {groupError('phrases')}
        </Row>

        <Row label="朗读回答">
          <Choice value={draft.settings.readout} options={READOUT_OPTIONS} label="朗读回答" onChange={(v) => setSetting('readout', v)} />
        </Row>
        <Row label="熄屏时间">
          <span className="flex flex-wrap items-center gap-x-6 gap-y-2">
            <span className="flex items-center gap-2.5">
              <span className="text-hud-sub text-muted-foreground">使用电池时</span>
              <Pick value={draft.settings.screen_off_s} options={SCREEN_OFF_OPTIONS} label="使用电池时的熄屏时间" onChange={(v) => setSetting('screen_off_s', v)} />
            </span>
            <span className="flex items-center gap-2.5">
              <span className="text-hud-sub text-muted-foreground">接通电源时</span>
              <Pick value={draft.settings.screen_off_ac_s} options={SCREEN_OFF_OPTIONS} label="接通电源时的熄屏时间" onChange={(v) => setSetting('screen_off_ac_s', v)} />
            </span>
          </span>
          <Hint>{T['card_settings.screen_hint']}</Hint>
        </Row>
        <Row label="自动锁定">
          <Pick value={draft.settings.auto_lock_s} options={AUTO_LOCK_OPTIONS} label="自动锁定" onChange={(v) => setSetting('auto_lock_s', v)} />
        </Row>
        <Row label="音量">
          <Choice
            value={Math.min(10, Math.max(1, Math.round(draft.settings.volume)))}
            options={Array.from({ length: 10 }, (_, i) => ({ value: i + 1, label: String(i + 1) }))}
            label="音量"
            itemClassName="num w-7 px-0"
            onChange={(v) => setSetting('volume', v)}
          />
        </Row>
        <Row label="网络能力">
          <Choice value={draft.settings.network} options={NETWORK_OPTIONS} label="无法连接这台 Mac 时使用 ANet 网络能力" onChange={(v) => setSetting('network', v)} />
          <Hint>{T['card_settings.network_hint']}</Hint>
          {groupError('settings')}
        </Row>

        <Row label="各功能打开次数">
          <Counts counts={state.counts} />
        </Row>
      </div>
      <DialogFooter className="items-center gap-3 px-5 py-3 hairline-t sm:justify-between">
        <SyncState state={state} />
        <span className="flex gap-2">
          <Button variant="outline" onClick={onClose}>
            取消
          </Button>
          <Button disabled={!dirty || invalid || saving} onClick={() => void save()}>
            保存
          </Button>
        </span>
      </DialogFooter>
    </>
  )
}

function Row({ label, htmlFor, action, children }: { label: string; htmlFor?: string; action?: React.ReactNode; children: React.ReactNode }) {
  return (
    <div className="grid grid-cols-[112px_minmax(0,1fr)] gap-x-5 border-b border-border py-3.5 last:border-b-0">
      <span className="flex flex-col items-start gap-1.5">
        <label htmlFor={htmlFor} className="cap pt-1.5">
          {label}
        </label>
        {action}
      </span>
      <div className="flex min-w-0 flex-col gap-1.5">{children}</div>
    </div>
  )
}

const Hint = ({ children }: { children: React.ReactNode }) => <span className="text-hud-sub text-muted-foreground">{children}</span>

function InlineError({ text, className }: { text: string; className?: string }) {
  return (
    <span className={cn('flex items-center gap-1.5 text-hud-sub text-foreground', className)} role="alert">
      <Icon icon="warning" className="size-3 shrink-0" />
      {text}
    </span>
  )
}

function Counter({ n, max }: { n: number; max: number }) {
  return (
    <span className={cn('w-10 shrink-0 text-right text-hud-sub tnum', n > max ? 'font-semibold text-foreground' : 'text-muted-foreground')} aria-hidden="true">
      {n}/{max}
    </span>
  )
}

function ResetButton({ disabled, onClick }: { disabled: boolean; onClick: () => void }) {
  return (
    <Button variant="ghost" size="xs" className="-ml-2 h-6 px-2 text-hud-sub font-normal text-muted-foreground" disabled={disabled} onClick={onClick}>
      <Icon icon="reset" data-icon="inline-start" />
      恢复默认
    </Button>
  )
}

function HomeSlot({ slot, value, home, onChange }: { slot: number; value: HomeItem; home: HomeItem[]; onChange: (v: HomeItem) => void }) {
  const items = HOME_ITEMS.map((h) => ({ value: h, label: HOME_TITLE[h] }))
  return (
    <Select items={items} value={value} onValueChange={(v) => v && isHomeItem(String(v)) && onChange(v as HomeItem)}>
      <SelectTrigger className="h-7 w-full min-w-0" aria-label={`主页首屏第 ${slot + 1} 项`}>
        <span className="num shrink-0 text-muted-foreground">{slot + 1}</span>
        <SelectValue className="min-w-0 truncate" />
      </SelectTrigger>
      <SelectContent>
        {HOME_ITEMS.map((h) => {
          const at = home.indexOf(h)
          const elsewhere = at >= 0 && at !== slot
          return (
            <SelectItem key={h} value={h} disabled={elsewhere}>
              {HOME_TITLE[h]}
              {elsewhere ? <span className="text-hud-sub text-muted-foreground">已在第 {at + 1} 项</span> : null}
            </SelectItem>
          )
        })}
      </SelectContent>
    </Select>
  )
}

function Choice<V extends string | number>({ value, options, label, itemClassName, onChange }: {
  value: V
  options: Array<{ value: V; label: string }>
  label: string
  itemClassName?: string
  onChange: (v: V) => void
}) {
  return (
    <ToggleGroup
      value={[String(value)]}
      onValueChange={(v) => {
        const next = options.find((o) => String(o.value) === v[0])
        if (next) onChange(next.value)
      }}
      variant="outline"
      size="sm"
      spacing={0}
      aria-label={label}
      className="self-start"
    >
      {options.map((o) => (
        <ToggleGroupItem key={String(o.value)} value={String(o.value)} className={cn('px-2.5', itemClassName)}>
          {o.label}
        </ToggleGroupItem>
      ))}
    </ToggleGroup>
  )
}

function Pick<V extends string | number>({ value, options, label, onChange }: { value: V; options: Array<{ value: V; label: string }>; label: string; onChange: (v: V) => void }) {
  const items = options.map((o) => ({ value: String(o.value), label: o.label }))
  return (
    <Select
      items={items}
      value={String(value)}
      onValueChange={(v) => {
        const next = options.find((o) => String(o.value) === String(v))
        if (next) onChange(next.value)
      }}
    >
      <SelectTrigger className="h-7 w-32" aria-label={label}>
        <SelectValue />
      </SelectTrigger>
      <SelectContent>
        {items.map((o) => (
          <SelectItem key={o.value} value={o.value}>
            {o.label}
          </SelectItem>
        ))}
      </SelectContent>
    </Select>
  )
}

function Counts({ counts }: { counts: Record<string, number> }) {
  const rows = Object.entries(counts).sort((a, b) => b[1] - a[1])
  if (rows.length === 0) return <span className="pt-1 text-hud-sub text-muted-foreground">卡片尚未上报</span>
  return (
    <dl className="grid grid-cols-4 gap-x-4 gap-y-1 pt-1">
      {rows.map(([k, n]) => (
        <div key={k} className="flex min-w-0 items-baseline justify-between gap-2 border-b border-dotted border-border pb-1">
          <dt className={cn('truncate text-hud-sub text-muted-foreground', !isHomeItem(k) && 'num')}>{isHomeItem(k) ? HOME_TITLE[k] : k}</dt>
          <dd className="text-ed-value tnum">{int(n)}</dd>
        </div>
      ))}
    </dl>
  )
}

function SyncState({ state }: { state: CardState }) {
  return (
    <span className="flex min-w-0 items-center gap-2 text-hud-sub text-muted-foreground">
      <StatusWord
        tone={state.pending ? 'busy' : state.synced ? 'on' : 'idle'}
        word={state.pending ? '有修改等待卡片同步' : state.synced ? '卡片已同步' : '尚未同步'}
      />
      {state.synced ? <span className="truncate">上次同步 {stamp(state.synced)}</span> : null}
    </span>
  )
}
