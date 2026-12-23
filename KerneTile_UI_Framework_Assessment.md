# EasyPad UI 框架技术评估：ZufyUI 与 KerneTile

评估日期：2026-12-23  
评估对象：EasyPad 当前 vendored ZufyUI 2.0.1；用户指定仓库 `my18710728376-glitch/KerneTile` 的 `main` 分支。  
范围：静态源码、项目调用点、GitHub API 元数据、README / roadmap / CI 配置。未在本机克隆或构建 KerneTile，因此报告不把其 README 性能数字当作独立实测。

## 决策摘要

**建议短期保留 ZufyUI，不把完整迁移列入当前版本计划。** KerneTile 的组件组织、平台范围、自动化测试和样式分层明显更完整；但 EasyPad 对 ZufyUI 的依赖覆盖 19 个应用源文件，且包含至少 12 个直接继承 ZufyUI 控件的自定义组件、一个高度定制的 Markdown 富文本编辑器、原生 Scintilla HWND 宿主、主题接线及多个原生对话框。目标框架公开目录中未找到与当前 `HwndView` 等价的 Win32 子窗口宿主，也没有现成的 EasyPad Markdown 结构化表格/嵌入块 API。整体替换会变成一次 UI 层重写与平台集成，而不是控件名称替换。

建议先做 **2–3 周的隔离技术验证**，只验证 KerneTile Windows 后端、Scintilla HWND 集成、Markdown 自定义绘制、主题注入、无障碍与关闭/恢复行为。只有这些验证通过、并有明确的跨平台产品目标时，再启动迁移。若只为现有 Windows 产品换 UI 框架，收益不足以抵消约 **35–55 人日迁移成本**；从零重建约 **55–90 人日**。

## 证据边界

目标 URL 是 `my18710728376-glitch/KerneTile`。GitHub API 证实它是 `Laster-dev/KerneTile` 的 fork；截至评估时 fork 的 `main` 与上游 `main` 比较结果为 `identical`，ahead/behind 均为 0。因此，控件与架构判断针对该 fork 当前源代码；社区数据采用上游数据。fork 自身显示 0 stars、0 forks、0 open issues、0 releases、0 Actions runs，这些数值不代表上游社区规模。

KerneTile README 与 CHANGELOG 写有控件覆盖、后端、内存、体积和测试等描述。下文将它们标为仓库自述；没有使用相同机器、同一 UI 工作负载和统一测量方法复核的性能数字，不用于性能结论。

## 技术对比

