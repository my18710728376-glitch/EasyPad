#include "SyntaxHighlight.h"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <unordered_set>

namespace easypad::syntax
{
    namespace
    {
        using Words = std::vector<std::string>;

        void AppendUnique(Words& target, const Words& source)
        {
            std::unordered_set<std::string> seen(target.begin(), target.end());
            for (const std::string& word : source)
            {
                if (!word.empty() && seen.insert(word).second)
                {
                    target.push_back(word);
                }
            }
        }

        Words ParseWords(const char* text)
        {
            Words words;
            if (text == nullptr)
            {
                return words;
            }
            std::unordered_set<std::string> seen;
            std::string current;
            const auto flush = [&]()
            {
                if (!current.empty() && seen.insert(current).second)
                {
                    words.push_back(current);
                }
                current.clear();
            };
            for (const unsigned char ch : std::string_view(text))
            {
                if (std::isspace(ch) != 0)
                {
                    flush();
                    continue;
                }
                current.push_back(static_cast<char>(ch));
            }
            flush();
            return words;
        }

        const std::vector<LanguageDefinition> kLanguages = {
            { TextLanguage::PLAIN_TEXT, "plain_text", "纯文本", ".txt", "null",
                { ".txt", ".log", ".csv" }, {} },
            { TextLanguage::MARKDOWN, "markdown", "Markdown", ".md", "markdown",
                { ".md", ".markdown", ".mdown", ".mkd" }, {} },
            { TextLanguage::JSON, "json", "JSON", ".json", "json", { ".json" }, {} },
            { TextLanguage::YAML, "yaml", "YAML", ".yaml", "yaml", { ".yaml", ".yml" }, {} },
            { TextLanguage::CPP, "cpp", "C++", ".cpp", "cpp",
                { ".cpp", ".cc", ".cxx", ".h", ".hh", ".hpp", ".hxx" }, {} },
            { TextLanguage::PYTHON, "python", "Python", ".py", "python", { ".py", ".pyw" }, {} },
            { TextLanguage::JAVA, "java", "Java", ".java", "cpp", { ".java" }, {} },
            { TextLanguage::JAVASCRIPT, "javascript", "JavaScript", ".js", "cpp",
                { ".js", ".mjs", ".cjs", ".jsx" }, {} },
            { TextLanguage::C, "c", "C", ".c", "cpp", { ".c" }, {} },
            { TextLanguage::CSHARP, "csharp", "C#", ".cs", "cil", { ".cs" }, {} },
            { TextLanguage::TYPESCRIPT, "typescript", "TypeScript", ".ts", "cpp",
                { ".ts", ".tsx", ".mts", ".cts" }, {} },
            { TextLanguage::RUBY, "ruby", "Ruby", ".rb", "ruby",
                { ".rb", ".rake", ".gemspec" }, { "gemfile", "rakefile" } },
            { TextLanguage::PERL, "perl", "Perl", ".pl", "perl", { ".pl", ".pm", ".t" }, {} },
            { TextLanguage::PHP, "php", "PHP", ".php", "phpscript",
                { ".php", ".phtml", ".php3", ".php4", ".php5", ".phps" }, {} },
            // Lexilla has no dedicated Go lexer in this build; the C++ lexer
            // still provides the closest comment/string/number treatment.
            { TextLanguage::GO, "go", "Go", ".go", "cpp", { ".go" }, {} },
            { TextLanguage::RUST, "rust", "Rust", ".rs", "rust", { ".rs" }, {} },
            { TextLanguage::SWIFT, "swift", "Swift", ".swift", "cpp", { ".swift" }, {} },
            { TextLanguage::KOTLIN, "kotlin", "Kotlin", ".kt", "cpp", { ".kt", ".kts" }, {} },
            { TextLanguage::OBJECTIVE_C, "objective_c", "Objective-C", ".m", "cpp",
                { ".m", ".mm" }, {} },
            { TextLanguage::PASCAL_LANG, "pascal", "Pascal", ".pas", "pascal",
                { ".pas", ".pp", ".dpr", ".lpr" }, {} },
            { TextLanguage::D, "d", "D", ".d", "d", { ".d", ".di" }, {} },
            { TextLanguage::VB, "vb", "Visual Basic", ".vb", "vb",
                { ".vb", ".bas", ".frm", ".cls" }, {} },
            { TextLanguage::VBSCRIPT, "vbscript", "VBScript", ".vbs", "vbscript",
                { ".vbs", ".vbe", ".wsf" }, {} },
            { TextLanguage::ASP, "asp", "ASP", ".asp", "hypertext", { ".asp", ".asa" }, {} },
            { TextLanguage::JSP, "jsp", "JSP", ".jsp", "hypertext", { ".jsp", ".jspx" }, {} },
            { TextLanguage::HTML, "html", "HTML", ".html", "hypertext",
                { ".html", ".htm", ".shtml", ".xhtml" }, {} },
            { TextLanguage::CSS, "css", "CSS", ".css", "css", { ".css" }, {} },
            { TextLanguage::SCSS, "scss", "SCSS", ".scss", "css", { ".scss", ".sass" }, {} },
            { TextLanguage::XML, "xml", "XML", ".xml", "xml",
                { ".xml", ".xsl", ".xslt", ".svg", ".plist", ".csproj", ".vcxproj" }, {} },
            { TextLanguage::JSON5, "json5", "JSON5", ".json5", "json", { ".json5" }, {} },
            { TextLanguage::BATCH, "batch", "Batch", ".bat", "batch", { ".bat", ".cmd" }, {} },
            { TextLanguage::POWERSHELL, "powershell", "PowerShell", ".ps1", "powershell",
                { ".ps1", ".psm1", ".psd1" }, {} },
            { TextLanguage::SHELL, "shell", "Unix Shell", ".sh", "bash",
                { ".sh", ".bash", ".zsh", ".ksh" }, {} },
            { TextLanguage::AUTOIT, "autoit", "AutoIt", ".au3", "au3", { ".au3" }, {} },
            { TextLanguage::NSIS, "nsis", "NSIS", ".nsi", "nsis", { ".nsi", ".nsh" }, {} },
            { TextLanguage::INI, "ini", "INI", ".ini", "props", { ".ini", ".cfg", ".conf" }, {} },
            { TextLanguage::PROPERTIES, "properties", "Properties", ".properties", "props",
                { ".properties", ".props" }, {} },
            { TextLanguage::MAKEFILE, "makefile", "Makefile", ".mk", "makefile",
                { ".mk", ".make" }, { "makefile", "gnumakefile" } },
            { TextLanguage::CMAKE, "cmake", "CMake", ".cmake", "cmake",
                { ".cmake" }, { "cmakelists.txt" } },
            { TextLanguage::SQL, "sql", "SQL", ".sql", "sql", { ".sql" }, {} },
            { TextLanguage::MSSQL, "mssql", "MSSQL", ".mssql", "mssql",
                { ".mssql", ".ms-sql" }, {} },
        };

