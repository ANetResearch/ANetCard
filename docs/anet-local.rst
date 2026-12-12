ANet Local
==========

ANet Local 是运行在 MacBook 上的个人能力节点。0.3.0 起，它作为 ANet One 的后台核心随 ANet One 发布（系统中显示为
“ANet One Core”）：没有菜单栏图标、窗口与 Dock 图标，不出现在“应用程序”文件夹中，界面的全部功能由 ANet One 经
本机核心接口（:doc:`local-core-api`）提供。独立的菜单栏应用仍可构建，用于开发，不再分发给用户。它把个人配置的大模型、本机存储、
本机向量记忆、录音存储、意图识别小模型，以及对 MiniMax 等模型服务商的调用，打包为 ANet 上的标准能力，
用这台 Mac 的算力提供服务。默认只为用户自己配对的设备（ANet Card 与手机）服务；用户可以在应用中逐项选择，
把某项服务开放给指定的 ANet 用户，或开放给所有人。

ANet 的定位是网络基础设施：共性服务部署在云端节点（bmax、cmax、dmax、emax）上；与个人有关的服务
由用户自己的终端提供。首批面向 MacBook、ANet Card 与 iOS 的组合。卡片因此保持为轻终端（:doc:`services`），
ANet Local 同时承担卡片的接入网关（取代 :doc:`anet` 中的 ``anet_bridge``）。

.. contents:: 本章内容
   :local:
   :depth: 1

结构
----

.. code-block:: text

   ANet Card ──签名 HTTP──▶ ┌──────────── ANet Local（后台核心，一个进程）──────────────┐
   （局域网，47300）         │ 终端网关 ─▶ 本机能力（直接应答，不经过网络）             │
                            │    │                                                    │
                            │    └─▶ 其他能力：原样转发 ─▶ anet 守护进程 ─▶ ANet 网络 │
                            │ 能力主机（Unix 套接字）◀─ anet 守护进程 ◀─ 其他 ANet 用户 │
                            │ 本机引擎：意图模型、句向量、语音识别与合成、MLX 大模型    │
                            │ 存储：SQLite（设置、用量、记忆、录音索引）、内容寻址文件  │
                            └────────────────────────────────────────────────────────┘

* **终端网关**：监听局域网端口 47300，验证卡片与手机请求的签名（与 :doc:`anet` 相同的协议，卡片固件无需改动）。
  卡片按能力查询提供者时，网关把本机提供者 “ANet Local · <主机名>” 列在首位；卡片向本机发出的能力调用由网关
  直接执行，并以标准 A2A 任务应答（工件 ``anet.result``，``evidence.observed_state`` 为结果）。
  其他请求原样转发到本机 anet 守护进程的回环 A2A 接口。
* **能力主机**：anet 守护进程的服务模块通过 Unix 套接字 ``~/.anet-local/run/anet-local.sock`` 调用本机能力，
  每次调用携带只有守护进程持有的令牌（``cap.token``，权限 600），以及经过验证的调用方 ``X-ANet-Caller``。
* **节点管理**：ANet Local 使用用户已安装的 ``anet``\ （``~/.local/bin/anet``），在需要时启动守护进程，
  并维护其配置中属于 ANet Local 的部分（见“共享”）。
* **界面**：后台核心没有界面，ANet One 经本机核心接口显示状态并执行操作（见“作为 ANet One 的核心”）。开发用的
  菜单栏应用中，菜单栏弹出面板（380 × 580）与设置窗口共用一套网页界面，由应用内置的 ``anetlocal://`` 协议提供，
  经脚本消息通道调用本机接口；没有监听端口，也不需要令牌。
* **本机核心接口**：同一接口也在 Unix 套接字 ``~/.anet-local/run/api.sock`` 上提供（后台模式中总是开启，仅本用户
  可连接），供 ANet One、脚本与运维工具使用。接口版本为 1.0，全部路由见 :doc:`local-core-api`\ 。

作为 ANet One 的核心
--------------------

0.3.0 起同一个应用包有两种运行方式：

.. list-table::
   :header-rows: 1
   :widths: 20 42 38

   * - 项目
     - 后台模式（分发）
     - 菜单栏模式（开发）
   * - 启动方式
     - ``ANetLocal --background`` 或环境变量 ``ANETLOCAL_BACKGROUND=1``\ ；登录时由 ANet One 的启动代理启动
     - 直接打开应用
   * - 界面
     - 无菜单栏图标、弹出面板、设置窗口与 Dock 图标（激活策略为 ``prohibited``\ ），不显示提示框或通知
     - 菜单栏图标、弹出面板与设置窗口
   * - 引擎、卡片网关、能力主机、Bonjour 与广播发现
     - 运行
     - 运行
   * - 本机核心接口
     - 总是开启
     - 按设置 ``app.apiSocket``
   * - 登录项
     - 从不注册，只能移除
     - 可在“通用”页设置
   * - ``GET /api/core``
     - ``mode`` 为 ``background``\ ，不列出功能 ``ui``
     - ``mode`` 为 ``menubar``

``--version`` 与 ``--help`` 输出后立即退出，不创建任何文件、套接字或端口；其他参数（例如 macOS 附加的 ``-psn_…``\ ）
交给 AppKit。

界面功能的接口对应
~~~~~~~~~~~~~~~~~~

菜单栏应用主动呈现界面的每一处，在后台模式中的处理：

.. list-table::
   :header-rows: 1
   :widths: 36 64

   * - 菜单栏应用的行为
     - 后台模式
   * - 新卡片请求配对时弹出面板，显示六位配对码与确认、拒绝按钮
     - ``GET /api/changes`` 在配对会话出现时应答；``GET /api/attention`` 列出 ``pairing_request``\ ，含配对码以及确认与
       拒绝两个动作（``POST /api/cards/pair/{session}``\ ）
   * - 概览页的“待处理事项”（配对请求、本地网络、节点、配置同步、网关、未就绪的服务）
     - ``GET /api/attention``\ ，代码与动作见 :doc:`local-core-api`
   * - “设备”页的本地网络提示与打开系统设置的按钮
     - ``GET /api/permissions`` 的 ``localNetwork``\ （状态、说明与 ``settingsURL``\ ）；由 ANet One 打开系统设置
   * - 首次启动时打开设置窗口的概览页
     - 不需要：首次使用的引导由 ANet One 负责
   * - 引擎无法启动时的提示框（例如数据库无法打开）
     - 写入日志与标准错误后以状态 1 退出；启动代理的 ``StandardErrorPath`` 保存这一说明，ANet One 按退出状态判断
   * - 右键菜单中的“设置…”与“退出”
     - ``POST /api/app/quit``\ ；设置由 ANet One 经接口修改
   * - 网页界面使用的应用操作：打开网页、在访达中显示、打开系统设置、复制到剪贴板、开关接口套接字
     - 不提供（404 ``no_such_action``\ ）：由 ANet One 自己执行，接口套接字总是开启
   * - “通用”页的登录时启动
     - 不提供：登录时由 ANet One 的启动代理启动；``GET``/``POST /api/app/login-item`` 只用于读取与移除旧登录项
   * - 系统的权限提示（本地网络）
     - 由 macOS 显示，名称为“ANet One Core”，后台模式无法也无须抑制；实测见下文“权限”

单一实例
~~~~~~~~

同一运行目录（``~/.anet-local/run``\ ）中只运行一个 ANet Local，无论以哪种方式、从哪个路径启动（应用的两种模式与
``anet-local-tool serve`` 遵守同一规则）。启动的进程在打开数据库、监听端口与创建套接字之前确认没有正在运行的实例：

1. 以 ``flock`` 独占锁定 ``anet-local.lock``\ （权限 600，描述符在执行子进程时关闭）。锁由内核持有，进程结束（包括
   崩溃）时自动释放，不会留下失效的锁。文件内容为持有者的 ``pid``\ 、\ ``version``\ 、\ ``mode``\ 、\ ``started`` 与
   ``executable``\ （JSON）。锁定失败时读取其中的进程号并确认该进程存在，再经 ``api.sock`` 读取 ``GET /api/core``\ 。
2. 0.3.0 之前的版本不使用锁，因此取得锁之后继续检查 ``api.sock``\ （``GET /api/core``\ ）、能力套接字 ``anet-local.sock``
   与网关端口（``127.0.0.1`` 上的 ``GET /healthz``\ ，应答须为 ``anet-local-gateway``\ ）。任何一处有进程应答即视为已有
   实例。检查一律发送完整的请求，读完应答后才关闭连接（原因见下文）。
3. 发现已有实例时，进程在日志与标准错误中写一行说明，例如
   ``another instance is running (found by lock, pid 8408, version 0.3.0, mode background); exiting without changes``\ ，
   删除自己刚创建的锁文件，以状态 0 退出；不替换套接字文件，不触碰端口与数据。