| 维度 | ZufyUI 2.0.1（EasyPad 当前） | KerneTile 目标仓库 | 对 EasyPad 的实际影响 |
|---|---|---|---|
| 产品与平台定位 | 纯头文件 C++20 Windows UI 库；Direct2D 1.1、DirectWrite、DirectComposition、DXGI；Win32 窗口、UIA、IME、系统文件对话框 | C++20 声明式 UI 框架；仓库自述覆盖 Windows、Linux、macOS、Android、Web/WASM，并区分 PAL、控件与 KerneTile-Core 渲染核心 | 当前应用是 Win32 桌面产品。换框架不会自动迁移 Scintilla、文档服务或原生窗口行为；还需重新建立 HWND 宿主与消息路由契约 |
| 组件覆盖 | Button、Label、TextBox、TextEdit、Menu、MenuBar、ScrollViewer、Card、Grid/Row/Column、Tree/List/Table、Tab、Split、Drawer、Chart、HwndView 等；库自述是 Fluent 风格 | 目标源码有约 48 个 `widgets/<name>` 控件目录，含 Button、TextArea/TextBox、DataGrid、ScrollView、TabView、TreeView、NavigationView、Chart、SplitView、Canvas、Popup 等 | 一般应用控件覆盖充足。EasyPad 特有的 PreviewTextEdit、RichTableGrid、代码块按钮、Mermaid/数学/图片嵌入与 Scintilla HWND 桥没有证据表明可直接替换 |
| API 设计 | 以可变控件对象、setter、信号槽、容器类与 `shared_ptr` 为主；应用代码以命令式构树和更新状态为主 | README 示例以构造参数、容器初始化列表、链式属性和 `State<T>`/双向绑定为主；控件拆成 data/style/logic；公开接口按小写方法组织 | API 迁移面不止语法。事件订阅、对象生命周期、焦点/捕获、更新调度、绑定与布局时机都要重新设计 |
| 样式与主题 | `ThemeManager`、ThemeRole、StyleProvider/StyleTokens、控件状态样式；EasyPad 自己维护主题 JSON、预览、代码高亮色和应用层主题同步 | 仓库自述有 Theme/DesignTokens、StyleRegistry、三层 Data/Style/Logic、全局/范围/控件级可插拔样式 | KerneTile 在样式扩展结构上更规整；但 EasyPad 主题语义与预览中心仍需逐角色映射，不能把 JSON 原样接入视作完成 |
| 自定义绘制 | 直接暴露 Direct2D/DirectWrite 自绘能力；EasyPad 当前用它绘制大纲行、图标、分隔条、Markdown 表格/代码按钮/嵌入块及专用弹窗预览 | Canvas、PaintContext、RenderNode、矢量路径及 GPU/CPU 渲染由独立内核管理 | 绘制代码需要改写到 PaintContext / Canvas；文字测量、像素吸附、裁剪、缓存、失效区域和动画语义需逐项对齐 |
| 原生控件宿主 | `HwndView` 直接嵌入 Scintilla HWND；EasyPad 编辑器、对比视图沿用原生 Scintilla | 公开目录检查未找到 `HwndView` 或相同名字的 Win32 子 HWND 宿主 API；框架提供自身 PAL 窗口 | 这是迁移关键门槛。需原型验证 HWND 子窗口在新窗口/合成器下的裁剪、Z 顺序、焦点、IME、DPI、拖动选区与重绘。未通过前不能承诺编辑体验完整 |
| 滚动与渲染 | Direct2D/DirectComposition；近期针对平滑滚动、增量排版、懒加载、行高校正做过项目内定制 | 仓库源码有 SmoothScrollPhysics、dirty tile、scroll repaint 路径；README/源码描述 GPU/CPU 后端与局部更新 | 架构上有潜在收益，但不能从“瓦片/脏区”直接推断 EasyPad 长 Markdown 更快；须用相同文档、视口、刷新率测量帧时间、输入延迟和 CPU/GPU 占用 |
| 无障碍与输入 | Win32/UIA、IMM32 等路径已用于实际应用，ZufyUI 有相应 provider；EasyPad 还对自定义按钮和弹窗补充 accessible name | 仓库自述有 A11y 树、多平台桥、IME；roadmap 仍列 Linux AT-SPI 等缺项 | 需要重新核验 Windows UIA provider、读屏、键盘焦点顺序、中文 IME 组合与候选框定位，不应把跨平台声明视为所有平台同等完成 |
| 构建与集成 | vendored，无外部 UI 获取步骤；项目编译 MSVC/Windows SDK；当前 UI 头文件广泛包含，编译并行时曾遇到 MSVC C1060，需要 `-j 1` | CMake + CMakePresets；可选单文件 SDK；主工程通过 FetchContent 引入 KerneTile-Core；多平台工具链与可选后端 | 新增核心依赖、工具链选项、shader/后端和 CI；需要确定锁定 commit、离线构建、Windows SDK/驱动兼容及依赖供应链策略 |
| 测试与工程工具 | ZufyUI 自测为独立 PowerShell/MSVC runner；EasyPad 核心测试 92 cases/6154 assertions；GUI 行为仍有人工窗口验证 | 仓库有 5 个测试源文件（widget unit、dirty/render、E2E、spring 等）；CI 工作流覆盖 Windows、Linux、macOS、Web、Android及 sanitizer；fork 自身目前无 Actions run | KerneTile 的测试分类更完整，但 EasyPad 的项目特有表格、Mermaid、会话恢复与 Scintilla 集成仍需新增应用级测试 |
| 社区与维护 | 当前 vendored 版本 2.0.1；README 指向 `zhc9968/ZufyUI`；项目在自身仓库运行过独立测试 | 指定仓库是 fork 且与上游同步；fork 自身无发行版和 CI 记录。上游 `Laster-dev/KerneTile` 有 133 stars、12 forks、10+ tags/releases，GitHub API 最近 100 个 commits 覆盖 2026-11-30 至 2026-12-19；上游公开 contributors API 返回 3 个账号 | 上游有较活跃维护信号，但贡献集中度较高、代码演进快；目标 fork 本身没有独立维护/发布证据。迁移时必须锁定上游/commit，不应依赖浮动 main |
| 许可证 | vendored ZufyUI LICENSE 为 MIT | 目标 fork LICENSE 为 MIT；KerneTile-Core 与可选 Extras 也需分别核对固定版本许可证 | 两边核心许可证均可商用使用，但迁移需随产品保留许可证/版权声明，并审查 Core、可选解码依赖和打包物的完整义务 |

