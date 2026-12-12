本机核心接口 1.0
================

本机核心接口是 ANet Local（:doc:`anet-local`）在这台 Mac 上提供的管理接口：ANet One、ANet Local 自己的设置窗口、
脚本与运维工具都经它读取状态、修改服务设置与授权、查看用量并初始化节点。ANet Local 是这些设置的唯一写入方，
各客户端每次读取当前值。0.3.0 起 ANet Local 作为 ANet One 的后台核心运行，没有自己的界面：配对请求、权限状态与
待处理事项都经本接口交给 ANet One 显示（见“权限”“待处理事项”与“变化通知”）。本章列出 1.0 版的全部路由。

.. contents:: 本章内容
   :local:
   :depth: 1

传输与安全
----------

* **套接字**：``~/.anet-local/run/api.sock``\ （Unix 套接字，HTTP/1.1，JSON）。每个连接承载一个请求，应答后关闭。
  ANet Local 的设置窗口与菜单栏面板经应用内的脚本消息通道调用同一接口，不经过套接字。
* **缺省开启**：设置 ``app.apiSocket`` 缺省为真（0.2.0 起；此前从未设置过该值的安装同样按开启处理）。设为假后
  套接字立即关闭；环境变量 ``ANETLOCAL_API_SOCKET`` 在任何情况下都开启套接字。后台模式（``--background``\ ，
  0.3.0 起）与无界面的 ``anet-local-tool serve`` 总是开启，``app.apiSocket`` 在其中只被保存，不起作用。
* **单一实例**：同一运行目录（``~/.anet-local/run``\ ）中只有一个实例。后启动的进程发现正在运行的实例时以状态 0
  退出，不创建、不替换任何套接字（见 :doc:`anet-local` 的“单一实例”）。套接字文件因此总是属于正在运行的实例。
* **仅本用户**：套接字权限为 600，所在目录 ``~/.anet-local/run`` 权限为 700；每个连接在接受时检查对端进程的
  用户 ID（``getpeereid``），与 ANet Local 不同的连接立即关闭。接口没有令牌，访问控制完全由上述三项保证。
* **示例**：

  .. code-block:: sh

     curl -s --unix-socket ~/.anet-local/run/api.sock http://local/api/core
     curl -s --unix-socket ~/.anet-local/run/api.sock -X POST -H 'Content-Type: application/json' \
          --data '{"limits":{"peer":{"perCallerPerMinute":10}}}' http://local/api/services/chat

版本与兼容规则
--------------

``GET /api/core`` 返回接口版本 ``"1.0"``。在 1.x 范围内：

* 可以新增路由、请求字段、应答字段与错误代码；客户端须忽略不认识的字段，并把不认识的错误代码按其 HTTP 状态处理。
* 已有字段的名称、类型与含义不变；已有路由的路径与方法不变。
* 功能是否可用以 ``features`` 列表为准，不以应用版本号推断。

不兼容的变更只在 2.0 中进行，届时 ``api`` 字段随之改变。

约定
----

* 请求正文与应答均为 JSON 对象；``GET`` 请求不带正文，``POST`` 请求的正文可以为空（视为 ``{}``）。
* 时间为 Unix 秒（数值，可带小数）；``0`` 表示“从未”或“未知”。
* 成功的应答状态为 200。出错时状态为 4xx 或 5xx，正文为：

  .. code-block:: json

     {"error": "rate_limited", "detail": "chat: perCallerPerMinute", "retry_after": 42, "limit": "perCallerPerMinute"}

  ``error`` 为错误代码（小写字母、数字与下划线），``detail`` 为补充说明（可能为空字符串，不作为程序判断依据）；
  其余字段视错误而定。429 应答另带 ``Retry-After`` 头，值与 ``retry_after`` 相同。
* AID 以 ``bafy`` 开头，长度超过 40 个字符。路径中的 ``{key}`` 为服务键（见“服务”），``{aid}`` 为 AID。

通用错误代码：

.. list-table::
   :header-rows: 1
   :widths: 28 10 62

   * - 代码
     - 状态
     - 含义
   * - ``not_found``
     - 404
     - 没有这个路由或方法
   * - ``internal``
     - 500
     - 未预期的内部错误，``detail`` 为说明
   * - ``database``
     - 500
     - 本机数据库读写失败
   * - ``no_such_service``
     - 404
     - 服务键不存在
   * - ``not_allowed``
     - 403
     - 调用方未获准使用该服务（见“限频与授权的执行”）
   * - ``grant_expired``
     - 403
     - 调用方的授权已到期
   * - ``rate_limited``
     - 429
     - 超出限频或配额；附 ``retry_after``\ （秒）与 ``limit``
   * - ``engine_unavailable``、\ ``provider_not_configured``、\ ``node_not_running``
     - 503
     - 引擎、服务商或节点暂不可用

路由一览
--------

.. list-table::
   :header-rows: 1
   :widths: 9 41 50

   * - 方法
     - 路径
     - 用途
   * - GET
     - ``/api/core``
     - 接口版本、应用版本、平台与功能列表（1.0 新增）
   * - GET
     - ``/api/status``
     - 概览：节点、网关、卡片、用量、服务、本机大模型、配对
   * - GET
     - ``/api/services``
     - 全部服务
   * - GET
     - ``/api/services/{key}``
     - 一项服务（1.0 新增）
   * - POST
     - ``/api/services/{key}``
     - 修改服务设置：开关、共享范围、引擎、限频、授权
   * - POST
     - ``/api/services/{key}/grants``
     - 添加或修改一条授权（1.0 新增）
   * - POST
     - ``/api/services/{key}/grants/{aid}/revoke``
     - 撤销一条授权（1.0 新增）
   * - GET
     - ``/api/services/{key}/usage?hours=N``
     - 一项服务按调用方的用量（1.0 新增）
   * - GET
     - ``/api/usage?hours=N``
     - 全部用量：时间序列、按能力、按调用方、最近调用
   * - GET
     - ``/api/node``
     - 节点状态与访问策略
   * - POST
     - ``/api/node/setup``
     - 节点初始化与注册，逐步返回结果（1.0 新增）
   * - POST
     - ``/api/node/start``、\ ``/stop``、\ ``/restart``、\ ``/sync``
     - 启动、停止、重启节点；按设置同步节点配置
   * - GET、POST
     - ``/api/providers``、\ ``/api/providers/{id}``、\ ``/api/providers/{id}/test``
     - 模型服务商的配置与测试
   * - GET、POST
     - ``/api/engines``、\ ``/api/engines/{id}/{action}``
     - 本机引擎（含本机大模型）的状态、安装、启停与选择
   * - GET、POST
     - ``/api/cards`` 及其子路径
     - 卡片配对、登记、改名、撤销与卡片设置
   * - GET
     - ``/api/devices``
     - 已配对的设备（卡片与手机）及配对码，与 ``GET /api/cards`` 相同（1.0，0.2.1 新增）
   * - POST
     - ``/api/devices/pair-offer``\ 、\ ``/api/devices/pair-offer/{id}/withdraw``
     - 创建与撤销手机的一次性配对码（1.0，0.2.1 新增）
   * - POST
     - ``/api/devices/{id}/rename``\ 、\ ``/api/devices/{id}/revoke``
     - 两类设备的改名与撤销（1.0，0.2.1 新增）
   * - GET、POST
     - ``/api/contacts``、\ ``/api/contacts/{card}/delete``
     - 卡片同步的联系人
   * - GET
     - ``/api/messages``、\ ``/api/messages/thread``、\ ``/api/messages/audio``、\ ``/api/tasks``
     - 卡片归档的消息、语音与任务
   * - GET、POST
     - ``/api/inbox/…``
     - 本机 ANet Inbox 的面板、回答、发送、唤醒与配对
   * - GET、POST
     - ``/api/inbox/devices``\ 、\ ``/api/inbox/devices/sync``
     - 已配对设备在本机 ANet Inbox 设备组中的状态；立即同步（1.0，0.3.2 新增）
   * - GET、POST
     - ``/api/storage`` 及其子路径
     - 个人记忆与录音存储
   * - POST
     - ``/api/try``
     - 在本机试用一项能力
   * - GET、POST
     - ``/api/settings``
     - 应用设置
   * - GET
     - ``/api/permissions``
     - 本地网络、语音识别与钥匙串的状态及处理办法（1.0，0.3.0 新增）
   * - GET
     - ``/api/attention``
     - 待处理事项：配对请求、权限、节点与服务的问题（1.0，0.3.0 新增）
   * - GET
     - ``/api/changes?since=N&wait=S``
     - 变化通知（长轮询，1.0，0.3.0 新增）
   * - POST
     - ``/api/app/quit``
     - 结束进程：先应答，再释放网关端口、套接字与实例锁后退出（0.3.0 起无界面运行时同样可用）
   * - GET、POST
     - ``/api/app/login-item``
     - 读取或移除登录项（GET 为 0.3.0 新增）
   * - POST
     - ``/api/app/{action}``
     - 只有菜单栏应用能执行的操作（窗口、面板、剪贴板等）；后台模式下为 404

