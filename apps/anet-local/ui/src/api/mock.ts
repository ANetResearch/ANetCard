// Mock of the anetlocal API, active only without the native bridge (a plain browser): previews, development and
// screenshots. Shapes follow API.swift exactly; the data is deterministic (lieflat rnd, never Math.random) and the
// state machine is small but real: services, pairing, the MLX install and start, memory and recordings, the card state
// documents and contacts all change.
// URL switches (before the hash): ?mlx=absent|installing|installed|starting|running|failed  ?pair=0|open|pending
import type {
  AppleVoice, Card, InboxItem, InboxPanel, CardSettings, CardState, CardsInfo, CapabilityUsage, CallerUsage, Contact, ContactsInfo, Conversation,
  Engines, HomeItem, LLM, LLMModel, LLMState, MemoryItem, Message, MessageAudio, NodeInfo, Pairing, PairingSession,
  Providers, RecentCall, Recording, Scope, SeriesPoint, Service, Settings, Status, StorageInfo, TaskItem, Thread, Usage,
  Grant, LimitClass, LimitSet,
  PairOffer, PairOfferItem,
} from './types'

type Reply = { status: number; body: string }
type Obj = Record<string, unknown>

const rnd = (i: number, k: number) => Math.abs(((i * 73856093) ^ (k * 19349663)) % 1000) / 1000
const now = () => Date.now() / 1000
const params = new URLSearchParams(typeof location === 'undefined' ? '' : location.search)
const T0 = now()

const AID_SELF = 'bafyreihq3w6lqzsbjx7bwqjt4ckdx5ydhvoqp6hg2hmoc5zxksbz4qjd3a'
const PEER_A = 'bafyreicfxsg5yv2kqhnx6zjv3a5yq4ozsm7atbbr7d6e2xyo7hxwq3pjxm'
const PEER_B = 'bafyreigx2lmzv7d5hq3cwyrk4nfbtj6aiwxo5ue3pqzlsv7mcyrhkd2f4u'
const HOME = '/Users/anet'
const SUPPORT = `${HOME}/Library/Application Support/ANetLocal`

// ---- services (Services.swift serviceSpecs) ----
const SPECS: Array<Pick<Service, 'key' | 'title' | 'summary' | 'capabilities' | 'publicAllowed'> & { engines: string[] }> = [
  { key: 'chat', title: '对话模型', summary: '按个人配置调用大模型，回答问题与对话。', capabilities: ['llm.chat/1'], engines: ['minimax', 'mlx', 'openai', 'network'], publicAllowed: true },
  { key: 'summarize', title: '摘要与待办', summary: '把转写或长文整理为标题、摘要与待办。', capabilities: ['text.summarize/1'], engines: ['minimax', 'mlx', 'openai'], publicAllowed: true },
  { key: 'vision', title: '图像理解', summary: '多模态模型理解图像并回答问题。', capabilities: ['vision.understand/1'], engines: ['minimax', 'openai'], publicAllowed: true },
  { key: 'asr', title: '语音识别', summary: '音频转文字。本机识别不经过网络。', capabilities: ['speech.asr/1'], engines: ['apple', 'minimax'], publicAllowed: true },
  { key: 'tts', title: '语音合成', summary: '文字转语音，16 kHz PCM。本机合成不经过网络。', capabilities: ['speech.tts/1'], engines: ['apple', 'minimax'], publicAllowed: true },
  { key: 'intent', title: '意图识别', summary: '判断一句话是记录、提醒、回忆、对话、任务、回复还是指令。', capabilities: ['intent.classify'], engines: ['local', 'network'], publicAllowed: true },
  { key: 'embed', title: '文本向量', summary: '本机句向量，用于检索与聚类。', capabilities: ['text.embed/1'], engines: ['apple'], publicAllowed: true },
  { key: 'memory', title: '个人记忆', summary: '保存笔记与事件，并按问题检索。数据只在本机。', capabilities: ['memory.write/1', 'memory.recall/1'], engines: ['local'], publicAllowed: false },
  { key: 'recordings', title: '录音存储', summary: '保存卡片录音与附件，内容寻址。数据只在本机。', capabilities: ['blob.put/1', 'blob.get/1'], engines: ['local'], publicAllowed: false },
  { key: 'voice', title: '语音对话', summary: '一轮语音对话：识别、意图判断、回答与逐句朗读。', capabilities: ['voice.turn/1'], engines: ['pipeline'], publicAllowed: true },
]
const ENGINE_TITLES: Record<string, string> = {
  minimax: 'MiniMax', mlx: '本机大模型（MLX）', openai: 'OpenAI 兼容接口', apple: '本机（Apple）', local: '本机模型', network: 'ANet 网络',
  pipeline: '本机编排',
}
type StoredGrant = Omit<Grant, 'state'>
interface MockService { enabled: boolean; scope: Scope; engine: string; grants: StoredGrant[]; limits: Partial<Record<LimitClass, Partial<LimitSet>>> }
const LIMIT_DEFAULTS: Record<LimitClass, LimitSet> = {
  card: { perCallerPerMinute: 0, perCallerPerDay: 0, totalPerMinute: 0, concurrent: 0 },
  peer: { perCallerPerMinute: 6, perCallerPerDay: 200, totalPerMinute: 30, concurrent: 2 },
}
const grant = (aid: string, label: string, addedAt: number, extra: Partial<StoredGrant> = {}): StoredGrant =>
  ({ aid, label, addedAt, expiresAt: null, enabled: true, limits: null, ...extra })
const serviceSettings: Record<string, MockService> = {
  chat: { enabled: true, scope: 'people', engine: 'minimax', limits: {}, grants: [grant(PEER_A, '王经理', T0 - 9 * 86400, { limits: { perCallerPerDay: 50 } })] },
  summarize: { enabled: true, scope: 'mine', engine: 'minimax', limits: {}, grants: [] },
  vision: { enabled: false, scope: 'mine', engine: 'minimax', limits: {}, grants: [] },
  asr: { enabled: true, scope: 'mine', engine: 'apple', limits: {}, grants: [] },
  tts: { enabled: true, scope: 'people', engine: 'apple', limits: { peer: { perCallerPerMinute: 10 } },
    grants: [grant(PEER_A, '王经理', T0 - 9 * 86400), grant(PEER_B, '', T0 - 2 * 86400, { expiresAt: T0 - 3600 })] },
  intent: { enabled: true, scope: 'public', engine: 'local', limits: {}, grants: [] },
  embed: { enabled: true, scope: 'mine', engine: 'apple', limits: {}, grants: [] },
  memory: { enabled: true, scope: 'mine', engine: 'local', limits: {}, grants: [] },
  recordings: { enabled: true, scope: 'mine', engine: 'local', limits: {}, grants: [] },
  voice: { enabled: true, scope: 'mine', engine: 'pipeline', limits: {}, grants: [] },
}
const grantState = (g: StoredGrant): Grant['state'] => (!g.enabled ? 'disabled' : g.expiresAt !== null && g.expiresAt <= now() ? 'expired' : 'active')
const limitsOf = (s: MockService): Record<LimitClass, LimitSet> => ({
  card: { ...LIMIT_DEFAULTS.card, ...s.limits.card },
  peer: { ...LIMIT_DEFAULTS.peer, ...s.limits.peer },
})
const activePeers = (s: MockService): string[] => s.grants.filter((g) => grantState(g) === 'active').map((g) => g.aid)

// ---- usage: an hourly rhythm over 30 days, split over capabilities and callers ----
const CAP_SHARE: Array<[string, number, number]> = [
  // capability, share, typical ms
  ['intent.classify', 0.24, 6], ['llm.chat/1', 0.19, 1850], ['speech.asr/1', 0.16, 640], ['speech.tts/1', 0.14, 420],
  ['memory.recall/1', 0.07, 24], ['text.summarize/1', 0.05, 2400], ['memory.write/1', 0.05, 21], ['blob.put/1', 0.04, 35],
  ['text.embed/1', 0.02, 18], ['blob.get/1', 0.01, 9], ['voice.turn/1', 0.03, 2600],
]
const hourly = (h: number): number => {
  const hod = new Date(h * 3600 * 1000).getHours()
  const day = Math.floor(h / 24)
  const weekend = [0, 6].includes(new Date(h * 3600 * 1000).getDay())
  const shape = hod < 7 ? 0.04 : hod < 9 ? 0.5 : hod < 12 ? 1 : hod < 14 ? 0.7 : hod < 18 ? 0.95 : hod < 22 ? 0.75 : 0.2
  return Math.round((weekend ? 32 : 62) * shape * (0.7 + rnd(h % 9973, 3) * 0.6) * (0.85 + rnd(day, 11) * 0.3))
}
const failureRate = (h: number) => (rnd(h % 9973, 17) > 0.86 ? 0.06 : 0.008)

