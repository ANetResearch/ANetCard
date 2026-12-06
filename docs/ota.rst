固件更新与网页刷写
==================

ANet Card 自 0.4 版起支持网络更新（OTA）：卡片从配对的 Mac（ANet Local）或项目的网页更新源下载新版本，
写入备用应用分区，验证签名后重新启动，并在新版本通过自检后确认；自检未通过时自动回到上一版本。
首次安装、硬件检测与无法联网的情况使用网页刷写工具，通过 USB 串口在浏览器中完成。

分区布局
--------

0.4 版的分区表（``firmware/partitions.csv``）为两个应用分区留出空间。从 0.3 版升级需要通过串口完整刷写一次；
此后的版本均可通过网络更新。

.. list-table::
   :header-rows: 1
   :widths: 16 16 14 54

   * - 分区
     - 偏移
     - 大小
     - 内容
   * - ``nvs``
     - 0x9000
     - 24 KB
     - 设置、Wi-Fi、网关密钥、卡片身份、IMU 校准
   * - ``otadata``
     - 0x10000
     - 8 KB
     - 启动选择：当前应用分区及其验证状态
   * - ``ota_0``
     - 0x20000
     - 3840 KB
     - 应用分区 A（串口与网页刷写写入此分区）
   * - ``ota_1``
     - 0x3E0000
     - 3840 KB
     - 应用分区 B
   * - ``coredump``
     - 0x7A0000
     - 64 KB
     - 崩溃时的核心转储
   * - ``bootanim``
     - 0x7B0000
     - 3776 KB
     - 开机动画包
   * - ``uianim``
     - 0xB60000
     - 768 KB
     - 界面动画包
   * - ``fonts``
     - 0xC20000
     - 1024 KB
     - 阅读字体
   * - ``store``
     - 0xD20000
     - 2944 KB
     - 联系人、消息、语音片段与任务队列（FAT）

网络更新和网页刷写都不写入 ``nvs`` 与 ``store``：设置、联系人、消息与 ANet 身份在更新后保持不变。

签名
----

每个应用映像都附带 Secure Boot V2 签名块（ECDSA P-256），由 ``tools/build.sh`` 在构建时用 ANet Card 更新密钥签名。
卡片未启用安全启动（不烧写 eFuse），签名只在更新时验证：正在运行的固件以自身签名块中的公钥为可信密钥，
``esp_ota_end`` 拒绝签名不符的新映像。因此，只有持有同一密钥构建的映像才能通过网络更新安装。

- 密钥文件为 ``ota-signing-key.pem``，默认位于构建机的 ``~/.config/anetcard/signing``
  （可用 ``ANETCARD_SIGNING_DIR`` 指定），权限 600。密钥不进入代码仓库、日志或文档。
- 密钥须离线备份。密钥丢失后，已部署的卡片只能通过串口或网页刷写安装以新密钥签名的固件。
- 串口与网页刷写不经过签名验证，用于首次安装与恢复。

发布清单
--------

``tools/release_firmware.sh`` 构建应用固件与硬件检测固件，生成以下文件：

.. list-table::
   :header-rows: 1
   :widths: 30 70

   * - 文件
     - 用途
   * - ``anet-card-app-<版本>.bin``
     - 应用固件（已签名），网络更新与网页刷写使用
   * - ``anet-card-health-<版本>.bin``
     - 硬件检测固件（已签名），开机进入硬件检测流程
   * - ``bootloader.bin``、``partition-table.bin``、``ota_data_initial.bin``
     - 二级引导、分区表与初始启动选择
   * - ``bootanim.bin``、``uianim.bin``、``readfont.bin``
     - 资源分区
   * - ``ota.json``
     - 更新清单，卡片与 ANet Local 读取
   * - ``flash.json``
     - 网页刷写工具的分区清单，偏移取自分区表
   * - ``SHA256SUMS.txt``
     - 全部映像的 SHA-256

更新清单的格式：

.. code-block:: json

   {
    "app": {"version": "0.4.1", "file": "0.4.1/anet-card-app-0.4.1.bin",
            "size": 3084288, "sha256": "…"},
    "health": {"version": "0.4.1", "file": "0.4.1/anet-card-health-0.4.1.bin",
               "size": 2953216, "sha256": "…"}
   }

``file`` 是相对于清单的路径，不得包含上级目录或协议名。卡片只读取 ``app``；``health`` 供 ANet Local 与发布记录使用。

脚本将发布内容镜像到 ``build/site/firmware/``，由 ``tools/publish_site.sh`` 发布到 GitHub Pages：