核心信息
--------

``GET /api/core``

.. code-block:: json

   {"api": "1.0",
    "app": {"name": "ANet Local", "displayName": "ANet One Core", "version": "0.3.0", "build": "202612111420",
            "bundleIdentifier": "cn.org.agentnetwork.anetlocal",
            "path": "/Applications/ANet One.app/Contents/Resources/anet-components/ANet Local.app",
            "executable": "/Applications/ANet One.app/Contents/Resources/anet-components/ANet Local.app/Contents/MacOS/ANetLocal",
            "pid": 4242, "started": 1765432100.5, "signature": "team"},
    "mode": "background",
    "platform": "macos", "os": "Version 27.2 (Build …)",
    "features": ["status", "services", "services.limits", "services.grants", "services.usage", "usage",
                 "providers", "engines", "llm", "cards", "pairing", "contacts", "messages", "tasks",
                 "storage", "node", "node.setup", "try", "settings", "inbox", "devices", "devices.pair-offer",
                 "attention", "changes", "permissions", "inbox.devices", "app.quit", "app.login-item"]}

.. list-table::
   :header-rows: 1
   :widths: 24 76

   * - 字段
     - 含义
   * - ``mode``
     - ``background``\ （ANet One 的后台核心，没有界面）或 ``menubar``\ （开发用的菜单栏应用）。
       ``anet-local-tool serve`` 报告 ``background``\ 。0.3.0 新增
   * - ``app.build``
     - 应用包的 ``CFBundleVersion``\ （无界面运行时为空字符串）
   * - ``app.displayName``
     - 系统显示的名称（``CFBundleDisplayName``\ ），0.3.0 起为 “ANet One Core”；权限提示与系统设置中使用这一名称
   * - ``app.bundleIdentifier``\ 、\ ``app.path``\ 、\ ``app.executable``
     - 包标识、应用包路径（不在应用包中运行时为空字符串）与可执行文件路径。ANet One 据此区分内嵌的核心与
       “应用程序”中的独立安装
   * - ``app.pid``\ 、\ ``app.started``
     - 进程号与启动时间。结束进程后，以进程号判断它是否已经退出
   * - ``app.signature``
     - ``team``\ （Developer ID 或 Apple Development 签名，密钥存于钥匙串）、\ ``adhoc``\ （临时签名，密钥存于
       ``secrets.json``\ ）或 ``unsigned``

``mode`` 与 ``app`` 中的 ``displayName`` 至 ``signature`` 自 0.3.0 起出现；0.2.x 的应答没有这些字段，客户端据此识别
尚未迁移的独立安装。客户端应先读取本路由，再按 ``features`` 决定显示哪些功能。``devices`` 与 ``devices.pair-offer``
自 0.2.1 起出现（设备类别与手机配对码）；``attention``\ 、\ ``changes`` 与 ``permissions`` 自 0.3.0 起出现；
``inbox.devices`` 自 0.3.2 起出现（设备组同步与同一配对码加入 ANet Inbox）；``ui`` 只在
菜单栏模式中列出；``app.quit`` 在可以经接口结束进程时列出（应用的两种模式与 ``anet-local-tool serve``\ ），
``app.login-item`` 只在应用中列出（两种模式）。

状态
----

``GET /api/status``：``version``\ 、\ ``uptime``\ （秒）、\ ``node``\ （见“节点”中的 ``status``）、\ ``gateway``
\ （``port``\ 、\ ``listening``\ 、\ ``error``\ 、\ ``addresses``\ 、\ ``url``）、\ ``capabilitySocket``\ （``ok``\ 、
``error``）、\ ``sync``\ （``at``\ 、\ ``error``）、\ ``cards``\ （已配对的设备，见“设备”）、\ ``usage``\ （``totals`` 与 ``series``\ ，
见“用量”）、\ ``services``\ （服务对象的列表）、\ ``llm``\ （本机大模型，见“引擎”）与 ``pairing``\ （见“设备”）。

服务
----

服务键与能力：

.. list-table::
   :header-rows: 1
   :widths: 16 20 34 30

   * - 键
     - 名称
     - 能力
     - 引擎
   * - ``voice``
     - 语音对话
     - ``voice.turn/1``
     - ``pipeline``
   * - ``chat``
     - 对话模型
     - ``llm.chat/1``
     - ``minimax``\ 、\ ``mlx``\ 、\ ``openai``\ 、\ ``network``
   * - ``summarize``
     - 摘要与待办
     - ``text.summarize/1``
     - ``minimax``\ 、\ ``mlx``\ 、\ ``openai``
   * - ``vision``
     - 图像理解
     - ``vision.understand/1``
     - ``minimax``\ 、\ ``openai``
   * - ``asr``
     - 语音识别
     - ``speech.asr/1``
     - ``apple``\ 、\ ``minimax``
   * - ``tts``
     - 语音合成
     - ``speech.tts/1``
     - ``apple``\ 、\ ``minimax``
   * - ``intent``
     - 意图识别
     - ``intent.classify``
     - ``local``\ 、\ ``network``
   * - ``embed``
     - 文本向量
     - ``text.embed/1``
     - ``apple``
   * - ``memory``
     - 个人记忆
     - ``memory.write/1``\ 、\ ``memory.recall/1``
     - ``local``\ （不能向所有人开放）
   * - ``recordings``
     - 录音存储
     - ``blob.put/1``\ 、\ ``blob.get/1``
     - ``local``\ （不能向所有人开放）

服务对象
~~~~~~~~

``GET /api/services`` 返回 ``{"services": [服务对象…]}``\ ；\ ``GET /api/services/{key}`` 返回 ``{"service": 服务对象}``\ 。

.. list-table::
   :header-rows: 1
   :widths: 22 18 60

   * - 字段
     - 类型
     - 含义
   * - ``key``\ 、\ ``title``\ 、\ ``summary``
     - 字符串
     - 服务键、名称与说明
   * - ``capabilities``
     - 字符串列表
     - 服务包含的能力
   * - ``engines``
     - 对象列表
     - 可选引擎：``id``\ 、\ ``title``\ 、\ ``ready``\ （布尔）、\ ``note``\ （未就绪的原因或提示）
   * - ``engine``
     - 字符串
     - 当前引擎
   * - ``enabled``
     - 布尔
     - 服务开关；关闭时任何调用方都不能调用
   * - ``scope``
     - 字符串
     - 共享范围：``mine``\ （仅本人设备，0.2.1 之前称“仅本人卡片”）、\ ``people``\ （指定用户）、\ ``public``\ （所有人）
   * - ``publicAllowed``
     - 布尔
     - 能否设为 ``public``\ （个人记忆与录音存储为假）
   * - ``ready``\ 、\ ``note``
     - 布尔、字符串
     - 当前引擎是否就绪及说明
   * - ``calls24h``
     - 整数
     - 最近 24 小时的调用记录数（含被拒绝与超限的记录）
   * - ``limits``
     - 对象
     - 生效的限频：``{"card": 限频组, "peer": 限频组}``\ ，已填入缺省值（1.0 新增）
   * - ``limitDefaults``
     - 对象
     - 缺省限频，形状同 ``limits``\ （1.0 新增）
   * - ``grants``
     - 对象列表
     - 授权对象（见下文，1.0 新增）
   * - ``peers``
     - 字符串列表
     - 全部授权对象的 AID（含已停用与已到期的），为早期界面保留；以 ``grants`` 为准

限频组有四个字段，均为 0 至 1000000 的整数，0 表示不限：

.. list-table::
   :header-rows: 1
   :widths: 26 46 14 14

   * - 字段
     - 含义
     - ``card`` 缺省
     - ``peer`` 缺省
   * - ``perCallerPerMinute``
     - 每个调用方在最近 60 秒内的调用次数
     - 0
     - 6
   * - ``perCallerPerDay``
     - 每个调用方在最近 24 小时内的调用次数
     - 0
     - 200
   * - ``totalPerMinute``
     - 本类全部调用方在最近 60 秒内的调用次数之和
     - 0
     - 30
   * - ``concurrent``
     - 本类全部调用方同时进行的调用数
     - 0
     - 2

``card`` 为与这台 Mac 配对的本人设备，即卡片与手机（经局域网网关，或经 hub 以设备的 AID 到达；界面中称“本人设备”，
键名 ``card`` 保持不变），``peer`` 为其他 ANet 用户
（经节点到达，按对方 AID 计）。本机调用（设置窗口与 ANet One 的试用、``anet-local-tool call``\ 、未带调用方的
节点调用）不受限频，但同样记入用量。

授权对象（``grants`` 的元素）：

