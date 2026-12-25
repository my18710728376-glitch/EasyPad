# 第四阶段测试报告与上线验证

> 测试时间：2026-12-25  
> 构建产物：`build\msvc\src\app\EasyPad.exe`（2026-12-25 22:55:49）  
> 全量单元测试：`107 test cases / 6766 assertions` 全部通过。

## 1. 自动化测试

| 测试项 | 用例/位置 | 结果 | 说明 |
|---|---|---|---|
| 扩展注册中心校验与查询 | `tests/test_core.cpp` 新增 `扩展注册中心：校验、去重、能力查询与 JSON 快照` | 通过 | id/版本号合法性、重复扩展与命令拒绝、能力去重、按能力查询、注销、JSON 含 `schemaVersion: 1` 与扩展/命令 id |
| 观察指标采集与写盘 | `tests/test_core.cpp` 新增 `观察指标：计数、JSON 导出与原子写盘` | 通过 | 计数/耗时累加、失败计数、JSON 字段、临时文件+替换写盘、重置、输出不含文档内容 |
| 全量回归 | `easypad_tests.exe` | 通过 | 原有 105 个用例全部无回归，总计 107 用例 / 6766 断言 |

## 2. 应用启动与观察数据上线验证

- 启动 Release 版 EasyPad 打开 JSON 夹具并退出（独立脚本备份/恢复 `session.json`）。
- 退出后检查 `%APPDATA%\EasyPad\metrics.json` 实际内容：

```json
{
  "schemaVersion": 1,
  "appStarts": 1,
  "documentsOpened": 0,
  "documentsSaved": 0,
  "saveFailures": 0,
  "previewBuilds": 0,
  "commandsExecuted": 0,
  "remoteImageRetries": 0,
  "totalSaveMs": 0.0,
  "totalPreviewBuildMs": 0.0,
  "lastCommandId": ""
}
```

- 结果：`metrics.json` 自动生成、字段完整、`appStarts` 正确累加；无隐私内容；应用启动/关闭正常，无崩溃、无残留进程，会话恢复 `session=True, bak=False`。
- 内置扩展注册随启动执行（无注册失败异常）；`ExtensionRegistry::ToJson()` 已由单元测试验证输出格式。

## 3. 验收结论

| 验收标准 | 结果 |
|---|---|
| 扩展注册中心具备校验、去重、能力查询、命令注册、JSON 快照与注销 | 通过 |
| 启动时完成内置扩展与内置命令描述注册（预留命令面板/导出格式扩展点） | 通过 |
| 观察指标可线程安全采集、导出 JSON 并原子写盘 | 通过 |
| 应用退出后自动产出 `metrics.json` 且不采集敏感内容 | 通过 |
| 观察指标、复盘周期与迭代预案文档可落地 | 通过（见 Playbook） |
| 全量单元测试无回归 | 通过 |

**上线结论：第四阶段基础设施可上线**；完整观察阶段功能（文件夹工作区/快速打开、插件运行时加载）保留为后续按指标驱动的迭代预案，不在本轮范围。
