#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "core/InstanceIpc.h"

namespace easypad::single_instance
{
    inline constexpr wchar_t kMutexName[] = L"Local\\EasyPad.SingleInstance";
    inline constexpr wchar_t kWindowPropName[] = L"EasyPad.SingleInstanceWindow";
    inline constexpr DWORD kFindAttempts = 20;
    inline constexpr DWORD kFindDelayMs = 50;
    inline constexpr DWORD kSendTimeoutMs = 1000;

    /** @brief 进程级单实例标记；句柄析构时自动释放。 */
    class Guard
    {
    public:
        Guard()
        {
            handle_ = CreateMutexW(nullptr, TRUE, kMutexName);
            if (handle_ != nullptr)
            {
                firstInstance_ = GetLastError() != ERROR_ALREADY_EXISTS;
            }
        }

        ~Guard()
        {
            if (handle_ != nullptr)
            {
                CloseHandle(handle_);
            }
        }

        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;

        bool isFirstInstance() const
        {
            return firstInstance_;
        }

    private:
        HANDLE handle_ = nullptr;
        bool firstInstance_ = true;
    };

    namespace detail
    {
        struct FindContext
        {
            HWND hwnd = nullptr;
        };

        inline BOOL CALLBACK FindWindowProc(HWND hwnd, LPARAM param)
        {
            auto* context = reinterpret_cast<FindContext*>(param);
            if (GetPropW(hwnd, kWindowPropName) != nullptr)
            {
                context->hwnd = hwnd;
                return FALSE;
            }
            return TRUE;
        }

        inline HWND FindInstanceWindow()
        {
            FindContext context;
            EnumWindows(FindWindowProc, reinterpret_cast<LPARAM>(&context));
            return context.hwnd;
        }
    }

    /** @brief 把路径列表交给已运行实例；空列表表示仅唤醒窗口。 */
    inline bool ForwardFiles(const std::vector<std::wstring>& paths)
    {
        const std::string payload = ipc::encodeOpenPaths(paths);
        if (payload.size() > ipc::kMaxPayloadBytes)
        {
            return false;
        }

        COPYDATASTRUCT copyData{};
        copyData.dwData = static_cast<ULONG_PTR>(ipc::kOpenFilesData);
        copyData.lpData = const_cast<char*>(payload.data());
        copyData.cbData = static_cast<DWORD>(payload.size());

        for (DWORD attempt = 0; attempt < kFindAttempts; ++attempt)
        {
            const HWND target = detail::FindInstanceWindow();
            if (target != nullptr)
            {
                DWORD_PTR result = 0;
                const LRESULT sent = SendMessageTimeoutW(target, WM_COPYDATA, 0,
                    reinterpret_cast<LPARAM>(&copyData), SMTO_ABORTIFHUNG,
                    kSendTimeoutMs, &result);
                if (sent != 0 && result != 0)
                {
                    return true;
                }
            }
            Sleep(kFindDelayMs);
        }
        return false;
    }

    /** @brief 标记主窗口，供后续实例定位。 */
    inline void MarkWindow(HWND hwnd)
    {
        if (hwnd != nullptr)
        {
            SetPropW(hwnd, kWindowPropName, hwnd);
        }
    }
}
