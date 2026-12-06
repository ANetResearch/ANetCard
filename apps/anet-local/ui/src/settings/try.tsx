// 试用: one small form per capability, calling POST /api/try as the local caller "app". Results stay inline; an error
// shows the engine's detail in an Alert. Audio from speech.tts/1 is 16 kHz mono PCM16 LE, played with WebAudio.
import * as React from 'react'
import { errorText, post } from '@/api/client'
import type { TryResult } from '@/api/types'
import { TickRows } from '@/charts/lieflat/TickRows'
import { Sparkline } from '@/charts/lieflat/Sparkline'
import { INTENT_LABEL } from '@/copy'
import { bytes, int, ms } from '@/lib/format'
import { Badge } from '@/ui/components/ui/badge'
import { Button } from '@/ui/components/ui/button'
import { Input } from '@/ui/components/ui/input'
import { Spinner } from '@/ui/components/ui/spinner'
import { Textarea } from '@/ui/components/ui/textarea'
import { Icon } from '@/ui/icons'
import { ResultAlert } from './shared'

type Files = Array<{ name: string; mime: string; data_b64: string }>

function useTry(capability: string) {
  const [pending, setPending] = React.useState(false)
  const [result, setResult] = React.useState<TryResult | null>(null)
  const [error, setError] = React.useState<string | null>(null)
  const run = async (args: Record<string, unknown>, files?: Files) => {
    setPending(true)
    setError(null)
    try {
      const r = await post<TryResult>('/api/try', { capability, args, ...(files ? { files } : {}) })
      setResult(r)
      return r
    } catch (e) {
      setResult(null)
      setError(errorText(e))
      return null
    } finally {
      setPending(false)
    }
  }
  return { pending, result, error, run }
}

function readFile(file: File): Promise<{ name: string; mime: string; data_b64: string }> {
  return new Promise((resolve, reject) => {
    const r = new FileReader()
    r.onload = () => resolve({ name: file.name, mime: file.type || 'application/octet-stream', data_b64: String(r.result).split(',')[1] ?? '' })
    r.onerror = () => reject(r.error)
    r.readAsDataURL(file)
  })
}

let audio: AudioContext | null = null
/** Plays 16 kHz mono PCM16 little-endian. */
async function playPcm16(b64: string) {
  const raw = atob(b64)
  const n = Math.floor(raw.length / 2)
  const f = new Float32Array(n)
  for (let i = 0; i < n; i++) {
    let v = raw.charCodeAt(i * 2) | (raw.charCodeAt(i * 2 + 1) << 8)
    if (v >= 0x8000) v -= 0x10000
    f[i] = v / 32768
  }
  audio ??= new AudioContext()
  if (audio.state === 'suspended') await audio.resume()
  const buf = audio.createBuffer(1, n, 16000)
  buf.copyToChannel(f, 0)
  const src = audio.createBufferSource()
  src.buffer = buf
  src.connect(audio.destination)
  src.start()
}

function Meta({ items }: { items: Array<string | false | null | undefined> }) {
  return <span className="text-hud-sub text-muted-foreground">{items.filter(Boolean).join(' · ')}</span>
}

function Run({ pending, disabled, onClick, children }: { pending: boolean; disabled?: boolean; onClick: () => void; children: React.ReactNode }) {
  return (
    <Button size="lg" disabled={pending || disabled} onClick={onClick} className="shrink-0">
      {pending ? <Spinner data-icon="inline-start" /> : <Icon icon="send" data-icon="inline-start" />}
      {children}
    </Button>
  )
}

function Out({ error, children }: { error: string | null; children?: React.ReactNode }) {
  if (error) return <ResultAlert ok={false} title="调用失败">{error}</ResultAlert>
  if (!children) return null
  return <div className="flex flex-col gap-2 rounded-md bg-muted/60 px-3 py-2.5">{children}</div>
}

