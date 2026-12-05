# ANet Card Firmware

ANet Card 是基于 HiYaKa ESP32-C6 开发板的随身 ANet 入口。卡片负责交互、采音、录音落盘和联网；语音识别、问答与语音合成由卡片直接调用 MiniMax 接口完成，Agent 任务将通过 [ANet](https://github.com/ANetResearch/ANet) 接入 Agent 网络。

当前版本为**产品固件 0.3.0**：锁屏与主页、按住 A 说话、随口问、静默记录（TF 卡存档、转写与摘要）、待办与提醒、灵动岛状态，以及熄屏浅睡眠与体感唤醒。逐模组硬件检测与压力基准保留在“设置 → 硬件检测”中。交互、语音流程、功耗与内存取舍见 `docs/product.rst`。

## 目录

| 路径 | 内容 |
|---|---|
| `firmware/` | ESP-IDF 6.1 工程（目标 ESP32-C6，16 MiB Flash，无 PSRAM） |
| `firmware/main/` | 应用、界面与各模组驱动 |
| `firmware/components/hiyaka_board/` | 引自 ChatChatTech/yaka mGBA 分支的板级代码（MIT，来源见 `NOTICE.md`） |
| `firmware/components/esp_codec_dev/` | Espressif esp_codec_dev 1.6.2（Apache 2.0） |
| `assets/` | ANet 品牌素材（笑脸、Agent Network 徽标、配色）与 Archivo 字体（OFL） |
| `tools/` | 素材生成、开机动画与状态动画编码、容器构建、远端烧录与串口日志脚本 |
| `tools/brand/` | ANet 品牌字形脚本与 ANet Card 字标、图形标 |
| `site/` | 素材预览站点中的产品设计方案与双卡原型页面 |
| `docs/` | Sphinx 文档（Read the Docs 布局） |
| `upstream/` | 本地参考检出（yaka、ANet、品牌页），不纳入版本库 |

## 构建与烧录

```sh
python3 tools/gen_assets.py      # 仅在修改品牌素材或字体后需要
tools/build.sh                   # 在固定 ESP-IDF 6.1 容器中构建
tools/flash_remote.sh            # 复制到接板的 Mac、烧录并抓取启动日志
```

存在 `build/bootanim.bin` 与 `build/uianim.bin` 时，`tools/flash_remote.sh` 同时把开机动画包烧录到 `bootanim` 分区（0x320000）、把笑脸状态动画包烧录到 `uianim` 分区（0xA20000），见 `docs/boot-animation.rst`。状态动画包由 `tools/make_uianim.py` 生成。

MiniMax 密钥与 Wi-Fi 凭据只通过串口写入卡片 NVS，不进入版本库，见 `docs/product.rst` 的“配置”一节。

`tools/flash_remote.sh` 默认通过 SSH 访问 `100.114.12.111`，串口默认取第一个 `/dev/cu.wchusbserial*`，可分别用 `ANETCARD_HOST` 与 `ANETCARD_PORT` 覆盖。两张卡时，第二张用 `ANETCARD_REUSE=1 ANETCARD_PORT=/dev/cu.wchusbserial110` 直接烧录已上传的镜像。Mac 端的准备步骤见 `docs/bringup.rst`。

## 硬件检测

开机默认运行诊断流程：先自动检测 I²C 总线、电池、姿态传感器、NFC、音频编解码器、TF 卡和 Wi-Fi，再引导操作者完成显示、按键、振动、灯光、扬声器、麦克风和姿态七项检测，随后可运行约 35 秒的压力基准，最后给出结果汇总。流程结束或按 B 返回后进入模块模式：两屏便当网格，每个模组可单独检测，包括双卡 NFC 互读互写与触觉链路（马达发送、加速度计接收）。开机时播放选定的开机动画（主页 `Boot` 磁贴中选择），Motion 页提供两步方向校准。

界面参照 [lilt](https://github.com/chhongzh/lilt) 的交互语言（弹簧动画、反色焦点、按下反馈与松开触发、页面推入、返回预览、加载点与提示条），采用 ANet 品牌配色，并为圆角玻璃保留安全区。

| 按键 | 作用 |
|---|---|
| 方向键 | 移动焦点 |
| A / PWR A | 确认（松开时触发） |
| B / PWR B | 返回（按下预览，松开返回）；任务运行中为取消 |

压力基准 `ANETCARD-STRESS/1` 同时运行 TF 视频播放、全双工音频、1 kHz 姿态采样、NFC 轮询、Wi-Fi 扫描与灯光马达，输出帧率、音频欠载、传感器迟到、CPU 占比、堆余量、温升与压降，并追加到 TF 卡的 `ANETCARD/BENCH.CSV`，用于比较各版本固件的调度效果。详见 `docs/benchmark.rst`。

串口命令（115200 波特）：`wifi <ssid> <password>`、`wifi-clear`、`key <...>`、`run <page> [action]`、`hsend <text>`、`hrecv [秒]`、`stats`、`report`、`coredump`、`coredump-erase`、`reboot`。每项结果以 `HC ...` 行输出。

## 素材与设计

[anetresearch.github.io/ANetCard](https://anetresearch.github.io/ANetCard/) 发布开机动画、笑脸状态动画（清晰版与像素版）、ANet Card 标志、产品设计方案与双卡交互原型。生成与发布流程见 `docs/brand.rst`。

## 许可

ANet Card 新增代码的许可待定。`firmware/components/hiyaka_board/` 沿用 MIT，`firmware/components/esp_codec_dev/` 沿用 Apache 2.0，Archivo 字体沿用 SIL OFL 1.1；ANet 标志与品牌素材的使用遵循 ANet 品牌规范。
