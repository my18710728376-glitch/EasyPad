# 第二阶段测试报告

> 测试时间：2026-12-25  
> 构建产物：`build\msvc\src\app\EasyPad.exe`（2026-12-25 22:55:49）  
> 全量单元测试：`107 test cases / 6766 assertions` 全部通过。

## 1. 自动化测试结果

| 测试项 | 用例/位置 | 结果 | 说明 |
|---|---|---|---|
| 全量核心单元测试 | `build\msvc\easypad_tests.exe` | 通过 | `All tests passed (6766 assertions in 107 test cases)` |
| Mermaid 子图解析与布局包围盒 | `tests/test_core.cpp` 新增用例 `Mermaid 子图：解析分组框、布局包围盒与校验器注释/front-matter` | 通过 | 校验 `Core` 子图 id/标题/3 个成员节点、布局框覆盖全部节点且不越界 |
| Mermaid 校验器注释/front-matter | 同上 | 通过 | 注释含引号、注释含括号、YAML front-matter 均 `valid=true`；真实未闭合引号仍返回错误 |
| 原有 Mermaid 流程图/时序图/打印布局回归 | 原有用例 | 通过 | 无回归 |
| 原有数学公式校验/预览回归 | 原有用例 | 通过 | 普通公式校验与 Markdown 解析无回归 |

## 2. 实机 UI 验证

### 2.1 多行公式与矩阵（FEA-01/F-05）

- 测试文档：`%TEMP%\easypad_math_bug_probe.md`（含 aligned 三行推导、2×2 / 3×3 bmatrix、矩阵乘法、pmatrix、vmatrix、普通积分公式）。
- 操作：通过 `%TEMP%\easypad_math_bug_probe.ps1 shots` 启动 Release 版 EasyPad 预览并截屏。
- 结果：`%TEMP%\markdown_test_page1.png` 显示：
  - `aligned` 三行正确分行，`&=` 左右按对齐点排布，无 `&` 字符泄漏；
  - `bmatrix` 2×2 与 3×3 带方括号、行列对齐；
  - 矩阵乘法两个 bmatrix 正确并排；
  - `pmatrix` 圆括号、`vmatrix` 行列式竖线正确；
  - 底部普通积分公式仍正常渲染。
- 结论：**通过**。

### 2.2 Mermaid 子图分组（FEA-08/F-06）

- 测试文档：同路径，含 `subgraph CoreFlow [核心处理子流程] ... end` 完整流程图。
- 结果：`%TEMP%\markdown_test_page1.png` 显示淡色圆角分组框、顶部标题“核心处理子流程”，子图内节点（初始化任务、执行第一步/第二步、结果判断、汇总结果、调整参数）位于分组框内；外部节点与所有连线、箭头正常绘制。
- 结论：**通过**（已知限制：分组框按成员包围盒包裹，不参与分层排布）。

### 2.3 非 Markdown 菜单守卫（F-03）

- 测试夹具：UTF-8 JSON 文件 `f03_fixed_check.json`（`{"name": "EasyPad", "version": 1}`）。
- 操作：启动 EasyPad 打开 JSON → 格式(O) → Markdown 列表 → 任务列表 → 截图 → 尝试 Ctrl+S。
- 结果：JSON 内容保持 `{\n  "name": "EasyPad",\n  "version": 1\n}\n` 不变，未插入 `- [ ]`；应用未崩溃。
- 结论：**通过**（菜单回调守卫生效）。

### 2.4 远程图片失败重试（F-07）

- 验证方式：代码路径审查 + 编译通过；`LoadPreviewImage` 不再把失败结果写入永久缓存，`RemoteImageEntry` 记录 `failedAttempts/retryAfter`，请求入口允许退避到期后重建条目并发起新下载。
- 未进行真实断网/恢复的自动化抓图（需网络环境控制）；标记为**代码级验证通过，建议后续补充网络故障注入测试**。

## 3. 验收结论

| 验收标准 | 结果 |
|---|---|
| aligned 多行与 bmatrix/pmatrix/vmatrix 真实排版，无 `&` 扁平化 | 通过 |
| 普通公式、预览/打印路径无回归 | 通过 |
| Mermaid 流程图支持 subgraph 分组框与标题 | 通过 |
| 合法 Mermaid 注释/front-matter 不被校验器误报，真实错误仍拦截 | 通过 |
| 非 Markdown 文档无法通过菜单插入列表标记 | 通过 |
| 全量单元测试通过 | 通过（107 用例 / 6766 断言） |

**本轮交付范围验收结论：通过。** 完整第二阶段路线图中的 FEA-04/FEA-05/FEA-07/F-08 未纳入本轮实现，详见功能文档第 4 节待办清单。
