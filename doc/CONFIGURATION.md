# 配置说明

> 返回 [README](../README.md)。

## 运行时配置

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

## 固定参数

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
| 正文行距倍率 | 预览 1.35 倍（标题、列表、表格等样式按同一倍率放大）；分屏编辑区源码行高 28 DIP | `App::BuildWorkspace` / `PreviewTextEdit::SetLineSpacingScale` |
| 代码块默认折叠 | 前 3 行；≤3 行不折叠，折叠提示行最小高度 36 DIP | `App::BuildPreview` / `PreviewTextEdit` |
| 预览分割线 | 1 DIP 主题边框色细线 + 4 DIP 半径主题强调色菱形，行盒留白 56 DIP | `PreviewTextEdit::DrawHorizontalRules` |
| 编辑器 / 预览滚动条 | 宽 10 DIP、最小滑块 26 DIP、常显不收缩 | `EditorScrollBar` / `PreviewTextEdit` |
| 代码块 / 表格渐显时长 | 0.16s（系统关闭动画效果时不播放） | `PreviewTextEdit::kRevealDuration` |
| JSON / YAML 自动校验延迟 | 约 340ms（90ms + 250ms） | `App::OnTextModified` / `App::OnContentTimer` |
| 新建文件编码 | UTF-8 | `App::NewDocument` |
| 新建文件换行 | CRLF | `App::NewDocument` |
| 默认主题 | Forest | `easypad::kDefaultThemeId`（`src/app/BuiltinThemes.h`） |
| 默认空白字符显示 | 关闭 | `App::showWhitespace_` |
| 空格显示宽度 | 默认宽度的 1.5 倍 | `thirdParty/Scintilla/src/EditView.cxx`（`spaceWidthMultiplier`） |
| 按钮悬停延迟 / 过渡 | 35ms / 120ms | `App::ApplyHoverTiming` |

## 构建配置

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

## 配置文件说明

运行时数据保存在 `%APPDATA%\EasyPad\` 下：

| 文件 | 内容 | 写入时机 |
|---|---|---|
| `settings.json` | 主题 ID、是否跟随系统明暗、自定义强调色、柔色强调色开关与自定义填充色、自动换行、代码高亮自定义词表 / 语法配色 / 代码字体与字号 | 主题预览中心或代码高亮设置点击「确定」、切换主题或自动换行时 |
| `session.json` | 打开的标签、标签颜色、未保存文本、光标位置、活动标签与最近文件路径列表（`recentFiles`，上限 30 条） | 状态变化时提交给后台写入器、打开 / 保存文件与退出应用前落盘；启动时自动恢复 |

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
