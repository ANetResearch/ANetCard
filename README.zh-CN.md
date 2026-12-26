<!-- GitHub 每个仓库只渲染一个 README。README.md 与 README.zh-CN.md 须同步更新。 -->
<p align="right">
  <a href="./README.md" hreflang="en">English</a> | <strong>简体中文</strong>
</p>

<p align="center">
  <img src="assets/readme/banner.jpg" alt="ANet Card" width="100%">
</p>

<p align="center">
  <strong>接入 Agent 网络 ANet 的随身个人入口。</strong>
</p>

<p align="center">
  <a href="https://github.com/ANetResearch/ANetCard/releases"><img alt="固件 0.6.2" src="https://img.shields.io/badge/firmware-0.6.2-E93024?style=flat-square"></a>
  <a href="https://anetresearch.github.io/ANetCard/flash.html"><img alt="网页刷写" src="https://img.shields.io/badge/web%20flasher-Chrome%20%7C%20Edge-0D0D0F?style=flat-square"></a>
  <a href="docs/index.rst"><img alt="文档" src="https://img.shields.io/badge/docs-Sphinx-0D0D0F?style=flat-square"></a>
  <a href="https://anetresearch.github.io/ANetCard/"><img alt="项目站点" src="https://img.shields.io/badge/site-GitHub%20Pages-0D0D0F?style=flat-square"></a>
  <img alt="ESP32-C6，ESP-IDF 6.1" src="https://img.shields.io/badge/ESP32--C6-ESP--IDF%206.1-3A3F47?style=flat-square">
</p>

<p align="center">
  <a href="https://anetresearch.github.io/ANetCard/flash.html">网页刷写</a> ·
  <a href="#快速开始">快速开始</a> ·
  <a href="#架构">架构</a> ·
  <a href="#文档">文档</a> ·
  <a href="https://github.com/ANetResearch/ANetCard/releases">发布归档</a>
</p>

# ANet Card

