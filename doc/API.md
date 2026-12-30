# 核心 API

> 返回 [README](../README.md)。`easypad_core` 静态库的接口说明。

核心库目标为 `easypad_core`，头文件位于 `src/core`。以下为调用片段，输入文本、选区和光标位置由宿主提供。

在自己的 CMake 工程中复用时，可先 `add_subdirectory(EasyPad)`，然后：

```cmake
target_link_libraries(your_target PRIVATE easypad_core)
```

## 文档读取与保存

```cpp
#include "core/DocumentIO.h"

#include <filesystem>
#include <string>

easypad::DecodedText decoded;
std::string error;

if (!easypad::loadTextFile(std::filesystem::path("config.json"), decoded, error))
{
    return;  // 读取失败时停止，避免覆盖原文件
}
// decoded.text 为 UTF-8 + LF；decoded.encoding / decoded.eol 记录原始格式

if (!easypad::saveTextFile(std::filesystem::path("config.json"), decoded.text,
        decoded.encoding, decoded.eol, error))
{
    // 写入失败
}
```

`loadTextFile` 会自动识别 UTF-8、UTF-8 BOM、UTF-16 LE / BE（带 BOM），并统一转换为 UTF-8 + LF；`saveTextFile` 按指定编码与换行风格写回。

## JSON 校验与格式化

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

## YAML 校验与格式化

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

## Markdown 预览解析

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
    // preview.mermaid[i].sourceStart / sourceEnd / contentStart / contentEnd：图表围栏范围
}
```

预览模型只包含结构化文本与样式，不包含原始 HTML，宿主可自行决定如何渲染。`core/MarkdownObjectRanges.h` 提供 `scanMathRanges` / `scanMermaidBlocks` 与包含关系查询；`core/MathFormula.h`、`core/MermaidValidation.h` 分别提供 `validateLatexMath` 与 `validateMermaidSource` 语法校验，供编辑器在原位更新公式与图表源码。

## Markdown 列表编辑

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
    easypad::continueListOnEnter(text, caretByteOffset);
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

## 文本工具

```cpp
#include "core/TextUtils.h"

const easypad::TextPosition pos = easypad::text::positionAt(text, byteOffset);
const std::size_t offset = easypad::text::offsetAt(text, pos);
const easypad::TextLanguage language =
    easypad::text::detectLanguageFromName("README.md");
const std::size_t words = easypad::text::countWords(text);
```

## 应用层扩展点

- `easypad::EditorHost`（`src/app/EditorHost.h`）：封装 Scintilla 的创建、宿主窗口、通知、主题、空白字符与编辑命令。属于应用层，不承诺与核心库相同的稳定性。
- `easypad::GetEditorPalette` / `easypad::GetEditorThemeName`（`src/app/EditorThemes.h`）：查询七套内置主题的语法配色与名称。
- `easypad::App`（`src/app/App.h`）：主窗口与文档管理，可参考其主题应用、菜单构建与快捷键分发方式。
