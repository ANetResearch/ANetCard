// Product copy (zh-CN): labels, status words and option lists. Formal, restrained and precise: no colloquialisms, no
// exclamation marks, no emoji, no second person; buttons begin with a verb; labels carry no full stop; product names
// stay in English (ANet Local, ANet Card, MiniMax, MLX). Status words always pair with a glyph (ui/common/status.tsx).
// Longer descriptions (page introductions, empty states, explanations) are in text.ts.
import type { CardSettings, HomeItem, LLM, LLMState, MessageKind, NodeStatus, Scope, Service } from '@/api/types'
import type { IconKey } from '@/ui/icons'
import { T } from '@/text'

export type Tone = 'on' | 'busy' | 'off' | 'error' | 'idle'

export const SCOPE: Record<Scope, { label: string; short: string; explain: string; icon: IconKey }> = {
  mine: { label: '仅本人设备', short: '本人', explain: T['services.scope_mine'], icon: 'scope.mine' },
  people: { label: '指定用户', short: '指定用户', explain: T['services.scope_people'], icon: 'scope.people' },
  public: { label: '所有人', short: '所有人', explain: T['services.scope_public'], icon: 'scope.public' },
}
export const PERSONAL_DATA_NOT_PUBLIC = '涉及个人数据，不能向所有人开放'

export const SERVICE_ICON: Record<string, IconKey> = {
  chat: 'svc.chat', summarize: 'svc.summarize', vision: 'svc.vision', asr: 'svc.asr', tts: 'svc.tts',
  intent: 'svc.intent', embed: 'svc.embed', memory: 'svc.memory', recordings: 'svc.recording', voice: 'svc.voice',
}

/** capability id -> service key (Services.swift serviceSpecs) */
export const CAPABILITY_SERVICE: Record<string, string> = {
  'llm.chat/1': 'chat', 'text.summarize/1': 'summarize', 'vision.understand/1': 'vision', 'speech.asr/1': 'asr',
  'speech.tts/1': 'tts', 'intent.classify': 'intent', 'text.embed/1': 'embed', 'memory.write/1': 'memory',
  'memory.recall/1': 'memory', 'blob.put/1': 'recordings', 'blob.get/1': 'recordings', 'voice.turn/1': 'voice',
}
export const SERVICE_TITLE: Record<string, string> = {
  chat: '对话模型', summarize: '摘要与待办', vision: '图像理解', asr: '语音识别', tts: '语音合成', intent: '意图识别',
  embed: '文本向量', memory: '个人记忆', recordings: '录音存储', voice: '语音对话',
}
export const CAPABILITY_TITLE: Record<string, string> = {
  'llm.chat/1': '对话', 'text.summarize/1': '摘要', 'vision.understand/1': '图像理解', 'speech.asr/1': '语音识别',
  'speech.tts/1': '语音合成', 'intent.classify': '意图识别', 'text.embed/1': '文本向量', 'memory.write/1': '写入记忆',
  'memory.recall/1': '检索记忆', 'blob.put/1': '保存文件', 'blob.get/1': '读取文件', 'voice.turn/1': '语音对话',
}

export const INTENT_LABEL: Record<string, string> = {
  note: '记录', remind: '提醒', recall: '回忆', chat: '对话', task: '任务', reply: '回复', app: '指令',
}

export const CALLER_KIND: Record<string, string> = { card: '本人设备', peer: 'ANet 用户', local: '本机' }
/** The kinds of paired device (the "card" limit class covers both). */
export const DEVICE_KIND: Record<string, string> = { card: 'ANet Card', phone: '手机' }

export const ENGINE_TITLE: Record<string, string> = {
  minimax: 'MiniMax', mlx: '本机大模型（MLX）', openai: 'OpenAI 兼容接口', apple: '本机（Apple）', local: '本机模型', network: 'ANet 网络',
  pipeline: '本机编排',
}

export function engineTitle(s: Service): string {
  return s.engines.find((e) => e.id === s.engine)?.title ?? ENGINE_TITLE[s.engine] ?? s.engine
}