创建套接字时同样不会替换正在使用的套接字：路径上的套接字有进程应答时，启动失败（``socket_in_use``\ ），只有无人
监听的残留文件才被替换；停止时只删除仍属于本进程的套接字文件（按 inode 判断）。

背景：2026-12-11 经 SSH 启动的第二个副本替换了正在运行的应用的套接字文件，节点因此约四十分钟无法调用本机能力。
单元测试 ``testSecondStartLeavesARunningInstanceAlone`` 以 0.2.x 式的实例（不持锁，只有两个套接字与网关端口）重现这一
情形，依次启动构建出的 ``ANetLocal --background``\ 、以环境变量进入后台模式的 ``ANetLocal`` 与 ``anet-local-tool serve``\ ，
确认三者均以状态 0 退出，两个套接字的 inode 不变且仍由原实例应答，没有留下锁文件。

连接后立即断开的客户端：0.2.x 的 HTTP 服务在已断开的连接上写入“无应答”回复时收到 ``SIGPIPE``\ ，整个进程随之结束
（macOS 在对端已关闭的套接字上拒绝设置 ``SO_NOSIGPIPE``\ ，返回 ``EINVAL``\ ；在开发 Mac 上以独立的测试程序复现）。
0.3.0 在无法设置该选项时直接关闭连接，单元测试以 20 次连接后立即断开验证服务进程不受影响。**检查 0.2.x 实例是否在
运行时，不要只连接不发送**\ （例如 ``nc -z`` 或只做 ``connect``\ ），应发送完整请求并读完应答。

退出与交接
~~~~~~~~~~

``POST /api/app/quit`` 先应答（含 ``pid``\ ），约 0.2 秒后依次停止 Bonjour 广告与广播发现端口、本进程启动的本机大模型
服务、卡片网关端口、能力套接字与接口套接字，删除锁文件，以状态 0 退出。``SIGTERM``\ （``launchctl bootout`` 发送）、
``SIGINT`` 与 ``SIGHUP`` 引起同样的过程。ANet Local 从不自行重新启动（``{"relaunch": true}`` 被拒绝），是否再次启动由
宿主决定。另一个实例在原进程退出后即可启动。

ANet One 的启动代理宜设置 ``RunAtLoad`` 为真、\ ``KeepAlive`` 为 ``{"SuccessfulExit": false}``\ ：进程因错误退出时由
launchd 重新启动；经 ``quit`` 或 ``SIGTERM`` 退出、或因已有实例而退出（状态 0）时不重新启动。

登录时启动
~~~~~~~~~~

后台模式从不注册登录项，``POST /api/app/login-item {"enabled": true}`` 以 409 ``login_item_managed_by_host`` 拒绝。
独立安装（0.1.0 至 0.2.1）可能在“通用”页注册过 ``SMAppService.mainApp`` 登录项。登录项属于注册它的应用包：从新路径
运行的核心对 ``SMAppService.mainApp`` 报告 ``notFound``\ （实测），看不到独立安装的登录项。因此迁移时应在结束独立安装
之前，经它自己的接口读取并清除（0.2.x 已有 ``POST /api/app/login-item-state`` 与 ``POST /api/app/login-item {"enabled": false}``\ ）；
0.3.0 的 ``GET``/``POST /api/app/login-item`` 用于此后的复查与清除。

身份与数据
~~~~~~~~~~

内嵌的核心与独立安装使用同一包标识 ``cn.org.agentnetwork.anetlocal``\ 、同一数据目录、同一运行目录与套接字、同一
钥匙串服务名，迁移后卡片、手机、设置、用量、模型与密钥全部保留。``CFBundleDisplayName`` 为“ANet One Core”，
系统的权限提示与“系统设置”中显示这一名称；应用包在 ANet One 中的文件名暂为 ``ANet Local.app``\ 。

权限
~~~~

在开发 Mac（macOS 27.2.1）上，以 Developer ID 签名的 0.3.0 从新路径、以后台模式运行，与 ANet One 的做法相同，由图形
会话中的启动代理启动；数据目录、运行目录、端口（47391、47392）与钥匙串服务名均为临时的，正在运行的独立安装与
卡片不受影响。结果与 ANet One 应告知用户的内容：

.. list-table::
   :header-rows: 1
   :widths: 14 46 40

   * - 权限
     - 实测结果
     - ANet One 应告知用户的内容
   * - 本地网络
     - 启动后不到 0.1 s 即为“已允许”，没有系统提示：浏览结果中立即出现局域网中另一台主机的网关服务，2 s 内出现自己的
       广告。用户此前已允许同一包标识的独立安装（临时签名），授权随包标识沿用到新路径与新签名
     - 一般无需说明。``/api/permissions`` 报告 ``denied`` 时（例如在从未允许过的 Mac 上，或用户拒绝了系统提示），说明新卡片
       无法经局域网广播发现这台 Mac，请在“系统设置 > 隐私与安全性 > 本地网络”中打开“ANet One Core”，并以 ``settingsURL``
       打开该页
   * - 语音识别
     - TCC 授权为 ``notDetermined``\ ；ANet Local 从不请求这项授权，本机识别（SpeechAnalyzer）在此状态下照常工作：
       3.8 s 的合成语音 137 ms 识别完成，没有提示
     - 无需说明，也不要请求这项授权。``onDevice.installed`` 为假时，引导用户经 ``POST /api/engines/asr/install`` 安装识别模型
   * - 钥匙串
     - 首次启动把 ``secrets.json`` 中的密钥迁入登录钥匙串并删除该文件，没有提示；此后读取与删除也没有提示（条目由同一
       签名身份创建）。经 SSH 启动时钥匙串不可写（``SecItemAdd`` 返回 -25308，``errSecInteractionNotAllowed``\ ）：迁移推迟，
       密钥留在文件中照常可用，``/api/permissions`` 报告 ``keychain.state`` 为 ``locked``\ 、\ ``fileItems`` 为 1
     - 一般无需说明。只经图形会话中的启动代理启动核心；``keychain.state`` 不为 ``ok`` 或 ``fileItems`` 大于 0 时，说明密钥
       尚未迁入钥匙串及原因

从独立安装迁移
~~~~~~~~~~~~~~

ANet One 把独立安装（``/Applications/ANet Local.app``\ ，0.2.x）换成内嵌核心的步骤：

1. 读取独立安装的 ``GET /api/core``\ （0.2.x 的应答没有 ``mode``\ ）与 ``GET /api/settings``\ （``launchAtLogin``\ ），以完整
   请求访问其套接字，不要只连接不发送。
2. 备份 ``~/Library/Application Support/ANetLocal/secrets.json``\ （若存在；权限 600），作为回退之用。数据目录不需要移动。
3. ``launchAtLogin`` 为真时，经独立安装的接口 ``POST /api/app/login-item {"enabled": false}``\ 。
4. ``POST /api/app/quit``\ ；按包标识与路径（``NSRunningApplication``\ ）找到其进程，等待退出（至多 10 s），确认
   ``api.sock`` 与 ``anet-local.sock`` 已删除、47300 端口已释放。0.2.x 退出时同样删除套接字并关闭端口。
5. 把 ``/Applications/ANet Local.app`` 移出“应用程序”（例如移入备份目录），以免用户再次打开不带单实例检查的旧版本；
   不再把 ANet Local 复制到“应用程序”。
6. 写入并加载启动代理（``launchctl bootstrap gui/<uid>``\ ）：``ProgramArguments`` 为内嵌应用包中的
   ``Contents/MacOS/ANetLocal`` 与 ``--background``\ ，``RunAtLoad`` 为真，``KeepAlive`` 为 ``{"SuccessfulExit": false}``\ ，
   并设置 ``StandardErrorPath``\ 。按路径启动，不按包标识。
7. 等待 ``api.sock`` 出现，确认 ``GET /api/core`` 的 ``mode`` 为 ``background``\ 、\ ``app.path`` 为内嵌路径、
   ``app.signature`` 为 ``team``\ 。
8. 读取 ``GET /api/permissions``\ ：``keychain.state`` 为 ``ok`` 且 ``fileItems`` 为 0 表示密钥已迁入钥匙串；
   ``localNetwork.state`` 在 15 s 后仍为 ``denied`` 时提示用户。
9. 以 ``GET /api/cards``\ 、\ ``GET /api/services`` 与 ``GET /api/node`` 与第 1 步之前的状态对照，此后以
   ``GET /api/changes`` 的长轮询驱动界面。确认无误后删除第 2 步的备份。
10. 回退：``launchctl bootout`` 启动代理，放回 ``secrets.json`` 的备份与 ``/Applications/ANet Local.app``\ ，再打开独立安装。

能力
----