function series(hours: number): SeriesPoint[] {
  const bucket = hours <= 24 ? 3600 : 86400
  const since = now() - hours * 3600
  const first = Math.floor(since / bucket) + 1
  const last = Math.floor(now() / bucket)
  const out: SeriesPoint[] = []
  for (let b = first; b <= last; b++) {
    let calls = 0
    let failures = 0
    for (let h = (b * bucket) / 3600; h < ((b + 1) * bucket) / 3600; h++) {
      if (h * 3600 > now()) break
      const c = hourly(h)
      calls += c
      failures += Math.round(c * failureRate(h))
    }
    out.push({ t: b * bucket, calls, failures })
  }
  return out
}

function usage(hours: number): Usage {
  const s = series(hours)
  const calls = s.reduce((a, p) => a + p.calls, 0)
  const failures = s.reduce((a, p) => a + p.failures, 0)
  const byCapability: CapabilityUsage[] = CAP_SHARE.map(([capability, share, typical], i) => {
    const c = Math.round(calls * share * (0.9 + rnd(i, hours) * 0.2))
    return {
      capability, calls: c, failures: Math.round(c * (capability === 'llm.chat/1' ? 0.021 : capability === 'speech.asr/1' ? 0.014 : 0.004)),
      avg_ms: typical * (0.9 + rnd(i, 5) * 0.2), max_ms: Math.round(typical * (3.2 + rnd(i, 7) * 4)),
      bytes_in: Math.round(c * (capability.startsWith('speech.asr') ? 96000 : capability.startsWith('blob.put') ? 1.4e6 : 420)),
      bytes_out: Math.round(c * (capability.startsWith('speech.tts') ? 72000 : 380)),
      units: Math.round(c * (capability.startsWith('llm') || capability.startsWith('text.summarize') ? 610 : 1)),
    }
  }).sort((a, b) => b.calls - a.calls)
  const shares: Array<[string, CallerUsage['caller_kind'], number]> = [
    ['AA74', 'card', 0.46], ['8FB4', 'card', 0.31], [PEER_A, 'peer', 0.11], ['app', 'local', 0.07], [PEER_B, 'peer', 0.05],
  ]
  const byCaller: CallerUsage[] = shares.map(([caller, kind, share], i) => {
    const c = Math.round(calls * share)
    return { caller, caller_kind: kind, calls: c, failures: Math.round(c * 0.008), last: now() - (i === 0 ? 40 : i * 610 + rnd(i, 2) * 300) }
  })
  return { hours, series: s, byCapability, byCaller, recent: recent(), totals: { calls, failures, avgMs: 684 } }
}

const recentLog: RecentCall[] = (() => {
  const out: RecentCall[] = []
  const pick: Array<[string, string, RecentCall['caller_kind'], string]> = [
    ['intent.classify', 'AA74', 'card', 'local'], ['speech.asr/1', 'AA74', 'card', 'apple'], ['llm.chat/1', 'AA74', 'card', 'minimax'],
    ['speech.tts/1', 'AA74', 'card', 'apple'], ['memory.recall/1', '8FB4', 'card', 'local'], ['intent.classify', '8FB4', 'card', 'local'],
    ['text.summarize/1', 'app', 'local', 'minimax'], ['llm.chat/1', PEER_A, 'peer', 'minimax'], ['blob.put/1', 'AA74', 'card', 'local'],
    ['speech.tts/1', PEER_B, 'peer', 'apple'], ['memory.write/1', '8FB4', 'card', 'local'], ['intent.classify', PEER_A, 'peer', 'local'],
  ]
  let t = T0 - 38
  for (let i = 0; i < 30; i++) {
    const [capability, caller, kind, engine] = pick[(i * 7 + 3) % pick.length]
    const typical = CAP_SHARE.find((c) => c[0] === capability)?.[2] ?? 100
    const failed = i === 6 || i === 19
    out.push({
      at: t, capability, caller, caller_kind: kind, engine, ms: Math.round(typical * (0.6 + rnd(i, 9) * 0.9)), ok: failed ? 0 : 1,
      error: failed ? (capability === 'llm.chat/1' ? 'provider_failed' : 'engine_failed') : null,
    })
    t -= 20 + rnd(i, 4) * 400
  }
  return out
})()
const recent = () => recentLog.slice(0, 30)

// ---- cards and pairing ----
type CardBase = Omit<Card, 'displayName' | 'stateRev' | 'contacts' | 'pending'>
/** a deterministic bafy... base32 AID (59 characters) */
const fakeAid = (i: number): string => {
  const abc = 'abcdefghijklmnopqrstuvwxyz234567'
  let s = 'bafyrei'
  for (let k = 0; k < 52; k++) s += abc[Math.floor(rnd(i * 131 + 7, k + 1) * 32)]
  return s
}
const AID_AA74 = fakeAid(101)
const cards: CardBase[] = [
  { id: '8FB4', kind: 'card', name: '随身卡片', enrolled: T0 - 86400 * 19, lastSeen: T0 - 23, online: true, address: '10.7.7.93', calls24h: 0, hasSecret: true, aid: '' },
  { id: 'AA74', kind: 'card', name: '书房卡片', enrolled: T0 - 86400 * 26, lastSeen: T0 - 8, online: true, address: '10.7.7.81', calls24h: 0, hasSecret: true, aid: AID_AA74 },
  { id: 'C3E1', kind: 'card', name: '', enrolled: T0 - 86400 * 4, lastSeen: T0 - 86400 * 2 - 4100, online: false, address: '10.7.7.104', calls24h: 0, hasSecret: true, aid: '' },
  { id: 'PH3F9A1C', kind: 'phone', name: '林的 iPhone', enrolled: T0 - 86400 * 2, lastSeen: T0 - 300, online: false, address: '10.7.7.140', calls24h: 0, hasSecret: true, aid: fakeAid(207) },
]

// ---- pairing offers for phones (Pairing.swift) ----
const offers: (PairOfferItem & { secret: string })[] = []
/** A placeholder QR code (the app draws the real one with Core Image): finder patterns and a fixed pattern. */
function fakeQR(seed: number): string {
  const n = 33
  const dark = (x: number, y: number): boolean => {
    const finder = (fx: number, fy: number) => {
      const dx = x - fx, dy = y - fy
      if (dx < 0 || dy < 0 || dx > 6 || dy > 6) return null
      return dx === 0 || dx === 6 || dy === 0 || dy === 6 || (dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4)
    }
    for (const [fx, fy] of [[0, 0], [n - 7, 0], [0, n - 7]] as const) {
      const f = finder(fx, fy)
      if (f !== null) return f
    }
    if ((x < 8 && y < 8) || (x > n - 9 && y < 8) || (x < 8 && y > n - 9)) return false
    return rnd(seed * 977 + x, y + 1) < 0.48
  }
  let d = ''
  for (let y = 0; y < n; y++) for (let x = 0; x < n; x++) if (dark(x, y)) d += `M${x + 4} ${y + 4}h1v1h-1z`
  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${n + 8} ${n + 8}" shape-rendering="crispEdges"><rect width="${n + 8}" height="${n + 8}" fill="#fff"/><path fill="#000" d="${d}"/></svg>`
}
function offerItems(): PairOfferItem[] {
  return offers.map(({ secret: _secret, ...o }) => ({ ...o, state: o.state === 'open' && o.expiresAt <= now() ? 'expired' : o.state }))
}
const pairMode = params.get('pair') ?? 'pending'
const pairing: { open: boolean; until: number; sessions: PairingSession[] } = {
  open: pairMode !== '0',
  until: pairMode !== '0' ? T0 + 162 : 0,
  sessions: pairMode === 'pending' ? [{ id: '5e19c2a07b4d81f3', card: '5E19', code: '482913', confirmed: false, done: false, rejected: false, created: T0 - 9 }] : [],
}
const sessionTimers: number[] = []
function pairingState(): Pairing {
  // ?lan=denied shows the state where macOS blocks local network access
  const denied = typeof location !== 'undefined' && new URLSearchParams(location.search).get('lan') === 'denied'
  return {
    open: pairing.open && pairing.until > now(), until: pairing.until, window: 180,
    localNetwork: {
      ok: !denied, state: denied ? 'denied' : 'allowed', checked: now(), error: denied ? 'en0: No route to host' : '', lastQuery: {},
    },
    sessions: pairing.sessions.map((s) => ({ ...s })),
  }
}
function cardList(): Card[] {
  const c24 = usage(24).byCaller
  return cards.map((c) => {
    const st = stateOf(c.id)
    return {
      ...c, calls24h: c24.find((u) => u.caller === c.id)?.calls ?? 0, lastSeen: c.online ? now() - (c.id === 'AA74' ? 6 : 21) : c.lastSeen,
      displayName: st.name, stateRev: st.rev, contacts: st.contacts.length, pending: st.pending,
    }
  })
}