.. code-block:: text

   https://anetresearch.github.io/ANetCard/firmware/ota.json          最新版本的更新清单
   https://anetresearch.github.io/ANetCard/firmware/index.json        网页刷写工具的入口
   https://anetresearch.github.io/ANetCard/firmware/<版本>/…           各版本的文件

GitHub Release 的附件不允许浏览器页面跨域读取，因此网页更新源与网页刷写工具都从 Pages 镜像获取文件；
``--publish`` 同时创建 GitHub Release ``v<版本>``，作为发布存档。

更新来源
--------

卡片按以下顺序选择更新来源：

1. **ANet Local**：卡片已与 Mac 配对时，请求 ``GET /v2/firmware/ota.json`` 与清单所列文件。
   请求与其他网关请求一样按卡片密钥签名。ANet Local 在启动时及每 6 小时从网页更新源检查新版本，
   下载映像并核对大小与 SHA-256 后才替换本地副本（``~/Library/Application Support/ANetLocal/firmware``）。
2. **网页更新源**：未配对 Mac 或 Mac 不可达时，卡片通过 HTTPS 读取 ``CONFIG_ANETCARD_OTA_URL``
   （默认为上述 Pages 地址），使用 ESP-IDF 证书包验证服务器证书。

设置页的“系统更新”依次提供检查更新、安装（显示进度）与重新启动。串口命令：

.. code-block:: text

   ota                    状态：当前版本、可用版本、进度、错误
   ota check [web|mac]    检查更新；默认优先 ANet Local
   ota install            下载、校验并写入备用分区
   ota restart            安装完成后重新启动
   ota reject             新版本验证期间放弃该版本，回到上一版本（回滚测试）

检查与安装期间，hub 周期与状态同步暂停，以免与下载争用内存与网络。

安装与确认
----------

#. 下载映像，边接收边写入备用应用分区（``esp_ota_begin``，顺序擦写），同时计算 SHA-256；
#. 大小或 SHA-256 与清单不符时放弃；
#. ``esp_ota_end`` 验证映像格式与签名，通过后 ``esp_ota_set_boot_partition`` 切换启动分区；
#. 重新启动后新版本处于“待验证”状态。启动 30 秒后自检：存储分区已挂载；若卡片保存了 Wi-Fi 网络，
   还须已连接网络（最长等待 180 秒）。通过后确认新版本（``esp_ota_mark_app_valid_cancel_rollback``）；
   未通过时标记无效并重新启动，引导程序回到上一版本。待验证期间若重新启动或崩溃，引导程序同样回到上一版本。

实测（2026-12-06，AA74，经 ANet Local）：

- 3.08 MB 映像下载与写入约 64 秒；签名验证约 1 秒；
- 新版本启动后 26 秒完成自检并确认；联系人、消息与 ANet 身份不变；
- ``ota reject`` 后引导程序回到上一版本（``Rollback to previously worked partition``）；
- 以其他密钥签名的映像被拒绝：``Secure boot signature verification failed``，启动分区不变。

网页刷写
--------

`固件刷写页面 <https://anetresearch.github.io/ANetCard/flash.html>`_ 使用 esptool-js 0.7.1（随站点提供，
不依赖第三方 CDN），在桌面版 Chrome 或 Edge 中通过 Web Serial 写入卡片：

#. 读取 ``firmware/index.json`` 与对应版本的 ``flash.json``；选择应用固件或硬件检测固件；
#. 下载各文件并核对 SHA-256；
#. 连接卡片（ESP32-C6，默认 460800 bps），对每个分区先比对芯片计算的 MD5，内容一致的分区跳过；
#. 写入其余分区，每个分区写入后由芯片计算 MD5 与本地数据比对；
#. 自动重新启动卡片。

刷写写入引导程序、分区表、启动选择（回到 ``ota_0``）、应用分区 A 与三个资源分区，不擦除整片 Flash。

硬件检测固件
------------

硬件检测固件与应用固件使用同一分区表、同一签名密钥与相同配置，仅 ``CONFIG_ANETCARD_HEALTH_CHECK`` 不同：
开机直接进入硬件检测流程（:doc:`hardware-check`），不运行产品功能，也不进行网络更新。
它启动时即确认自身，之后的重新启动不会回到此前的应用固件。恢复产品功能时，用网页刷写或串口写入应用固件。

构建：

.. code-block:: sh

   tools/build.sh                              # 应用固件，build/firmware
   ANETCARD_VARIANT=health tools/build.sh      # 硬件检测固件，build/health
   ANETCARD_VARIANT=health tools/flash_remote.sh
   tools/release_firmware.sh [--publish]       # 两种固件、清单与 Pages 镜像