.. list-table::
   :header-rows: 1
   :widths: 18 26 30 26

   * - 服务
     - 能力
     - 引擎（按默认顺序）
     - 说明
   * - 语音对话
     - ``voice.turn/1``
     - 本机编排（使用下列识别、对话与合成服务当前的引擎）
     - 一轮语音对话：识别、意图判断、流式回答与逐句朗读；见“语音对话”
   * - 对话模型
     - ``llm.chat/1``
     - MiniMax、本机大模型（MLX）、OpenAI 兼容接口、ANet 网络
     - 文本任务也由此应答
   * - 摘要与待办
     - ``text.summarize/1``
     - MiniMax、本机大模型、OpenAI 兼容接口
     - 输出标题、摘要与至多三条待办
   * - 图像理解
     - ``vision.understand/1``
     - MiniMax、OpenAI 兼容接口
     - 图像以文件传入
   * - 语音识别
     - ``speech.asr/1``
     - 本机（Apple SpeechTranscriber）、MiniMax
     - WAV（PCM16 或 G.711 μ-law，16 kHz）；本机识别需 macOS 26
   * - 语音合成
     - ``speech.tts/1``
     - 本机（系统语音）、MiniMax
     - 16 kHz 单声道 PCM16
   * - 意图识别
     - ``intent.classify``
     - 本机模型、ANet 网络
     - 输出与网络服务一致：mode、p、probs、meaning
   * - 文本向量
     - ``text.embed/1``
     - 本机（NaturalLanguage 句向量，640 维）
     -
   * - 个人记忆
     - ``memory.write/1``、``memory.recall/1``
     - 本机
     - 只能在“仅本人设备”或“指定用户”范围内提供
   * - 录音存储
     - ``blob.put/1``、``blob.get/1``
     - 本机
     - 内容寻址（``sha256-<十六进制>``）；同上，不能公开

实测（MacBook Pro M5 Pro，macOS 27.2）：

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - 调用
     - 结果
   * - 卡片经 ANet Local 做意图识别
     - 卡片侧 312–530 ms（此前经网络为 1.4–2.4 s）；模型本身 2–40 ms
   * - 本机语音合成后再本机识别
     - 3.75 s 语音，合成 680 ms，识别 413 ms，文字一致
   * - 本机大模型（Qwen3 4B Instruct，4 bit）
     - 启动 3 s，常驻内存约 1.5 GB；55 个词元的回答约 3 s
   * - 个人记忆检索
     - 5–7 ms；三个问题的首条结果均正确

语音对话
--------

``voice.turn/1`` 把卡片的一轮语音对话整体交给 Mac：卡片上传录音，Mac 依次完成识别、意图判断、回答与合成，
卡片只负责采音、显示与播放。接口与事件格式见 :doc:`card-protocol` 的“能力契约：voice.turn/1”与“局域网绑定”。

* **识别**：使用“语音识别”服务的当前引擎。本机识别（SpeechTranscriber）与 MiniMax 都在录音上传的同时开始识别，
  录音结束后只需等待最后一段的结果。
* **意图判断**：提示词与解析逐字沿用卡片固件（``firmware/main/voice.cc`` 的 ``kRouterPrompt``\ 、\ ``Field``\ 、
  ``ParseDue``\ ），判断词的读取方式（至多 15 字节、忽略大小写）、字段长度上限与待办时间的换算均与卡片一致。
  时间按卡片提供的时区与时钟换算。
* **回答**：使用“对话模型”服务的当前引擎，以流式方式生成（MiniMax、MLX 与 OpenAI 兼容接口；引擎为 ANet 网络时
  整段返回）。模型写出判断词后立即发送 ``route`` 事件；每写完一句立即发送 ``sentence`` 事件。
* **朗读**：``readout=1`` 时，每句写完即交给“语音合成”服务的当前引擎，按句子顺序发送音频，第一句的音频不必等待
  整段回答。
* **对话历史**：按卡片保存，至多三问三答，5 分钟内有效；卡片的会话编号变化时清空。只保存在内存中。
* **权限**：卡片须获准使用“语音对话”服务（否则应答 403 ``not_allowed``\ ）；对话服务（录音输入时还有识别服务）
  的共享范围不能是“关闭”，否则以 ``service_off`` 结束本轮。
  每一轮记为一次“语音对话”用量，内部的识别、对话与合成另外各记一次。

经局域网调用时（``POST /v2/voice/turn``\ 、\ ``POST /v2/text/turn``\ ），事件与音频以帧流逐条发送；经 ANet
任务调用时（例如卡片离开局域网后经 hub 到达），结果为一个包含全部事件的 JSON 对象，音频为 base64 编码的 µ-law。
本人设备（卡片或手机）的 AID 经 hub 到达时，按这台设备的权限执行。

实测（2026-12-06，MacBook Pro M5 Pro，macOS 27.2；本机识别、本机大模型 Qwen3 4B Instruct、系统语音合成；
测试脚本在本机回环地址上按实时速率分块上传 µ-law 录音，五段 1.6–2.5 s 的中文问句轮流使用；时间自上传结束起计）：

.. list-table::
   :header-rows: 1
   :widths: 28 24 24 24

   * - 阶段
     - 朗读（12 轮）中位数
     - 朗读最大值
     - 不朗读（10 轮）中位数 / 最大值
   * - 识别完成（``asr``）
     - 174 ms
     - 497 ms
     - 171 ms / 211 ms
   * - 第一句（``sentence``）
     - 752 ms
     - 1751 ms
     - 562 ms / 1014 ms
   * - 第一帧音频
     - 1278 ms
     - 2106 ms
     - —
   * - 结束（``done``）
     - 1280 ms
     - 2106 ms
     - 562 ms / 1014 ms

第一句的中位数低于 1.5 s 的目标；最大值出现在回答较长的问题上。以上数据不含卡片与 Mac 之间的 Wi-Fi 传输。

意图识别小模型
--------------

本机模型由网络上的 ``intent.classify`` 服务蒸馏而来，因此输出类别与云端一致：

1. ``scripts/intent_corpus.py`` 生成 1050 句覆盖七类意图的中文语句（固定随机种子）。
2. ``anet-local-tool distill`` 经本机节点把每句交给网络服务（在 cmax、bmax、dmax 之间轮换），记录完整的概率分布。
3. ``anet-local-tool train`` 以教师概率为软目标训练 softmax 回归。输入特征为系统句向量（640 维）
   与字符一元、二元组的哈希计数（1024 维，FNV-1a），二者分别归一化后拼接。

留出集（20%，按教师标签分层）上与教师的一致率为 91.4%。不一致主要集中在“回复”类语句：
教师本身从不输出 ``reply``，对这类语句的判断在提醒、对话与记录之间摇摆。模型文件
（``Resources/intent-model.json``，91 KB）随应用发布；用户也可以重新蒸馏，结果写入
``~/Library/Application Support/ANetLocal/models/``，优先于内置模型。

本机大模型
----------

“本机大模型”引擎在这台 Mac 上运行 Apple MLX：

* 运行环境：应用在 ``Application Support/ANetLocal/engines/mlx`` 中创建独立的 Python 环境并安装 ``mlx-lm``
  （默认从阿里云 PyPI 镜像安装）。
* 模型：默认 Qwen3 4B Instruct（4 bit，2.3 GB），可选 Qwen3 1.7B 与 Qwen3 8B。默认从 ModelScope 下载，
  支持断点续传，并按 ModelScope 公布的 SHA-256 逐个校验；失败时改用 Hugging Face 镜像。
* 运行：模型服务只监听 ``127.0.0.1:47320``，是 ANet Local 的子进程。应用记录其进程号，只按该进程号结束它；
  应用异常退出后，下次启动时核对该进程号确属本引擎，再将其结束。
* 按需启动：服务选择本机大模型而模型未运行时，第一次调用会先启动模型（数秒）。推理模型输出的
  ``<think>`` 段落不返回给调用方。
* 不做推理：发往本机回环地址的请求附带 ``"chat_template_kwargs": {"enable_thinking": false}``\ ，Qwen3 因此不再在
  回答之前生成推理段落。此前语音待办一轮需要 9–12 s，现在第一句约 0.65–1.07 s（见“验证”）。

共享
----

每项服务有一个共享范围：

.. list-table::
   :header-rows: 1
   :widths: 20 80

   * - 范围
     - 含义
   * - 仅本人设备
     - 默认。只有已与这台 Mac 配对的本人设备（ANet Card 与手机）可以调用；不在 ANet 上公开。0.2.1 之前称“仅本人卡片”，
       含义与设置值（``mine``\ ）不变。
   * - 指定用户
     - 另外允许授权对象中处于有效状态的 ANet 用户（按 AID）调用。能力以 ``allow_only`` 列入节点的公开能力，
       对方 AID 加入节点的允许名单。被允许的用户也可以向本节点发送消息。
   * - 所有人
     - 任何 ANet 用户都可以调用；能力出现在本节点的网络名片上。个人记忆与录音存储不能选择此范围。

