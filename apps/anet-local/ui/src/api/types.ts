// Shapes of the anetlocal API (apps/anet-local/Sources/ANetLocalCore: API.swift, Services.swift, Gateway.swift,
// Pairing.swift, LocalLLM.swift, Node.swift). Times are unix seconds; 0 means "never".

export type Scope = 'mine' | 'people' | 'public'
export type CallerKind = 'card' | 'peer' | 'local'
export type LLMState = 'absent' | 'installing' | 'installed' | 'starting' | 'running' | 'failed'

export interface NodeStatus {
  running: boolean
  aid: string
  name: string
  hub: string
  hubState: string
  version: string
  message: string
}

/** 'card': an ANet Card; 'phone': a phone paired with a pairing offer (0.2.1). Both are the owner's own devices. */
export type DeviceKind = 'card' | 'phone'

export interface Card {
  id: string
  /** absent before 0.2.1 (every device was a card) */
  kind?: DeviceKind
  name: string
  enrolled: number
  lastSeen: number
  online: boolean
  address: string
  calls24h: number
  hasSecret: boolean
  /** the card's ANet AID; '' when the card has not reported it */
  aid: string
  /** the name the card shows (card state document) */
  displayName: string
  stateRev: number
  /** number of contacts on the card */
  contacts: number
  /** this Mac has edits to the card state that the card has not fetched yet */
  pending: boolean
}

export interface Engine {
  id: string
  title: string
  ready: boolean
  note: string
}

/** Limits of one caller class (Local Core API 1.0); 0 means no limit. */
export interface LimitSet {
  perCallerPerMinute: number
  perCallerPerDay: number
  totalPerMinute: number
  concurrent: number
}
export type LimitField = keyof LimitSet
export type LimitClass = 'card' | 'peer'
export type GrantState = 'active' | 'disabled' | 'expired'

/** An ANet user authorised to use a service. */
export interface Grant {
  aid: string
  label: string
  /** unix seconds; 0 for grants made from the peers list of 0.1.0 */
  addedAt: number
  expiresAt: number | null
  enabled: boolean
  /** this user's own limits (fields given replace the peer class's) */
  limits: Partial<LimitSet> | null
  state: GrantState
}

export interface Service {
  key: string
  title: string
  summary: string
  capabilities: string[]
  engines: Engine[]
  enabled: boolean
  scope: Scope
  engine: string
  /** the AIDs of all grants (kept for the earlier interface) */
  peers: string[]
  publicAllowed: boolean
  ready: boolean
  note: string
  calls24h: number
  limits: Record<LimitClass, LimitSet>
  limitDefaults: Record<LimitClass, LimitSet>
  grants: Grant[]
}

export interface PairingSession {
  id: string
  card: string
  code: string
  confirmed: boolean
  done: boolean
  rejected: boolean
  created: number
}

export interface LocalNetwork {
  /** false when macOS blocks this app's local network traffic */
  ok: boolean
  state: 'allowed' | 'denied' | 'unknown'
  checked: number
  error: string
  lastQuery: { at?: number; card?: string; from?: string }
}

export interface Pairing {
  open: boolean
  until: number
  /** length of the current window, seconds */
  window?: number
  localNetwork?: LocalNetwork
  sessions: PairingSession[]
}

export interface LLMModel {
  id: string
  title: string
  repo: string
  size: string
  memoryGB: number
}

export interface LLM {
  state: LLMState
  detail: string
  progress: number
  port: number
  model: LLMModel
  installedModels: string[]
  catalog: LLMModel[]
  runtimeInstalled: boolean
  startedAt: number
  mirror: string
  pid: number
}

export interface SeriesPoint {
  t: number
  calls: number
  failures: number
}

export interface UsageTotals {
  calls: number
  failures: number
  avgMs: number
}

export interface Status {
  version: string
  uptime: number
  node: NodeStatus
  gateway: { port: number; listening: boolean; error: string; addresses: string[]; url: string }
  capabilitySocket: { ok: boolean; error: string }
  sync: { at: number; error: string }
  cards: Card[]
  usage: { totals: UsageTotals; series: SeriesPoint[] }
  services: Service[]
  llm: LLM
  pairing: Pairing
}

