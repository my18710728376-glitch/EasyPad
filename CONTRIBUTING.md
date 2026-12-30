# 贡献指南

> 返回 [README](README.md)。

## 开发环境搭建

1. 安装 Visual Studio 2022（含 C++ 桌面开发工作负载）、Windows SDK、CMake、Ninja。
2. 克隆仓库并进入目录。
3. 运行 `.\tools\build.ps1`，确认应用与测试均可构建。
4. 使用 Visual Studio 打开根目录（CMake 工程）或直接使用 VS Code + CMake Tools。

## 分支与提交规范

- 从 `main` 创建功能分支：
  - `feature/<short-name>`
  - `fix/<short-name>`
  - `docs/<short-name>`
- 提交信息遵循 Conventional Commits：

```text
feat: 增加 YAML 缩进警告
fix: 修复标题栏胶囊文字垂直偏移
docs: 补充核心 API 示例
refactor: 抽离编辑器主题配色
test: 覆盖空列表项回车退出
chore: 更新第三方依赖版本
```

- 一个提交只包含一个逻辑变更，提交信息说明「为什么」而不只是「改了什么」。
- 不要提交构建产物、临时文件或调试输出。

## PR 流程

1. Fork 仓库并创建分支。
2. 完成修改，补充或更新测试。
3. 本地运行完整构建与测试：

```powershell
.\tools\build.ps1
```

4. 提交 PR，说明：
   - 变更目的与范围；
   - 影响的模块；
   - 验证方式与结果；
   - 涉及界面的变更请附截图（不同主题、900×600 与默认尺寸）。
5. 等待代码审查，按反馈修改。

## 代码规范

- C++20；使用 4 个空格缩进，Allman 大括号风格。
- 类名使用 PascalCase；函数与局部变量使用 camelCase；私有成员使用小驼峰加 `_` 后缀。
- 常量使用 `constexpr`；枚举优先使用 `enum class`，枚举值全大写。
- 优先使用 `std::unique_ptr` / `std::shared_ptr`，避免裸 `new` / `delete`；遵循 RAII。
- 输入参数优先 `const&`；不修改状态的成员函数加 `const`。
- 不使用 `using namespace std;`。
- 核心逻辑不要依赖窗口系统；UI 相关代码放在 `src/app`。
- 修改第三方库应尽量避免；如必须修改，需在 PR 中说明原因并记录上游版本。当前 Scintilla 有空格宽度补丁（`EditView.cxx`），vendored ZufyUI 2.0.1 的 `TextEdit` 也有项目内定制（行距倍率、项目符号叠绘、平滑滚动、富文本行缓存复用与渲染锁），升级上游版本时需逐项重新核对。
- 新增用户可见功能时同步更新 `CHANGELOG.md`。

## 测试与验收

- 核心逻辑变更必须补充 Catch2 测试（`tests/test_*.cpp`）。
- 运行：

```powershell
ctest --test-dir build/msvc --output-on-failure
```

- 界面变更至少验证：
  - 900 × 600 与默认窗口尺寸；
  - 浅色、深色及自定义主题；
  - 高 DPI 下无裁剪或错位；
  - 文本选择、Markdown 预览、问题面板跳转正常。
