// Transport to the app. Inside ANet Local the page talks to the engine through the WKScriptMessageHandler bridge:
//   window.webkit.messageHandlers.anet.postMessage({ method, path, body }) -> { status, body /* JSON text */ }
// Without the bridge (a plain browser, for previews and screenshots) the same calls go to the mock in ./mock.ts,
// loaded on demand so the app itself never parses it.

type BridgeReply = { status: number; body: string }
type Bridge = { postMessage(message: { method: string; path: string; body: string }): Promise<BridgeReply> }

declare global {
  interface Window {
    webkit?: { messageHandlers?: { anet?: Bridge } }
    __ANET_LOCAL__?: { route?: string; native?: boolean; motion?: string; titleBar?: number }
    __anetChanged?: () => void
    __anetVisible?: (visible: boolean) => void
    __anetNavigate?: (page: string) => void
    __anetMotion?: (tier: string | null) => void
  }
}

export const bridge = (): Bridge | undefined => window.webkit?.messageHandlers?.anet
export const isNative = (): boolean => !!bridge()

/** Short Chinese explanations for the engine's error codes (ServiceError codes in ANetLocalCore). */
const ERROR_TEXT: Record<string, string> = {
  audio_required: '请提供音频文件',
  bad_card_id: '卡片 ID 只能包含大写字母、数字、下划线和连字符，最长 32 个字符',
  bad_cid: '内容标识格式无效',
  bad_engine: '此服务不支持所选引擎',
  bad_home: '主页首屏须为四个互不相同的功能',
  bad_key: '密钥格式无效',
  bad_model: '模型不在目录中',
  bad_name: '显示名须为 1 至 16 个字符',
  bad_phrases: '快捷短语须为 1 至 8 条，每条 1 至 12 个字符',
  bad_scope: '共享范围无效',
  bad_settings: '卡片设置的取值无效',
  bad_url: '地址必须以 http:// 或 https:// 开头',
  capability_required: '缺少能力名称',
  engine_failed: '引擎执行失败',
  engine_unavailable: '引擎当前不可用',
  file_required: '请提供文件',
  id_required: '请填写卡片 ID',
  image_required: '请提供图像文件',
  install_failed: '安装失败',
  keychain_failed: '无法写入钥匙串',
  messages_required: '请填写消息内容',
  no_such_action: '应用不支持此操作',
  no_such_session: '配对会话已失效',
  node_not_running: 'ANet 节点未运行',
  not_allowed: '当前共享范围不允许此调用',
  not_found: '接口不存在',
  not_installed: '本机大模型尚未安装',
  personal_data_not_public: '涉及个人数据的服务不能向所有人开放',
  provider_failed: '服务商返回错误',
  provider_not_configured: '服务商尚未配置',
  query_required: '请填写检索内容',
  text_required: '请填写文本',
  unsupported_audio: '音频格式不受支持，请使用 WAV',
  bridge_unavailable: '无法连接 ANet Local',
  bad_pair_text: '配对文本无效，请完整粘贴以 anet-inbox:1 开头的一行',
  pair_text_expired: '配对文本已过期，请在智能体所在的电脑上重新执行 anet-inbox pair',
  no_card_with_identity: '尚无已取得 ANet 身份的卡片，请先配对卡片并等待其完成注册',
  too_many_cards: '单次最多为 7 张卡片添加智能体',
  inbox_unreachable: '无法连接该智能体所在的节点，请确认其 anet 节点与 anet-inbox serve 正在运行',
  inbox_no_answer: '智能体所在的节点未返回结果',
  inbox_not_installed: '本机尚未安装 ANet Inbox',
  inbox_not_running: '本机的 ANet Inbox 未运行',
  needs_hold: '高风险请求须长按“允许”按钮确认',
  closed: '该请求已由其他设备处理',
  expired: '该请求已过期，按拒绝处理',
  bad_choice: '无效的选项',
  pair_refused: '智能体拒绝了配对请求',
  contacts_full: '卡片的联系人已满',
  aid_required: '请填写对方的 AID',
  bad_aid: 'AID 以 bafy 开头，长度超过 40 个字符',
  bad_label: '备注最长 60 个字符',
  bad_expires_at: '到期时间无效',
  bad_enabled: '启用状态无效',
  bad_limits: '限频取值须为 0 至 1000000 的整数',
  duplicate_grant: '同一用户只能有一条授权',
  too_many_grants: '授权对象过多',
  no_such_grant: '该授权已不存在',
  no_such_service: '服务不存在',
  grant_expired: '该用户的授权已到期',
  rate_limited: '调用次数超出限额，请稍后重试',
}

export class ApiError extends Error {
  readonly status: number
  readonly code: string
  readonly detail: string
  constructor(status: number, code: string, detail: string) {
    super(detail || code)
    this.status = status
    this.code = code
    this.detail = detail
  }
  /** The text shown to the user: the engine's detail when it gave one, else the explanation of the code. */
  get text(): string {
    const known = ERROR_TEXT[this.code]
    if (this.detail && known && this.detail !== known) return `${known}：${this.detail}`
    return this.detail || known || `错误代码 ${this.code}`
  }
}

export function errorText(e: unknown): string {
  if (e instanceof ApiError) return e.text
  if (e instanceof Error) return e.message
  return String(e)
}

let mock: Promise<typeof import('./mock')> | null = null

export async function request<T>(method: 'GET' | 'POST', path: string, body?: unknown): Promise<T> {
  const payload = body === undefined ? '' : JSON.stringify(body)
  let reply: BridgeReply
  const b = bridge()
  try {
    if (b) {
      reply = await b.postMessage({ method, path, body: payload })
    } else {
      mock ??= import('./mock')
      reply = await (await mock).mockRequest(method, path, payload)
    }
  } catch (e) {
    throw new ApiError(0, 'bridge_unavailable', e instanceof Error ? e.message : String(e))
  }
  let data: unknown = null
  try {
    data = reply.body ? JSON.parse(reply.body) : null
  } catch {
    data = null
  }
  if (reply.status >= 400 || reply.status === 0) {
    const d = (data ?? {}) as { error?: string; detail?: string }
    throw new ApiError(reply.status, d.error ?? 'error', d.detail ?? '')
  }
  return data as T
}

export const get = <T,>(path: string) => request<T>('GET', path)
export const post = <T,>(path: string, body: unknown = {}) => request<T>('POST', path, body)