### 性能判断方法

目前没有可比基准。目标 README 提到二进制体积、空闲 CPU、瓦片更新和 GPU/CPU 后端，这些属于项目自述；ZufyUI README 同样有体积与速度宣传。EasyPad 的实际瓶颈还受到 Scintilla、Markdown DWrite 排版、Mermaid/Math 渲染、图片和主题缓存影响。只有在相同 Windows 机器与构建配置下，对 397 行普通 Markdown、含表格/代码/图片/Mermaid 的长文档执行冷启动、慢滚、连续滚轮、主题切换及高 DPI 测试，并记录 p50/p95 帧时间、滚轮事件到屏幕延迟、CPU/GPU、峰值私有字节，才可判断替换是否带来净收益。

## EasyPad 对 ZufyUI 的依赖范围

### 量化清点

| 统计项 | 数量 / 证据 | 解释 |
|---|---:|---|
| 直接引用 ZufyUI API 或公共头文件的项目源文件 | 19 个 | `src/app` 与 `src/core` 扫描；覆盖主应用、对话框、主题、编辑器宿主、预览、打印、图表/流程图等 |
| 头文件入口 | 8 个 | `App.h`、`EditorHost.h`、`main.cpp`、`MathTypesetter.cpp`、`UiDialogs.h`、`UiTheme.h`、`ViewModeToggle.h` 等直接包含 UI 公共头 |
| 直接继承 ZufyUI 类型的项目自定义控件 | 至少 12 个 | 大纲按钮/侧栏/行、多个图标控件、分隔条、PreviewTextEdit、OutlineSidebar、TabStripRow、MarkdownObjectPreview、DiffWindowFrame 等 |
| 专用 UI 行为簇 | 至少 9 个 | 主窗口/标题栏/菜单/工具栏、标签与工作区、Markdown 预览、表格/嵌入块、主题与设置对话框、对比窗口、打印/图表面板、无障碍、拖放/焦点/快捷键 |
| 应用层 UI 源码规模 | 约 29,366 行（上述 19 个文件总行数） | 这是文件总规模，不是全部需重写行数；其中同时包含产品逻辑，不能按行数直接折算工期 |
| ZufyUI vendored C++ 文件 | 23 个 `.h/.cpp`，约 47,269 行 | 多数为第三方库，不应在迁移估算中全量重写；只需去掉引用并保留 LICENSE/其他依赖 |
| 其他必须保留/接入的原生系统 | Scintilla 5 + Lexilla 5，Win32 HWND/消息、DirectWrite/Direct2D 部分调用、WinHTTP、打印 API | 换 UI 库后这些系统的接口适配仍归 EasyPad 负责，工作不会随控件覆盖度消失 |

### 依赖深度