// ---- card state documents (CardState.swift) ----
const HOME_IDS: HomeItem[] = ['messages', 'records', 'contacts', 'todos', 'ask', 'today', 'anet', 'settings']
const SETTINGS_ALLOWED: { [K in keyof CardSettings]: ReadonlyArray<CardSettings[K]> } = {
  readout: ['always', 'screen_off', 'never'], screen_off_s: [0, 15, 30, 60, 120, 300, 600], screen_off_ac_s: [0, 15, 30, 60, 120, 300, 600], auto_lock_s: [0, 60, 300, 900, 3600],
  volume: [1, 2, 3, 4, 5, 6, 7, 8, 9, 10], network: ['ask', 'allow', 'deny'],
}
const PEER_C = fakeAid(3)
const PEER_D = fakeAid(4)
const PEER_E = fakeAid(5)
const PEER_F = fakeAid(6)
const PEER_X = fakeAid(9)
const cardStates = new Map<string, CardState>([
  ['AA74', {
    card: 'AA74', rev: 14, updated: T0 - 86400 - 3000, name: '林舟', home: ['messages', 'ask', 'todos', 'contacts'],
    phrases: ['会后回你', '收到，谢谢', '稍等', '我同意', '在开车，稍后联系'],
    settings: { readout: 'screen_off', screen_off_s: 30, screen_off_ac_s: 0, auto_lock_s: 300, volume: 6, network: 'ask' },
    contacts: [
      { aid: PEER_A, name: '王老师', card: '5E19', added: T0 - 86400 * 21 - 3200 },
      { aid: PEER_B, name: '李经理', card: '6A0D', added: T0 - 86400 * 14 - 700 },
      { aid: PEER_C, name: '陈静', card: '91C2', added: T0 - 86400 * 9 - 5100 },
      { aid: PEER_D, name: '赵一鸣', card: 'B07F', added: T0 - 86400 * 3 - 3600 },
      { aid: PEER_E, name: '周雨晴', card: '3D58', added: T0 - 7200 },
    ],
    counts: { messages: 64, ask: 41, todos: 23, contacts: 12, records: 9, today: 6, settings: 3, anet: 2 },
    synced: T0 - 1260, pending: false,
  }],
  ['8FB4', {
    card: '8FB4', rev: 6, updated: T0 - 640, name: '林舟 · 随身', home: ['messages', 'records', 'contacts', 'todos'],
    phrases: ['会后回你', '收到，谢谢', '稍等', '我同意'],
    settings: { readout: 'always', screen_off_s: 15, screen_off_ac_s: 60, auto_lock_s: 60, volume: 4, network: 'allow' },
    contacts: [
      { aid: PEER_C, name: '陈静', card: '91C2', added: T0 - 86400 * 12 - 400 },
      { aid: PEER_F, name: '何嘉', card: 'E2A7', added: T0 - 86400 * 5 - 2900 },
    ],
    counts: { messages: 18, records: 14, todos: 7, contacts: 2, timer: 3 },
    synced: T0 - 86400 * 2 - 1800, pending: true,
  }],
])
function stateOf(id: string): CardState {
  let st = cardStates.get(id)
  if (!st) {
    st = {
      card: id, rev: 0, updated: 0, name: '', home: ['messages', 'records', 'contacts', 'todos'], phrases: ['会后回你', '收到，谢谢', '稍等', '我同意'],
      settings: { readout: 'screen_off', screen_off_s: 30, screen_off_ac_s: 0, auto_lock_s: 300, volume: 6, network: 'ask' }, contacts: [], counts: {}, synced: 0, pending: false,
    }
    cardStates.set(id, st)
  }
  return st
}
const copyState = (st: CardState): CardState => ({ ...st, home: [...st.home], phrases: [...st.phrases], settings: { ...st.settings }, contacts: st.contacts.map((c) => ({ ...c })), counts: { ...st.counts } })
const chars = (s: string) => [...s].length
/** a Mac-side edit: the revision moves on and the card fetches it at its next sync (an online card within 20 s) */
function touch(st: CardState) {
  st.rev += 1
  st.updated = now()
  st.pending = true
  if (cards.find((c) => c.id === st.card)?.online) {
    sessionTimers.push(window.setTimeout(() => {
      st.pending = false
      st.synced = now()
      window.__anetChanged?.()
    }, 20000))
  }
}
function patchState(st: CardState, a: Obj): Reply | null {
  if (a.name !== undefined) {
    const name = String(a.name).trim()
    if (!name || chars(name) > 16) return fail(400, 'bad_name', `${chars(name)} 个字符`)
  }
  if (a.home !== undefined) {
    const home = a.home as string[]
    if (!Array.isArray(home) || home.length !== 4 || new Set(home).size !== 4 || !home.every((h) => HOME_IDS.includes(h as HomeItem))) return fail(400, 'bad_home')
  }
  if (a.phrases !== undefined) {
    const ph = a.phrases as string[]
    if (!Array.isArray(ph) || ph.length < 1 || ph.length > 8 || !ph.every((x) => typeof x === 'string' && x.trim() && chars(x.trim()) <= 12)) return fail(400, 'bad_phrases')
  }
  const set = (a.settings ?? {}) as Obj
  for (const [k, v] of Object.entries(set)) {
    const allowed = SETTINGS_ALLOWED[k as keyof CardSettings] as ReadonlyArray<unknown> | undefined
    if (!allowed || !allowed.includes(v)) return fail(400, 'bad_settings', k)
  }
  if (a.name !== undefined) st.name = String(a.name).trim()
  if (a.home !== undefined) st.home = [...(a.home as HomeItem[])]
  if (a.phrases !== undefined) st.phrases = (a.phrases as string[]).map((x) => x.trim())
  st.settings = { ...st.settings, ...(set as Partial<CardSettings>) }
  touch(st)
  return null
}

function contactsInfo(): ContactsInfo {
  return { cards: cards.filter((c) => c.kind !== 'phone').map((c) => ({ id: c.id, name: c.name, displayName: stateOf(c.id).name, aid: c.aid, contacts: stateOf(c.id).contacts.map((x) => ({ ...x })) })) }
}

// ---- message archive (copies the cards send to this Mac) ----
let seq = 0
function msg(card: string, peer: string, dir: Message['dir'], kind: Message['kind'], ago: number, extra: Partial<Message> = {}): Message {
  seq++
  const name = stateOf(card).contacts.find((c: Contact) => c.aid === peer)?.name ?? ''
  return {
    card, id: `${card}+${String(seq).padStart(4, '0')}`, dir, peer, peerName: name, kind, text: '', textSource: kind === 'voice' ? '' : 'card', at: T0 - ago,
    state: 'read', replyTo: '', audio: false, audioMs: 0, ...extra,
  }
}
const archive: Message[] = (() => {
  const out: Message[] = []
  // AA74 and 王老师: a question, a voice reply, a task and its answer
  const d1 = 86400 + 5400
  out.push(msg('AA74', PEER_A, 'in', 'text', d1, { text: '下周二上午方便电话沟通课题进度吗？' }))
  out.push(msg('AA74', PEER_A, 'out', 'quick', d1 - 90, { text: '稍等' }))
  out.push(msg('AA74', PEER_A, 'out', 'voice', d1 - 420, { text: '可以，十点之后都可以，我先把提纲发给您。', textSource: 'asr', audio: true, audioMs: 3800 }))
  const task1 = msg('AA74', PEER_A, 'in', 'task', d1 - 1300, {
    text: '确认课题提纲', task: { title: '确认课题提纲', detail: '请在周五前确认提纲第三部分是否需要补充实验数据。', options: ['需要补充', '不需要', '面谈再定'], due: T0 + 86400 * 2 + 3600 * 5 },
  })
  out.push(task1)
  out.push(msg('AA74', PEER_A, 'out', 'answer', d1 - 2900, { text: '面谈再定', replyTo: task1.id, answer: { answer: '面谈再定', choice: 2 } }))
  out.push(msg('AA74', PEER_A, 'in', 'voice', 5200, { text: '好的，那就周二上午十点电话。', textSource: 'card', audio: true, audioMs: 2400 }))
  out.push(msg('AA74', PEER_A, 'out', 'quick', 1460, { text: '收到，谢谢', state: 'delivered' }))
  // AA74 and 李经理: an open task, voice both ways, one voice not transcribed
  out.push(msg('AA74', PEER_B, 'out', 'task', 9800, {
    text: '周五前提交评审纪要', state: 'read',
    task: { title: '周五前提交评审纪要', detail: '配对流程评审的纪要，附超时提示文案的修改意见。', options: ['可以', '需要延期'], due: T0 + 86400 + 3600 * 9 },
  }))
  out.push(msg('AA74', PEER_B, 'in', 'voice', 9100, { audio: true, audioMs: 5200, state: 'read' }))
  out.push(msg('AA74', PEER_B, 'in', 'text', 8900, { text: '纪要模板在共享盘的评审目录中。' }))
  out.push(msg('AA74', PEER_B, 'out', 'voice', 600, { text: '好的，今天下班前我先看一下模板。', textSource: 'asr', audio: true, audioMs: 4100, state: 'sent' }))
  // 8FB4 and 陈静: quick phrases, an overdue task, an outgoing task without options
  out.push(msg('8FB4', PEER_C, 'in', 'quick', 86400 * 2 + 2400, { text: '会后回你' }))
  out.push(msg('8FB4', PEER_C, 'out', 'text', 86400 * 2 + 1500, { text: '下午的样机测试改到三点半。' }))
  out.push(msg('8FB4', PEER_C, 'in', 'task', 86400 + 300, {
    text: '确认样机测试时间', state: 'received', task: { title: '确认样机测试时间', detail: '实验室下午只空出一个时段，请确认是否可以。', options: ['三点半可以', '改到明天'], due: T0 - 3600 * 3 },
  }))
  out.push(msg('8FB4', PEER_C, 'out', 'task', 3000, {
    text: '整理测试记录', state: 'failed', task: { title: '整理测试记录', detail: '把今天样机测试中的异常整理成表格，注明复现步骤。', options: [], due: null },
  }))
  // AA74 and someone not in the contacts
  out.push(msg('AA74', PEER_X, 'in', 'text', 86400 * 3 + 600, { text: '您好，我是展会上交换过名片的刘工，想约下周的技术交流。' }))
  out.push(msg('AA74', PEER_X, 'in', 'voice', 86400 * 3 + 480, { audio: true, audioMs: 1800, text: '', state: 'received' }))
  return out
})()