        struct RuleText
        {
            const char* id;
            const char* keywords;
            const char* types;
            const char* controlFlow;
        };

        const std::vector<RuleText>& RuleTexts()
        {
            static const std::vector<RuleText> rules = {
                { "cpp",
                    "alignas alignof auto class concept const const_cast consteval constexpr constinit "
                    "decltype delete dynamic_cast enum explicit export extern friend import inline "
                    "module mutable namespace new noexcept operator override final private protected "
                    "public register reinterpret_cast requires sizeof static static_assert static_cast "
                    "struct template this thread_local typedef typeid typename using virtual volatile "
                    "true false nullptr",
                    "void bool char char8_t char16_t char32_t wchar_t signed unsigned short int long "
                    "float double size_t ptrdiff_t int8_t int16_t int32_t int64_t uint8_t uint16_t "
                    "uint32_t uint64_t std string wstring vector map unordered_map set unordered_set "
                    "array pair tuple optional variant unique_ptr shared_ptr weak_ptr",
                    "if else switch case default for while do break continue return goto try catch "
                    "throw co_await co_return co_yield" },
                { "c",
                    "auto const extern inline register restrict sizeof static struct typedef union "
                    "volatile _Bool _Complex _Imaginary",
                    "void char short int long float double signed unsigned size_t ptrdiff_t int8_t "
                    "int16_t int32_t int64_t uint8_t uint16_t uint32_t uint64_t FILE bool true false NULL",
                    "if else switch case default for while do break continue return goto" },
                { "csharp",
                    "abstract as base class const delegate enum event explicit extern fixed implicit in "
                    "interface internal lock namespace new operator out override params private "
                    "protected public readonly ref sealed sizeof stackalloc static struct this typeof "
                    "unchecked unsafe using virtual volatile true false null var record init with "
                    "async await partial when nameof",
                    "bool byte char decimal double dynamic float int long object sbyte short string "
                    "uint ulong ushort void Task List Dictionary IEnumerable Exception",
                    "break case catch continue default do else finally for foreach goto if return "
                    "switch throw try while yield" },
                { "java",
                    "abstract assert class const enum extends final implements import interface native "
                    "new package private protected public static strictfp super synchronized this "
                    "transient volatile true false null record sealed permits var",
                    "boolean byte char short int long float double void String Object Integer Long "
                    "Double Boolean Character Byte Short Float List ArrayList LinkedList Map HashMap "
                    "LinkedHashMap Set HashSet Optional Stream Collectors Exception RuntimeException "
                    "IOException IllegalArgumentException NullPointerException",
                    "if else switch case default for while do break continue return try catch finally "
                    "throw throws" },
                { "javascript",
                    "async await class const debugger delete export extends from function import in "
                    "let new of static super this typeof var void with yield true false null undefined "
                    "NaN Infinity",
                    "Array Object String Number Boolean Symbol BigInt Function Promise Map Set WeakMap "
                    "WeakSet Date RegExp Error TypeError RangeError SyntaxError JSON Math console window "
                    "document globalThis Intl",
                    "if else switch case default for while do break continue return throw try catch finally" },
                { "typescript",
                    "abstract as asserts async await class const declare debugger delete export extends "
                    "from function implements import in infer interface is keyof let namespace new of "
                    "override private protected public readonly satisfies static super this type typeof "
                    "var void with yield true false null undefined NaN Infinity",
                    "any bigint boolean never number object string symbol unknown void Array Object "
                    "String Number Boolean Function Promise Map Set WeakMap WeakSet Date RegExp Error "
                    "Record Partial Pick Omit Readonly Required",
                    "if else switch case default for while do break continue return throw try catch finally" },
                { "python",
                    "and as async await class def del global in is lambda nonlocal not or pass True "
                    "False None self cls",
                    "int float complex bool str bytes bytearray list tuple dict set frozenset object "
                    "range enumerate zip map filter len print open super property staticmethod "
                    "classmethod isinstance issubclass type id sum min max any all sorted reversed iter "
                    "next Exception ValueError TypeError RuntimeError KeyError IndexError",
                    "if elif else for while break continue return try except finally raise with assert "
                    "yield match case" },
                { "ruby",
                    "alias and class defined def end ensure module next not or redo rescue retry self "
                    "super then undef unless until when yield include extend require attr_accessor "
                    "attr_reader attr_writer",
                    "Array Hash String Integer Float Symbol Range Proc Regexp Time File IO Object Class "
                    "Module Exception StandardError",
                    "if elsif else unless while until for in case break redo retry next return raise "
                    "begin rescue ensure" },
                { "perl",
                    "my our local state sub package use require no strict warnings bless ref",
                    "scalar array hash key value $ _ @ %",
                    "if elsif else unless while until for foreach next last redo return die warn eval" },
                { "php",
                    "abstract and array as callable class clone const declare echo else elseif empty enum "
                    "eval exit extends final finally fn function global implements include include_once "
                    "instanceof interface isset list namespace new or print private protected public "
                    "readonly require require_once static trait use var xor",
                    "bool int float string array object mixed void never iterable callable self parent "
                    "Throwable Exception",
                    "if else elseif endif for foreach endforeach while endwhile do switch case endswitch "
                    "break continue return try catch finally throw match" },
                { "go",
                    "chan const func import interface map package struct type var",
                    "bool byte complex64 complex128 error float32 float64 int int8 int16 int32 int64 "
                    "rune string uint uint8 uint16 uint32 uint64 uintptr any",
                    "break case continue default defer else fallthrough for go goto if range return "
                    "select switch" },
                { "rust",
                    "as async await const crate dyn extern fn impl let mod move mut pub ref self Self "
                    "static struct super trait type unsafe use where",
                    "bool char str i8 i16 i32 i64 i128 isize u8 u16 u32 u64 u128 usize f32 f64 String "
                    "Vec Option Result Box Rc Arc HashMap HashSet",
                    "break continue else for if loop match return while yield" },
                { "swift",
                    "associatedtype class deinit enum extension fileprivate func import init inout "
                    "internal let open operator private protocol public rethrows static struct subscript "
                    "typealias var",
                    "Bool Int UInt Int8 Int16 Int32 Int64 UInt8 UInt16 UInt32 UInt64 Float Double "
                    "String Character Array Dictionary Set Optional Result Error",
                    "break case catch continue default defer do else fallthrough for guard if in repeat "
                    "return switch throw try where while" },
                { "kotlin",
                    "annotation as by class companion const constructor crossinline data delegate dynamic "
                    "enum expect actual field file fun get import init inline inner interface internal "
                    "lateinit noinline object open operator out override package param private property "
                    "protected public receiver reified sealed set super suspend tailrec this typealias "
                    "typeof val value var vararg where",
                    "Boolean Byte Char Short Int Long Float Double String Any Unit Nothing Array List "
                    "MutableList Map MutableMap Set MutableSet Pair Triple Sequence Flow",
                    "break continue do else for if in is return when while try catch finally throw" },
                { "objective_c",
                    "@interface @implementation @end @protocol @class @selector @property @synthesize "
                    "@dynamic @autoreleasepool @try @catch @finally @throw @synchronized @encode @defs "
                    "@compatibility_alias @nil nil Nil YES NO",
                    "void bool char short int long float double unsigned signed size_t id Class SEL BOOL "
                    "NSInteger NSUInteger CGFloat NSString NSArray NSDictionary NSObject NSError NSNumber",
                    "if else switch case default for while do break continue return goto try catch throw" },
                { "pascal",
                    "and array asm const constructor destructor div file function implementation in "
                    "inherited inline interface label mod nil not object of operator or packed procedure "
                    "program property record resourcestring set shl shr string type unit uses var xor",
                    "Integer Cardinal ShortInt SmallInt LongInt Int64 Byte Word LongWord DWord Boolean "
                    "ByteBool WordBool LongBool Char WideChar AnsiChar Single Double Extended Currency Pointer",
                    "begin end if then else case of for to downto while do repeat until goto" },
                { "d",
                    "abstract alias align asm assert auto body cast class const debug delegate deprecated "
                    "enum export extern final function immutable import in interface invariant is lazy "
                    "macro mixin module new nothrow null out override package pragma private protected "
                    "public pure ref scope shared static struct super synchronized template this typeid "
                    "typeof union unittest version volatile __gshared __traits",
                    "bool byte ubyte short ushort int uint long ulong float double real char wchar dchar "
                    "string wstring dstring size_t ptrdiff_t",
                    "break case continue default do else for foreach foreach_reverse goto if return switch "
                    "try catch finally throw while with" },
                { "vb",
                    "And As Boolean ByRef Byte ByVal Call Case Catch CBool CByte CChar CDate CDbl CDec CInt "
                    "CLng CObj Const CShort CSng CStr CType Date Decimal Declare Default Delegate Dim "
                    "DirectCast Double Each Else ElseIf End Enum Erase Error Event Exit False Finally For "
                    "Friend Function Get GetType Global GoSub GoTo Handles If Implements Imports In Inherits "
                    "Integer Interface Is Let Like Long Loop Me Mod Module MustInherit MustOverride MyBase "
                    "MyClass Namespace New Next Not Nothing NotInheritable NotOverridable Object Of On "
                    "Operator Option Optional Or Overloads Overridable Overrides ParamArray Partial Private "
                    "Property Protected Public RaiseEvent ReDim REM RemoveHandler Resume Return SByte Select "
                    "Set Shadows Shared Short Single Static Step Stop String Structure Sub SyncLock Then "
                    "Throw To True Try TryCast TypeOf UInteger ULong UShort Using Variant Wend When While "
                    "With WithEvents WriteOnly Xor",
                    "Boolean Byte Char Date Decimal Double Integer Long Object SByte Short Single String "
                    "UInteger ULong UShort",
                    "If Then Else ElseIf End Select Case For Next While Wend Do Loop Exit Return Try Catch "
                    "Finally Throw" },
                { "vbscript",
                    "And Call Case Class Const Dim Do Each Else ElseIf Empty End Eqv Erase Event Exit False "
                    "For Function Get If Imp In Is Let Loop Me Mod New Next Not Nothing Null On Option Or "
                    "Private Property Public RaiseEvent ReDim REM Select Set Sub Then To True TypeName "
                    "Until Variant Wend While With Xor",
                    "Boolean Byte Integer Long Single Double Date String Object Currency",
                    "If Then Else ElseIf End Select Case For Each Next Do While Until Loop Exit Sub Function "
                    "Return" },
                { "html",
                    "html head title base link meta style script noscript body header footer main nav "
                    "section article aside h1 h2 h3 h4 h5 h6 p div span a img ul ol li dl dt dd table "
                    "thead tbody tfoot tr th td form input button select option textarea label fieldset "
                    "legend details summary dialog canvas svg video audio source iframe br hr strong em b "
                    "i u small code pre blockquote class id href src alt title type name value placeholder "
                    "disabled checked selected multiple required readonly hidden style rel target action "
                    "method for",
                    "",
                    "" },
                { "css",
                    "color background background-color display position top right bottom left width height "
                    "max-width min-width max-height min-height margin padding border border-radius font "
                    "font-family font-size font-weight line-height text-align flex flex-direction "
                    "justify-content align-items gap grid grid-template-columns grid-template-rows "
                    "box-sizing overflow z-index opacity transform transition animation content cursor "
                    "visibility white-space",
                    "",
                    "" },
                { "json",
                    "true false null",
                    "",
                    "" },
                { "json5",
                    "true false null Infinity NaN",
                    "",
                    "" },
                { "yaml",
                    "true false null yes no on off ~",
                    "",
                    "" },
                { "batch",
                    "echo set if else for in do goto call exit rem setlocal endlocal shift pause title cd "
                    "dir copy del move mkdir rmdir type find findstr start timeout cls ver",
                    "",
                    "if else for do goto call exit" },
                { "powershell",
                    "begin process end if else elseif switch foreach for while do until try catch finally "
                    "throw trap function filter param return break continue class enum using namespace",
                    "string int long bool byte char decimal double float object hashtable array "
                    "pscustomobject",
                    "if else elseif switch foreach for while do until try catch finally throw return break "
                    "continue" },
                { "shell",
                    "if then else elif fi for in do done while until case esac function time select break "
                    "continue return exit export local readonly declare unset shift",
                    "echo cd pwd ls cat grep sed awk find test true false read printf",
                    "if then else elif fi for while until case esac break continue return exit" },
                { "autoit",
                    "If Then Else ElseIf EndIf For To Next Step While WEnd Do Until Switch Case EndSwitch "
                    "Func EndFunc Return Local Global Dim Const Static ReDim ByRef Volatile Enum EndEnum",
                    "String Int Float Bool Array Object Ptr HWnd Binary",
                    "If Then Else ElseIf EndIf For To Next Step While WEnd Do Until Switch Case EndSwitch "
                    "Return" },
                { "nsis",
                    "Section SectionEnd SectionGroup SectionGroupEnd Function FunctionEnd Macro MacroEnd "
                    "If IfEnd IfFileExists IfErrors IfSilent SetOutPath File WriteRegStr ReadRegStr Exec "
                    "ExecWait ShellExecute MessageBox StrCpy StrLen IntOp InstallDir Name OutFile "
                    "RequestExecutionLevel",
                    "",
                    "If IfEnd IfFileExists IfErrors IfSilent" },
                { "makefile",
                    "include define endef ifeq ifneq ifdef ifndef else endif export override unexport PHONY "
                    "PRIVATE ALL wildcard patsubst subst strip findstring filter sort word words firstword "
                    "lastword dir notdir suffix basename addsuffix addprefix join realpath abspath shell "
                    "error warning info foreach call eval origin flavor value",
                    "",
                    "ifeq ifneq ifdef ifndef else endif" },
                { "cmake",
                    "cmake_minimum_required project add_executable add_library target_link_libraries "
                    "target_include_directories target_compile_definitions target_compile_options set "
                    "unset list if elseif else endif foreach endforeach while endwhile function endfunction "
                    "macro endmacro include find_package find_library find_program option message install "
                    "return",
                    "STATUS REQUIRED PRIVATE PUBLIC INTERFACE SHARED STATIC MODULE VERSION LANGUAGES "
                    "WIN32 UNIX APPLE MSVC GNU CXX_STANDARD CXX_STANDARD_REQUIRED CXX_EXTENSIONS "
                    "DEBUG RELEASE CONFIGURATIONS DESTINATION COMPONENT",
                    "if elseif else endif foreach endforeach while endwhile function endfunction macro "
                    "endmacro return" },
                { "sql",
                    "select from where insert into update delete create table alter drop index view join "
                    "inner left right full outer on group by order having union all distinct as and or not "
                    "null is in like between exists case when then else end limit offset primary key foreign "
                    "references default unique check constraint values set begin commit rollback transaction "
                    "database schema",
                    "int integer bigint smallint tinyint decimal numeric float real double char varchar "
                    "nvarchar text date time datetime timestamp boolean bit blob",
                    "begin end if else while for return" },
                { "mssql",
                    "select from where insert into update delete create table alter drop index view join "
                    "inner left right full outer on group by order having union all distinct as and or not "
                    "null is in like between exists case when then else end top identity go declare exec "
                    "execute procedure trigger output merge pivot primary key foreign references default "
                    "unique check constraint values set begin commit rollback transaction database schema",
                    "int integer bigint smallint tinyint decimal numeric float real double char varchar "
                    "nvarchar text date time datetime datetime2 smalldatetime bit money smallmoney binary "
                    "varbinary uniqueidentifier xml",
                    "begin end if else while for return" },
            };
            return rules;
        }

