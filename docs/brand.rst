品牌与素材
==========

ANet Card 的标志、状态动画与素材预览站点。品牌规则以
`ANet 品牌标准 <https://anetresearch.github.io/ANet-Entertainment/brand/>`_ 为准。

ANet Card 标志
--------------

品牌标准要求新产品的字标按条带字形绘制，不使用现成字体排字。``tools/brand/`` 中的 ``wordmark.py``、
``marks.py`` 与 ``smiley.py`` 是品牌标准提供的生成脚本；``tools/brand/anet_card.py`` 以同一规则补充
“ANet Card” 所需的字母（A、N、t、C、a、r、d），并生成：

.. list-table::
   :header-rows: 1
   :widths: 30 70

   * - 文件
     - 说明
   * - ``anet-card-wordmark-dark.svg``
     - 深底版字标：ANet 为浅色 ``#F9FAFB``，Card 为标志红 ``#E93024``
   * - ``anet-card-wordmark-light.svg``
     - 浅底版字标：ANet 为墨色 ``#1A1C1F``，合并最下一道缝
   * - ``anet-card-mark.svg``
     - 图形标：黑色圆角方块、红色缝线，内嵌条带字形 C
   * - ``anet-card-lockup-320x172.png``
     - 开机动画结尾画面：笑脸 80 px 与字标（字高 22 px）上下并列

字形规则：字母画在 10 单位网格上，竖笔宽 40、字腔宽 20；以四条水平带（0–34、40–55、61–76、83–100）
截取，小写字母自 20 起；统一斜切 ``x' = x + 0.1763 (100 − y)``；字间 12 单位，颜色交界处 18 单位。
产品名写作 “ANet Card”；字标中以颜色交界分隔两个词，与 TokenHub、TokenBox 一致。

笑脸与字标是两个独立的标志，结尾画面中各自保留留白（笑脸不少于宽度的 1/4，字标不少于字高的 1/2），
不组合成联合标志；字标字高 22 px，高于屏幕最小尺寸 16 px。

.. code-block:: sh

   python3 tools/brand/anet_card.py build/brand

笑脸状态动画
------------

十种产品状态各有一个循环动画：开心、检索中、等待中、疑惑、聆听、思考中、说话、完成、出错、休眠。

1. ``gpt-image-2`` 以品牌笑脸（深色脸）为底图做局部编辑，只改变表情元素，保持外框、节点与连线风格。
2. Seedance 2.5 以静帧为首帧生成 5 秒动作；画面比例随首帧为 1:1。
3. ``tools/make_status.py`` 截取前 3.5 秒，把末尾 12 帧与开头交叉过渡，得到 3 秒无缝循环：

   - 清晰版：480 × 480，24 fps；
   - 像素版：64 × 64，12 fps，仅用标志红、深红、白、黑四色，中性色按亮度归为黑或白，使细线不发灰；
     每个状态另输出精灵图（帧横向排列），供固件使用。

状态与产品场景的对应关系见设计方案。

生成服务
--------

图像与视频由 gravitex 网关提供（OpenAI 兼容接口）。图生视频必须使用 ``POST /v1/video/generations``
的 ``image`` 字段传入首帧；Sora 风格的 ``input_reference`` 字段会被 Seedance 通道忽略，结果退化为文生视频。
首帧模式下输出比例随图片，不能另行指定。API 密钥只保存在本机私有文件中，不进入仓库。

素材预览站点
------------

`anetresearch.github.io/ANetCard <https://anetresearch.github.io/ANetCard/>`_ 包含三页：
素材（开机动画、状态动画、标志、显示素材）、产品设计方案、双卡交互原型。页面源文件在 ``site/``，
媒体只存在于 ``gh-pages`` 分支，不进入代码历史；每次发布以单个提交替换该分支。

.. code-block:: sh

   python3 tools/build_site.py --bootanim <预览目录> --sources <素材目录> --status build/status
   GH_TOKEN_FILE=<令牌文件> tools/publish_site.sh

令牌由 git 凭据助手从文件读取，不写入仓库、远程地址或日志。
