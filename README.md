<div align="center">

# EasyPad

**原生、轻量的 Windows 编辑器，为 Markdown 写作和 JSON / YAML 配置编辑而优化。**

[![Release](https://img.shields.io/github/v/release/my18710728376-glitch/EasyPad)](https://github.com/my18710728376-glitch/EasyPad/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20x64-lightgrey.svg)](doc/BUILDING.md#环境要求)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C.svg)](doc/BUILDING.md#技术栈)

[**下载最新版**](https://github.com/my18710728376-glitch/EasyPad/releases/latest) · [快速开始](#快速开始) · [功能特性](doc/FEATURES.md) · [快捷键](doc/USAGE.md#快捷键) · [常见问题](doc/FAQ.md)

<img src="doc/assets/screenshot-main.png" alt="EasyPad 的 Markdown 预览视图，展示标题、快捷键和多级列表" width="880">

</div>

## 为什么用 EasyPad

| ✍️ 写 Markdown | ⚙️ 编辑 JSON / YAML | 📄 阅读文本与代码 |
| --- | --- | --- |
| 在编辑、分屏和预览之间切换，点击预览中的文字即可修改 | 自动校验语法，点击问题面板中的错误跳到对应行列 | 按文件名识别语言，支持语法高亮、括号匹配和代码折叠 |
| 在行首输入 `/` 插入表格、代码块或 Mermaid 流程图 | JSON 格式化保留键顺序，YAML 格式化保留注释与块标量 | 跨标签查找替换，并排对比两个文件的差异 |
| 按标题浏览大纲，直接勾选任务、编辑表格和公式 | 格式化失败时保留原文，方便修正后重试 | 识别文件编码和换行风格，保存时沿用原格式 |

EasyPad 使用 C++20 和 ZufyUI 构建，界面由 Direct2D / DirectComposition 绘制，文本编辑与语法高亮由 Scintilla 和 Lexilla 提供。内置七套主题，支持跟随系统明暗、自动换行和会话恢复。

## 快速开始

1. 从 [GitHub Releases](https://github.com/my18710728376-glitch/EasyPad/releases) 下载适用于 Windows 10 / 11 x64 的 EasyPad 发布压缩包。
2. 解压后运行 `EasyPad.exe`，无需安装。将已有文件拖入窗口，或点击工具栏的「新建 Markdown 文档」。
3. 切换到「预览」，点击空行并输入 `/`。用 ↑ / ↓ 选择模板，按 Enter 插入，按 Esc 关闭菜单。如果预览处于只读模式，按 `Ctrl+Shift+W` 开启所见即所得编辑。

## **2.9.0** 更新亮点

- **图表模板与多类型支持**。「格式 → 插入片段模板 → 图表」将原有流程图、时序图与新增的甘特图、类图、状态图、饼图、思维导图、实体关系图统一归入一个「图表」插入项；鼠标悬停或移至该项即可展开选择，插入的 Mermaid 图表可在预览、编辑器和打印 / PDF 中查看。
- **Mermaid 图表更可靠**。修复子图、重试回边与长连线场景下的连线错位、穿过节点和分组框串框问题；多个连续插入的图表均可正确点击打开对应源码编辑，在文档任意光标位置插入图表都会精确落在当前位置，不再覆盖已有图表。
- **图片与表格细节**。预览中可单击选中图片并按 `Delete` / `Backspace` 删除对应源码标记；表格合并单元格内部不再残留分隔线，预览与打印边框保持一致。
- **左右侧边栏切换更稳定**。左侧最近文件栏反复弹出与隐藏后，右侧大纲栏的收起 / 展开按钮仍可正常响应，大纲折叠状态与两侧栏状态互不干扰；查找窗口可拖出主窗口并覆盖整个显示器工作区。
- **打印与导出更清晰**。打印和导出 PDF 统一为蓝灰配色与 11 pt 正文，版式与预览对齐；内置 PDF 回退提升至 300 DPI 无损编码，中文不再被等宽字体回退成宋体。
- **菜单栏悬停展开**。鼠标移到菜单项即可展开子菜单，在相邻菜单间移动自动切换，点击仍可手动展开或收起。
- **应用图标更新**。换用新版 EasyPad 图标，同时提供 SVG 源文件。
- **阅读与复制**。在「视图 → 阅读设置」中调整行距和正文宽度，重试加载失败的图片，或一键回到顶部。按 `Ctrl+0` 恢复预览缩放。复制时可以选择预览全文（纯文本）或 Markdown 源码，长文档无需先滚动到底。
- **标签与标题导航**。点击标签栏右侧的「全部」按文件名或路径搜索，按 `Ctrl+Shift+T` 恢复最近关闭的标签。大纲支持按标题浏览与一键折叠 / 展开全部。
- **工作区布局**。在「视图 → 工具栏」中选择标准、精简或隐藏。双击分屏分隔条恢复等宽，拖动底部面板上沿调整高度。编辑 JSON / YAML 时，点击状态栏错误数即可查看问题。
- **保存与会话备份**。状态栏显示「未保存 · 已备份」时，草稿已写入会话，原文件仍保留上次保存的内容。按 `Ctrl+S` 可将修改写入文件。
- **滚动与定位**。预览和分屏滚动遵循 Windows 设置的滚轮行数。开启自动换行后，点击大纲标题仍能跳到对应的源码行。
- **大文档与跨标签搜索**。后台预解析下一段 Markdown，优先加载阅读位置附近的远程图片。全局搜索在后台扫描已打开的文档，折叠或展开结果分组时复用已有结果。

主分支的功能可能先于发布版更新。查看[完整更新记录](CHANGELOG.md#290---2026-12-31)，或按[构建指南](doc/BUILDING.md)从源码构建。

## 文档

| 文档 | 内容 |
| --- | --- |
| [功能特性](doc/FEATURES.md) | 文档管理、Markdown 预览、语法高亮和配置文件校验 |
| [使用指南](doc/USAGE.md) | 常用操作、快捷键和典型场景 |
| [配置说明](doc/CONFIGURATION.md) | 主题、编辑偏好、配置文件和会话数据 |
| [常见问题](doc/FAQ.md) | 构建、编码、快捷键和预览问题 |
| [构建与运行](doc/BUILDING.md) | 开发环境、构建命令、技术栈和项目结构 |
| [核心 API](doc/API.md) | 在其他 C++ 项目中使用 `easypad_core` |
| [界面设计规范](doc/UI_DESIGN.md) | 色彩、控件、图标和布局 |
| [贡献指南](CONTRIBUTING.md) | 开发流程、代码规范和提交要求 |

## 许可证

EasyPad 采用 [MIT 许可证](LICENSE)。第三方组件遵循各自的许可证。
