#include "test_support.hpp"

TEST_CASE("文档对比：相同内容与空行拆分", "[diff]")
{
    using namespace easypad;

    const DiffResult same = computeDiff("alpha\nbeta\n", "alpha\nbeta\n");
    REQUIRE(same.identical);
    REQUIRE(same.hunks.empty());
    REQUIRE(same.leftLineCount == 2);
    REQUIRE(same.rightLineCount == 2);

    REQUIRE(splitLines("").empty());
    REQUIRE(splitLines("a\r\nb\r\n") == std::vector<std::string>{ "a", "b" });
    REQUIRE(splitLines("a\n\nb") == std::vector<std::string>{ "a", "", "b" });
}

TEST_CASE("文档对比：新增与删除行", "[diff]")
{
    using namespace easypad;

    const DiffResult added = computeDiff("a\nb\n", "a\nx\nb\n");
    REQUIRE_FALSE(added.identical);
    REQUIRE(added.addedHunks == 1);
    REQUIRE(added.hunks.size() == 1);
    const DiffHunk& addedHunk = added.hunks[0];
    REQUIRE(addedHunk.kind == DiffChangeKind::ADDED);
    REQUIRE(addedHunk.leftStartLine == 1);
    REQUIRE(addedHunk.leftLineCount == 0);
    REQUIRE(addedHunk.rightStartLine == 1);
    REQUIRE(addedHunk.rightLineCount == 1);
    REQUIRE(addedHunk.lines.size() == 1);
    REQUIRE(addedHunk.lines[0].leftLine == -1);
    REQUIRE(addedHunk.lines[0].rightLine == 1);
    REQUIRE(addedHunk.lines[0].kind == DiffChangeKind::ADDED);

    const DiffResult removed = computeDiff("a\nx\nb\n", "a\nb\n");
    REQUIRE_FALSE(removed.identical);
    REQUIRE(removed.removedHunks == 1);
    REQUIRE(removed.hunks.size() == 1);
    REQUIRE(removed.hunks[0].kind == DiffChangeKind::REMOVED);
    REQUIRE(removed.hunks[0].leftLineCount == 1);
    REQUIRE(removed.hunks[0].rightLineCount == 0);
    REQUIRE(removed.hunks[0].lines[0].leftLine == 1);
    REQUIRE(removed.hunks[0].lines[0].rightLine == -1);
}

TEST_CASE("文档对比：行内字符级差异", "[diff]")
{
    using namespace easypad;

    const std::string left = "hello world";
    const std::string right = "hello brave world";
    const DiffResult modified = computeDiff(left, right);
    REQUIRE_FALSE(modified.identical);
    REQUIRE(modified.modifiedHunks == 1);
    REQUIRE(modified.hunks.size() == 1);
    const DiffHunk& hunk = modified.hunks[0];
    REQUIRE(hunk.kind == DiffChangeKind::MODIFIED);
    REQUIRE(hunk.leftLineCount == 1);
    REQUIRE(hunk.rightLineCount == 1);
    REQUIRE(hunk.lines.size() == 1);
    REQUIRE(hunk.lines[0].kind == DiffChangeKind::MODIFIED);
    REQUIRE(hunk.lines[0].leftRanges.empty());
    REQUIRE(hunk.lines[0].rightRanges.size() == 1);
    REQUIRE(right.substr(hunk.lines[0].rightRanges[0].start,
        hunk.lines[0].rightRanges[0].length) == "brave ");

    // UTF-8 中文按码点比较，区间保持完整字符边界。
    const std::string chineseLeft = "你好世界";
    const std::string chineseRight = "你好新世界";
    const DiffResult chinese = computeDiff(chineseLeft, chineseRight);
    REQUIRE(chinese.hunks.size() == 1);
    REQUIRE(chinese.hunks[0].lines.size() == 1);
    REQUIRE(chinese.hunks[0].lines[0].leftRanges.empty());
    REQUIRE(chinese.hunks[0].lines[0].rightRanges.size() == 1);
    const DiffRange& chineseRange = chinese.hunks[0].lines[0].rightRanges[0];
    REQUIRE(chineseRight.substr(chineseRange.start, chineseRange.length) == "新");

    const DiffResult replaced = computeDiff("abc", "axc");
    REQUIRE(replaced.hunks.size() == 1);
    REQUIRE(replaced.hunks[0].lines[0].leftRanges.size() == 1);
    REQUIRE(replaced.hunks[0].lines[0].rightRanges.size() == 1);
    REQUIRE(replaced.hunks[0].lines[0].leftRanges[0].start == 1);
    REQUIRE(replaced.hunks[0].lines[0].rightRanges[0].start == 1);
}

TEST_CASE("文档对比：多个差异与修改块内配对", "[diff]")
{
    using namespace easypad;

    const DiffResult result = computeDiff("one\ntwo\nthree\nfour\n",
        "one\nTWO\nthree\nfour\nfive\n");
    REQUIRE(result.hunks.size() == 2);
    REQUIRE(result.modifiedHunks == 1);
    REQUIRE(result.addedHunks == 1);
    REQUIRE(result.hunks[0].kind == DiffChangeKind::MODIFIED);
    REQUIRE(result.hunks[0].leftStartLine == 1);
    REQUIRE(result.hunks[0].rightStartLine == 1);
    REQUIRE(result.hunks[1].kind == DiffChangeKind::ADDED);
    REQUIRE(result.hunks[1].rightStartLine == 4);

    // 变更块内行数不一致时：相似行配对为修改，多出的行拆成独立的删除差异点。
    const DiffResult uneven = computeDiff("a\nb\nc", "a\nx");
    REQUIRE(uneven.hunks.size() == 2);
    REQUIRE(uneven.hunks[0].kind == DiffChangeKind::MODIFIED);
    REQUIRE(uneven.hunks[0].leftStartLine == 1);
    REQUIRE(uneven.hunks[0].rightStartLine == 1);
    REQUIRE(uneven.hunks[0].leftLineCount == 1);
    REQUIRE(uneven.hunks[0].rightLineCount == 1);
    REQUIRE(uneven.hunks[0].lines[0].leftLine == 1);
    REQUIRE(uneven.hunks[0].lines[0].rightLine == 1);
    REQUIRE(uneven.hunks[1].kind == DiffChangeKind::REMOVED);
    REQUIRE(uneven.hunks[1].leftStartLine == 2);
    REQUIRE(uneven.hunks[1].leftLineCount == 1);
    REQUIRE(uneven.hunks[1].lines[0].leftLine == 2);
    REQUIRE(uneven.hunks[1].lines[0].rightLine == -1);
}