授权对象（0.2.0 起取代“指定用户”名单）：每项服务有自己的授权对象列表，每条包括对方的 AID、备注、添加时间、
可选的到期时间、启用开关与可选的单独限频。停用或到期的授权立即失效（分别应答 403 ``not_allowed`` 与
``grant_expired``\ ），并在下次同步时从节点的允许名单中移除；ANet Local 每 30 秒检查一次是否有授权到期。
共享范围为“所有人”时，授权对象只用于为指定用户设置单独限频。0.1.0 保存的 ``peers`` 名单在读取时转为启用、
长期有效的授权，接口中的 ``peers`` 字段继续可读可写。

限频与配额：每项服务按调用方类别（本人设备、其他 ANet 用户）分别设置四项上限，0 表示不限。本人设备类别的设置键为
``card``\ （0.2.1 起同时适用于手机，保存的键不变）：

.. list-table::
   :header-rows: 1
   :widths: 34 22 22 22

   * - 上限
     - 字段
     - 本人设备（缺省）
     - 其他 ANet 用户（缺省）
   * - 每个调用方每分钟
     - ``perCallerPerMinute``
     - 不限
     - 6 次
   * - 每个调用方每 24 小时
     - ``perCallerPerDay``
     - 不限
     - 200 次
   * - 全部调用方每分钟
     - ``totalPerMinute``
     - 不限
     - 30 次
   * - 同时进行
     - ``concurrent``
     - 不限
     - 2 个

* 检查由能力主机、卡片网关与本机试用共用（``Services.admit``\ ，在 ``Services.call`` 中执行；卡片网关的
  ``/v2/voice/turn`` 与 ``/v2/text/turn`` 不经过 ``Services.call``\ ，直接调用同一检查）：先检查权限，再检查限频，
  然后才执行引擎。超限的调用应答 429 ``rate_limited``\ ，附 ``retry_after``\ （秒）；被拒绝与超限的调用都
  记入用量。本机调用（设置窗口与 ANet One 的试用）不受限频。
* 分钟窗口在内存中计数；24 小时配额由用量表统计，应用重启后不丢失。并发名额在调用结束（包括出错与取消）后释放。
* 授权对象的单独限频只给出需要改变的项，其余沿用该服务的“其他 ANet 用户”设置。
* 节点对公开能力另有每个调用方每分钟 30 次、同时 2 个的上限（``per_caller_per_min``\ 、\ ``per_caller_inflight``\ ），
  与此处的设置相互独立；放宽到这一上限以上时，节点先行限制。
* 每项服务按调用方的用量见“设置窗口”的服务页与接口 ``GET /api/services/{key}/usage``\ 。

实现要点：

* ANet Local 在节点配置的 ``modules.service`` 中一次性声明全部能力（首次启动时重启节点一次）；
  此后共享范围的变化通过控制接口 ``POST /inbound/policy`` 即时生效，不需要重启节点。
* 节点的允许名单对所有能力有效，因此能力主机对每次调用再按服务检查调用方：未获本服务授权的调用返回 403，
  并记入用量（结果为“拒绝”）。实测：只开放文本向量给另一节点后，该节点调用文本向量成功，调用个人记忆被拒绝。
* ANet Local 只移除它自己加入允许名单的 AID，用户此前手工允许的对象不受影响。
* 本人设备：配对时卡片或手机报告自己的 AID（``card_aid``\ ），ANet Local 把它加入节点的允许名单。设备离开局域网后经
  hub 调用这台 Mac 时，调用方 AID 属于已配对的设备，能力主机按这台设备的身份判断权限（与经局域网相同），用量记在
  这台设备名下。
* 节点只对列入公开能力的条目检查并接收文件。共享范围为“仅本人设备”的能力不在公开能力中，因此本人设备经 hub
  调用时只能传递参数，不能附带文件（节点应答 ``files_count``\ ）；语音对话的录音经 hub 上传需要另行处理，见
  :doc:`card-protocol`\ 。手机可以调用的服务见“手机”。
* 写入 ``~/.anet/config.json`` 前，ANet Local 检查除 ``modules`` 与 ``inbound`` 外的每一节在写入前后完全一致
  （包括数值与布尔类型），否则拒绝写入；保留首次修改前的副本（``config.json.anetlocal-backup``）与上一版本
  （``config.json.anetlocal-prev``）。节点在新配置下未能启动时，自动恢复上一版本并重新启动。

卡片配对
--------

新卡片不需要串口或手工输入密钥即可连接 ANet Local：

1. 在 ANet Local 中开始配对（窗口默认 3 分钟）。
2. 在卡片上同时按住 A 与 B 进入配对。卡片在 UDP 47211 上广播 ``ANET1 GW? <卡片编号>``；处于配对窗口的 Mac
   回复 ``ANET1 GW <端口> 1 <网关编号> <名称>``。已经设置过网关地址的卡片同时直接向该地址发起握手，
   因此在本地网络权限尚未允许时也能完成配对。
3. 卡片与 Mac 经 ``POST /v1/pair/hello`` 交换 X25519 公钥。双方各自计算六位代码：
   ``SHA-256("ANET-PAIR-SAS-V1" ‖ 卡片公钥 ‖ Mac 公钥 ‖ 共享密钥)`` 的前四字节按 10\ :sup:`6` 取余。
   中间人会使两边的代码不同。
4. 用户核对卡片与 Mac 上的代码一致后，在 Mac 上确认。卡片以
   ``HMAC(密钥, "ANET-PAIR-CONFIRM-V1\n" 会话)`` 证明自己持有派生密钥（``POST /v1/pair/confirm``）。
5. 请求密钥为 ``HKDF-SHA256(共享密钥, salt = 卡片公钥 ‖ Mac 公钥, info = "ANET-CARD-SECRET-V1")``，
   从不在网络上传输。卡片保存网关地址、密钥与网关编号。

卡片在 ``POST /v1/pair/hello`` 中附带自己的 AID（``card_aid``\ ，可选）。确认配对后，ANet Local 记录这一 AID，
并通过节点控制接口 ``POST /peers/allow`` 把它加入允许名单（``anet peers allow`` 需要在终端确认，不能由应用调用）；
加入的条目记录在 ANet Local 中。撤销这张卡片时，ANet Local 通过 ``POST /peers/remove`` 只移除自己加入的条目。
“设备”页显示每张卡片的 AID。

Mac 的地址变化后，卡片在调用失败时再次广播查询；Mac 对已配对的卡片即使不在配对窗口也会应答，
卡片只接受网关编号相同的应答，并更新地址。

实测：卡片 8FB4（已设置过网关地址）经直接握手完成配对，从进入配对到完成 0.5–2.6 s；派生密钥签名的调用随即成功。
广播发现需要用户在“系统设置 → 隐私与安全性 → 本地网络”中允许 ANet Local，允许之前 Mac 收不到卡片的广播查询。
配对窗口关闭时，卡片的直接握手得到 403，卡片保持原有设置，不显示错误。

手机
----

手机（ANetHi）是用户自己的设备，与卡片同属“本人设备”：限频类别相同（缺省不限），用量记在手机名下，可以调用含个人数据
的服务。0.2.1 起，已配对设备有类别（``card`` 或 ``phone``\ ），此前配对的卡片自动记为 ``card``\ 。

配对：

1. 在“设备”页的“手机配对”中创建配对码（可填写设备名称），窗口显示二维码与剩余时间（缺省 5 分钟，60 秒至 10 分钟）。
2. 手机扫描二维码，取得网关的地址与编号、这台 Mac 的节点 AID 与一次性口令，按 :doc:`card-protocol`\ “身份与配对”第 4 条
   完成握手：双方以口令证明各自的公钥，取代六位代码的核对，Mac 上不需要再次确认。
3. 配对码用掉后立即失效，界面显示“已配对”；手机出现在“已配对的设备”中，可以重命名与撤销。手机报告的 AID 加入节点的
   允许名单，撤销时移除。

配对码只保存在内存中，应用重启后作废；错误的证明累计五次后配对码自动撤销。接口见 :doc:`local-core-api` 的“配对码（手机）”。

0.3.2 起，这台 Mac 上运行 ANet Inbox（契约 1.1 或更高版本）时，同一个二维码另带 Inbox 的 AID、名称与契约版本。ANet Local
在确认配对之前把手机加入 Inbox 的设备组（拉取设备，契约 1.1），确认应答说明是否成功；认识这些字段的手机（ANetHi）随即
收养该 Inbox，只发送 ``hello`` 并取回消息，不再与 Inbox 单独配对。不认识这些字段的手机照旧完成配对。格式与手机端的
步骤见 :doc:`local-core-api` 的“同一配对码加入 ANet Inbox”。

