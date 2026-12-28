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
                // 默认主题 forest：主题尚未应用时（如早期构造的对话框）也保持同一套配色。
                UiPalette p;
                p.accent = UiColor(0x287A3D);
                p.onAccent = UiColor(0xFFFFFF);
                p.accentText = p.accent;
                p.selected = UiColor(0xDFEADF);
                p.accentHover = UiColor(0x236B36);
                p.accentPressed = UiColor(0x226633);
                p.text = UiColor(0x303831);
                p.textSecondary = UiColor(0x56635A);
                p.textDisabled = UiColor(0xA1A5A1);
                p.surface = UiColor(0xF5F8F3);
                p.surfaceAlt = UiColor(0xE8F0E3);
                p.background = UiColor(0xFDFFFC);
                p.border = UiColor(0xDDE7D8);
                p.divider = UiColor(0xE8F0E3);
                p.danger = UiColor(0xB0463C);
                p.warning = UiColor(0xB07C2C);
                p.success = UiColor(0x2E7D4F);
                p.shadow = UiColor(0x1E2A20, 0.16f);
                p.accentValue = 0x287A3D;
                p.surfaceValue = 0xF5F8F3;
                p.backgroundValue = 0xFDFFFC;
                p.warningValue = 0xB07C2C;
                const auto soft = [&p](SoftAccentSlot slot, uint32_t fill, uint32_t text)
                {
                    UiSoftAccent& item = p.soft[static_cast<int>(slot)];
                    item.fillValue = fill;
                    item.fill = UiColor(fill);
                    item.textValue = text;
                    item.text = UiColor(text);
                    item.pageTextValue = text;
                    item.pageText = UiColor(text);
                };
                soft(SoftAccentSlot::SAGE, 0xDCE7DF, 0x41594B);
                soft(SoftAccentSlot::BLUE, 0xDCE6EC, 0x405B6A);
                soft(SoftAccentSlot::SAND, 0xEAE3D4, 0x66583E);
                soft(SoftAccentSlot::ROSE, 0xEBDDDD, 0x704C50);
                return p;
            }();
            return palette;
        }
    }

    bool UiMotionEnabled()
    {
        BOOL enabled = TRUE;
        return !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) || enabled;
    }

    void StyleDisabledButton(ZufyUI::Button& button)
    {
        const auto& p = GetUiPalette();
        button.SetStyleValue(ZufyUI::StyleTokens::BackgroundFillDisabled,
            ZufyUI::StyleFill::Solid(ZufyUI::Color::Lerp(p.surface, p.surfaceAlt, 0.55f)));
        button.SetStyleValue(ZufyUI::StyleTokens::TextColorDisabled, p.textDisabled);
        if (auto label = button.GetLabel())
            label->SetStyleValue(ZufyUI::StyleTokens::TextColorDisabled, p.textDisabled);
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
