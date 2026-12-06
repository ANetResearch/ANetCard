// 消息: the archive of the copies the cards send to this Mac. Conversations (one per card and peer, newest first) on
// the left, the selected thread on the right: received messages on the left, sent ones on the right, each with its
// kind, time and state. A voice message plays from the archive (PCM16 WAV through an HTMLAudioElement); text that
// this Mac's speech recognition produced carries the label 本机转写.
import * as React from 'react'
import { get } from '@/api/client'
import { useQuery } from '@/api/store'
import type { Conversation, Message, MessageAudio, Thread } from '@/api/types'
import { DIRECTION, MESSAGE_KIND, messageState } from '@/copy'
import { T } from '@/text'
import { clock, dayLabel, int, listTime, mmss, shortAid, stamp } from '@/lib/format'
import { cn } from '@/lib/utils'
import { Button } from '@/ui/components/ui/button'
import { ScrollArea } from '@/ui/components/ui/scroll-area'
import { Skeleton } from '@/ui/components/ui/skeleton'
import { Spinner } from '@/ui/components/ui/spinner'
import { Tooltip, TooltipContent, TooltipTrigger } from '@/ui/components/ui/tooltip'
import { notifyError } from '@/ui/common/hooks'
import { Aid } from '@/ui/common/parts'
import { StatusWord } from '@/ui/common/status'
import { Icon, StateIcon } from '@/ui/icons'
import { staggerStyle, useStaggerReveal } from '@/ui/motion/motion'
import { EmptyState, LoadError, Loaded } from '../shared'
import { cardTitle } from './Contacts'

const convKey = (c: { card: string; peer: string }) => `${c.card}\n${c.peer}`
const peerLabel = (name: string, aid: string) => name || shortAid(aid)

export function MessagesBody() {
  const q = useQuery<{ conversations: Conversation[] }>('/api/messages', 5000)
  const [selected, setSelected] = React.useState<string | null>(null)
  return (
    <Loaded q={q}>
      {({ conversations }) =>
        conversations.length === 0 ? (
          <div className="panel">
            <EmptyState icon="nav.messages" title={T['comms.messages_empty_title']} description={T['comms.messages_empty_desc']} />
          </div>
        ) : (
          <Inbox conversations={conversations} selected={selected} onSelect={setSelected} />
        )
      }
    </Loaded>
  )
}

function Inbox({ conversations, selected, onSelect }: { conversations: Conversation[]; selected: string | null; onSelect: (k: string) => void }) {
  const current = conversations.find((c) => convKey(c) === selected) ?? conversations[0]
  const list = React.useRef<HTMLDivElement>(null)
  useStaggerReveal(list, conversations.length > 0)
  return (
    <div className="panel grid h-[calc(100dvh-var(--titlebar-h)-150px)] min-h-[380px] grid-cols-[minmax(220px,34%)_minmax(0,1fr)] overflow-hidden">
      <ScrollArea className="min-h-0 hairline-r">
        <div ref={list} className="t-stagger flex flex-col gap-0.5 p-2" role="listbox" aria-label="会话">
          {conversations.map((c, i) => (
            <ConversationRow key={convKey(c)} c={c} i={i} active={convKey(c) === convKey(current)} onSelect={() => onSelect(convKey(c))} />
          ))}
        </div>
      </ScrollArea>
      <ThreadView key={convKey(current)} conv={current} />
    </div>
  )
}

/** the one-line preview of a conversation's last message */
function preview(m: Message): string {
  switch (m.kind) {
    case 'voice':
      return `[语音] ${m.text || mmss(m.audioMs)}`
    case 'task':
      return `[任务] ${m.task?.title || m.text}`
    case 'answer':
      return `[回答] ${m.answer?.answer || m.text}`
    default:
      return m.text
  }
}