TEST_CASE("文档对比：修改、新增、删除混合场景", "[diff]")
{
    using namespace easypad;

    const std::string leftText =
        "alpha\nbeta\ngamma\ndelta\nepsilon\ngreeting: hello\n";
    const std::string rightText =
        "alpha\nbeta\ndelta\nepsilon\nzeta\ngreeting: hello world\n";
    const DiffResult result = computeDiff(leftText, rightText);

    REQUIRE(result.hunks.size() == 3);
    REQUIRE(result.removedHunks == 1);
    REQUIRE(result.addedHunks == 1);
    REQUIRE(result.modifiedHunks == 1);

    REQUIRE(result.hunks[0].kind == DiffChangeKind::REMOVED);
    REQUIRE(result.hunks[0].leftStartLine == 2);
    REQUIRE(result.hunks[0].leftLineCount == 1);

    REQUIRE(result.hunks[1].kind == DiffChangeKind::ADDED);
    REQUIRE(result.hunks[1].rightStartLine == 4);
    REQUIRE(result.hunks[1].rightLineCount == 1);

    REQUIRE(result.hunks[2].kind == DiffChangeKind::MODIFIED);
    REQUIRE(result.hunks[2].leftStartLine == 5);
    REQUIRE(result.hunks[2].rightStartLine == 5);
    REQUIRE(result.hunks[2].lines.size() == 1);
    REQUIRE(result.hunks[2].lines[0].leftRanges.empty());
    REQUIRE(result.hunks[2].lines[0].rightRanges.size() == 1);
    const DiffRange& range = result.hunks[2].lines[0].rightRanges[0];
    REQUIRE(range.start == 15);
    REQUIRE(range.length == 6);
}

TEST_CASE("标签排序：槽位计算与高频快速拖动稳定性", "[tab]")
{
    using namespace easypad;

    // 基本落点：拖到中间 / 最前 / 末尾
    REQUIRE(taborder::buildOrder(4, 0, 2) == std::vector<int>{ 1, 2, 0, 3 });
    REQUIRE(taborder::buildOrder(4, 3, 0) == std::vector<int>{ 3, 0, 1, 2 });
    REQUIRE(taborder::buildOrder(1, 0, 0) == std::vector<int>{ 0 });

    // 越过首尾的落点被夹取，保证拖到标签栏外也能得到确定结果
    REQUIRE(taborder::buildOrder(3, 2, 99) == std::vector<int>{ 0, 1, 2 });
    REQUIRE(taborder::buildOrder(3, 0, -5) == std::vector<int>{ 0, 1, 2 });
    REQUIRE(taborder::buildOrder(3, 1, -1) == std::vector<int>{ 1, 0, 2 });

    // 非法的被拖动下标返回空顺序（调用方应视为无操作）
    REQUIRE(taborder::buildOrder(3, -1, 0).empty());
    REQUIRE(taborder::buildOrder(3, 3, 0).empty());
    REQUIRE(taborder::buildOrder(0, 0, 0).empty());

    // 排列校验必须拒绝重复与越界，避免重排下标错乱
    REQUIRE(taborder::isPermutation({ 2, 0, 3, 1 }, 4));
    REQUIRE_FALSE(taborder::isPermutation({ 2, 0, 2, 1 }, 4));
    REQUIRE_FALSE(taborder::isPermutation({ 0, 1, 2 }, 4));
    REQUIRE_FALSE(taborder::isPermutation({ 0, 1, 4, 3 }, 4));
    REQUIRE(taborder::isPermutation({}, 0));
    REQUIRE(taborder::slotOf({ 2, 0, 3, 1 }, 3) == 2);
    REQUIRE(taborder::slotOf({ 2, 0, 3, 1 }, 9) == -1);

    // 高频 / 快速拖动模拟：相邻互换、首尾甩动与随机落点交替 2000 次，
    // 每一步都必须是合法排列，且被拖动标签恰好出现在落点槽位。
    constexpr int kCount = 8;
    std::vector<int> current;
    current.reserve(kCount);
    for (int index = 0; index < kCount; ++index)
    {
        current.push_back(index);
    }

    unsigned seed = 0x12345678u;
    const auto nextRandom = [&seed]()
    {
        seed = seed * 1664525u + 1013904223u;
        return seed;
    };

    for (int step = 0; step < 2000; ++step)
    {
        const int fromSlot = static_cast<int>(nextRandom() % kCount);
        int toSlot = static_cast<int>(nextRandom() % kCount);
        if (step % 3 == 0)
        {
            // 快速小幅拖动：只与相邻槽位互换，最容易触发连续落位
            toSlot = std::min(kCount - 1, std::max(0, fromSlot + ((step & 2) ? 1 : -1)));
        }
        const int draggedDoc = current[static_cast<std::size_t>(fromSlot)];
        const std::vector<int> result = taborder::buildOrder(kCount, draggedDoc, toSlot);
        INFO("step=" << step << " from=" << fromSlot << " to=" << toSlot);
        REQUIRE(taborder::isPermutation(result, kCount));
        REQUIRE(result[static_cast<std::size_t>(std::clamp(toSlot, 0, kCount - 1))] == draggedDoc);
        current = result;
    }

    for (int slot = 0; slot < kCount; ++slot)
    {
        REQUIRE(taborder::slotOf(current, current[static_cast<std::size_t>(slot)]) == slot);
    }
}

