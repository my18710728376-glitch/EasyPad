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

## **2.8.0** 更新亮点

- **在预览里连续写作**。点击高亮或链接，只展开当前片段的源码。列表中按 `Enter` 自动续写并保留缩进，在空列表项上再按一次即可退出。
- **用方向键穿过代码块和流程图**。按 `↓` 进入代码块或 Mermaid 流程图时显示源码，再按 `↓` 跳到块后的正文。向上移动同样适用。点击源码即可逐行编辑。
- **复制预览内容**。拖选正文或表格中的多个单元格，按 `Ctrl+C` 复制。粘贴到电子表格时，数据按原来的行列排列。

主分支的功能可能先于发布版更新。查看[完整更新记录](CHANGELOG.md#280---2026-12-30)，或按[构建指南](doc/BUILDING.md)从源码构建。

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
