卡片网络协议
============

:版本: 0.2 草案（2026-12-06）
:范围: ANet Card 固件、ANet Local（macOS）、ANet 网络上的能力提供者
:状态: 实施中。各节标注负责的一方；实现与本文不一致时，以修订本文为先。

本文定义 ANet Card 在三种环境下的工作方式：只有卡片；卡片与用户自己的 Mac（ANet Local）在同一局域网；
卡片离开局域网。三种环境使用同一套能力契约，只是传输路径不同。

角色
----

卡片
   独立的 ANet 身份（AID），由卡片首次启动时生成并注册到 hub。卡片是 ANet 的轻量节点：签名、封装、经 hub
   信箱收发，不运行完整的 ANet 守护进程。
本地节点
   用户自己的 Mac 上的 ANet Local 及其 ANet 节点。可选。卡片与 Mac 配对后，Mac 的节点把卡片的 AID
   加入允许名单，卡片因此可以使用 Mac 上的能力。
网络提供者
   ANet 网络上提供能力的其他节点（例如提供 ``voice.turn/1`` 的节点）。卡片只在用户授权时使用。

身份与配对
----------

1. 卡片首次启动生成 ANet 身份，私钥只保存在卡片上，不出现在日志与控制台输出中。联网后注册到默认 hub
   （``https://hub.agentnetwork.org.cn``）。注册与密钥轮换的细节见“ANet 绑定”。