function conversations(): Conversation[] {
  const by = new Map<string, Message[]>()
  for (const m of archive) {
    const k = `${m.card}|${m.peer}`
    by.set(k, [...(by.get(k) ?? []), m])
  }
  return [...by.values()]
    .map((list) => {
      const last = list.reduce((a, b) => (b.at > a.at ? b : a))
      const card = cards.find((c) => c.id === last.card)
      return { card: last.card, cardName: card?.name ?? '', peer: last.peer, peerName: last.peerName, count: list.length, voice: list.filter((m) => m.kind === 'voice').length, last: { ...last } }
    })
    .sort((a, b) => b.last.at - a.last.at)
}

function thread(card: string, peer: string): Thread {
  const messages = archive.filter((m) => m.card === card && m.peer === peer).sort((a, b) => a.at - b.at).map((m) => ({ ...m }))
  return { card, peer, peerName: messages[0]?.peerName ?? '', messages }
}

function tasks(): TaskItem[] {
  return archive
    .filter((m) => m.kind === 'task' && m.task)
    .map((m) => {
      const a = archive.find((x) => x.kind === 'answer' && x.replyTo === m.id)
      return {
        card: m.card, cardName: cards.find((c) => c.id === m.card)?.name ?? '', id: m.id, dir: m.dir, peer: m.peer, peerName: m.peerName,
        title: m.task!.title, detail: m.task!.detail, options: [...m.task!.options], due: m.task!.due, at: m.at, state: m.state,
        answer: a ? { text: a.answer?.answer ?? a.text, choice: a.answer?.choice ?? null, at: a.at, dir: a.dir } : null,
      }
    })
    .sort((a, b) => b.at - a.at)
}

/** a soft, speech-like 16 kHz PCM16 WAV of `ms` milliseconds (base64) */
const wavCache = new Map<string, string>()
function wav(ms: number, seed: number): string {
  const rate = 16000
  const n = Math.round((rate * ms) / 1000)
  const buf = new Uint8Array(44 + n * 2)
  const v = new DataView(buf.buffer)
  const str = (o: number, t: string) => [...t].forEach((c, i) => v.setUint8(o + i, c.charCodeAt(0)))
  str(0, 'RIFF'); v.setUint32(4, 36 + n * 2, true); str(8, 'WAVE'); str(12, 'fmt ')
  v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true); v.setUint32(24, rate, true)
  v.setUint32(28, rate * 2, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true); str(36, 'data'); v.setUint32(40, n * 2, true)
  const secs = ms / 1000
  for (let i = 0; i < n; i++) {
    const t = i / rate
    const edge = Math.min(1, t * 12) * Math.min(1, (secs - t) * 12)
    const syll = 0.35 + 0.65 * Math.max(0, Math.sin(Math.PI * 3.2 * t + seed))
    const f = 170 + 35 * Math.sin(t * 2.3 + seed)
    const x = edge * syll * 2600 * (Math.sin(2 * Math.PI * f * t) + 0.3 * Math.sin(4 * Math.PI * f * t))
    v.setInt16(44 + i * 2, Math.round(x), true)
  }
  let s = ''
  for (let i = 0; i < buf.length; i += 0x8000) s += String.fromCharCode(...buf.subarray(i, i + 0x8000))
  return btoa(s)
}
function audioOf(card: string, id: string): MessageAudio | null {
  const m = archive.find((x) => x.card === card && x.id === id)
  if (!m || !m.audio) return null
  let data = wavCache.get(id)
  if (!data) {
    data = wav(m.audioMs, archive.indexOf(m))
    wavCache.set(id, data)
  }
  return { mime: 'audio/wav', data_b64: data, ms: m.audioMs }
}

// ---- local model (LocalLLM.swift) ----
const CATALOG: LLMModel[] = [
  { id: 'qwen3-4b', repo: 'mlx-community/Qwen3-4B-Instruct-2507-4bit', title: 'Qwen3 4B Instruct', size: '2.3 GB', memoryGB: 3.2 },
  { id: 'qwen3-1.7b', repo: 'mlx-community/Qwen3-1.7B-4bit', title: 'Qwen3 1.7B', size: '1.0 GB', memoryGB: 1.6 },
  { id: 'qwen3-8b', repo: 'mlx-community/Qwen3-8B-4bit', title: 'Qwen3 8B', size: '4.6 GB', memoryGB: 5.8 },
]
const mlxMode = (params.get('mlx') ?? 'running') as LLMState
const mlx = {
  state: mlxMode,
  selected: 'qwen3-4b',
  installed: mlxMode === 'absent' || mlxMode === 'installing' ? [] as string[] : ['qwen3-4b', 'qwen3-1.7b'],
  runtime: mlxMode !== 'absent' && mlxMode !== 'installing',
  phaseAt: T0 - (mlxMode === 'installing' ? 26 : 0),
  startedAt: mlxMode === 'running' ? T0 - 3 * 3600 - 1260 : 0,
  stopDetail: '已停止',
  installTarget: 'qwen3-4b',
}
const INSTALL_S = 48
const START_S = 5
function llm(): LLM {
  const m = CATALOG.find((c) => c.id === mlx.selected) ?? CATALOG[0]
  const t = now() - mlx.phaseAt
  if (mlx.state === 'installing' && params.get('mlx') !== 'installing' && t > INSTALL_S) {
    mlx.state = 'installed'
    mlx.runtime = true
    mlx.installed = [...new Set([...mlx.installed, mlx.installTarget])]
  }
  if (mlx.state === 'starting' && params.get('mlx') !== 'starting' && t > START_S) {
    mlx.state = 'running'
    mlx.startedAt = now()
  }
  let detail = ''
  let progress = mlx.state === 'installed' || mlx.state === 'running' ? 1 : 0
  if (mlx.state === 'installing') {
    const f = Math.min(t / INSTALL_S, 0.99)
    progress = Math.min(0.98, 0.05 + f * 0.93)
    if (progress < 0.15) detail = '创建运行环境'
    else if (progress < 0.3) detail = '安装 MLX 运行时'
    else detail = `下载模型 ${m.title}：${(((progress - 0.3) / 0.68) * m.memoryGB * 0.72).toFixed(1)} GB`
  } else if (mlx.state === 'starting') detail = `启动 ${m.title}`
  else if (mlx.state === 'running') detail = `${m.title} · 127.0.0.1:47320`
  else if (mlx.state === 'installed') detail = mlx.stopDetail
  else if (mlx.state === 'failed') detail = `启动超时；见 ${HOME}/Library/Logs/ANetLocal-mlx.log`
  return {
    state: mlx.state, detail, progress, port: 47320, model: m, installedModels: mlx.installed, catalog: CATALOG,
    runtimeInstalled: mlx.runtime, startedAt: mlx.state === 'running' ? mlx.startedAt : 0, mirror: settings['llm.mirror'],
    pid: mlx.state === 'running' || mlx.state === 'starting' ? 48213 : 0,
  }
}