// anet 0.3.9 reports hub.state as registered | registering | retrying | unregistered | idle | failed | error; the
// other keys cover older and later daemons.
const HUB_WORD: Record<string, string> = {
  registered: '已连接枢纽', connected: '已连接枢纽', online: '已连接枢纽', ready: '已连接枢纽', ok: '已连接枢纽',
  registering: '正在连接枢纽', connecting: '正在连接枢纽', retrying: '正在重新连接枢纽', reconnecting: '正在重新连接枢纽',
  unregistered: '未连接枢纽', idle: '未连接枢纽', disconnected: '未连接枢纽', offline: '未连接枢纽', unreachable: '枢纽不可达',
  failed: '枢纽连接异常', error: '枢纽连接异常', rejected: '枢纽拒绝注册', none: '未配置枢纽', disabled: '未启用枢纽',
}
export const hubWord = (state: string): string => HUB_WORD[state] ?? (state ? `枢纽状态：${state}` : '枢纽状态未知')
export const hubConnected = (state: string): boolean => ['registered', 'connected', 'online', 'ready', 'ok'].includes(state)
export const hubConnecting = (state: string): boolean => ['registering', 'connecting', 'retrying', 'reconnecting'].includes(state)

export function nodeState(n: NodeStatus | undefined): { tone: Tone; word: string } {
  if (!n) return { tone: 'idle', word: '正在读取' }
  if (!n.running) return n.message ? { tone: 'error', word: '异常' } : { tone: 'off', word: '已停止' }
  if (hubConnecting(n.hubState)) return { tone: 'busy', word: '正在连接' }
  return { tone: 'on', word: '运行中' }
}

export const LLM_WORD: Record<LLMState, { tone: Tone; word: string }> = {
  absent: { tone: 'idle', word: '未安装' },
  installing: { tone: 'busy', word: '正在安装' },
  installed: { tone: 'off', word: '已停止' },
  starting: { tone: 'busy', word: '正在启动' },
  running: { tone: 'on', word: '运行中' },
  failed: { tone: 'error', word: '异常' },
}

/** The phase line of a process in progress (installing, starting), from the backend's detail text. */
export function llmPhase(l: LLM): { phase: string; amount: string } {
  if (l.state === 'starting') return { phase: '正在载入模型', amount: '' }
  if (l.state !== 'installing') return { phase: '', amount: '' }
  const [head, amount = ''] = l.detail.split('：')
  if (head.startsWith('创建')) return { phase: '正在创建运行环境', amount }
  if (head.startsWith('安装')) return { phase: '正在安装 MLX 运行时', amount }
  if (head.startsWith('下载')) return { phase: '正在下载模型', amount }
  return { phase: head ? `正在${head}` : '正在安装', amount }
}
export const LLM_PHASE_LONGEST = '正在安装 MLX 运行时'

/** The settings window: eight pages in three groups (operation, capabilities, system). */
export const PAGES = [
  { id: 'overview', title: '概览', icon: 'nav.overview', group: 0, intro: T['overview.intro'] },
  { id: 'cards', title: '设备', icon: 'device.card', group: 0, intro: T['cards.intro'] },
  { id: 'comms', title: '通讯', icon: 'nav.messages', group: 0, intro: T['comms.intro'] },
  { id: 'services', title: '服务', icon: 'service', group: 1, intro: T['services.intro'] },
  { id: 'models', title: '模型', icon: 'svc.llm', group: 1, intro: T['models.intro'] },
  { id: 'data', title: '数据', icon: 'svc.storage', group: 1, intro: T['data.intro'] },
  { id: 'diagnostics', title: '诊断', icon: 'nav.diagnostics', group: 2, intro: T['diagnostics.intro'] },
  { id: 'general', title: '通用', icon: 'settings', group: 2, intro: T['general.intro'] },
] as const satisfies ReadonlyArray<{ id: string; title: string; icon: IconKey; group: number; intro: string }>
export type PageId = (typeof PAGES)[number]['id']
export const isPage = (p: string): p is PageId => PAGES.some((x) => x.id === p)

/** Tabs inside a page. */
export const COMMS_TABS = [
  { id: 'messages', label: '消息' },
  { id: 'tasks', label: '任务' },
  { id: 'contacts', label: '联系人' },
] as const
export type CommsTab = (typeof COMMS_TABS)[number]['id']
export const DIAG_TABS = [
  { id: 'status', label: '运行状态' },
  { id: 'usage', label: '用量' },
  { id: 'policy', label: '访问策略' },
  { id: 'paths', label: '文件位置' },
] as const
export type DiagTab = (typeof DIAG_TABS)[number]['id']