TEST_CASE("分屏滚动同步：进度换算、速度与边界", "[scrollsync]")
{
    using namespace easypad::scrollSync;

    const auto nearlyEqual = [](float value, float expected)
    {
        return std::fabs(value - expected) <= 1e-5f;
    };

    // 不同内容长度：编辑区按行、预览区按像素，同一进度映射到各自范围。
    REQUIRE(ratioFromOffset(0.0f, 1000.0f) == 0.0f);
    REQUIRE(nearlyEqual(ratioFromOffset(500.0f, 1000.0f), 0.5f));
    REQUIRE(nearlyEqual(ratioFromOffset(9000.0f, 10000.0f), 0.9f));
    REQUIRE(nearlyEqual(ratioFromOffset(250.0f, 500.0f), 0.5f));
    REQUIRE(nearlyEqual(offsetFromRatio(0.5f, 300.0f), 150.0f));
    REQUIRE(nearlyEqual(offsetFromRatio(0.5f, 12000.0f), 6000.0f));

    // 越界输入统一收敛到 [0, 1]，避免两侧出现负偏移或越过底部。
    REQUIRE(ratioFromOffset(-20.0f, 100.0f) == 0.0f);
    REQUIRE(ratioFromOffset(200.0f, 100.0f) == 1.0f);
    REQUIRE(clampRatio(1.5f) == 1.0f);
    REQUIRE(clampRatio(-0.5f) == 0.0f);
    REQUIRE(nearlyEqual(offsetFromRatio(2.0f, 300.0f), 300.0f));
    REQUIRE(offsetFromRatio(-1.0f, 300.0f) == 0.0f);

    // 不同滚动速度：1/4 格、1 格、3 格，步长固定时进度增量成比例。
    REQUIRE(nearlyEqual(advanceRatio(0.5f, 1.0f, 3.0f, 300.0f), 0.49f));
    REQUIRE(nearlyEqual(advanceRatio(0.5f, 3.0f, 3.0f, 300.0f), 0.47f));
    REQUIRE(nearlyEqual(advanceRatio(0.5f, 0.25f, 3.0f, 300.0f), 0.4975f));
    REQUIRE(nearlyEqual(advanceRatio(0.5f, 1.0f, 3.0f, 1000.0f), 0.497f));

    // 反向滚动（滚轮向上）进度增加。
    REQUIRE(nearlyEqual(advanceRatio(0.5f, -1.0f, 3.0f, 300.0f), 0.51f));

    // 边界：到顶/到底后继续滚动保持不动，两侧因此同步停止。
    REQUIRE(advanceRatio(0.0f, 1.0f, 3.0f, 300.0f) == 0.0f);
    REQUIRE(advanceRatio(1.0f, -1.0f, 3.0f, 300.0f) == 1.0f);
    REQUIRE(advanceRatio(0.99f, -1.0f, 30.0f, 300.0f) == 1.0f);

    // 不可滚动（范围为 0）时保持进度不变；非法数值按边界处理。
    REQUIRE(nearlyEqual(advanceRatio(0.5f, 1.0f, 3.0f, 0.0f), 0.5f));
    REQUIRE(ratioFromOffset(10.0f, 0.0f) == 0.0f);
    REQUIRE(offsetFromRatio(0.5f, 0.0f) == 0.0f);
    REQUIRE(clampRatio(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
}

TEST_CASE("预览滚动锚点：跳过空白/公式占位行且匹配最近可见行", "[scrollsync]")
{
    using namespace easypad::scrollSync;

    // 空白、NBSP 占位行不可作为锚点文本；普通文字才可见。
    REQUIRE_FALSE(hasVisibleAnchorText(L""));
    REQUIRE_FALSE(hasVisibleAnchorText(L" "));
    REQUIRE_FALSE(hasVisibleAnchorText(L"\u00A0 \t"));
    REQUIRE(hasVisibleAnchorText(L"正文段落"));
    REQUIRE(hasVisibleAnchorText(L" \u00A0 公式说明"));

    // 复现点击数学公式时的预览行模型：块级公式占位行在 plainLines 中只是单个空格，
    // 与内联卡片占位行 / 空白行完全相同。
    const std::vector<std::wstring> before = {
        L"数学公式交互验证",
        L"正文段落一",
        L" ",
        L" ",
        L"正文段落二",
        L" ",
    };
    const int topLine = 3;   // 滚轮向上动画停在公式占位行
    const int anchorLine = findAnchorLine(before, topLine);
    REQUIRE(anchorLine == 1);   // 向上取最近可见文本，不取重复空格占位行
    REQUIRE(before[static_cast<std::size_t>(anchorLine)] == L"正文段落一");

    // 点击公式后该占位行被内联卡片占位行替换，紧邻正文行位置不变：
    // 新预览中应命中原锚点行（或其最近同文本行），而不是文档顶部第一处空格。
    const std::vector<std::wstring> after = {
        L"数学公式交互验证",
        L"正文段落一",
        L" ",
        L" ",
        L" ",
        L"正文段落二",
        L" ",
    };
    const int match = findNearestAnchorMatch(after, anchorLine, before[1], 32);
    REQUIRE(match == 1);
    REQUIRE(match != 0);

    // 仅含占位行的文档没有可用文本锚点，不返回任何行（调用方回退到比例恢复）。
    const std::vector<std::wstring> onlyPlaceholders = { L" ", L"\u00A0", L"  " };
    REQUIRE(findAnchorLine(onlyPlaceholders, 1) == -1);
    REQUIRE(findNearestAnchorMatch(after, 4, L" ", 32) == -1);
    REQUIRE(findNearestAnchorMatch(after, 4, L"\u00A0", 32) == -1);

    // 重复可见文本也应选择距离锚点最近的一行，而非最近邻搜索窗口的第一行。
    const std::vector<std::wstring> repeated = {
        L"重复段落", L"其他内容", L"重复段落", L"其他内容",
        L"重复段落", L"其他内容", L"唯一结尾",
    };
    REQUIRE(findNearestAnchorMatch(repeated, 4, L"重复段落", 32) == 4);
    // 等距 2 / 4 时优先下方行（内容新增通常使后续行下移）。
    REQUIRE(findNearestAnchorMatch(repeated, 3, L"重复段落", 1) == 4);
    REQUIRE(findNearestAnchorMatch(repeated, 5, L"重复段落", 1) == 4);

    // 顶行为占位行且文档开头无可见行时，向下取最近可见行；全空列表安全返回 -1。
    const std::vector<std::wstring> leadingPlaceholder = { L" ", L" ", L"标题" };
    REQUIRE(findAnchorLine(leadingPlaceholder, 0) == 2);
    REQUIRE(findAnchorLine({}, 0) == -1);
    REQUIRE(findAnchorLine(leadingPlaceholder, 5) == -1);
}

TEST_CASE("函数列表：常见语言函数提取与边界", "[functionlist]")
{
    using namespace easypad;

    // C++：普通函数、类成员函数、静态修饰函数；控制流与结构体声明不应误报。
    const std::string cpp = R"(#include <vector>

struct Point { int x; int y; };

int add(int a, int b) {
    return a + b;
}

void Point::move(int dx, int dy) {
    if (dx > 0) {
        x += dx;
    }
}

static inline double scale(double v) {
    return v * 2.0;
}
)";
    std::vector<FunctionEntry> funcs = ExtractFunctions(cpp, TextLanguage::CPP);
    REQUIRE(funcs.size() == 3);
    CHECK(funcs[0].name == "add");
    CHECK(funcs[0].line == 4);
    CHECK(funcs[1].name == "move");
    CHECK(funcs[1].line == 8);
    CHECK(funcs[2].name == "scale");
    CHECK(funcs[2].line == 14);

    // Go：方法接收者与普通函数。
    const std::string go = R"(package main

func (s *Server) Start(port int) error {
    return nil
}

func main() {
    fmt.Println("hi")
}
)";
    funcs = ExtractFunctions(go, TextLanguage::GO);
    REQUIRE(funcs.size() == 2);
    CHECK(funcs[0].name == "Start");
    CHECK(funcs[0].line == 2);
    CHECK(funcs[1].name == "main");
    CHECK(funcs[1].line == 6);

    // Python：函数、类方法与 async 函数。
    const std::string py = R"(import os

def load(path):
    return open(path)

class Parser:
    def parse(self, text):
        return text

async def fetch(url):
    pass
)";
    funcs = ExtractFunctions(py, TextLanguage::PYTHON);
    REQUIRE(funcs.size() == 4);
    CHECK(funcs[0].name == "load");
    CHECK(funcs[0].line == 2);
    CHECK(funcs[0].kind == FunctionKind::FUNCTION);
    CHECK(funcs[0].depth == 0);
    CHECK(funcs[1].name == "Parser");
    CHECK(funcs[1].line == 5);
    CHECK(funcs[1].kind == FunctionKind::CLASS);
    CHECK(funcs[1].childCount == 1);
    CHECK(funcs[2].name == "parse");
    CHECK(funcs[2].line == 6);
    CHECK(funcs[2].kind == FunctionKind::METHOD);
    CHECK(funcs[2].depth == 1);
    CHECK(funcs[2].parent == 1);
    CHECK(funcs[3].name == "fetch");
    CHECK(funcs[3].line == 9);
    CHECK(funcs[3].kind == FunctionKind::FUNCTION);
    CHECK(funcs[3].depth == 0);

    // JavaScript：function 声明、箭头函数、导出异步函数与类方法。
    const std::string js = R"(function greet(name) {
  return name;
}