// ---- providers, engines, node, storage, settings ----
const VOICES: AppleVoice[] = [
  { id: 'com.apple.voice.premium.zh-CN.Lili', name: 'Lili', language: 'zh-CN', quality: 3 },
  { id: 'com.apple.voice.enhanced.zh-CN.Tingting', name: 'Tingting', language: 'zh-CN', quality: 2 },
  { id: 'com.apple.voice.compact.zh-CN.Yu-shu', name: 'Yu-shu', language: 'zh-CN', quality: 1 },
  { id: 'com.apple.voice.compact.zh-TW.Meijia', name: 'Meijia', language: 'zh-TW', quality: 1 },
  { id: 'com.apple.voice.compact.zh-HK.Sinji', name: 'Sinji', language: 'zh-HK', quality: 1 },
  { id: 'com.apple.voice.enhanced.en-US.Samantha', name: 'Samantha', language: 'en-US', quality: 2 },
]
const providers: Providers = {
  minimax: { configured: true, chatModel: 'MiniMax-M3.1-Flash', voice: 'female-tianmei' },
  openai: { configured: false, hasKey: false, baseURL: '', model: '' },
  apple: { voice: 'com.apple.voice.premium.zh-CN.Lili', voices: VOICES },
}
const engines = {
  intent: { installed: true, loaded: true, labels: ['note', 'remind', 'recall', 'chat', 'task', 'reply', 'app'], info: { accuracy: 0.931, samples: 2840, dimension: 512, trained: '2026-12-04' } as Record<string, unknown> },
  embedding: { loaded: true, dimension: 512 },
  asr: { installed: true, locale: 'zh-CN' },
}
const settings: Settings = {
  'llm.autostart': true, 'llm.mirror': 'https://hf-mirror.com', 'llm.pypi': 'https://mirrors.aliyun.com/pypi/simple/',
  'ui.reduceMotion': false, 'inbox.wakeCards': true, launchAtLogin: true, dataDir: SUPPORT, log: `${HOME}/Library/Logs/ANetLocal.log`, version: '0.3.0',
}
const node = {
  running: true, aid: AID_SELF, name: 'ANet Local · MacBook Pro', hub: 'https://hub.agentnetwork.org.cn', hubState: 'registered', version: '0.3.9', message: '',
}
let syncAt = T0 - 96

const memory: MemoryItem[] = [
  { id: 131, at: T0 - 1460, text: '提醒：周五前把 MiniMax 本月账单转给财务，抄送行政。', kind: 'remind', source: 'AA74' },
  { id: 130, at: T0 - 5200, text: '周四下午三点与产品组评审 ANet Card 配对流程，重点讨论配对码核对与超时。', kind: 'note', source: 'AA74' },
  { id: 129, at: T0 - 9800, text: '网关端口固定为 47300，卡片通过 UDP 47211 广播发现这台 Mac。', kind: 'note', source: 'app' },
  { id: 128, at: T0 - 86400 - 3100, text: '出差住宿：杭州西湖区，12 月 12 日入住，14 日退房。', kind: 'event', source: '8FB4' },
  { id: 127, at: T0 - 86400 - 9400, text: '家中访客网络名称为 Lab-Guest，密码在密码管理器的家庭分组中。', kind: 'note', source: 'AA74' },
  { id: 126, at: T0 - 86400 * 2 - 600, text: '钢琴课改到每周六上午十点，地点不变。', kind: 'event', source: '8FB4' },
  { id: 125, at: T0 - 86400 * 3 - 4400, text: '读完《系统之美》第三章：反馈回路中的延迟会放大振荡。', kind: 'note', source: 'AA74' },
  { id: 124, at: T0 - 86400 * 4 - 200, text: '与王老师约定下周二上午电话沟通课题进度。', kind: 'remind', source: 'AA74' },
]
let memoryChars = 18342
let memoryCount = 128
const recordings: Recording[] = [
  { cid: 'sha256-3fa94c0b7d2e1f5a8c6b9d0e4f2a7c1b5d8e3f6a9c2b4d7e0f1a3c5b8d9e2f4a6c', at: T0 - 1460, name: '录音 12-06 09.14.wav', mime: 'audio/wav', size: 1_843_200, source: 'AA74', kind: 'recording' },
  { cid: 'sha256-8b1e5d2c9f4a7e0b3d6c1f8a5e2b9d4c7f0a3e6b1d8c5f2a9e4b7d0c3f6a1e8b5d', at: T0 - 5200, name: '录音 12-06 08.03.wav', mime: 'audio/wav', size: 6_912_000, source: 'AA74', kind: 'recording' },
  { cid: 'sha256-c4e7a1d0b3f6e9c2a5d8b1e4f7a0c3d6b9e2f5a8c1d4b7e0f3a6c9d2b5e8f1a4c7', at: T0 - 86400 - 3100, name: '白板照片.jpg', mime: 'image/jpeg', size: 2_461_880, source: '8FB4', kind: 'attachment' },
  { cid: 'sha256-1d4a7c0e3b6f9d2a5c8e1b4f7d0a3c6e9b2d5f8a1c4e7b0d3f6a9c2e5b8d1f4a7c', at: T0 - 86400 - 9400, name: '录音 12-05 19.40.wav', mime: 'audio/wav', size: 3_456_000, source: '8FB4', kind: 'recording' },
  { cid: 'sha256-e9b2d5f8a1c4e7b0d3f6a9c2e5b8d1f4a7c0e3b6f9d2a5c8e1b4f7d0a3c6e9b2d5', at: T0 - 86400 * 2 - 600, name: '录音 12-04 21.02.wav', mime: 'audio/wav', size: 921_600, source: 'AA74', kind: 'recording' },
]
let blobBytes = 312_448_000
let blobCount = 46

function storage(): StorageInfo {
  return {
    memory: { count: memoryCount, chars: memoryChars }, blobs: { count: blobCount, bytes: blobBytes }, database: 4_405_248,
    models: mlx.installed.length ? 2_652_000_000 + (mlx.installed.includes('qwen3-1.7b') ? 1_050_000_000 : 0) : 0,
    path: SUPPORT, items: memory.slice(0, 50), recordings: recordings.slice(0, 50),
  }
}

function engineReady(engine: string, service: string): [boolean, string] {
  switch (engine) {
    case 'minimax': return providers.minimax.configured ? [true, ''] : [false, '未配置 MiniMax 密钥']
    case 'openai': return providers.openai.configured ? [true, ''] : [false, '未配置接口地址与模型']
    case 'mlx': {
      const s = llm()
      if (s.state === 'running') return [true, '']
      if (s.state === 'installed') return [true, '调用时自动启动']
      if (s.state === 'starting' || s.state === 'installing') return [false, s.detail]
      return [false, '本机大模型未安装']
    }
    case 'network': return [node.running, '']
    case 'local': return service === 'intent' && !engines.intent.installed ? [false, '本机意图模型未安装'] : [true, '']
    default: return [true, '']
  }
}

function services(): Service[] {
  const by = usage(24).byCapability
  return SPECS.map((spec) => {
    const s = serviceSettings[spec.key]
    const [ready, note] = engineReady(s.engine, spec.key)
    return {
      ...spec,
      engines: spec.engines.map((e) => {
        const [ok, why] = engineReady(e, spec.key)
        return { id: e, title: ENGINE_TITLES[e] ?? e, ready: ok, note: why }
      }),
      enabled: s.enabled, scope: s.scope, engine: s.engine, peers: s.grants.map((g) => g.aid), ready, note,
      calls24h: spec.capabilities.reduce((a, c) => a + (by.find((b) => b.capability === c)?.calls ?? 0), 0),
      limits: limitsOf(s), limitDefaults: LIMIT_DEFAULTS, grants: s.grants.map((g) => ({ ...g, state: grantState(g) })),
    }
  })
}

function status(): Status {
  const u = usage(24)
  return {
    version: settings.version, uptime: Math.round(now() - T0 + 3 * 86400 + 4 * 3600 + 720),
    node: { ...node },
    gateway: { port: 47300, listening: true, error: '', addresses: ['10.7.7.62', '192.168.31.24'], url: 'http://10.7.7.62:47300' },
    capabilitySocket: { ok: true, error: '' },
    sync: { at: syncAt, error: '' },
    cards: cardList(), usage: { totals: u.totals, series: u.series }, services: services(), llm: llm(), pairing: pairingState(),
  }
}

function cardsInfo(): CardsInfo {
  const list = cardList()
  return {
    cards: list, devices: list, pairing: pairingState(), offers: offerItems(), url: 'http://10.7.7.62:47300',
    addresses: ['10.7.7.62', '192.168.31.24'], port: 47300,
  }
}

