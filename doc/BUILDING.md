# 构建与运行

> 返回 [README](../README.md)。本文包含环境要求、构建脚本、手动构建与运行的完整说明。

## 环境要求

| 项目 | 要求 |
|---|---|
| 操作系统 | Windows 10 / Windows 11，x64 |
| 编译器 | Visual Studio 2022 Build Tools 或完整版，安装「使用 C++ 的桌面开发」工作负载 |
| Windows SDK | Windows 10 / 11 SDK |
| CMake | 3.20 或更高 |
| Ninja | 任意近期版本，需在 `PATH` 中 |
| PowerShell | Windows PowerShell 5.1 或 PowerShell 7 |
| Git | 可选，用于获取源码 |

> 界面使用 Direct2D / DirectComposition。Windows 11 支持云母（Mica）背景；Windows 10 或系统关闭透明效果时会自动回退为纯色背景，属于预期行为。

## 获取源码

```powershell
git clone https://github.com/my18710728376-glitch/EasyPad.git EasyPad
cd EasyPad
```

项目已内置所有第三方依赖，无需额外执行包管理器安装。

## 构建

推荐在 **Visual Studio Developer PowerShell** 中执行：

```powershell
# 默认 Release，构建应用并运行单元测试
.\tools\build.ps1

# 清理后重新构建
.\tools\build.ps1 -Clean

# 仅构建应用，跳过测试
.\tools\build.ps1 -SkipTests

# 构建 Debug 版本
.\tools\build.ps1 -Configuration Debug

# 构建并打包 Release 到 build\release（exe + README + LICENSE + EasyPad-版本号.zip）
.\tools\build.ps1 -Release
```

构建脚本会自动完成 CMake 配置、Ninja 构建与 CTest 测试。输出路径：

```text
build/msvc/src/app/EasyPad.exe
build/release/                 # 仅传入 -Release 时生成，包含 EasyPad.exe、README.md、LICENSE、EasyPad-<版本号>.zip
```

项目不提供安装程序，构建产物即为可直接运行的绿色版可执行文件；使用静态 CRT，无需额外安装 VC++ 运行库。

手动构建方式：

```powershell
cmake -S . -B build/msvc -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=cl.exe `
  -DCMAKE_CXX_COMPILER=cl.exe `
  -DEASYPAD_BUILD_APP=ON `
  -DEASYPAD_BUILD_TESTS=ON

cmake --build build/msvc --target EasyPad easypad_tests -j 8
ctest --test-dir build/msvc --output-on-failure
```

> 手动构建同样需要资源编译器 `rc.exe` 与清单工具 `mt.exe`。在 Developer PowerShell 中通常已就绪；否则请使用 `build.ps1`，或显式传入 `-DCMAKE_RC_COMPILER` 与 `-DCMAKE_MT`。

若当前终端不是 Developer PowerShell，构建脚本会尝试从以下位置查找 MSVC 与 Windows SDK，也可以通过环境变量覆盖：

| 环境变量 | 含义 |
|---|---|
| `EASYPAD_MSVC_ROOT` | MSVC 工具链根目录（包含 `bin/Hostx64/x64/cl.exe`） |
| `EASYPAD_WINSDK_INCLUDE` | Windows SDK 头文件目录（包含 `ucrt`、`um`、`shared`、`winrt`） |
| `EASYPAD_WINSDK_LIB` | Windows SDK 库目录（包含 `ucrt/x64`、`um/x64`） |
| `EASYPAD_WINSDK_BIN` | Windows SDK 工具目录（包含 `rc.exe`、`mt.exe`） |

## 基础配置

项目采用「开箱即用」策略，首次启动不需要任何配置文件：

- 默认主题为 Forest，自动换行关闭，空格 / Tab 标记关闭，问题面板隐藏；
- 新建文件默认 UTF-8 + CRLF，缩进为 2 个空格；
- 打开已有文件时自动识别编码与换行风格，保存时沿用原格式；
- 主题选择通过「设置 → 主题预览中心…」切换并持久化到 `%APPDATA%\EasyPad\settings.json`；自动换行偏好与柔色强调色开关 / 自定义色同样持久化；代码高亮自定义词表、语法配色与代码字体通过「设置 → 代码高亮设置…」持久化；空白字符显示等运行时选项仅对当前会话生效。
- 已打开的标签、自定义标签颜色、未保存内容与光标位置保存在 `%APPDATA%\EasyPad\session.json`，下次启动自动恢复。

持久化位置与格式见 [配置文件说明](CONFIGURATION.md#配置文件说明)。

## 运行

```powershell
# 启动应用并恢复上次会话
.\build\msvc\src\app\EasyPad.exe

# 启动并打开指定文件
.\build\msvc\src\app\EasyPad.exe .\README.md

# 一次打开多个文件（已运行时转发为现有实例的新标签）
.\build\msvc\src\app\EasyPad.exe .\a.md .\b.txt
```

EasyPad 采用单实例模式：已有实例运行时，新传入的文件按参数顺序在现有窗口中打开；窗口最小化时会先恢复并置前。
启动后可继续通过 `Ctrl+O` 打开更多文件，或在工具栏点击「打开」。

## 最小化启动示例

```powershell
# 构建
.\tools\build.ps1 -SkipTests

# 创建一个 Markdown 示例文件并打开
@'
# Hello EasyPad

- [ ] 第一项任务
- [ ] 第二项任务

`Ctrl+Shift+V` 可以在编辑 / 分屏 / 仅预览之间切换。
'@ | Set-Content -Encoding UTF8 .\demo.md

.\build\msvc\src\app\EasyPad.exe .\demo.md
```

## 验证构建

```powershell
ctest --test-dir build/msvc --output-on-failure
```

测试覆盖文本编解码、Markdown 解析与编辑、JSON / YAML 校验和格式化、文件保存、会话恢复及主题配置。具体用例见 [tests 目录](../tests/)。

## 技术栈

| 组件 | 版本 | 用途 |
| --- | --- | --- |
| C++ | C++20 | 应用与核心库 |
| ZufyUI | 2.0.1 | Direct2D / DirectComposition 原生 UI |
| Scintilla / Lexilla | 5.6.2 / 5.5.5 | 文本编辑引擎 / JSON、YAML、Markdown 等词法高亮 |
| nlohmann/json | 3.11.3 | JSON 解析、校验、格式化（保留键顺序） |
| yaml-cpp | 0.8.0 | YAML 解析与校验 |
| md4c | 0.6.0 | Markdown 解析 |
| Catch2 | 2.13.10 | 单元测试 |

## 项目结构

```text
EasyPad/
├─ src/
│  ├─ core/        # 与 UI 解耦的核心库 easypad_core（文档 IO、JSON/YAML、Markdown、差异、主题配置等）
│  └─ app/         # ZufyUI + Scintilla 桌面应用（主窗口、编辑器宿主、对话框、打印、对比窗口）
├─ tests/          # Catch2 单元测试
├─ themes/         # 内置主题 JSON
├─ thirdParty/     # 内置第三方依赖（ZufyUI、Scintilla、Lexilla、nlohmann/json、yaml-cpp、md4c、Catch2）
├─ tools/          # build.ps1 一键构建与测试脚本
└─ doc/            # 详细文档（功能、使用、API、配置、FAQ、UI 规范等）
```