export interface CapabilityUsage {
  capability: string
  calls: number
  failures: number | null
  avg_ms: number | null
  max_ms: number | null
  bytes_in: number | null
  bytes_out: number | null
  units: number | null
}

export interface CallerUsage {
  caller: string
  caller_kind: CallerKind
  calls: number
  failures: number | null
  last: number
}

export interface RecentCall {
  at: number
  capability: string
  caller: string
  caller_kind: CallerKind
  engine: string
  ms: number
  ok: number | boolean
  error?: string | null
}

export interface Usage {
  hours: number
  series: SeriesPoint[]
  byCapability: CapabilityUsage[]
  byCaller: CallerUsage[]
  recent: RecentCall[]
  totals: UsageTotals
}

export interface AppleVoice {
  id: string
  name: string
  language: string
  quality: number
}

export interface Providers {
  minimax: { configured: boolean; chatModel: string; voice: string }
  openai: { configured: boolean; hasKey: boolean; baseURL: string; model: string }
  apple: { voice: string; voices: AppleVoice[] }
}

export interface LocalServer {
  name: string
  baseURL: string
  models: string[]
}

export interface Engines {
  mlx: LLM
  intent: { installed: boolean; loaded: boolean; labels: string[]; info: Record<string, unknown> }
  embedding: { loaded: boolean; dimension: number }
  asr: { installed: boolean; locale: string }
  tts: { voices: number }
  servers: LocalServer[]
}

export interface CardsInfo {
  /** every paired device with its kind (cards and phones) */
  cards: Card[]
  /** the same list (0.2.1) */
  devices?: Card[]
  pairing: Pairing
  /** pairing offers for phones (0.2.1), newest first, without their secrets */
  offers?: PairOfferItem[]
  url: string
  addresses: string[]
  port: number
}

export type PairOfferState = 'open' | 'used' | 'expired' | 'withdrawn'

export interface PairOfferItem {
  id: string
  kind: 'phone'
  name: string
  createdAt: number
  expiresAt: number
  state: PairOfferState
  usedAt: number | null
  /** the device paired with the offer */
  device: string | null
}

/** POST /api/devices/pair-offer: the offer as created (its secret is returned only here). */
export interface PairOffer extends Omit<PairOfferItem, 'usedAt' | 'device'> {
  secret: string
  seconds: number
  gateway: { id: string; service: string; type: string; host: string; addresses: string[]; port: number }
  node: { aid: string }
  /** anet-local://pair?… (the QR code's content) */
  uri: string
  /** the QR code of the URI as an SVG document */
  qr: string
}

export interface Enrollment {
  id: string
  secret: string
  url: string
}

export interface MemoryItem {
  id: number
  at: number
  text: string
  kind: string
  source: string
}

export interface Recording {
  cid: string
  at: number
  name: string
  mime: string
  size: number
  source: string
  kind: string
}

export interface StorageInfo {
  memory: { count: number; chars: number }
  blobs: { count: number; bytes: number }
  database: number
  models: number
  path: string
  items: MemoryItem[]
  recordings: Recording[]
}

export interface RecallItem {
  id: number
  text: string
  kind: string
  at: number
  score: number
}

export interface PublicCapability {
  id: string
  allow_only?: string[] | boolean | null
  [key: string]: unknown
}

export interface NodeInfo {
  status: NodeStatus
  binary: string
  dataDir: string
  policy: string
  allow: string[]
  trust: string[]
  publicCapabilities: PublicCapability[]
  managedPeers: string[]
  socket: string
  sync: { at: number; error: string }
}

export interface Settings {
  'app.apiSocket'?: boolean
  apiSocketPath?: string
  'llm.autostart': boolean
  'llm.mirror': string
  'llm.pypi': string
  'ui.reduceMotion': boolean
  'inbox.wakeCards'?: boolean
  launchAtLogin?: boolean
  dataDir: string
  log: string
  version: string
}

export interface TryResult {
  result: Record<string, unknown>
  ms: number
}

export interface ProviderTest {
  ok: boolean
  reply: string
  ms: number
}

// ---- card state, contacts, message archive (CardState.swift, Archive.swift) ----

