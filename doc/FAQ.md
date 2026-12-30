# 常见问题

> 返回 [README](../README.md)。

## Q1：构建时提示找不到 CMake 或 Ninja？

请安装 CMake 3.20+ 与 Ninja，并确保它们位于 `PATH` 中。构建脚本还会尝试默认安装路径 `C:\Program Files\CMake\bin`。

## Q2：提示 `MSVC was not found`？

请在 **Visual Studio Developer PowerShell** 中运行构建脚本，或安装带有「使用 C++ 的桌面开发」工作负载的 VS 2022 Build Tools，并设置 `EASYPAD_MSVC_ROOT` 等环境变量。

## Q3：链接时报 `LNK1104: cannot open file ...EasyPad.exe`？

请先保存正在编辑的文件，退出占用该路径的 EasyPad 实例，再重新构建。若仍无法链接，请检查输出目录的写入权限。

## Q4：为什么重启后空白字符显示设置恢复默认？

主题选择与自动换行偏好会持久化到 `%APPDATA%\EasyPad\settings.json`，重启后保留；空白字符显示等选项仅保存在内存中，重启后恢复默认。参见 [配置文件说明](CONFIGURATION.md#配置文件说明)。

## Q5：打开文件提示「文件包含二进制内容」？

EasyPad 会先识别 UTF-8 和 UTF-16 的 BOM。对没有 BOM 的文件，若前 4 KiB 含 NUL 字节，程序会拒绝按文本打开。若文件实际是无 BOM 的 UTF-16 文本，可先用其他工具转换为 UTF-8。

## Q6：JSON 格式化后键顺序会变化吗？

JSON 格式化使用 `nlohmann::ordered_json`，保留对象中各键的原始顺序。

## Q7：YAML 格式化会丢失注释或块标量吗？

不会。格式化器保留注释与 `|` / `>` 块标量，并把缩进规范为 2 空格。若格式化结果无法再次通过解析校验，会回退为原文并提示错误。

## Q8：Markdown 预览为什么不显示 HTML？

预览不会直接执行或渲染任意 HTML。EasyPad 会单独解析部分标记，例如 `<details>` 和 `<summary>` 折叠区，以及 `<span style="color:…">` 文字颜色。

## Q9：快捷键没有反应？

快捷键分为全局与编辑器内两类：`Ctrl+S`、`Ctrl+Shift+S`、`Ctrl+Z` / `Ctrl+Y`、`Ctrl+A`、`Ctrl+F` / `Ctrl+H`、`Ctrl+Shift+F`、`Ctrl+Shift+B` 等在任意面板焦点下可用；新建 / 打开、标签切换、Markdown 格式与缩进等编辑操作需先点击编辑区使其获得焦点。完整列表与生效范围见 [快捷键](USAGE.md#快捷键)。

## Q10：大文件 Markdown 预览卡顿？

较大的 Markdown 文档会分块加载预览。编辑包含大量图片或图表的文档时，可先切换到「编辑」视图，需要查看排版时再切回「分屏」或「预览」。

## Q11：Windows 10 上窗口背景不是云母效果？

云母（Mica）依赖 Windows 11 的合成能力。Windows 10 或系统关闭透明效果时，程序会自动回退为纯色背景，这是预期行为。

## Q12：任务栏图标没有立即变化？

图标已嵌入可执行文件并通过 `WM_SETICON` 应用。若任务栏仍显示旧图标，通常是 Explorer 图标缓存导致，重启 Explorer 或重新登录后刷新。
