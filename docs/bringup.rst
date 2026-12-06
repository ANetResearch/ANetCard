开发链路与实板接入
==================

本章记录 2026-12-05 在实板上完成的链路验证，以及在一台新 Mac 上复现该环境的步骤。

链路概览
--------

.. code-block:: text

   Linux 构建机                      Mac（Tailscale）                 HiYaKa 卡片
   tools/build.sh  ── scp ──▶  esptool 5.x  ── USB ──▶  CH34x (1a86:7522) ──▶ ESP32-C6 UART0
   ESP-IDF 6.1 容器                ~/yaka-tools                      GPIO16/17, 115200

已验证结论
----------

.. list-table::
   :header-rows: 1
   :widths: 30 70

   * - 环节
     - 结果
   * - USB 串口
     - 沁恒 CH34x，USB 标识 ``1a86:7522``；安装 CH34xVCPDriver 后出现 ``/dev/cu.wchusbserial10``
   * - 芯片
     - ESP32-C6 (QFN40) rev v0.2，16 MB Flash（厂商 0x85，器件 0x2018），无 PSRAM
   * - 安全状态
     - Secure Boot 与 Flash Encryption 均关闭，``SPI_BOOT_CRYPT_CNT`` 为 0
   * - 参考固件
     - HiYaKa mGBA v0.2.0 烧录并校验通过，启动日志出现 ``menu=ready``
   * - 本仓库固件
     - Hardware Check 0.1.0 由容器构建、远端烧录，自动检测项全部通过

Mac 端准备
----------

1. 安装 CH34x 驱动：运行 ``CH34xVCPDriver.pkg``，在“应用程序”中打开 CH34xVCPDriver 并点击 Install，
   然后在“系统设置 → 通用 → 登录项与扩展 → 驱动程序扩展”中允许，最后重新插拔数据线。
   驱动包来自沁恒官方仓库 ``WCHSoftGroup/ch34xser_macos``，签名为
   Developer ID Installer: Nanjing Qinheng Microelectronics Co., Ltd. (5JZGQTGU4W)，已经 Apple 公证。
2. 安装烧录工具（无需管理员权限）：

   .. code-block:: sh

      python3 -m pip install --user uv
      ~/Library/Python/3.9/bin/uv python install 3.13
      ~/Library/Python/3.9/bin/uv venv --python 3.13 ~/yaka-tools
      ~/Library/Python/3.9/bin/uv pip install --python ~/yaka-tools/bin/python 'esptool>=5,<6'

   网络访问 GitHub 较慢时，可设置 ``UV_PYTHON_INSTALL_MIRROR`` 与 PyPI 镜像。
3. 确认芯片：

   .. code-block:: sh

      ~/yaka-tools/bin/esptool --port /dev/cu.wchusbserial10 flash-id
      ~/yaka-tools/bin/esptool --port /dev/cu.wchusbserial10 get-security-info

构建与烧录
----------

.. code-block:: sh

   tools/build.sh           # 固定镜像 espressif/idf@sha256:81893c71...（与 mGBA v0.2.0 相同）
   tools/flash_remote.sh    # 打包、复制、校验、烧录并抓取启动日志

``tools/flash_remote.sh`` 自动选择 Mac 上第一个 ``/dev/cu.wchusbserial*`` 端口，多张卡依次插入即可逐张烧录。
固件在 ``0x0`` 写引导、``0x8000`` 写分区表、``0x10000`` 写启动选择、``0x20000`` 写应用（分区布局见 :doc:`ota`）。
``ANETCARD_VARIANT=health`` 构建并烧录硬件检测固件。也可以使用网页刷写工具（:doc:`ota`）。

注意事项
--------

- 串口同一时间只能被一个程序占用；烧录前请关闭串口监视器。
- 烧录本固件会替换 mGBA 的分区表。恢复 mGBA 时，按其发布包的 ``flash_args`` 完整写入三个镜像。
- 构建机到 Mac 的 Tailscale 链路实测约 10 KB/s，镜像压缩后传输约需 1 至 2 分钟。