export type HomeItem = 'messages' | 'records' | 'contacts' | 'todos' | 'ask' | 'today' | 'anet' | 'settings'

export interface Contact {
  aid: string
  name: string
  /** the friend's card number */
  card: string
  added: number
  /** "agent": an ANet Inbox, which may send notices and approval requests to the card */
  role?: string
}

/** POST /api/inbox/pair */
export interface InboxPairResult {
  inbox: { aid: string; name: string }
  cards: string[]
}

// ---- the Mac's ANet Inbox (menu bar panel) ----
export interface InboxAsk {
  type: string
  risk: 0 | 1 | 2
  kind?: string
  expires: number
  options: string[]
  deny: number
  reason?: string
  detail?: string
  preview?: string
}

export interface InboxMessage {
  id: string
  kind: string
  at: number
  text?: string
  title?: string
  agent?: string
  thread?: string
  ask?: InboxAsk
  result?: { state: string }
}

export interface InboxItem {
  id: string
  inbox: string // '' for this Mac's own Inbox
  inbox_name: string
  message: InboxMessage
  state?: 'waiting' | 'answering' | 'answered' | 'closed' | 'expired' | string
  verdict?: { accepted?: boolean; by?: string; choice?: number; reason?: string }
  received: number
}

export interface InboxPanel {
  installed: boolean
  running?: boolean
  error?: string
  seq?: number
  name?: string
  asks?: InboxItem[]
  recent?: InboxItem[]
  inboxes?: { aid: string; name: string; added: number }[]
}

export interface InboxAck {
  id: string
  state: string
  accepted?: boolean
  reason?: string
  by?: string
  choice?: number
}

export type ScreenOff = 0 | 15 | 30 | 60 | 120 | 300 | 600

export interface CardSettings {
  readout: 'always' | 'screen_off' | 'never'
  /** screen off on battery, seconds; 0 = never */
  screen_off_s: ScreenOff
  /** screen off on external power, seconds; 0 = never (older states may lack it) */
  screen_off_ac_s: ScreenOff
  auto_lock_s: 0 | 60 | 300 | 900 | 3600
  /** 1..10 */
  volume: number
  network: 'ask' | 'allow' | 'deny'
}

export interface CardState {
  card: string
  rev: number
  updated: number
  name: string
  home: HomeItem[]
  phrases: string[]
  settings: CardSettings
  contacts: Contact[]
  counts: Record<string, number>
  /** last time the card fetched or sent its state; 0 = never */
  synced: number
  /** this Mac has edits the card has not fetched yet */
  pending: boolean
}

/** POST /api/cards/<id>/state: only the parts that changed */
export interface CardStatePatch {
  name?: string
  home?: HomeItem[]
  phrases?: string[]
  settings?: Partial<CardSettings>
}

export interface ContactsCard {
  id: string
  name: string
  displayName: string
  aid: string
  contacts: Contact[]
}

export interface ContactsInfo {
  cards: ContactsCard[]
}

export type MessageKind = 'text' | 'voice' | 'quick' | 'task' | 'answer'

export interface Message {
  card: string
  id: string
  dir: 'in' | 'out'
  peer: string
  peerName: string
  kind: MessageKind
  text: string
  /** 'asr' = transcribed by this Mac's speech recognition */
  textSource: 'card' | 'asr' | ''
  at: number
  /** out: sent | delivered | read | failed; in: received | read */
  state: string
  replyTo: string
  audio: boolean
  audioMs: number
  task?: { title: string; detail: string; options: string[]; due: number | null }
  answer?: { answer: string; choice: number | null }
}

export interface Conversation {
  card: string
  cardName: string
  peer: string
  peerName: string
  count: number
  voice: number
  last: Message
}

export interface Thread {
  card: string
  peer: string
  peerName: string
  /** oldest first */
  messages: Message[]
}

export interface MessageAudio {
  mime: 'audio/wav'
  data_b64: string
  ms: number
}

export interface TaskItem {
  card: string
  cardName: string
  id: string
  dir: 'in' | 'out'
  peer: string
  peerName: string
  title: string
  detail: string
  options: string[]
  due: number | null
  at: number
  state: string
  answer: { text: string; choice: number | null; at: number; dir: 'in' | 'out' } | null
}