function nodeInfo(): NodeInfo {
  const peers = [...new Set(SPECS.filter((s) => serviceSettings[s.key].enabled && serviceSettings[s.key].scope === 'people').flatMap((s) => activePeers(serviceSettings[s.key])))]
  return {
    status: { ...node }, binary: '/Applications/ANet Local.app/Contents/Resources/bin/anet', dataDir: `${HOME}/.anet`,
    policy: 'allowlist', allow: peers, trust: [],
    publicCapabilities: SPECS.filter((s) => serviceSettings[s.key].enabled && serviceSettings[s.key].scope === 'public')
      .flatMap((s) => s.capabilities.map((c) => ({ id: c, allow_only: null }))),
    managedPeers: peers, socket: `${HOME}/.anet-local/run/cap.sock`, sync: { at: syncAt, error: '' },
  }
}

function enginesInfo(): Engines {
  return {
    mlx: llm(), intent: { ...engines.intent }, embedding: { ...engines.embedding }, asr: { ...engines.asr }, tts: { voices: VOICES.length },
    servers: [{ name: 'Ollama', baseURL: 'http://127.0.0.1:11434/v1', models: ['qwen3:8b', 'qwen2.5-coder:7b', 'llama3.2:3b'] }],
  }
}

// ---- capability trial ----
function tone(seconds: number): string {
  const n = Math.round(16000 * seconds)
  const buf = new Uint8Array(n * 2)
  for (let i = 0; i < n; i++) {
    const t = i / 16000
    const env = Math.min(1, t * 20) * Math.min(1, (seconds - t) * 8)
    const f = 220 + 110 * Math.sin(t * 3.2)
    const v = Math.round(env * 5200 * (Math.sin(2 * Math.PI * f * t) + 0.35 * Math.sin(2 * Math.PI * 2 * f * t)))
    buf[i * 2] = v & 0xff
    buf[i * 2 + 1] = (v >> 8) & 0xff
  }
  let s = ''
  for (let i = 0; i < buf.length; i += 0x8000) s += String.fromCharCode(...buf.subarray(i, i + 0x8000))
  return btoa(s)
}

function trial(capability: string, args: Obj): Obj {
  const text = String(args.text ?? args.query ?? '')
  switch (capability) {
    case 'intent.classify': {
      const remind = /提醒|记得|别忘/.test(text)
      const recall = /什么|哪|吗|？|\?/.test(text)
      const mode = remind ? 'remind' : recall ? 'recall' : /记录|记下/.test(text) ? 'note' : 'chat'
      const base: Record<string, number> = { note: 0.04, remind: 0.03, recall: 0.05, chat: 0.06, task: 0.02, reply: 0.015, app: 0.01 }
      base[mode] = 0
      const rest = Object.values(base).reduce((a, b) => a + b, 0)
      base[mode] = Math.round((1 - rest) * 10000) / 10000
      const meanings: Record<string, string> = { note: 'keep it as a note', remind: 'set a reminder', recall: "answer from the owner's memory", chat: 'talk / answer a question' }
      return { mode, p: base[mode], probs: base, meaning: meanings[mode], model: 'anet-local-intent (on-device)', ms: 3.4 }
    }
    case 'llm.chat/1':
      return { text: 'ANet Local 在这台 Mac 上运行个人能力节点：大模型、语音识别与合成、意图识别和本机记忆都可以由已配对的 ANet Card 调用，也可以按服务共享给指定的 ANet 用户。', model: 'MiniMax-M3.1-Flash', usage: { input_tokens: 38, output_tokens: 74 } }
    case 'text.summarize/1':
      return { title: '配对流程评审', summary: '会议确认卡片与 Mac 双方显示同一个六位配对码，由用户在两端确认；配对窗口默认三分钟，超时自动关闭。', todos: ['补充配对超时的提示文案', '在卡片端增加配对码二次核对', '周五前提交评审纪要'], model: 'MiniMax-M3.1-Flash' }
    case 'speech.tts/1':
      return { format: 'pcm16k', audio_ms: 1400, audio_b64: tone(1.4), engine: 'apple' }
    case 'speech.asr/1':
      return { text: '明天上午九点提醒我给王老师回电话。', audio_ms: 3200, engine: 'apple' }
    case 'text.embed/1':
      return { vectors: [Array.from({ length: 512 }, (_, i) => Math.round((rnd(i + 1, text.length + 3) - 0.5) * 0.18 * 10000) / 10000)], dimension: 512, model: 'apple-nl-sentence-zh' }
    case 'memory.recall/1':
      return { items: recall(text).slice(0, 5) }
    case 'vision.understand/1':
      return { text: '图片中是一块白板，写有三项待办：完成配对流程评审、更新网关文档、准备周五的演示。右下角注明截止日期为 12 月 12 日。', model: 'MiniMax-VL-01' }
    default:
      throw { status: 404, error: 'no_such_capability', detail: capability }
  }
}

function recall(q: string) {
  const chars = [...new Set([...q.replace(/\s/g, '')])]
  return memory
    .map((m) => ({ id: m.id, text: m.text, kind: m.kind, at: m.at, score: Math.round((chars.filter((c) => m.text.includes(c)).length / Math.max(chars.length, 1)) * 0.62 * 1000 + rnd(m.id, 1) * 120) / 1000 }))
    .sort((a, b) => b.score - a.score)
    .slice(0, 10)
}

// ---- router ----
const ok = (v: unknown, status = 200): Reply => ({ status, body: JSON.stringify(v) })
const fail = (status: number, error: string, detail = ''): Reply => ({ status, body: JSON.stringify({ error, detail }) })
const wait = (ms: number) => new Promise((r) => setTimeout(r, ms))

export async function mockRequest(method: string, fullPath: string, bodyText: string): Promise<Reply> {
  const [path, query = ''] = fullPath.split('?')
  const q = new URLSearchParams(query)
  const args = (bodyText ? JSON.parse(bodyText) : {}) as Obj
  const p = path.split('/').filter(Boolean).slice(1) // drop "api"
  const post = method === 'POST'
  await wait(post ? 160 : 40)
  try {
    return await route(p, post, q, args)
  } catch (e) {
    const x = e as { status?: number; error?: string; detail?: string }
    return fail(x.status ?? 500, x.error ?? 'internal', x.detail ?? '')
  }
}

// ---- the Mac's ANet Inbox (menu bar panel) ----
const LINUX = 'bafyreidemolinuxinboxaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'
let inboxSeq = 1
const inboxAsks: InboxItem[] = [
  {
    id: 'a-demo1', inbox: LINUX, inbox_name: 'Linux 开发机', state: 'waiting', received: Math.floor(Date.now() / 1000) - 20,
    message: { id: 'a-demo1', kind: 'ask', at: Math.floor(Date.now() / 1000) - 20, agent: 'Claude Code', text: '运行 rm -rf build/ 并重新构建',
      ask: { type: 'approval', risk: 2, expires: Math.floor(Date.now() / 1000) + 280, options: ['允许一次', '拒绝'], deny: 1, detail: 'rm -rf build/ && make' } },
  },
  {
    id: 'a-demo2', inbox: LINUX, inbox_name: 'Linux 开发机', state: 'waiting', received: Math.floor(Date.now() / 1000) - 5,
    message: { id: 'a-demo2', kind: 'ask', at: Math.floor(Date.now() / 1000) - 5, agent: 'Claude Code', text: '编辑 notes.txt',
      ask: { type: 'approval', risk: 1, expires: Math.floor(Date.now() / 1000) + 295, options: ['允许一次', '拒绝'], deny: 1, detail: 'notes.txt: +1 行' } },
  },
]
function inboxPanel(): InboxPanel {
  const t = Math.floor(Date.now() / 1000)
  return {
    installed: true, seq: inboxSeq, name: 'MacBook Pro', asks: inboxAsks,
    recent: [
      { id: 'r-demo1', inbox: LINUX, inbox_name: 'Linux 开发机', received: t - 300,
        message: { id: 'r-demo1', kind: 'result', at: t - 300, text: '已在 notes.txt 中加入一行并完成检查。', result: { state: 'done' } } },
    ],
    inboxes: [{ aid: LINUX, name: 'Linux 开发机', added: t - 86400 }],
  }
}