const add = (a, b) => a + b;

export async function fetchData(url) {
  return url;
}

class Api {
  request(path) {
    return path;
  }
}
)";
    funcs = ExtractFunctions(js, TextLanguage::JAVASCRIPT);
    REQUIRE(funcs.size() == 4);
    CHECK(funcs[0].name == "greet");
    CHECK(funcs[0].line == 0);
    CHECK(funcs[1].name == "add");
    CHECK(funcs[1].line == 4);
    CHECK(funcs[2].name == "fetchData");
    CHECK(funcs[2].line == 6);
    CHECK(funcs[3].name == "request");
    CHECK(funcs[3].line == 11);

    // Rust：pub fn 与 impl 内方法。
    const std::string rs = R"(pub fn add(a: i32, b: i32) -> i32 {
    a + b
}

impl Calc {
    fn mul(&self, x: i32) -> i32 {
        x * 2
    }
}
)";
    funcs = ExtractFunctions(rs, TextLanguage::RUST);
    REQUIRE(funcs.size() == 2);
    CHECK(funcs[0].name == "add");
    CHECK(funcs[0].line == 0);
    CHECK(funcs[1].name == "mul");
    CHECK(funcs[1].line == 5);

    // 未知 / 非代码语言与空文本安全返回空列表。
    CHECK(ExtractFunctions("hello world", TextLanguage::PLAIN_TEXT).empty());
    CHECK(ExtractFunctions("", TextLanguage::CPP).empty());
}

