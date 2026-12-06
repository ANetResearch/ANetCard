ANet 接入
=========

卡片通过用户的 ANet 节点调用 ANet 网络上的服务。本章说明已实现的部分：卡片上的 ANet 客户端、
网关上的终端接入程序 ``anet_bridge``，以及部署、登记与调试方法。后续的拆分方向见 :doc:`services`。

.. note::

   在 Mac 上，菜单栏应用 ANet Local（:doc:`anet-local`）取代 ``anet_bridge``：协议相同，卡片无需改动；
   首次启动时自动导入已登记的卡片并停用 ``anet_bridge`` 的启动项。``anet_bridge`` 仍适用于没有图形界面的网关主机。

结构
----

.. code-block:: text

   ANet Card ──签名 HTTP──▶ anet_bridge ──回环 A2A──▶ anet 守护进程 ──▶ hub ──▶ 服务提供者
   （设备凭据）            （终端接入）               （用户的 ANet 身份）

* **anet 守护进程**：标准 ANet 节点。它在回环地址上提供 A2A 1.0 接口（模块 ``a2a``），使用独立的本地令牌；
  该令牌只能以请求方身份发送任务，付款受代理限额约束（默认 0）。
* **anet_bridge**：与节点运行在同一台机器上，监听局域网端口（默认 47300），验证每个请求来自已登记的卡片，
  然后把请求原样转发到本地 A2A 接口。只转发 ``/a2a/v1/agents`` 下的 GET 与 POST。
* **卡片**：直接使用 A2A 协议。按能力列出提供者，发送能力调用或文本任务，读取任务结果。

请求签名
--------

每个请求携带以下首部，卡片密钥不在网络上传输：

.. list-table::
   :header-rows: 1
   :widths: 22 78

   * - 首部
     - 内容
   * - ``X-ANet-Card``
     - 卡片编号，例如 ``AA74``
   * - ``X-ANet-Time``
     - Unix 时间（秒）
   * - ``X-ANet-Nonce``
     - 32 位十六进制随机数，不重复使用
   * - ``X-ANet-Sign``
     - ``HMAC-SHA256(密钥, "ANETCARD-HMAC-SHA256\n" 方法 "\n" 路径 "\n" 时间 "\n" 随机数 "\n" 长度)`` 的十六进制

网关拒绝五分钟窗口之外的时间和重复的随机数。拒绝时返回 401 与网关的时钟，卡片据此校正后重试一次，
因此卡片在网络时间同步之前也能调用。局域网连接不加密：签名防止冒用与重放，但内容可被同一网络上的设备看到。
云端网关必须使用 TLS（卡片支持 ``https://`` 地址）。

卡片上的客户端
--------------

``firmware/main/anet.cc`` 提供：

* ``anet::Invoke``：能力调用（``skill`` 与 JSON 参数）或文本任务（``text``）。未指定提供者时，按能力列出
  名片已验证且免费的提供者（结果缓存 10 分钟），依次尝试最多三家；记住上次成功的提供者。
* 文件：能力调用可以附带文件（图像、音频等），文件内容在写请求时分块读取并编码为 A2A ``raw`` 部分，
  不需要一次放入内存。这是多模态服务的接口。
* ``anet::Submit``：在临时任务上执行能力调用并回调结果，供语音流程并行使用。
* 结果：能力调用返回服务的 JSON 对象（节点记录的 ``observed_state``）；文本任务返回回复文字。
* 内存：一次调用的缓冲在调用期间从堆中分配，调用串行执行；在 6 KB 栈的任务上也能调用。

语音流程中，每句识别出的文字同时发给 ``intent.classify``，结果记录在 ``vstatus``（``intent``、``intent_p``）
与日志 ``HC voice intent`` 中，与对话路由的判断并列。当前不改变路由。

部署网关（Mac）
---------------

1. 安装 anet 并加入 hub：

   .. code-block:: console

      $ anet init && anet up
      $ anet hub-register https://hub.agentnetwork.org.cn --name "ANet Card Gateway"

2. 安装终端接入程序（两个用户级 LaunchAgent：登录时启动节点，持续运行 ``anet_bridge``）：

   .. code-block:: console

      $ tools/anet_bridge/install_mac.sh

   卸载：``tools/anet_bridge/install_mac.sh uninstall``（节点数据与卡片密钥保留）。日志位于
   ``~/Library/Logs/anetcard-bridge.log``，每个请求一行，只记录卡片、路径、状态、字节数与耗时，不记录内容。

3. 为每张卡片登记密钥：

   .. code-block:: console

      $ ~/anet-node/anet_bridge.py enroll AA74
      enrolled AA74; load the secret on the card with: anet key @/Users/<user>/.config/anetcard/cards/AA74.key

   配置文件 ``~/.config/anetcard/bridge.json`` 与密钥文件的权限为 600。吊销：``anet_bridge.py revoke AA74``。

4. 在卡片串口控制台写入网关地址与密钥（``@文件`` 由 ``tools/mac/yaka_console.py`` 在本机读取后发送，不回显）：

   .. code-block:: text

      anet url http://10.7.7.62:47300
      anet key @~/.config/anetcard/cards/AA74.key

5. 在网关上自检：``anet_bridge.py call AA74 intent.classify '{"text":"明早八点提醒我交报告"}'``。

控制台命令
----------

.. list-table::
   :header-rows: 1
   :widths: 36 64

   * - 命令
     - 作用
   * - ``anet``
     - 状态：是否已配置、网关地址、调用与失败次数、上次错误
   * - ``anet url <地址>`` / ``anet url -``
     - 设置或清除网关地址
   * - ``anet key <64 位十六进制>`` / ``anet key -``
     - 设置或清除卡片密钥（使用 ``@文件``，不回显）
   * - ``anet whoami``
     - 网关背后的节点：名称、AID、hub 状态
   * - ``anet find <能力>``
     - 列出可用提供者
   * - ``anet call <能力> <JSON>``
     - 能力调用，打印结果
   * - ``anet intent <文字>``
     - 调用 ``intent.classify``，打印类别与概率
   * - ``anet ask <AID> <文字>``
     - 向指定 Agent 发送文本任务（等待最多 120 秒）
   * - ``anet filetest <字节数>``
     - 发送附带测试文件的能力调用，用于检查文件通道

实测
----

2026-12-06，网关为局域网内的 Mac（anet 0.3.9），提供者为 bmax、cmax、dmax 上的 ``intent.classify``：

* 卡片侧单次调用 1.4–2.4 s；节点侧 0.7–1.4 s；模型本身 20–65 ms。首次调用若需校正时钟，增加一次往返。
* 分类结果：“明早八点提醒我交报告”为 remind（0.9997），“今天天气怎么样”为 chat（0.9997），
  “我上次说的那家餐厅叫什么”为 recall（1.0），“把这件事交给会议助手整理一下”为 task（0.94）。
* 3000 字节测试文件形成 4316 字节请求；节点正确解析，提供者按策略拒绝（``files_count``，该能力不接受文件）。
* 语音流程中并行调用：意图结果在 1.4 s 内返回，早于对话路由的判断；辅助任务栈余量 2.8 KB。
  与 MiniMax 的 TLS 连接同时存在时，可用内存最低 13.8 KB，这是 :doc:`services` 中把云端连接收敛为一条的原因之一。
