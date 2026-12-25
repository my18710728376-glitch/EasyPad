# 第三阶段：效率与体验模块功能文档

> 版本：2.5.1+ 工作区增量  
> 范围：Markdown 表格 CSV/TSV 互通（FEA-06）、行级编辑效率（FEA-11）、Markdown 片段模板（FEA-10 基础版）  
> 状态：本轮交付范围已实现并通过验证；完整候选清单中 FEA-09 命令面板 UI、FEA-13 大纲/函数列表增强、FEA-14 国际化与无障碍未在本轮交付。

## 1. Markdown 表格 CSV / TSV 互通（FEA-06）

### 1.1 核心能力（`src/core/MarkdownInsertService.*`）

新增接口：

```cpp
std::string parseDelimitedToMarkdownTable(const std::string& text,
    const std::string& eol = "\n");
std::string formatTableAsDelimited(const std::vector<std::vector<std::string>>& rows,
    char delimiter = ',', const std::string& eol = "\r\n");
```

- 自动识别 TSV（含制表符）或 CSV（逗号分隔）。
- CSV 解析支持双引号包裹字段、`""` 转义引号、字段内换行、字段内分隔符；忽略空行；列数不一致自动补空单元格。
- 转换为 Markdown 表格时：
  - 自动转义单元格内的 `|` 为 `\|`；
  - 剥离内部合并标记（U+2063/U+2062）；
  - 多行单元格内容折叠为空格；
  - 使用 `formatMarkdownTable` 生成带表头/分隔行且列宽对齐的规范表格。
- 导出 CSV/TSV 时：
  - 剥离合并标记、折叠换行；
  - 字段包含分隔符或双引号时自动包裹并转义 `"`；
  - 默认 CRLF 行结束（兼容 Excel）。

### 1.2 应用入口（`src/app/App.cpp` / `App.h`）

新增“格式 → Markdown 表格”菜单项：

- **从剪贴板粘贴为表格 (CSV/TSV)**：读取系统剪贴板 Unicode 文本 → 转换为 Markdown 表格 → 在当前选区位置插入（自动补齐前后换行），并聚焦编辑器。仅 Markdown/纯文本文档可用，否则提示拒绝。
- **复制当前表格为 CSV**：解析光标所在 Markdown 表格 → 导出 CSV（CRLF）写入剪贴板，并弹出统计提示（行×列）；光标不在表格内时给出提示。

### 1.3 边界与限制

- 仅识别制表符/逗号，不支持自定义分隔符（如分号）或 Excel `.xlsx` 二进制格式。
- 不支持把合并单元格还原为跨行/跨列导出（导出时按普通单元格扁平化）。

## 2. 行级编辑效率增强（FEA-11 基础版）

### 2.1 新增编辑命令（`src/app/EditorHost.*`）

| 命令 | 行为 | 菜单入口 | 快捷键 |
|---|---|---|---|
| 复制当前行 `DuplicateLine` | 调用 Scintilla `SCI_LINEDUPLICATE`，当前行/选中多行整体复制，单步撤销 | 编辑 → 复制当前行 | `Ctrl+D` |
| 删除当前行 `DeleteLine` | 调用 `SCI_LINEDELETE`，删除当前行/选中行，单步撤销 | 编辑 → 删除当前行 | — |
| 上移/下移当前行 `MoveLine` | 调用 `SCI_MOVESELECTEDLINESUP/DOWN`，移动当前行或选中多行 | 编辑 → 上移/下移当前行 | `Alt+↑` / `Alt+↓` |
| 切换行注释 `ToggleLineComment` | 按语言识别注释前缀：`//`（C/C++/Java/JS/TS/C#/Go/Rust/Swift/Kotlin/Objective-C/PHP/D/JSON5/CSS/SCSS）、`#`（Python/Ruby/Perl/Shell/PowerShell/YAML/INI/Properties/Makefile/CMake/AutoIt/NSIS）、`--`（SQL/MSSQL）、`'`（Pascal/VB/VBScript/ASP） | 编辑 → 切换行注释 | `Alt+C` |

实现细节：

- `ToggleLineComment` 支持跨多行选区：跳过纯空白行；若所有非空行均已带前缀则统一去注释，否则统一加注释 `前缀 + 空格`；保留行首缩进；整次操作包裹在 `SCI_BEGINUNDOACTION/SCIU_ENDUNDOACTION` 中为单个撤销步骤，并保持选区相对位置。
- 不支持行注释的文档（纯文本、Markdown、HTML/XML、JSON 等）安全无操作。

### 2.2 交互与冲突处理

- 避开已有快捷键：`Ctrl+Shift+D` 保留给文档对比，`Alt+C` 避开现有查找/格式化快捷键；Markdown 专用快捷键（Ctrl+B/I/K 等）仍只在 Markdown/纯文本生效。
- 新增快捷键不依赖文档类型，代码/配置/文本均可使用。

## 3. Markdown 片段模板（FEA-10 基础版）

在“格式 → 插入片段模板”子菜单提供 6 个高频模板，一键插入并自动适配当前文档换行符与行首位置：

1. 行内分式公式：`$\frac{a}{b}$`
2. 块级积分公式：`$$\n\int_{a}^{b} f(x) \, dx = F(b) - F(a)\n$$`
3. 三阶矩阵（bmatrix）
4. Mermaid 流程图（含 subgraph 示例）
5. Mermaid 时序图
6. 任务清单模板（`- [ ]` / `- [x]`）

仅 Markdown/纯文本文档可用，其他类型弹出提示；插入后光标定位到片段末尾并聚焦编辑器。

## 4. 本轮未交付项（转入后续迭代）

- FEA-09 命令面板 UI（第四阶段已提供 `ExtensionRegistry` 命令描述基础，UI 待接入）
- FEA-13 函数列表/大纲增强（现有大纲/函数列表保持不变）
- FEA-14 界面中英双语与无障碍强化
- FEA-11 多光标/矩形编辑（本轮仅交付行级操作）
- FEA-10 完整公式符号面板与可编辑片段库（本轮仅内置模板）