.. list-table::
   :header-rows: 1
   :widths: 18 22 60

   * - 字段
     - 类型
     - 含义
   * - ``aid``
     - 字符串
     - 对方的 AID，在同一服务中唯一
   * - ``label``
     - 字符串
     - 备注，至多 60 个字符
   * - ``addedAt``
     - 数值
     - 添加时间；由 0.1.0 的 ``peers`` 转来的授权为 0（未知）
   * - ``expiresAt``
     - 数值或 null
     - 到期时间；null 为长期有效。到达该时间即视为到期
   * - ``enabled``
     - 布尔
     - 是否启用
   * - ``limits``
     - 对象或 null
     - 该用户的单独限频：限频组的部分字段，给出的字段取代 ``peer`` 类的值，未给出的沿用；null 为不单独限频
   * - ``state``
     - 字符串
     - 只读：``active``\ （有效）、\ ``disabled``\ （已停用）或 ``expired``\ （已到期）

修改服务设置
~~~~~~~~~~~~

``POST /api/services/{key}``\ ，正文中给出的字段被修改，未给出的不变：

.. list-table::
   :header-rows: 1
   :widths: 18 82

   * - 字段
     - 含义
   * - ``enabled``
     - 布尔
   * - ``scope``
     - ``mine``\ 、\ ``people`` 或 ``public``
   * - ``engine``
     - ``engines`` 中的一个 ``id``
   * - ``limits``
     - ``{"card"?: 部分限频组 | null, "peer"?: 部分限频组 | null}``\ ：给出的字段被修改，其余保留；某一类为 null
       时该类恢复缺省；整个 ``limits`` 为 null 时两类都恢复缺省
   * - ``grants``
     - 授权对象的完整列表（取代现有列表）。元素的字段同上（``state`` 与 ``addedAt`` 由 ANet Local 维护）；与现有
       授权 AID 相同的元素保留其 ``addedAt``\ ，并以现有值补足未给出的字段
   * - ``peers``
     - AID 列表（为早期界面保留）：新出现的 AID 成为启用、长期有效、无单独限频的授权；未列出的 AID 的授权被删除；
       其余授权不变。同时给出 ``grants`` 时忽略此字段

应答：``{"services": [服务对象…], "service": 服务对象}``\ 。

错误：``no_such_service``\ （404）、\ ``bad_scope``\ 、\ ``personal_data_not_public``\ 、\ ``bad_engine``\ 、
``bad_limits``\ 、\ ``bad_grants``\ 、\ ``duplicate_grant``\ 、\ ``too_many_grants``\ （至多 500 条）、
``aid_required``\ 、\ ``bad_aid``\ 、\ ``bad_label``\ 、\ ``bad_expires_at``\ 、\ ``bad_enabled``\ （均为 400）。

授权的添加、修改与撤销
~~~~~~~~~~~~~~~~~~~~~~

``POST /api/services/{key}/grants``\ ，正文 ``{"aid", "label"?, "expiresAt"?, "enabled"?, "limits"?}``\ ：
没有该 AID 的授权时添加一条（缺省为启用、长期有效、无单独限频，``addedAt`` 为当前时间）；已有时只修改给出的字段，
``expiresAt`` 与 ``limits`` 为 null 时清除。应答 ``{"grant": 授权对象, "service": 服务对象}``\ 。
错误同上。

``POST /api/services/{key}/grants/{aid}/revoke``\ ：删除该 AID 的授权。应答 ``{"service": 服务对象}``\ ；
没有该授权时为 404 ``no_such_grant``\ 。

授权与节点允许名单：共享范围为 ``people`` 的服务中处于有效状态的授权，其 AID 由 ANet Local 加入节点的允许名单；
授权停用、到期或被撤销后，在下一次同步时移除（到期由每 30 秒一次的检查发现）。ANet Local 只移除它自己加入的
AID，用户此前手工允许的对象不受影响。

单项服务的用量
~~~~~~~~~~~~~~

``GET /api/services/{key}/usage?hours=N``\ （``N`` 为 1 至 2160，缺省 24）：

.. code-block:: json

   {"key": "chat", "hours": 24, "since": 1796850000.0,
    "callers": [{"caller": "bafy…", "kind": "peer", "name": "王经理", "grant": "active",
                 "calls": 12, "failures": 1, "refused": 0, "limited": 3, "avgMs": 1840, "units": 5210,
                 "lastCall": 1796931400.2}],
    "totals": {"calls": 12, "failures": 1, "refused": 0, "limited": 3, "avgMs": 1840, "units": 5210}}

.. list-table::
   :header-rows: 1
   :widths: 18 82

   * - 字段
     - 含义
   * - ``caller``\ 、\ ``kind``
     - 调用方：卡片编号（``card``\ ）、AID（``peer``\ ）或本机来源（``local``\ ，如 ``app``\ 、\ ``node``\ ）
   * - ``name``
     - 卡片在这台 Mac 上的名称，或授权的备注；没有时为空字符串
   * - ``grant``
     - 仅 ``peer``\ ：该 AID 在本服务的授权状态，没有授权时为 null
   * - ``calls``
     - 执行了的调用数（含引擎出错的）
   * - ``failures``
     - 其中出错的调用数
   * - ``refused``
     - 被拒绝的调用数（``not_allowed`` 与 ``grant_expired``\ ）
   * - ``limited``
     - 超出限频的调用数（``rate_limited``\ ）
   * - ``avgMs``
     - 执行了的调用的平均耗时（毫秒）
   * - ``units``
     - 计量单位之和（视能力而定：词元数、字数、秒数、文件字节数或条数）
   * - ``lastCall``
     - 该调用方最后一次调用（含被拒绝与超限的）的时间

至多返回 200 个调用方，按 ``calls`` 从多到少排列。语音对话内部的识别、对话与合成另外各记一次，计入对应服务的用量。

限频与授权的执行
~~~~~~~~~~~~~~~~

能力主机（其他 ANet 用户经节点调用）、卡片网关（本人设备经局域网或 hub 调用，含 ``/v1/cap/…``\ 、\ ``/v2/voice/turn`` 与
``/v2/text/turn``\ ）与本机试用共用同一个检查（``Services.admit``\ ），位于权限检查之后、引擎执行之前。本人设备包括卡片与
手机，限频类别均为 ``card``\ ：

1. 权限：服务关闭时任何调用方均为 ``not_allowed``\ 。本人设备与本机调用在服务开启时获准。其他 ANet 用户：
   ``public`` 时获准，有效的授权提供其单独限频；``people`` 时须有授权，无授权或授权停用为 ``not_allowed``\ ，
   授权到期为 ``grant_expired``\ ；``mine`` 时为 ``not_allowed``\ 。
2. 限频，依次检查：``concurrent``\ （``retry_after`` 为 1）、\ ``perCallerPerMinute``\ 、\ ``totalPerMinute``\ 、
   ``perCallerPerDay``\ 。分钟窗口为最近 60 秒，在内存中计数，应用重启后清零；24 小时配额由用量表统计执行了的
   调用（加上正在执行的调用），应用重启后不丢失。``retry_after`` 为计数降到限额以下所需的秒数（向上取整，至少 1）。
3. 被拒绝与超限的调用都记入用量（``ok`` 为假，``error`` 为相应代码，耗时为 0），不计入分钟窗口与 24 小时配额。
4. 获准的调用占用一个并发名额，直到其用量记录写入之后才释放；引擎出错、调用被取消或调用方断开时同样释放。

错误到达调用方的方式：

.. list-table::
   :header-rows: 1
   :widths: 26 74

   * - 途径
     - 应答
   * - 本接口（``/api/try``）
     - HTTP 403 或 429，正文如“约定”所述，429 带 ``Retry-After``
   * - 能力主机（节点）
     - HTTP 403 ``{"error": "not_allowed"|"grant_expired"}``\ ；HTTP 429 ``{"error": "rate_limited", "retry_after": N}``
       并带 ``Retry-After``\ ，由节点转交调用方
   * - 卡片网关（A2A）
     - 任务状态 ``TASK_STATE_FAILED``\ ，``metadata`` 中 ``anet.reason`` 为错误代码，超限时另有
       ``anet.retry_after``
   * - 卡片网关（``/v2``\ ）
     - 在发送任何帧之前以 HTTP 403 或 429 应答，正文同“约定”，429 带 ``Retry-After``
   * - 卡片网关（``/v1/cap/…``\ ，0.2.1）
     - HTTP 403 或 429，正文同“约定”，429 带 ``Retry-After``

用量
----