/** A place in the settings window: a page and, for pages with tabs, a tab. */
export interface Place { page: PageId; tab?: string }

/** Page names from earlier releases and from the menu-bar panel, mapped to the current pages. */
const LEGACY: Record<string, Place> = {
  contacts: { page: 'comms', tab: 'contacts' }, messages: { page: 'comms', tab: 'messages' }, tasks: { page: 'comms', tab: 'tasks' },
  sharing: { page: 'services' }, storage: { page: 'data' }, usage: { page: 'diagnostics', tab: 'usage' },
  node: { page: 'diagnostics', tab: 'status' }, policy: { page: 'diagnostics', tab: 'policy' }, about: { page: 'general' },
}
export function placeOf(name: string | null | undefined): Place | null {
  if (!name) return null
  const [page, tab] = name.split('.')
  if (isPage(page)) return { page, ...(tab ? { tab } : {}) }
  return LEGACY[page] ?? null
}

// ---- the card state document (CardState.swift) ----

/** the eight home items, in the order the card lists them */
export const HOME_ITEMS = ['messages', 'records', 'contacts', 'todos', 'ask', 'today', 'anet', 'settings'] as const satisfies readonly HomeItem[]
export const HOME_TITLE: Record<HomeItem, string> = {
  messages: '消息', records: '记录', contacts: '联系人', todos: '待办', ask: '随口问', today: '今日', anet: 'ANet 网络', settings: '设置',
}
export const isHomeItem = (v: string): v is HomeItem => (HOME_ITEMS as readonly string[]).includes(v)
export const DEFAULT_HOME: HomeItem[] = ['messages', 'records', 'contacts', 'todos']
export const DEFAULT_PHRASES = ['会后回你', '收到，谢谢', '稍等', '我同意']
export const HOME_SLOTS = 4
export const NAME_MAX = 16
export const PHRASES_MAX = 8
export const PHRASE_MAX = 12

type Option<V> = { value: V; label: string }
export const READOUT_OPTIONS: Array<Option<CardSettings['readout']>> = [
  { value: 'always', label: '始终' }, { value: 'screen_off', label: '仅熄屏时' }, { value: 'never', label: '关闭' },
]
export const SCREEN_OFF_OPTIONS: Array<Option<CardSettings['screen_off_s']>> = [
  { value: 15, label: '15 秒' }, { value: 30, label: '30 秒' }, { value: 60, label: '1 分钟' },
  { value: 120, label: '2 分钟' }, { value: 300, label: '5 分钟' }, { value: 600, label: '10 分钟' },
  { value: 0, label: '常亮' },
]
export const AUTO_LOCK_OPTIONS: Array<Option<CardSettings['auto_lock_s']>> = [
  { value: 0, label: '熄屏时' }, { value: 60, label: '熄屏 1 分钟后' }, { value: 300, label: '熄屏 5 分钟后' },
  { value: 900, label: '熄屏 15 分钟后' }, { value: 3600, label: '熄屏 1 小时后' },
]
export const NETWORK_OPTIONS: Array<Option<CardSettings['network']>> = [
  { value: 'ask', label: '询问' }, { value: 'allow', label: '允许' }, { value: 'deny', label: '不允许' },
]

// ---- message archive ----

export const MESSAGE_KIND: Record<MessageKind, string> = { text: '文字', voice: '语音', quick: '快捷短语', task: '任务', answer: '回答' }
const MESSAGE_STATE: Record<string, { tone: Tone; word: string }> = {
  sent: { tone: 'off', word: '已发送' }, delivered: { tone: 'on', word: '已送达' }, read: { tone: 'on', word: '已读' },
  failed: { tone: 'error', word: '发送失败' }, received: { tone: 'on', word: '已接收' }, pending: { tone: 'busy', word: '正在发送' },
}
export const messageState = (state: string): { tone: Tone; word: string } =>
  MESSAGE_STATE[state] ?? { tone: 'idle', word: state ? `状态：${state}` : '状态未知' }
export const DIRECTION: Record<'in' | 'out', string> = { in: '收到', out: '发出' }