function ConversationRow({ c, i, active, onSelect }: { c: Conversation; i: number; active: boolean; onSelect: () => void }) {
  return (
    <button
      type="button"
      role="option"
      aria-selected={active}
      onClick={onSelect}
      data-conversation={convKey(c)}
      className={cn(
        't-stagger-line flex w-full flex-col gap-0.5 rounded-md px-3 py-2.5 text-left outline-none focus-visible:ring-2 focus-visible:ring-ring/30',
        active ? 'bg-muted shadow-[inset_2px_0_0_var(--foreground)]' : 'row-hover',
      )}
      style={staggerStyle(i)}
    >
      <span className="flex items-baseline gap-2">
        <span className={cn('min-w-0 flex-1 truncate text-ed-value font-[560] text-foreground', !c.peerName && 'num text-[11px]')}>{peerLabel(c.peerName, c.peer)}</span>
        <span className="shrink-0 text-hud-sub text-muted-foreground tnum">{listTime(c.last.at)}</span>
      </span>
      <span className="truncate text-hud-sub text-muted-foreground">{preview(c.last)}</span>
      <span className="flex items-center gap-1.5 text-hud-sub text-muted-foreground">
        <Icon icon="device.card" className="size-3 shrink-0" />
        <span className="min-w-0 flex-1 truncate">{cardTitle({ id: c.card, name: c.cardName })}</span>
        <span className="shrink-0 tnum">{int(c.count)} 条</span>
      </span>
    </button>
  )
}

// ---- thread (keyed by conversation: switching stops playback and frees the fetched audio) ----
function ThreadView({ conv }: { conv: Conversation }) {
  const player = useVoicePlayer()
  const q = useQuery<Thread>(`/api/messages/thread?card=${encodeURIComponent(conv.card)}&peer=${encodeURIComponent(conv.peer)}`, 5000)
  const scroller = React.useRef<HTMLDivElement>(null)
  const messages = q.data?.messages ?? []
  const count = messages.length
  React.useLayoutEffect(() => {
    const v = scroller.current?.querySelector('[data-slot="scroll-area-viewport"]')
    if (v) v.scrollTop = v.scrollHeight
  }, [count])
  const byId = React.useMemo(() => new Map(messages.map((m) => [m.id, m])), [messages])
  const name = q.data?.peerName || conv.peerName
  return (
    <PlayerContext.Provider value={player}>
      <section className="flex min-h-0 min-w-0 flex-col" aria-label={`与 ${peerLabel(name, conv.peer)} 的消息`}>
        <header className="flex shrink-0 items-start gap-3 px-5 py-3 hairline-b">
          <span className="flex min-w-0 flex-1 flex-col gap-0.5">
            <span className="flex min-w-0 items-baseline gap-2">
              <span className={cn('truncate text-hud-title font-[560]', !name && 'num text-[12px]')}>{peerLabel(name, conv.peer)}</span>
              {!name ? <span className="shrink-0 text-hud-sub text-muted-foreground">不在联系人中</span> : null}
            </span>
            <span className="truncate text-hud-sub text-muted-foreground">
              {cardTitle({ id: conv.card, name: conv.cardName })} · {int(conv.count)} 条消息{conv.voice ? ` · ${int(conv.voice)} 条语音` : ''}
            </span>
          </span>
          <Aid aid={conv.peer} reason="对方的 AID 未知" className="mt-0.5 shrink-0" />
        </header>
        <ScrollArea ref={scroller} className="min-h-0 flex-1">
          {q.data ? (
            <div className="flex flex-col gap-3.5 px-5 py-5">
              {messages.map((m, i) => (
                <React.Fragment key={m.id}>
                  {i === 0 || dayLabel(m.at) !== dayLabel(messages[i - 1].at) ? <DaySeparator t={m.at} /> : null}
                  <Bubble m={m} replyTo={m.replyTo ? byId.get(m.replyTo) : undefined} />
                </React.Fragment>
              ))}
            </div>
          ) : q.error ? (
            <div className="p-4">
              <LoadError error={q.error} />
            </div>
          ) : (
            <div className="flex flex-col gap-3 p-4" aria-busy="true">
              <Skeleton className="h-10 w-1/2 rounded-lg" />
              <Skeleton className="ml-auto h-10 w-2/5 rounded-lg" />
              <Skeleton className="h-14 w-3/5 rounded-lg" />
            </div>
          )}
        </ScrollArea>
      </section>
    </PlayerContext.Provider>
  )
}

function DaySeparator({ t }: { t: number }) {
  return (
    <div className="flex items-center gap-3 py-0.5" role="separator">
      <span className="h-px flex-1 bg-border" />
      <span className="text-hud-sub text-muted-foreground">{dayLabel(t)}</span>
      <span className="h-px flex-1 bg-border" />
    </div>
  )
}