ANet Inbox 设备组
-----------------

0.3.2 起，ANet Local 让这台 Mac 上 ANet Inbox 的设备组与这里配对的卡片和手机保持一致，ANet One 与其他智能体的进度、消息
和待确认请求因此能到达这些设备（设置 ``inbox.pairedDevices``\ ，缺省开启）：

* 配对、撤销、改名、设备报告新的 AID 与切换开关之后约 1 秒，以及每次启动后，ANet Local 经 Inbox 的本机接口
  （``GET /v1/status``\ 、\ ``POST /v1/devices``\ 、\ ``POST /v1/devices/remove``\ ）同步一次。Inbox 与 ANet Local 共用同一个
  anet 节点，因此不经 ``inbox.pair/1``\ 。
* 卡片以契约 1.0 与固件声明的特性加入：固件 0.6.0 起卡片在状态文档中声明 ``ask``\ 、\ ``quiet`` 与
  ``question.voice``\ （见 :doc:`card-protocol` 的“声明功能”），ANet Local 0.3.3 起记录该声明并据此登记；未声明的卡片
  按固件 0.5 以 ``ask`` 加入。声明变化后约 1 秒重新登记；Inbox 只保留它认识的特性（ANet Inbox 0.3.0 不认识 ``quiet`` 与
  ``question.voice``\ ），ANet Local 记录 Inbox 保留的部分，同一声明不重复发送。第一次加入时 Inbox 作为带智能体标志的
  联系人写入卡片的状态文档，卡片因此显示它的待确认请求；手机以拉取设备（契约 1.1）加入，此后由手机自己以 ``hello``
  声明特性。
* 只修改与移除 ANet Local 自己加入的设备；用户以其他方式加入 Inbox 的设备保持原样。可批准的最高风险从不提高。
* Inbox 未安装、未运行或仍为 0.1.0（契约 1.0）时设备组不变，日志中只记录一次，下一次变化或 Inbox 启动后重试；配对从不
  因此失败。状态见 ``GET /api/inbox/devices``\ ，规则见 :doc:`local-core-api` 的“设备组同步”。

手机可以调用的服务（0.2.1）：

.. list-table::
   :header-rows: 1
   :widths: 30 30 40

   * - 调用
     - 局域网（网关 ``/v1/cap/…``\ 、\ ``/v2/…``\ ）
     - 远程（手机以自己的 AID 经 hub 调用本机节点）
   * - 不带文件的能力：``llm.chat/1``\ 、\ ``text.summarize/1``\ 、\ ``speech.tts/1``\ 、\ ``intent.classify``\ 、
       ``text.embed/1``\ 、\ ``memory.write/1``\ 、\ ``memory.recall/1``\ 、\ ``blob.get/1``
     - 可以，服务开启即可
     - 可以，服务开启即可（“仅本人设备”范围也可以）。结果放在交付物中，至多 1 MiB：``speech.tts/1`` 的语音约 24 秒以内，
       ``blob.get/1`` 只返回约 700 KB 以内的文件
   * - 带文件的能力：``vision.understand/1``\ 、\ ``speech.asr/1``\ 、\ ``blob.put/1``
     - 可以（文件以 base64 放在 JSON 正文中，正文至多 64 MB）
     - 只在该服务的共享范围为“指定用户”或“所有人”时可以：节点只为公开能力接收文件；范围为“仅本人设备”时节点以
       ``files_count`` 拒绝。改为“指定用户”且不添加授权对象，即可只对本人设备开放带文件的远程调用
   * - 文字对话（``voice.turn/1``\ ，文字输入）
     - 可以，逐句流式应答（``/v2/text/turn``\ ）
     - 可以，一次返回全部事件，朗读音频为整句 µ-law
   * - 语音对话（``voice.turn/1``\ ，录音输入）
     - 可以，边录边传，逐句流式应答（``/v2/voice/turn``\ ）
     - 同带文件的能力：需要“语音对话”的范围为“指定用户”或“所有人”；整段录音作为一个文件上传（至多 120 秒）
   * - 卡片状态文档、消息归档、固件更新
     - 不适用（403 ``card_only``\ ）
     - 不适用

远程调用的前提：手机配对时提供了自己的 AID（未提供 AID 的手机只能在局域网内调用），这台 Mac 的节点已注册并运行，手机的
应用提供经 hub 的传输。远程路径与卡片完全相同：能力主机按调用方 AID 找到已配对的设备，按本人设备判断权限并记录用量；
卡片在这一路径上的行为已于 2026-12-06 实测（文字输入的 ``voice.turn/1`` 成功，附带录音的同类任务被节点以 ``files_count``
拒绝）。

手机端的实现是 Swift 包 ``ANetLocalClient``\ （``apps/anet-local-client``\ ，iOS 17 与 macOS 14 起，只依赖 Apple 的框架）：
解析配对码、完成握手并把密钥保存在钥匙串中；以 Bonjour（``_anet-gw._tcp``\ ，按 TXT ``id`` 识别）与配对码中的地址寻找网关，
网关不可达时改用应用提供的远程传输；为每项能力提供类型化的调用，语音与文字对话以 ``AsyncThrowingStream`` 逐个给出事件；
错误带有网关的代码（``not_allowed``\ 、\ ``grant_expired``\ 、\ ``rate_limited`` 与 ``retryAfter`` 等）。接入步骤与示例见该目录下的
``README.md``\ 。

设置窗口
--------

设置窗口属于开发用的菜单栏模式（后台模式没有窗口，其功能由 ANet One 经接口提供）。窗口默认 960 × 660，最小
820 × 560，位置与大小在下次打开时恢复；左侧为导航，右侧为当前页面；页面顶部显示标题、节点状态与在线设备数。
页面共八个，分为三组：

.. list-table::
   :header-rows: 1
   :widths: 14 86

   * - 页面
     - 内容
   * - 概览
     - 节点、卡片网关、已配对卡片与本机大模型的状态；最近 24 小时的调用；待处理事项（本地网络权限、节点未运行、
       引擎不可用等）。
   * - 设备
     - 卡片配对（开放配对与核对配对码）；手机配对（一次性配对码与二维码，见“手机”）；已配对设备（ANet Card 与手机）的
       类别、状态、重命名与撤销，以及卡片设置；手动登记（经串口控制台配置的卡片）。0.2.1 之前此页名为“卡片”，页面地址
       ``#/settings/cards`` 不变。
   * - 通讯
     - 消息、任务与联系人三个标签。
   * - 服务
     - 各项服务的开关、引擎、共享范围、授权对象（添加、备注、到期日、停用、撤销与单独限频）、限频与本机试用。
   * - 模型
     - 本机大模型（MLX）、模型服务商的密钥与模型、本机检测到的 OpenAI 兼容服务，以及本机引擎。
   * - 数据
     - 存储占用、个人记忆（添加、检索测试与删除）、录音与附件。
   * - 诊断
     - 运行状态（节点的启停与身份、卡片网关、配置同步与能力接口）、用量、访问策略（只读）与文件位置四个标签。
   * - 通用
     - 登录时启动（仅菜单栏模式）、自动启动本机大模型、减少动态效果；版本、运行时间、数据目录与许可。

页面地址为 ``#/settings/<页面>[.<标签>]``\ ，例如 ``diagnostics.usage``\ 。早期版本的页面地址（``contacts``\ 、
``messages``\ 、\ ``tasks``\ 、\ ``sharing``\ 、\ ``storage``\ 、\ ``usage``\ 、\ ``node``\ 、\ ``policy``\ 、\ ``about``\ ）
自动转到对应的新位置，菜单栏面板与通知中的链接因此不受影响。界面中的说明文字由 Gemini（gravitex 上的
``gemini-4-argon``\ ）按产品说明与文风要求起草，经核对后采用，集中在 ``ui/src/text.ts``\ 。

标题栏与拖动：窗口内容延伸到标题栏之下（全尺寸内容视图、透明标题栏），网页占满整个窗口。WKWebView 不允许
在其区域内按住拖动窗口（``mouseDownCanMoveWindow`` 为否），而透明标题栏会把点击交给下方的内容视图，因此标题栏
区域无法拖动窗口；早期版本另加的 28 pt 拖动条又因 WKWebView 的坐标系翻转而落在窗口底部。现在窗口带一个空的
统一样式工具栏，标题栏高 52 pt，红绿灯按钮垂直居中；网页之上覆盖一个同高的原生视图，由自动布局约束固定在
窗口顶部，按下即开始拖动窗口（``performDrag``\ ），双击按系统设置缩放或最小化窗口，红绿灯按钮所在区域交还给
按钮。网页在这一高度内只显示标题与状态文字，不放置可点击的控件。