TEST_CASE("函数列表：Python 识别完整与信息无缺失", "[functionlist][python]")
{
    using namespace easypad;

    const std::string py = R"PY(# -*- coding: utf-8 -*-
"""模块文档字符串
def fake_in_docstring(x):
    pass
"""

import os
from typing import Optional, Callable

@decorator(arg=1)
def 计算平均值(数据: list[float], *, 权重: dict[str, float] = None) -> float:
    """计算加权平均值"""
    return 0.0

async def fetch_data(
    url: str,
    timeout: float = 5.0,
    headers: dict[str, str] = None,  # 请求头
) -> Optional[bytes]:
    return None

def generic_first[T](items: list[T]) -> T:
    return items[0]

def long_signature(alpha: int, beta: str = "x, y", gamma: tuple[int, int] = (1, 2), delta: list[int] = [1, 2, 3], epsilon: dict[str, int] = {"a": 1, "b": 2}) -> bool:
    return True

class Service:
    @staticmethod
    def create(name: str = "default") -> "Service":
        return Service()

    async   def spaced(self, value: int = 0) -> None:
        pass

def positional(a: int, /, b: str = "hi", *args: float, flag: bool = True, **kwargs: object) -> Callable[[int], str]:
    def nested(x: int) -> int:
        return x
    return nested

def no_params():
    pass
)PY";

    const std::vector<FunctionEntry> funcs = ExtractFunctions(py, TextLanguage::PYTHON);
    REQUIRE(funcs.size() == 10);

    // 1) docstring 中的伪定义不得被识别；Unicode 函数名可识别，参数 / 返回 / 完整定义齐全。
    CHECK(funcs[0].name == "计算平均值");
    CHECK(funcs[0].line == 10);
    CHECK(funcs[0].endLine == 10);
    CHECK(funcs[0].bodyEndLine == 12);
    CHECK(funcs[0].kind == FunctionKind::FUNCTION);
    CHECK(funcs[0].depth == 0);
    CHECK(funcs[0].parent == -1);
    CHECK(funcs[0].childCount == 0);
    CHECK(funcs[0].structured);
    REQUIRE(funcs[0].parameters.size() == 3);
    CHECK(funcs[0].parameters[0].name == "数据");
    CHECK(funcs[0].parameters[0].hasAnnotation);
    CHECK(funcs[0].parameters[0].annotation == "list[float]");
    CHECK_FALSE(funcs[0].parameters[0].hasDefault);
    CHECK(funcs[0].parameters[1].name == "*");
    CHECK_FALSE(funcs[0].parameters[1].hasAnnotation);
    CHECK(funcs[0].parameters[2].name == "权重");
    CHECK(funcs[0].parameters[2].annotation == "dict[str, float]");
    CHECK(funcs[0].parameters[2].hasDefault);
    CHECK(funcs[0].parameters[2].defaultValue == "None");
    CHECK(funcs[0].hasReturnType);
    CHECK(funcs[0].returnType == "float");
    CHECK(funcs[0].signature
        == "def 计算平均值(数据: list[float], *, 权重: dict[str, float] = None) -> float:");

    // 2) 多行 async def：完整定义跨行保留，参数与返回类型解析正确（含行内注释）。
    CHECK(funcs[1].name == "fetch_data");
    CHECK(funcs[1].line == 14);
    CHECK(funcs[1].endLine == 18);
    CHECK(funcs[1].bodyEndLine == 19);
    CHECK(funcs[1].depth == 0);
    CHECK(funcs[1].parent == -1);
    REQUIRE(funcs[1].parameters.size() == 3);
    CHECK(funcs[1].parameters[0].name == "url");
    CHECK(funcs[1].parameters[0].annotation == "str");
    CHECK(funcs[1].parameters[1].name == "timeout");
    CHECK(funcs[1].parameters[1].annotation == "float");
    CHECK(funcs[1].parameters[1].hasDefault);
    CHECK(funcs[1].parameters[1].defaultValue == "5.0");
    CHECK(funcs[1].parameters[2].name == "headers");
    CHECK(funcs[1].parameters[2].annotation == "dict[str, str]");
    CHECK(funcs[1].parameters[2].defaultValue == "None");
    CHECK(funcs[1].returnType == "Optional[bytes]");
    CHECK(funcs[1].signature.find("async def fetch_data(") == 0);
    CHECK(funcs[1].signature.find("timeout: float = 5.0") != std::string::npos);
    CHECK(funcs[1].signature.find(") -> Optional[bytes]:") != std::string::npos);

    // 3) PEP 695 泛型函数：def f[T](...) 可识别。
    CHECK(funcs[2].name == "generic_first");
    CHECK(funcs[2].line == 21);
    REQUIRE(funcs[2].parameters.size() == 1);
    CHECK(funcs[2].parameters[0].name == "items");
    CHECK(funcs[2].parameters[0].annotation == "list[T]");
    CHECK(funcs[2].returnType == "T");

    // 4) 超长单行定义：不截断、不省略；含逗号/括号/字符串/字典的默认值完整保留。
    CHECK(funcs[3].name == "long_signature");
    CHECK(funcs[3].signature.size() > 100);
    CHECK(funcs[3].signature ==
        "def long_signature(alpha: int, beta: str = \"x, y\", gamma: tuple[int, int] = (1, 2), "
        "delta: list[int] = [1, 2, 3], epsilon: dict[str, int] = {\"a\": 1, \"b\": 2}) -> bool:");
    REQUIRE(funcs[3].parameters.size() == 5);
    CHECK(funcs[3].parameters[1].name == "beta");
    CHECK(funcs[3].parameters[1].defaultValue == "\"x, y\"");
    CHECK(funcs[3].parameters[2].name == "gamma");
    CHECK(funcs[3].parameters[2].defaultValue == "(1, 2)");
    CHECK(funcs[3].parameters[3].name == "delta");
    CHECK(funcs[3].parameters[3].defaultValue == "[1, 2, 3]");
    CHECK(funcs[3].parameters[4].name == "epsilon");
    CHECK(funcs[3].parameters[4].defaultValue == "{\"a\": 1, \"b\": 2}");
    CHECK(funcs[3].returnType == "bool");

    // 5) 类容器与类方法 / 静态方法 / 多空白 async def：层级、父级、子节点数与体结束行准确。
    CHECK(funcs[4].name == "Service");
    CHECK(funcs[4].line == 27);
    CHECK(funcs[4].kind == FunctionKind::CLASS);
    CHECK(funcs[4].depth == 0);
    CHECK(funcs[4].parent == -1);
    CHECK(funcs[4].childCount == 2);
    CHECK(funcs[4].bodyEndLine == 33);
    CHECK(funcs[5].name == "create");
    CHECK(funcs[5].line == 29);
    CHECK(funcs[5].kind == FunctionKind::METHOD);
    CHECK(funcs[5].depth == 1);
    CHECK(funcs[5].parent == 4);
    CHECK(funcs[5].bodyEndLine == 30);
    CHECK(funcs[5].hasReturnType);
    CHECK(funcs[5].returnType == "\"Service\"");
    CHECK(funcs[6].name == "spaced");
    CHECK(funcs[6].line == 32);
    CHECK(funcs[6].kind == FunctionKind::METHOD);
    CHECK(funcs[6].depth == 1);
    CHECK(funcs[6].parent == 4);
    CHECK(funcs[6].bodyEndLine == 33);
    REQUIRE(funcs[6].parameters.size() == 2);
    CHECK(funcs[6].parameters[0].name == "self");
    CHECK(funcs[6].parameters[1].name == "value");
    CHECK(funcs[6].parameters[1].defaultValue == "0");
    CHECK(funcs[6].returnType == "None");

    // 6) 位置参数分隔符 /、关键字分隔符 *、*args、**kwargs 与嵌套函数（嵌套函数作为子节点）。
    CHECK(funcs[7].name == "positional");
    CHECK(funcs[7].kind == FunctionKind::FUNCTION);
    CHECK(funcs[7].depth == 0);
    CHECK(funcs[7].childCount == 1);
    CHECK(funcs[7].bodyEndLine == 38);
    REQUIRE(funcs[7].parameters.size() == 6);
    CHECK(funcs[7].parameters[0].name == "a");
    CHECK(funcs[7].parameters[1].name == "/");
    CHECK(funcs[7].parameters[2].name == "b");
    CHECK(funcs[7].parameters[2].defaultValue == "\"hi\"");
    CHECK(funcs[7].parameters[3].name == "*args");
    CHECK(funcs[7].parameters[3].annotation == "float");
    CHECK(funcs[7].parameters[4].name == "flag");
    CHECK(funcs[7].parameters[4].defaultValue == "True");
    CHECK(funcs[7].parameters[5].name == "**kwargs");
    CHECK(funcs[7].parameters[5].annotation == "object");
    CHECK(funcs[7].returnType == "Callable[[int], str]");
    CHECK(funcs[8].name == "nested");
    CHECK(funcs[8].line == 36);
    CHECK(funcs[8].kind == FunctionKind::FUNCTION);
    CHECK(funcs[8].depth == 1);
    CHECK(funcs[8].parent == 7);
    CHECK(funcs[8].returnType == "int");
    CHECK(funcs[8].bodyEndLine == 37);

    // 7) 无参数、无返回标注的函数：结构化信息仍完整（参数为空、未标注返回类型）。
    CHECK(funcs[9].name == "no_params");
    CHECK(funcs[9].line == 40);
    CHECK(funcs[9].structured);
    CHECK(funcs[9].parameters.empty());
    CHECK_FALSE(funcs[9].hasReturnType);
    CHECK(funcs[9].returnType.empty());
    CHECK(funcs[9].signature == "def no_params():");
    CHECK(funcs[9].bodyEndLine == 41);
}

