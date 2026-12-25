#include "DocumentIO.h"

#include <cstdint>
#include <fstream>
#include <iterator>
#include <system_error>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "TextUtils.h"

namespace easypad
{
    namespace
    {
        bool readAllBytes(const std::filesystem::path& path, std::string& bytes, std::string& error)
        {
            std::ifstream stream(path, std::ios::binary);
            if (!stream)
            {
                error = "无法打开文件进行读取。";
                return false;
            }

            // 已知文件大小时一次性读入（避免 istreambuf_iterator 逐字符拷贝）；大小未知时退回迭代器读取。
            std::error_code sizeError;
            const std::uintmax_t fileSize = std::filesystem::file_size(path, sizeError);
            if (!sizeError)
            {
                if (fileSize > static_cast<std::uintmax_t>(std::string().max_size()))
                {
                    error = "文件过大，无法读入内存。";
                    return false;
                }
                bytes.resize(static_cast<std::size_t>(fileSize));
                if (fileSize > 0)
                {
                    stream.read(bytes.data(), static_cast<std::streamsize>(fileSize));
                    const std::streamsize got = stream.gcount();
                    bytes.resize(static_cast<std::size_t>(got));
                }
                if (stream.bad())
                {
                    error = "读取文件时发生 I/O 错误。";
                    return false;
                }
                return true;
            }

            bytes.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
            if (stream.bad())
            {
                error = "读取文件时发生 I/O 错误。";
                return false;
            }
            return true;
        }
    }

    bool loadTextFile(const std::filesystem::path& path, DecodedText& result, std::string& error)
    {
        std::string bytes;
        if (!readAllBytes(path, bytes, error))
        {
            return false;
        }

        if (bytes.empty())
        {
            result = {};
            result.eol = EolStyle::LF;
            return true;
        }

        const auto first = static_cast<unsigned char>(bytes[0]);
        const auto second = bytes.size() > 1 ? static_cast<unsigned char>(bytes[1]) : 0;
        const auto third = bytes.size() > 2 ? static_cast<unsigned char>(bytes[2]) : 0;

        if (first == 0xEF && second == 0xBB && third == 0xBF)
        {
            result.encoding = TextEncoding::UTF8_BOM;
            result.text = bytes.substr(3);
        }
        else if (first == 0xFF && second == 0xFE)
        {
            result.encoding = TextEncoding::UTF16_LE;
            result.text = text::utf16ToUtf8(bytes, true);
        }
        else if (first == 0xFE && second == 0xFF)
        {
            result.encoding = TextEncoding::UTF16_BE;
            result.text = text::utf16ToUtf8(bytes, false);
        }
        else
        {
            if (text::isProbablyBinary(bytes))
            {
                error = "文件包含二进制内容，未作为文本打开。";
                return false;
            }
            result.encoding = TextEncoding::UTF8;
            result.text = std::move(bytes);
        }

        result.eol = text::detectEol(result.text);
        result.text = text::normalizeToLf(result.text);
        return true;
    }

    bool saveTextFile(const std::filesystem::path& path, const std::string& utf8LfText,
        TextEncoding encoding, EolStyle eol, std::string& error)
    {
        const std::string eolText = text::convertEol(utf8LfText, eol);

        std::string bytes;
        switch (encoding)
        {
        case TextEncoding::UTF8_BOM:
            bytes.push_back(static_cast<char>(0xEF));
            bytes.push_back(static_cast<char>(0xBB));
            bytes.push_back(static_cast<char>(0xBF));
            bytes += eolText;
            break;
        case TextEncoding::UTF16_LE:
        case TextEncoding::UTF16_BE:
            // 直接转码已转换的 eolText，不能再 normalizeToLf，否则 UTF-16 文件的 CRLF 会被静默写成 LF。
            bytes = text::utf8ToUtf16(eolText, encoding == TextEncoding::UTF16_LE, true);
            break;
        case TextEncoding::UTF8:
        default:
            bytes = eolText;
            break;
        }

        // 原子保存：先写同目录临时文件并刷新，再用 MoveFileExW 替换目标文件；
        // 写入失败、磁盘满或进程中断时原文件保持完整，清理临时文件并返回错误。
        std::filesystem::path tempPath = path;
        tempPath += L".easypad.tmp";
        {
            std::ofstream stream(tempPath, std::ios::binary | std::ios::trunc);
            if (!stream)
            {
                error = "无法创建或写入目标文件。";
                return false;
            }
            stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            stream.flush();
            if (!stream.good())
            {
                stream.close();
                std::error_code cleanup;
                std::filesystem::remove(tempPath, cleanup);
                error = "写入文件时发生 I/O 错误。";
                return false;
            }
        }
        if (!MoveFileExW(tempPath.c_str(), path.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            const DWORD lastError = GetLastError();
            std::error_code cleanup;
            std::filesystem::remove(tempPath, cleanup);
            error = "无法创建或写入目标文件。";
            if (lastError == ERROR_SHARING_VIOLATION || lastError == ERROR_ACCESS_DENIED)
            {
                error = "目标文件被占用或不可写，已保留原文件。";
            }
            return false;
        }
        return true;
    }

    const char* encodingDisplayName(TextEncoding encoding)
    {
        switch (encoding)
        {
        case TextEncoding::UTF8_BOM:
            return "UTF-8 BOM";
        case TextEncoding::UTF16_LE:
            return "UTF-16 LE";
        case TextEncoding::UTF16_BE:
            return "UTF-16 BE";
        case TextEncoding::UTF8:
        default:
            return "UTF-8";
        }
    }
}
