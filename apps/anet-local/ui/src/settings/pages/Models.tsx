// 模型: the local MLX model (catalogue, install with progress, start and stop, mirrors), the on-device engines
// (intent, embedding, speech recognition, speech synthesis), the providers (MiniMax, OpenAI-compatible, Apple voices)
// and the local model servers found on this Mac.
import * as React from 'react'
import { errorText, post } from '@/api/client'
import { mutate, useQuery } from '@/api/store'
import type { Engines, LLM, ProviderTest, Providers, Settings, Status } from '@/api/types'
import { TickGauge } from '@/charts/lieflat/TickGauge'
import { LLM_PHASE_LONGEST, LLM_WORD, llmPhase } from '@/copy'
import { T } from '@/text'
import { duration, int } from '@/lib/format'
import { cn } from '@/lib/utils'
import { Badge } from '@/ui/components/ui/badge'
import { Collapsible, CollapsibleContent, CollapsibleTrigger } from '@/ui/components/ui/collapsible'
import { Button } from '@/ui/components/ui/button'
import { Field, FieldDescription, FieldLabel } from '@/ui/components/ui/field'
import { Input } from '@/ui/components/ui/input'
import { InputGroup, InputGroupAddon, InputGroupButton, InputGroupInput } from '@/ui/components/ui/input-group'
import { RadioGroup, RadioGroupItem } from '@/ui/components/ui/radio-group'
import { Select, SelectContent, SelectItem, SelectTrigger, SelectValue } from '@/ui/components/ui/select'
import { Separator } from '@/ui/components/ui/separator'
import { Spinner } from '@/ui/components/ui/spinner'
import { useAction, useNow, notify } from '@/ui/common/hooks'
import { CopyButton, KV, Section } from '@/ui/common/parts'
import { StatusWord } from '@/ui/common/status'
import { Icon, StateIcon } from '@/ui/icons'
import { ThinkingStatus } from '@/ui/motion/motion'
import type { PageProps } from '../Settings'
import { Loaded, PageIntro, ResultAlert } from '../shared'

