#include "EditorThemes.h"

namespace easypad
{
    namespace
    {
        constexpr int Rgb(int red, int green, int blue)
        {
            return red | (green << 8) | (blue << 16);
        }

        EditorPalette MakeLightPalette()
        {
            EditorPalette palette;
            palette.isDark = false;
            palette.background = Rgb(255, 255, 255);
            palette.foreground = Rgb(38, 59, 80);          // #263B50 文字深蓝灰
            palette.gutterBackground = Rgb(247, 251, 252);
            palette.gutterForeground = Rgb(154, 178, 194);
            palette.caret = Rgb(24, 189, 179);             // #18BDB3 薄荷青
            palette.currentLine = Rgb(234, 248, 249);
            palette.selection = Rgb(185, 236, 231);
            palette.comment = Rgb(143, 166, 183);
            palette.keyword = Rgb(14, 156, 147);
            palette.property = Rgb(47, 127, 209);
            palette.string = Rgb(18, 165, 148);
            palette.number = Rgb(224, 138, 0);
            palette.op = Rgb(92, 116, 136);
            palette.error = Rgb(229, 72, 77);
            palette.link = Rgb(24, 189, 179);
            palette.heading = Rgb(15, 167, 157);
            palette.code = Rgb(91, 124, 153);
            palette.marker = Rgb(154, 178, 194);
            palette.whitespace = Rgb(199, 219, 229);
            return palette;
        }

        EditorPalette MakeDarkPalette()
        {
            EditorPalette palette;
            palette.isDark = true;
            palette.background = Rgb(30, 30, 30);
            palette.foreground = Rgb(212, 212, 212);
            palette.gutterBackground = Rgb(37, 37, 38);
            palette.gutterForeground = Rgb(133, 133, 133);
            palette.caret = Rgb(174, 175, 173);
            palette.currentLine = Rgb(42, 45, 46);
            palette.selection = Rgb(47, 95, 148);
            palette.comment = Rgb(106, 153, 85);
            palette.keyword = Rgb(86, 156, 214);
            palette.property = Rgb(156, 220, 254);
            palette.string = Rgb(206, 145, 120);
            palette.number = Rgb(181, 206, 168);
            palette.op = Rgb(212, 212, 212);
            palette.error = Rgb(244, 71, 71);
            palette.link = Rgb(78, 201, 176);
            palette.heading = Rgb(86, 156, 214);
            palette.code = Rgb(206, 145, 120);
            palette.marker = Rgb(128, 128, 128);
            palette.whitespace = Rgb(110, 110, 110);
            return palette;
        }

        EditorPalette MakeSolarizedLightPalette()
        {
            EditorPalette palette;
            palette.isDark = false;
            palette.background = Rgb(253, 246, 227);
            palette.foreground = Rgb(101, 123, 131);
            palette.gutterBackground = Rgb(238, 232, 213);
            palette.gutterForeground = Rgb(147, 161, 161);
            palette.caret = Rgb(88, 110, 117);
            palette.currentLine = Rgb(247, 240, 221);
            palette.selection = Rgb(179, 211, 224);
            palette.comment = Rgb(147, 161, 161);
            palette.keyword = Rgb(133, 153, 0);
            palette.property = Rgb(38, 139, 210);
            palette.string = Rgb(42, 161, 152);
            palette.number = Rgb(211, 54, 130);
            palette.op = Rgb(101, 123, 131);
            palette.error = Rgb(220, 50, 47);
            palette.link = Rgb(38, 139, 210);
            palette.heading = Rgb(38, 139, 210);
            palette.code = Rgb(108, 113, 196);
            palette.marker = Rgb(147, 161, 161);
            palette.whitespace = Rgb(201, 194, 174);
            return palette;
        }

        EditorPalette MakeSolarizedDarkPalette()
        {
            EditorPalette palette;
            palette.isDark = true;
            palette.background = Rgb(0, 43, 54);
            palette.foreground = Rgb(131, 148, 150);
            palette.gutterBackground = Rgb(7, 54, 66);
            palette.gutterForeground = Rgb(88, 110, 117);
            palette.caret = Rgb(147, 161, 161);
            palette.currentLine = Rgb(7, 54, 66);
            palette.selection = Rgb(47, 102, 120);
            palette.comment = Rgb(88, 110, 117);
            palette.keyword = Rgb(133, 153, 0);
            palette.property = Rgb(38, 139, 210);
            palette.string = Rgb(42, 161, 152);
            palette.number = Rgb(211, 54, 130);
            palette.op = Rgb(147, 161, 161);
            palette.error = Rgb(220, 50, 47);
            palette.link = Rgb(38, 139, 210);
            palette.heading = Rgb(38, 139, 210);
            palette.code = Rgb(181, 137, 0);
            palette.marker = Rgb(88, 110, 117);
            palette.whitespace = Rgb(76, 101, 112);
            return palette;
        }