export function TryPanel({ capability }: { capability: string }) {
  switch (capability) {
    case 'intent.classify':
      return <TryIntent />
    case 'llm.chat/1':
      return <TryChat />
    case 'text.summarize/1':
      return <TrySummarize />
    case 'speech.tts/1':
      return <TryTts />
    case 'speech.asr/1':
      return <TryAsr />
    case 'text.embed/1':
      return <TryEmbed />
    case 'memory.recall/1':
      return <TryRecall />
    case 'vision.understand/1':
      return <TryVision />
    default:
      return null
  }
}

function TryIntent() {
  const t = useTry('intent.classify')
  const [text, setText] = React.useState('明天上午九点提醒我给王老师回电话')
  const r = t.result?.result as { mode?: string; p?: number; probs?: Record<string, number>; ms?: number; model?: string } | undefined
  const probs = Object.entries(r?.probs ?? {}).sort((a, b) => b[1] - a[1])
  return (
    <div className="flex flex-col gap-2.5">
      <div className="flex gap-2">
        <Input value={text} onChange={(e) => setText(e.target.value)} placeholder="输入一句话" onKeyDown={(e) => e.key === 'Enter' && text && void t.run({ text })} />
        <Run pending={t.pending} disabled={!text} onClick={() => void t.run({ text })}>
          识别
        </Run>
      </div>
      <Out error={t.error}>
        {r?.mode ? (
          <>
            <div className="flex items-baseline gap-2">
              <span className="text-hud-title font-[600]">{INTENT_LABEL[r.mode] ?? r.mode}</span>
              <span className="num text-hud-sub text-muted-foreground">{r.mode}</span>
              <span className="num ml-auto text-ed-value">p = {(r.p ?? 0).toFixed(3)}</span>
            </div>
            <TickRows
              rows={probs.map(([k, v]) => ({ key: k, label: INTENT_LABEL[k] ?? k, value: Math.round(v * 100), display: `${Math.round(v * 100)}%`, hero: k === r.mode }))}
              unit={1}
              labelWidth={40}
              pitch={24}
              ariaLabel="各意图的概率"
            />
            <Meta items={['1 刻度 = 1%', r.model, `模型耗时 ${r.ms ?? '—'} ms`, `往返 ${ms(t.result?.ms)}`]} />
          </>
        ) : null}
      </Out>
    </div>
  )
}

function TryChat() {
  const t = useTry('llm.chat/1')
  const [text, setText] = React.useState('用一句话介绍 ANet Local。')
  const r = t.result?.result as { text?: string; model?: string; usage?: { input_tokens?: number; output_tokens?: number } } | undefined
  return (
    <div className="flex flex-col gap-2.5">
      <div className="flex items-end gap-2">
        <Textarea value={text} onChange={(e) => setText(e.target.value)} rows={2} className="min-h-14 resize-none" placeholder="输入消息" />
        <Run pending={t.pending} disabled={!text} onClick={() => void t.run({ messages: [{ role: 'user', content: text }] })}>
          发送
        </Run>
      </div>
      <Out error={t.error}>
        {r?.text ? (
          <>
            <p className="text-ed-value leading-relaxed whitespace-pre-wrap" data-selectable="">
              {r.text}
            </p>
            <Meta items={[r.model, r.usage ? `输入 ${int(r.usage.input_tokens)} · 输出 ${int(r.usage.output_tokens)} token` : null, `耗时 ${ms(t.result?.ms)}`]} />
          </>
        ) : null}
      </Out>
    </div>
  )
}

function TrySummarize() {
  const t = useTry('text.summarize/1')
  const [text, setText] = React.useState('今天下午的评审会讨论了 ANet Card 的配对流程。卡片与 Mac 各自显示六位配对码，用户需要在两端核对后确认。配对窗口默认开放三分钟，到期自动关闭。会上确定补充超时提示，并在卡片端增加二次核对，周五前提交纪要。')
  const r = t.result?.result as { title?: string; summary?: string; todos?: string[]; model?: string } | undefined
  return (
    <div className="flex flex-col gap-2.5">
      <div className="flex items-end gap-2">
        <Textarea value={text} onChange={(e) => setText(e.target.value)} rows={3} className="min-h-[72px] resize-none" placeholder="粘贴转写或长文" />
        <Run pending={t.pending} disabled={!text} onClick={() => void t.run({ text })}>
          整理
        </Run>
      </div>
      <Out error={t.error}>
        {r?.summary ? (
          <>
            {r.title ? <span className="text-ed-value font-[600]">{r.title}</span> : null}
            <p className="text-ed-value leading-relaxed" data-selectable="">
              {r.summary}
            </p>
            {r.todos?.length ? (
              <ul className="flex flex-col gap-1">
                {r.todos.map((todo, i) => (
                  <li key={i} className="flex items-center gap-2 text-ed-value">
                    <Icon icon="check" className="size-3.5 text-muted-foreground" />
                    {todo}
                  </li>
                ))}
              </ul>
            ) : null}
            <Meta items={[r.model, `耗时 ${ms(t.result?.ms)}`]} />
          </>
        ) : null}
      </Out>
    </div>
  )
}