TEST_CASE("函数列表：Python 顶层 / 类方法 / 嵌套函数层级完整且不重复", "[functionlist][python]")
{
    using namespace easypad;

    const std::string py = R"PY(
def top_a():
    pass

class Outer:
    def method_a(self):
        def inner_a():
            pass
        return inner_a

    class Inner:
        def deep(self):
            pass

    @property
    def value(self):
        return 1

def top_b():
    def inner_b():
        pass

async def top_c():
    pass
)PY";
    const std::vector<FunctionEntry> funcs = ExtractFunctions(py, TextLanguage::PYTHON);
    REQUIRE(funcs.size() == 10);

    // 无重复识别：名称 + 行号唯一。
    std::set<std::pair<std::string, int>> seen;
    for (const FunctionEntry& entry : funcs)
    {
        CHECK(seen.insert({ entry.name, entry.line }).second);
    }

    // 顶层函数。
    CHECK(funcs[0].name == "top_a");
    CHECK(funcs[0].line == 1);
    CHECK(funcs[0].kind == FunctionKind::FUNCTION);
    CHECK(funcs[0].depth == 0);
    CHECK(funcs[0].parent == -1);
    CHECK(funcs[0].childCount == 0);
    CHECK(funcs[0].bodyEndLine == 2);

    // 类容器与类方法、嵌套类、嵌套函数。
    CHECK(funcs[1].name == "Outer");
    CHECK(funcs[1].line == 4);
    CHECK(funcs[1].kind == FunctionKind::CLASS);
    CHECK(funcs[1].depth == 0);
    CHECK(funcs[1].childCount == 3);   // method_a / Inner / value
    CHECK(funcs[1].bodyEndLine == 16);

    CHECK(funcs[2].name == "method_a");
    CHECK(funcs[2].line == 5);
    CHECK(funcs[2].kind == FunctionKind::METHOD);
    CHECK(funcs[2].depth == 1);
    CHECK(funcs[2].parent == 1);
    CHECK(funcs[2].childCount == 1);
    CHECK(funcs[2].bodyEndLine == 8);

    CHECK(funcs[3].name == "inner_a");
    CHECK(funcs[3].line == 6);
    CHECK(funcs[3].kind == FunctionKind::FUNCTION);
    CHECK(funcs[3].depth == 2);
    CHECK(funcs[3].parent == 2);
    CHECK(funcs[3].bodyEndLine == 7);

    CHECK(funcs[4].name == "Inner");
    CHECK(funcs[4].line == 10);
    CHECK(funcs[4].kind == FunctionKind::CLASS);
    CHECK(funcs[4].depth == 1);
    CHECK(funcs[4].parent == 1);
    CHECK(funcs[4].childCount == 1);
    CHECK(funcs[4].bodyEndLine == 12);

    CHECK(funcs[5].name == "deep");
    CHECK(funcs[5].line == 11);
    CHECK(funcs[5].kind == FunctionKind::METHOD);
    CHECK(funcs[5].depth == 2);
    CHECK(funcs[5].parent == 4);
    CHECK(funcs[5].bodyEndLine == 12);

    CHECK(funcs[6].name == "value");
    CHECK(funcs[6].line == 15);
    CHECK(funcs[6].kind == FunctionKind::METHOD);
    CHECK(funcs[6].depth == 1);
    CHECK(funcs[6].parent == 1);
    CHECK(funcs[6].bodyEndLine == 16);

    // 顶层函数与嵌套函数。
    CHECK(funcs[7].name == "top_b");
    CHECK(funcs[7].line == 18);
    CHECK(funcs[7].kind == FunctionKind::FUNCTION);
    CHECK(funcs[7].depth == 0);
    CHECK(funcs[7].parent == -1);
    CHECK(funcs[7].childCount == 1);
    CHECK(funcs[7].bodyEndLine == 20);

    CHECK(funcs[8].name == "inner_b");
    CHECK(funcs[8].line == 19);
    CHECK(funcs[8].kind == FunctionKind::FUNCTION);
    CHECK(funcs[8].depth == 1);
    CHECK(funcs[8].parent == 7);
    CHECK(funcs[8].bodyEndLine == 20);

    CHECK(funcs[9].name == "top_c");
    CHECK(funcs[9].line == 22);
    CHECK(funcs[9].kind == FunctionKind::FUNCTION);
    CHECK(funcs[9].depth == 0);
    CHECK(funcs[9].parent == -1);
    CHECK(funcs[9].bodyEndLine == 23);
}

