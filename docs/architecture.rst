架构
====

本章说明 HiYaKa 现有固件的结构、ANet Card 固件的组织方式，以及卡片与云端的分工。

运行模型
--------

ESP32-C6 上没有通用操作系统。固件是一个完整镜像：ESP-IDF（FreeRTOS 内核、驱动、Wi-Fi 与 TLS 协议栈）
与应用代码一起编译、链接，写入 Flash 后由芯片直接执行。

.. code-block:: text

   ROM 引导 ─▶ 二级引导 (0x0) ─▶ 分区表 (0x8000) ─▶ 应用 (ota_0 0x20000 或 ota_1 0x3E0000) ─▶ app_main()
                                                                      │
                                         FreeRTOS 任务：界面、按键、音频、存储、网络……

“运行一个新程序”即构建并烧录一个新的应用镜像，或通过网络更新写入备用应用分区（:doc:`ota`）。
从 TF 卡加载任意程序需要另行设计程序格式与加载器，当前产品不需要这一层。

HiYaKa 现有两条固件线
---------------------

.. list-table::
   :header-rows: 1
   :widths: 18 41 41

   * -
     - ``main`` 分支
     - ``mGBA`` 分支（v0.2.0，已实板验证）
   * - 基础
     - 小智 xiaozhi-esp32 v2.5.2 分叉，ESP-IDF 6.1
     - 独立 ESP-IDF 6.1 C 工程，内嵌 mGBA 0.10.5
   * - 用途
     - AI 语音对话与本地录音的产品固件
     - YaKa Arcade 游戏机，TF 加载 GBA 卡带
   * - 结构
     - 小智 Application、AudioService、MQTT/WebSocket 协议、MCP、LVGL、OTA；
       ``main/yaka`` 产品内核（单写入者状态机、十类端口、有界队列、可靠录音、OTA 保障）
     - ``app_main`` → 板级初始化 → 菜单 → mGBA 核心；PARLIO 驱动屏幕、ADC 按键、ES8311 播放、TF
   * - 证据等级
     - L0（仅构建与宿主测试），板级引脚为首板前版本
     - 实板验证：显示、按键、扬声器、TF、存档
   * - 对 ANet Card 的价值
     - 产品内核的状态与可靠性设计可借鉴
     - 板级代码与引脚表是实板真值，ANet Card 直接复用

两条线的引脚存在差异：首板实际为 172×320 屏（LCD 数据与时钟引脚对调、需要合成时钟编码）、
QMI8658A 地址 0x6B、音频 MCLK 与 DOUT 对调。ANet Card 以 mGBA 分支的 ``config.h`` 为准。

ANet Card 固件结构
------------------

.. code-block:: text

   firmware/
     components/hiyaka_board/   板级：PCA9557 安全态、PARLIO 屏幕传输、ADC
     components/esp_codec_dev/  ES8311 / ES7210 编解码器驱动
     main/
       hw.h                     硬件层接口：每个模组独立初始化、独立降级
       board.cc display.cc leds.cc audio.cc imu.cc nfc.cc storage.cc net.cc
       gfx.cc                   帧缓冲、品牌配色、字体、图标、抗锯齿圆角、反色焦点
       ui.cc                    界面运行时：页面栈、弹簧动画、焦点搜索、后台任务、提示条、对话框
       app.cc                   当前应用：诊断流程、模块网格与各检测页
       haptic.cc                触觉链路编解码（马达发送、加速度计接收），单字节与短文本
       bootanim.cc              开机动画播放（bootanim 分区，分带窗口增量帧）
       stress.cc                压力基准负载与指标
       console.cc               串口命令
   tools/
     make_bootanim.py           开机动画编码器（像素化、分带窗口、按时丢帧、预览）
     make_status.py             笑脸状态动画循环（清晰版与像素版）
     brand/anet_card.py         ANet Card 字标与图形标（品牌条带字形）
     build_site.py              素材预览站点；publish_site.sh 发布到 gh-pages
   site/                        设计方案与交互原型页面

硬件层、界面运行时与应用层分离。后续产品固件保留 ``ui.cc`` 并替换 ``app.cc``，按需求增加任务；
任务优先级与总线使用的每次调整，用 :doc:`benchmark` 在同一张卡上比较：

- 输入任务产生“开始说话”“开始录音”“标记此刻”等事件；
- 录音任务持续采音，经有界队列交给存储任务分段写卡，断网不影响录音；
- 网络任务负责上传、语音会话和收取 Agent 结果；
- 界面区分“已录到卡上”“已上传”“Agent 处理中”，让用户知道何时可以离开。

卡片与云端分工
--------------

.. list-table::
   :header-rows: 1
   :widths: 22 78

   * - 位置
     - 职责
   * - 卡片
     - 按键、显示、采音与播放、录音落盘、断网排队、保存任务编号与最近结果
   * - 云端语音网关
     - 语音识别、问答、语音合成、长录音转写；短问答流式返回，长任务凭编号稍后取回
   * - 云端 ANet 节点
     - 以用户授权的 ANet 身份发现 Agent、委派任务、接收进度与结果，需要补充信息时把问题送回卡片

ANet 节点是 Go 编写的单一守护进程，在本机提供 A2A 与 MCP 接口，消息签名并密封后经 hub 转发。
卡片资源（无 PSRAM、约 450 KB 内部内存）不适合直接运行节点，因此第一版由卡片配对一个用户控制的云端节点：
卡片用设备凭据连接网关，网关调用节点完成 ANet 任务。端到端加密从节点开始，配对关系需要在卡片上可见、可解绑。