``GET /api/usage?hours=N``\ （1 至 2160，缺省 24）：``hours``\ ；\ ``series``\ （按小时或按天：``t``\ 、\ ``calls``\ 、
``failures``）；\ ``byCapability``\ （``capability``\ 、\ ``calls``\ 、\ ``failures``\ 、\ ``avg_ms``\ 、\ ``max_ms``\ 、
``bytes_in``\ 、\ ``bytes_out``\ 、\ ``units``）；\ ``byCaller``\ （``caller``\ 、\ ``caller_kind``\ 、\ ``calls``\ 、
``failures``\ 、\ ``last``\ ，至多 50 个）；\ ``recent``\ （最近 30 次调用：``at``\ 、\ ``capability``\ 、\ ``caller``\ 、
``caller_kind``\ 、\ ``engine``\ 、\ ``ms``\ 、\ ``ok``\ 、\ ``error``）；\ ``totals``\ （``calls``\ 、\ ``failures``\ 、
``avgMs``）。此处 ``failures`` 包括被拒绝与超限的记录。

节点
----

``GET /api/node``：

.. list-table::
   :header-rows: 1
   :widths: 22 78

   * - 字段
     - 含义
   * - ``status``
     - ``running``\ 、\ ``aid``\ 、\ ``name``\ 、\ ``hub``\ 、\ ``hubState``\ （如 ``registered``\ ）、\ ``version``\ 、\ ``message``
   * - ``binary``\ 、\ ``dataDir``
     - 使用的 anet 命令与节点数据目录
   * - ``policy``\ 、\ ``allow``\ 、\ ``trust``\ 、\ ``publicCapabilities``
     - 节点的入站策略（经控制接口读取）
   * - ``managedPeers``
     - ANet Local 加入允许名单的 AID
   * - ``socket``\ 、\ ``sync``
     - 能力主机的套接字；上次同步的时间与问题

``POST /api/node/start``\ 、\ ``/stop``\ 、\ ``/restart``\ 、\ ``/sync``\ ：分别为 ``anet up``\ （未运行时）、
``anet stop``\ 、二者相继，以及按当前设置声明能力、更新公开能力与允许名单。应答同 ``GET /api/node``\ 。

节点初始化
~~~~~~~~~~

``POST /api/node/setup``\ ，正文 ``{"hub"?: "https://…", "name"?: "节点名称"}``\ 。依次完成五个步骤，每步给出结果；
重复调用不会改变已就绪的部分：不替换身份，不重复加入 hub，只有能力声明变化时才重启节点。

.. code-block:: json

   {"ok": false,
    "steps": [
      {"id": "installed", "outcome": "ok", "detail": "anet 0.3.9 (commit …)", "reason": "", "path": "/Users/…/.local/bin/anet"},
      {"id": "identity", "outcome": "ok", "detail": "bafy…", "reason": "",
       "advice": {"detail": "This identity has no recovery passphrase yet …", "command": "anet identity protect"}},
      {"id": "hub", "outcome": "needs_action", "detail": "give the hub's address and a name for this node (hub, name)",
       "reason": "hub_required", "command": "anet hub-register <hub> --name <name> --passphrase-later",
       "suggestedHub": "https://hub.agentnetwork.org.cn"},
      {"id": "running", "outcome": "ok", "detail": "", "reason": ""},
      {"id": "capabilities", "outcome": "ok", "detail": "", "reason": ""}],
    "node": {"status": {"running": true, "hubState": "registered"}}}

``outcome`` 的取值：``ok``\ （已就绪，未做任何事）、\ ``done``\ （本次完成）、\ ``needs_action``\ （ANet Local
无法用已安装的 anet 自动完成：``reason`` 为原因，``command`` 为用户或运营方须执行的命令，``detail`` 为说明）、
``failed``\ （尝试后失败）与 ``skipped``\ （前一步未就绪）。全部为 ``ok`` 或 ``done`` 时 ``ok`` 为真。``node``
同 ``GET /api/node``\ 。

.. list-table::
   :header-rows: 1
   :widths: 14 86

   * - 步骤
     - 做法（依据已安装 anet 自带的 ``anet help --all`` 与 ``anet guide setup``\ ）
   * - ``installed``
     - 运行 ``anet version``\ 。找不到命令时为 ``needs_action``\ （``anet_not_installed``\ ，由 ANet One 安装），
       其余步骤跳过
   * - ``identity``
     - 读取 ``anet doctor --json``\ （只读数据目录，不需要守护进程，至多 60 秒）。只要标准输出中有 JSON 报告即采用，
       与退出状态无关；标准错误单独读取，不影响解析。doctor 没有给出报告（超时、无法启动、没有 JSON）时，改用
       ``anet status --json`` 中的身份与 hub 状态继续后续步骤，该步骤带 ``source: "status"``\ ，并在 ``advice`` 中给出
       doctor 失败的原因（例如 ``anet doctor --json exited with status 2: …``\ ）与命令 ``anet doctor --json``\ 。
       状态中也没有身份时，该步骤为 ``failed``\ （``doctor_failed``\ ），``detail`` 为上述原因，其余步骤跳过。
       没有身份时运行 ``anet up``\ ：数据目录中没有节点时，第一次 ``anet up`` 以安全缺省值创建身份并启动节点。
       身份尚未设置恢复口令时附 ``advice``\ ：口令只能由用户在终端中以 ``anet identity protect`` 设置，接口不接收口令
   * - ``hub``
     - 已注册为 ``ok``\ 。已加入但尚未获准（例如按 AID 审核的 hub）时为 ``needs_action``\ ，不再重复加入。
       未加入且请求给出 ``hub`` 与 ``name`` 时，先确保节点运行，再运行
       ``anet hub-register <hub> --name <name> --passphrase-later``\ ；输出中有 ``anet-hub admit …`` 一行时为
       ``needs_action``\ （``hub_admission_pending``\ ，``command`` 为这一行，须交给 hub 的运营方）。未给出时为
       ``needs_action``\ （``hub_required`` 或 ``name_required``\ ，附 ``suggestedHub``\ ）。``hub`` 须为 https 地址
       （回环地址可用 http），``name`` 为 1 至 64 个字符
   * - ``running``
     - 控制接口应答为 ``ok``\ ，否则运行 ``anet up``
   * - ``capabilities``
     - 节点运行时按当前服务设置同步：在 ``modules.service`` 中声明 ANet Local 的能力、更新公开能力与允许名单
       （与 ``POST /api/node/sync`` 相同，遵守 ``config.json`` 的不变性规则）；节点配置随后列出全部能力为
       ``ok`` 或 ``done``

同一时间只执行一次初始化；``hub-register`` 至多等待 120 秒，``anet up`` 至多 60 秒。

模型服务商
----------

* ``GET /api/providers``：``minimax``\ （``configured``\ 、\ ``chatModel``\ 、\ ``voice``）、\ ``openai``\ （``configured``\ 、
  ``hasKey``\ 、\ ``baseURL``\ 、\ ``model``）与 ``apple``\ （``voice``\ 、\ ``voices``\ ：``id``\ 、\ ``name``\ 、
  ``language``\ 、\ ``quality``）。密钥不在应答中出现。
* ``POST /api/providers/{minimax|openai|apple}``\ ，正文 ``{"key"?, "chatModel"?, "voice"?, "baseURL"?, "model"?}``\ ；
  ``key`` 为空字符串时删除密钥。应答同 ``GET``\ 。错误：``no_such_provider``\ （404）、\ ``bad_key``\ 、\ ``bad_url``\ 、
  ``keychain_failed``\ 。
* ``POST /api/providers/{id}/test``：以一句固定问题（``apple`` 为一句合成）测试，应答 ``{"ok", "reply", "ms"}``\ 。
  错误：``provider_not_configured`` 及服务商返回的错误。

引擎
----

* ``GET /api/engines``：``mlx``\ （本机大模型：``state`` 为 ``absent``\ 、\ ``installing``\ 、\ ``installed``\ 、
  ``starting``\ 、\ ``running`` 或 ``failed``\ ，以及 ``detail``\ 、\ ``progress``\ 、\ ``port``\ 、\ ``model``\ 、
  ``installedModels``\ 、\ ``catalog``\ 、\ ``runtimeInstalled``\ 、\ ``startedAt``\ 、\ ``mirror``\ 、\ ``pid``）、
  ``intent``\ 、\ ``embedding``\ 、\ ``asr``\ 、\ ``tts`` 与 ``servers``\ （本机检测到的 OpenAI 兼容服务）。
* ``POST /api/engines/mlx/install``\ （``{"model"?}``）、\ ``/mlx/select``\ （``{"model"}``，运行中的模型先停止）、
  ``/mlx/start``\ 、\ ``/mlx/stop``\ 、\ ``/intent/start|stop``\ 、\ ``/embedding/start|stop``\ 、\ ``/asr/install``\ 。
  应答同 ``GET``\ 。错误：``bad_model``\ 、\ ``no_such_action``\ （404）、\ ``engine_unavailable``\ 。

设备
----

