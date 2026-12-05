ANet Card Firmware
==================

ANet Card 是基于 HiYaKa ESP32-C6 开发板的随身 ANet 入口。卡片负责交互、采音、录音落盘和联网，
语音识别、问答与语音合成由卡片直接调用 MiniMax 接口完成。

当前版本为产品固件 0.3.0：锁屏与主页、按住说话、随口问、静默记录与摘要、待办与提醒、灵动岛状态，
以及熄屏浅睡眠。硬件检测与压力基准保留在“设置 → 硬件检测”中。

.. toctree::
   :maxdepth: 2
   :caption: 入门

   product
   bringup
   hardware-check
   benchmark

.. toctree::
   :maxdepth: 2
   :caption: 设计

   architecture
   boot-animation
   brand
