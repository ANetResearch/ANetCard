ANet Card Firmware
==================

ANet Card 是基于 HiYaKa ESP32-C6 开发板的随身 ANet 入口。卡片负责交互、采音、录音落盘和联网；
语音识别、问答、长录音转写和 Agent 任务在云端完成，并通过 ANet 接入 Agent 网络。

当前版本为硬件检测固件 0.2.0：开机运行诊断流程，提供逐模组检测、双卡 NFC 与触觉链路，
以及用于比较各版本固件调度效果的压力基准。

.. toctree::
   :maxdepth: 2
   :caption: 入门

   bringup
   hardware-check
   benchmark

.. toctree::
   :maxdepth: 2
   :caption: 设计

   architecture
   boot-animation
   brand
