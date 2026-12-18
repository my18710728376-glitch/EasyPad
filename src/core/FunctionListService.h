#pragma once

#include <string>
#include <vector>

#include "TextTypes.h"

namespace easypad
{
    /** @brief 符号类型：函数、类方法、类容器（用于 VS Code 大纲风格层级与图标）。 */
    enum class FunctionKind
    {
        FUNCTION,   /**< 顶层函数或嵌套函数。 */
        METHOD,     /**< 类的直接方法。 */
        CLASS       /**< 类容器节点。 */
    };

    /** @brief 函数参数：名称、类型标注与默认值（均保留源码原文，未提供时为空）。 */
    struct FunctionParameter
    {
        std::string name;          /**< 参数名（含 * / ** 前缀或 / 、* 分隔标记）。 */
        std::string annotation;    /**< 类型标注（不含冒号）。 */
        std::string defaultValue;  /**< 默认值（不含等号）。 */
        bool hasAnnotation = false;
        bool hasDefault = false;
    };

    /** @brief 函数列表中的一条函数 / 方法定义。 */
    struct FunctionEntry
    {
        std::string name;                          /**< 函数名（不含参数）。 */
        std::string signature;                     /**< 完整定义内容（多行定义按原换行连接，不截断）。 */
        std::vector<FunctionParameter> parameters; /**< 完整参数列表（参数名 / 类型标注 / 默认值）。 */
        std::string returnType;                    /**< 返回值类型标注（未标注时为空）。 */
        bool hasReturnType = false;
        bool structured = false;                   /**< 是否已解析结构化参数与返回类型（Python）。 */
        FunctionKind kind = FunctionKind::FUNCTION; /**< 符号类型（函数 / 方法 / 类）。 */
        int depth = 0;                             /**< 层级：顶层 0，类方法 / 嵌套函数 1，依此类推。 */
        int parent = -1;                           /**< 父级条目下标（-1 表示顶层）。 */
        int childCount = 0;                        /**< 直接子节点数量（0 表示无子节点）。 */
        int indent = 0;                            /**< 源码缩进列（Python 层级计算用）。 */
        int line = 0;                              /**< 定义起始源码行（0 基）。 */
        int endLine = 0;                           /**< 定义头结束行（多行签名最后一行，0 基）。 */
        int bodyEndLine = 0;                       /**< 符号体结束行（含嵌套内容的最后一行，0 基）。 */
    };

    /**
     * @brief 从源码文本中提取函数 / 方法定义（轻量扫描，不依赖编译器）。
     * @param text UTF-8 源码文本。
     * @param language 文档语言。
     * @details 覆盖 C/C++/Java/C#/D/PHP/Go/Rust/Python/Ruby/JavaScript/TypeScript/
     *          Kotlin/Swift；其他语言返回空列表。返回结果按源码行号升序排列。
     *          Python 会跳过三引号字符串 / docstring 中的伪定义，支持 Unicode 标识符、
     *          PEP 695 泛型参数与多行函数头，并提取完整参数（名 / 类型标注 / 默认值）
     *          与返回值类型标注。
     */
    std::vector<FunctionEntry> ExtractFunctions(const std::string& text, TextLanguage language);
}