``POST /api/app/window-geometry``\ （经 ``api.sock``\ ）报告设置窗口的标题栏高度、红绿灯按钮的位置以及若干采样点
的命中视图，用于在无法操作鼠标时核对拖动区域。

卡片设置、联系人、消息与任务
----------------------------

每张卡片在这台 Mac 上有一份状态文档（显示名、主页首屏、快捷短语、设置、联系人与使用次数），卡片经
``GET``/``PUT /v2/card/state`` 双向同步，格式与合并规则见 :doc:`card-protocol` 的“卡片状态文档”。

* **卡片设置**\ （“设备”页每张卡片一行上的按钮）：显示名；主页首屏的四项（从消息、记录、联系人、待办、随口问、
  今日、ANet 网络、设置中选择，互不重复）；快捷短语（1–8 条，每条至多 12 个字符，可排序，默认为“会后回你”
  “收到，谢谢”“稍等”“我同意”）；朗读回答；熄屏时间（使用电池时与接通电源时分别设置，可选“常亮”，默认均为
  30 秒）；自动锁定、音量与 ANet 网络的使用方式。保存后卡片在下次同步时应用；同一项在两端同时修改时以 Mac 为准。
  对话框底部显示卡片是否已同步。
* **联系人**\ （“通讯”页）：按卡片列出卡片同步上来的联系人，可以删除。删除在下次同步时传到卡片，卡片不会把已删除
  的联系人写回。卡片上删除的联系人经 ``PUT`` 正文中的 ``removed`` 告知 Mac，同样留有删除标记。
* **消息**\ （“通讯”页）：卡片经 ``POST /v2/archive`` 抄送收发的消息，按对方归档。语音消息可以在这里播放；没有转写的语音
  消息在启用语音识别时由本机转写，并标注“本机转写”。快捷短语、任务请求与回答分别标注。
* **任务**\ （“通讯”页）：卡片收发的任务请求（``task.request/1``\ ）与对方的回答，可按“等待回答”与“已回答”筛选。

消息与语音保存在数据目录中（语音为内容寻址的 WAV 文件），不自动删除。

密钥与数据
----------

* 卡片密钥与服务商密钥：正式签名的构建保存在登录钥匙串（服务名 ``cn.org.agentnetwork.anetlocal``\ ，账户为
  ``card.<编号>``\ 、\ ``provider.<服务商>.key`` 等）；临时（ad hoc）签名的开发构建每次构建身份都会变化，无法稳定访问
  钥匙串，因此保存在仅限本用户读取的文件 ``secrets.json``\ （权限 600）。
* 迁移：正式签名（Developer ID，即 ANet One 内嵌的核心）的构建每次启动时把文件中的密钥逐项写入钥匙串，写入成功的项
  从文件中删除，全部迁入后删除该文件；写入失败的项（例如经 SSH 启动、钥匙串不可写）留在文件中，下次启动再试。读取时
  先查钥匙串，再查文件。迁移状态见 ``GET /api/permissions`` 的 ``keychain``\ 。
* 回退的代价：临时签名的构建（包括 0.2.1 及以前的独立安装）只读文件，看不到已迁入钥匙串的密钥。回退后，已配对的
  卡片与手机的请求被拒绝（401），须重新配对；MiniMax 等服务商的密钥须重新填写。为保留回退能力，ANet One 在首次启动
  内嵌核心之前复制 ``secrets.json``\ （权限 600），回退时放回，确认迁移成功后删除这份副本。
* 首次启动时，ANet Local 从早期网关导入已登记的卡片（``~/.config/anetcard/bridge.json``\ ）与 MiniMax 密钥，
  并停用早期网关的启动项（不删除；只在使用标准端口 47300 时）。以自己的数据目录（``ANETLOCAL_HOME``\ ）运行时不从
  用户目录导入，除非 ``ANETLOCAL_LEGACY_BRIDGE`` 指定文件。
* 数据目录：``~/Library/Application Support/ANetLocal``\ （SQLite 数据库、录音文件、模型、MLX 运行环境）。
  套接字、令牌与实例锁位于 ``~/.anet-local/run``\ （节点按 URL 读取套接字路径，路径中不能有空格）。
* 隔离运行（测试与核对用）：``ANETLOCAL_HOME``\ （数据目录）、\ ``ANETLOCAL_RUN``\ （运行目录）、\ ``ANETLOCAL_LOG``\ 、
  ``ANETLOCAL_GATEWAY_PORT``\ 、\ ``ANETLOCAL_DISCOVERY_PORT``\ （广播发现端口，缺省 47211）、\ ``ANETLOCAL_KEYCHAIN_SERVICE``\ 、
  ``ANETLOCAL_SECRETS_FILE``\ （强制使用文件）、\ ``ANETLOCAL_LEGACY_BRIDGE``\ 、\ ``ANETLOCAL_ANET``\ （anet 命令）、
  ``ANET_DATA_DIR`` 与 ``ANET_INBOX_DIR``\ 。全部指向临时位置时，第二个实例与正在运行的实例互不影响。
* 用量记录每次调用的时间、能力、调用方（卡片、ANet 用户或本机）、引擎、耗时、字节数与结果，不记录内容；
  被拒绝（``not_allowed``\ 、\ ``grant_expired``\ ）与超限（``rate_limited``\ ）的调用同样记录。

节点初始化
----------

``POST /api/node/setup``\ （见 :doc:`local-core-api`\ ）把这台 Mac 设为 ANet 节点，依次完成并逐步报告五个步骤：
已安装 anet、已有身份、已向 hub 注册、节点运行、能力已声明。每一步的做法取自已安装 anet 自带的说明
（``anet help --all`` 与 ``anet guide setup``\ ）：

* 状态由 ``anet doctor --json`` 读取，它只读数据目录，不需要守护进程。
* 没有身份时运行 ``anet up``\ ：数据目录中没有节点时，第一次 ``anet up`` 以安全缺省值创建身份并启动节点。
* 未加入 hub 且请求给出 hub 地址与节点名称时，运行 ``anet hub-register <hub> --name <名称> --passphrase-later``\ 。
  按 AID 审核的 hub 会输出一行 ``anet-hub admit <AID>``\ ：该步骤报告“需要处理”，用户把这一行交给 hub 的运营方，
  获准后节点自行完成注册。
* 恢复口令只能由用户在终端中以 ``anet identity protect`` 设置；接口不接收口令，只在身份步骤中附上这一提示。
* 能力声明与 ``POST /api/node/sync`` 相同，遵守 ``config.json`` 的不变性规则。

重复调用不改变已就绪的部分：不替换身份，不重复注册，只有能力声明变化时才重启节点。

构建、签名与安装
----------------

ANet Local 是一个 Swift 包（``apps/anet-local``），界面位于 ``apps/anet-local/ui``\ （React、Tailwind、shadcn）。
当前版本为 0.3.3；应用包的 ``CFBundleDisplayName`` 为“ANet One Core”，包标识不变。手机端的 Swift 包 ``ANetLocalClient``
位于同级目录 ``apps/anet-local-client``\ ；ANet Local 的集成测试
（``ClientIntegrationTests``\ ）以路径依赖引用它，构建应用时两个目录须并列存在。

.. code-block:: sh

   # 界面（任意装有 Node 22 的机器）
   cd apps/anet-local/ui && npm ci && npm run build

   # 在 Mac 上：发布构建、组装 .app 并签名（--install 另外安装到“应用程序”，仅用于开发）
   cd apps/anet-local && scripts/build_app.sh

   # 分发构建（Developer ID），从 SSH 会话使用专用的构建钥匙串
   ANETLOCAL_KEYCHAIN_PASSWORD_FILE=~/.config/anet-one/signing/keychain-password \
     scripts/build_app.sh --keychain ~/Library/Keychains/anet-one-build.keychain-db --zip

   # 从 SSH 会话以登录钥匙串签名：签名需要图形会话
   ANETLOCAL_SKIP_SIGN=1 scripts/build_app.sh && scripts/sign_in_session.sh --install

   # 单元测试
   swift test

签名身份按以下顺序确定：``ANETLOCAL_IDENTITY``\ （或 ``--identity``\ ，名称或 SHA-1；``-`` 与 ``--ad-hoc``
为临时签名）；给出钥匙串时取其中唯一的 Developer ID Application 身份；否则取第一个 Apple Development 身份；
都没有时临时签名。``--keychain``\ （或 ``ANETLOCAL_KEYCHAIN``\ ）指定钥匙串文件；SSH 会话中登录钥匙串处于锁定
状态（``codesign`` 报 ``errSecInternalComponent``\ ），因此使用 ANet One 构建所用的专用钥匙串。
``ANETLOCAL_KEYCHAIN_PASSWORD_FILE`` 为可选的口令文件（须属于当前用户、权限 600），脚本读取其第一行解锁钥匙串，
不输出口令。

