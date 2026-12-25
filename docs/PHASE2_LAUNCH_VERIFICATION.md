# 第二阶段上线验证记录

> 验证时间：2026-12-25  
> 对象：`build\msvc\src\app\EasyPad.exe`（Release，2026-12-25 22:55:49 构建）

## 1. 构建与测试

- 构建命令：`powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\build.ps1`
- 结果：构建成功，无新增编译错误，新增源码仅 `MathTypesetter.cpp` 存在一次未使用变量告警并已清除。
- 单元测试：`All tests passed (6766 assertions in 107 test cases)`。

## 2. 启动与渲染冒烟

- 通过独立探针脚本备份并恢复 `%APPDATA%\EasyPad\session.json`，以临时 Markdown 文档启动应用并进入 Markdown 预览。
- 验证项：
  1. 启动正常、无崩溃，标签页/预览卡片渲染正常；
  2. 数学公式页面：多行 aligned、bmatrix/pmatrix/vmatrix、普通公式全部正确显示（截图 `%TEMP%\markdown_test_page1.png`）；
  3. Mermaid 子图页面：分组框/标题/节点/连线正确显示（同截图覆盖后续验证）；
  4. 退出后 `session.json` 恢复，`bak=False`，无残留 EasyPad 进程。
- 结论：**冒烟通过**。

## 3. 上线风险与回滚

- 风险：数学环境排版新增了 `ascent/descent` 计算，极端复杂嵌套矩阵可能使单行公式过高；已保留未知环境回退与普通公式路径。
- 回滚方案：数学/Mermaid 渲染改动集中在 `MathTypesetter.cpp`、`MermaidFlowchart.*`、`MermaidValidation.cpp`、`MermaidDiagramRenderer.cpp`，可按文件回退且不影响既有 JSON/YAML/编辑能力。
- 上线结论：**本轮范围内可上线**；完整第二阶段剩余候选功能需后续版本继续交付。
