#include <string>

#include "ZufyUIWidgets.h"

#include <shellapi.h>

#include "App.h"

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    std::wstring startupFile;
    int argumentCount = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    if (arguments != nullptr)
    {
        if (argumentCount > 1 && arguments[1] != nullptr)
        {
            startupFile = arguments[1];
        }
        LocalFree(arguments);
    }

    notepad::App app;
    return app.Run(startupFile);
}