1. **薄层控件依赖**：普通按钮、标签、容器、菜单、滚动容器和卡片。目标框架有对应概念，主要成本是 DSL/事件/布局重接与主题映射。
2. **项目扩展依赖**：至少 12 个继承 ZufyUI 类型的控件直接使用基类生命周期、Measure/Arrange、绘制上下文、动画、命中测试和 repaint/layout 失效契约。它们必须重写或建立兼容层。
3. **高耦合富文本依赖**：`PreviewTextEdit` 依赖 `TextEdit` 的富文本 `TextRun`、行高、行范围、滚动偏移、可见行定位、结构化 `RichTableGrid`、嵌入块和渐显接口。KerneTile 的 TextArea 不是已证明等价的替代品。
4. **系统集成依赖**：编辑器/对比窗口通过 ZufyUI `HwndView` 托管 Scintilla HWND；主窗口还依赖自定义标题栏、Owned 模态窗口、窗口消息转发、拖放与 IME/焦点。目标库需要现场验证 native child HWND 能力。
5. **视觉与可访问性依赖**：EasyPad 的主题 JSON 转换到 `ThemeManager`，应用层有多套自绘图标/悬停动画和 UIA 名称；需要重新校准颜色、字体、焦点、读屏、DPI 和合成边界。

## 方案一：迁移现有 EasyPad 代码

此方案保留文档模型、Markdown 解析、代码语言服务、会话存储、Scintilla 和产品操作，逐块替换 UI 层。估算按 **1 名熟悉 C++20/Win32/自绘 UI 的高级工程师全职**，包含实现、代码联调和回归；不包含等待外部上游修复、完整跨平台发布或产品需求新增。

| 阶段 | 工作内容 | 估算（人日） | 验收点 |
|---|---|---:|---|
| 0. 可行性门槛 | 固定 KerneTile commit；构建最小 Win32 窗口；嵌 Scintilla HWND；验证键盘焦点、IME、裁剪、滚动、关闭；确认 UIA 和自绘扩展入口 | 5–8 | Scintilla 输入、中文组合输入、选区拖动、窗口 resize/关闭均正常；明确无 `HwndView` 时采用的受支持方案 |
| 1. 架构与依赖适配 | 接入 CMake/Core、锁版本、封装 window/application 启动、消息与 UI dispatcher、资源和离线构建 | 3–5 | clean configure/build 可复现；无依赖浮动 main；Release/Debug 基线建立 |
| 2. 主窗口与通用 UI | 菜单/标题栏/工具栏、标签、布局、视图模式、滚动条、文件对话框、通知、拖放、焦点与快捷键 | 7–10 | 新建/打开/保存、标签切换、分屏、窗口尺寸变化及常用菜单可用 |
| 3. Scintilla 与对比窗口 | 主编辑器及 DiffWindow 的原生 HWND 宿主、主题同步、滚动和尺寸通知 | 5–8 | 编辑/对比窗口的文本编辑、IME、选区、滚动同步、折叠和关闭路径回归通过 |
| 4. Markdown 预览与自绘内容 | 适配 TextEdit/富文本；重写表格网格、列宽、选择、代码块按钮、图片、Mermaid、数学、脚注、大纲与预览滚动锚点 | 10–15 | 现有 Markdown 功能对照测试通过；长文档滚动、主题变化和表格交互正确 |
| 5. 对话框、主题、无障碍和打印 | 主题中心/代码高亮/设置/插入对话框、对比与打印界面、UIA、字体/DPI、许可证与应用配色 | 5–8 | 主题全界面一致；UIA/键盘焦点/打印输出和高 DPI 冒烟通过 |
| 6. 回归、性能、打包与切换 | 跑核心测试和 GUI 矩阵，补回归用例，整理后端依赖、安装包和文档/构建流程 | 5–8 | 回归功能覆盖；同机性能比较；可安装包及版本回滚路径验证 |
| **合计** | 阶段并行度有限；阶段 0 的阻塞可能扩大其他阶段返工 | **40–62** | 约 8–13 周单人日历时间；建议规划区间取整为 **8–12 周**，前提是无重大框架缺陷 |

人日估算采用区间而非单点。较乐观的 35–40 人日要求 Scintilla HWND 和文本渲染都能复用新框架公开接口，且不增加上游修复等待；较可能的预算是 **40–62 人日**。若需要自建稳定 HWND/IME/剪贴板桥、补上游缺失控件或深改渲染内核，额外增加 **15–30 人日**，并重新评审整体路线。

### 主要风险

