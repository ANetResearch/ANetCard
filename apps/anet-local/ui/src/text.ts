// Descriptive copy of the settings window and the menu-bar panel (zh-CN): page introductions, section descriptions,
// empty states and setting explanations. Drafted with Gemini (gemini-4-argon, through gravitex, 2026-12-06, two
// passes) from a description of what each screen does and the tone rules in copy.ts, then checked against the app's
// behaviour; entries marked "edited" were corrected for accuracy or terminology, and entries marked "hydrogen" come
// from gemini-4-hydrogen's draft of the same brief. Labels, buttons and status words are in copy.ts.
export const T = {
  // 概览
  'overview.intro': '节点、卡片网关、已配对卡片与本机大模型的运行状态，以及近 24 小时的服务调用概况。',
  'overview.attention_none': '所有已启用服务均正常运行，当前无待处理事项。',
  'overview.item_lan': '未配对的卡片无法经局域网广播发现这台 Mac。', // edited: 此 Mac -> 这台 Mac
  'overview.item_node': '指定用户与所有人暂时无法调用本机服务。',
  'overview.item_engine': '该服务所选的引擎当前不可用。',

  // 卡片
  'cards.intro': '配对 ANet Card 与手机，管理已配对设备的设置与访问授权。', // 0.2.1: cards and phones
  'cards.pairing_desc': '开放配对后，卡片与 Mac 各自显示六位配对码，核对一致后在 Mac 上确认以完成配对。', // edited: merged
  'cards.pairing_idle': '在卡片上进入配对模式后开放配对。配对窗口到期自动关闭。', // edited: the duration is chosen beside it
  'cards.pairing_waiting': '正在等待卡片发起配对请求',
  'cards.pairing_request': '核对卡片与 Mac 显示的六位配对码，确认一致后完成配对。',
  'cards.list_desc': '撤销授权后，对应设备需重新配对才可访问这台 Mac。',
  'cards.empty_title': '尚无已配对设备',
  'cards.empty_desc': '在上方开放配对以连接 ANet Card，或创建配对码以连接手机。',
  'cards.enroll_desc': '适用于通过串口控制台配置的卡片。登记后生成卡片密钥，密钥仅显示一次。', // edited: 配对密钥 -> 卡片密钥
  'cards.secret_desc': '在卡片的串口控制台中依次执行以下两条命令。',
  'cards.secret_once': '关闭窗口后无法再次查看，更换密钥需重新登记该卡片。',
  'cards.rename_desc': '该名称仅在这台 Mac 上使用，最长 40 个字符。', // edited: 此 Mac 上显示 -> 这台 Mac 上使用
  'panel.pair_hint': '与卡片屏幕上的配对码核对一致后确认', // edited: word order
  'cards.revoke_body': '这张卡片的密钥将从钥匙串中删除，卡片立即失去对这台 Mac 全部服务的访问权限。卡片上的数据不受影响。此操作不可撤销。',
  'phones.revoke_body': '这台手机的密钥将被删除，手机立即失去对这台 Mac 全部服务的访问权限，其 AID 也将从节点的允许名单中移除。手机上的数据不受影响。此操作不可撤销。',
  'phones.desc': '在手机上的 ANetHi 中扫描配对码即可完成配对，无需在 Mac 上再次确认。每个配对码只能配对一台手机，到期后自动失效。',
  'phones.idle': '创建配对码后，在手机上扫描二维码。',
  'phones.dialog_desc': '在手机上的 ANetHi 中扫描下方二维码。手机需与这台 Mac 处于同一局域网。',
  'phones.name_hint': '留空时使用手机提供的名称，最长 40 个字符。',
  'phones.no_address': '未检测到这台 Mac 的局域网地址，手机可通过 Bonjour 查找网关；若无法完成配对，请检查网络连接。',
  'phones.no_node': '这台 Mac 尚未设置 ANet 节点。手机仍可在局域网内调用服务，离开局域网后无法调用。',
  'phones.used': '配对已完成。该手机已列入下方的已配对设备。',
  'phones.expired': '配对码已失效。如需继续配对，请重新创建。',
  'phones.withdrawn': '配对码已撤销。',
  'cards.local_network_title': 'ANet Local 尚未获准访问本地网络',
  'cards.local_network_body': '新卡片配对时通过局域网广播寻找 Mac，macOS 当前阻止此应答。已设置网关地址的卡片不受影响。请在系统设置的“隐私与安全性”中允许 ANet Local 访问本地网络。',

  // 卡片设置
  'card_settings.desc': '修改立即保存在这台 Mac 上，卡片在下次同步时应用。两端同时修改同一项时，以 Mac 上的修改为准。',
  'card_settings.name_hint': '卡片上显示的名称。', // hydrogen
  'card_settings.home_hint': '卡片主页首屏依次显示的四项功能，各项互不重复。',
  'card_settings.screen_hint': '分别设置使用电池与接通电源时的熄屏时间，设为“常亮”则不自动熄屏。',
  'card_settings.network_hint': '无法连接这台 Mac 时，卡片是否改用 ANet 网络上的同类能力。', // edited: the setting applies when the Mac is unreachable

  // 通讯
  'comms.intro': '卡片归档到这台 Mac 的消息与任务记录，以及各卡片同步的联系人。', // edited: no imperative
  'comms.messages_empty_title': '尚无消息存档',
  'comms.messages_empty_desc': '卡片收发消息后，会将副本归档到这台 Mac 并按通信对象整理。',
  'comms.tasks_empty_title': '尚无任务记录',
  'comms.tasks_empty_desc': '卡片发出与收到的任务请求及其回答会归档到这台 Mac。', // edited: both directions
  'comms.contacts_desc': '联系人由卡片同步至这台 Mac，可在此处或卡片上删除。在此处删除时，卡片在下次同步时移除该联系人。', // edited
  'comms.contacts_empty_desc': '该卡片尚未同步任何联系人。',
  'comms.contacts_no_cards': '配对 ANet Card 后，卡片上的联系人将在同步后显示于此。',
  'comms.contacts_delete': '将从“{card}”中移除“{name}”。变更立即保存在这台 Mac 上，并在卡片下次同步时生效。', // edited: quotes, 这台 Mac

  // 服务 (second pass, same model)
  'svc.voice': '处理卡片的语音对话，在 Mac 上完成识别、意图判断、流式回答与朗读。',
  'svc.chat': '调用所选引擎的大模型，提供问答与对话能力。',
  'svc.summarize': '将语音转写或长文提炼为标题、摘要与至多 3 条待办。',
  'svc.vision': '调用多模态模型解析图像内容并回答相关问题。',
  'svc.asr': '将音频转写为文本；使用本机引擎时数据不经网络。',
  'svc.tts': '将文本合成为 16 kHz 语音；使用本机引擎时数据不经网络。',
  'svc.intent': '将语句分类为记录、提醒、回忆、对话、任务、回复或指令。',
  'svc.embed': '在本机计算文本句向量，供检索与聚类使用。',
  'svc.memory': '保存笔记与事件并支持按问题检索，数据仅存于本机。',
  'svc.recordings': '按内容寻址保存卡片的录音与附件，数据仅存于本机。',
  'services.list_desc': '默认仅限已配对的本人设备（ANet Card 与手机）调用，各服务的共享范围可单独放宽。',
  'services.intro': '各项服务的启用状态、所用引擎与共享范围，并可在本机试用。', // edited: no 配置 verb before a status list
  'services.scope_mine': '仅允许已与这台 Mac 配对的本人设备（ANet Card 与手机）调用。',
  'services.scope_people': '允许本人设备，以及按 AID 指定的 ANet 用户调用。',
  'services.scope_public': '允许 ANet 网络上的任何用户调用。个人记忆与录音存储不可选择此项。', // edited: added the restriction
  'services.peers_hint': '获准使用任一服务的用户将加入节点的允许名单，同时可向本节点发送消息。',
  'services.trial_disabled': '启用此服务后可在本机试用。',
  'services.trial_card_only': '此服务仅由 ANet Card 调用，不提供本机试用。',
  'services.trial_recordings': '录音由 ANet Card 上传，在“数据”中查看与删除。', // written for the new page structure

  // 服务：授权对象与限频 (0.2.0, Local Core API 1.0; written for this release in the same register)
  'grants.title': '授权对象',
  'grants.hint_people': '仅列表中处于有效状态的用户可以调用此服务。停用或到期的授权立即失效，并在下次同步时从节点的允许名单中移除。',
  'grants.hint_public': '此服务已向所有人开放，列表仅用于为指定用户设置单独限频；停用或到期的条目不再生效。',
  'grants.add_aid': '对方的 AID，以 bafy 开头',
  'grants.add_label': '备注（可选）',
  'grants.add': '添加',
  'grants.empty': '尚未授权任何用户。',
  'grants.no_label': '未备注',
  'grants.state_active': '有效',
  'grants.state_disabled': '已停用',
  'grants.state_expired': '已到期',
  'grants.forever': '长期有效',
  'grants.expires': '{time} 到期',
  'grants.expired_at': '已于 {time} 到期',
  'grants.own_limits': '单独限频',
  'grants.enable': '启用此授权',
  'grants.edit': '编辑授权',
  'grants.revoke': '撤销授权',
  'grants.invalid_aid': 'AID 以 bafy 开头，长度超过 40 个字符。',
  'grants.duplicate': '此用户已在列表中。',
  'grants.dialog_desc': '修改备注、到期日与该用户的单独限频。限频留空的项沿用服务设置，0 表示不限。',
  'grants.label': '备注',
  'grants.expiry': '到期日',
  'grants.expiry_hint': '到期日当天 23:59 后授权失效；不填写则长期有效。',
  'grants.limits': '单独限频',
  'grants.revoke_title': '撤销“{name}”的授权',
  'grants.revoke_body': '撤销后，该用户无法再调用此服务；若其他服务也未授权该用户，ANet Local 将在下次同步时把该用户从节点的允许名单中移除。',
  'limits.title': '限频',
  'limits.desc': '按调用方类别分别限制调用次数，0 表示不限。超出限额的调用将被拒绝，并告知调用方在指定秒数后重试。',
  'limits.card': '本人设备',
  'limits.peer': '其他 ANet 用户',
  'limits.perCallerPerMinute': '每个调用方每分钟',
  'limits.perCallerPerDay': '每个调用方每 24 小时',
  'limits.totalPerMinute': '全部调用方每分钟',
  'limits.concurrent': '同时进行',
  'limits.save': '保存限频',
  'limits.reset': '恢复默认',
  'limits.invalid': '请填写 0 至 1000000 的整数。',
  'limits.saved': '限频已保存',

  // 模型
  'models.intro': '本机大模型、模型服务商与本机引擎的配置。', // edited: noun phrase like the other introductions
  'models.mlx_desc': '在这台 Mac 上通过 MLX 运行开源模型。服务仅监听本机回环地址，由 ANet Local 管理启停。',
  'models.switch_hint': '切换模型将停止当前运行的模型，未下载的模型将在安装时获取。', // edited: 切换 -> 切换模型
  'models.providers_desc': '密钥保存在 macOS 钥匙串中，界面不显示已保存的密钥。',
  'models.openai_hint': '填写接口地址与模型名称后即可使用。接入本机服务通常无需填写密钥。',
  'models.servers_desc': '本机回环地址上的 OpenAI 兼容服务，可直接设为 OpenAI 兼容接口。', // hydrogen
  'models.servers_empty': '未在本机检测到 Ollama 或 LM Studio 等模型服务。', // edited: names the servers probed
  'models.engines_desc': '意图识别、句向量、语音识别与语音合成均在本机运行，数据不离开这台 Mac。',

  // 数据
  'data.intro': '保存在这台 Mac 上的个人记忆、录音与附件，以及存储空间占用。', // edited: noun phrase
  'data.local_desc': '以下数据仅保存在这台 Mac 上，不会上传。',
  'data.memory_desc': '卡片记录的笔记、提醒与事件，支持按语义检索。',
  'data.memory_empty_desc': '卡片记录的内容，以及在此添加的内容，将显示在这里。', // edited: entries can also be added here
  'data.recordings_desc': '卡片上传的录音与附件，按内容寻址保存在本机。',
  'data.recordings_empty_desc': '这台 Mac 上尚无来自卡片的录音与附件。',
  'data.memory_delete': '记忆“{text}”将从本机移除且无法再被检索，此操作不可撤销。',
  'data.blob_delete': '该文件（{size}）将从本机移除，卡片此后读取该文件将失败，此操作不可撤销。',

  // 诊断
  'diagnostics.intro': '节点、网关、配置同步、访问策略与调用记录等运行细节，用于排查与核对。', // edited: noun phrase
  'diagnostics.node_desc': '节点负责管理身份、连接枢纽以及与其他用户通信，由 ANet Local 托管运行。',
  'diagnostics.node_stop_hint': '停止节点后，指定用户与所有人将无法调用本机服务，已配对卡片的局域网访问不受影响。',
  'diagnostics.sync_desc': 'ANet Local 将服务、引擎与共享设置写入节点，配置变更后自动同步。',
  'diagnostics.gateway_desc': '已配对的卡片在局域网中通过此地址访问这台 Mac。',
  'diagnostics.policy_desc': '由 ANet Local 根据各服务的共享设置生成并写入节点，此处仅供核对。',
  'diagnostics.usage_desc': '记录每次调用的时间、能力、调用方、引擎、耗时与结果，不记录调用内容。',
  'diagnostics.socket_ok': '节点经此接口调用本机服务，接口仅限本机访问。',
  'usage.by_capability': '耗时统计服务端处理时间；计量单位视能力而定，分为 token、字数或文件数。',
  'usage.by_caller': '本人设备（ANet Card 与手机）经局域网网关调用，离开局域网时经 ANet 网络调用；ANet 用户经 ANet 网络调用；本机调用源于设置窗口内的试用。', // 0.2.1: own devices
  'diagnostics.paths_desc': '节点与 ANet Local 的程序、应用数据与运行日志在磁盘上的位置。', // edited: 可执行文件 -> 程序

  // 通用
  'general.intro': '启动方式、界面偏好，以及版本与许可信息。', // edited: noun phrase
  'general.launch_at_login': '登录 macOS 时自动启动 ANet Local，保持卡片随时可连接。',
  'general.llm_autostart': '应用启动时载入所选的本机大模型；关闭时在首次调用时载入。',
  'general.reduce_motion': '关闭界面过渡与图表入场动画。系统开启“减少动态效果”时此项始终生效。',
  'general.wake_cards': '智能体请求到达本机 ANet Inbox 时，向局域网内已配对的卡片发送唤醒信号，卡片随即取回请求。唤醒信号不含请求内容。',
  'general.about': '将这台 Mac 作为个人能力节点接入 ANet，提供大模型、语音、意图识别、文本向量与本机存储能力，同时作为 ANet Card 的局域网网关。',
} as const

export type TextKey = keyof typeof T

/** A text with {placeholders} filled in. */
export const fill = (text: string, values: Record<string, string>): string => text.replace(/\{(\w+)\}/g, (_, k: string) => values[k] ?? '')

/** The description of a service as the settings window shows it (the engine's own summary is what the node publishes). */
export const serviceSummary = (key: string, fallback: string): string => (T as Record<string, string>)[`svc.${key}`] ?? fallback
