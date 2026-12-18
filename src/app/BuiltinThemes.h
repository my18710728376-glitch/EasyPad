#pragma once

#include <string>
#include <vector>

namespace easypad
{
    /** @brief 默认主题标识：无用户设置时使用（默认深色），也是内置主题目录的首项。 */
    inline constexpr const char* kDefaultThemeId = "midnight";

    /** @brief 内置主题的 JSON 定义；同时作为运行时缺省配置与导出模板。 */
    const std::vector<std::string>& BuiltinThemeJson();
}