function Bubble({ m, replyTo }: { m: Message; replyTo?: Message }) {
  const out = m.dir === 'out'
  const st = messageState(m.state)
  return (
    <div className={cn('flex flex-col gap-1', out ? 'items-end' : 'items-start')} data-message={m.id} data-dir={m.dir}>
      <div className={cn('flex max-w-[82%] min-w-0 flex-col gap-1.5 rounded-lg px-3 py-2', out ? 'bg-card ring-1 ring-foreground/15' : 'bg-muted')}>
        <MessageBody m={m} replyTo={replyTo} />
      </div>
      <span className="flex items-center gap-1.5 px-1 text-hud-sub text-muted-foreground">
        <span className="sr-only">{DIRECTION[m.dir]}</span>
        {m.kind !== 'text' ? (
          <>
            <span>{MESSAGE_KIND[m.kind]}</span>
            <span aria-hidden="true">·</span>
          </>
        ) : null}
        <span className="tnum" title={stamp(m.at)}>
          {clock(m.at)}
        </span>
        <span aria-hidden="true">·</span>
        {st.tone === 'error' ? <StatusWord tone="error" word={st.word} /> : <span>{st.word}</span>}
      </span>
    </div>
  )
}

const Text = ({ children, className }: { children: React.ReactNode; className?: string }) => (
  <p className={cn('text-ed-value leading-relaxed break-words whitespace-pre-wrap', className)} data-selectable="">
    {children}
  </p>
)

function MessageBody({ m, replyTo }: { m: Message; replyTo?: Message }) {
  switch (m.kind) {
    case 'voice':
      return <VoiceBody m={m} />
    case 'task': {
      const t = m.task
      return (
        <>
          <Text className="font-[560]">{t?.title || m.text}</Text>
          {t?.detail ? <Text className="text-muted-foreground">{t.detail}</Text> : null}
          {t?.options.length ? (
            <span className="flex flex-wrap gap-1">
              {t.options.map((o, i) => (
                <span key={i} className="rounded-sm px-1.5 text-hud-sub ring-1 ring-foreground/15">
                  {o}
                </span>
              ))}
            </span>
          ) : null}
          <span className="text-hud-sub text-muted-foreground">{t?.due ? `截止 ${stamp(t.due)}` : '未设置截止时间'}</span>
        </>
      )
    }
    case 'answer':
      return (
        <>
          {replyTo ? <span className="truncate text-hud-sub text-muted-foreground">回答“{replyTo.task?.title || replyTo.text}”</span> : null}
          <Text>{m.answer?.answer || m.text}</Text>
        </>
      )
    default:
      return <Text>{m.text}</Text>
  }
}

// ---- voice playback ----
interface Player {
  playing: string | null
  loading: string | null
  /** position of the playing message, ms */
  pos: number
  toggle: (m: Message) => void
}
const PlayerContext = React.createContext<Player | null>(null)
const audioKey = (m: Message) => `${m.card}\n${m.id}`

function bytesOf(b64: string): Uint8Array<ArrayBuffer> {
  const raw = atob(b64)
  const out = new Uint8Array(raw.length)
  for (let i = 0; i < raw.length; i++) out[i] = raw.charCodeAt(i)
  return out
}

/** One voice message plays at a time. Fetched audio is kept as a blob URL for the life of the page, so a second
 *  press plays at once (inside the click, which is also the retry when WebKit refuses a play that follows a fetch). */