        const RuleText* FindRuleText(TextLanguage language)
        {
            const char* id = LanguageId(language);
            if (id == nullptr || *id == '\0')
            {
                return nullptr;
            }
            for (const RuleText& rule : RuleTexts())
            {
                if (std::string_view(rule.id) == id)
                {
                    return &rule;
                }
            }
            return nullptr;
        }
    }

    const std::vector<LanguageDefinition>& Languages()
    {
        return kLanguages;
    }

    const LanguageDefinition* FindLanguage(TextLanguage language)
    {
        for (const LanguageDefinition& definition : kLanguages)
        {
            if (definition.language == language)
            {
                return &definition;
            }
        }
        return nullptr;
    }

    bool IsCodeLanguage(TextLanguage language)
    {
        return language != TextLanguage::PLAIN_TEXT && language != TextLanguage::MARKDOWN;
    }

    std::vector<TextLanguage> CodeLanguages()
    {
        std::vector<TextLanguage> result;
        for (const LanguageDefinition& definition : kLanguages)
        {
            if (FindRuleText(definition.language) != nullptr)
            {
                result.push_back(definition.language);
            }
        }
        return result;
    }

    const char* LanguageId(TextLanguage language)
    {
        const LanguageDefinition* definition = FindLanguage(language);
        return definition != nullptr ? definition->id : "";
    }