**ANet Card** 是一款随身携带的掌上设备，作为接入 Agent 网络 [ANet](https://github.com/ANetResearch/ANet) 的个人入口与轻量节点。设备基于 HiYaKa ESP32-C6 开发板构建，运行以 ESP-IDF 6.1 开发的 C/C++ 固件，提供语音问答、口述待办与提醒、TF 卡静默录音（事后转写与摘要），以及卡片之间端到端密封的文字与语音消息。通过与用户 Mac 上的菜单栏应用 **ANet Local** 配对，卡片可在局域网内同步配置与联系人，并使用这台 Mac 提供的服务。

## 最新动态

- **2026-12-27** · 开发中（分支 `wp/s3`）：**记忆**。卡片保存值得长期记住的内容，加密存放在自己的 Flash 中；主人按键同意后，可交给电脑上的 AI 工具（`tools/context` 中的 MCP 服务）。见 [docs/context.rst](docs/context.rst)。
- **2026-12-26** · 开发中（分支 `wp/s3`）：面向下一块主板 YaKa v4.0 的 **ESP32-S3** 固件，含十个游戏，并可运行 TF 卡中的 GB、GBC、GBA 游戏文件（内核基于 [mGBA](https://github.com/mgba-emu/mgba)，不附带任何游戏），见 [docs/s3.rst](docs/s3.rst)、[docs/games.rst](docs/games.rst) 与 [docs/cartridges.rst](docs/cartridges.rst)。
- **2026-12-13** · 固件 **0.6.2**：修复 0.6.0 在锁屏页约每 50 分钟一次的自动重启与完整 TLS 握手时的看门狗警告；卡片接受 ANet 连接 v2 投递凭证的新键。
- **2026-12-12** · 固件 **0.6.0**：免打扰时段内到达的请求不发声、不亮屏，留待查看；智能体的自由文本问题可在卡片上语音作答；卡片向本机核心声明其 ANet Inbox 功能，ANet Local 0.3.3 将其登记到 ANet Inbox。
- **2026-12-09** · 固件 **0.5.0**：智能体请求（ANet Inbox）的确认与通知页面，支持局域网唤醒；三档待机与闹钟；不经 Wi-Fi 的卡片近场连接；回答与对话页使用大字体；可用内存增加约 30 KB，新增“运行模式”设置，取信周期之间沿用 TLS 会话。从 0.4 经网络更新的卡片保留 0.4 版分区表，用网页刷写工具完整刷写一次即启用大字体。见 [docs/memory.rst](docs/memory.rst) 与 [docs/ota.rst](docs/ota.rst)。
- **2026-12-07** · 固件 **0.4.2**：网页刷写与网络更新默认从境内镜像 [agentnetwork.org.cn/card](https://agentnetwork.org.cn/card/) 获取固件，GitHub Pages 作为备用；下载中断后可从断点继续。见 [docs/ota.rst](docs/ota.rst)。
- **2026-12-06** · 固件 **0.4.1**：签名网络更新与自动回滚、浏览器[网页刷写](https://anetresearch.github.io/ANetCard/flash.html)，以及独立的硬件检测固件。见 [docs/ota.rst](docs/ota.rst)。
- **2026-12-06** · 卡片之间经 ANet hub 收发文字与语音消息，附签名送达回执；联系人当面添加。见 [docs/card-protocol.rst](docs/card-protocol.rst)。
- **2026-12-05** · 产品固件 0.3.0：锁屏与主页、按住说话、静默记录与摘要、待办与提醒。见 [docs/product.rst](docs/product.rst)。
- **2026-12-05** · 硬件检测固件 0.2.0：逐模组引导检测与压力基准。见 [docs/hardware-check.rst](docs/hardware-check.rst)。

## 适用场景

- **离开桌面时的语音交互。** 按住 A 说话或轻按 A 提问，卡片以语音作答；口述待办与提醒，或将录音静默保存至 TF 卡，事后完成转写与摘要。
- **卡片之间的直接通信。** 与当面核验添加的联系人（至多 32 位）收发文字、快捷短语与语音消息；其他来源的消息一律拒收。
- **以用户自己的 Mac 为后端。** 与 ANet Local 配对后，同步设置、联系人与主页布局，语音对话等服务由用户自己掌控的设备提供。
- **在浏览器中安装与恢复。** 在桌面版 Chrome 或 Edge 中写入应用固件或硬件检测固件，无需安装工具。
- **来料检验与故障诊断。** 硬件检测固件执行自动检测、引导检测与压力基准，每项结果同时输出至串口。

## 核心能力

| 能力 | 作用 | 价值 |
|---|---|---|
| **语音** | 按住说话与轻按提问，以语音作答；口述待办与提醒；TF 卡静默录音，事后转写与摘要。 | 高频操作在熄屏、单手时即可完成，屏幕只承担确认与阅读。 |
| **卡片间消息** | 经 ANet hub 中继文字、快捷短语与语音消息，端到端密封，附签名送达回执；未送达的消息自动重发。 | 消息内容在传输中受到保护，发送方可确认对方已经收到。 |
| **当面添加联系人** | 同一网络中的两张卡片互相发现并显示相同的四位码，双方确认后互存为联系人，至多 32 位。 | 卡片只接受联系人与用户自己节点的任务和消息。 |
| **ANet 身份** | 卡片首次启动时生成自己的 ANet 身份（AID）；轻量节点 `anetlite`（Ed25519、X25519）封装任务并使用 hub 信箱。 | 私钥始终留存于卡片。 |
| **ANet Local** | macOS 菜单栏应用：以六位码与卡片配对，作为卡片在局域网中的网关，同步名称、主页布局、快捷短语、设置与联系人，并提供 `voice.turn/1` 等能力。 | 个人服务运行在用户自己掌控的设备上。 |
| **签名网络更新** | A/B 双应用分区；每个映像附带 ECDSA P-256 签名块（Secure Boot V2），卡片在切换前验证签名；新版本须通过自检，否则回到上一版本。 | 以其他密钥签名的映像不会经网络安装，更新失败时自动回滚；设置、联系人、消息与身份均保留。 |
| **网页刷写** | 在桌面版 Chrome 或 Edge 中经 Web Serial 写入应用固件或硬件检测固件（esptool-js 0.7.1，随站点提供）：逐文件核对 SHA-256，逐分区比对 MD5 并跳过一致分区，写入后回读校验。 | 无需安装工具；NVS 与存储分区不会被写入。 |
| **硬件检测固件** | 自动检测（I²C 总线、电池、IMU、NFC 控制器、音频编解码器、TF 卡、Wi-Fi），引导检测（显示、按键、振动、灯光、扬声器、麦克风、姿态），约 35 秒的压力基准与模块视图。 | 来料检验与故障诊断可重复执行，结果同时显示在屏幕与串口。 |

## 架构

<p align="center">
  <img src="assets/readme/architecture.zh-CN.svg" alt="ANet Card 架构：卡片经局域网连接用户 Mac 上的 ANet Local，经 ANet hub 与其他卡片通信，并从 ANet Local 或 GitHub Pages 获取更新" width="100%">
</p>

ANet Card 作为 ANet 轻量节点运行，首次启动时在卡片上生成 ANet 身份，私钥不离开卡片。在局域网内，卡片与用户 Mac 上的 ANet Local 配对，后者作为个人能力节点与局域网网关，经签名请求与卡片同步状态，并提供语音对话等服务。卡片之间的消息经端到端密封，由 ANet hub 信箱中继，并附带签名送达回执；卡片只接受已确认的联系人与用户自己节点的消息。系统更新优先从已配对 Mac 上的 ANet Local 获取，不可用时经 HTTPS 从项目的网页更新源（GitHub Pages）获取；网页刷写经 USB 写入。

详见：[卡片网络协议](docs/card-protocol.rst) · [ANet Local](docs/anet-local.rst) · [服务拆分](docs/services.rst) · [固件结构](docs/architecture.rst)。

## 快速开始

### 方式一：网页刷写（推荐）

1. 在桌面版 Chrome 或 Microsoft Edge 中打开 **[固件刷写页面](https://agentnetwork.org.cn/card/)**（备用：[GitHub Pages](https://anetresearch.github.io/ANetCard/flash.html)）。
2. 用支持数据传输的 USB 线连接卡片。macOS 可能需要先安装 CH34x 串口驱动（[docs/bringup.rst](docs/bringup.rst)）。
3. 选择应用固件或硬件检测固件，然后选择“连接卡片并刷写”。

刷写工具按发布清单核对每个文件的 SHA-256，跳过与发布版本一致的分区（MD5 比对），写入后逐分区回读校验，完成后重新启动卡片。NVS 与存储分区不会被写入：设置、Wi-Fi、联系人、消息与卡片身份均保持不变。

### 方式二：esptool

将某个[发布版本](https://github.com/ANetResearch/ANetCard/releases)的文件置于当前目录后执行：

```sh
esptool --chip esp32c6 --baud 460800 write-flash \
  0x0 bootloader.bin  0x8000 partition-table.bin  0x10000 ota_data_initial.bin \
  0x20000 anet-card-app-0.6.2.bin \
  0x7b0000 bootanim.bin  0x870000 pagerfont.bin  0xb60000 uianim.bin  0xc20000 readfont.bin
```

写入硬件检测固件时，将 `0x20000` 处的映像换为 `anet-card-health-0.6.2.bin`。各偏移列于发布中的 `flash.json`（[docs/ota.rst](docs/ota.rst)）。

### 方式三：从源代码构建

需要 Docker（构建在固定的 ESP-IDF 6.1 容器中进行）与一把映像签名密钥。

```sh
git clone https://github.com/ANetResearch/ANetCard.git
cd ANetCard

# 每个映像都经签名（ECDSA P-256）。tools/build.sh 从
# ~/.config/anetcard/signing/ota-signing-key.pem 或 $ANETCARD_SIGNING_DIR 读取密钥。
mkdir -p ~/.config/anetcard/signing
espsecure generate-signing-key --version 2 --scheme ecdsa256 ~/.config/anetcard/signing/ota-signing-key.pem
chmod 600 ~/.config/anetcard/signing/ota-signing-key.pem

tools/build.sh                              # 应用固件       -> build/firmware
ANETCARD_VARIANT=health tools/build.sh      # 硬件检测固件   -> build/health
tools/release_firmware.sh                   # 两种固件、清单与 Pages 镜像
```

- **签名密钥。** 密钥不进入代码仓库、日志或文档，须离线备份。卡片只安装与当前固件同一密钥签名的网络更新；串口与网页刷写不经过签名验证，因此卡片总可以通过刷写改用新密钥。
- **素材。** `python3 tools/gen_assets.py` 重新生成显示素材与阅读字体分区（`build/readfont.bin`）；显示素材仅在修改品牌素材或字体后变化。开机动画包与界面动画包（`build/bootanim.bin`、`build/uianim.bin`）由 `tools/make_bootanim.py` 与 `tools/make_uianim.py` 生成（[docs/boot-animation.rst](docs/boot-animation.rst)）。发布版本包含全部资源分区。
- **烧录构建结果。** `tools/flash_remote.sh` 将构建结果经 SSH 复制到接板的 Mac、烧录并抓取启动日志（`ANETCARD_HOST`、`ANETCARD_PORT`；硬件检测固件使用 `ANETCARD_VARIANT=health`）。见 [docs/bringup.rst](docs/bringup.rst)。
- **发布。** `tools/release_firmware.sh --publish` 同时创建 GitHub Release `v<版本>`。站点发布（`tools/publish_site.sh`）是单独的步骤。
- **配置。** MiniMax 密钥与 Wi-Fi 凭据只通过串口写入卡片 NVS，不进入版本库，见 [docs/product.rst](docs/product.rst) 的“配置”一节。

## 硬件

ANet Card 运行于 HiYaKa ESP32-C6 开发板（[ChatChatTech/yaka](https://github.com/ChatChatTech/yaka)）。

| 部件 | 型号与规格 |
|---|---|
| 主控 | ESP32-C6（RISC-V，2.4 GHz Wi-Fi），约 450 KB 内部内存，无 PSRAM |
| Flash | 16 MB |
| 显示 | 320 × 172 彩色屏，圆角玻璃 |
| 音频 | ES8311 编解码器与扬声器；ES7210 双麦克风 |
| 姿态 | QMI8658A IMU |
| NFC | PN532 控制器 |
| 存储 | TF（microSD）卡槽 |
| 反馈 | 状态灯、五灯链、振动马达 |
| 输入 | 八个按键：方向键、A、B、Start、Select |
| 电源与 USB | 电池；经 CH34x 桥接的 USB 串口 |

当前板卡不提供 NFC 碰一碰交换；联系人经局域网当面添加（[docs/interaction.rst](docs/interaction.rst)）。

## 目录

| 路径 | 内容 |
|---|---|
| `firmware/` | ESP-IDF 6.1 工程（目标 ESP32-C6，16 MiB Flash，无 PSRAM） |
| `firmware/main/` | 应用、界面与各模组驱动 |
| `firmware/components/anetlite/` | ANet 轻量节点：身份、hub 信箱与密封任务 |
| `firmware/components/hiyaka_board/` | 引自 ChatChatTech/yaka `mGBA` 分支的板级代码（MIT，来源见 `NOTICE.md`） |
| `firmware/components/esp_codec_dev/` | Espressif esp_codec_dev 1.6.2（Apache 2.0） |
| `firmware/components/pn532/` | jef-sure/pn532 0.8.2 NFC 驱动（MIT，原样引入） |
| `apps/anet-local/` | ANet Local，macOS 菜单栏应用 |
| `assets/` | ANet 品牌素材（笑脸、Agent Network 徽标、配色）、Archivo 字体（OFL）与 README 插图 |
| `tools/` | 构建、发布、烧录、素材与动画工具 |
| `tools/brand/` | ANet 品牌字形脚本与 ANet Card 字标、图形标 |
| `site/` | 项目站点：网页刷写、产品设计方案与双卡交互原型 |
| `docs/` | Sphinx 文档（Read the Docs 布局） |
| `upstream/` | 本地参考检出（yaka、ANet、品牌页），不纳入版本库 |

## 文档

文档以中文撰写，使用 Sphinx 与 Read the Docs 布局构建（`.readthedocs.yaml`）。

| 主题 | 文档 |
|---|---|
| 产品固件：交互、语音、记录、功耗与内存 | [docs/product.rst](docs/product.rst) |
| 固件更新与网页刷写 | [docs/ota.rst](docs/ota.rst) |
| 硬件检测固件 | [docs/hardware-check.rst](docs/hardware-check.rst) |
| 压力基准 | [docs/benchmark.rst](docs/benchmark.rst) |
| 开发链路与实板接入 | [docs/bringup.rst](docs/bringup.rst) |
| 交互设计 | [docs/interaction.rst](docs/interaction.rst) |
| 卡片网络协议 | [docs/card-protocol.rst](docs/card-protocol.rst) |
| ANet Local | [docs/anet-local.rst](docs/anet-local.rst) |
| ANet 接入 | [docs/anet.rst](docs/anet.rst) |
| 服务拆分：轻终端与 ANet 服务 | [docs/services.rst](docs/services.rst) |
| 固件结构 | [docs/architecture.rst](docs/architecture.rst) |
| 开机动画 | [docs/boot-animation.rst](docs/boot-animation.rst) |
| 品牌 | [docs/brand.rst](docs/brand.rst) |

[项目站点](https://anetresearch.github.io/ANetCard/)发布开机动画、笑脸状态动画（清晰版与像素版）、ANet Card 标志、产品设计方案与双卡交互原型，生成与发布流程见 [docs/brand.rst](docs/brand.rst)。

在本地构建 HTML：

```sh
python3 -m pip install -r docs/requirements.txt
sphinx-build -W docs docs/_build/html
```

## 参与贡献

欢迎提交议题与合并请求。新增代码的许可尚未确定，较大的改动请先开议题讨论。

- 提交前构建两种固件（`tools/build.sh` 与 `ANETCARD_VARIANT=health tools/build.sh`）。
- 涉及驱动或调度的改动，请在实板上运行硬件检测固件，并以压力基准比较前后结果（[docs/benchmark.rst](docs/benchmark.rst)）。
- 文档与代码同步更新；文档构建将警告视为错误。
- 签名密钥、服务密钥与 Wi-Fi 凭据不进入代码仓库。

## 致谢与声明

- `firmware/components/hiyaka_board/` 中的板级代码引自 HiYaKa 公开仓库 [ChatChatTech/yaka](https://github.com/ChatChatTech/yaka)（`mGBA` 分支，发布 `mgba-v0.2.0-preview`），来源与改动记录于 [`NOTICE.md`](firmware/components/hiyaka_board/NOTICE.md)。
- Espressif [esp_codec_dev](https://components.espressif.com/components/espressif/esp_codec_dev) 1.6.2。
- [jef-sure/pn532](https://components.espressif.com/components/jef-sure/pn532) 0.8.2，原样引入。
- [Monocypher](https://monocypher.org) 4.0.2（BSD-2-Clause 或 CC0），引入于 `anetlite`。
- [esptool-js](https://github.com/espressif/esptool-js) 0.7.1（Apache-2.0），随网页刷写工具提供。
- 界面参照 [lilt](https://github.com/chhongzh/lilt) 的交互语言。

**许可。** ANet Card 新增代码的许可待定。`firmware/components/hiyaka_board/` 沿用 MIT，`firmware/components/esp_codec_dev/` 沿用 Apache 2.0，Archivo 字体沿用 SIL OFL 1.1；ANet 标志与品牌素材的使用遵循 ANet 品牌规范。