TEST_CASE("打印分页与版式工具", "[print]")
{
    using namespace easypad;

    CHECK(GetPaperDimensionsMm(PrintPaperSize::A4).width == 210.0);
    CHECK(GetPaperDimensionsMm(PrintPaperSize::A4).height == 297.0);
    CHECK(GetPaperDimensionsMm(PrintPaperSize::A5).height == 210.0);
    CHECK(std::wstring(PrintPaperDisplayName(PrintPaperSize::LETTER)).find(L"Letter") != std::wstring::npos);
    CHECK(FormatPageNumberLabel(1, 3) == L"第 1 / 3 页");
    CHECK(FormatPageNumberLabel(1, 0) == L"第 1 / 1 页");

    const auto emptyPages = PaginatePrintItems({}, 100.0);
    REQUIRE(emptyPages.size() == 1u);
    CHECK(emptyPages[0].itemCount == 0u);

    const auto pages = PaginatePrintItems({ 40.0, 40.0, 40.0, 30.0 }, 100.0);
    REQUIRE(pages.size() == 2u);
    CHECK(pages[0].firstItem == 0u);
    CHECK(pages[0].itemCount == 2u);
    CHECK(pages[1].firstItem == 2u);
    CHECK(pages[1].itemCount == 2u);

    const auto tall = PaginatePrintItems({ 10.0, 300.0, 10.0 }, 100.0);
    REQUIRE(tall.size() == 3u);
    CHECK(tall[0].itemCount == 1u);
    CHECK(tall[1].firstItem == 1u);
    CHECK(tall[1].itemCount == 1u);
    CHECK(tall[2].firstItem == 2u);

    const auto exact = PaginatePrintItems({ 50.0, 50.0 }, 100.0);
    REQUIRE(exact.size() == 1u);
    CHECK(exact[0].itemCount == 2u);

    const PrintPageSettings defaults;
    CHECK(defaults.paper == PrintPaperSize::A4);
    CHECK(defaults.headerEnabled);
    CHECK(defaults.pageNumbersEnabled);
    CHECK(defaults.marginLeftMm > 0.0);
}

TEST_CASE("扩展注册中心：校验、去重、能力查询与 JSON 快照", "[extension]")
{
    using namespace easypad;

    ExtensionRegistry& registry = ExtensionRegistry::Instance();
    registry.Clear();
    CHECK(IsValidExtensionId("vendor.math-pack"));
    CHECK(IsValidExtensionId("easypad.core_v2"));
    CHECK_FALSE(IsValidExtensionId(""));
    CHECK_FALSE(IsValidExtensionId("含中文"));
    CHECK_FALSE(IsValidExtensionId("has space"));
    CHECK(IsValidExtensionVersion("1.0.0"));
    CHECK_FALSE(IsValidExtensionVersion("1.0"));
    CHECK_FALSE(IsValidExtensionVersion("v1.0.0"));

    ExtensionDescriptor first;
    first.id = "vendor.math-pack";
    first.name = "数学扩展包";
    first.version = "1.2.0";
    first.description = "扩展块级公式环境";
    first.capabilities = { extension::kCapabilityMarkdownBlock, extension::kCapabilityMarkdownBlock };
    std::string error;
    CHECK(registry.RegisterExtension(first, &error));
    CHECK(first.capabilities.size() == 2);   // 传入副本不受去重影响
    const ExtensionDescriptor* stored = registry.FindExtension("vendor.math-pack");
    REQUIRE(stored != nullptr);
    CHECK(stored->capabilities.size() == 1);
    CHECK_FALSE(registry.RegisterExtension(first, &error));
    CHECK(error.find("已存在") != std::string::npos);

    ExtensionDescriptor invalid = first;
    invalid.id = "bad id";
    CHECK_FALSE(registry.RegisterExtension(invalid, &error));
    invalid.id = "vendor.bad-version";
    invalid.version = "1.0";
    CHECK_FALSE(registry.RegisterExtension(invalid, &error));

    ExtensionDescriptor second;
    second.id = "vendor.export-html";
    second.version = "1.0.0";
    second.capabilities = { extension::kCapabilityExport };
    CHECK(registry.RegisterExtension(second));
    const auto markdownExtensions =
        registry.ExtensionsWithCapability(extension::kCapabilityMarkdownBlock);
    REQUIRE(markdownExtensions.size() == 1);
    CHECK(markdownExtensions[0].id == "vendor.math-pack");
    const auto exports = registry.ExtensionsWithCapability(extension::kCapabilityExport);
    REQUIRE(exports.size() == 1);
    CHECK(exports[0].id == "vendor.export-html");

    CommandDescriptor command{ "vendor.math.insertMatrix", "插入矩阵", "Markdown", "", true };
    CHECK(registry.RegisterCommand(command));
    CHECK_FALSE(registry.RegisterCommand(command));
    REQUIRE(registry.FindCommand("vendor.math.insertMatrix") != nullptr);
    CHECK(registry.Commands().size() == 1);
    const std::string json = registry.ToJson();
    CHECK(json.find("\"schemaVersion\": 1") != std::string::npos);
    CHECK(json.find("vendor.math-pack") != std::string::npos);
    CHECK(json.find("vendor.math.insertMatrix") != std::string::npos);
    CHECK(registry.UnregisterCommand("vendor.math.insertMatrix"));
    CHECK(registry.UnregisterExtension("vendor.math-pack"));
    CHECK(registry.FindExtension("vendor.math-pack") == nullptr);
    registry.Clear();
}

