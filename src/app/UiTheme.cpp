#include "UiTheme.h"

#include <algorithm>
#include <cmath>

#undef min
#undef max

namespace easypad
{
    namespace
    {
        UiPalette& Current()
        {
            static UiPalette palette = []()
            {
                UiPalette p;
                p.accent = UiColor(0x18BDB3);
                p.accentHover = UiColor(0x3ACDC4);
                p.accentPressed = UiColor(0x11A79E);
                p.text = UiColor(0x263B50);
                p.textSecondary = UiColor(0x5F7A8C);
                p.textDisabled = UiColor(0xA8BECB);
                p.surface = UiColor(0xFFFFFF);
                p.surfaceAlt = UiColor(0xE8F5FA);
                p.background = UiColor(0xF5FAFC);
                p.border = UiColor(0xDCEBF2);
                p.divider = UiColor(0xE8F2F6);
                p.danger = UiColor(0xE5574F);
                p.warning = UiColor(0xE8A33D);
                p.success = UiColor(0x22C55E);
                p.shadow = UiColor(0x2B4A5E, 0.16f);
                return p;
            }();
            return palette;
        }
    }

    void SetUiPalette(const UiPalette& palette)
    {
        Current() = palette;
    }

    const UiPalette& GetUiPalette()
    {
        return Current();
    }

    ZufyUI::Color UiColor(uint32_t rgb, float alpha)
    {
        return ZufyUI::Color::FromArgb(
            static_cast<uint8_t>(std::lround(alpha * 255.0f)),
            static_cast<uint8_t>((rgb >> 16) & 0xFF),
            static_cast<uint8_t>((rgb >> 8) & 0xFF),
            static_cast<uint8_t>(rgb & 0xFF));
    }

    uint32_t MixThemeColor(uint32_t from, uint32_t to, float amount)
    {
        const float t = std::max(0.0f, std::min(1.0f, amount));
        auto mix = [t](int a, int b)
        {
            return static_cast<uint32_t>(std::lround(a + (b - a) * t));
        };
        const uint32_t r = mix((from >> 16) & 0xFF, (to >> 16) & 0xFF);
        const uint32_t g = mix((from >> 8) & 0xFF, (to >> 8) & 0xFF);
        const uint32_t b = mix(from & 0xFF, to & 0xFF);
        return (r << 16) | (g << 8) | b;
    }
}