- **原生 HWND 嵌入是 P0 风险**：当前 EditorHost 使用 `HwndView`。目标公开头文件中未找到同等控件；若平台合成表面不能正确承载 Scintilla 子窗口，可能要做独立原生子窗口层或放弃保留原编辑器。前者会引入 Z 顺序、DPI、IME、焦点、裁剪与无障碍风险。
- **富文本功能不对等**：EasyPad 的结构化表格与 Markdown 对象交互不是普通 TextArea 能覆盖的行为。重写可能暂时丢失行内颜色、代码复制、表格增删/选区、图表/图片、打印布局或滚动恢复。
- **API 与对象模型变化**：ZufyUI 以 `shared_ptr` 控件树、同步信号槽和 Measure/Arrange 为主；KerneTile 使用 Widget/RenderNode、PAL、State 与声明式属性。若只做机械映射，会出现重复状态、生命周期悬挂或动画反馈不一致。
- **目标仓库治理边界**：用户指定 fork 当前与上游相同，但 fork 没有自身 release/CI；上游高频变更意味着需 pin commit 并自担升级合并成本。公开 API 变更、路线图完成标记与实际跨平台质量仍需项目内验证。
- **性能优势尚未证实**：切换后如果大文档文本栅格化、DWrite 兼容或窗口混合层成为瓶颈，渲染架构变化可能降低而非提升体验。
- **单人串行成本**：主要模块共享全局主题、窗口和预览状态，迁移不能完全并行；估算人日转为团队日历工期时需考虑代码审查与验证。

### 回滚预案

1. **先保留可重建基线**：在单独分支实施迁移；旧 ZufyUI 依赖、入口和可运行构建在功能阶段均保留。本文不执行 checkout/reset，也不覆盖当前工作区改动。
2. **按窗口/功能切换**：用构建期 CMake 开关或运行时实验开关控制旧/新 UI 宿主；先接入试验窗口，再迁主窗口。旧 UI 不可删除，直至所有验收与至少一个发布周期通过。
3. **定义回滚阈值**：阶段 0 无法托管 Scintilla/IME，关键 Markdown 交互缺口无法在 10 人日内补齐，或同机 p95 帧时间/输入延迟明显回退且无法定位时，停止扩展新框架，回到 ZufyUI 分支。
4. **保留数据格式不变**：主题 JSON、会话文件、文档模型和 Markdown/代码服务不随 UI 迁移改格式。发布回滚只替换应用程序，不要求用户数据迁移。
5. **先留构建产物**：为每个里程碑保存可启动旧版与新版安装包/hash、配置样本、测试结果；发布后发现问题时通过既有安装包/渠道回退，不用破坏性 Git 操作恢复工作树。

## 方案二：用 KerneTile 重新开发 UI

重写方案不尝试逐个映射现有控件。保留 EasyPad 的 Markdown/语言/会话核心服务和 Scintilla，先用 KerneTile 构建独立 UI shell，再逐步接入服务；在原生编辑器 HWND 路径未解决前，不移除旧界面。

| 阶段 | 工作内容 | 估算（人日） |
|---|---|---:|
| 1. 交互与状态模型 | 重新定义主窗口、标签/文档状态、Markdown/文本模式、主题与焦点状态 | 5–8 |
| 2. UI 基础与设计系统 | Fluent 风格布局、主题映射、图标、菜单/工具栏、窗口与无障碍 | 8–12 |
| 3. 编辑器与预览技术验证/重建 | Scintilla HWND bridge；Markdown TextArea/RenderNode；表格、自绘块、代码按钮与长文档滚动 | 12–20 |
| 4. 功能重建 | 文件/会话、搜索/替换、语言诊断、函数列表、大纲、设置/主题中心、插入对话框、对比/打印 | 18–28 |
| 5. 质量与多端整理 | UI 自动化、UIA/IME、DPI、多窗口、性能基准、CI/安装包、跨平台后端界定 | 12–22 |
| **合计** | 适用于允许功能分阶段交付的 UI 重写；包含核心功能回归但不代表所有平台同等完成 | **55–90 人日** |

单名高级工程师约 **11–18 周**；2 名熟练工程师在模块边界明确、阶段 0 通过且测试可并行时，约 **7–12 周日历时间**。该估算不包括完整 Linux/macOS/Android/Web 产品化；若要求这些平台达到 Windows 当前功能完整度，另估 **30–60+ 人日**，取决于 HWND 编辑器策略与平台原生输入能力。

