#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "ZufyUIWidgets.h"

#include <shellapi.h>

#include "App.h"
#include "SingleInstance.h"

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    std::vector<std::wstring> startupFiles;
    int argumentCount = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    if (arguments != nullptr)
    {
        for (int i = 1; i < argumentCount; ++i)
        {
            if (arguments[i] == nullptr || arguments[i][0] == L'\0')
            {
                continue;
            }
            // 转发前解析为绝对路径，避免现有实例按自己的当前目录解释相对路径。
            std::wstring path = arguments[i];
            std::error_code error;
            const std::filesystem::path resolved =
                std::filesystem::absolute(std::filesystem::path(path), error);
            if (!error)
            {
                path = resolved.lexically_normal().wstring();
            }
            startupFiles.push_back(path);
        }
        LocalFree(arguments);
    }

    easypad::single_instance::Guard instanceGuard;
    if (!instanceGuard.isFirstInstance()
        && easypad::single_instance::ForwardFiles(startupFiles))
    {
        return 0;
    }

    easypad::App app;
    return app.Run(startupFiles);
}
