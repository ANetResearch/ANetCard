ANet Card Firmware
==================

ANet Card 是基于 HiYaKa ESP32-C6 开发板的随身 ANet 入口。卡片负责交互、采音、录音落盘和联网，
语音识别、问答与语音合成目前由卡片直接调用 MiniMax 接口完成；卡片已可经用户的 ANet 节点调用 ANet 网络上的服务
（:doc:`anet`），并将逐步拆分为轻终端（:doc:`services`）。用户的 MacBook 通过菜单栏应用 ANet Local
（:doc:`anet-local`）成为个人能力节点与卡片网关。

当前版本为固件 0.4.2：在 0.3 版的锁屏与主页、按住说话、随口问、静默记录与摘要、待办与提醒、灵动岛状态
和熄屏浅睡眠之上，增加经 ANet hub 的卡片间文字与语音消息、当面添加联系人、与 ANet Local 的状态同步，
以及签名的网络更新与网页刷写（:doc:`ota`）。硬件检测与压力基准保留在“设置 → 硬件检测”中，
另有独立的硬件检测固件。

.. toctree::
   :maxdepth: 2
   :caption: 入门

   product
   bringup
   hardware-check
   ota
   benchmark
   s3

.. toctree::
   :maxdepth: 2
   :caption: 设计

   interaction
   nearby
   passing
   link
   games
   cartridges
   angler
   standby
   memory
   context
   context-server
   services
   card-protocol
   anet-local
   local-core-api
   anet
   architecture
   boot-animation
   brand

.. toctree::
   :maxdepth: 1
   :caption: 其他

   news