function TryTts() {
  const t = useTry('speech.tts/1')
  const [text, setText] = React.useState('这是 ANet Local 的语音合成测试。')
  const r = t.result?.result as { audio_b64?: string; audio_ms?: number; engine?: string } | undefined
  const speak = async () => {
    const res = await t.run({ text })
    const b64 = (res?.result as { audio_b64?: string } | undefined)?.audio_b64
    if (b64) void playPcm16(b64).catch(() => {})
  }
  return (
    <div className="flex flex-col gap-2.5">
      <div className="flex gap-2">
        <Input value={text} onChange={(e) => setText(e.target.value)} placeholder="输入要朗读的文字" />
        <Run pending={t.pending} disabled={!text} onClick={() => void speak()}>
          合成并播放
        </Run>
      </div>
      <Out error={t.error}>
        {r?.audio_b64 ? (
          <div className="flex items-center gap-3">
            <Button variant="outline" size="sm" onClick={() => void playPcm16(r.audio_b64!)}>
              <Icon icon="svc.tts" data-icon="inline-start" />
              再次播放
            </Button>
            <Meta items={[`音频 ${ms(r.audio_ms)}`, '16 kHz 单声道 PCM', r.engine === 'minimax' ? 'MiniMax' : '本机合成', `耗时 ${ms(t.result?.ms)}`]} />
          </div>
        ) : null}
      </Out>
    </div>
  )
}

function FilePick({ accept, label, file, onFile }: { accept: string; label: string; file: File | null; onFile: (f: File | null) => void }) {
  const ref = React.useRef<HTMLInputElement>(null)
  return (
    <div className="flex min-w-0 flex-1 items-center gap-2">
      <input ref={ref} type="file" accept={accept} className="hidden" onChange={(e) => onFile(e.target.files?.[0] ?? null)} />
      <Button variant="outline" size="lg" onClick={() => ref.current?.click()}>
        <Icon icon={accept.startsWith('image') ? 'file.image' : 'file.audio'} data-icon="inline-start" />
        {label}
      </Button>
      <span className="min-w-0 truncate text-hud-sub text-muted-foreground">{file ? `${file.name} · ${bytes(file.size)}` : '未选择文件'}</span>
    </div>
  )
}

function TryAsr() {
  const t = useTry('speech.asr/1')
  const [file, setFile] = React.useState<File | null>(null)
  const r = t.result?.result as { text?: string; audio_ms?: number; engine?: string } | undefined
  return (
    <div className="flex flex-col gap-2.5">
      <div className="flex items-center gap-2">
        <FilePick accept="audio/wav,.wav" label="选择 WAV 文件" file={file} onFile={setFile} />
        <Run pending={t.pending} disabled={!file} onClick={async () => file && void t.run({}, [await readFile(file)])}>
          识别
        </Run>
      </div>
      <Out error={t.error}>
        {r?.text !== undefined ? (
          <>
            <p className="text-ed-value leading-relaxed" data-selectable="">
              {r.text || '未识别到语音'}
            </p>
            <Meta items={[`音频 ${ms(r.audio_ms)}`, r.engine === 'minimax' ? 'MiniMax' : '本机识别', `耗时 ${ms(t.result?.ms)}`]} />
          </>
        ) : null}
      </Out>
    </div>
  )
}