已配对的设备分两类（``kind``\ ）：``card``\ （ANet Card）与 ``phone``\ （以配对码配对的手机，0.2.1 新增）。两类都是本人设备：
限频类别为 ``card``\ （界面中称“本人设备”），用量记在设备编号名下（``caller`` 为设备编号，``caller_kind`` 为 ``card``\ ），
可以调用共享范围为“仅本人设备”的服务，包括个人记忆与录音存储。0.2.1 之前配对的设备均记为 ``card``\ ，升级时不需要任何操作。

* ``GET /api/cards`` 与 ``GET /api/devices``\ （相同）：``cards`` 与 ``devices``\ （同一列表，每项为 ``id``\ 、\ ``kind``\ 、
  ``name``\ 、\ ``enrolled``\ 、\ ``lastSeen``\ 、\ ``online``\ 、\ ``address``\ 、\ ``calls24h``\ 、\ ``hasSecret``\ 、\ ``aid``\ 、
  ``displayName``\ 、\ ``stateRev``\ 、\ ``contacts``\ 、\ ``pending``\ ），\ ``pairing``\ （卡片的配对窗口：``open``\ 、\ ``until``\ 、
  ``window``\ 、\ ``localNetwork``\ 、\ ``sessions``\ 、\ ``offers``\ ），\ ``offers``\ （配对码，见下），\ ``url``\ 、\ ``addresses``
  与 ``port``\ 。``cards`` 自 0.2.1 起也列出手机；只认识卡片的客户端应按 ``kind`` 区分。
* ``POST /api/cards/pair``\ （``{"seconds"?}``，30 至 600，缺省 180）开放卡片的配对窗口；\ ``POST /api/cards/pair/close`` 关闭；
  ``POST /api/cards/pair/{session}``\ （``{"accept": 布尔}``）确认或拒绝。应答同 ``GET``\ 。错误：``no_such_session``\ 。
* ``POST /api/cards/enroll``\ （``{"id", "name"?}``）手动登记卡片，应答 ``{"id", "secret", "url"}``\ ，密钥只返回这一次。
  错误：``id_required``\ 、\ ``bad_card_id``\ 、\ ``keychain_failed``\ 。
* ``POST /api/devices/{id}/rename``\ （``{"name"}``，至多 40 个字符）与 ``POST /api/devices/{id}/revoke``\ ：两类设备通用，
  应答同 ``GET``\ ；设备不存在时为 404 ``no_such_card``\ 。``/api/cards/{id}/rename`` 与 ``/api/cards/{id}/revoke`` 照旧可用。
  撤销设备时删除其请求密钥，其 AID 在下次同步时从节点的允许名单中移除（只移除 ANet Local 自己加入的条目）。
* ``GET /api/cards/{id}/state`` 与 ``POST /api/cards/{id}/state``\ （``{"name"?, "home"?, "phrases"?, "settings"?}``）：
  卡片状态文档（格式见 :doc:`card-protocol`\ ），另有 ``card``\ 、\ ``synced``\ 、\ ``pending``\ 。错误：``no_such_card``
  （404）、\ ``bad_name``\ 、\ ``bad_home``\ 、\ ``bad_phrases``\ 、\ ``bad_settings``\ 。状态文档、联系人与消息归档只涉及卡片。

配对码（手机）
~~~~~~~~~~~~~~

``POST /api/devices/pair-offer``\ （``{"kind": "phone", "name"?, "seconds"?}``）创建一次性配对码。``name`` 为这台手机在
这台 Mac 上的名称（至多 40 个字符；省略时采用手机在握手中提供的名称）；``seconds`` 为有效期，60 至 600，缺省 300。应答：

.. code-block:: json

   {"offer": {
     "id": "3f9a1c2b", "kind": "phone", "name": "工作手机", "state": "open",
     "secret": "q3Jv8Y0mXcR2b7tN5kLwZ1sA9dF4gH6jP0eU3iO8yTc",
     "createdAt": 1796542800, "expiresAt": 1796543100, "seconds": 300,
     "gateway": {"id": "a1b2c3d4", "service": "林的 MacBook Pro", "type": "_anet-gw._tcp",
                 "host": "Lins-MacBook-Pro.local", "addresses": ["192.168.1.20"], "port": 47300},
     "node": {"aid": "bafyrei…"},
     "inbox": {"aid": "bafyrei…", "name": "林的 MacBook Pro", "contract": "1.1"},
     "uri": "anet-local://pair?v=1&k=phone&o=3f9a1c2b&s=q3Jv…&g=a1b2c3d4&n=%E6%9E%97…&h=Lins-MacBook-Pro.local&a=192.168.1.20&p=47300&aid=bafyrei…&e=1796543100&ia=bafyrei…&in=%E6%9E%97…&ic=1.1",
     "qr": "<svg xmlns=\"http://www.w3.org/2000/svg\" …>…</svg>"}}

.. list-table::
   :header-rows: 1
   :widths: 18 82

   * - 字段
     - 含义
   * - ``secret``
     - 一次性口令：32 个随机字节，以不带填充的 base64url 表示（43 个字符）。只在本应答中出现，只保存在 ANet Local 的内存中，
       不写入磁盘与日志；应用重启后全部配对码作废。
   * - ``gateway``
     - 手机寻找网关的依据：Bonjour 实例名 ``service``\ （类型 ``_anet-gw._tcp``\ ，TXT 记录 ``id`` 与 ``gateway.id`` 相同）、
       Bonjour 主机名 ``host``\ （没有时为空字符串）、这台 Mac 的局域网 IPv4 地址 ``addresses`` 与端口 ``port``\ 。
   * - ``node.aid``
     - 这台 Mac 的节点 AID，手机离开局域网时经 hub 联系它；节点尚无身份时为空字符串，此时手机只能在局域网内调用。
   * - ``inbox``
     - 0.3.2 新增。手机可以随同这一配对码加入的本机 ANet Inbox：``aid``\ 、\ ``name``\ 、\ ``contract``\ ；没有这样的
       Inbox 时为 ``null``\ 。见下文“同一配对码加入 ANet Inbox”。
   * - ``uri``
     - 同一内容的紧凑形式，作为二维码的内容，见下表。
   * - ``qr``
     - ``uri`` 的二维码（纠错等级 M），SVG 文档：白底黑色模块，每个模块一个单位，四周留四个模块的空白。界面应在白色背景上
       显示，深色外观下也不反色。

``uri`` 的参数（值按 UTF-8 百分号编码；客户端忽略不认识的参数）：

.. list-table::
   :header-rows: 1
   :widths: 10 90

   * - 参数
     - 含义
   * - ``v``
     - 格式版本，``1``
   * - ``k``
     - 设备类别，``phone``
   * - ``o``
     - 配对码编号（8 位十六进制）
   * - ``s``
     - 一次性口令（base64url，43 个字符）
   * - ``g``
     - 网关编号（8 位十六进制）
   * - ``n``\ 、\ ``h``
     - Bonjour 实例名与主机名
   * - ``a``
     - IPv4 地址，以逗号分隔
   * - ``p``
     - 网关端口
   * - ``aid``
     - 这台 Mac 的节点 AID（可为空）
   * - ``e``
     - 失效时间（Unix 秒，以这台 Mac 的时钟为准）
   * - ``ia``
     - 0.3.2 新增，可省略。本机 ANet Inbox 的 AID
   * - ``in``
     - 0.3.2 新增，可省略。该 Inbox 的名称（UTF-8，至多 32 字节）
   * - ``ic``
     - 0.3.2 新增，可省略。该 Inbox 实现的契约版本（``1.1``\ ）

规则：

* 一个配对码只能配对一台手机；状态为 ``open``\ （有效）、\ ``used``\ （已配对）、\ ``expired``\ （到期）或 ``withdrawn``\ （已撤销）。
  同时有效的配对码至多 8 个，创建第九个时撤销最早的一个。同一配对码累计收到五次错误的证明后自动撤销。
* ``GET`` 应答中的 ``offers`` 按创建时间倒序列出配对码（``id``\ 、\ ``kind``\ 、\ ``name``\ 、\ ``createdAt``\ 、\ ``expiresAt``\ 、
  ``state``\ 、\ ``usedAt``\ 、\ ``device``\ ），不含口令；结束超过十分钟的配对码不再列出。
* ``POST /api/devices/pair-offer/{id}/withdraw`` 撤销配对码，应答同 ``GET``\ 。错误：``no_such_offer``\ （404）。
* 创建时的错误：``bad_kind``\ （400，配对码只用于手机）、\ ``bad_name``\ （400）。
* 手机的握手（``/v1/pair/hello`` 与 ``/v1/pair/confirm``\ ）见 :doc:`card-protocol` 的“身份与配对”第 4 条；手机端的实现为
  Swift 包 ``ANetLocalClient``\ （见 :doc:`anet-local` 的“手机”）。

同一配对码加入 ANet Inbox
~~~~~~~~~~~~~~~~~~~~~~~~~