2. 卡片与 Mac 的配对沿用现有流程（X25519 交换、六位代码核对，``/v1/pair/*``）。扩展：

   * 卡片在 ``POST /v1/pair/hello`` 的正文中附带 ``card_aid``\ （卡片的 AID，以 ``baf`` 开头的小写 base32 字符串）。
     该字段可以省略（早期固件不发送）；格式不正确时应答 400 ``{"error":"bad_card_aid"}``\ 。
   * ANet Local 确认配对后，把 ``card_aid`` 记为“本人卡片”，并通过本机节点的控制接口 ``POST /peers/allow``
     把它加入允许名单（与 ``anet peers allow`` 是同一份名单，但不需要在终端确认）。撤销卡片时一并移除，
     只移除 ANet Local 自己加入的条目；用户此前手工允许的 AID 不受影响。
   * 已配对的卡片也可以在 ``PUT /v2/card/state`` 的正文中附带 ``card_aid``\ ，用于补报或更换 AID，效果与配对时相同。
     同一 AID 不能属于两张卡片（409 ``card_aid_in_use``\ ）。
   * ``GET /v1/whoami`` 的应答已含本机节点的 AID（``node.aid``）。卡片把它保存为 ``home_aid``\ ，离开局域网时
     经 hub 联系本机节点。

3. 本人卡片可使用共享范围为“仅本人”及以上的能力，无论经局域网还是经 hub 到达。经 hub 到达的调用若来自本人卡片的
   AID，ANet Local 按这张卡片（而非普通 ANet 用户）判断权限并记录用量。

路径选择
--------

卡片对每一次能力调用按以下顺序选择路径：

``L`` 局域网直连
   已配对且网关可达（``/healthz`` 300 ms 内应答）。亮屏时每 30 s 复查一次，失败后立即改用下一条路径。
``H`` 经 hub 到本地节点
   已配对（有 ``home_aid``\ ）但局域网不可达。卡片把调用作为 ANet 任务封装给 ``home_aid``\ ，经 hub 中继。
``N`` 网络提供者
   未配对，或本地节点在 ``H`` 路径上 5 s 内没有确认收到。按设置“Mac 离线时使用 ANet 网络能力”（询问、允许、
   不允许；默认询问）决定是否调用网络上提供该能力的节点。
``D`` 开发后备
   卡片上仍配置了云端服务密钥时的直接调用。仅用于开发，界面不显示服务商名称；``L``\ 、\ ``H``\ 、\ ``N`` 均不可用时才使用。

卡片状态栏显示三种状态：局域网直连（``L``\ ）、ANet 中继（``H`` 或 ``N``\ ）、离线。

能力契约：voice.turn/1
----------------------

一轮语音对话：音频进，文字（以及可选的语音）出。识别、意图判断、对话与合成都在提供者一侧完成。ANet Local 的实现沿用卡片的
路由提示词与解析（``firmware/main/voice.cc`` 中的 ``kRouterPrompt``\ 、\ ``Field``\ 、\ ``ParseDue``\ ），判断规则与卡片自行路由时一致。

输入
   * ``audio``\ ：µ-law，16 kHz，单声道，每个样本一个字节；或 ``text``\ （文字输入时）。
   * ``mode``\ ：``talk``\ （按住说话，默认）、``listen``\ （轻按后聆听，不确定是否在对卡片说话）、``conversation``\ （追问）。
   * ``readout``\ ：``0``\ （默认）或 ``1``\ 。为 ``1`` 时提供者逐句合成语音。
   * ``session``\ ：卡片的会话编号（字符串或整数，至多 64 个字符）。编号变化时提供者丢弃该卡片的对话历史；同一会话的历史
     保留 5 分钟（自最近一轮起计），至多 6 条（三问三答），每条至多 255 字节。
   * ``tz``\ ：时区偏移，例如 ``+08:00``\ ；``now``\ ：卡片当前时间（Unix 秒）。二者用于提示词中的当前时间与待办时间的换算；
     缺省（或 ``now`` 早于 2020 年）时使用提供者的时钟与时区。
输出：按顺序的事件（JSON 对象）
   * ``{"t":"asr","text":"…"}``\ ：识别结果。文字输入没有此事件。识别结果为空时，其后只有 ``route``\ （``ignore``\ ）与 ``done``\ 。
   * ``{"t":"route","decision":"conversation|todo|capture|ignore"}``\ ：意图判断，在模型写出第一个词后立即发送。
     ``capture`` 只在 ``mode=listen`` 时出现，其他模式下模型输出的 ``capture`` 按 ``ignore`` 处理；模型没有写判断行时
     按 ``conversation`` 处理，整段输出作为回答。这两条与卡片的处理相同。
   * ``{"t":"todo","title":"…","detail":"…","due":1767225600,"say":"…"}``\ ：待办。``due`` 为 Unix 秒；没有时间或时间已过时为
     ``null``\ 。``title`` 为空时为“待办”，``detail`` 为空时为识别文字，``say`` 为空时为“好的，记下了。”。其后以 ``sentence``
     （``i`` 为 0）发送 ``say``\ ，朗读时附音频。
   * ``{"t":"sentence","i":0,"text":"…"}``\ ：回答的一句，从 0 起按顺序编号，写完一句立即发送。断句规则：在
     ``。！？；!?;`` 与换行处断开，紧随其后的右引号、右括号与连续的句末标点归入本句；不足 4 个字（字母与数字）的片段与下一句
     合并；超过 64 个字仍未断句时，在最后一个逗号（``，,、：:``\ ）处断开。
   * ``{"t":"audio","i":0,"rate":16000,"fmt":"pcm16"}`` 之后紧跟该句的音频，``{"t":"audio_end","i":0}`` 结束。音频按句子顺序
     发送；``audio`` 与 ``audio_end`` 之间没有其他事件，但后续句子的 ``sentence`` 可能早于前一句的音频到达。某句合成失败时省略该句
     的 ``audio`` 与 ``audio_end``\ 。
   * ``{"t":"done","source":{"kind":"local|network","name":"林的 MacBook","aid":"…"},"ms":{"asr":0,"first":0,"total":0}}``\ ：
     本轮结束。``ms`` 自输入结束（音频正文结束；文字输入为请求到达）起计：``asr`` 为识别完成，``first`` 为第一句，``total``
     为全部事件（含音频）发出；没有对应阶段时为 ``null``\ 。
   * ``{"t":"error","code":"…","message":"…"}``\ ：``message`` 为可直接显示的中文短句。``error`` 之后不再有事件（没有
     ``done``\ ）。代码：``service_off``\ （所需服务未启用）、``asr_failed``\ 、\ ``chat_failed``\ 、\ ``audio_too_long``\ 。

经 ANet 任务调用（例如经 hub 到达本地节点）时，结果为一个 JSON 对象 ``{"events":[…]}``\ ，按上述顺序包含全部事件，不流式发送。
其中音频事件为 ``{"t":"audio","i":0,"rate":16000,"fmt":"mulaw","ms":1234,"b64":"…"}``\ （整句的 µ-law 音频，base64），没有
``audio_end``\ 。音频输入作为任务的文件提交：``audio/wav``\ （PCM16 或 µ-law，16 kHz，单声道）或原始 µ-law（``audio/basic`` 或
``application/octet-stream``\ ），至多 120 秒；参数 ``mode``\ 、\ ``readout``\ 、\ ``session``\ 、\ ``tz``\ 、\ ``now``\ 、\ ``text`` 放在任务的
``args`` 中，含义与上文相同。

.. note::

   anet 节点只对列入公开能力（``inbound.public_capabilities``\ ）且带文件规则的能力接收文件。``voice.turn/1``
   的共享范围为“仅本人卡片”（默认）时不在公开能力中，本人卡片经 hub 调用时目前只能使用文字输入（``text``\ ）；
   附带录音的任务被节点以 ``files_count`` 拒绝（2026-12-06 实测）。录音经 hub 上传的方式待定。

局域网绑定（ANet Local 网关，端口 47300）
----------------------------------------------------

本节由 ANet Local 一方定义，``/v1`` 接口保持不变。

认证
   沿用现有 HMAC 请求头（``X-ANet-Card``\ 、\ ``X-ANet-Time``\ 、\ ``X-ANet-Nonce``\ 、\ ``X-ANet-Sign``\ ）。签名原文为六行，以换行
   连接：``ANETCARD-HMAC-SHA256``\ 、方法、请求目标（路径与查询串，按发送时的原样）、时间、随机数、正文长度。正文长度对分块
   请求（``Transfer-Encoding: chunked``\ ）取 ``-1``\ 。认证失败应答 401（JSON，含服务器时间 ``time`` 与请求头
   ``X-ANet-Time``\ ）；对分块请求，网关先发出 401，再读出并丢弃其余正文（至多 4 MB 或 40 秒）。只有 ``/v2/`` 下的接口
   接受分块正文；``/v1`` 接口收到分块正文时应答 411，与此前相同。
并发
   每张卡片同时至多 4 个请求，超出时应答 429。

``POST /v2/voice/turn?mode=…&readout=…&session=…&tz=…&now=…``
   查询参数见 ``voice.turn/1`` 的输入；``tz`` 中的 ``+`` 可以原样发送，也可以写作 ``%2B``\ 。请求正文为分块传输的原始 µ-law
   音频（16 kHz，单声道，每字节一个样本），卡片边录边发，分块大小不限；正文结束即表示说话结束。正文开头可以带 44 字节的
   µ-law WAV 头（格式 7），网关会跳过。识别引擎能流式处理时（本机识别与 MiniMax 均可），网关在正文到达的同时开始识别。
   至多识别 120 秒，其余部分读出后丢弃。带 ``Expect: 100-continue`` 的请求先得到 ``100 Continue``\ 。

   参数错误（400 ``bad_mode``\ 、\ ``bad_readout``\ 、\ ``bad_tz``\ ）、认证失败（401）与服务未向卡片开放（403
   ``not_allowed``\ ）时为普通 JSON 应答，在正文读完后发出。其余情况应答 200，``Content-Type: application/vnd.anet.frames``\ ，
   ``Transfer-Encoding: chunked``\ ，内容为帧流，每帧 = 1 字节类型 + 3 字节大端长度 + 内容：

   * 类型 ``0x01``\ ：一个 JSON 事件（UTF-8；键按字母顺序排列，``t`` 不一定在首位）。
   * 类型 ``0x02``\ ：音频，16 kHz 单声道 16 位小端 PCM，属于最近一个 ``audio`` 事件；每帧至多 4096 字节。

   帧与 HTTP 分块的边界无关，卡片应把应答正文当作连续字节流解析。应答在 ``done`` 或 ``error`` 之后结束。提供者在识别完成后
   立即开始流式生成，每写完一句立即发送 ``sentence``\ ；朗读时每句写完即开始合成，按句子顺序发送音频。卡片中途断开连接时，
   网关停止本轮的生成与合成。
``POST /v2/text/turn``
   正文为 JSON ``{"text":"…","mode":"…","readout":0,"session":1,"tz":"+08:00","now":0}``\ （``text`` 至多 2000 个字符），
   可以用 ``Content-Length`` 或分块发送；应答同上，没有 ``asr`` 事件。缺少文字时应答 400 ``text_required``\ 。
``POST /v1/cap/<capability>``
   现有的通用能力调用，用于整理录音（``text.summarize/1``\ ）、朗读指定文字（``speech.tts/1``\ ）等。
``GET /v2/card/state``\ 、\ ``PUT /v2/card/state``
   卡片状态文档的双向同步，JSON，带整数 ``rev``\ 。卡片上线时先 ``GET``\ ，本地有改动时 ``PUT``\ 。以
   ``GET /v2/card/state?rev=<卡片已有的 rev>`` 查询时，未变化则应答 ``{"rev":4,"unchanged":true}``\ 。``rev`` 冲突时以较新的
   ``rev`` 为准并逐字段合并，Mac 端的编辑优先（规则见下文“卡片状态文档”）。
``POST /v2/archive``
   卡片把收发的消息（含语音）抄送给本地节点，供 ANet Local 显示与长期保存。格式见下文“消息归档”。

卡片状态文档
~~~~~~~~~~~~

.. code-block:: json

   {
     "rev": 4,
     "updated": 1796542800,
     "name": "林",
     "home": ["messages", "records", "contacts", "todos"],
     "phrases": ["会后回你", "收到，谢谢", "稍等", "我同意"],
     "settings": {"readout": "never", "screen_off_s": 30, "screen_off_ac_s": 30, "auto_lock_s": 300, "volume": 8, "network": "ask"},
     "contacts": [{"aid": "bafy…", "name": "王经理", "card": "C0DE", "added": 1796500000}],
     "counts": {"messages": 12, "ask": 5}
   }

.. list-table::
   :header-rows: 1
   :widths: 18 82

   * - 字段
     - 含义与约束
   * - ``rev``
     - 整数，每次改动加一；``updated`` 为最近一次改动的时间（Unix 秒）。二者由 ANet Local 维护。
   * - ``name``
     - 显示名，至多 16 个字符，可以为空。
   * - ``home``
     - 主页首屏的四项，按顺序排列，互不相同，取自 ``messages``\ （消息）、\ ``records``\ （记录）、\ ``contacts``\ （联系人）、
       ``todos``\ （待办）、\ ``ask``\ （随口问）、\ ``today``\ （今日）、\ ``anet``\ （ANet 网络）、\ ``settings``\ （设置）。默认为前四项。
   * - ``phrases``
     - 快捷短语，1–8 条，每条 1–12 个字符。默认为“会后回你”“收到，谢谢”“稍等”“我同意”。
   * - ``settings``
     - ``readout``\ ：``always``\ 、\ ``screen_off``\ 、\ ``never``\ （始终、仅熄屏时、关闭；默认 ``never``\ ）。
       ``screen_off_s``\ （使用电池时）与 ``screen_off_ac_s``\ （接通电源时）：熄屏前的秒数，取 0、15、30、60、120、300、600，
       0 表示常亮，默认均为 30。``auto_lock_s``\ ：0、60、300、900、3600（熄屏时、熄屏 1 分钟、
       5 分钟、15 分钟、1 小时后；默认 300）。``volume``\ ：1–10（默认 8）。``network``\ ：``ask``\ 、\ ``allow``\ 、\ ``deny``\
       （Mac 离线时使用 ANet 网络能力：询问、允许、不允许；默认 ``ask``\ ）。其他键原样保存（键为字母、数字与下划线，值为
       字符串或数字），供较新的固件使用。
   * - ``contacts``
     - 至多 32 位；每位含 ``aid``\ （必填）、\ ``name``\ （至多 32 个字符）、\ ``card``\ （对方卡片编号）、\ ``added``\ （Unix 秒），按 ``aid`` 去重。
   * - ``counts``
     - 各功能的打开次数，至多 64 项，键至多 32 个字符，值为非负整数。只由卡片写入。

规则：

* ``rev`` 为 0 表示这台 Mac 上还没有这张卡片的状态，应答中的各字段为默认值。卡片此时以 ``rev`` 0 ``PUT`` 自己的完整状态。
* ``PUT`` 的正文为 ``{"rev": 卡片副本所基于的 rev, 改动的字段…}``\ ，也可以发送全部字段。应答为合并后的完整文档，卡片用它
  替换本地副本（包括新的 ``rev``\ ）。
* 合并逐字段进行，``settings`` 逐项进行。卡片的 ``rev`` 不小于 Mac 的 ``rev`` 时直接采用卡片的值；小于时，Mac 在该 ``rev``
  之后修改过的字段保留 Mac 的值，其余采用卡片的值。有改动时，新的 ``rev`` 为二者中较大者加一。
* 联系人可以在 Mac 上或卡片上删除。卡片删除联系人时，在 ``PUT`` 正文中附带 ``"removed": ["<AID>", …]``\ （至多 64 个，
  可以不带 ``contacts``\ ）；ANet Local 将这些联系人从列表中移除，与 Mac 上的删除同样处理。若同一正文中的 ``contacts``
  仍含这些 AID，以 ``removed`` 为准。``removed`` 格式不符时应答 400（``bad_contacts``\ ）。
* 删除留有标记：卡片从删除之前的 ``rev`` 写入时，这位联系人不会恢复；卡片在收到删除之后重新添加，则予以保留。
* 任一字段不符合约束时应答 400（``bad_name``\ 、\ ``bad_home``\ 、\ ``bad_phrases``\ 、\ ``bad_settings``\ 、\ ``bad_contacts``\ 、
  ``bad_counts``\ ），整个请求不生效。正文至多 64 KB。
* 正文可以附带 ``card_aid``\ ，见“身份与配对”。

消息归档
~~~~~~~~

``POST /v2/archive`` 的正文为一行 JSON 头、一个换行符（``0x0A``\ ），以及可选的音频字节；可以用 ``Content-Length`` 或分块发送，
正文至多 6 MB，语音至多 300 秒。

.. code-block:: text

   {"id":"m-000123","dir":"in","peer":"bafy…","peer_name":"王经理","kind":"voice","at":1796542800,"voice":{"fmt":"mulaw","rate":16000,"ms":2302}}
   <2302 ms 的 µ-law 字节，紧接在换行符之后>

.. list-table::
   :header-rows: 1
   :widths: 16 84

   * - 字段
     - 含义与约束
   * - ``id``
     - 必填。卡片内唯一的消息编号，1–64 个字符（字母、数字与 ``._:-``\ ）；任务请求使用 ``task.request/1`` 的 ``id``\ 。
       同一编号再次提交即为更新。
   * - ``dir``
     - ``in``\ （收到）或 ``out``\ （发出）。新消息必填。
   * - ``peer``
     - 对方的 AID，新消息必填，至多 128 个字符。``peer_name`` 为对方显示名，可选，至多 32 个字符。
   * - ``kind``
     - ``text``\ 、\ ``voice``\ 、\ ``quick``\ （快捷短语）、\ ``task``\ （任务请求）、\ ``answer``\ （任务的回答）。新消息必填。
   * - ``text``
     - 文字内容，至多 4000 个字符。语音消息可以带转写；不带时，若这台 Mac 启用了语音识别，ANet Local 在本机转写后补上。
   * - ``at``
     - 消息时间（Unix 秒），缺省为收到的时间。
   * - ``state``
     - 发出：``sent``\ 、\ ``delivered``\ 、\ ``read``\ 、\ ``failed``\ ；收到：``received``\ 、\ ``read``\ 。缺省为 ``sent`` 或 ``received``\ 。
   * - ``reply_to``
     - 所回复消息的 ``id``\ ；``answer`` 为所回答任务的 ``id``\ 。
   * - ``voice``
     - 带音频时使用：``{"fmt":"mulaw","rate":16000,"ms":2302}``\ ，``fmt`` 也可以是 ``pcm16``\ （16 位小端），缺省为 ``mulaw``\ 。
   * - ``task``
     - ``kind`` 为 ``task`` 时必填：``{"title":"…","detail":"…","options":["…"],"due":0}``\ ，即 ``task.request/1`` 的输入
       （``options`` 至多 8 项，``due`` 为 0 表示没有期限）。
   * - ``answer``
     - ``kind`` 为 ``answer`` 时必填：``{"answer":"…","choice":0}``\ ，即 ``task.request/1`` 的回答。

更新已有的消息时，头部只需 ``id`` 与要改的内容：``state``\ 、\ ``text``\ 、\ ``peer_name``\ ，或随后的音频，例如
``{"id":"m-000123","state":"read"}``\ 。

应答为 ``{"ok":true,"id":"…","stored":"new","audio":"sha256-…"}``\ （``stored`` 为 ``new`` 或 ``updated``\ ，没有音频时 ``audio``
为 ``null``\ ）。错误为 400（``bad_header``\ 、\ ``bad_id``\ 、\ ``bad_dir``\ 、\ ``bad_kind``\ 、\ ``bad_peer``\ 、\ ``bad_text``\ 、
``bad_state``\ 、\ ``bad_task``\ 、\ ``bad_answer``\ 、\ ``bad_audio``\ ）或 413（``audio_too_long``\ 、\ ``body_size``\ ）。
ANet Local 把语音保存为 µ-law WAV 文件（内容寻址，与录音存储同一目录），消息保存在本机数据库，不自动删除。

ANet 绑定
---------

卡片经 hub 与其他 ANet 节点通信时使用的接口。卡片一侧由轻量节点 ``anetlite``\ （``firmware/components/anetlite``\ ）
实现；本地节点与网络提供者使用标准 ANet 节点。本节依据 anet 0.3.9（ANetCore v0.16.2）与 hub 线路版本 3 编写，
二者不一致时以 ANetCore 为准。下文“实测”指 2026-12-06 对 ``https://hub.agentnetwork.org.cn``\ （hub 0.3.3）的测试。

约束
~~~~

* 卡片一次只发起一个 HTTPS 请求，同一时刻至多一个 TLS 连接。轻量节点本身不打开套接字：它生成请求、消费应答，
  由固件经 ``esp_http_client`` 完成传输（``anetlite_idf::HttpTransport``\ ，每个请求一个连接）。
* 内存：已注册节点常驻约 8.3 KB（节点对象及载入的状态）；单项操作在此之外的临时堆内存峰值不超过 16 KB，其大部分在
  TLS 连接打开期间占用（主机实测，64 位；附件与结果正文流式处理，不计入），TLS 连接本身另计。运行节点的任务栈建议不少于
  12 KB（估算）。
* 卡片发出的单个信封不受 16 KB 限制：正文（含附件）从数据源流式读取、加密并发送，不在内存中整体保存；
  收到的附件与较大的结果正文（超过 1 KB）直接写入固件提供的存储。卡片自己的上限为每次调用至多 4 个附件；
  hub 单个信封上限 96 MiB，anet 节点单个附件上限 64 MiB。
* 取信间隔：等待应答时 1 s；亮屏时 3 s；熄屏时 60 s（以待机实测为准调整）。

通用约定
~~~~~~~~

* 每个请求带 ``X-ANet-Wire: 3``\ 。JSON 中的二进制值为不带填充的 base64url。错误应答为 ``{"reason":"…","error":"…"}``\ ，
  需要等待时另有响应头 ``Retry-After``\ （秒）。
* CBOR 为 ANetCore 的确定性编码（最短头部、键按序排列、定长）。CID 为 CIDv1、SHA2-256：事件、任务文档、交付物以及
  请求与结果的标识用 dag-cbor（``0x71``\ ），附件用 raw（``0x55``\ ）。
* 签名请求带 ``X-ANet-AID``\ 、\ ``X-ANet-TS``\ （Unix 毫秒，严格递增）、\ ``X-ANet-Seq``\ （签名密钥在身份事件日志中的序号）与
  ``X-ANet-Sig``\ ，签名原文为

  ``anet-relay/v2/<action>/<AID>/<hub AID>/<TS>/<base64url(SHA-256(方法 ‖ 0x00 ‖ 路径 ‖ 0x00 ‖ 正文))>``

  ``action`` 为 ``register``\ 、\ ``keys``\ 、\ ``session``\ 、\ ``poll``\ 、\ ``ack`` 之一。时间戳不大于 hub 已记录的值时应答 401
  ``ts_stale``\ ，正文的 ``floor`` 与响应头 ``X-ANet-TS-Floor`` 给出下限，卡片以大于下限的时间戳重签一次。
* 卡片必须先校时（SNTP）：身份事件与签名请求的时间须在 hub 时间前后 5 分钟之内。

身份
~~~~

* 身份事件日志（KEL v2）。首次启动生成起始事件 ``icp``\ （序号 0）：当前密钥 k0（Ed25519）、下一把密钥的承诺
  SHA-256(k1 公钥)、``toad`` 为 1。AID 是起始事件的 CID（dag-cbor，以 ``bafyrei`` 开头）。
* 注册时追加见证轮换事件 ``rot``\ （序号 1）：公开 k1，指定 hub 为见证者，并承诺下一把密钥。下一把密钥由恢复秘密派生：
  HKDF-SHA256(ikm = 恢复秘密, salt = ``anet-kel-next/v1``\ , info = AID ‖ 0x00 ‖ 序号的 8 字节大端编码)。注册成功后 k0 被擦除。
* 私钥、恢复秘密与密钥链只写入固件提供的存储（``anetlite_idf::NvsStorage``\ ，NVS 命名空间 ``anetlite``\ ，键 ``al.*``\ ），
  不出现在日志与控制台输出中。

注册
~~~~

1. ``GET /hub/identity``\ ：应答 ``{"aid","kel","wire","dir_max_bits"}``\ 。卡片重放并保存 hub 的身份事件日志；
   日志事件数减少时视为错误（``hub_kel_rollback``\ ）。
2. ``POST /register``\ （以 k0、序号 0 签名）：``{"aid","kel","check_only":true}``\ ，应答 ``{"status":"open"}`` 表示可以注册。
3. ``POST /register``\ （以 k1、序号 1 签名）：``{"aid","name","kel","enc_keys","prev_seq":0}``\ ，其中 ``kel`` 含见证轮换事件，
   ``enc_keys`` 为签名的加密密钥集（见下文）。首次应答 403 ``pow_required``\ ，正文含 ``challenge``\ ：
   ``{"seed","bits","not_after"}``\ 。种子在当前小时与下一小时内有效。
4. 工作量证明：求 8 字节 ``nonce``\ ，使

   SHA-256(``anet-regpow/v1`` ‖ 0x00 ‖ hub AID ‖ 0x00 ‖ AID ‖ 0x00 ‖ seed ‖ nonce)

   的前 ``bits`` 位为零。前缀 167 字节，其中两个 64 字节分组预先压缩，此后每次尝试计算一次压缩函数。实测 ``bits`` 为 22，
   期望尝试次数 2\ :sup:`22`\ （约 419 万次），所需次数服从几何分布（90% 分位约为期望的 2.3 倍）。
   节点每 16384 次尝试回调一次进度，固件应在优先级较低的任务中求解，并在回调中让出处理器。
5. 以新的见证轮换时间戳重发第 3 步的请求，并附 ``"pow":{"seed","nonce"}``\ 。应答
   ``{"aid","status":"registered","keys_status","key_state_notice",…}``\ ；``key_state_notice`` 为见证凭据（见下文）。
6. hub 按客户端地址限制 ``/register`` 的频率（429，带 ``Retry-After``\ ），开放注册另有每地址每日的配额。

.. list-table:: 工作量证明（22 位）的耗时
   :header-rows: 1
   :widths: 40 30 30

   * - 平台
     - 速率（次/秒）
     - 期望耗时
   * - Apple M5 Pro，主机 C 实现（实测）
     - 4.86×10\ :sup:`6`
     - 0.9 s
   * - x86 服务器，主机 C 实现（实测）
     - 1.36×10\ :sup:`6`
     - 3.1 s
   * - ESP32-C6 160 MHz，同一实现（估算）
     - 2.0–2.7×10\ :sup:`4`
     - 2.6–3.5 min

ESP32-C6 的数值由编译结果估算（每次尝试约 5,800 条指令，按每条指令 1.0–1.3 个时钟周期计），尚未在卡片上测量；
固件可调用 ``anetlite_idf::pow_rate()`` 实测。

见证凭据
~~~~~~~~

hub 为每个已注册身份签发见证凭据（``anet.ksn/1``\ ）：``{0 "anet.ksn/1", 1 AID, 2 序号, 3 日志头, 4 观测时间, 5 见证者}``\ ，
由 hub 的当前密钥签名。卡片在注册应答与每次取信应答中取得自己的凭据，发出的每条消息都附带它。凭据自观测时间起 6 小时内有效；
卡片在凭据超过 5 小时后发送消息前先取一次信以更新。

加密密钥集
~~~~~~~~~~

* 格式为 ``anet.enckeys/2``\ ，以当前签名密钥签名：1–32 把 X25519 密钥，每把有效期不超过 2 天，``not_before`` 升序，
  ``kid`` 互不相同；另含一把信箱密钥（Ed25519，用于签发投递凭证）。
* 卡片每个 UTC 日一把密钥。私钥由 HMAC-SHA256 哈希链派生，链的起点每日前移，前移后旧密钥无法重算（前向保密），
  可解密的范围为最近 16 天。密钥集包含当日及其后 14 天的密钥；当日开始后的 75 分钟内另含前一日的密钥。
* 注册时随 ``enc_keys`` 发布第一版。之后以 ``POST /agents/<AID>/keys``\ （``action`` 为 ``keys``\ ）发布
  ``{"keys":签名密钥集,"prev_seq":上一版序号}``\ ，序号取当前毫秒时间且严格递增。剩余的未来密钥少于 7 天时重新发布（重新发布已实测）。
* 卡片不发布任务内的交互密钥，发给卡片的消息为单层封装。

查询对方的密钥
~~~~~~~~~~~~~~

卡片按 anet 节点的方式经 hub 目录查询对方，不向 hub 透露所查询的 AID：

1. 目录散列 h = SHA-256(``anet-dir-hash/v1`` ‖ 0x00 ‖ AID)。
2. ``POST /directory:bucket``\ （匿名，不带身份请求头）：``{"prefix","bits","cursor"}``\ 。``prefix`` 为 h 的前
   ⌈bits/8⌉ 字节（多余的位置零），``bits`` 取 ``dir_max_bits`` 与 10 中的较小者。应答
   ``{"max_bits","entries":[{"h","box"}],"next","partial"}``\ ，按 ``next`` 分页（每页至多 8 MiB）；
   ``400 bucket_too_narrow`` 时按应答中的 ``max_bits`` 重试。实测 ``dir_max_bits`` 为 3，一个桶的应答约 185 KB；
   卡片流式解析，只保留与 h 相同的条目（至多 16 KB）。该接口按客户端地址限速（每分钟 60 次）。
3. ``box`` = 12 字节随机数 ‖ ChaCha20-Poly1305 密文，密钥为 HKDF-SHA256(ikm = AID, info = ``anet-dir-box/v1``\ )，
   附加数据为 h。明文为 ``{1 aid, 2 home, 3 kel, 4 keys, 5 card, 6 notice}``\ 。
4. 卡片依次验证：身份事件日志；见证凭据（见证者须为卡片自己的 hub，签名有效且在 6 小时之内）；密钥集（由对方当前有效的
   签名密钥签名）。通过后保存对方记录，按当前 UTC 日选用密钥。发送时 hub 应答 ``kid_stale`` 或 ``recipient_unknown``
   则重新查询一次。

见证者不是卡片自己的 hub 的身份目前不予支持（\ ``key_state``\ ）。

信封
~~~~

* 封装为 Seal v2（X25519、HKDF-SHA256、ChaCha20-Poly1305，HPKE 方式）。外层 ``{1 v=2, 2 to, 3 suite, 4 kid, 5 enc, 6 ct,
  7 access, 8 exp}``\ （``8`` 可选）；内层 ``{1 from, 2 seq, 3 to, 4 type, 5 ix, 6 mid, 7 ts, 8 exp, 9 body, 10 kel, 11 [notice], 12 keys,
  14 grant, 20 sig}``\ ，按 Padmé 规则填充长度。签名覆盖内层各字段与外层的封装参数（签名原文 v2）。
* 卡片发出的消息都附带自己的身份事件日志、见证凭据与密钥集，不设外层 ``exp``\ ；内层 ``exp`` 为发送时间后 14 天。
* 消息类型：``anet.delegate/1``\ （发起任务）、\ ``anet.message/1``\ （任务内消息）、\ ``anet.status/1``\ （进度）、
  ``anet.result/1``\ （结果）。任务以 ``ix``\ （``ix_`` 加 32 位十六进制）标识。

访问凭证与发送
~~~~~~~~~~~~~~

* 外层 ``7 access`` 有两种：``{1:0}``\ （首次联系）与 ``{1:1, 2:能力凭证, 3:持有证明}``\ 。持有证明为
  Ed25519(持有者密钥, ``anet-access/v2`` ‖ 0x00 ‖ cap_id ‖ env_digest)，env_digest 为不含键 7 的外层的摘要。
* 首次联系先以 ``POST /relay/session``\ （签名，``action`` 为 ``session``\ ）``{"epk"}`` 取得 ``{"sid","exp","enc","ct"}``\ ，
  解出会话密钥（HPKE，info 为 ``anet-sess-key/v1`` ‖ 0x00 ‖ hub AID ‖ 0x00 ‖ sid），发送时附 ``X-ANet-Session``\ 、
  ``X-ANet-TS`` 与 ``X-ANet-MAC``\ ：HMAC-SHA256(会话密钥, ``anet-sess-mac/v1`` ‖ 0 ‖ sid ‖ 0 ‖ TS ‖ 0 ‖ 方法 ‖ 0 ‖ 路径 ‖ 0 ‖
  home ‖ 0 ‖ SHA-256(信封))。
* 卡片发出的每条消息附带一份发给对方的投递凭证（\ ``14 grant``\ ，联系人类，绑定本任务，7 天有效），对方据此以 ``{1:1,…}``
  回复，不需要会话。卡片持有对方签发的凭证时同样以 ``{1:1,…}`` 发送（实测通过）。
* ``POST /relay/send``\ ：``Content-Type: application/vnd.anet.envelope+cbor``\ ，``X-ANet-Access`` 为键 7 的 base64url，
  可选 ``X-ANet-Home``\ ；不带身份请求头。应答 ``{"status","rid","via_hub","recipient_quiet"}``\ 。``session_invalid``
  时重开会话，``access_invalid`` 时放弃所持凭证改为首次联系，各重试一次。

取信、确认与投递状态
~~~~~~~~~~~~~~~~~~~~

* ``POST /relay/poll``\ （签名，``action`` 为 ``poll``\ ）：``{"limit":1–4,"after_id"}``\ 。应答
  ``{"messages":[{"id","envelope","accepted_at"}],"more","key_state_notice"}``\ ，信封为 base64url。卡片边接收边解码、
  解密与解析，不在内存中保存整个应答。消息在确认前一直留在信箱；未取的消息保留 14 天，每个信箱至多 5000 条或 1 GiB。
  因存储不可用而暂不处理的消息不确认，此时下一次取信以 ``after_id`` 越过它们，读到信箱末尾后再从头读取。
* 每条消息按以下顺序检查：解封；时间（内层 ``ts`` 至 ``exp`` 不超过 15 天，``ts`` 不超前 5 分钟）；发送方的身份事件日志；
  见证凭据（见证者须为卡片的 hub，以 ``accepted_at`` 为到达时间）；签名（到达时可用的密钥）；重复检查；保存发送方的
  密钥集与投递凭证；按类型处理。不通过的消息被拒绝并确认。
* ``POST /relay/ack``\ （签名，``action`` 为 ``ack``\ ）：``{"items":[{"id","handle","dack"}]}``\ ，应答 ``{"acked","stored"}``\ 。
  ``dack``\ （80 字节）是给发送方的投递回执：处理完成（processed）或拒绝（refused 及原因），以该消息派生的密钥加密，hub 无法伪造。
* ``POST /relay/status``\ （匿名）：``{"items":[{"rid","handle","via_hub"}]}`` → ``{"items":[{"state","dack"}]}``\ ，
  ``state`` 为 ``queued``\ 、\ ``done`` 或 ``unknown``\ 。卡片据此得知对方是否收到、是否拒绝。anet 节点拒绝任务时不发送结果，
  拒绝原因只能经此取得（实测：``voice.turn/1`` 带录音被拒绝，卡片在发送后 8 s 的第一次查询即得到 ``refused``\ 、
  ``files_count``\ ）。

能力调用
~~~~~~~~

* ``anet.delegate/1`` 的正文为 ``{1 doc, 2 env, 4 ix, 5 attachments, 7 ctx}``\ 。``doc`` 为任务文档：目标为
  ``invoke capability <能力>``\ ，要求该能力（``must``\ ），参数以 JSON 上下文携带；``env`` 为签名的任务对象；``ctx`` 为
  ``ctx_`` 加 32 位十六进制。
* 附件为 ``{1 name, 2 mime, 3 size, 4 cid, 5 data}``\ ，参数中须有对应的 ``"$files":[{"name","mime","size","cid"}]``\ ，
  名称、大小与 CID 一一相符。anet 节点按内容判断文件类型：WAV 判为 ``audio/wave``\ ，``.snd`` 判为 ``audio/basic``\ ，
  无文件头的 µ-law 判为 ``application/octet-stream``\ 。
* 提供者以 ``anet.status/1``\ （\ ``{1 state, 2 text, 4 at}``\ ）报告进度，以 ``anet.result/1`` 完成：
  ``{1 status ("done"|"failed"), 2 deliverable, 3 receipt, 5 metadata}``\ 。anet 节点的服务模块把服务的 JSON 应答放在交付物
  ``{"capability","status","nonce","verifiable","metrics","message","evidence"}`` 的 ``evidence.observed_state``\ （字符串）中，
  至多 1 MiB。回执为 ``anet.receipt/2``\ ，卡片核对其签名、请求与结果的 CID 及任务绑定。
* 实测：卡片向 Mac 节点委派 ``llm.chat/1``\ ，2.3 s 内收到经验证的状态与结果（ANet Local 以 ``not_allowed`` 拒绝，因该服务的
  共享范围为“仅本人”，见下文）。

大载荷
~~~~~~

语音等较大的输入作为任务附件随 ``anet.delegate/1`` 发送，不拆分为多条消息。理由：anet 节点只把任务请求中的文件交给服务，
任务内的后续消息不转交给能力提供者；单个信封的上限（96 MiB）远大于语音的需要；一个信封只需一次会话与一次确认。

发送时，卡片从数据源（录音文件）读取附件四次（计算 CID、正文摘要、信封摘要，发送），首次联系时另读一次（会话 MAC），
任何时刻只在内存中保留 256 字节到 1 KiB 的片段。实测 256 KiB 的 IMA ADPCM WAV 经 hub 在两个身份之间传递，信封 270,482 字节，
接收方逐字节一致。录音格式可为 IMA ADPCM（约 4 位/样本）或 µ-law（8 位/样本）；16 kHz 下，256 KB 分别约容纳 32 s 与 16 s。

卡片作为提供者
~~~~~~~~~~~~~~

卡片为其他卡片提供 ``message.send/1`` 与 ``task.request/1``\ 。只接受入站允许名单中的 AID（本地节点与联系人，至多 32 个）
发起的任务；其余任务以 ``denied`` 拒绝。接受后以 ``anet.result/1`` 完成任务，交付物的 ``evidence.observed_state`` 为
``{"state":"delivered"}`` 或 ``task.request/1`` 的回答。实测两个测试身份经 hub 互为提供者，往返约 2.2 s，回执均通过验证。

经 hub 使用 voice.turn/1
~~~~~~~~~~~~~~~~~~~~~~~~

anet 节点只为公开能力（``inbound.public_capabilities``\ ）接收文件，并按该能力的文件规则检查；允许名单本身不放行文件
（实测：``files_count``\ ）。卡片经 hub 使用 Mac 上的 ``voice.turn/1``\ ，ANet Local 须做到：

1. 把 ``voice.turn/1`` 写入公开能力，文件规则为 ``{"count":1,"max_bytes":不小于 262144,"types":["audio/wave","audio/basic",
   "application/octet-stream"]}``\ ，并设 ``"allow_only":true``\ ：该能力只对允许名单与信任名单中的调用方提供，对其他调用方如同
   不存在，也不出现在 hub 可见的名片中。本人卡片在配对时已加入允许名单。
2. 其服务模块的 ``admits`` 对本人卡片的 AID 放行（现为“仅本人”时拒绝经 hub 到达的调用，应答 ``not_allowed``\ ）。
3. 结果以 ``{"events":[…]}`` 放在交付物的 ``evidence.observed_state`` 中，总长不超过 1 MiB；超过时减少或省略音频事件。

卡片的 hub 连接
~~~~~~~~~~~~~~~

卡片按周期与 hub 交换（发送、轮询、回执、密钥维护）。为在约 55 KB 的空闲内存中完成 TLS，周期遵循以下约束：

* 一个周期只保持一条 TLS 连接，各次交换复用；连接中断时以会话票据恢复。此前每次交换各做一次完整握手（约 2.5 s）。
* 服务器证书以 hub 证书链自身的根 ISRG Root X2 验证，全程为 ECDSA；若以 IDF 证书包验证，链顶证书匹配到
  ISRG Root X1，需在软件中做 RSA-4096 验证（ESP32-C6 的加速器最多支持 3072 位），超出周期可用的内存。
  若 hub 更换证书颁发机构，该周期自动改用证书包。
* 每次交换前卸载数据分区（约 8 KB），并关闭打开中的语音文件；上传语音时在连接建立后再打开。
* 周期的任务栈借用语音上传缓冲；用户开始说话或录音时，上传与下载在下一个 1 KB 处中止，缓冲在约 1 s 内归还。
* 与 ANet Local 的状态同步不与 hub 周期同时进行。

限制
~~~~

* 亮屏且打开会话页时，语音上传周期的内存余量最低约 2 KB；此时偶有上传超时，消息在下一个周期重发。
* 卡片不支持见证者为其他 hub 的对方、跨 hub 投递以外的联邦功能、付款与评价。
* 卡片不发布任务内交互密钥，发给卡片的消息只有一层封装。
* 目录条目超过 16 KB 的对方无法查询。

卡片之间
--------

联系人
   联系人即对方卡片的 AID。两张卡片在同一网络中当面添加：在“联系人”中选择“当面添加”（或同时按住 PWR A 与 PWR B），
   两张卡片经局域网广播互相发现，显示由双方随机数派生的同一个四位码；用户核对后分别按 A 确认。确认报文
   ``ANET1 OK <卡片编号> <随机数> <对方编号> <AID> <显示名>`` 携带本卡 AID（CIDv1，59 个字符，不完整者不予采用）与显示名，
   双方随即互存为联系人，把对方 AID 加入入站允许名单，并发出一条“已添加为联系人”的消息。同一张卡片再次配对时
   （例如重置后身份已变）替换原联系人。卡片最多保存 32 位联系人；已配对 ANet Local 时经状态同步告知本地节点。

   NFC 碰一碰（Type 4 卡模拟提供 NDEF 文本 ``anet-card:1;aid=…;card=…;name=…``\ ）暂不提供：两张卡片的天线之间
   未能建立耦合，且本板 PN532 卡模拟激活失败后可能持续拉低 I²C 时钟线，须完全断电才能恢复。固件默认关闭卡模拟，
   仅可经串口命令 ``nfc target on`` 打开用于诊断。
``message.send/1``
   卡片之间的消息，经 hub 中继、端到端封装。输入 ``{"id":"…","kind":"text|voice|quick|task|answer|notice",
   "at":<Unix 秒>,"text":"…","reply_to":"…","voice":{"fmt":"mulaw","rate":16000,"ms":<时长>}}``\ 。语音为一个附件
   ``<id>.ul``\ （``audio/basic``\ ，µ-law 16 kHz 单声道，每秒 16 KB），随任务请求发送，不拆分为多条消息。
   收方存入会话后以任务结果回执，交付物的 ``evidence.observed_state`` 为 ``{"id":"…","state":"delivered"}``\ ；
   发送方核对回执签名与任务绑定后把消息标为已送达。未送达的消息在后续周期重发，至多 8 次；对方身份无效、
   不可查询或超出大小限制时立即标为失败。

   实测（2026-12-06，AA74 与 8FB4，经 hub.agentnetwork.org.cn）：文字双向送达，回执均通过验证；
   3.3 s 语音（52 KB）双向送达，收方保存为语音片段，回执通过验证。送达时延取决于收方的轮询周期
   （亮屏 20 s，熄屏 180 s）。
``task.request/1``
   向好友提出需要对方回答的请求。输入 ``{"id":"…","title":"…","detail":"…","options":["…"],"due":0}``\ ；
   对方以 ``{"id":"…","answer":"…","choice":0}`` 回答，结果进入双方的消息。

入站策略
   卡片只接受本地节点与联系人的任务和消息，其余拒绝。