function useVoicePlayer(): Player {
  const [playing, setPlaying] = React.useState<string | null>(null)
  const [loading, setLoading] = React.useState<string | null>(null)
  const [pos, setPos] = React.useState(0)
  const el = React.useRef<HTMLAudioElement | null>(null)
  const urls = React.useRef(new Map<string, string>())
  const token = React.useRef(0)
  const halt = React.useCallback(() => {
    token.current++
    const a = el.current
    el.current = null
    if (a) {
      a.onended = null
      a.ontimeupdate = null
      a.pause()
    }
  }, [])
  const stop = React.useCallback(() => {
    halt()
    setPlaying(null)
    setLoading(null)
    setPos(0)
  }, [halt])
  React.useEffect(
    () => () => {
      halt()
      for (const u of urls.current.values()) URL.revokeObjectURL(u)
      urls.current.clear()
    },
    [halt],
  )
  const toggle = React.useCallback(
    async (m: Message) => {
      const key = audioKey(m)
      if (playing === key || loading === key) {
        stop()
        return
      }
      stop()
      const mine = token.current
      try {
        let url = urls.current.get(key)
        if (!url) {
          setLoading(key)
          const r = await get<MessageAudio>(`/api/messages/audio?card=${encodeURIComponent(m.card)}&id=${encodeURIComponent(m.id)}`)
          if (mine !== token.current) return
          url = URL.createObjectURL(new Blob([bytesOf(r.data_b64)], { type: r.mime || 'audio/wav' }))
          urls.current.set(key, url)
        }
        const a = new Audio(url)
        el.current = a
        a.ontimeupdate = () => setPos(a.currentTime * 1000)
        a.onended = () => {
          if (el.current === a) stop()
        }
        setLoading(null)
        setPlaying(key)
        setPos(0)
        await a.play()
      } catch (e) {
        if (mine !== token.current) return
        stop()
        const name = e instanceof DOMException ? e.name : ''
        if (name === 'NotAllowedError') notifyError(new Error('macOS 未允许此窗口直接播放音频。语音已载入，再次点按即可播放。'), '未能播放语音')
        else if (name === 'NotSupportedError') notifyError(new Error('音频格式不受支持'), '未能播放语音')
        else notifyError(e, '未能播放语音')
      }
    },
    [playing, loading, stop],
  )
  return { playing, loading, pos, toggle }
}

/** static level bars from the message id; the played part is drawn in the foreground colour */
function Wave({ seed, progress }: { seed: string; progress: number }) {
  const bars = React.useMemo(() => {
    let h = 2166136261
    for (const ch of seed) h = Math.imul(h ^ ch.charCodeAt(0), 16777619)
    return Array.from({ length: 24 }, (_, i) => {
      h = Math.imul(h ^ (i + 1), 2246822519) >>> 0
      const edge = Math.min(1, (i + 1) / 4, (24 - i) / 4)
      return Math.round(4 + ((h % 1000) / 1000) * 10 * edge)
    })
  }, [seed])
  const played = Math.round(progress * bars.length)
  return (
    <span className="flex h-4 items-center gap-[2px]" aria-hidden="true">
      {bars.map((v, i) => (
        <span key={i} className={cn('w-[2px] rounded-full', i < played ? 'bg-foreground' : 'bg-foreground/25')} style={{ height: v }} />
      ))}
    </span>
  )
}

function VoiceBody({ m }: { m: Message }) {
  const player = React.useContext(PlayerContext)
  const key = audioKey(m)
  const playing = player?.playing === key
  const loading = player?.loading === key
  const button = (
    <Button
      variant="outline"
      size="icon-sm"
      className="rounded-full"
      disabled={!m.audio || !player}
      aria-label={playing ? '停止播放' : '播放语音'}
      onClick={() => player?.toggle(m)}
    >
      {loading ? <Spinner className="size-3" /> : <StateIcon icon="audio.play" alt={playing} className="size-3" />}
    </Button>
  )
  return (
    <>
      <span className="flex items-center gap-2">
        {m.audio ? (
          button
        ) : (
          <Tooltip>
            <TooltipTrigger render={<span className="inline-flex" />}>{button}</TooltipTrigger>
            <TooltipContent>音频未保存在这台 Mac 上</TooltipContent>
          </Tooltip>
        )}
        <Wave seed={m.id} progress={playing && m.audioMs ? (player?.pos ?? 0) / m.audioMs : 0} />
        <span className="shrink-0 text-hud-sub text-muted-foreground tnum">
          {playing ? `${mmss(player?.pos ?? 0, true)} / ${mmss(m.audioMs)}` : mmss(m.audioMs)}
        </span>
      </span>
      {m.text ? (
        <>
          <Text>{m.text}</Text>
          {m.textSource === 'asr' ? (
            <span className="flex items-center gap-1 text-hud-sub text-muted-foreground">
              <Icon icon="svc.asr" className="size-3" />
              本机转写
            </span>
          ) : null}
        </>
      ) : (
        <span className="text-hud-sub text-muted-foreground">没有转写文字</span>
      )}
    </>
  )
}