0.3.2 起，一个配对码同时把手机加入这台 Mac 上的 ANet Inbox 的设备组，手机不需要再扫描 Inbox 自己的配对文本
（``anet-inbox:1;…``\ ）。条件：本机 Inbox 已安装并运行，实现契约 1.1 或更高版本，其节点已有身份，且设置
``inbox.pairedDevices`` 为真（见下文“设备组同步”）。条件不满足时，配对码与 0.3.1 逐字相同，``inbox`` 为 ``null``\ 。

**二维码内容**\ 。在原有参数之后依次追加 ``ia``\ 、\ ``in`` 与 ``ic``\ ：

.. code-block:: text

   anet-local://pair?v=1&k=phone&o=<o>&s=<s>&g=<g>&n=<n>&h=<h>&a=<a>&p=<p>&aid=<aid>&e=<e>&ia=<Inbox AID>&in=<Inbox 名称>&ic=<契约版本>

* 三个参数同时出现或同时省略；出现时位于 ``e`` 之后，解析不依赖参数顺序。``v`` 仍为 ``1``\ ，其余参数的含义与取值不变。
* 值按 UTF-8 百分号编码，不编码的字符为 ASCII 字母、数字与 ``-._~,``\ （与其他参数相同）。
* ``ia``\ ：Inbox 的 AID，格式同 ``aid``\ （``baf`` 开头的小写 base32，40 至 128 个字符）。装有 ANet One 的 Mac 上，
  Inbox 与 ANet Local 使用同一个 anet 节点，``ia`` 通常等于 ``aid``\ ；手机不应依赖两者相等或不等。
* ``in``\ ：Inbox 的名称，至多 32 字节（超出时在字符边界截断并以“…”结尾）；Inbox 没有名称时为这台 Mac 的名称，
  因此不会为空。
* ``ic``\ ：Inbox 实现的契约版本，形如 ``主版本.次版本``\ ，目前为 ``1.1``\ 。

示例（AID 为虚构值）：

.. code-block:: text

   anet-local://pair?v=1&k=phone&o=3f9a1c2b&s=q3Jv8Y0mXcR2b7tN5kLwZ1sA9dF4gH6jP0eU3iO8yTc&g=a1b2c3d4&n=%E6%9E%97%E7%9A%84%20MacBook%20Pro&h=Lins-MacBook-Pro.local&a=192.168.1.20&p=47300&aid=bafyreidm3c7aqp2tq5x4lwn6hy2gk7m4zr5ub3vj6sefa2wqk6ul7xcnde&e=1796543100&ia=bafyreidm3c7aqp2tq5x4lwn6hy2gk7m4zr5ub3vj6sefa2wqk6ul7xcnde&in=%E6%9E%97%E7%9A%84%20MacBook%20Pro&ic=1.1

**兼容**\ 。不认识这三个参数的手机按“客户端忽略不认识的参数”的规则跳过它们，与 0.3.1 完全相同地完成配对；确认应答中
新增的 ``inbox`` 字段同样被忽略（``ANetLocalClient`` 自 0.2.1 起即如此，集成测试覆盖这一情形）。二维码只是变长，示例中
多约 90 个字符。早于 0.3.2 的 ANet Local 不产生这些参数。

**确认应答**\ 。``POST /v1/pair/confirm`` 的 200 应答在本机 Inbox 满足上述条件时增加 ``inbox``\ ：

.. code-block:: json

   {"ok": true, "name": "林的 MacBook Pro", "id": "a1b2c3d4", "card": "PH3A9F1C", "kind": "phone",
    "inbox": {"aid": "bafyrei…", "name": "林的 MacBook Pro", "contract": "1.1", "member": true}}

ANet Local 在保存配对之后、应答之前把手机加入 Inbox 的设备组：只尝试一次，每次本机调用至多 3 秒（另一次同步正在进行时
先等它结束，其每次调用至多 5 秒）；失败不影响配对。
``member`` 为真表示手机此刻已在设备组中；手机握手时没有提供 AID（``card_aid``\ ）、Inbox 拒绝或暂时无法写入时为假，
后者在下一次同步时重试（见下文“设备组同步”）。确认时 Inbox 不满足条件（未安装、未运行、契约低于 1.1、节点没有身份、
开关关闭）则没有 ``inbox`` 字段。同一会话重复确认时返回相同形式的应答。

**ANet Local 为手机登记的内容**\ ：``kind`` 为 ``phone``\ ，契约 ``1.1``\ ，特性 ``ask``\ 、\ ``result``\ 、\ ``status``\ 、
``task``\ 、\ ``question``\ 、\ ``multi`` 与 ``pull``\ （Inbox 不调用手机，手机以 ``sync`` 取回消息），名称为手机在这台 Mac 上的
名称。手机以 ``hello`` 声明的版本、特性、限制与名称取代这些初始值，ANet Local 此后只在用户于这台 Mac 上为手机改名时
更新名称；撤销手机（包括手机经 ``/v2/device/forget`` 自行解除配对）时把它移出设备组。

**手机端的步骤**\ ：

1. 解析二维码。``ia``\ 、\ ``in``\ 、\ ``ic`` 齐全、``ia`` 为合法 AID、``ic`` 的主版本为 1 且次版本不小于 1 时，记下这个 Inbox；
   否则视为没有 Inbox。
2. 照常与 ANet Local 握手，并在 ``POST /v1/pair/hello`` 中提供手机自己的 AID（``card_aid``\ ）：没有 AID 的手机不能加入
   Inbox。Inbox 以 daemon 验证的调用方（``X-ANet-Caller``\ ）识别设备，手机之后必须以同一 AID 调用 Inbox。
3. 确认成功、应答中 ``inbox.member`` 为真时，以 ``inbox.aid`` 与 ``inbox.name``\ （与 ``ia``\ 、\ ``in`` 相同；不同时以应答为准）
   收养该 Inbox：不调用 ``inbox.pair/1``\ ，直接经 ``inbox.query/1`` 发送
   ``{"op": "hello", "contract": "1.1", "features": [...], "name": ...}``\ ，然后以 ``{"op": "sync"}`` 取回消息。
4. 应答没有 ``inbox`` 或 ``member`` 为假时不收养。手机之后可以另行扫描 Inbox 的配对文本，或以新的配对码重新配对
   （同一 AID 沿用原设备编号，ANet Local 再次把它加入设备组）。
5. ``hello`` 被 Inbox 以 ``not_owner`` 拒绝（例如 Inbox 的数据被重置）时，手机放弃收养并提示用户重新配对。

联系人、消息与任务
------------------

* ``GET /api/contacts``：``cards``\ （``id``\ 、\ ``name``\ 、\ ``displayName``\ 、\ ``aid``\ 、\ ``contacts``）。
  ``POST /api/contacts/{card}/delete``\ （``{"aid"}``）删除一位联系人，应答同 ``GET``\ 。错误：``aid_required``\ 、
  ``no_such_card``\ 、\ ``no_such_contact``\ 。
* ``GET /api/messages``：``conversations``\ （``card``\ 、\ ``cardName``\ 、\ ``peer``\ 、\ ``peerName``\ 、\ ``count``\ 、
  ``voice``\ 、\ ``last``）。
* ``GET /api/messages/thread?card=&peer=``：``card``\ 、\ ``peer``\ 、\ ``peerName``\ 、\ ``messages``\ 。
* ``GET /api/messages/audio?card=&id=``：``mime``\ （``audio/wav``）、\ ``data_b64``\ 、\ ``ms``\ 。错误：``no_audio``\ （404）。
* ``GET /api/tasks``：``tasks``\ ，卡片收发的任务请求及其回答。

ANet Inbox
----------

* ``GET /api/inbox/panel``：本机 ANet Inbox 的面板；未安装时为 ``{"installed": false}``\ ，未运行时为
  ``{"installed": true, "running": false, "error"}``\ 。
* ``POST /api/inbox/answer``\ （``{"id", "inbox", "choice", "hold"}``）与 ``POST /api/inbox/send``\ （``{"text", "inbox"}``）
  转交本机 ANet Inbox。错误：``inbox_not_installed``\ 、\ ``inbox_not_running``\ 、\ ``inbox_no_answer``\ 。
* ``POST /api/inbox/nudge``：唤醒局域网内的已配对卡片，应答 ``{"cards": […]}``\ 。
* ``POST /api/inbox/pair``\ （``{"text": "anet-inbox:1;…", "cards"?: [卡片编号]}``）：为已配对卡片加入一个 ANet Inbox。
  错误：``missing_text``\ 、\ ``bad_pair_text``\ 、\ ``pair_text_expired``\ （410）、\ ``no_card_with_identity``\ （409）、
  ``too_many_cards``\ 、\ ``inbox_unreachable``\ 、\ ``pair_refused``\ 、\ ``node_not_running``\ 。