Developer ID 身份产生分发构建，可单独公证，也可作为嵌套应用随 ANet One 一并公证：

* 启用强化运行时（``--options runtime``\ ）与安全时间戳（``--timestamp``\ ）。
* 授权文件 ``Resources/ANetLocal.entitlements`` 为空：应用不在沙盒中，网络服务、登录钥匙串、语音识别、本地网络与
  登录项都不需要授权项，也不需要强化运行时的例外；不含 ``get-task-allow``\ 。
* 先签内嵌的 ``anet-local-tool``\ （标识 ``cn.org.agentnetwork.anetlocal.tool``\ ），再签应用本身，不使用
  ``--deep``\ ；签名后检查每个可执行文件的 Developer ID、时间戳与强化运行时。
* ``--zip`` 以 ``ditto`` 写出 ``build/ANet-Local-<版本>.zip``\ ，签名保持不变，可交给 ``notarytool`` 或放入其他应用包。
  嵌入 ANet One 时应保留 ANet Local 自己的签名，外层应用不要以 ``--deep`` 重新签名其中的内容。
* 公证之前，Gatekeeper 的评估结果为 “Unnotarized Developer ID”，这是预期的。

Apple Development 身份与临时签名用于本机开发，不带时间戳。

正式签名的构建（Developer ID 或 Apple Development）首次启动时把 ``secrets.json`` 中的密钥迁入登录钥匙串并删除
该文件（见“密钥与数据”）。此后换回临时签名的构建将无法读取这些密钥，需要重新配对卡片与填写服务商密钥。

运维工具
--------

``anet-local-tool`` 随应用发布（``ANet Local.app/Contents/Resources/bin``）：

.. list-table::
   :header-rows: 1
   :widths: 38 62

   * - 命令
     - 用途
   * - ``serve``
     - 无界面运行全部引擎，界面接口在 ``~/.anet-local/run/api.sock``\ ；已有实例在运行时以状态 0 退出，不做任何改动
   * - ``version``
     - 输出版本
   * - ``call 能力 JSON [文件…]``
     - 在本机执行一次能力调用
   * - ``classify 文本…``
     - 用本机意图模型分类
   * - ``distill`` / ``train``
     - 蒸馏与训练意图模型（见上文）
   * - ``card-call URL 卡片 密钥文件 能力 JSON``
     - 模拟卡片：签名的提供者查询与能力调用
   * - ``pair-sim URL 卡片 [密钥输出] [卡片 AID]``
     - 模拟卡片完成配对握手；给出卡片 AID 时一并报告

``scripts/voice_turn_bench.py``\ （只依赖 Python 标准库）用于测试语音对话：``synth`` 用这台 Mac 的语音合成生成
µ-law 测试录音，``run`` 以卡片的签名方式按实时速率分块上传录音并统计各阶段时间，``text``\ 、\ ``call`` 与
``archive`` 分别测试文字对话、任意 ``/v2`` 接口与消息归档。

应用在 ``~/.anet-local/run/api.sock`` 上提供本机核心接口（:doc:`local-core-api`\ ），供 ANet One、脚本与运维使用。
后台模式与 ``serve`` 中总是开启；菜单栏模式中 0.2.0 起缺省开启，设置 ``app.apiSocket`` 为假时关闭（立即生效），
环境变量 ``ANETLOCAL_API_SOCKET`` 在任何情况下开启。套接字权限为 600，并在接受连接时检查对端进程的用户 ID，
其他用户的连接立即关闭。

验证
----

0.3.3（2026-12-12，构建 Mac；未安装，正在运行的核心未停止、未改动）：

* 单元测试：ANet Local 76 项，新增 2 项（\ ``InboxDevicesTests``\ ）：卡片在状态文档中声明的契约与特性（固件 0.6.0：
  ``ask``\ 、\ ``quiet``\ 、\ ``question.voice``\ ）被记录并登记到 Inbox，重复的特性只保留一次，同一声明不重复发送，
  设备组中被移除后按声明重新加入；格式不符的声明（契约不是 1.x、特性名不合规、缺少特性）被拒绝且不改变记录；
  ANet Inbox 0.3.0 只保留它认识的特性，ANet Local 记录其保留的部分，不反复发送同一声明，Inbox 中的记录被他人改动后
  重新声明。集成测试不变，全部通过。
* 分发签名：Developer ID 签名的构建与 zip（\ ``ANet-Local-0.3.3.zip``\ ），评估结果为 “Unnotarized Developer ID”；
  随 ANet One 一同公证。
* 实机：固件 0.6.0 的 AA74 经正在运行的 0.3.0 写入状态文档，\ ``PUT /v2/card/state`` 应答 200（0.3.0 忽略 ``inbox``\ ）。

0.3.2（2026-12-12，构建 Mac；未安装，正在运行的核心未停止、未改动）：

* 单元测试：ANet Local 74 项，新增 11 项（``InboxDevicesTests``\ ，以 Unix 套接字上模拟的 ANet Inbox 0.2.0 与 0.1.0 进行）：
  配对后卡片与手机以各自的类别、契约版本与特性加入，卡片得到带智能体标志的 Inbox 联系人，没有 AID 的卡片在报告 AID 后加入；
  撤销只移除 ANet Local 加入的设备，用户以其他方式加入的设备保持原样；手机以 ``hello`` 声明的特性与降低的风险在改名后
  保留，卡片的特性被改动后重新声明且风险不提高；启动时补做 Inbox 不可用期间的加入与移除，未安装、未运行各只记录一次日志；
  0.1.0 的设备组不变，升级后加入；开关关闭时只移出自己加入的设备；一台设备被拒绝不影响其他设备；配对码与二维码在有、无
  Inbox 时的内容，经接口创建的配对码；按手机的方式在网关上握手，确认应答带 ``inbox.member``\ ，没有 AID 时为假，没有 Inbox 时
  应答与 0.3.1 相同且不等待。集成测试 5 项，新增 1 项：不认识新字段的 ``ANetLocalClient`` 以带 Inbox 的配对码照常配对，
  手机随即作为契约 1.1 的拉取设备加入（内存中的 Inbox），撤销后移出。测试环境把 ``ANET_INBOX_DIR`` 指向临时目录，
  测试不接触这台 Mac 上真实的 Inbox。
* 分发签名：Developer ID 签名的构建与 zip，``codesign --verify --deep --strict`` 通过，评估结果为 “Unnotarized Developer ID”；
  未提交公证。构建已放入 ANet One 下一版本的组件目录，未安装。
* 尚未验证：真实的 ANet Inbox 0.2.0、真实卡片与 ANetHi 的收养流程，待 ANet One 打包这一构建后在实机上进行。

0.3.0（2026-12-11，开发 Mac；未安装到“应用程序”，正在运行的独立安装 0.2.1 未停止、未改动）：

* 单元测试：ANet Local 57 项，新增 10 项（``InstanceTests``\ ：锁的互斥与释放；按三处监听者识别不持锁的旧实例；正在使用的
  套接字不被替换、残留文件被替换、停止时只删除自己的文件；连接后立即断开的客户端不再使服务进程结束；``shutdown`` 释放
  网关端口、两个套接字与锁文件；``quit`` 拒绝 ``relaunch``\ ；启动参数；两种模式下的 ``/api/core``\ 、窗口操作、登录项、
  权限、待处理事项与长轮询；以构建出的 ``ANetLocal`` 与 ``anet-local-tool`` 重现第二次启动的事故，及其对 0.3.0 持锁实例的
  退让；``--version`` 与 ``--help`` 不创建运行目录）。集成测试 4 项不变，全部通过。
* 隔离的实机运行：Developer ID 签名的构建复制到新路径，以图形会话中的启动代理（``--background``\ ，临时数据目录与运行
  目录，端口 47391 与 47392，单独的钥匙串服务名，没有 anet 命令）启动。``GET /api/core`` 报告 ``background``\ 、新路径与
  ``team``\ ；功能中没有 ``ui``\ ；``open-settings`` 为 404，启用登录项为 409；权限的结果见“权限”；本机语音合成与识别可用。
* 第二次启动：经 SSH 以相同环境启动 ``ANetLocal --background`` 与 ``anet-local-tool serve``\ ，两者都报告
  ``found by lock, pid …`` 并以状态 0 退出，三个文件（两个套接字与锁）的 inode 不变，原实例继续应答。
* 交接：``quit`` 后 0.38 s 进程退出，套接字与锁文件均已删除，端口释放，launchd 记录退出状态 0 且未重新启动；
  ``launchctl bootout``\ （``SIGTERM``\ ）同样释放全部资源。测试结束后删除了启动代理、测试用的钥匙串条目与应用副本。
* 分发签名：Developer ID 签名的构建与 zip，``codesign --verify --strict`` 通过，评估结果为 “Unnotarized Developer ID”；
  未提交公证。

