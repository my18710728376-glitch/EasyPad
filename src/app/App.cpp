#include "AppUi.h"
#include "AppPreviewState.h"

namespace easypad
{
    App::App() = default;

    App::~App()
    {
        remoteLoader_.reset();
        if (editor_ && editor_->IsValid())
        {
            HWND editorHwnd = editor_->GetWindowHandle();
            RevokeDragDrop(editorHwnd);
            if (editor_->GetView())
            {
                HWND hostHwnd = editor_->GetView()->GetHostHwnd();
                if (hostHwnd != nullptr)
                {
                    RevokeDragDrop(hostHwnd);
                }
            }
        }
        editorDropTarget_.Reset();
        editorHostDropTarget_.Reset();
        editor_.reset();
        HWND hwnd = window_.GetHwnd();
        if (hwnd != nullptr)
        {
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, 0);
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, 0);
        }
        if (iconLarge_ != nullptr)
        {
            DestroyIcon(iconLarge_);
            iconLarge_ = nullptr;
        }
        if (iconSmall_ != nullptr)
        {
            DestroyIcon(iconSmall_);
            iconSmall_ = nullptr;
        }
    }

    int App::Run(const std::vector<std::wstring>& startupFiles)
    {
        if (!CreateWindowAndUi())
        {
            return 1;
        }

        // 第四阶段观察与扩展基础：启动计数 + 注册内置扩展/命令描述（幂等）。
        ObservationMetrics::Instance().RecordAppStart();
        {
            ExtensionRegistry& registry = ExtensionRegistry::Instance();
            if (registry.Extensions().empty())
            {
                ExtensionDescriptor core;
                core.id = "easypad.core";
                core.name = "EasyPad 核心功能";
                core.version = "2.9.0";
                core.description = "内置 Markdown/Mermaid/数学公式/表格/JSON/YAML 与导出能力";
                core.capabilities = {
                    extension::kCapabilityDocumentFormat,
                    extension::kCapabilityMarkdownBlock,
                    extension::kCapabilityExport,
                    extension::kCapabilityCommand,
                };
                registry.RegisterExtension(std::move(core));
                const CommandDescriptor builtins[] = {
                    { "builtin.file.save", "保存当前文档", "文件", "Ctrl+S", true },
                    { "builtin.file.saveAs", "另存为", "文件", "Ctrl+Shift+S", true },
                    { "builtin.file.reload", "从磁盘重新加载", "文件", "F5", true },
                    { "builtin.file.encoding.utf8", "编码：UTF-8", "文件", "", true },
                    { "builtin.file.encoding.utf8bom", "编码：UTF-8 BOM", "文件", "", true },
                    { "builtin.file.encoding.utf16le", "编码：UTF-16 LE", "文件", "", true },
                    { "builtin.file.encoding.utf16be", "编码：UTF-16 BE", "文件", "", true },
                    { "builtin.file.eol.lf", "换行符：LF (Unix)", "文件", "", true },
                    { "builtin.file.eol.crlf", "换行符：CRLF (Windows)", "文件", "", true },
                    { "builtin.edit.find", "查找", "编辑", "Ctrl+F", true },
                    { "builtin.edit.replace", "替换", "编辑", "Ctrl+H", true },
                    { "builtin.edit.duplicateLine", "复制当前行", "编辑", "Ctrl+D", true },
                    { "builtin.edit.deleteLine", "删除当前行", "编辑", "", true },
                    { "builtin.edit.moveLineUp", "上移当前行", "编辑", "Alt+↑", true },
                    { "builtin.edit.moveLineDown", "下移当前行", "编辑", "Alt+↓", true },
                    { "builtin.edit.toggleComment", "切换行注释", "编辑", "Alt+C", true },
                    { "builtin.format.json", "格式化 JSON / YAML", "格式", "Ctrl+Shift+F", true },
                    { "builtin.validate.data", "校验 JSON / YAML", "格式", "Ctrl+Shift+K", true },
                    { "builtin.table.pasteCsv", "从剪贴板粘贴为表格", "格式", "", true },
                    { "builtin.table.copyCsv", "复制当前表格为 CSV", "格式", "", true },
                    { "builtin.export.bundle", "导出文档包", "文件", "", true },
                    { "builtin.export.html", "导出为 HTML", "文件", "", true },
                    { "builtin.view.preview", "切换预览模式", "视图", "Ctrl+Shift+V", true },
                    { "builtin.view.commandPalette", "命令面板", "视图", "Ctrl+Shift+P", true },
                };
                for (const CommandDescriptor& command : builtins)
                {
                    registry.RegisterCommand(command);
                }
            }
        }

        OpenPaths(startupFiles);

        // 显示前把窗口居中到主显示器工作区；每次启动都显式计算，不沿用上次位置。
        CenterMainWindow(window_.GetHwnd());
        window_.Show();
        window_.Run();
        if (wchar_t appData[MAX_PATH] = {}; GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH) > 0)
        {
            ObservationMetrics::Instance().SaveToFile(
                std::filesystem::path(appData) / L"EasyPad" / L"metrics.json");
        }
        editor_.reset();
        return 0;
    }
}