* ``GET /api/inbox/devices``\ （0.3.2 新增）：已配对设备在本机 Inbox 设备组中的状态，即最近一次同步的结果；读取时不访问
  Inbox。``POST /api/inbox/devices/sync``\ （0.3.2 新增）立即同步一次，应答同 ``GET``\ ；每次本机调用至多 10 秒。

设备组同步
~~~~~~~~~~

0.3.2 起，ANet Local 让本机 Inbox 的设备组与这里配对的卡片和手机保持一致，本机的智能体（ANet One、Claude Code 等）
因此能把进度、消息与待确认请求送到这些设备。开关为设置 ``inbox.pairedDevices``\ （缺省真）。

本机 Inbox 与 ANet Local 使用同一个 anet 节点，Inbox 不接受自己的节点作为设备，ANet Local 因此不能以登记者
（``registrar``\ ）身份对它调用 ``inbox.pair/1`` 或 ``hello``\ ，而是使用 Inbox 的本机接口
（``~/.anet-inbox/run/inbox.sock``\ ）：

* ``GET /v1/status``\ ：读取 Inbox 的 ``aid``\ 、\ ``name``\ 、\ ``version``\ 、\ ``contract`` 与设备组 ``devices``\ 。
* ``POST /v1/devices``\ ：加入设备，或替换已有设备的记录（类别、名称、契约版本、特性、限制）。卡片为
  ``{"aid", "kind": "card", "name", "contract": "1.0", "features": ["ask"]}``\ （当前固件），手机为
  ``{"aid", "kind": "phone", "name", "contract": "1.1", "features": ["ask", "result", "status", "task", "question", "multi", "pull"]}``\ 。
  对卡片而言，这是登记者以 ``hello`` 声明特性的本机等价做法。
* ``POST /v1/devices/remove``\ （``{"aid"}``\ ）：移出设备组。Inbox 回答 ``unknown_device`` 时视为已经移出。

同步的时机：配对或撤销设备（包括手机自行解除配对）、设备报告新的 AID、改名或切换开关之后约 1 秒；ANet Local 启动后
一次；Inbox 从不可用变为可用时（安装或启动之后，ANet Local 在约 15 秒内察觉）；以及 ``POST /api/inbox/devices/sync``\ 。
手机配对的确认另外在应答之前同步一次（见“同一配对码加入 ANet Inbox”）。

规则：

* 只处理有 AID 的设备；没有 AID 的卡片在报告 AID 之后加入。
* ANet Local 按 AID 记下自己加入的设备（设置 ``inbox.managedDevices``\ ），只修改与移除这些设备。设备组中已有、并非由
  ANet Local 加入的设备（例如以 ``anet-inbox devices add`` 加入的卡片）保持原样，在 ``GET /api/inbox/devices`` 中显示为
  ``member`` 真、\ ``managed`` 假。
* 卡片第一次加入时，ANet Local 把 Inbox 作为带智能体标志的联系人（``"role": "agent"``\ ，名称为 Inbox 的名称）写入卡片
  状态文档：卡片只显示带此标志的联系人发来的待确认请求。用户之后删除这位联系人，ANet Local 不再写回。
* 更新：ANet Local 加入的设备在这里改名后，Inbox 中的名称随之改变；卡片的契约版本与特性不同于上述值时重新声明。手机以
  ``hello`` 声明的版本、特性与名称保持不变，除非用户在这里为它改名（只改名称）。更新时沿用 Inbox 记录的限制，可批准的
  最高风险只会保持或降低，从不提高。
* 移除：撤销设备、设备的 AID 改变或开关关闭时，ANet Local 加入的设备移出设备组；已不在设备组中的设备直接忘记。
* ANet Local 加入、后来在 Inbox 中被移除的设备，在下一次同步时重新加入：设备组以这里的配对为准。不希望某台设备
  接收消息时，在 Inbox 的路由策略中关闭该设备，或关闭 ``inbox.pairedDevices``\ 。
* 本机 Inbox 未安装、未运行、实现的契约低于 1.1（ANet Inbox 0.1.0：没有拉取设备、\ ``hello`` 与路由策略，卡片会收到不受
  预算限制的消息）或节点尚无身份时，设备组保持不变，日志中只记录一次，下一次变化时重试。配对从不因 Inbox 而失败，
  也不等待超过一次短尝试。

``GET /api/inbox/devices`` 的应答：

.. code-block:: json

   {"enabled": true, "state": "ok", "detail": "", "at": 1796542800,
    "inbox": {"aid": "bafyrei…", "name": "林的 MacBook Pro", "version": "0.2.0", "contract": "1.1"},
    "devices": [{"id": "AA74", "kind": "card", "aid": "bafyrei…", "name": "ANet Card AA74", "member": true, "managed": true},
                {"id": "PH3A9F1C", "kind": "phone", "aid": "bafyrei…", "name": "工作手机", "member": true, "managed": true}],
    "changes": {"added": 0, "updated": 0, "removed": 0}}

``devices`` 列出有 AID 的已配对设备（读到 Inbox 时才有内容），``member`` 为此刻是否在设备组中，``managed`` 为是否由
ANet Local 加入；``changes`` 为这一次同步的增、改、删数目；``inbox`` 在读到 Inbox 时出现，否则为 ``null``\ 。``state``\ ：

.. list-table::
   :header-rows: 1
   :widths: 22 78

   * - ``state``
     - 含义
   * - ``pending``
     - 本次启动后尚未同步
   * - ``ok``
     - 设备组与这里的配对一致
   * - ``off``
     - 开关关闭；ANet Local 加入的设备已移出
   * - ``not_installed``\ 、\ ``not_running``
     - 本机没有 Inbox，或 Inbox 没有运行；设备组未改变
   * - ``inbox_too_old``
     - Inbox 实现的契约低于 1.1，``detail`` 为其版本；设备组未改变
   * - ``no_identity``
     - Inbox 的节点尚无身份
   * - ``error``
     - 读到了 Inbox，但至少一项操作失败，``detail`` 为第一个错误代码（例如 ``bad_device``\ 、\ ``node_unavailable``\ ）；
       其余设备照常处理，失败的一项在下一次同步时重试

存储
----

* ``GET /api/storage``：``memory``\ （``count``\ 、\ ``chars``）、\ ``blobs``\ （``count``\ 、\ ``bytes``）、\ ``database``\ 、
  ``models``\ （字节）、\ ``path``\ 、\ ``items``\ （最近 50 条记忆）与 ``recordings``\ （最近 50 个文件）。
* ``POST /api/storage/memory``\ （``{"text", "kind"?}``）添加记忆；\ ``POST /api/storage/memory/{id}/delete`` 删除；
  ``POST /api/storage/blobs/{cid}/delete`` 删除文件。应答同 ``GET``\ 。错误：``text_required``\ 、\ ``bad_cid``\ 。
* ``POST /api/storage/recall``\ （``{"query"}``）：``{"items": [{id, text, kind, at, score, overlap}]}``\ 。

试用
----

``POST /api/try``\ ，正文 ``{"capability", "args"?: {…}, "files"?: [{"name", "mime", "data_b64"}]}``\ ：以本机调用方
（``app``\ ）执行一次能力调用，应答 ``{"result": {…}, "ms"}``\ 。错误为该能力的错误代码，例如 ``messages_required``\ 、
``text_required``\ 、\ ``not_allowed``\ （服务关闭）、\ ``engine_unavailable``\ 。

设置
----

``GET /api/settings``：``app.apiSocket``\ （缺省真）、\ ``apiSocketPath``\ 、\ ``llm.autostart``\ 、\ ``llm.mirror``\ 、
``llm.pypi``\ 、\ ``llm.source``\ 、\ ``inbox.wakeCards``\ 、\ ``inbox.pairedDevices``\ （缺省真，0.3.2 新增，见“设备组同步”）、
``ui.reduceMotion``\ 、\ ``launchAtLogin``\ （仅应用）、
``dataDir``\ 、\ ``log``\ 、\ ``version``\ 、\ ``secretsBackend``\ （``keychain`` 或 ``file``）与 ``mode``\ （0.3.0 新增）。

``POST /api/settings`` 修改 ``app.apiSocket``\ 、\ ``llm.autostart``\ 、\ ``llm.mirror``\ 、\ ``llm.pypi``\ 、\ ``llm.source``\ 、
``inbox.wakeCards``\ 、\ ``inbox.pairedDevices``\ 、\ ``ui.reduceMotion`` 与 ``launchAtLogin`` 中给出的值，应答同 ``GET``\ 。
``inbox.pairedDevices`` 须为布尔值，否则以 400 ``bad_setting`` 拒绝；值改变后立即同步设备组。关闭 ``app.apiSocket``
后套接字立即关闭，本次应答仍会送达；后台模式中套接字保持开启。后台模式中 ``"launchAtLogin": true`` 以 409
``login_item_managed_by_host`` 拒绝（见“应用操作”），其余字段照常保存。

权限
----