0.2.1（2026-12-11，开发 Mac，安装在 0.2.0 之上）：

* 单元测试：ANet Local 47 项，新增 3 项（配对码的字段与 URI、二维码经 Core Image 识读后与 URI 相同、握手与两个证明的
  固定向量、设备接口的形状）；集成测试 4 项（``ClientIntegrationTests``\ ：ANetLocalClient 对进程内网关完成配对、类型化调用、
  文字对话、限频、关闭的服务、撤销，错误口令、到期与已撤销的配对码，属于卡片的 AID，手机端解除配对，网关不可达时改用
  远程传输）；ANetLocalClient 14 项（签名向量、配对码解析、错误映射、帧与事件解码、HTTP 应答读取、µ-law）。签名与握手的
  向量由独立实现（Python 的 ``hmac`` 与 ``cryptography``\ ）计算，两个包的测试使用同一组数值。ANetLocalClient 以严格的并发
  检查编译，在 macOS 与 iOS（``generic/platform=iOS``\ ）上均无警告。
* 安装后：两张已配对卡片自动记为 ``card``\ ，``config.json``\ 、节点的允许名单与服务设置与安装前一致；``GET /api/core``
  报告 0.2.1 与 ``devices.pair-offer``\ ，\ ``/healthz`` 返回网关编号。
* 局域网：在这台 Mac 上以 ANetLocalClient 使用 ``POST /api/devices/pair-offer`` 生成的配对码（地址改为回环地址）完成配对，
  用时 7 ms；随后的文本向量调用 16 ms（640 维）。设备记为 ``phone``\ ，名称取自配对码。
* 远程：测试手机以 Linux 开发节点的 AID 配对，该 AID 随即进入允许名单；该节点经 hub 调用这台 Mac 的 ``text.embed/1``
  （共享范围为“仅本人设备”）成功，回执通过验证，用量记在测试手机名下（类别 ``card``\ ）。这次投递因该节点保存的投递凭据
  被 hub 拒绝，约 11 分钟后才以首次联系送达，属于该节点与 hub 之间的状态，与 ANet Local 无关。
* 测试后撤销了测试手机，其 AID 从允许名单中移除，允许名单与安装前相同；删除了它的两条用量记录。
* 分发签名：Developer ID 签名的构建与 zip，``codesign --verify --strict`` 通过；未提交公证。

0.2.0（2026-12-11，开发 Mac，安装在原有的 0.1.0 之上）：

* 单元测试 44 项通过。新增 17 项：限频（分钟窗口与 ``retry_after``\ 、引擎出错与调用取消时释放并发名额、
  重启后 24 小时配额仍然有效、授权对象的单独限频、本人卡片缺省不限、取值校验）、授权（到期与停用被拒绝并记入用量、
  ``peers`` 的读写兼容与 0.1.0 设置的转换、校验与撤销、允许名单只移除 ANet Local 自己加入的 AID）、节点初始化
  （以模拟节点验证重复调用无副作用、需要用户处理的步骤与 ``anet doctor --json`` 的解析）以及接口形状
  （``/api/core``\ 、服务对象、授权与用量路由、429 应答、套接字权限与同用户连接）。
* 安装后：网关在 47300 端口监听，节点状态、允许名单与 ``config.json`` 与安装前逐字节相同，两张已配对卡片与服务
  设置保持不变，本地网络权限仍为已允许；``GET /api/core`` 经 ``api.sock`` 返回 ``"api": "1.0"``\ 。
* ``POST /api/node/setup``\ （不带参数）对已注册的节点返回五步均为 ``ok``\ ，用时 1.4 s，``config.json`` 未变。
* 本机调用 ``llm.chat/1``\ （本机大模型，按需启动）1689 ms 返回回答；测试后停止了模型，恢复到调用前的状态。
* 限频：模拟卡片经网关调用文本向量，把该服务的卡片限额设为每分钟 2 次后，第三次调用以 ``rate_limited`` 失败
  （``anet.retry_after`` 为 60），按服务的用量为执行 2 次、超限 1 次；61 s 后调用恢复成功。测试后恢复缺省限频并
  撤销了模拟卡片。
* 分发签名：经 SSH 以专用构建钥匙串完成 Developer ID 签名，应用与内嵌工具均带安全时间戳与强化运行时，
  ``codesign --verify --strict`` 通过；未提交公证。

2026-12-06 在开发 Mac 上完成：

* 单元测试 21 项通过：原有 8 项（配对代码对称性与中间人检测、卡片签名格式、特征哈希稳定性、音频转换、训练收敛、
  JSON 数值与布尔类型保持），以及语音对话与状态同步 13 项（判断词与字段解析、待办时间换算、提示词、流式路由、
  断句、参数、µ-law 编码往返、帧格式、状态文档合并与删除标记、熄屏时间设置、卡片端删除联系人）。
* 九项服务逐一调用成功；模拟卡片经网关的本机快速路径应答 16–66 ms。
* 配对：模拟卡片完成握手，双方代码一致（822666），派生密钥签名的调用成功，撤销后被拒绝（401）。
* 跨节点：Linux 开发节点在“指定用户”范围内调用文本向量成功，调用个人记忆被拒绝。
* 真实卡片：AA74 经 ANet Local 做意图识别（本机模型，卡片侧 312–530 ms）。
* 真实卡片配对：8FB4 与 Mac 显示相同代码（842167），在 Mac 上确认后卡片保存派生密钥，
  ``anet whoami`` 与意图识别（329 ms，本机模型应答 39 ms）均成功；卡片握手任务栈余量 4 KB。
* 卡片内存：配对页的波纹动画曾使圆角覆盖表按半径永久缓存，一次配对后可用内存减少约 25 KB；
  改为常驻小半径、大半径共用四个最近使用槽并在换页时释放之后，完成配对并关闭配对页后可用内存为 58.1 KB
  （开机 59.7 KB，修复前 35.5 KB），最大连续块由 14 KB 恢复到 40 KB（见固件 ``gfx.cc``）。

语音对话、状态同步与消息归档（2026-12-06，安装后的应用，使用专用测试卡片，测试后已撤销并删除测试数据）：

* ``POST /v2/voice/turn``\ ：按实时速率分块上传录音，事件与音频按帧顺序到达，时间见“语音对话”。``POST /v2/text/turn``\ ：
  三句的回答逐句到达（1144、1428、1611 ms），音频按句子顺序；同一会话的追问使用了上一轮的内容。
* 错误路径：未签名的请求在正文读完后得到 401；``mode`` 错误得到 400；``/v1`` 接口收到分块正文仍为 411；
  ``/v1/whoami`` 与经网关的意图识别不受影响。
* 经 hub：Linux 开发节点以测试卡片的 AID 向这台 Mac 发送 ``voice.turn/1``\ （文字输入），ANet Local 按本人卡片处理
  并返回全部事件（含 µ-law 音频）；第一句 1709 ms、全部 2813 ms（Mac 侧计时）。附带录音的同类任务被节点以
  ``files_count`` 拒绝（见“共享”）。
* 状态文档：新卡片读到 ``rev`` 0；卡片写入后为 1；``?rev=1`` 应答未变化。Mac 修改快捷短语并删除一位联系人后，
  卡片以过时的 ``rev`` 1 写入，合并结果保留了 Mac 的短语与删除、卡片的音量与新联系人，``rev`` 为 4。
* 消息归档：文字、分块上传的语音（本机转写）、快捷短语及其状态更新、任务请求与回答均正确保存；语音可取回
  （PCM16 WAV，2302 ms）；任务列表关联了回答。
* 配对报告 AID：模拟卡片完成配对后，其 AID 出现在节点的允许名单中；撤销后 ANet Local 移除了该条目，允许名单
  恢复到测试前的状态。
* 界面：设置窗口的八个页面（含通讯与诊断的各标签、卡片设置与手动登记对话框）与菜单栏面板在 Chromium 中以真实数据
  渲染，浅色与深色两种外观均无脚本错误（界面通过转发到这台 Mac 的接口只读取数据）；安装后的应用内截图
  （``POST /api/app/snapshot``\ ）与之一致。
* 标题栏：``POST /api/app/window-geometry`` 报告标题栏高 52 pt；标题栏左、中、右三处的命中视图为可拖动窗口的原生
  视图，关闭按钮处为系统按钮，标题栏以下与窗口底部为网页。实际拖动需要在 Mac 上用鼠标确认。
* 语音待办（2026-12-06，文字输入“明天上午十点提醒我给王经理回电话”，本机大模型 Qwen3 4B Instruct，专用测试卡片，
  测试后已撤销）：三轮的 ``first_ms`` 为 1069、810、648 ms，判断词（``route``\ ）在 457、246、60 ms 到达；
  此前同类语音待办一轮为 9515 ms（含识别 212 ms）。
