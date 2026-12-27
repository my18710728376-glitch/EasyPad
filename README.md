# EasyPad

基于 **ZufyUI + Scintilla + C++20** 构建的原生 Windows 文本编辑器，面向普通文本、Markdown 文档以及 JSON / YAML 配置文件的日常编辑与校验。

界面使用 Direct2D / DirectComposition 绘制，编辑核心由 Scintilla 5 + Lexilla 提供；核心业务逻辑与 UI 解耦为独立的 `easypad_core` 静态库，可单独构建和测试。

当前版本：**2.6.0**

---

## 目录

- [1. 项目概述](#1-项目概述)
- [2. 快速开始](#2-快速开始)
- [3. 功能特性](#3-功能特性)
- [4. 使用文档](#4-使用文档)
- [5. 配置说明](#5-配置说明)
- [6. 常见问题](#6-常见问题)
- [7. 贡献指南](#7-贡献指南)
- [8. 项目结构](#8-项目结构)
- [9. UI 设计规范](#9-ui-设计规范)
- [10. 许可证](#10-许可证)

---

## 1. 项目概述

### 1.1 项目简介

EasyPad 是一个轻量、原生的 Windows 桌面编辑器。它不依赖 Web 运行时，窗口、控件、菜单、主题与动效全部由 C++ 直接绘制；文本编辑、语法高亮、撤销重做和大文档滚动交由 Scintilla 处理。

项目主要解决三类日常需求：

- 快速查看与修改普通文本、日志、配置文件；
- 编写 Markdown 笔记并实时查看渲染效果；
- 编辑 JSON / YAML 时快速格式化、校验并定位语法错误。

### 1.2 设计目标

- **原生与轻量**：单个可执行文件，静态 CRT，无额外运行时依赖。
- **低延迟交互**：输入、预览与校验均采用节流/防抖策略，交互反馈目标为 100ms 以内。
- **精确的数据工具**：JSON / YAML 错误定位到行列与字节范围，问题面板可直接跳转。
- **核心与界面解耦**：文档编解码、格式化、校验、Markdown 解析、列表编辑均位于 `easypad_core`，不依赖窗口系统。
- **统一的视觉语言**：工具栏、标签页、标题栏胶囊、菜单与状态栏共享同一套主题角色；内置七套编辑器主题。
- **可维护与可测试**：C++20、RAII、智能指针、明确的所有权与 const 正确性；核心模块有 Catch2 单元测试覆盖。

### 1.3 适用场景

| 场景             | 说明                                                          |
| ---------------- | ------------------------------------------------------------- |
| 配置文件编辑     | JSON / YAML 语法高亮、格式化、校验与错误跳转                  |
| Markdown 写作    | 编辑与预览分屏，支持标题、列表、任务列表、代码块、表格        |
| 日常文本处理     | 多标签、编码与换行符自动识别、撤销重做、自动换行              |
| 教学与演示       | 清晰的原生界面、主题切换、空格 / Tab 可视化                   |
| C++ 桌面开发参考 | 展示 ZufyUI + Scintilla 的嵌入、主题与 Scintilla 通知集成方式 |

### 1.4 技术栈

| 组件          | 版本    | 用途                                  |
| ------------- | ------- | ------------------------------------- |
| C++           | C++20   | 应用与核心库                          |
| ZufyUI        | 2.0.1   | Direct2D / DirectComposition 原生 UI  |
| Scintilla     | 5.6.2   | 文本编辑引擎                          |
| Lexilla       | 5.5.5   | JSON / YAML / Markdown 词法高亮       |
| nlohmann/json | 3.11.3  | JSON 解析、校验、格式化（保留键顺序） |
| yaml-cpp      | 0.8.0   | YAML 解析与校验                       |
| md4c          | 0.6.0   | Markdown 解析                         |
| Catch2        | 2.13.10 | 单元测试                              |

---

## 2. 快速开始

### 2.1 环境要求

| 项目 | 要求 |
|---|---|
| 操作系统 | Windows 10 / Windows 11，x64 |
| 编译器 | Visual Studio 2022 Build Tools 或完整版，安装「使用 C++ 的桌面开发」工作负载 |
| Windows SDK | Windows 10 / 11 SDK |
| CMake | 3.20 或更高 |
| Ninja | 任意近期版本，需在 `PATH` 中 |
| PowerShell | Windows PowerShell 5.1 或 PowerShell 7 |
| Git | 可选，用于获取源码 |

> 界面使用 Direct2D / DirectComposition。Windows 11 支持云母（Mica）背景；Windows 10 或系统关闭透明效果时会自动回退为纯色背景，属于预期行为。

### 2.2 获取源码

```powershell
git clone https://github.com/my18710728376-glitch/EasyPad.git EasyPad
cd EasyPad
```

项目已内置所有第三方依赖，无需额外执行包管理器安装。

### 2.3 构建

推荐在 **Visual Studio Developer PowerShell** 中执行：

```powershell
# 默认 Release，构建应用并运行单元测试
.\tools\build.ps1

# 清理后重新构建
.\tools\build.ps1 -Clean

# 仅构建应用，跳过测试
.\tools\build.ps1 -SkipTests

# 构建 Debug 版本
.\tools\build.ps1 -Configuration Debug

# 构建并打包 Release 到 build\release（exe + README + LICENSE + EasyPad-版本号.zip）
.\tools\build.ps1 -Release
```

构建脚本会自动完成 CMake 配置、Ninja 构建与 CTest 测试。输出路径：

```text
build/msvc/src/app/EasyPad.exe
build/release/                 # 仅传入 -Release 时生成，包含 EasyPad.exe、README.md、LICENSE、EasyPad-<版本号>.zip
```

项目不提供安装程序，构建产物即为可直接运行的绿色版可执行文件；使用静态 CRT，无需额外安装 VC++ 运行库。

手动构建方式：

```powershell
cmake -S . -B build/msvc -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=cl.exe `
  -DCMAKE_CXX_COMPILER=cl.exe `
  -DEASYPAD_BUILD_APP=ON `
  -DEASYPAD_BUILD_TESTS=ON

cmake --build build/msvc --target EasyPad -j 8
ctest --test-dir build/msvc --output-on-failure
```

> 手动构建同样需要资源编译器 `rc.exe` 与清单工具 `mt.exe`。在 Developer PowerShell 中通常已就绪；否则请使用 `build.ps1`，或显式传入 `-DCMAKE_RC_COMPILER` 与 `-DCMAKE_MT`。

若当前终端不是 Developer PowerShell，构建脚本会尝试从以下位置查找 MSVC 与 Windows SDK，也可以通过环境变量覆盖：

| 环境变量 | 含义 |
|---|---|
| `EASYPAD_MSVC_ROOT` | MSVC 工具链根目录（包含 `bin/Hostx64/x64/cl.exe`） |
| `EASYPAD_WINSDK_INCLUDE` | Windows SDK 头文件目录（包含 `ucrt`、`um`、`shared`、`winrt`） |
| `EASYPAD_WINSDK_LIB` | Windows SDK 库目录（包含 `ucrt/x64`、`um/x64`） |
| `EASYPAD_WINSDK_BIN` | Windows SDK 工具目录（包含 `rc.exe`、`mt.exe`） |

### 2.4 基础配置

项目采用「开箱即用」策略，首次启动不需要任何配置文件：

- 默认主题为 Forest，自动换行关闭，空格 / Tab 标记关闭，问题面板隐藏；
- 新建文件默认 UTF-8 + CRLF，缩进为 2 个空格；
- 打开已有文件时自动识别编码与换行风格，保存时沿用原格式；
- 主题选择通过「设置 → 主题预览中心…」切换并持久化到 `%APPDATA%\EasyPad\settings.json`；自动换行偏好与柔色强调色开关 / 自定义色同样持久化；代码高亮自定义词表、语法配色与代码字体通过「设置 → 代码高亮设置…」持久化；空白字符显示等运行时选项仅对当前会话生效。
- 已打开的标签、自定义标签颜色、未保存内容与视图状态保存在 `%APPDATA%\EasyPad\session.json`，下次启动自动恢复。

持久化位置与格式见 [5.4 配置文件说明](#54-配置文件说明)。

### 2.5 运行

```powershell
# 启动欢迎页
.\build\msvc\src\app\EasyPad.exe

# 启动并打开指定文件
.\build\msvc\src\app\EasyPad.exe .\README.md

# 一次打开多个文件（已运行时转发为现有实例的新标签）
.\build\msvc\src\app\EasyPad.exe .\a.md .\b.txt
```

EasyPad 采用单实例模式：已有实例运行时，新传入的文件按参数顺序在现有窗口中打开；窗口最小化时会先恢复并置前。
启动后可继续通过 `Ctrl+O` 打开更多文件，或在工具栏点击「打开」。

### 2.6 最小化启动示例

```powershell
# 构建
.\tools\build.ps1 -SkipTests

# 创建一个 Markdown 示例文件并打开
@'
# Hello EasyPad

- [ ] 第一项任务
- [ ] 第二项任务

`Ctrl+Shift+V` 可以在编辑 / 分屏 / 仅预览之间切换。
'@ | Set-Content -Encoding UTF8 .\demo.md

.\build\msvc\src\app\EasyPad.exe .\demo.md
```

### 2.7 验证构建

```powershell
ctest --test-dir build/msvc --output-on-failure
```

当前测试集包含 **112 个测试用例**（6933 项断言），覆盖文本工具与忽略换行风格的内容变更判定、代码语言识别与 39 个目标语言注册表、语法高亮规则合并与大规模自定义词表、语法配色对比度与角色区分度、代码缩进宽度、JSON / YAML 校验与格式化、Markdown 列表变换与预览解析（含任务列表矢量复选框点击切换、已完成任务正文删除线、删除线、行内代码、链接目标与标题、脚注引用与定义区、高亮写法、自定义文字颜色、`<details>/<summary>` 折叠块点击切换与折叠间距、一级引用整块包裹与嵌套引用缩进间距及折叠标题源码偏移、粗体标题独立成行、标准语法回归、数学公式、图片、Mermaid 流程图 / 时序图，且任务列表 / 公式 / 图片 / Mermaid 始终启用、旧版渲染开关配置被忽略）、所见即所得模式的预览行源偏移与可编辑源块定位（段落 / 标题 / 列表项 / 引用块 / 围栏与缩进代码块 / 表格 / 脚注定义、CRLF 与块范围替换）、表格实时编辑的权限判定、单元格文本规范化（换行 / 制表折叠、竖线转义）与网格写回重解析、删除有序列表项后的编号重排、单实例路径载荷编解码与非法载荷回退、文档对比的行级 / 字符级差异识别、标签拖动排序的槽位计算与高频拖动稳定性、分屏滚动同步、Markdown 大纲、代码块着色、表格合并拆分、会话写入器最新快照 / 析构排空 / 失败恢复、代码语言会话恢复、标签页颜色与最近文件列表持久化、图片引用扫描与打包改写、打印分页、Mermaid 打印尺寸布局与非法源码回退、正则查找替换、HTML 导出、UTF-8 / UTF-16 文档保存往返与原子替换、扩展注册中心与观察指标、自定义颜色对比度调整，以及主题 / 代码高亮设置持久化与柔色文字色 WCAG AA 对比度。

---

## 3. 功能特性

### 3.1 编辑与文档管理

- 普通文本与 Markdown 文档的创建、打开、多标签切换、保存、另存为。
- 单实例多标签：系统内只保留一个 EasyPad 进程；通过命令行或文件关联再次打开文件时，路径按给定顺序传给已运行实例并逐个创建 / 激活标签，最后停在最末打开的文件，重复路径只激活已有标签；未运行时正常启动并打开。
- 文件拖放：拖入文本文件按原路径打开为新标签页；拖入图片文件（`.png` / `.jpg` / `.jpeg` / `.gif` / `.bmp` / `.webp`）不再按文本打开报错，而是在当前文档插入 `![文件名](<正斜杠路径>)` 引用（尖括号目标兼容空格与中文路径），落点在编辑区时光标先移到落点，预览即时显示图片；拖放覆盖整个应用窗口并带视觉反馈。
- 导出文档包：**文件 → 导出文档包…** 选择目标目录后，自动创建以文档名命名的文件夹并复制当前文档；本地图片（含绝对路径、`file://` 与百分号编码路径）及正文中的 HTML `<img src>` 引用一并复制到 `assets/` 并改写为相对引用，远程 `http(s)` 图片自动下载后打包，原文档保持不变。
- 打印与导出 PDF：**文件 → 打印…（Ctrl+P）** 先弹出打印设置（整篇 / 仅打印选区、纸张 A4 / A5 / B5 / Letter、上下左右边距、页眉文字默认文档名、页脚文字与页码）；Markdown 文档按预览版式分页输出（高亮、自定义颜色、表格网格与隔行色、代码块语法着色、本地图片、Mermaid 渲染后的流程图 / 时序图、等宽代码样式），纯文本按等宽文本输出；**文件 → 导出为 PDF…** 优先调用系统 `Microsoft Print to PDF` 驱动，驱动缺失时回退内置 200 DPI 光栅 PDF 导出。
- 纯文本（`.txt`）支持有序列表、无序列表、待办列表、加粗/斜体/链接/引用/代码等 Markdown 风格编辑；内容区采用单栏渲染：表格、代码块等结构化内容直接呈现，点按任意位置即在同一区域切换到该处源码编辑，输入停顿约 0.5 秒自动回到渲染视图，不产生分栏。
- 纯文本文档的工具栏自动精简：仅保留新建、打开、保存、撤销、重做、无序列表、有序列表与插入表格，隐藏加粗、斜体、链接、任务列表、引用、行内代码、代码块与主题入口，分组分隔线随之显隐，不留空白占位。
- 代码与数据文档工具栏精简：活动文档为代码语言或 JSON / YAML 时直接隐藏不可用的 Markdown 排版与列表 / 表格按钮及分隔线（不再置灰占位），对应快捷键（`Ctrl+B` / `Ctrl+I` / `Ctrl+K` / ``Ctrl+` `` / `Ctrl+T` / `Ctrl+Shift+C` / `Ctrl+Shift+E` / `Ctrl+Shift+M`）同步禁用。
- 查找与替换：采用「查找 / 替换」选项卡式面板，两个页面各自独立输入与操作；支持区分大小写、全字匹配（中英文）、`\n` 换行匹配，以及「当前文件 / 全部已打开文件」范围；匹配高亮可预览，替换支持撤销。「全部查找」在底部打开按文件分组的查找结果面板，可折叠分组、点击跳转；窗口为可拖动的非阻塞常驻窗口，拖动页眉可在主窗口内移动，显示期间标签栏保持可用，`Ctrl+F` / `Ctrl+H` 复用同一窗口并切换选项卡。
- 标签页右键菜单：关闭左侧/右侧/其他标签、重命名，以及设置 / 恢复标签颜色。
- 标签页自定义颜色：右键标签选择「设置标签颜色…」打开系统取色器，选色后立即应用到标签并按明暗主题推导悬停 / 按下态与可读文字色；选择「恢复默认颜色」即可还原主题配色。颜色按标签保存，重启后恢复。
- 标签页拖动排序：按住标签左右拖动调整顺序，拖动时被拖动标签跟随鼠标、其余标签平滑让位，并显示目标槽位占位块与插入指示线；松开后原地重排同一批标签并平滑落位，不销毁重建标签栏，顺序随会话保存并在下次启动恢复。
- 标签切换请求合并与原地样式更新：连续快速点击多个标签时只执行最后一次切换，切换过程不再重建标签栏，界面保持即时响应，不会出现卡顿或崩溃。
- 标签栏自动滚动与滚轮隔离：切换或重排标签后自动把活动标签平滑滚入可视区（无溢出时保持不动），鼠标滚轮在标签栏上不再横向滚动。
- 未保存文件汇总确认：仅对本次运行内由 EasyPad 实际修改且未保存的文档弹出保存确认（会话恢复带入的旧未保存草稿不弹框，仍写入会话）；退出与批量关闭标签时以可滚动列表逐项列出文件名（含后缀名）与完整路径（未保存过的新文档显示「尚未保存到磁盘」），批量关闭只弹一次「保存并关闭」确认，取消则停止后续关闭；「保存并退出」/「保存并关闭」会依次保存所有本次运行内修改过的文档。
- 文档对比：通过工具栏「文档对比」图标、`Ctrl+Shift+D` 或 **文件 → 文档对比…** 选择两个文本文件，左右分屏同步滚动展示完整内容；行级 + 字符级识别修改 / 新增 / 删除差异，修改红色标注、右侧新增绿色标注、左侧删除红色系标注；差异列表与「定位」按钮联动，`F7` / `Shift+F7` 或上一个 / 下一个按钮循环遍历，窄窗口自动隐藏差异列表。
- 打开 UTF-8、UTF-8 BOM、UTF-16 LE / BE 文本（UTF-16 需带 BOM），保存时保持原编码。
- 自动识别并保留 LF / CRLF 换行风格；未保存标记按真实内容基线判定，忽略 CRLF / LF / CR 换行风格差异，仅换行变化不会再误报脏状态或弹出保存提示。
- 最近文件侧边栏：`Ctrl+Shift+L`、视图菜单「显示最近文件侧边栏」、工具栏开关或状态栏左下角「最近文件」按钮可展开 / 收起左侧历史文件列表（默认隐藏，展开宽度 200 DIP）；打开或保存磁盘文件时按最新在前、路径去重、上限 30 条记录并随会话持久化，点击历史项即可打开或激活标签。
- 二进制内容检测：前 4KB 出现 NUL 时拒绝作为文本打开。
- 多标签、脏标记、关闭前保存提示。
- 完整的撤销 / 重做、剪切 / 复制 / 粘贴、全选。
- 自动换行开关（`Alt+Z`）。
- 状态栏实时显示行列、选区字符数、字数、语言、编码 / 换行与问题数量。
- 窗口尺寸自适应工作区，最小 900 × 600。

### 3.2 Markdown

- 编辑 + 实时分屏预览，输入停止约 90ms 后刷新；Markdown 文档新建、打开、切换为该语言时默认进入仅预览模式，可通过标题栏胶囊或 `Ctrl+Shift+V` 切换到分屏 / 编辑。
- 分屏模式下可拖动中间分隔条调整左右区域宽度：分隔条带竖线与夹点提示，拖动时两侧实时按比例变化，单侧最小宽度 280 DIP；松开后保持当前比例，窗口缩放时按比例适配。
- 分屏滚动联动：在编辑区或预览区内滚动滚轮时，另一侧按相同进度实时跟随，位置与速度保持同步；任一侧到达顶部 / 底部时两侧同时停止，退出分屏自动解除；高精度触控板的小幅滚动可平滑累积，滚轮同步时预览侧采用平滑滚动动画。指针位于工具栏、标签栏或留白等不消费滚轮的区域时，滚轮兜底转发给主滚动区域（分屏时同步两侧，仅预览时滚动预览）；预览重建、视图切换以及主题 / 字号 / 宽度变化时按顶部行文本锚点恢复阅读位置，切换文档时回到顶部。
- 三种视图：编辑、分屏预览、仅预览；标题栏胶囊可一键在编辑 / 预览之间切换。仅预览模式下默认启用所见即所得编辑（`Ctrl+Shift+W` 或 **视图 → 所见即所得模式** 可关闭，关闭后回归只读预览）。
- 仅预览模式下左右各留约两个标签页宽度的空白，中间展示区占满剩余宽度；状态栏信息统一右对齐并移除实时同步字段；分屏编辑区与预览区均在右侧显示统一样式的纵向滚动条（宽 10 DIP、最小滑块 26 DIP、主题配色、悬停强调、常显不收缩），支持鼠标 / 触控拖动滑块实时滚动。
- 支持标题、段落、粗体、斜体、删除线、行内代码、链接、引用、代码块、表格、分隔线、任务列表与脚注；编辑区与预览正文统一采用 1.5 倍行距，分屏模式下编辑区顶部留白与正文行高直接对齐预览正文，消除左右基线错位；列表正文字号放大一号，连续待办项间距已压缩，相邻列表项之间不再插入额外空行；正文 / 列表 / 标题之间统一紧凑行距，同时表格、引用块、代码块前后保留完整空行间隔。无序列表按嵌套层级循环显示实心圆 `•`、空心圆 `◦`、实心方块 `▪`，每层以 2 个全角空格缩进、续行对齐标记后正文，项目符号按行高中线垂直居中叠绘；预览正文默认字号与表格单元格统一为 17px，标题 / 公式 / 脚注字号按新基准同步缩放，保持层级清晰。新建代码块与表格带 0.22 秒渐显动画（主题 / 排版 / 窗口尺寸变化不重播）；长文档采用行缓存复用、宽度估算快速路径与可见区二分裁剪，滚动与命中测试更流畅；嵌套无序列表与任务列表在窄宽度折行时保持悬挂缩进，续行不再掉回正文左缘。
- 预览排版细节：一级与嵌套引用统一使用正文常规字色与字形，由左侧引用线承载层级——一级引用（含折行与表格 / 图片 / 公式占位行）由连续柔和背景带与圆角收口的左侧强调色引用线完整包裹，底色相对正文列左右各留 10 DIP 对称外留白、不贴满容器边界，块内文字左右保留内边距且折行续行与首行前缀对齐，嵌套引用不再叠加 `▎` 字符标记或重复铺底色，而是按层级每层增加 5 个空格缩进并逐层绘制内缩的左侧引用线，引用线裁剪范围完整容纳描边宽度、不损失线宽；仅含粗体的独立标题行自动与紧随正文分行，作为小节标签时其后不追加多余空行；水平分割线渲染为内容区宽度的 1 DIP 细灰横线（`#CFD3CE`）与居中 4 DIP 半径珊瑚红菱形（`#CB5D4B`），行盒留白 56 DIP；行内代码与 `==高亮==` 底色按字号与文字基线贴合绘制，仅比原文略大一圈，不撑满整行行高。
- 行内样式渲染：删除线使用真正的贯穿线（支持 `~~文字~~` / `~文字~`，可与粗体、斜体嵌套）；行内代码使用等宽字体与柔和底色；链接支持行内、引用与自动链接，显示为强调色下划线，预览中点击 `http` / `https` / `mailto` 链接会用系统默认程序打开（其余协议不会直接打开）。
- 工具栏在 Markdown 文档下提供删除线（`~~`）、行内代码（`{}`）与脚注（`[^1]`）快捷图标，其它格式自动隐藏；删除线与行内代码包裹当前选区（空选区插入成对标记并把光标放在中间），脚注按钮自动插入 `[^n]` 引用与文末定义、选中占位内容，均作为单个撤销步骤。
- 脚注：支持 `[^label]` 引用与 `[^label]: 内容` 定义，引用显示为编号标记，文末自动生成分隔线与定义区；编号按首次引用顺序分配，重复引用复用编号，缺失定义保持原文，未被引用的定义不显示。脚注正文支持粗体、斜体、行内代码与链接；受 md4c 原生脚注实现限制，脚注定义为单段内容（不可含空行），空行后的缩进内容按普通 Markdown 块解析。
- 表格预览：表头与数据行共用同一组列边界，网格线连续贯通；数据行采用隔行变色底色便于横向阅读；列宽按该列最宽内容统一并补齐整格，中文按 2 格计算；保留源码中的对齐方式与内联样式；悬停表格可点击右侧「加列」或底部「加行」按钮，直接向 Markdown 源码追加行列，新增列继承最后一列对齐方式。
- 表格选中与删除：点击数据行选中整行，点击表头选中整列，拖拽可多选；`Ctrl` 追加另一轴，支持行 + 列混合选择，`Esc` 清除。选中区域高亮并在行左缘 / 列顶部显示强调色标记；右键菜单「删除选中行/列」或 `Delete` 键删除，二次确认显示将删除的行 / 列数量，删除后可用 `Ctrl+Z` 撤销。表头行受保护，表格至少保留一列。
- 表格单元格实时编辑：在预览中双击表格单元格（含表头，合并单元格自动定位到锚点单元格）即在单元格上方展开原地编辑框，可直接修改单元格的 Markdown 文本；按 `Enter` 或点击单元格编辑框外任意区域提交，修改立即写回 Markdown 源码并重新渲染预览（保持当前滚动位置，无需刷新或重新加载文档）；`Tab` / `Shift+Tab` 提交并跳转到相邻可编辑单元格，`Esc` 取消本次编辑。提交后自动保存到磁盘：成功时状态栏左侧显示「已保存表格修改」，失败时保留未保存状态并显示「表格已更新，但保存失败：…」错误原因，未命名文档提示按 `Ctrl+S` 保存。编辑前执行权限检查：仅 Markdown 文档、非只读文件且当前用户对文件具备写权限时允许修改表格（含行列追加 / 删除），拒绝时在状态栏提示具体原因。单元格内换行与制表符自动折叠为空格、未转义竖线自动转义为 `\\|`，其余单元格、合并跨度与列对齐保持不变。
- 表格合并与拆分：「格式 → Markdown 表格」中可合并选中的矩形单元格（保留左上角内容、隐藏合并区内部边线）或拆分未合并单元格，结果写回 Markdown 源码；整表对齐入口可统一设置列对齐方式。
- 代码块预览采用圆角卡片样式（柔和浅绿灰底色与细边框，深色主题为同系低饱和绿调），并对关键字、字符串、注释、数字、属性分级着色；头部栏左侧固定显示红、黄、绿三圆点与分隔线，右上角保留「复制」与「折叠 / 展开」按钮。默认不在左上角或右上角显示语言名称：仅当点击某个代码块时，才在该代码块左侧三个圆点右侧弹出浅色圆角徽标显示其语言类型（如 `cpp`），点击代码块外部、主编辑器或切换文档后自动隐藏。代码块默认折叠仅展示前 3 行，底部显示「▾ 已折叠 N 行 · 展开全部 M 行」胶囊；点击胶囊或右上角「展开 / 折叠」按钮可展开完整代码并支持再次折叠，≤3 行的短代码块不折叠。「复制」按钮复制完整代码文本到剪贴板并短暂显示「已复制」（折叠状态下同样复制全部源码）。
- 任务列表：待办事项以固定尺寸 16px 矢量圆角复选框叠绘（不再依赖 ☑ / ☐ 字形，复选框占位为 6 个空格、右侧间隔清晰，勾选前后整行字号与行高完全一致），支持 `- [x]` / `- [ ]`；已完成任务正文明显置灰并加删除线（复选框与列表标记不变），打印与导出 PDF 同步置灰并保留删除线；在预览中点击复选框即可切换勾选状态并写回 Markdown 源码（`Ctrl+Z` 可撤销）。
- 高亮与文字颜色：支持 `==文字==` 高亮（底色跟随主题强调色，可嵌套粗体 / 斜体等行内样式，未闭合或后接空白时按普通文本，代码与公式内不解析）与 `<span style="color:#RRGGBB">…</span>` 自定义文字颜色（支持 `#RGB` 与常用颜色名、可嵌套、无效值忽略）；工具栏「A」按钮打开取色器并包裹选区；预览按指定颜色显示并自动调整对比度到 WCAG AA。
- 数学公式：支持行内 `$...$` 与块级 `$$...$$` 公式，通过内置数学排版引擎显示斜体变量、上下标、分式堆叠、根号上划线与积分 / 求和上下限，行内公式与正文基线对齐、块级公式居中显示。工具栏 `∑` 图标、菜单「插入/编辑数学公式…」或 `Ctrl+Shift+E` 打开实时公式编辑器：源码输入时即时预览排版并校验空公式、花括号配对、上下标与暂不支持的 LaTeX 命令；光标在已有公式内直接编辑，选区可创建行内 / 块级公式，预览中点击公式也可定位编辑，应用后作为单个撤销步骤精确写回源码。
- 图片展示：支持标准 Markdown 图片 `![alt](路径 "标题")`，可加载本地相对 / 绝对路径（含 `%20` 等百分号转义）、`file://`、data URI 以及 `http://` / `https://` 远程图片；本地图片同步加载，远程图片在后台异步下载并缓存，按预览宽度自适应缩放；加载失败时显示替代文本；从资源管理器拖入图片文件可直接插入图片引用。
- Mermaid 图表：识别 ```` ```mermaid ```` 代码块，支持 `flowchart` / `graph`（TD / LR / RL / BT，节点形状、曲线连线箭头与标签）与 `sequenceDiagram`（参与者、生命线、消息箭头与虚线返回）两类图表；流程图默认 16pt 字号与更宽松的节点 / 层间距，时序图默认 16pt 并在可用宽度内铺开。工具栏「编辑 Mermaid 图表」图标、菜单「插入/编辑 Mermaid 图表…」或 `Ctrl+Shift+M` 打开实时图表编辑器：源码输入时即时预览并校验图表声明、括号配对与解析错误；光标在已有围栏块内直接编辑，选区可创建图表，预览中点击图表也可定位编辑，写回保留原围栏缩进与换行风格。
- 任务列表、数学公式、图片展示与 Mermaid 图表作为 Markdown 预览核心能力始终启用，不提供单独开关。
- 预览对象内联实时编辑：点击预览中的数学公式或 Mermaid 图表即在其位置展开「源码 + 实时预览」卡片，点击卡片外自动收起并写回源码；多对象并存时仅当前对象处于编辑态。交互细节见 [4.1 Markdown 预览](#41-常用操作)。
- 所见即所得模式：Markdown 仅预览模式下默认开启，点击预览中的任意可编辑块（标题、段落、列表项、引用块、代码块、图片所在段落、脚注定义）即在原位置展开 Markdown 源码编辑卡片，卡片带行号、右上角「复制」与随内容行数自适应的高度，编辑过程中源卡片实时显示当前草稿；编辑完成并点击卡片外任意区域（预览其他位置、工具栏、侧边栏、主编辑器等）时，草稿立即写回 Markdown 源码并重新渲染预览，作为单个撤销步骤且保留原块换行风格（CRLF / LF），同时按顶部行锚点保持当前阅读位置不跳回。切换标签、切换视图、保存（`Ctrl+S` 先写回再保存）与关闭窗口同样会先提交草稿，避免内容丢失；Esc 也可完成当前块编辑。公式 / Mermaid 图表、任务复选框、链接、`<details>` 折叠与代码块复制 / 折叠按钮保持各自既有交互优先。
- `<details>/<summary>` 折叠块：预览剥离裸 HTML 标签，`<summary>` 行以强调色粗体小标题显示，展开时为 `▾`、折叠时为 `▸`；点击标题或箭头仅切换预览折叠态、不修改 Markdown 源码，折叠时隐藏内部列表与段落并抑制多余空行，使标题紧邻下一段；代码块内的 HTML 原样保留，打印输出同步使用该标题样式。
- Markdown 大纲侧边栏：按标题层级展示文档结构，支持全部收起 / 展开、点击定位、当前章节高亮，通过工具栏侧边栏按钮、「视图 → 显示侧边栏」或 `Ctrl+Shift+B` 开关，显示时自动锁定工作区宽度。
- 大文档懒加载预览：Markdown 文档超过 2 MB 时自动切换为分块模式——按 32 KB 目标切块（切点吸附到围栏代码块、数学公式、`<details>`、整块列表与脚注定义等不可切块的安全边界），首屏只解析并排版首块，向下滚动到已加载内容末尾附近时再按需解析并追加下一块；已加载行的度量缓存保持不变，不会整篇重排。跨分块的脚注引用编号全局一致，全部块加载完后追加文末脚注汇总区；大纲列出全文标题，点击尚未加载的标题会先按需加载到该块再定位。实测 12 MB 文档窗口出现约 1.2 秒、首屏内容约 0.4 秒可见，单块解析 + 排版约 30~50 ms。
- 编辑器与预览右侧均使用统一的自定义纵向滚动条：宽 10 DIP、主题配色、悬停强调、最小滑块 26 DIP，编辑 / 分屏模式下有可滚动内容时常显不收缩，支持拖拽与滚轮平滑滚动，拖动时与分屏预览同步滚动进度；预览滚动绘制按物理像素吸附内容原点，平滑滚动时文字、背景带与嵌入卡片不再亚像素抖动。
- 纯文本同样自动识别并渲染表格与代码块（无预览切换按钮、无分栏）。
- 预览不渲染原始 HTML，避免注入与样式污染。
- 列表编辑：
  - 有序列表、无序列表、任务列表互相切换；
  - `Tab` / `Shift+Tab` 增加 / 减少缩进；
  - `Enter` 自动续写列表，有序列表自动递增编号；
  - 空列表项回车自动退出列表；
  - 删除有序列表项后自动重排剩余项序号：编辑器完成删除（删除内容含完整的有序列表项行及换行）后立即重排相邻连续有序列表块，顶层沿用删除前的块起始编号、嵌套层级从 1 开始，保留缩进与分隔符（`.` / `)`）。

### 3.3 代码语法高亮与排版

- 当前支持 **39 项代码 / 标记 / 配置 / 脚本语言**：既有 C++、Python、Java、JavaScript、JSON、YAML；本次补齐 C、C#、TypeScript、Ruby、Perl、PHP、Go、Rust、Swift、Kotlin、Objective-C、Pascal、D、Visual Basic、VBScript、ASP、JSP、HTML、CSS、SCSS、XML、JSON5、Batch、PowerShell、Unix Shell、AutoIt、NSIS、INI、Properties、Makefile、CMake、SQL、MSSQL。均按扩展名识别，并支持 `Makefile` / `GNUmakefile`、`CMakeLists.txt`、`Gemfile` / `Rakefile` 等特殊文件名；Markdown 与纯文本有独立的编辑 / 渲染路径，不计入这 39 项代码语言。
- Lexilla 词法器映射：

| 词法器 | 语言 |
| --- | --- |
| `cpp` | C、C++、Java、JavaScript、TypeScript、Go、Swift、Kotlin、Objective-C |
| `cil` | C# |
| `python` | Python |
| `ruby` / `perl` / `phpscript` / `rust` / `pascal` / `d` / `vb` / `vbscript` | 对应语言 |
| `hypertext` | HTML、ASP、JSP（内嵌脚本分别使用 JS / VB / Python / PHP 词表；ASP 默认 VBScript，JSP 补充 Java 词表） |
| `css` | CSS、SCSS（SCSS 开启变量与嵌套相关词法属性） |
| `xml` / `json` / `yaml` | XML、JSON / JSON5、YAML |
| `batch` / `powershell` / `bash` / `au3` / `nsis` | Batch、PowerShell、Unix Shell、AutoIt、NSIS |
| `props` / `makefile` / `cmake` / `sql` / `mssql` | INI 与 Properties、Makefile、CMake、SQL、MSSQL |

- **代码排版与视觉呈现**（参考 Notepad++ 的代码展示方式，兼顾 EasyPad 现有主题）：
  - **语法配色层次**：内置主题统一区分关键字（蓝色粗体）、控制流（紫色粗体）、数据类型（青色）、属性 / 函数（蓝灰）、字符串（琥珀）、数字（洋红）、注释（灰绿斜体）、运算符（中性灰）与错误（红色粗体）；7 套内置主题显式提供 `syntax.type` 与 `syntax.control`，全部语法角色对编辑区背景达到 WCAG AA（≥ 4.5:1），并保证关键字 / 控制流、类型 / 属性、字符串 / 数字、注释 / 字符串等易混角色不共用同色。
  - **缩进与字体间距**：代码文档默认 4 空格缩进，JSON / YAML / Markdown / 纯文本保持 2 空格；Tab 统一转为空格，代码与 JSON / YAML 显示缩进参考线；代码行距上下各补 2px、正文保持 3px，行号字号比代码正文小 1pt，保持紧凑而清晰的层次。
  - **行号与当前行高亮**：行号栏按总行数位数动态计算宽度（最小 40px，含左右留白），数字右对齐并使用主题行号前景色；当前行整行背景常显，与编辑区底色保持柔和但明确的区分。
  - **括号匹配**：光标位于括号上或紧邻 `()[]{}` 时，使用圆角描边 + 轻底色同时标记匹配的一对括号；遇到未匹配括号时切换为错误色提示；存在选区时自动清除，避免干扰选择。
  - **折叠标识**：行号右侧提供 16px 折叠栏，参考 VS Code 使用向右箭头表示已折叠、向下箭头表示已展开，不绘制连接线；仅代码语言开启折叠属性，支持点击折叠 / 展开（自动处理显示隐藏行），非代码文档关闭折叠与参考线。
  - **主题兼容与验证**：旧主题缺少 `type` / `control` 时继续回退到属性色 / 关键字色；单元测试覆盖全部内置主题的语法配色对比度、角色区分度及不同语言缩进宽度。

- **统一能力标准**：
  - **语言识别**：扩展名与特殊文件名自动识别，状态栏显示语言名；打开文件过滤器、会话恢复与「设置 → 代码高亮设置…」语言列表共享同一份注册表。
  - **词法高亮**：按词法器能力对注释、关键字、数据类型、控制流、字符串、数字、运算符、属性等角色分级着色；未单独定义的角色回退到属性色 / 关键字色。主题切换、自定义配色与代码字体 / 字号统一作用于全部语言。
  - **自定义规则**：可按语言追加关键字、数据类型、控制流词表，与内置词表合并去重；规则、配色覆盖、代码字体与字号持久化到 `settings.json`，旧配置缺少字段时使用默认值；未知语言 id 回退为纯文本。主题 JSON 缺少 `syntax.type` / `syntax.control` 时回退到属性色 / 关键字色。
  - **性能与兼容**：关键字仅在语言或设置变化时写入词法器，正文由 Lexilla / Scintilla 增量着色；文件超过 2 MB 时切换语言只同步着色可见区域，其余交由空闲与按需增量着色。旧会话与旧主题配置保持兼容。
- **能力边界与词法器差异**：EasyPad 提供语言识别与词法级高亮，不提供代码生成、AST / 语义分析、编译器级错误检测、补全或重构；语法校验与格式化仅覆盖 JSON 与 YAML。不同 Lexilla 词法器的解析深度并不等价：C# 的 `cil` 词法器没有独立数字样式；JSON5 复用 `json` 词法器，支持注释与转义序列，但无引号键、单引号字符串等 JSON5 专有语法不高亮且不标错误色；ASP / JSP 是 HTML 词法器的内嵌脚本模式，不进行服务端语义分析；部分语言的词表仅覆盖常用关键字与类型，不包含完整标准库 / 第三方符号。
- **可维护性**：语言定义、扩展名、显示名、词法器与内置词表集中在 `src/core/SyntaxHighlight.cpp` 的数据表（`kLanguages` / `RuleTexts`）中；`EditorHost` 只按词法器名称写入词表与属性并做样式分派。新增语言通常只需注册语言定义、补充词表，必要时增加词法器映射，即可自动接入文件过滤、状态栏、高亮设置对话框与会话持久化；单元测试校验 39 个语言 id 可解析且唯一、扩展名识别与内置规则非空。
- 代码字体默认按 JetBrains Mono → Cascadia Mono → Consolas 探测；可在代码高亮设置中选择字体与字号（9–32pt），代码文档、行号、Markdown 围栏代码与预览代码块统一使用该专属等宽字体。
- 自定义词表、语法配色与代码字体偏好写入 `settings.json`，不随主题 JSON 导入导出。

### 3.4 JSON / YAML

- Lexilla 语法高亮。
- JSON：
  - 2 空格格式化；
  - 使用 `ordered_json`，格式化后保留键顺序；
  - 语法错误精确定位到行、列与字节范围。
- YAML：
  - 2 空格缩进规范化；
  - 保留注释与块标量；
  - 检测 Tab 缩进错误；
  - 非 2 空格缩进给出警告；
  - 语法错误精确定位到行、列。
- 编辑停止后约 340ms（90ms 内容防抖 + 250ms 校验计时）自动校验；手动校验会同时打开问题面板。
- 编辑器波浪线高亮错误，问题面板点击可跳转到对应位置。
- 格式化失败时保留原文，并显示错误位置。

### 3.5 界面与体验

- 原生 Fluent 风格：自定义标题栏、菜单栏、图标工具栏、标签页、状态栏、问题面板。
- 七套内置主题：
  - Forest（默认）
  - EasyPad Fresh
  - Catppuccin Latte
  - Nord
  - Everforest
  - Dracula
  - Tokyo Night
- 主题同步作用于窗口、菜单、工具栏、标签、编辑器语法配色、预览区与状态栏；主题预览中心支持纵向滚动，并可切换「跟随系统明暗模式」、选择自定义强调色、导入 / 导出主题 JSON，取消时恢复原主题与强调色。
- 浅色主题保留云母（Mica）窗口背景；其余主题使用与配色一致的纯色窗口底色，避免壁纸颜色干扰深色界面。
- EasyPad Fresh 与 Everforest 主题配色重新调校，主色与语法色更柔和统一；主题配置内置四组柔和色板及明暗文字色，随主题 JSON 导入导出。
- 柔色强调色（鼠尾草绿 / 雾霾蓝 / 暖沙色 / 灰玫瑰）可按槽位单独开关或自定义填充色，用于次要按钮、状态标签、提醒标签与装饰元素；自定义色按 WCAG AA（4.5:1）自动推导明暗背景下的可读文字色，主题中心可即时预览，取消时完整还原。开关与自定义色属于用户偏好写入 `settings.json`，不随主题 JSON 导入导出；填充色设回默认即恢复主题配色。
- 会话状态改由后台线程串行保存：仅保留最新快照、切换标签不再同步写盘，退出前统一落盘，降低切换延迟并避免异常退出丢失未保存内容。
- 标题栏右侧「编辑 / 预览」胶囊状态组件，带平滑滑块与颜色过渡动画。
- 空格与 Tab 可视化：空格显示为点，Tab 显示为箭头；空格字符显示宽度为默认的 1.5 倍，连续空格清晰可辨且排版更紧凑。
- 工具栏快捷图标与大纲按钮的悬停高亮延迟 120ms 触发，并以 240ms 缓动渐变，快速划过不会闪烁。
- 选中区域使用不透明高对比背景，所有主题下边界清晰、文字可读。
- 工具栏文件组新增「新建 Markdown 文档」快捷图标，紧邻「新建文本」；采用独立的折角文档 + M 字形图标，悬停显示功能提示，点击即时创建空白 md 文档，并带 300ms 防抖避免连点重复创建。
- 工具栏提供「文档对比」快捷图标：并排双文档面板矢量图形，悬停提示与可访问名称为「文档对比（Ctrl+Shift+D）」，点击直接打开对比窗口。
- 查找与替换对话框采用独立视觉规范：无系统标题栏的「放大镜 + 标题 + 关闭」页眉、浅紫药丸选项卡、圆角输入框与内置清空按钮、可展开的高级选项区，以及紫色主按钮 + 描边次按钮的操作区。
- 多尺寸专属应用图标（16–256px），应用于窗口、任务栏、Alt+Tab 与资源管理器。
- 无障碍支持：工具栏按钮、标题栏胶囊均设置可访问名称与描述，便于自动化与辅助技术识别。

### 3.5 差异化优势

- **原生而非 Web 套壳**：直接使用 Direct2D / DirectComposition，启动快、内存占用可控。
- **核心逻辑可独立复用**：`easypad_core` 不依赖窗口系统，可用于 CLI、服务端或测试程序。
- **数据错误定位精确**：不仅提示「语法错误」，还提供行列、字节范围与问题跳转。
- **编码与换行不丢失**：打开什么编码就按什么编码保存，避免配置文件被隐式改写。
- **列表编辑语义完整**：有序编号递增、任务列表、空项退出、缩进层级均有专门处理。
- **预览安全**：Markdown 原始 HTML 不参与渲染。

---

## 4. 使用文档

### 4.1 常用操作

**查找与替换**

- `Ctrl+F` 或 **编辑 → 查找…**：打开「查找与替换」对话框，默认激活「查找」选项卡。
- `Ctrl+H` 或 **编辑 → 替换…**：打开同一对话框并激活「替换」选项卡。
- 「查找」与「替换」为两个独立选项卡，各自拥有查找内容、替换内容、选项、范围、状态与操作按钮；切换选项卡不会丢失各自的输入状态。
- 支持区分大小写、全字匹配与 `\n` 换行匹配。全字匹配仅命中独立的单词/字符序列，不会命中更长组合（例如 `cat` 不命中 `category`，`测试` 不命中 `测试用例`）。
- 查找范围可选「当前文件」或「全部已打开文件」；跨文件模式会实时统计所有打开文档的匹配数量，「查找下一个」可跨标签定位并显示命中文件名。
- 匹配结果以薄荷青圆角高亮；面板实时显示匹配数量。
- 「替换」逐个替换当前匹配，「全部替换」一次性替换；当前文档的全部替换为单个撤销步骤，可按 `Ctrl+Z` 还原。替换范围同样支持跨全部已打开文件。
- 「全部查找」：在底部打开「查找结果」面板，按文件名分组列出命中行号与上下文；点击文件行可折叠 / 展开该分组，点击具体命中可跳转到对应文档与行列；全局范围下编辑内容后会自动刷新统计与列表。
- 对话框为可拖动的非阻塞窗口：拖动页眉可在主窗口客户区内自由移动且不会被拖出主界面；显示期间主界面与标签栏保持可操作，切换文件不会关闭或重置窗口；再次按 `Ctrl+F` / `Ctrl+H` 会复用当前窗口并切换到对应选项卡。

**标签页**

- 按住标签左右拖动：调整标签顺序，拖动时显示目标槽位与插入位置，松开后平滑落位；顺序随会话保存。
- 右键标签页：关闭左侧所有标签、关闭右侧所有标签、关闭其他所有标签、重命名标签、设置标签颜色、恢复默认颜色。
- 设置标签颜色后，标签填充色与文字色立即更新，并随会话保存；恢复默认颜色后回到当前主题配色。
- 关闭多个标签时，汇总列出本次运行内实际修改且未保存的文件名与完整路径，仅弹出一次「保存并关闭」确认；取消则停止后续关闭，会话恢复带入的旧未保存草稿不弹框但仍写入会话。
- 重命名仅修改标签显示名称，不改变磁盘文件名。

**文档对比**

- 点击工具栏「文档对比」图标、按 `Ctrl+Shift+D` 或选择 **文件 → 文档对比…**：打开对比窗口，分别选择左侧与右侧文件。
- 顶部工具栏可随时更换文件、交换左右内容或重新对比；统计区显示修改 / 新增 / 删除的差异数量。
- 左右区域同步滚动，差异行整行着色；修改行内的具体字符差异以红色方框标出。
- 点击右侧差异列表条目或「定位」按钮可跳转到对应位置；「上一个差异」/「下一个差异」或 `F7` / `Shift+F7` 可循环遍历全部差异。
- 窗口宽度小于 940 DIP 时自动隐藏差异列表，仅保留导航按钮；重新拉宽后列表恢复显示。

**新建文档**

- `Ctrl+N`：新建普通文本。
- `Ctrl+Shift+N`：新建 Markdown 文档。
- 工具栏文件图标：前两个图标分别为「新建文本」与「新建 Markdown 文档」，点击即时创建对应空白文档；也可通过 `Ctrl+Shift+N` 或 **文件 → 新建 Markdown** 创建 Markdown。

**打开与保存**

- `Ctrl+O`：打开一个或多个文件。
- `Ctrl+S`：保存当前文档。
- `Ctrl+Shift+S`：另存为。
- 保存时沿用文档原始编码与换行风格。

**切换标签**

- `Ctrl+Tab`：下一个标签。
- `Ctrl+Shift+Tab`：上一个标签。
- 点击标签右侧 `×` 关闭；本次运行内实际修改且未保存时会列出文件名与完整路径并弹出确认。

**Markdown 预览**

- `Ctrl+Shift+V`：在编辑 / 分屏 / 仅预览之间循环。
- 标题栏胶囊：在「编辑」（分屏）与「预览」（仅预览）之间切换。
- 菜单：**格式 → Markdown 视图**。
- 分屏时可拖动中间分隔条（带夹点提示，光标变为左右箭头）调整左右区域宽度；拖动实时生效，单侧最小宽度 280 DIP，比例保持不变至下次调整。分屏时编辑区与预览区顶部留白、正文行高与内容基线保持对齐，两侧各自在右侧提供主题统一的纵向滚动条。
- 分屏时在任意一侧滚动滚轮，另一侧会同步滚动（预览侧平滑动画跟随）；滚到顶部 / 底部后继续滚动，两侧一起停住，不会出现一侧越界或错位。仅在预览模式或重建预览后保持当前阅读位置，切换文档时回到顶部。
- 代码块默认折叠显示前 3 行，底部显示已折叠行数与总行数胶囊；点击胶囊或右上角「展开 / 折叠」按钮展开完整代码，再次点击可重新折叠；右上角「复制」始终复制完整源码。
- 双击预览中的表格单元格进入单元格原地编辑（编辑框覆盖在单元格上方并高亮边框）：`Enter` 或点击编辑框外提交并立即重渲染，`Tab` / `Shift+Tab` 跳转到相邻单元格，`Esc` 取消；提交后自动保存并在状态栏显示保存成功 / 失败反馈，只读或无写权限文件会拒绝编辑并提示原因。
- 预览排版保持统一间隔：普通段落、列表与标题之间采用紧凑行距，表格、引用块与代码块前后保留标准空行；水平分割线采用细灰横线加居中珊瑚红菱形的统一样式。
- 预览中点击数学公式或 Mermaid 图表会就地展开「源码 + 实时预览」编辑卡片：源码编辑区位于上方（带行号，右上角可复制源码），下方实时渲染公式或图表并校验语法，出错时显示具体原因；卡片会自动滚动到完整可见。点击卡片外其他区域自动收起并写回 Markdown 源码，仅显示渲染结果；点击另一个公式或图表直接切换编辑对象，多对象并存时仅当前对象处于编辑态。
- 所见即所得模式（默认开启）：在仅预览模式下点击预览中的标题、段落、列表项、引用块、代码块或脚注定义，即在原位置展开带行号的 Markdown 源码编辑卡片（右上角可复制草稿，卡片高度随行数自适应）；点击卡片外其他区域、切换标签 / 视图或按 `Esc` 后，草稿立即写回源码并重新渲染为 Markdown 预览，切换流畅且保持阅读位置。`Ctrl+Shift+W` 或 **视图 → 所见即所得模式** / **格式 → Markdown 视图 → 所见即所得模式** 可关闭或重新开启；关闭后预览回归只读浏览。`Ctrl+S` 会先写回当前编辑块再保存。

**数学公式与 Mermaid 图表编辑**

- 工具栏 `∑` 按钮 / **格式 → Markdown 表格 → 插入/编辑数学公式…** / `Ctrl+Shift+E`：编辑光标所在的公式，或在选区 / 空选区插入新的行内或块级公式；默认公式为 `E = mc^2`。
- 工具栏「编辑 Mermaid 图表」按钮 / **格式 → Markdown 表格 → 插入/编辑 Mermaid 图表…** / `Ctrl+Shift+M`：编辑光标所在的 ```` ```mermaid ```` 围栏块，或在选区 / 空选区插入 `flowchart TD` 图表模板。
- 两个编辑器均提供源码输入、实时预览与语法校验；存在错误（如公式花括号不配对、上下标缺内容、Mermaid 图表声明或解析失败）时禁用「应用」，支持命令或语法警告以状态文字提示。应用结果作为单个撤销步骤写回源码，可按 `Ctrl+Z` 撤销。

**Markdown 列表**

- 工具栏列表图标切换有序 / 无序列表；任务列表通过 **格式 → Markdown 列表 → 任务列表** 切换。
- 无序列表嵌套层级对应不同标记：`•` → `◦` → `▪`，第 4 层起按此顺序循环；缩进每级 2 个全角空格，项目符号按行高居中叠绘。
- `Tab` / `Shift+Tab`：增加 / 减少一级缩进（2 个空格）。
- 在列表行按 `Enter`：自动续写。
- 在空列表项按 `Enter`：退出列表。
- 删除有序列表项整行（含换行）后：剩余项序号自动连续重排，例如 `1. / 2. / 3.` 删除 `1.` 后变为 `1. / 2.`。

**JSON / YAML**

- `Ctrl+Shift+F`：格式化。
- `Ctrl+Shift+K`：校验并打开问题面板。
- JSON / YAML 文件在工具栏显示「格式化」「校验」按钮，可直接点击。
- 点击问题面板中的条目：跳转到对应行列。

**主题与显示**

- **设置 → 编辑器主题**：切换七套主题；主题预览中心支持跟随系统明暗、自定义强调色与主题导入 / 导出，并可逐个开关柔色强调色、自定义填充色，即时预览次要按钮 / 状态标签 / 提醒标签 / 装饰色块的效果。
- **视图 → 自动换行** 或 `Alt+Z`。
- **视图 → 显示空格与 Tab 标记**：开关空白字符可视化。
- **视图 → 显示/隐藏问题面板**。
- **视图 → 显示侧边栏** 或 `Ctrl+Shift+B`：开关侧边栏；大纲支持点击标题定位与全部收起 / 展开，并可在「大纲 / 函数列表」页签间切换。
- **视图 → 显示最近文件侧边栏** 或 `Ctrl+Shift+L`：开关左侧最近文件侧边栏（与工具栏开关、状态栏左下角「最近文件」按钮等效）；点击列表项打开或激活对应标签。

### 4.2 快捷键

| 快捷键 | 功能 | 生效范围 |
|---|---|---|
| `Ctrl+N` | 新建普通文本 | 编辑器 |
| `Ctrl+Shift+N` | 新建 Markdown | 编辑器 |
| `Ctrl+O` | 打开文件 | 编辑器 |
| `Ctrl+S` | 保存 | 全局 |
| `Ctrl+Shift+S` | 另存为 | 全局 |
| `Ctrl+W` | 关闭当前标签 | 编辑器 |
| `Ctrl+Tab` / `Ctrl+Shift+Tab` | 下一个 / 上一个标签 | 编辑器 |
| `Ctrl+Shift+D` | 打开文档对比窗口 | 编辑器 |
| `F7` / `Shift+F7` | 下一个 / 上一个差异 | 文档对比窗口 |
| `Ctrl+Shift+V` | 切换 Markdown 视图 | 编辑器 |
| `Ctrl+Shift+W` | 切换所见即所得模式 | 全局 |
| `Ctrl+Shift+B` | 显示 / 隐藏侧边栏 | 全局 |
| `Ctrl+Shift+L` | 显示 / 隐藏最近文件侧边栏 | 全局 |
| `Ctrl+B` / `Ctrl+I` | 加粗 / 斜体 | 编辑器 |
| `Ctrl+K` | 插入链接 | 编辑器 |
| `` Ctrl+` `` | 行内代码 | 编辑器 |
| `Ctrl+T` | 插入表格 | 编辑器 |
| `Ctrl+Shift+C` | 插入代码块 | 编辑器 |
| `Ctrl+Shift+E` | 插入 / 编辑数学公式 | 编辑器 |
| `Ctrl+Shift+M` | 插入 / 编辑 Mermaid 图表 | 编辑器 |
| `Ctrl+P` | 打印设置 | 全局 |
| `Ctrl+/` | 打开快捷键面板 | 编辑器 |
| `Ctrl+F` / `Ctrl+H` | 查找 / 替换 | 全局 |
| `Ctrl+A` | 全选 | 全局 |
| `Ctrl+Shift+F` | 格式化 JSON / YAML | 全局 |
| `Ctrl+Shift+K` | 校验 JSON / YAML | 编辑器 |
| `Alt+Z` | 自动换行 | 编辑器 |
| `Alt+0` / `Alt+Shift+0` | 全部折叠 / 全部展开（仅代码语言） | 编辑器 |
| `Ctrl+Alt+F` / `Ctrl+Alt+Shift+F` | 折叠 / 展开当前层级（仅代码语言，保持子层级状态） | 编辑器 |
| `Alt+Shift+F` / `Alt+Shift+V` | 格式化 / 校验（兼容别名） | 编辑器 |
| `Tab` / `Shift+Tab` | 缩进 / 反缩进 | 编辑器 |
| `Enter` | 列表自动续写 / 空列表项退出 | 编辑器 |
| `Ctrl+Z` / `Ctrl+Y` / `Ctrl+Shift+Z` | 撤销 / 重做 / 重做 | 全局 |
| `Ctrl+X` / `Ctrl+C` / `Ctrl+V` | 剪切 / 复制 / 粘贴 | 编辑器 |

> **全局**：焦点位于编辑区、预览或侧边栏等任意位置均生效；**编辑器**：需先点击编辑区使其获得焦点。撤销、剪贴板、方向键、Home / End、PageUp / PageDown 等编辑操作由 Scintilla 原生提供。

### 4.3 核心 API

核心库目标为 `easypad_core`，头文件位于 `src/core`。以下示例可直接用于 CLI、测试或其他宿主程序。

在自己的 CMake 工程中复用时，可先 `add_subdirectory(EasyPad)`，然后：

```cmake
target_link_libraries(your_target PRIVATE easypad_core)
```

#### 4.3.1 文档读取与保存

```cpp
#include "core/DocumentIO.h"

#include <filesystem>
#include <string>

easypad::DecodedText decoded;
std::string error;

if (!easypad::loadTextFile(std::filesystem::path("config.json"), decoded, error))
{
    // error 中包含失败原因
}
// decoded.text 为 UTF-8 + LF；decoded.encoding / decoded.eol 记录原始格式

if (!easypad::saveTextFile(std::filesystem::path("config.json"), decoded.text,
        decoded.encoding, decoded.eol, error))
{
    // 写入失败
}
```

`loadTextFile` 会自动识别 UTF-8、UTF-8 BOM、UTF-16 LE / BE（带 BOM），并统一转换为 UTF-8 + LF；`saveTextFile` 按指定编码与换行风格写回。

#### 4.3.2 JSON 校验与格式化

```cpp
#include "core/JsonService.h"

const std::string jsonText = R"({"name": "EasyPad", "version": 1})";

const easypad::ValidationResult validation = easypad::validateJson(jsonText);
if (validation.hasErrors())
{
    const easypad::TextIssue& issue = validation.issues.front();
    // issue.start.line / issue.start.column：1 基行列
    // issue.from / issue.to：UTF-8 字节偏移，可直接用于 Scintilla 高亮
    // issue.message：错误说明
}

const easypad::FormatResult formatted = easypad::formatJson(jsonText);
if (formatted.ok)
{
    // formatted.text 为 2 空格缩进、保留键顺序的 JSON
}
```

#### 4.3.3 YAML 校验与格式化

```cpp
#include "core/YamlService.h"

const easypad::ValidationResult validation = easypad::validateYaml(yamlText);
if (validation.hasErrors())
{
    const easypad::TextIssue& issue = validation.issues.front();
    // issue.start.line / column 为错误位置
}

const easypad::FormatResult formatted = easypad::formatYaml(yamlText);
if (formatted.ok)
{
    // 2 空格缩进，保留注释与块标量
}
```

#### 4.3.4 Markdown 预览解析

```cpp
#include "core/MarkdownPreview.h"

const easypad::PreviewDocument preview =
    easypad::buildMarkdownPreview("# 标题\n\n- 项目一\n- 项目二\n");

for (const easypad::PreviewLine& line : preview.lines)
{
    // line.style：段落 / 标题 / 列表 / 引用 / 代码块 / 表格等
    // line.indent：列表缩进层级
    for (const easypad::PreviewRun& run : line.runs)
    {
        // run.text：std::wstring
        // run.style.strong / emphasis / code / link / strikethrough / marker
        // run.mathSource / mathSourceStart / mathSourceEnd：公式源码与文档字节范围
        // run.mathDisplay / mathMultiline：块级公式与跨行定界符标记
    }
    // line.mermaid[i].sourceStart / sourceEnd / contentStart / contentEnd：图表围栏范围
}
```

预览模型只包含结构化文本与样式，不包含原始 HTML，宿主可自行决定如何渲染。`core/MarkdownObjectRanges.h` 提供 `scanMathRanges` / `scanMermaidBlocks` 与包含关系查询；`core/MathFormula.h`、`core/MermaidValidation.h` 分别提供 `validateLatexMath` 与 `validateMermaidSource` 语法校验，供编辑器在原位更新公式与图表源码。

#### 4.3.5 Markdown 列表编辑

```cpp
#include "core/MarkdownListService.h"

// 切换选中行的列表类型
const easypad::ListEditResult toggled = easypad::toggleList(
    text, selectionStart, selectionEnd, easypad::MarkdownListKind::TASK);
const std::string toggledText = easypad::applyTextChanges(text, toggled.changes);

// 增加 / 减少一级缩进（selectionStart / selectionEnd 需基于当前文本）
const easypad::ListEditResult indented =
    easypad::indentLines(text, selectionStart, selectionEnd, true);
const std::string indentedText = easypad::applyTextChanges(text, indented.changes);

// 回车续写列表
const easypad::ListEnterResult next =
    easypad::continueListOnEnter(lineText, caretOffsetInLine);
if (next.handled)
{
    // 用 [next.replaceFrom, next.replaceTo) 替换为 next.insert
}

// 删除有序列表项后重排剩余项编号（deletedText 为本次删除的原文）
const easypad::ListEditResult renumbered =
    easypad::renumberOrderedListAfterDelete(textAfterDelete, deletionPosition, deletedText);
const std::string renumberedText =
    easypad::applyTextChanges(textAfterDelete, renumbered.changes);
```

#### 4.3.6 文本工具

```cpp
#include "core/TextUtils.h"

const easypad::TextPosition pos = easypad::text::positionAt(text, byteOffset);
const std::size_t offset = easypad::text::offsetAt(text, pos);
const easypad::TextLanguage language =
    easypad::text::detectLanguageFromName("README.md");
const std::size_t words = easypad::text::countWords(text);
```

#### 4.3.7 应用层扩展点

- `easypad::EditorHost`（`src/app/EditorHost.h`）：封装 Scintilla 的创建、宿主窗口、通知、主题、空白字符与编辑命令。属于应用层，不承诺与核心库相同的稳定性。
- `easypad::GetEditorPalette` / `easypad::GetEditorThemeName`（`src/app/EditorThemes.h`）：查询七套内置主题的语法配色与名称。
- `easypad::App`（`src/app/App.h`）：主窗口与文档管理，可参考其主题应用、菜单构建与快捷键分发方式。

### 4.4 典型使用场景

**场景一：修复 JSON 配置错误**

1. 打开 `.json` 文件；
2. 编辑器自动校验，波浪线标出错误；
3. `Ctrl+Shift+K` 打开问题面板并跳转到首个错误；
4. 修复后 `Ctrl+Shift+F` 格式化。

**场景二：编写任务清单**

1. `Ctrl+Shift+N` 新建 Markdown；
2. 工具栏切换任务列表；
3. 输入任务后回车自动续写；
4. `Enter` 在空任务项退出列表；
5. 右侧预览实时显示复选框。

**场景三：对比编辑与预览**

1. 打开 Markdown 文档，默认进入「仅预览」专注阅读；
2. 点击标题栏胶囊或按 `Ctrl+Shift+V` 切换到「分屏」对照编辑；
3. 再切换回「仅预览」继续阅读。

---

## 5. 配置说明

### 5.1 运行时配置

主题选择与自动换行偏好会写入 `%APPDATA%\EasyPad\settings.json` 并在下次启动恢复；其余运行时选项仅对当前会话生效，退出后恢复默认。

| 配置项 | 入口 | 可选值 | 默认值 | 说明 |
|---|---|---|---|---|
| 编辑器主题 | 设置 → 主题预览中心… | Forest / EasyPad Fresh / Catppuccin Latte / Nord / Everforest / Dracula / Tokyo Night | Forest | 同步应用到界面外壳、编辑器、预览与状态栏 |
| Markdown 视图 | 格式 → Markdown 视图；标题栏胶囊；`Ctrl+Shift+V` | 编辑 / 分屏预览 / 仅预览 | Markdown 文档为仅预览 | 按文档保存于内存，不持久化 |
| 自动换行 | 视图 → 自动换行；`Alt+Z` | 开 / 关 | 关 | 对所有文档生效，随 `settings.json` 持久化 |
| 空格与 Tab 标记 | 视图 → 显示空格与 Tab 标记 | 开 / 关 | 关 | 空格显示为点，Tab 显示为箭头 |
| 问题面板 | 视图 → 显示/隐藏问题面板 | 显示 / 隐藏 | 隐藏 | 手动校验或格式化失败时自动显示 |
| 文档编码 | 自动读取 | UTF-8 / UTF-8 BOM / UTF-16 LE / UTF-16 BE（带 BOM） | 跟随文件 | 保存时沿用原编码 |
| 换行风格 | 自动读取 | LF / CRLF | 跟随文件 | 新建文件默认 CRLF |
| 窗口尺寸 | 自动 | 最小 900 × 600 | 根据工作区自适应 | 初始不超过 1800 × 1040 |

### 5.2 固定参数

以下参数当前作为常量写在源码中，修改后需要重新编译。

| 参数 | 值 | 位置 |
|---|---|---|
| 缩进宽度 | 代码 4 个空格；JSON / YAML / Markdown / 纯文本 2 个空格 | `SyntaxHighlight::IndentWidth` / `EditorHost::ApplyLanguageRules` |
| Tab 行为 | 使用空格，不使用真实 Tab 字符 | `SCI_SETUSETABS(FALSE)` |
| 代码字体 / 字号 | 默认自动探测代码字体、正文 12pt；可在「设置 → 代码高亮设置…」覆盖并持久化 | `AppFonts` / `EditorHost::SetDefaultStyles` |
| 行号字体 | 跟随代码字体，字号为代码字号减 1（默认 11pt） | `EditorHost::SetDefaultStyles` |
| JSON 格式化缩进 | 2 空格 | `JsonService` |
| YAML 格式化缩进 | 2 空格 | `YamlService` |
| Markdown 预览防抖 | 90ms | `App::OnTextModified` |
| 正文行距倍率 | 1.5 倍（编辑区与预览统一，编辑区行高直接取预览正文行高） | `EditorHost::SetDefaultStyles` / `PreviewTextEdit::SetLineSpacingScale` |
| 代码块默认折叠 | 前 3 行；≤3 行不折叠，折叠提示行最小高度 36 DIP | `App::BuildPreview` / `PreviewTextEdit` |
| 预览分割线 | 1 DIP 细灰线 `#CFD3CE` + 4 DIP 半径珊瑚红菱形 `#CB5D4B`，行盒留白 56 DIP | `PreviewTextEdit::DrawHorizontalRules` |
| 编辑器 / 预览滚动条 | 宽 10 DIP、最小滑块 26 DIP、常显不收缩 | `EditorScrollBar` / `PreviewTextEdit` |
| 代码块 / 表格渐显时长 | 0.22s | `PreviewTextEdit::kRevealDuration` |
| JSON / YAML 自动校验延迟 | 约 340ms（90ms + 250ms） | `App::OnTextModified` / `App::OnContentTimer` |
| 新建文件编码 | UTF-8 | `App::NewDocument` |
| 新建文件换行 | CRLF | `App::NewDocument` |
| 默认主题 | Forest | `easypad::kDefaultThemeId`（`src/app/BuiltinThemes.h`） |
| 默认空白字符显示 | 关闭 | `App::showWhitespace_` |
| 空格显示宽度 | 默认宽度的 1.5 倍 | `thirdParty/Scintilla/src/EditView.cxx`（`spaceWidthMultiplier`） |
| 按钮悬停延迟 / 过渡 | 120ms / 240ms | `App::ApplyHoverTiming` |

### 5.3 构建配置

| CMake 选项 | 默认值 | 说明 |
|---|---|---|
| `EASYPAD_BUILD_APP` | `ON` | 构建 GUI 应用 `EasyPad` |
| `EASYPAD_BUILD_TESTS` | `ON` | 构建 Catch2 单元测试 `easypad_tests` |
| `CMAKE_BUILD_TYPE` | 由脚本设为 `Release` | 构建类型 |
| `CMAKE_MSVC_RUNTIME_LIBRARY` | `MultiThreaded` | 静态 CRT（/MT） |
| `CMAKE_CXX_STANDARD` | `20` | 强制 C++20 |

`tools/build.ps1` 参数：

| 参数 | 说明 |
|---|---|
| `-Configuration <Debug/Release>` | 构建配置，默认 `Release` |
| `-Clean` | 删除 `build/msvc` 后重新配置 |
| `-SkipTests` | 跳过测试构建与执行 |
| `-Release` | 以 Release 配置构建成功后打包到 `build/release`（exe + README + LICENSE + `EasyPad-<版本号>.zip`），压缩包版本号从 CHANGELOG/README 动态读取 |

### 5.4 配置文件说明

运行时数据保存在 `%APPDATA%\EasyPad\` 下：

| 文件 | 内容 | 写入时机 |
|---|---|---|
| `settings.json` | 主题 ID、是否跟随系统明暗、自定义强调色、柔色强调色开关与自定义填充色、自动换行、代码高亮自定义词表 / 语法配色 / 代码字体与字号 | 主题预览中心或代码高亮设置点击「确定」、切换主题或自动换行时 |
| `session.json` | 打开的标签、标签颜色、未保存文本、光标、视图模式、活动标签与最近文件路径列表（`recentFiles`，上限 30 条） | 状态变化时提交给后台写入器、打开 / 保存文件与退出应用前落盘；启动时自动恢复 |

代码高亮相关配置示例（未填写的配色自动跟随当前主题）：

```json
{
  "customRules": {
    "cpp": {
      "keywords": ["my_keyword"],
      "types": ["MyType"],
      "controlFlow": ["foreach"]
    }
  },
  "syntaxColors": {
    "keyword": "",
    "type": "",
    "control": "",
    "comment": "",
    "string": "",
    "number": ""
  },
  "codeFont": "Cascadia Mono",
  "codeFontSize": 12
}
```

空白字符显示等选项仍只保存在内存中，不写入配置文件；自动换行偏好与代码高亮设置会随 `settings.json` 持久化；Markdown 任务列表、数学公式、图片与 Mermaid 始终启用，旧版本残留的 `markdown` 开关字段加载时忽略，并在下次保存设置时移除。删除 `settings.json` 或 `session.json` 即可分别恢复默认设置 / 空会话。

---

## 6. 常见问题

### Q1：构建时提示找不到 CMake 或 Ninja？

请安装 CMake 3.20+ 与 Ninja，并确保它们位于 `PATH` 中。构建脚本还会尝试默认安装路径 `C:\Program Files\CMake\bin`。

### Q2：提示 `MSVC was not found`？

请在 **Visual Studio Developer PowerShell** 中运行构建脚本，或安装带有「使用 C++ 的桌面开发」工作负载的 VS 2022 Build Tools，并设置 `EASYPAD_MSVC_ROOT` 等环境变量。

### Q3：链接时报 `LNK1104: cannot open file ...EasyPad.exe`？

上一次运行的编辑器进程仍在占用可执行文件。关闭窗口，或执行：

```powershell
Get-Process EasyPad -ErrorAction SilentlyContinue | Stop-Process -Force
```

然后重新构建。

### Q4：为什么重启后空白字符显示设置恢复默认？

主题选择与自动换行偏好会持久化到 `%APPDATA%\EasyPad\settings.json`，重启后保留；空白字符显示等选项仅保存在内存中，重启后恢复默认。参见 [5.4 配置文件说明](#54-配置文件说明)。

### Q5：打开文件提示「文件包含二进制内容」？

程序会检查文件前 4KB，若出现 NUL 字节则视为二进制文件并拒绝打开。这是为了避免把图片、可执行文件等误当作文本载入。

### Q6：JSON 格式化后键顺序会变化吗？

不会。JSON 使用 `nlohmann::ordered_json`，格式化保留原始键顺序，仅调整缩进与空白。

### Q7：YAML 格式化会丢失注释或块标量吗？

不会。格式化器保留注释与 `|` / `>` 块标量，并把缩进规范为 2 空格。若格式化结果无法再次通过解析校验，会回退为原文并提示错误。

### Q8：Markdown 预览为什么不显示 HTML？

预览解析器不输出原始 HTML，以避免脚本注入和样式污染。Markdown 语法本身（标题、列表、表格、代码块等）均正常渲染。

### Q9：快捷键没有反应？

快捷键分为全局与编辑器内两类：`Ctrl+S`、`Ctrl+Shift+S`、`Ctrl+Z` / `Ctrl+Y`、`Ctrl+A`、`Ctrl+F` / `Ctrl+H`、`Ctrl+Shift+F`、`Ctrl+Shift+B` 等在任意面板焦点下可用；新建 / 打开、标签切换、Markdown 格式与缩进等编辑操作需先点击编辑区使其获得焦点。完整列表与生效范围见 [4.2 快捷键](#42-快捷键)。

### Q10：大文件 Markdown 预览卡顿？

预览会在输入停止约 90ms 后重新解析整个文档。编辑超大 Markdown 时，可切换到「仅编辑」模式，或关闭预览面板以降低开销。

### Q11：Windows 10 上窗口背景不是云母效果？

云母（Mica）依赖 Windows 11 的合成能力。Windows 10 或系统关闭透明效果时，程序会自动回退为纯色背景，这是预期行为。

### Q12：任务栏图标没有立即变化？

图标已嵌入可执行文件并通过 `WM_SETICON` 应用。若任务栏仍显示旧图标，通常是 Explorer 图标缓存导致，重启 Explorer 或重新登录后刷新。

---

## 7. 贡献指南

### 7.1 开发环境搭建

1. 安装 Visual Studio 2022（含 C++ 桌面开发工作负载）、Windows SDK、CMake、Ninja。
2. 克隆仓库并进入目录。
3. 运行 `.\tools\build.ps1`，确认应用与测试均可构建。
4. 使用 Visual Studio 打开根目录（CMake 工程）或直接使用 VS Code + CMake Tools。

### 7.2 分支与提交规范

- 从 `main` 创建功能分支：
  - `feature/<short-name>`
  - `fix/<short-name>`
  - `docs/<short-name>`
- 提交信息遵循 Conventional Commits：

```text
feat: 增加 YAML 缩进警告
fix: 修复标题栏胶囊文字垂直偏移
docs: 补充核心 API 示例
refactor: 抽离编辑器主题配色
test: 覆盖空列表项回车退出
chore: 更新第三方依赖版本
```

- 一个提交只包含一个逻辑变更，提交信息说明「为什么」而不只是「改了什么」。
- 不要提交构建产物、临时文件或调试输出。

### 7.3 PR 流程

1. Fork 仓库并创建分支。
2. 完成修改，补充或更新测试。
3. 本地运行完整构建与测试：

```powershell
.\tools\build.ps1
```

4. 提交 PR，说明：
   - 变更目的与范围；
   - 影响的模块；
   - 验证方式与结果；
   - 涉及界面的变更请附截图（不同主题、900×600 与默认尺寸）。
5. 等待代码审查，按反馈修改。

### 7.4 代码规范

- C++20；使用 4 个空格缩进，Allman 大括号风格。
- 类名使用 PascalCase；函数与局部变量使用 camelCase；私有成员使用小驼峰加 `_` 后缀。
- 常量使用 `constexpr`；枚举优先使用 `enum class`，枚举值全大写。
- 优先使用 `std::unique_ptr` / `std::shared_ptr`，避免裸 `new` / `delete`；遵循 RAII。
- 输入参数优先 `const&`；不修改状态的成员函数加 `const`。
- 不使用 `using namespace std;`。
- 核心逻辑不要依赖窗口系统；UI 相关代码放在 `src/app`。
- 修改第三方库应尽量避免；如必须修改，需在 PR 中说明原因并记录上游版本。当前 Scintilla 有空格宽度补丁（`EditView.cxx`），vendored ZufyUI 2.0.1 的 `TextEdit` 也有项目内定制（行距倍率、项目符号叠绘、平滑滚动、富文本行缓存复用与渲染锁），升级上游版本时需逐项重新核对。
- 新增用户可见功能时同步更新 `CHANGELOG.md`。

### 7.5 测试与验收

- 核心逻辑变更必须补充 Catch2 测试（`tests/test_core.cpp`）。
- 运行：

```powershell
ctest --test-dir build/msvc --output-on-failure
```

- 界面变更至少验证：
  - 900 × 600 与默认窗口尺寸；
  - 浅色、深色及自定义主题；
  - 高 DPI 下无裁剪或错位；
  - 文本选择、Markdown 预览、问题面板跳转正常。

---

## 8. 项目结构

```text
EasyPad/
├─ CMakeLists.txt              # 顶层构建配置
├─ CHANGELOG.md                # 更新记录
├─ README.md
├─ src/
│  ├─ core/                    # 与 UI 解耦的核心库 easypad_core
│  │  ├─ TextTypes.h           # 语言、编码、换行、问题、格式化结果
│  │  ├─ TextUtils.h/.cpp      # UTF-8/UTF-16、行列转换、语言识别、字数统计
│  │  ├─ SyntaxHighlight.h/.cpp # 语言注册表、扩展名识别、内置词表与规则合并
│  │  ├─ DocumentIO.h/.cpp     # 文本读取、编码识别、保存
│  │  ├─ JsonService.h/.cpp    # JSON 校验与格式化
│  │  ├─ YamlService.h/.cpp    # YAML 校验与缩进规范化
│  │  ├─ MarkdownListService.h/.cpp  # Markdown 列表切换、缩进、回车续写
│  │  ├─ MarkdownObjectRanges.h/.cpp # 公式与 Mermaid 围栏的源码范围扫描
│  │  ├─ MarkdownPreview.h/.cpp      # Markdown 预览模型
│  │  ├─ MathFormula.h/.cpp          # LaTeX 公式转换与语法校验
│  │  ├─ MermaidFlowchart.h/.cpp     # Mermaid 流程图解析与布局
│  │  ├─ MermaidSequence.h/.cpp      # Mermaid 时序图解析与布局
│  │  ├─ MermaidValidation.h/.cpp    # Mermaid 源码语法校验
│  │  ├─ ScrollSync.h/.cpp           # 分屏滚动同步的进度归一化换算
│  │  ├─ DiffService.h/.cpp          # 行级 + 字符级文档差异识别
│  │  └─ TabReorder.h                # 标签拖动排序的槽位计算与排列校验
│  └─ app/                     # ZufyUI + Scintilla 桌面应用
│     ├─ main.cpp
│     ├─ App.h/.cpp            # 主窗口、菜单、文档与主题管理
│     ├─ EditorHost.h/.cpp     # Scintilla 宿主与编辑命令
│     ├─ EditorThemes.h/.cpp   # 七套编辑器配色
│     ├─ MermaidDiagramRenderer.cpp # 预览中的 Mermaid 图表绘制
│     ├─ PrintService.h/.cpp   # 打印与 PDF 导出服务
│     ├─ UiDialogs.h/.cpp      # 对话框与公式 / Mermaid 实时编辑器
│     ├─ ViewModeToggle.h/.cpp # 标题栏编辑/预览胶囊
│     ├─ DiffWindow.h/.cpp     # 文档对比窗口（分屏、同步滚动、差异导航）
│     ├─ app.rc                # 应用资源
│     └─ res/EasyPad.ico       # 多尺寸应用图标
├─ tests/
│  └─ test_core.cpp            # Catch2 单元测试
├─ thirdParty/                 # 内置第三方依赖
│  ├─ ZufyUI/
│  ├─ Scintilla/
│  ├─ Lexilla/
│  ├─ nlohmann_json/
│  ├─ yaml-cpp/
│  ├─ md4c/
│  └─ Catch2/
├─ tools/
│  └─ build.ps1                # 一键构建与测试脚本
└─ build/                      # 生成目录（不提交）
```

---

## 9. UI 设计规范

EasyPad 的主窗口、关于、快捷键、格式化错误、退出与关闭标签确认界面共用同一套视觉规范，后续新增界面需沿用以下参数。

### 9.1 色彩

| 角色 | 色值 | 用途 |
|---|---|---|
| 主色 | `#18BDB3` | 主按钮、活动标签、强调文字与图标 |
| 主色悬停 / 按下 | `#3ACDC4` / `#11A79E` | 按钮交互态 |
| 辅助色 | `#E8F5FA` | 次级按钮、标签底、提示区、键帽 |
| 窗口背景 | `#F5FAFC` | 窗口与工作区底色 |
| 表面 | `#FFFFFF` | 工具栏、编辑区、预览区与卡片 |
| 主文字 | `#263B50` | 标题与正文 |
| 次要文字 | `#5F7A8C` | 状态栏、说明文字 |
| 边框 / 分隔 | `#DCEBF2` / `#E8F2F6` | 卡片描边、状态栏分隔 |
| 成功 | `#22C55E` | 「实时同步」状态圆点 |

### 9.2 形状与阴影

- 圆角：卡片、工具栏、对话框统一 12px；按钮 10px；标签页与键帽 6～8px。
- 阴影：柔和浅灰蓝（`#2B4A5E`，约 16% 透明度），仅用于工具栏、编辑区、预览区与浮层卡片。
- 间距：窗口内容外边距 12～26px，卡片内边距 8～18px，状态栏高度 32px。

### 9.3 控件与图标

- 图标统一使用 Segoe Fluent Icons（Windows 10 回退 Segoe MDL2 Assets）线性字形，工具栏图标 16px。
- 主按钮为青绿底 + 白字 + 10px 圆角；次按钮为浅蓝底 + 深青文字；幽灵按钮为白底 + 次要文字色。
- 快捷键必须使用独立键帽组件渲染（浅蓝底、6px 圆角），不得以普通文本替代。
- 所有界面共享同一套主题角色，切换编辑器主题时窗口、工具栏、对话框与状态提示同步更新。

---

## 10. 许可证

本项目采用 **MIT License** 发布。

```text
MIT License

Copyright (c) 2026 EasyPad contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

`thirdParty/` 下的第三方组件归各自作者所有，遵循其各自的开源许可证；使用或再分发时请保留对应版权与许可证声明。

---