``GET /api/permissions``\ （0.3.0 新增）报告 macOS 当前允许这个进程做什么，以及不允许时用户应当怎样处理。
读取状态不会引起系统提示。后台核心不打开系统设置；ANet One 以 ``settingsURL`` 打开对应的设置页。

.. code-block:: json

   {"app": {"displayName": "ANet One Core", "bundleIdentifier": "cn.org.agentnetwork.anetlocal",
            "path": "…/ANet Local.app", "signature": "team", "mode": "background"},
    "localNetwork": {"state": "allowed", "detail": "", "checked": 1765432100.5, "needed": true,
                     "settingsURL": "x-apple.systempreferences:com.apple.preference.security?Privacy_LocalNetwork",
                     "instruction": ""},
    "speechRecognition": {"state": "notDetermined", "needed": false,
                          "settingsURL": "x-apple.systempreferences:com.apple.preference.security?Privacy_SpeechRecognition",
                          "onDevice": {"supported": true, "installed": true}, "instruction": ""},
    "keychain": {"backend": "keychain", "state": "ok", "service": "cn.org.agentnetwork.anetlocal", "fileItems": 0,
                 "instruction": ""}}

.. list-table::
   :header-rows: 1
   :widths: 22 78

   * - 项目
     - 取值与含义
   * - ``localNetwork.state``
     - ``allowed``\ 、\ ``denied`` 或 ``unknown``\ 。判断方法见 :doc:`anet-local` 的“卡片配对”：浏览自己的 Bonjour 广告，
       能看到即为允许；收到 ``PolicyDenied`` 或 10 秒内看不到即为未允许；10 分钟内答复过卡片的广播查询即为允许。
       ``instruction`` 在未允许时说明位置：“系统设置 > 隐私与安全性 > 本地网络”中的 ``app.displayName``\ 。
   * - ``speechRecognition.state``
     - ``authorized``\ 、\ ``denied``\ 、\ ``restricted`` 或 ``notDetermined``\ （TCC 中的语音识别授权）。ANet Local 不请求
       这项授权：本机语音识别使用 macOS 26 的 SpeechAnalyzer，在未授权时同样可用（见 :doc:`anet-local` 的“权限”），
       因此 ``needed`` 为假。``onDevice.installed`` 为假时应先安装识别模型（``POST /api/engines/asr/install``\ ）。
   * - ``keychain.state``
     - ``ok``\ 、\ ``locked``\ （macOS 因缺少用户会话拒绝了钥匙串操作，例如进程经 SSH 启动）、\ ``error <状态码>`` 或
       ``not used``\ （临时签名，密钥存于文件）。状态来自进程至今实际进行的钥匙串操作，读取本路由不访问钥匙串，
       不会引起提示。``fileItems`` 为仍在 ``secrets.json`` 中的密钥数；使用钥匙串时大于 0 表示迁移尚未完成
       （见 :doc:`anet-local` 的“密钥与数据”）。

待处理事项
----------

``GET /api/attention``\ （0.3.0 新增）返回 ``{"items": [...], "seq": N}``\ ：概览页与菜单栏面板曾经显示的待处理事项，
按紧急程度排列。每项含 ``code``\ 、\ ``severity``\ （``decision`` 需要用户决定，``problem`` 需要处理）、\ ``title``\ 、
``detail`` 与 ``actions``\ （可直接执行的接口调用：``title``\ 、\ ``method``\ 、\ ``path``\ 、\ ``body``\ ）；部分事项另有字段。

.. list-table::
   :header-rows: 1
   :widths: 30 70

   * - ``code``
     - 含义与附加字段
   * - ``pairing_request``
     - 一张卡片请求配对，等待在 Mac 上核对六位配对码。``session`` 为配对会话（``id``\ 、\ ``card``\ 、\ ``code``\ 、
       ``created`` 等，同 ``GET /api/cards`` 中的 ``pairing.sessions``\ ）；``actions`` 为确认与拒绝
       （``POST /api/cards/pair/{session}``\ ）。菜单栏应用在出现新的配对请求时弹出面板，后台核心改为列出此项
   * - ``local_network_denied``
     - 本地网络未获允许；``settingsURL`` 为系统设置的对应页面
   * - ``node_not_running``
     - ANet 节点未运行；动作为 ``POST /api/node/start``
   * - ``sync_failed``
     - 服务设置未能写入节点；动作为 ``POST /api/node/sync``
   * - ``gateway_not_listening``
     - 卡片网关未能监听端口；``detail`` 为原因
   * - ``capability_socket_failed``
     - 能力接口（节点调用本机能力的套接字）未能启动
   * - ``service_not_ready``
     - 一项已启用服务的引擎不可用；``service`` 为服务键，``detail`` 为原因

手机配对码（``POST /api/devices/pair-offer``\ ）由 ANet One 主动创建并显示，不列为待处理事项。ANet Inbox 的请求由
ANet One 直接从 Inbox 读取。

变化通知
--------

``GET /api/changes?since=N&wait=S``\ （0.3.0 新增）是长轮询：ANet Local 维护一个变化计数，界面显示的任何内容变化
（配对会话、设备、服务、引擎、用量、消息归档等）都使它增加。

* 不带 ``since`` 时立即应答当前计数。
* 带 ``since`` 时，计数大于 ``since`` 即应答，否则至多等待 ``wait`` 秒（缺省 25，最大 30）。
* 应答为 ``{"seq": N, "changed": 布尔, "attention": [...]}``\ ；``attention`` 与 ``GET /api/attention`` 的 ``items`` 相同，
  因此新的配对请求无需另一次请求即可显示。

客户端以上一次应答的 ``seq`` 作为下一次的 ``since``\ ；计数只在进程内有效，进程重新启动后从 0 开始，客户端发现
``seq`` 小于自己保存的值时应重新读取全部状态。

应用操作
--------

``POST /api/app/{action}`` 执行宿主进程的操作。可用的操作取决于运行方式，不可用时为 404 ``no_such_action``\ ：

.. list-table::
   :header-rows: 1
   :widths: 30 14 14 14 28

   * - 操作
     - 菜单栏
     - 后台
     - 无界面工具
     - 说明
   * - ``quit``
     - 是
     - 是
     - 是（0.3.0）
     - 见下文
   * - ``login-item``\ 、\ ``login-item-state``\ ；``GET /api/app/login-item``
     - 是
     - 是（只能移除）
     - 否
     - 见下文
   * - ``open-settings``\ （``{"page"?}``\ ）、\ ``close-panel``\ 、\ ``reveal``\ （``{"path"?}``\ ）、
       ``open-url``\ （``{"url"}``\ ，http 或 https）、\ ``open-system-settings``\ （``{"pane": "localNetwork"|"loginItems"}``\ ）、
       ``copy``\ （``{"text"}``\ ）、\ ``api-socket``\ （``{"enabled"}``\ ）、\ ``window-geometry``\ 、
       ``snapshot``\ （``{"surface"?, "page"?, "path"?, "delay"?}``\ ）
     - 是
     - 否
     - 否
     - 打开窗口、显示面板、使用剪贴板或切换套接字的操作只在菜单栏应用中存在

**结束进程**\ ：``POST /api/app/quit``\ ，正文 ``{}`` 或 ``{"relaunch": false}``\ ，应答 ``{"ok": true, "pid": N, "relaunch": false}``\ 。
应答送出约 0.2 秒后，进程依次停止 Bonjour 广告与广播发现端口、本机大模型服务（仅限它自己启动的）、卡片网关端口、
能力套接字、接口套接字，删除实例锁文件，然后以状态 0 退出。ANet Local 在任何情况下都不会自行重新启动，
``{"relaunch": true}`` 以 400 ``relaunch_unsupported`` 拒绝：是否再次启动由宿主（ANet One 的启动代理）决定。
调用方以 ``app.pid`` 等待进程退出（通常在 1 秒内），之后即可启动另一个实例。``SIGTERM``\ 、\ ``SIGINT`` 与
``SIGHUP`` 引起同样的结束过程。

**登录项**\ ：``GET /api/app/login-item``\ （或 ``POST /api/app/login-item-state``\ ）应答
``{"enabled": 布尔, "status": "enabled"|"notRegistered"|"requiresApproval"|"notFound", "canEnable": 布尔, "mode"}``\ ，
即 ``SMAppService.mainApp`` 对本应用包报告的状态。``POST /api/app/login-item``\ （``{"enabled": 布尔}``\ ）注册或移除登录项，
应答同 ``GET``\ 。后台核心从不注册登录项（登录时由 ANet One 的启动代理启动它），``"enabled": true`` 以 409
``login_item_managed_by_host`` 拒绝；``"enabled": false`` 用于在迁移时清除独立安装留下的登录项。其他错误：
``enabled_required``\ （400）、\ ``login_item_failed``\ （500，``detail`` 为系统的说明）。