// GET /api/engines probes local model servers and speech availability on every call, so it is polled quickly only
// while the MLX model is installing or starting; the 2 s status poll covers everything else.
export function ModelsPage(_: PageProps) {
  const [poll, setPoll] = React.useState(15000)
  const q = useQuery<Engines>('/api/engines', poll)
  const busy = q.data ? q.data.mlx.state === 'installing' || q.data.mlx.state === 'starting' : false
  const { data: status } = useQuery<Status>('/api/status')
  React.useEffect(() => setPoll(busy ? 2000 : 15000), [busy])
  const llmState = status?.llm.state
  React.useEffect(() => {
    // the cheap status poll notices a state change first; then the engines view catches up at once
    if (llmState && q.data && llmState !== q.data.mlx.state) void q.refetch()
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [llmState])
  const providers = useQuery<Providers>('/api/providers', 0)
  return (
    <>
      <PageIntro text={T['models.intro']} />
      <Loaded q={q}>
        {(e) => (
          <>
            <LocalModel l={e.mlx} />
            {providers.data ? <ProvidersSection p={providers.data} servers={e.servers} /> : null}
            <LocalEngines e={e} />
          </>
        )}
      </Loaded>
    </>
  )
}

// ---- MLX ----
function LocalModel({ l }: { l: LLM }) {
  const now = useNow(1000)
  const word = LLM_WORD[l.state]
  const live = l.state === 'running' || l.state === 'starting'
  const busy = l.state === 'installing' || l.state === 'starting'
  const { phase, amount } = llmPhase(l)
  const installed = l.installedModels.includes(l.model.id) && l.runtimeInstalled
  const [act, pending] = useAction((action: 'install' | 'start' | 'stop', model?: string) => mutate(`/api/engines/mlx/${action}`, model ? { model } : {}, '/api/engines'))
  const [select, selecting] = useAction((model: string) => mutate('/api/engines/mlx/select', { model }))
  const pct = Math.round(l.progress * 100)

  return (
    <Section
      title="本机大模型（MLX）"
      description={T['models.mlx_desc']}
      action={busy ? null : <StatusWord tone={word.tone} word={word.word} />}
      contentClassName="flex flex-col gap-4"
    >
      <div className="flex items-center gap-4 rounded-lg bg-muted/50 px-4 py-3.5">
        {l.state === 'installing' ? (
          <TickGauge value={pct} center={`${pct}%`} sub={`尚余 ${100 - pct}%`} size={200} ariaLabel={`安装进度 ${pct}%`} />
        ) : (
          <span className="flex size-9 shrink-0 items-center justify-center rounded-md bg-card ring-1 ring-foreground/10">
            <StateIcon icon="model.state" alt={!live} spring="smooth" className="size-4" />
          </span>
        )}
        <div className="flex min-w-0 flex-1 flex-col gap-1">
          <span className="text-ed-value font-[560]">{l.model.title}</span>
          <span className="text-hud-sub text-muted-foreground">
            {busy ? <ThinkingStatus text={phase} longest={LLM_PHASE_LONGEST} /> : l.state === 'failed' ? l.detail : l.state === 'running' ? `已运行 ${duration(now - l.startedAt)} · 127.0.0.1:${l.port}` : installed ? '已安装，调用时可自动启动' : '尚未安装'}
          </span>
          {l.state === 'installing' ? (
            <span className="tnum text-hud-sub text-muted-foreground">
              {amount ? `已下载 ${amount}，共约 ${l.model.size}` : `模型约 ${l.model.size}`} · 1 刻度 = 1%
            </span>
          ) : null}
        </div>
        <div className="flex shrink-0 items-center gap-2">
          {!installed && l.state !== 'installing' ? (
            <Button size="lg" disabled={pending} onClick={() => void act('install', l.model.id)}>
              <Icon icon="add" data-icon="inline-start" />
              安装 {l.model.title}
            </Button>
          ) : null}
          {installed || live ? (
            <Button size="lg" variant={live ? 'outline' : 'default'} disabled={pending || l.state === 'installing'} onClick={() => void act(live ? 'stop' : 'start')}>
              <StateIcon icon="model.toggle" alt={live} data-icon="inline-start" />
              {live ? '停止' : '启动'}
            </Button>
          ) : null}
        </div>
      </div>

      <div className="flex flex-col gap-2">
        <span className="cap">模型</span>
        <RadioGroup value={l.model.id} onValueChange={(v) => void select(String(v))} disabled={selecting || busy} className="grid-cols-3 gap-2.5" aria-label="本机大模型">
          {l.catalog.map((m) => {
            const have = l.installedModels.includes(m.id)
            return (
              <label key={m.id} className={cn('flex items-start gap-2.5 rounded-md px-3 py-2.5 ring-1 ring-border transition-colors', l.model.id === m.id ? 'bg-muted/50 ring-foreground/35' : 'hover:ring-foreground/20')}>
                <RadioGroupItem value={m.id} className="mt-0.5" />
                <span className="flex min-w-0 flex-col gap-0.5">
                  <span className="flex items-center gap-1.5">
                    <span className="text-ed-value font-medium">{m.title}</span>
                    {have ? (
                      <Badge variant="secondary" className="h-4 px-1.5 font-normal">
                        已下载
                      </Badge>
                    ) : null}
                  </span>
                  <span className="text-hud-sub text-muted-foreground">
                    <span className="tnum">{m.size}</span> · 约需 <span className="tnum">{m.memoryGB}</span> GB 内存
                  </span>
                  <span className="num truncate text-[10px] leading-4 text-muted-foreground" title={m.repo}>
                    {m.repo.replace('mlx-community/', '')}
                  </span>
                </span>
              </label>
            )
          })}
        </RadioGroup>
        <span className="text-hud-sub text-muted-foreground">{T['models.switch_hint']}</span>
      </div>

      <Collapsible>
        <CollapsibleTrigger className="group flex items-center gap-1.5 text-hud-sub font-[560] text-muted-foreground outline-none hover:text-foreground focus-visible:ring-2 focus-visible:ring-ring/30">
          <Icon icon="chevron.right" className="size-3.5 transition-transform group-data-[panel-open]:rotate-90" />
          运行环境与下载源
        </CollapsibleTrigger>
        <CollapsibleContent>
          <div className="flex flex-col gap-4 pt-3">
            <KV
              rows={[
                ['运行环境', <StatusWord tone={l.runtimeInstalled ? 'on' : 'idle'} word={l.runtimeInstalled ? '已安装' : '未安装'} />],
                ['服务地址', <span className="num">http://127.0.0.1:{l.port}/v1</span>],
                l.pid ? ['进程', <span className="num">PID {l.pid}</span>] : null,
              ]}
            />
            <Mirrors />
          </div>
        </CollapsibleContent>
      </Collapsible>
    </Section>
  )
}

function Mirrors() {
  const { data: s } = useQuery<Settings>('/api/settings', 0)
  const [mirror, setMirror] = React.useState<string | null>(null)
  const [pypi, setPypi] = React.useState<string | null>(null)
  const [save, saving] = useAction(async () => {
    await mutate('/api/settings', { 'llm.mirror': mirror ?? s?.['llm.mirror'], 'llm.pypi': pypi ?? s?.['llm.pypi'] }, '/api/settings')
    setMirror(null)
    setPypi(null)
    notify('下载源已保存')
  })
  if (!s) return null
  const dirty = (mirror !== null && mirror !== s['llm.mirror']) || (pypi !== null && pypi !== s['llm.pypi'])
  return (
    <div className="grid grid-cols-[minmax(0,1fr)_minmax(0,1fr)_auto] items-end gap-3">
      <Field className="gap-1.5">
        <FieldLabel className="cap">模型下载源</FieldLabel>
        <Input className="num" value={mirror ?? s['llm.mirror']} onChange={(e) => setMirror(e.target.value)} spellCheck={false} />
      </Field>
      <Field className="gap-1.5">
        <FieldLabel className="cap">Python 软件源</FieldLabel>
        <Input className="num" value={pypi ?? s['llm.pypi']} onChange={(e) => setPypi(e.target.value)} spellCheck={false} />
      </Field>
      <Button variant="outline" disabled={!dirty || saving} onClick={() => void save()}>
        保存
      </Button>
    </div>
  )
}

// ---- on-device engines ----
function LocalEngines({ e }: { e: Engines }) {
  const [act, pending] = useAction((id: string, action: string) => mutate(`/api/engines/${id}/${action}`, {}, '/api/engines'))
  const accuracy = typeof e.intent.info.accuracy === 'number' ? `准确率 ${(e.intent.info.accuracy * 100).toFixed(1)}%` : null
  const rows: Array<{ key: string; icon: Parameters<typeof Icon>[0]['icon']; title: string; tone: 'on' | 'off' | 'idle'; word: string; sub: string; action?: React.ReactNode }> = [
    {
      key: 'intent', icon: 'svc.intent', title: '意图识别模型',
      tone: e.intent.loaded ? 'on' : e.intent.installed ? 'off' : 'idle', word: e.intent.loaded ? '已载入' : e.intent.installed ? '未载入' : '未安装',
      sub: e.intent.installed ? [`${e.intent.labels.length || 7} 类意图`, accuracy, '在本机运行'].filter(Boolean).join(' · ') : '模型文件不在本机',
      action: e.intent.installed ? (
        <Button variant="outline" size="sm" disabled={pending} onClick={() => void act('intent', e.intent.loaded ? 'stop' : 'start')}>
          {e.intent.loaded ? '卸载' : '载入'}
        </Button>
      ) : undefined,
    },
    {
      key: 'embedding', icon: 'svc.embed', title: '句向量',
      tone: e.embedding.loaded ? 'on' : 'off', word: e.embedding.loaded ? '已载入' : '未载入',
      sub: e.embedding.loaded ? `${int(e.embedding.dimension)} 维 · Apple NaturalLanguage` : 'Apple NaturalLanguage · 个人记忆与意图识别依赖此引擎',
      action: (
        <Button variant="outline" size="sm" disabled={pending} onClick={() => void act('embedding', e.embedding.loaded ? 'stop' : 'start')}>
          {e.embedding.loaded ? '卸载' : '载入'}
        </Button>
      ),
    },
    {
      key: 'asr', icon: 'svc.asr', title: '语音识别',
      tone: e.asr.installed ? 'on' : 'idle', word: e.asr.installed ? '已安装' : '未安装',
      sub: `${e.asr.locale} · Apple 语音识别，在本机完成`,
      action: e.asr.installed ? undefined : (
        <Button variant="outline" size="sm" disabled={pending} onClick={() => void act('asr', 'install')}>
          {pending ? <Spinner data-icon="inline-start" /> : null}
          安装语言资源
        </Button>
      ),
    },
    {
      key: 'tts', icon: 'svc.tts', title: '语音合成',
      tone: e.tts.voices > 0 ? 'on' : 'idle', word: e.tts.voices > 0 ? '可用' : '无语音',
      sub: `${e.tts.voices} 个中英文系统语音 · 在下方 Apple 语音中选择`,
    },
  ]
  return (
    <Section title="本机引擎" description={T['models.engines_desc']} flush>
      <div className="flex flex-col divide-y divide-border">
        {rows.map((r) => (
          <div key={r.key} className="flex min-h-[56px] items-center gap-3.5 px-5 py-2.5">
            <Icon icon={r.icon} className="size-4 text-muted-foreground" />
            <span className="flex min-w-0 flex-1 flex-col">
              <span className="text-ed-value font-medium">{r.title}</span>
              <span className="truncate text-hud-sub text-muted-foreground">{r.sub}</span>
            </span>
            <span className="w-[72px]">
              <StatusWord tone={r.tone} word={r.word} />
            </span>
            <span className="flex w-[104px] justify-end">{r.action}</span>
          </div>
        ))}
      </div>
    </Section>
  )
}

// ---- providers ----
function useTest(id: string) {
  const [state, setState] = React.useState<{ pending: boolean; result: ProviderTest | null; error: string | null }>({ pending: false, result: null, error: null })
  const run = async () => {
    setState({ pending: true, result: null, error: null })
    try {
      setState({ pending: false, result: await post<ProviderTest>(`/api/providers/${id}/test`), error: null })
    } catch (e) {
      setState({ pending: false, result: null, error: errorText(e) })
    }
  }
  return { ...state, run }
}

function TestResult({ t }: { t: ReturnType<typeof useTest> }) {
  if (t.error) return <ResultAlert ok={false} title="测试未通过">{t.error}</ResultAlert>
  if (t.result) return <ResultAlert ok title={`连接正常 · ${int(t.result.ms)} ms`}>{t.result.reply}</ResultAlert>
  return null
}

/** Key field: never shows a stored key; "已保存" when one exists; an empty save deletes it. */
function KeyField({ id, label, saved, value, onChange }: { id: string; label: string; saved: boolean; value: string; onChange: (v: string) => void }) {
  const [show, setShow] = React.useState(false)
  return (
    <Field className="gap-1.5">
      <FieldLabel htmlFor={id} className="cap">
        {label}
      </FieldLabel>
      <InputGroup>
        <InputGroupAddon>
          <Icon icon="key" />
        </InputGroupAddon>
        <InputGroupInput
          id={id}
          type={show ? 'text' : 'password'}
          className="num"
          value={value}
          onChange={(e) => onChange(e.target.value)}
          placeholder={saved ? '输入新密钥以替换' : '输入 API 密钥'}
          autoComplete="off"
          spellCheck={false}
        />
        <InputGroupAddon align="inline-end">
          {saved && !value ? (
            <Badge variant="secondary" className="font-normal">
              <Icon icon="check" />
              已保存
            </Badge>
          ) : null}
          <InputGroupButton size="icon-xs" aria-label={show ? '隐藏输入' : '显示输入'} onClick={() => setShow((v) => !v)} disabled={!value}>
            <StateIcon icon="eye" alt={show} />
          </InputGroupButton>
        </InputGroupAddon>
      </InputGroup>
    </Field>
  )
}

function ProvidersSection({ p, servers }: { p: Providers; servers: Engines['servers'] }) {
  return (
    <>
      <Section title="模型服务商" description={T['models.providers_desc']} contentClassName="flex flex-col gap-5 py-5">
        <MiniMaxForm p={p.minimax} />
        <Separator />
        <OpenAIForm p={p.openai} />
        <Separator />
        <AppleVoiceForm p={p.apple} />
      </Section>
      <Section title="本机检测到的模型服务" description={T['models.servers_desc']} contentClassName={servers.length ? 'px-3 py-2' : undefined}>
        {servers.length === 0 ? (
          <p className="text-hud-sub text-muted-foreground">{T['models.servers_empty']}</p>
        ) : (
          servers.map((srv) => <ServerRow key={srv.baseURL} srv={srv} configured={p.openai.baseURL === srv.baseURL} />)
        )}
      </Section>
    </>
  )
}

function ProviderHead({ title, configured, note }: { title: string; configured: boolean; note: string }) {
  return (
    <div className="flex items-center gap-2">
      <span className="text-ed-value font-[560]">{title}</span>
      <StatusWord tone={configured ? 'on' : 'idle'} word={configured ? '已配置' : '未配置'} />
      <span className="ml-auto text-hud-sub text-muted-foreground">{note}</span>
    </div>
  )
}

function MiniMaxForm({ p }: { p: Providers['minimax'] }) {
  const [key, setKey] = React.useState('')
  const [chatModel, setChatModel] = React.useState<string | null>(null)
  const [voice, setVoice] = React.useState<string | null>(null)
  const test = useTest('minimax')
  const [save, saving] = useAction(async (body: Record<string, string>) => {
    await mutate('/api/providers/minimax', body, '/api/providers')
    setKey('')
    setChatModel(null)
    setVoice(null)
    notify('key' in body && body.key === '' ? 'MiniMax 密钥已删除' : 'MiniMax 设置已保存')
  })
  const body = { ...(key ? { key } : {}), ...(chatModel !== null ? { chatModel } : {}), ...(voice !== null ? { voice } : {}) }
  return (
    <div className="flex flex-col gap-3">
      <ProviderHead title="MiniMax" configured={p.configured} note="对话、摘要、图像理解、语音识别与合成" />
      <div className="grid grid-cols-[minmax(0,1.4fr)_minmax(0,1fr)_minmax(0,1fr)] gap-3">
        <KeyField id="mm-key" label="API 密钥" saved={p.configured} value={key} onChange={setKey} />
        <Field className="gap-1.5">
          <FieldLabel className="cap">对话模型</FieldLabel>
          <Input className="num" value={chatModel ?? p.chatModel} onChange={(e) => setChatModel(e.target.value)} spellCheck={false} />
        </Field>
        <Field className="gap-1.5">
          <FieldLabel className="cap">合成音色</FieldLabel>
          <Input className="num" value={voice ?? p.voice} onChange={(e) => setVoice(e.target.value)} spellCheck={false} />
        </Field>
      </div>
      <div className="flex items-center gap-2">
        <Button size="sm" disabled={saving || Object.keys(body).length === 0} onClick={() => void save(body)}>
          保存
        </Button>
        <Button variant="outline" size="sm" disabled={!p.configured || test.pending} onClick={() => void test.run()}>
          {test.pending ? <Spinner data-icon="inline-start" /> : null}
          测试连接
        </Button>
        {p.configured ? (
          <Button variant="ghost" size="sm" className="ml-auto text-muted-foreground" disabled={saving} onClick={() => void save({ key: '' })}>
            删除密钥
          </Button>
        ) : null}
      </div>
      <TestResult t={test} />
    </div>
  )
}

function OpenAIForm({ p }: { p: Providers['openai'] }) {
  const [key, setKey] = React.useState('')
  const [baseURL, setBaseURL] = React.useState<string | null>(null)
  const [model, setModel] = React.useState<string | null>(null)
  const test = useTest('openai')
  const [save, saving] = useAction(async (body: Record<string, string>) => {
    await mutate('/api/providers/openai', body, '/api/providers')
    setKey('')
    setBaseURL(null)
    setModel(null)
    notify('key' in body && body.key === '' ? '接口密钥已删除' : 'OpenAI 兼容接口已保存')
  })
  const body = { ...(key ? { key } : {}), ...(baseURL !== null ? { baseURL } : {}), ...(model !== null ? { model } : {}) }
  return (
    <div className="flex flex-col gap-3">
      <ProviderHead title="OpenAI 兼容接口" configured={p.configured} note="对话、摘要与图像理解" />
      <div className="grid grid-cols-[minmax(0,1.4fr)_minmax(0,1fr)_minmax(0,1fr)] gap-3">
        <Field className="gap-1.5">
          <FieldLabel className="cap">接口地址</FieldLabel>
          <Input className="num" value={baseURL ?? p.baseURL} onChange={(e) => setBaseURL(e.target.value)} placeholder="https://api.example.com/v1" spellCheck={false} />
        </Field>
        <Field className="gap-1.5">
          <FieldLabel className="cap">模型</FieldLabel>
          <Input className="num" value={model ?? p.model} onChange={(e) => setModel(e.target.value)} placeholder="模型名称" spellCheck={false} />
        </Field>
        <KeyField id="oa-key" label="API 密钥（可选）" saved={p.hasKey} value={key} onChange={setKey} />
      </div>
      <div className="flex items-center gap-2">
        <Button size="sm" disabled={saving || Object.keys(body).length === 0} onClick={() => void save(body)}>
          保存
        </Button>
        <Button variant="outline" size="sm" disabled={!p.configured || test.pending} onClick={() => void test.run()}>
          {test.pending ? <Spinner data-icon="inline-start" /> : null}
          测试连接
        </Button>
        {p.hasKey ? (
          <Button variant="ghost" size="sm" className="ml-auto text-muted-foreground" disabled={saving} onClick={() => void save({ key: '' })}>
            删除密钥
          </Button>
        ) : null}
      </div>
      {!p.configured ? <FieldDescription className="text-hud-sub">{T['models.openai_hint']}</FieldDescription> : null}
      <TestResult t={test} />
    </div>
  )
}

const QUALITY: Record<number, string> = { 1: '标准', 2: '增强', 3: '高品质' }

function AppleVoiceForm({ p }: { p: Providers['apple'] }) {
  const test = useTest('apple')
  const [save, saving] = useAction((voice: string) => mutate('/api/providers/apple', { voice }, '/api/providers'))
  const items = p.voices.map((v) => ({ value: v.id, label: `${v.name} · ${v.language} · ${QUALITY[v.quality] ?? '标准'}` }))
  return (
    <div className="flex flex-col gap-3">
      <ProviderHead title="Apple 语音" configured={p.voices.length > 0} note="本机语音合成，不经过网络" />
      <div className="flex items-end gap-2">
        <Field className="max-w-96 gap-1.5">
          <FieldLabel className="cap">合成语音</FieldLabel>
          <Select items={items} value={p.voice || null} onValueChange={(v) => v && void save(String(v))} disabled={saving}>
            <SelectTrigger className="w-full">
              <SelectValue placeholder="系统默认（zh-CN）" />
            </SelectTrigger>
            <SelectContent>
              {items.map((it) => (
                <SelectItem key={it.value} value={it.value}>
                  {it.label}
                </SelectItem>
              ))}
            </SelectContent>
          </Select>
        </Field>
        <Button variant="outline" size="sm" className="mb-0.5" disabled={test.pending} onClick={() => void test.run()}>
          {test.pending ? <Spinner data-icon="inline-start" /> : null}
          测试合成
        </Button>
      </div>
      <TestResult t={test} />
    </div>
  )
}

function ServerRow({ srv, configured }: { srv: Engines['servers'][number]; configured: boolean }) {
  const [use, pending] = useAction(async () => {
    await mutate('/api/providers/openai', { baseURL: srv.baseURL, model: srv.models[0] ?? '' }, '/api/providers')
    notify(`已将 ${srv.name} 设为 OpenAI 兼容接口`)
  })
  return (
    <div className="flex items-center gap-3 rounded-md px-2 py-2">
      <Icon icon="service" className="size-4 text-muted-foreground" />
      <span className="flex min-w-0 flex-1 flex-col gap-1">
        <span className="flex items-center gap-2">
          <span className="text-ed-value font-medium">{srv.name}</span>
          <span className="num text-hud-sub text-muted-foreground">{srv.baseURL}</span>
          <CopyButton text={srv.baseURL} label="复制地址" size="icon-xs" />
        </span>
        <span className="flex flex-wrap gap-1">
          {srv.models.map((m) => (
            <Badge key={m} variant="outline" className="num font-normal">
              {m}
            </Badge>
          ))}
        </span>
      </span>
      {configured ? (
        <StatusWord tone="on" word="正在使用" />
      ) : (
        <Button variant="outline" size="sm" disabled={pending || srv.models.length === 0} onClick={() => void use()}>
          用作 OpenAI 兼容接口
        </Button>
      )}
    </div>
  )
}