TEST_CASE("观察指标：计数、JSON 导出与原子写盘", "[metrics]")
{
    using namespace easypad;

    ObservationMetrics& metrics = ObservationMetrics::Instance();
    metrics.Reset();
    metrics.RecordAppStart();
    metrics.RecordDocumentOpened();
    metrics.RecordDocumentOpened();
    metrics.RecordDocumentSaved(12.5, true);
    metrics.RecordDocumentSaved(4.0, false);
    metrics.RecordPreviewBuild(8.0);
    metrics.RecordCommand("builtin.file.save");
    metrics.RecordRemoteImageRetry();
    const ObservationSnapshot snapshot = metrics.Snapshot();
    CHECK(snapshot.appStarts == 1);
    CHECK(snapshot.documentsOpened == 2);
    CHECK(snapshot.documentsSaved == 1);
    CHECK(snapshot.saveFailures == 1);
    CHECK(snapshot.previewBuilds == 1);
    CHECK(snapshot.commandsExecuted == 1);
    CHECK(snapshot.remoteImageRetries == 1);
    CHECK(snapshot.totalSaveMs == 12.5);
    CHECK(snapshot.totalPreviewBuildMs == 8.0);
    CHECK(snapshot.lastCommandId == "builtin.file.save");

    const std::filesystem::path output = std::filesystem::temp_directory_path()
        / L"easypad-metrics-test" / L"metrics.json";
    std::error_code ignored;
    std::filesystem::remove_all(output.parent_path(), ignored);
    std::string error;
    REQUIRE(metrics.SaveToFile(output, &error));
    std::ifstream in(output, std::ios::binary);
    const std::string written((std::istreambuf_iterator<char>(in)),
        std::istreambuf_iterator<char>());
    CHECK(written.find("\"documentsSaved\": 1") != std::string::npos);
    CHECK(written.find("builtin.file.save") != std::string::npos);
    CHECK(written.find("AUTO-SAVE") == std::string::npos);   // 不含文档内容
    metrics.Reset();
    CHECK(metrics.Snapshot().appStarts == 0);
    std::filesystem::remove_all(output.parent_path(), ignored);
}

TEST_CASE("Search position follows source ranges and wraps across tabs")
{
    using namespace easypad;
    const std::vector<text::MatchRanges> files = {
        text::findAllMatches("**中文** [中文](url)", "中文", true, false),
        {}, {{3, 6}}
    };
    auto hit = text::locateMatch(files, 0, 0, 0, false);
    CHECK(hit.total == 3);
    CHECK(hit.current == 1);
    const auto first = files[0].front();
    CHECK(text::locateMatch(files, 0, first.first, first.second, false).current == 1);
    CHECK(text::locateMatch(files, 0, first.first, first.second, true).current == 2);
    hit = text::locateMatch(files, 0, 0, files[0].back().second, true);
    CHECK(hit.document == 2);
    CHECK(hit.current == 3);
    CHECK(text::locateMatch(files, 2, 3, 6, true).current == 1);
    CHECK(text::locateMatch(files, 1, 0, 0, false).current == 0);
    CHECK(text::locateMatch({{}}, 0, 0, 0, true).total == 0);
    CHECK(text::locateMatch({{{2, 4}, {6, 8}}}, 0, 2, 2, true).current == 1);
}

TEST_CASE("Live Markdown keeps soft breaks and editable empty lines at physical offsets")
{
    using namespace easypad;
    MarkdownRenderOptions live;
    live.preserveLineBreaks = true;
    for (const auto& eol : { std::string("\n"), std::string("\r\n") })
    {
        const auto source = eol + "甲" + eol + "乙" + eol + eol + eol + "丙" + eol + eol;
        const auto doc = buildMarkdownPreview(source, live);
        REQUIRE(doc.lines.size() == 8);
        std::size_t start = 0;
        for (const auto& line : doc.lines)
        {
            CHECK(line.sourceStart == start);
            if (line.runs.empty()) CHECK(line.sourceEnd == start);
            const auto next = source.find('\n', start);
            start = next == std::string::npos ? source.size() : next + 1;
        }
        const auto compact = buildMarkdownPreview("a" + eol + "b");
        CHECK(compact.lines.size() == 1);
        const auto tail = buildMarkdownPreview("abc" + eol, live);
        REQUIRE(tail.lines.size() == 2);
        CHECK(tail.lines.back().sourceStart == 3 + eol.size());
    }
    CHECK(buildMarkdownPreview("", live).lines.size() == 1);
    CHECK(buildMarkdownPreview("\n\n", live).lines.size() == 3);
    const std::string table = "a\n\n\n| x | y |\n|---|---|\n| a | b |\n\nend";
    const auto model = buildMarkdownPreview(table, live);
    REQUIRE(model.tables.size() == 1);
    CHECK(model.lines.at(model.tables.front().firstLine).style == PreviewLineStyle::TABLE_HEADER);
    const std::string source = "abc\n\nxyz\n\n";
    const auto first = buildMarkdownPreviewChunk(source, 0, 5, live);
    const auto last = buildMarkdownPreviewChunk(source, 5, source.size(), live);
    REQUIRE(first.document.lines.size() == 2);
    REQUIRE(last.document.lines.size() == 3);
    CHECK(last.document.lines.front().sourceStart == 5);
    CHECK(last.document.lines.back().sourceStart == source.size());
}