    std::optional<TextLanguage> ParseLanguageId(const std::string& id)
    {
        for (const LanguageDefinition& definition : kLanguages)
        {
            if (id == definition.id)
            {
                return definition.language;
            }
        }
        return std::nullopt;
    }

    SyntaxRuleSet BuiltinRules(TextLanguage language)
    {
        const RuleText* rule = FindRuleText(language);
        if (rule == nullptr)
        {
            return {};
        }
        return { ParseWords(rule->keywords), ParseWords(rule->types),
            ParseWords(rule->controlFlow) };
    }

    SyntaxRuleSet MergeRules(TextLanguage language, const SyntaxRuleOverrides& overrides)
    {
        SyntaxRuleSet rules = BuiltinRules(language);
        AppendUnique(rules.keywords, overrides.keywords);
        AppendUnique(rules.types, overrides.types);
        AppendUnique(rules.controlFlow, overrides.controlFlow);
        return rules;
    }

    std::vector<std::string> SplitKeywordInput(const std::string& text)
    {
        Words result;
        std::unordered_set<std::string> seen;
        std::string current;
        const auto flush = [&]()
        {
            if (!current.empty() && seen.insert(current).second)
            {
                result.push_back(current);
            }
            current.clear();
        };
        for (const unsigned char ch : text)
        {
            if (std::isspace(ch) != 0 || ch == ',' || ch == ';')
            {
                flush();
                continue;
            }
            current.push_back(static_cast<char>(ch));
        }
        flush();
        return result;
    }

