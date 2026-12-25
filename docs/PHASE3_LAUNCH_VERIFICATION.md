# 第三阶段上线验证记录

> 验证时间：2026-12-25  
> 对象：`build\msvc\src\app\EasyPad.exe`（Release，2026-12-25 22:55:49 构建）

## 1. 构建与单元测试

- 构建命令：`powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\build.ps1`
- 结果：构建成功；单元测试 `107 test cases / 6766 assertions` 全部通过。
- 编译变更文件：`App.cpp`、`App.h`、`EditorHost.cpp`、`EditorHost.h`、`MarkdownInsertService.cpp/.h`、`tests/test_core.cpp`。

## 2. 启动冒烟

- 独立探针脚本启动 Release 版应用打开夹具，应用正常显示编辑区与工具栏/菜单，无启动崩溃；退出后会话恢复、无残留进程。
- 新增菜单项在“格式 → Markdown 表格”“格式 → 插入片段模板”“编辑 → 行操作”中注册成功（代码路径与启动冒烟确认）。

## 3. 兼容性与风险

- 新增 `Ctrl+D`、`Alt+C`、`Alt+↑/↓` 快捷键已避开原快捷键表；Scintilla 原生行命令与现有撤销/重做栈兼容。
- `Alt+C` 在 Windows 简体中文输入法下为普通按键组合，不涉及字符输入；若用户自定义输入法占用，可通过编辑菜单点击操作。
- 行注释前缀表覆盖 39 种语言中的主流语言，其他语言（纯文本/Markdown/HTML/XML/JSON）保持无操作，不产生误改。
- 回滚：功能彼此独立；表格转换位于 `MarkdownInsertService`，行操作位于 `EditorHost`，菜单接入位于 `App.cpp`，可按文件安全回退。

## 4. 上线结论

本轮交付范围（CSV/TSV 表格互通、行级编辑、片段模板）**可上线**；建议在正式发布前补做一次菜单点击级手工回归（见测试报告第 3 节）。
