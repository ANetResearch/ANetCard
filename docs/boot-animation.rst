开机动画
========

开机动画存放在 Flash 的 ``bootanim`` 分区（偏移 0x320000，容量 0xCE0000），与固件分开烧录。
开机时动画在独立任务中播放，其余模块在它的空闲时间里初始化；Wi-Fi 初始化会占用 CPU 数十毫秒校准射频，
因此放在动画结束之后。任意按键可跳过动画。

设计
----

每个动画从黑屏开始，以 ANet 笑脸与 ANet Card 字标收束（结尾画面见 :doc:`brand`）。
第二轮的十个动画均由 Seedance 2.5 以结尾画面为首帧生成“消散”，倒放后得到“汇聚”，
因此结尾与品牌标志逐像素一致；运动部分以 2×2 像素块渲染，结尾经 4×、2× 聚焦为全分辨率。

候选与预览发布在 `素材页 <https://anetresearch.github.io/ANetCard/>`_。卡上在主页 ``Boot`` 磁贴中逐个预览，
预览即设为开机动画；选择 ``Off`` 时显示静态启动页。选择保存在 NVS（``anetcard``/``boot_anim``）。

为什么能达到高帧率
------------------

整屏刷新约需 29 ms（PARLIO 两线、40 MHz，见 :doc:`benchmark`），整屏变化的动画上限约 34 fps。
编码器因此只发送变化的部分：

- **分带窗口**：以 16 像素为一带统计变化范围，再用动态规划把相邻的带合并为若干窗口，
  使“每个窗口 1.77 ms 建立开销 + 每像素 0.502 µs”的总耗时最小。两处分开的运动不必为中间的黑色付费。
- **死区**：块颜色的变化小于阈值时暂不发送，视频噪点不会变成屏幕流量；渐显类画面使用更小的阈值，避免台阶。
- **按时丢帧**：编码器模拟设备的忙碌时间，设备来不及显示的源帧在编码时丢弃，每帧带呈现时间，
  播放保持原有节奏：局部运动 48 至 60 fps，整屏运动约 30 至 40 fps。

编码器模型与实机相符：第一轮七个动画在卡上测得的每帧耗时与模型相差不超过 5%，且全部帧按时播完。

文件格式
--------

小端序，由 ``tools/make_bootanim.py`` 生成，``firmware/main/bootanim.h`` 中有同样的说明。

.. list-table::
   :header-rows: 1
   :widths: 18 82

   * - 部分
     - 内容
   * - 包头
     - ``ANBP``、版本 1、动画数，随后每个动画 ``{name[16], offset, size}``
   * - 动画头
     - ``ANIM``、宽、高、帧数、时长（ms）、调色板大小、标志、最大帧字节数；256 色 RGB565 调色板；帧偏移表
   * - 帧
     - 呈现时间（ms）、块大小（1、2 或 4 像素）、窗口数；每个窗口的位置与大小（x、y、w、h，以块计）及其编码
   * - 编码
     - ``0x00–0x7F`` 后随 c+1 个调色板索引；``0x80–0xBF`` 下一个索引重复 c−0x7F 次；
       ``0xC0–0xFF`` 跳过 c−0xBF 个块（保留上一帧）

生成与烧录
----------

.. code-block:: sh

   # 生成动画包与预览（素材目录中为生成的视频）
   python3 tools/make_bootanim.py --clips <素材目录> --out build/bootanim.bin \
       --preview <预览目录> --stats <预览目录>/stats.json

   # 烧录：tools/flash_remote.sh 在 build/bootanim.bin 存在时一并烧录；
   # 与 Mac 上的副本校验和相同时不重复上传
   ANETCARD_PORT=/dev/cu.wchusbserial10 tools/flash_remote.sh

串口 ``run bootanim <编号>`` 播放并选定第 n 个动画，输出实测数据：

.. code-block:: text

   HC bootanim preview index=1 name=Ignite frames=188/188 late=0 fps=49.6 mean_ms=8.11 worst_ms=14.34 duration_ms=3784 skipped=0 result=ESP_OK

``frames`` 为显示帧数与总帧数，``late`` 为晚于呈现时间 4 ms 以上的帧，``fps`` 为运动部分的帧率，
``mean_ms`` 与 ``worst_ms`` 为读取、解码与刷新的耗时。