        EditorPalette MakeOneDarkPalette()
        {
            EditorPalette palette;
            palette.isDark = true;
            palette.background = Rgb(40, 44, 52);
            palette.foreground = Rgb(171, 178, 191);
            palette.gutterBackground = Rgb(33, 37, 43);
            palette.gutterForeground = Rgb(99, 109, 131);
            palette.caret = Rgb(82, 139, 255);
            palette.currentLine = Rgb(44, 49, 58);
            palette.selection = Rgb(70, 104, 143);
            palette.comment = Rgb(92, 99, 112);
            palette.keyword = Rgb(198, 120, 221);
            palette.property = Rgb(224, 108, 117);
            palette.string = Rgb(152, 195, 121);
            palette.number = Rgb(209, 154, 102);
            palette.op = Rgb(86, 182, 194);
            palette.error = Rgb(224, 108, 117);
            palette.link = Rgb(97, 175, 239);
            palette.heading = Rgb(97, 175, 239);
            palette.code = Rgb(152, 195, 121);
            palette.marker = Rgb(92, 99, 112);
            palette.whitespace = Rgb(95, 103, 117);
            return palette;
        }

        EditorPalette MakeMonokaiPalette()
        {
            EditorPalette palette;
            palette.isDark = true;
            palette.background = Rgb(39, 40, 34);
            palette.foreground = Rgb(248, 248, 242);
            palette.gutterBackground = Rgb(30, 31, 28);
            palette.gutterForeground = Rgb(144, 144, 138);
            palette.caret = Rgb(248, 248, 240);
            palette.currentLine = Rgb(62, 61, 50);
            palette.selection = Rgb(108, 106, 82);
            palette.comment = Rgb(117, 113, 94);
            palette.keyword = Rgb(249, 38, 114);
            palette.property = Rgb(102, 217, 239);
            palette.string = Rgb(230, 219, 116);
            palette.number = Rgb(174, 129, 255);
            palette.op = Rgb(249, 38, 114);
            palette.error = Rgb(249, 38, 114);
            palette.link = Rgb(102, 217, 239);
            palette.heading = Rgb(166, 226, 46);
            palette.code = Rgb(230, 219, 116);
            palette.marker = Rgb(117, 113, 94);
            palette.whitespace = Rgb(107, 106, 92);
            return palette;
        }

        const EditorPalette& PaletteFor(EditorThemeId id)
        {
            static const EditorPalette light = MakeLightPalette();
            static const EditorPalette dark = MakeDarkPalette();
            static const EditorPalette solarizedLight = MakeSolarizedLightPalette();
            static const EditorPalette solarizedDark = MakeSolarizedDarkPalette();
            static const EditorPalette oneDark = MakeOneDarkPalette();
            static const EditorPalette monokai = MakeMonokaiPalette();

            switch (id)
            {
            case EditorThemeId::DARK:
                return dark;
            case EditorThemeId::SOLARIZED_LIGHT:
                return solarizedLight;
            case EditorThemeId::SOLARIZED_DARK:
                return solarizedDark;
            case EditorThemeId::ONE_DARK:
                return oneDark;
            case EditorThemeId::MONOKAI:
                return monokai;
            case EditorThemeId::LIGHT:
            default:
                return light;
            }
        }
    }

    const EditorPalette& GetEditorPalette(EditorThemeId id)
    {
        return PaletteFor(id);
    }

    const wchar_t* GetEditorThemeName(EditorThemeId id)
    {
        switch (id)
        {
        case EditorThemeId::DARK:
            return L"深色";
        case EditorThemeId::SOLARIZED_LIGHT:
            return L"Solarized 浅色";
        case EditorThemeId::SOLARIZED_DARK:
            return L"Solarized 深色";
        case EditorThemeId::ONE_DARK:
            return L"One Dark";
        case EditorThemeId::MONOKAI:
            return L"Monokai";
        case EditorThemeId::LIGHT:
        default:
            return L"浅色";
        }
    }

    const std::vector<EditorThemeId>& GetEditorThemeIds()
    {
        static const std::vector<EditorThemeId> ids = {
            EditorThemeId::LIGHT,
            EditorThemeId::DARK,
            EditorThemeId::SOLARIZED_LIGHT,
            EditorThemeId::SOLARIZED_DARK,
            EditorThemeId::ONE_DARK,
            EditorThemeId::MONOKAI
        };
        return ids;
    }
}