### 重写方案优劣

| 方面 | 相对迁移方案的差异 |
|---|---|
| 优势 | 新 UI 按 KerneTile 的 State/RenderNode/StyleRegistry 建模，避免保留旧控件概念；可逐步验证 Linux/macOS/Web 的产品方向；UI 与核心服务边界有机会重新整理 |
| 劣势 | 需要重新实现更多现有功能；重写时间更长、功能冻结期更长；Scintilla 与结构化 Markdown 仍是核心工程难点；短期要同时维护两套 UI；跨平台能力需要真实平台验收，不会因编译通过自动兑现 |
| 适用条件 | 产品已确定未来跨平台；团队可承担一段时间双 UI；当前 UI 需要大幅重设计；愿意把 Markdown 预览、无障碍、打印和主题作为产品级新实现维护 |
| 不适用条件 | 目标只是降低内存/提升滚动；近期需持续发布 Windows 功能；没有原生编辑器宿主负责人；无法提供多平台 CI/设备与回归预算 |

## 决策建议与下一步门槛

对当前 EasyPad，**继续使用 ZufyUI 是更合适的近期决策**。理由不是 KerneTile 能力不足，而是当前 UI 价值集中在已经完成的产品定制：Scintilla 原生编辑器、Markdown 结构化预览/表格/嵌入内容、主题中心、会话恢复、对比和打印。换框架的主要成本都落在重建这些已有行为，无法直接转化为新用户可见收益。

KerneTile 更适合作为**有跨平台战略时的候选框架**。启动正式迁移前建议单独批准一个 2–3 周、约 8–12 人日的 spike，交付一个可丢弃的实验分支，范围固定为：

1. Windows Release/Debug clean build 和纯 CPU/GPU 两种配置的启动/关闭。
2. Scintilla HWND 嵌入；中文 IME、候选框、选区拖动、滚轮、裁剪、DPI 改变、窗口恢复与无障碍。
3. 复制 EasyPad 最小 Markdown 样本：长段落、行内样式、代码块、5 列换行表格、图片/图表占位，观察文字栅格化与滚动锚点。
4. 将 EasyPad 当前主题 Token 映射到目标 StyleRegistry，验证实时切换、深浅主题与自绘控件。
5. 与当前版本在同机同数据对比：启动耗时、静止 CPU、p50/p95 帧时间、输入/滚轮延迟、峰值私有字节、可执行文件体积。没有基线和重复测量时，不以单次截图或 README 数字判定胜负。

Spike 通过条件：原生编辑器不降级、中文输入与 UIA 可用；Markdown 核心行为无不可接受缺口；新框架构建可固定且可重复；至少一个目标指标相对当前构建有可复现改善，或管理层明确接受迁移成本以换取跨平台能力。否则保留 ZufyUI，并继续以小范围方式改进现有滚动/富文本/主题问题。

## 资料入口

- 指定 fork：<https://github.com/my18710728376-glitch/KerneTile>
- fork README：<https://raw.githubusercontent.com/my18710728376-glitch/KerneTile/main/README.md>
- fork 源码目录：<https://github.com/my18710728376-glitch/KerneTile/tree/main/KTUI/include/ktui>
- fork roadmap：<https://github.com/my18710728376-glitch/KerneTile/blob/main/docs/ROADMAP.md>
- fork CI：<https://github.com/my18710728376-glitch/KerneTile/blob/main/.github/workflows/ci-test.yml>
- 上游仓库：<https://github.com/Laster-dev/KerneTile>
- 上游 releases：<https://github.com/Laster-dev/KerneTile/releases>
- 当前 vendored ZufyUI 版本/说明：`thirdParty/ZufyUI/ZufyUI.h` 与 `thirdParty/ZufyUI/README.md`
- EasyPad 项目调用面：`src/app/App.h`、`src/app/App.cpp`、`src/app/EditorHost.cpp`、`src/app/DiffWindow.cpp`、`src/app/UiDialogs.cpp`、`src/app/UiTheme.cpp`、`src/app/ViewModeToggle.cpp`