function route(p: string[], post: boolean, q: URLSearchParams, a: Obj): Reply | Promise<Reply> {
  const [head, second, third] = p
  if (!post) {
    switch (head) {
      case 'status': return ok(status())
      case 'core': return ok({ api: '1.0', app: { name: 'ANet Local', version: settings.version, build: '', displayName: 'ANet One Core' }, mode: 'menubar', platform: 'macos', os: 'mock', features: ['ui'] })
      case 'services': {
        if (!second) return ok({ services: services() })
        const svc = services().find((x) => x.key === second)
        if (!svc) return fail(404, 'no_such_service')
        return ok({ service: svc })
      }
      case 'usage': return ok(usage(Math.min(Math.max(Number(q.get('hours') ?? 24), 1), 2160)))
      case 'providers': return ok(providers)
      case 'engines': return ok(enginesInfo())
      case 'devices':
      case 'cards': {
        if (second && third === 'state') {
          if (!cards.some((c) => c.id === second.toUpperCase())) return fail(404, 'not_found')
          return ok(copyState(stateOf(second.toUpperCase())))
        }
        return ok(cardsInfo())
      }
      case 'contacts': return ok(contactsInfo())
      case 'inbox': return second === 'panel' ? ok(inboxPanel()) : fail(404, 'not_found')
      case 'messages': {
        if (!second) return ok({ conversations: conversations() })
        if (second === 'thread') return ok(thread(q.get('card') ?? '', q.get('peer') ?? ''))
        if (second === 'audio') {
          const a = audioOf(q.get('card') ?? '', q.get('id') ?? '')
          return a ? ok(a) : fail(404, 'not_found', '语音未保存')
        }
        return fail(404, 'not_found')
      }
      case 'tasks': return ok({ tasks: tasks() })
      case 'storage': return ok(storage())
      case 'node': return ok(nodeInfo())
      case 'settings': return ok(settings)
    }
    return fail(404, 'not_found')
  }
  switch (head) {
    case 'services': {
      const spec = SPECS.find((s) => s.key === second)
      if (!spec) return fail(404, 'no_such_service')
      const s = serviceSettings[spec.key]
      if (third === 'grants' && p.length === 3) {
        const aid = typeof a.aid === 'string' ? a.aid.trim() : ''
        if (!(aid.startsWith('bafy') && aid.length > 40)) return fail(400, 'bad_aid')
        const i = s.grants.findIndex((g) => g.aid === aid)
        const g: StoredGrant = i >= 0 ? { ...s.grants[i] } : grant(aid, '', Math.floor(now()))
        if (typeof a.label === 'string') g.label = a.label.trim().slice(0, 60)
        if (a.expiresAt === null || typeof a.expiresAt === 'number') g.expiresAt = a.expiresAt as number | null
        if (typeof a.enabled === 'boolean') g.enabled = a.enabled
        if (a.limits === null || typeof a.limits === 'object') g.limits = a.limits as Partial<LimitSet> | null
        if (i >= 0) s.grants[i] = g
        else s.grants.push(g)
        return ok({ grant: { ...g, state: grantState(g) }, service: services().find((x) => x.key === spec.key) })
      }
      if (p[2] === 'grants' && p[4] === 'revoke') {
        if (!s.grants.some((g) => g.aid === p[3])) return fail(404, 'no_such_grant')
        s.grants = s.grants.filter((g) => g.aid !== p[3])
        return ok({ service: services().find((x) => x.key === spec.key) })
      }
      if (typeof a.enabled === 'boolean') s.enabled = a.enabled
      if (typeof a.scope === 'string') {
        if (a.scope === 'public' && !spec.publicAllowed) return fail(400, 'personal_data_not_public', `${spec.title}涉及个人数据，不能公开`)
        s.scope = a.scope as Scope
      }
      if (typeof a.engine === 'string') {
        if (!spec.engines.includes(a.engine)) return fail(400, 'bad_engine')
        s.engine = a.engine
      }
      if (Array.isArray(a.peers)) {
        const wanted = [...new Set((a.peers as string[]).map((x) => x.trim()).filter((x) => x.startsWith('bafy') && x.length > 40))].sort()
        s.grants = [...s.grants.filter((g) => wanted.includes(g.aid)), ...wanted.filter((x) => !s.grants.some((g) => g.aid === x)).map((x) => grant(x, '', Math.floor(now())))]
      }
      if (a.limits === null) s.limits = {}
      else if (a.limits && typeof a.limits === 'object') {
        for (const [k, v] of Object.entries(a.limits as Record<string, Partial<LimitSet> | null>)) {
          if (k !== 'card' && k !== 'peer') return fail(400, 'bad_limits', `unknown caller class ${k}`)
          if (v === null) delete s.limits[k]
          else s.limits[k] = { ...s.limits[k], ...v }
        }
      }
      return ok({ services: services(), service: services().find((x) => x.key === spec.key) })
    }
    case 'providers': {
      const id = second as keyof Providers
      if (!(id in providers)) return fail(404, 'no_such_provider')
      if (third === 'test') {
        if (id === 'openai' && !providers.openai.configured) return fail(400, 'provider_not_configured')
        if (id === 'minimax' && !providers.minimax.configured) return fail(400, 'provider_not_configured')
        return wait(900).then(() => ok({ ok: true, reply: id === 'apple' ? '合成 1420 ms 音频' : '一加一等于二。', ms: id === 'apple' ? 310 : 842 }))
      }
      if (typeof a.baseURL === 'string' && a.baseURL && !/^https?:\/\//.test(a.baseURL)) return fail(400, 'bad_url')
      if (id === 'minimax') {
        if (typeof a.key === 'string') providers.minimax.configured = a.key !== ''
        if (typeof a.chatModel === 'string') providers.minimax.chatModel = a.chatModel
        if (typeof a.voice === 'string') providers.minimax.voice = a.voice
      } else if (id === 'openai') {
        if (typeof a.key === 'string') providers.openai.hasKey = a.key !== ''
        if (typeof a.baseURL === 'string') providers.openai.baseURL = a.baseURL
        if (typeof a.model === 'string') providers.openai.model = a.model
        providers.openai.configured = !!providers.openai.baseURL && !!providers.openai.model
      } else if (typeof a.voice === 'string') providers.apple.voice = a.voice
      return ok(providers)
    }
    case 'engines': {
      if (second === 'mlx') {
        if (third === 'install') {
          mlx.installTarget = typeof a.model === 'string' ? a.model : mlx.selected
          mlx.selected = mlx.installTarget
          mlx.state = 'installing'
          mlx.phaseAt = now()
        } else if (third === 'select') {
          if (!CATALOG.some((c) => c.id === a.model)) return fail(400, 'bad_model')
          if (mlx.state === 'running') { mlx.state = 'installed'; mlx.stopDetail = '已停止' }
          mlx.selected = String(a.model)
          if (mlx.state !== 'installing') mlx.state = mlx.installed.includes(mlx.selected) && mlx.runtime ? 'installed' : 'absent'
        } else if (third === 'start') {
          if (!mlx.installed.includes(mlx.selected) || !mlx.runtime) return fail(409, 'not_installed', '本机大模型尚未安装')
          mlx.state = 'starting'
          mlx.phaseAt = now()
        } else if (third === 'stop') {
          mlx.state = 'installed'
          mlx.stopDetail = '已停止'
        }
      } else if (second === 'intent' || second === 'embedding') {
        const loaded = third === 'start'
        if (second === 'intent') engines.intent.loaded = loaded
        else engines.embedding = { loaded, dimension: loaded ? 512 : 0 }
      } else if (second === 'asr' && third === 'install') {
        engines.asr.installed = true
      } else return fail(404, 'no_such_action')
      return ok(enginesInfo())
    }
    case 'devices': {
      if (second === 'pair-offer' && !third) {
        if (a.kind !== 'phone') return fail(400, 'bad_kind', 'pairing offers are for phones')
        const name = String(a.name ?? '').trim()
        if (name.length > 40) return fail(400, 'bad_name', 'at most 40 characters')
        const seconds = Math.min(Math.max(Number(a.seconds ?? 300), 60), 600)
        const id = Math.floor(rnd(offers.length + 3, 9) * 0xffffffff).toString(16).padStart(8, '0')
        const secret = 'q3Jv8Y0mXcR2b7tN5kLwZ1sA9dF4gH6jP0eU3iO8yTc'
        const o = { id, kind: 'phone' as const, name, createdAt: now(), expiresAt: now() + seconds, state: 'open' as const, usedAt: null, device: null, secret }
        offers.unshift(o)
        // ?phone=pair: a phone scans the code after a few seconds
        if (params.get('phone') === 'pair') {
          sessionTimers.push(window.setTimeout(() => {
            if (o.state !== 'open' || o.expiresAt <= now()) return
            const device = 'PH7C2D9E'
            Object.assign(o, { state: 'used', usedAt: now(), device })
            if (!cards.some((c) => c.id === device)) cards.push({ id: device, kind: 'phone', name: name || 'iPhone', enrolled: now(), lastSeen: now(), online: true, address: '10.7.7.141', calls24h: 0, hasSecret: true, aid: fakeAid(311) })
            window.__anetChanged?.()
          }, 5000))
        }
        const addresses = ['10.7.7.62', '192.168.31.24']
        const query = [['v', '1'], ['k', 'phone'], ['o', id], ['s', secret], ['g', 'a1b2c3d4'], ['n', '林的 MacBook Pro'], ['h', 'Lins-MacBook-Pro.local'], ['a', addresses.join(',')], ['p', '47300'], ['aid', AID_AA74], ['e', String(Math.floor(o.expiresAt))]]
        const offer: PairOffer = {
          id, kind: 'phone', name, createdAt: o.createdAt, expiresAt: o.expiresAt, state: 'open', secret, seconds,
          gateway: { id: 'a1b2c3d4', service: '林的 MacBook Pro', type: '_anet-gw._tcp', host: 'Lins-MacBook-Pro.local', addresses, port: 47300 },
          node: { aid: AID_AA74 },
          uri: 'anet-local://pair?' + query.map(([k, v]) => `${k}=${encodeURIComponent(v).replace(/%2C/g, ',')}`).join('&'),
          qr: fakeQR(offers.length),
        }
        return ok({ offer })
      }
      if (second === 'pair-offer' && third) {
        const o = offers.find((x) => x.id === third)
        if (!o) return fail(404, 'no_such_offer')
        if (o.state === 'open') o.state = 'withdrawn'
        return ok(cardsInfo())
      }
      const device = cards.find((c) => c.id === second?.toUpperCase())
      if (!device) return fail(404, 'no_such_card')
      if (third === 'revoke') cards.splice(cards.indexOf(device), 1)
      else if (third === 'rename') device.name = String(a.name ?? '').slice(0, 40)
      return ok(cardsInfo())
    }
    case 'cards': {
      if (second === 'pair' && !third) {
        const seconds = Math.min(Math.max(Number(a.seconds ?? 180), 30), 600)
        pairing.open = true
        pairing.until = now() + seconds
        pairing.sessions = pairing.sessions.filter((s) => !s.done && now() - s.created < 300)
        sessionTimers.push(window.setTimeout(() => {
          if (pairing.open && pairing.until > now()) {
            pairing.sessions.push({ id: '7c2d9e41a0b3f685', card: '6A0D', code: '917204', confirmed: false, done: false, rejected: false, created: now() })
            window.__anetChanged?.()
          }
        }, 4000))
        return ok(cardsInfo())
      }
      if (second === 'pair' && third === 'close') {
        pairing.open = false
        pairing.until = 0
        return ok(cardsInfo())
      }
      if (second === 'pair' && third) {
        const s = pairing.sessions.find((x) => x.id === third)
        if (!s) return fail(404, 'no_such_session')
        if (a.accept) {
          s.confirmed = true
          sessionTimers.push(window.setTimeout(() => {
            s.done = true
            if (!cards.some((c) => c.id === s.card)) cards.push({ id: s.card, kind: 'card', name: '', enrolled: now(), lastSeen: now(), online: true, address: '10.7.7.117', calls24h: 0, hasSecret: true, aid: '' })
            window.__anetChanged?.()
          }, 2600))
        } else s.rejected = true
        return ok(cardsInfo())
      }
      if (second === 'enroll') {
        const id = String(a.id ?? '').toUpperCase()
        if (!/^[A-Z0-9_-]{1,32}$/.test(id)) return fail(400, 'bad_card_id')
        if (!cards.some((c) => c.id === id)) cards.push({ id, kind: 'card', name: String(a.name ?? ''), enrolled: now(), lastSeen: 0, online: false, address: '', calls24h: 0, hasSecret: true, aid: '' })
        return ok({ id, secret: '9f2c4e81b7a3d6f05c8e2b9a4d7f1c3e6b0a5d8f2e4c7b9a1d3f6e8c0b2a4d7f', url: 'http://10.7.7.62:47300' })
      }
      const card = cards.find((c) => c.id === second?.toUpperCase())
      if (!card) return fail(404, 'not_found')
      if (third === 'state') {
        const st = stateOf(card.id)
        return patchState(st, a) ?? ok(copyState(st))
      }
      if (third === 'revoke') cards.splice(cards.indexOf(card), 1)
      else if (third === 'rename') card.name = String(a.name ?? '').slice(0, 40)
      return ok(cardsInfo())
    }
    case 'inbox': {
      if (second === 'answer' && post) {
        const item = inboxAsks.find((x) => x.id === a.id && x.inbox === (a.inbox ?? ''))
        if (!item || item.state !== 'waiting') return fail(409, 'closed')
        const ask = item.message.ask!
        if (ask.risk >= 2 && a.choice !== ask.deny && !a.hold) return ok({ id: item.id, state: 'delivered', accepted: false, reason: 'needs_hold' })
        item.state = 'answered'
        item.verdict = { accepted: true, by: '本机', choice: Number(a.choice) }
        inboxSeq++
        return ok({ id: item.id, state: 'delivered', accepted: true, by: '本机', choice: Number(a.choice) })
      }
      if (second === 'send' && post) {
        if (!String(a.text ?? '').trim()) return fail(400, 'empty')
        return ok({ id: `m-${Date.now()}` })
      }
      // pairing with an ANet Inbox: every card with an identity gets the agent as a contact
      if (second !== 'pair') return fail(404, 'not_found')
      const text = String(a.text ?? '').trim()
      const fields = Object.fromEntries(text.replace(/^anet-inbox:1;/, '').split(';').map((f) => f.split('=', 2)))
      if (!text.startsWith('anet-inbox:1;') || !fields.aid || !fields.code || !fields.exp) return fail(400, 'bad_pair_text')
      if (Number(fields.exp) * 1000 < Date.now()) return fail(410, 'pair_text_expired')
      const members = cards.filter((c) => c.aid && c.kind !== 'phone')
      if (members.length === 0) return fail(409, 'no_card_with_identity')
      const name = fields.name || 'Agent'
      for (const c of members) {
        const st = stateOf(c.id)
        st.contacts = st.contacts.filter((x: Contact) => x.aid !== fields.aid)
        st.contacts.push({ aid: fields.aid, name, card: 'AGENT', added: Math.floor(Date.now() / 1000), role: 'agent' })
        touch(st)
      }
      return ok({ inbox: { aid: fields.aid, name }, cards: members.map((c) => c.id) })
    }
    case 'contacts': {
      const card = cards.find((c) => c.id === second?.toUpperCase())
      if (!card || third !== 'delete') return fail(404, 'not_found')
      const st = stateOf(card.id)
      const i = st.contacts.findIndex((c) => c.aid === a.aid)
      if (i < 0) return fail(404, 'not_found', '联系人不存在')
      st.contacts.splice(i, 1)
      touch(st)
      return ok(contactsInfo())
    }
    case 'storage': {
      if (second === 'memory' && !third) {
        const text = String(a.text ?? '')
        if (!text) return fail(400, 'text_required')
        memory.unshift({ id: (memory[0]?.id ?? 0) + 1, at: now(), text, kind: String(a.kind ?? 'note'), source: 'app' })
        memoryCount++
        memoryChars += text.length
        return ok(storage())
      }
      if (second === 'recall') return ok({ items: recall(String(a.query ?? '')) })
      if (second === 'memory' && p[3] === 'delete') {
        const i = memory.findIndex((m) => String(m.id) === third)
        if (i >= 0) { memoryChars -= memory[i].text.length; memory.splice(i, 1); memoryCount-- }
        return ok(storage())
      }
      if (second === 'blobs' && p[3] === 'delete') {
        const i = recordings.findIndex((r) => r.cid === third)
        if (i >= 0) { blobBytes -= recordings[i].size; blobCount--; recordings.splice(i, 1) }
        return ok(storage())
      }
      return fail(404, 'not_found')
    }
    case 'node': {
      if (second === 'stop') node.running = false
      else if (second === 'start' || second === 'restart') node.running = true
      else if (second === 'sync') syncAt = now()
      else return fail(404, 'not_found')
      return ok(nodeInfo())
    }
    case 'try': {
      const cap = String(a.capability ?? '')
      if (!cap) return fail(400, 'capability_required')
      const started = performance.now()
      const delay = cap.startsWith('llm') || cap.startsWith('text.summarize') || cap.startsWith('vision') ? 1100 : cap.startsWith('speech') ? 520 : 90
      return wait(delay).then(() => ok({ result: trial(cap, (a.args ?? {}) as Obj), ms: Math.round(performance.now() - started) }))
    }
    case 'settings': {
      for (const k of ['llm.autostart', 'llm.mirror', 'llm.pypi', 'ui.reduceMotion', 'inbox.wakeCards', 'launchAtLogin'] as const) {
        if (a[k] !== undefined) (settings as unknown as Obj)[k] = a[k]
      }
      return ok(settings)
    }
    case 'app': {
      if (second === 'copy' && typeof a.text === 'string') void navigator.clipboard?.writeText(a.text).catch(() => {})
      if (second === 'open-url' && typeof a.url === 'string') window.open(a.url, '_blank', 'noopener')
      return ok({ ok: true })
    }
  }
  return fail(404, 'not_found')
}