function TryEmbed() {
  const t = useTry('text.embed/1')
  const [text, setText] = React.useState('周四下午评审配对流程')
  const r = t.result?.result as { vectors?: number[][]; dimension?: number; model?: string } | undefined
  const v = r?.vectors?.[0] ?? []
  const norm = Math.sqrt(v.reduce((a, x) => a + x * x, 0))
  return (
    <div className="flex flex-col gap-2.5">
      <div className="flex gap-2">
        <Input value={text} onChange={(e) => setText(e.target.value)} placeholder="输入文本" />
        <Run pending={t.pending} disabled={!text} onClick={() => void t.run({ text })}>
          计算向量
        </Run>
      </div>
      <Out error={t.error}>
        {v.length ? (
          <>
            <Sparkline values={v.slice(0, 128)} width={480} height={32} ariaLabel="向量前 128 维" />
            <Meta items={[`${r?.dimension ?? v.length} 维`, `范数 ${norm.toFixed(3)}`, '图为前 128 维', r?.model, `耗时 ${ms(t.result?.ms)}`]} />
          </>
        ) : null}
      </Out>
    </div>
  )
}

function TryRecall() {
  const t = useTry('memory.recall/1')
  const [query, setQuery] = React.useState('出差住在哪里')
  const items = ((t.result?.result as { items?: Array<{ id: number; text: string; score: number }> } | undefined)?.items ?? []).slice(0, 5)
  return (
    <div className="flex flex-col gap-2.5">
      <div className="flex gap-2">
        <Input value={query} onChange={(e) => setQuery(e.target.value)} placeholder="输入问题" onKeyDown={(e) => e.key === 'Enter' && query && void t.run({ query })} />
        <Run pending={t.pending} disabled={!query} onClick={() => void t.run({ query })}>
          检索
        </Run>
      </div>
      <Out error={t.error}>
        {t.result ? (
          items.length ? (
            <>
              <ol className="flex flex-col">
                {items.map((it) => (
                  <li key={it.id} className="flex items-baseline gap-3 border-b border-dotted border-border py-1.5 last:border-b-0">
                    <span className="num w-12 shrink-0 text-hud-sub text-muted-foreground">{it.score.toFixed(3)}</span>
                    <span className="text-ed-value" data-selectable="">
                      {it.text}
                    </span>
                  </li>
                ))}
              </ol>
              <Meta items={['左列为相关度', `耗时 ${ms(t.result.ms)}`]} />
            </>
          ) : (
            <span className="text-hud-sub text-muted-foreground">没有相关记忆</span>
          )
        ) : null}
      </Out>
    </div>
  )
}

function TryVision() {
  const t = useTry('vision.understand/1')
  const [file, setFile] = React.useState<File | null>(null)
  const [prompt, setPrompt] = React.useState('请描述这张图片，并指出其中的重要信息。')
  const r = t.result?.result as { text?: string; model?: string } | undefined
  return (
    <div className="flex flex-col gap-2.5">
      <FilePick accept="image/jpeg,image/png,image/webp,image/heic" label="选择图片" file={file} onFile={setFile} />
      <div className="flex gap-2">
        <Input value={prompt} onChange={(e) => setPrompt(e.target.value)} placeholder="提问" />
        <Run pending={t.pending} disabled={!file} onClick={async () => file && void t.run({ prompt }, [await readFile(file)])}>
          理解
        </Run>
      </div>
      <Out error={t.error}>
        {r?.text ? (
          <>
            <p className="text-ed-value leading-relaxed" data-selectable="">
              {r.text}
            </p>
            <Meta items={[r.model, `耗时 ${ms(t.result?.ms)}`]} />
          </>
        ) : null}
      </Out>
    </div>
  )
}

/** capabilities a trial form exists for */
export const TRIABLE = new Set(['intent.classify', 'llm.chat/1', 'text.summarize/1', 'speech.tts/1', 'speech.asr/1', 'text.embed/1', 'memory.recall/1', 'vision.understand/1'])

export function CapabilityBadge({ id }: { id: string }) {
  return (
    <Badge variant="outline" className="num font-normal">
      {id}
    </Badge>
  )
}
