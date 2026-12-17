#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace easypad::ipc
{
    /** @brief WM_COPYDATA.dwData：打开一批文件路径。 */
    inline constexpr std::uint32_t kOpenFilesData = 0x45504F46u;  // "EPOF"

    // shortcut: 256 KiB 足够容纳数百条长路径；若命令行可能更长，改用文件映射。
    inline constexpr std::size_t kMaxPayloadBytes = 256u * 1024u;

    /** @brief 把路径列表编码为 UTF-16、NUL 分隔、双 NUL 结尾的字节串。 */
    inline std::string encodeOpenPaths(const std::vector<std::wstring>& paths)
    {
        std::string payload;
        for (const std::wstring& path : paths)
        {
            if (path.empty())
            {
                continue;
            }
            payload.append(reinterpret_cast<const char*>(path.data()),
                path.size() * sizeof(wchar_t));
            payload.append(sizeof(wchar_t), '\0');
        }
        payload.append(payload.empty() ? sizeof(wchar_t) * 2 : sizeof(wchar_t), '\0');
        return payload;
    }

    /** @brief 解码路径载荷；不完整或超限时返回空列表，交由调用方按“仅激活窗口”处理。 */
    inline std::vector<std::wstring> decodeOpenPaths(const void* data, std::size_t bytes)
    {
        if (data == nullptr || bytes < sizeof(wchar_t) * 2
            || bytes > kMaxPayloadBytes || bytes % sizeof(wchar_t) != 0)
        {
            return {};
        }

        std::vector<wchar_t> units(bytes / sizeof(wchar_t));
        std::memcpy(units.data(), data, bytes);

        std::vector<std::wstring> result;
        std::size_t start = 0;
        for (std::size_t i = 0; i < units.size(); ++i)
        {
            if (units[i] != L'\0')
            {
                continue;
            }
            if (i == start)
            {
                return result;
            }
            result.emplace_back(units.data() + start, i - start);
            start = i + 1;
        }
        return {};
    }
}