    std::string JoinKeywordList(const std::vector<std::string>& words)
    {
        std::string result;
        for (const std::string& word : words)
        {
            if (word.empty())
            {
                continue;
            }
            if (!result.empty())
            {
                result.push_back(' ');
            }
            result += word;
        }
        return result;
    }

    std::string JoinWordList(const std::vector<std::string>& words)
    {
        return JoinKeywordList(words);
    }

    int ClampCodeFontSize(int size)
    {
        return std::clamp(size, 9, 32);
    }

    bool UseTabs(TextLanguage language)
    {
        // Go 社区规范（gofmt）使用 Tab 缩进。
        return language == TextLanguage::GO;
    }

    int IndentWidth(TextLanguage language)
    {
        switch (language)
        {
        case TextLanguage::JAVASCRIPT:
        case TextLanguage::TYPESCRIPT:
        case TextLanguage::JSON:
        case TextLanguage::JSON5:
        case TextLanguage::YAML:
        case TextLanguage::HTML:
        case TextLanguage::CSS:
        case TextLanguage::SCSS:
        case TextLanguage::XML:
        case TextLanguage::MARKDOWN:
        case TextLanguage::PLAIN_TEXT:
            return 2;
        default:
            break;
        }
        return IsCodeLanguage(language) ? 4 : 2;
    }
}
