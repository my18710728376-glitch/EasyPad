# 后续增量交付：数据安全修复 + 正则查找 + HTML 导出 + 命令面板

> 交付时间：2026-12-25  
> 构建产物：`build\msvc\src\app\EasyPad.exe`（2026-12-25 23:21:10）  
> 全量单元测试：`All tests passed (6887 assertions in 110 test cases)`

## 1. F-01：UTF-16 保存保持 CRLF（已修复）

- 修改 `src/core/DocumentIO.cpp`：UTF-16 LE/BE 分支直接对已转换换行的 `eolText` 转码，移除多余 `normalizeToLf`，不再把 CRLF 静默写成 LF。
- 新增单元测试 `文档 I/O：UTF-8/UTF-16 编码与 LF/CRLF 保存往返及原子替换清理`，覆盖：
  - UTF-8 LF、UTF-8 CRLF、UTF-8 BOM CRLF；
  - UTF-16 LE LF、UTF-16 LE CRLF、UTF-16 BE CRLF；
  - 写已有文件覆盖两次（验证临时文件替换路径）与 `.easypad.tmp` 清理；
  - 校验 UTF-16 输出原始字节中 CRLF 单元数量（CRLF 场景 3 个 CRLF、0 个裸 LF）。
- 结果：6 组编码/换行组合全部通过；F-01 已闭环。

## 2. F-02：文档保存原子化（已修复）

- 修改 `src/core/DocumentIO.cpp`：`saveTextFile` 改为同目录写 `*.easypad.tmp` 临时文件 → `flush()` → `MoveFileExW(temp, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`；写入失败、共享冲突或替换失败时清理临时文件并保留原文件，返回明确错误。
- 单元测试验证原子替换路径及临时文件无残留。
- 说明：与原非原子版本不同，保存期间不再出现目标文件长度被截断为 0 的窗口；若目标被其他程序占用导致 `MoveFileExW` 失败，将安全返回错误并保留原文件。

## 3. FEA-04：正则查找 / 替换（已实现）

### 3.1 核心与编辑层

- `src/core/TextUtils.*`：
  - 新增 `isValidRegex(pattern, error)` 校验 ECMAScript 正则合法性；
  - `findAllMatches` / `replaceAllMatches` 新增 `useRegex` 参数（默认 `false` 保持兼容）；正则模式支持 `matchCase`（icase）、`wholeWord` 边界二次校验、跳过零宽匹配防止死循环；
  - 正则替换支持 `$1..$9`、`$&`、`$$` 等分组展开（`std::regex_replace`）。
- `src/app/EditorHost.*`：`TextSearchOptions` 新增 `useRegex`；`HighlightMatches`、`FindNext`、`ReplaceCurrent`、`ReplaceAll` 全部支持正则路径，并保持单步撤销（正则全部替换为单次撤销操作）。
- `src/app/App.cpp`：全局查找/替换（跨全部已打开文件）、结果计数、结果面板分组均传递 `options.useRegex`，非活动文档同样支持正则替换与分组替换。

### 3.2 界面

- `src/app/UiDialogs.*`：查找与替换面板新增「正则表达式」复选框；输入非法正则时状态栏实时提示“正则表达式无效：…”且不执行查找；`lastSearchOptions_` 持久化该选项。
- 实机截图 `%TEMP%\ui_regex_find.png` 确认查找面板显示「正则表达式」复选框。

### 3.3 测试

- 新增单元测试 `正则查找：合法性校验、匹配选项与分组替换`：覆盖合法性、大小写敏感/不敏感、`\d+`、全字边界、`(foo)(\d+)` → `$2-$1`、零宽匹配跳过、`(\d)` → `[$1]`、非法正则 `(` 报错。
- 结果：全部通过。

## 4. FEA-07：单文件 HTML 导出（已实现基础版）

- 新增 `src/core/HtmlExport.h/.cpp`：`exportMarkdownToHtml(markdown, options)` 复用 `buildMarkdownPreview` 解析模型，导出独立单文件 HTML：
  - 内嵌 `<meta charset="utf-8">` 与响应式 CSS（支持浅色/深色配色、表格、引用、代码块、图片、脚注、页脚）；
  - 标题 h1–h6、段落合并、粗体/斜体/删除线/行内代码/高亮/自定义颜色/链接/脚注引用；
  - 列表项、引用（自动去除前导缩进）、代码块（合并同一 `blockId` 行）、表格（`thead/tbody`、`colspan/rowspan`、列对齐样式）、分割线、图片 `figure/img/figcaption`；
  - 所有文本做 HTML 转义；过滤 `javascript:` 等危险链接仅保留文本；不引入外部脚本/网络资源；
  - 公式块输出 LaTeX 源码块（`math-block`），Mermaid 输出源码代码块（`mermaid-source`），作为可读源码占位。
- `App.cpp`：文件菜单新增「导出为 HTML…」，弹出保存对话框，默认扩展名 `.html`，使用原子 `saveTextFile` 写 UTF-8 LF。
- 测试：新增 `HTML 导出：语义结构、表格、图片与文本转义`，验证标题/内联样式/链接安全/转义/列表/引用/代码/表格对齐/分割线/图片/公式/Mermaid/页脚/深色主题与选项。全部通过。
- 限制：公式与 Mermaid 当前以源码块导出（未在 HTML 内嵌第三方渲染库）；本地图片引用保持原路径，未自动内嵌为 base64。

## 5. 命令面板 UI（已实现）

- `src/app/UiDialogs.*`：新增 `ShowCommandPaletteDialog`（模态 580×470，搜索框 + 滚动命令列表 + 提示），支持按标题/分类/命令 id 过滤（大小写不敏感）、点击或 Enter 执行首项、Esc/关闭取消；无匹配显示“没有匹配的命令”。
- `src/app/App.cpp`：
  - 新增 `App::ShowCommandPalette()`：从 `ExtensionRegistry::Commands()` 读取命令并映射到现有动作（保存/另存为/查找/替换/复制行/删除行/上移下移/切换注释/格式化/校验/表格粘贴/复制 CSV/导出文档包/导出 HTML/切换预览/命令面板）；
  - 执行时调用 `ObservationMetrics::RecordCommand(id)` 记录命令使用；
  - 注册内置命令扩充至 17 条（新增删除行、上下移行、校验、复制表格 CSV、导出 HTML、命令面板）；
  - 新增全局与编辑器快捷键 `Ctrl+Shift+P`，并在「视图」菜单新增「命令面板… Ctrl+Shift+P」入口。
- 实机截图 `%TEMP%\ui_palette2_palette.png` 确认弹窗正常显示命令列表（删除当前行、复制当前行、查找、下移当前行、上移当前行、替换、切换行注释、导出文档包等）与搜索框。

## 6. 回归与上线验证

| 项目 | 结果 |
|---|---|
| 构建 | `tools/build.ps1` 成功；`EasyPad.exe` 2026-12-25 23:21:10 |
| 单元测试 | 110 用例 / 6887 断言全部通过（新增 DocumentIO 往返、正则、HTML 导出 3 组用例，共 121 断言） |
| UI 冒烟 | 查找面板显示「正则表达式」复选框；命令面板快捷键/弹窗/过滤列表正常 |
| 会话与进程 | 每次 GUI 验证后会话恢复 `session=True, bak=False`；无残留 EasyPad 进程（0） |
| 已知限制/待办 | 文本型 PDF 导出、F-08 远程图片异步导出、JSON/YAML 结构化导航与 Schema（FEA-05）、命令面板的快捷键自定义 UI、FEA-12 文件夹工作区、FEA-13/14 等仍保留在观察阶段待办 |
