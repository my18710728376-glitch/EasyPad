#pragma once

#include <string>

namespace easypad
{
    /**
     * @brief 把常见 LaTeX 数学公式转换为 Unicode 文本，用于 Markdown 预览显示。
     * @details 支持希腊字母、常用运算符/关系符、上下标、\frac、\sqrt、
     *          \text、\left/\right、常见函数名与花括号分组；未知命令保留命令名文本。
     */
    std::wstring renderLatexFormula(const std::string& utf8Latex);

    /** @brief LaTeX 公式语法检查结果：invalid 时 message 为错误，valid 但 message 非空为提示。 */
    struct LatexMathValidation
    {
        bool valid = true;
        std::wstring message;
    };

    /** @brief 检查公式是否为空、花括号/上下标是否配对，并提示暂不支持的 LaTeX 命令。 */
    LatexMathValidation validateLatexMath(const std::string& utf8Latex);

    /**
     * @brief 查询 LaTeX 数学符号 / 函数名（不含 \frac、\sqrt 等结构命令）。
     * @param symbol 输出的 Unicode 符号或函数名文本。
     * @param italicSymbol 符号是否按斜体变量排版（小写希腊字母为真）。
     * @param bigOperator 是否为大运算符（\sum、\prod、\int 等）。
     * @param limitsAbove 大运算符上下限是否置于符号正上方 / 正下方（否则置于右侧上下）。
     */
    bool lookupLatexMathSymbol(const std::wstring& command, std::wstring& symbol,
        bool& italicSymbol, bool& bigOperator, bool& limitsAbove);
}
