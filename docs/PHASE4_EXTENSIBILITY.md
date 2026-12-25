# 第四阶段：长期扩展能力建设功能文档

> 版本：2.5.1+ 工作区增量  
> 目标：建立可支撑后续迭代的扩展注册机制、命令描述体系与本地观察指标采集，为插件/脚本扩展、命令面板、导出格式注册与版本效果评估预留稳定接口。  
> 状态：本轮基础设施已实现并通过测试；文件夹工作区/快速打开（FEA-12）与插件加载运行时暂未交付。

## 1. 扩展注册中心（`src/core/ExtensionRegistry.*`）

### 1.1 数据模型

```cpp
struct ExtensionDescriptor {
    std::string id, name, version, description;
    std::vector<std::string> capabilities;
    bool enabled = true;
};
struct CommandDescriptor {
    std::string id, title, category, shortcut;
    bool enabled = true;
};
```

稳定能力常量（`easypad::extension`）：

- `document.format`
- `markdown.block`
- `export.format`
- `command`

### 1.2 能力与约束

- 单例 `ExtensionRegistry::Instance()`，内部 `std::mutex` 保护；扩展/命令均以 `std::map` 存储，查询结果按 id 升序确定。
- 校验：id 非空、≤64 字符、仅 `[A-Za-z0-9_.-]`；版本必须为三段数字 `主.次.修订`；重复 id 拒绝。
- 能力列表注册时自动去重；提供 `FindExtension` / `Extensions` / `ExtensionsWithCapability` / `FindCommand` / `Commands`。
- `ToJson()` 输出 `schemaVersion: 1` 的稳定 JSON 诊断快照，方便后续外部工具导入导出。
- 支持注销（`UnregisterExtension` / `UnregisterCommand`）与 `Clear()`，便于插件卸载与测试隔离。

### 1.3 应用接入

`src/app/App.cpp:App::Run` 启动时幂等注册内置扩展 `easypad.core`（版本 2.5.1，声明四类能力）及 10 个内置命令描述（保存、另存为、查找、替换、复制行、注释切换、JSON/YAML 格式化、表格粘贴、导出文档包、切换预览）。后续命令面板/快捷键配置可直接从 `ExtensionRegistry::Commands()` 读取，无需硬编码菜单清单。

### 1.4 后续扩展接口规划（已预留）

| 扩展方向 | 接入方式 | 当前状态 |
|---|---|---|
| 导出格式（HTML/文本 PDF 等） | 声明 `export.format` 扩展 + 注册导出命令 | 接口已就绪，具体格式实现待后续 |
| Markdown 块扩展（更多公式环境/图表类型） | 声明 `markdown.block` + 解析/渲染器注册表 | 结构已预留，注册表待具体功能接入 |
| 插件/脚本加载器 | 从扩展目录读取描述并调用 `RegisterExtension` / `RegisterCommand` | 待实现加载与隔离执行 |
| 命令面板与快捷键编辑 | 读取命令描述 + 绑定 handler 表 | UI 待后续迭代 |
| 文件夹工作区/快速打开（FEA-12） | 独立核心索引模块 + 新扩展能力标识 | 未交付，列为观察阶段候选 |

## 2. 本地观察指标（`src/core/ObservationMetrics.*`）

### 2.1 采集模型

`ObservationSnapshot` 仅保存聚合计数与耗时，不记录文档路径/正文等隐私数据：

- `appStarts`、`documentsOpened`、`documentsSaved`、`saveFailures`
- `previewBuilds`、`commandsExecuted`、`remoteImageRetries`
- `totalSaveMs`、`totalPreviewBuildMs`、`lastCommandId`

API：`RecordAppStart / RecordDocumentOpened / RecordDocumentSaved(durationMs, success) / RecordPreviewBuild(durationMs) / RecordCommand(id) / RecordRemoteImageRetry / Snapshot / ToJson / SaveToFile / Reset`，线程安全。

### 2.2 当前接入状态

- `App::Run` 已接入：启动时 `RecordAppStart()`；正常退出时原子写出 `%APPDATA%\EasyPad\metrics.json`（临时文件 + 替换）。
- 其余采集 API 已提供并测试通过，后续在 `OpenPath`、`SaveDocument`、`BuildPreview` 等调用点埋点即可，不改变业务行为。

## 3. 观察与迭代评估体系

详见 [PHASE4_OBSERVATION_PLAYBOOK.md](PHASE4_OBSERVATION_PLAYBOOK.md)：包含可落地观察指标、采集方式、阶段复盘周期、迭代预案与状态看板。

## 4. 本轮未交付项与长期预案

- FEA-12 文件夹工作区与 `Ctrl+P` 快速打开：涉及新核心索引、文件监听、忽略规则与大目录性能，列为观察阶段 P2 候选；先用指标评估大文件/多标签使用占比再决定投入。
- 插件/脚本加载器与沙箱：在扩展注册中心与命令描述稳定后再引入，避免过早固化不成熟的扩展 ABI。
- 国际化/无障碍强化：作为第三阶段遗留项持续跟踪。
