#pragma once

#include <algorithm>
#include "core/ThemeConfig.h"

namespace easypad::workspace
{
    // Keep the user's accent for fills. Text needs different ink on bright swatches.
    inline uint32_t OnAccent(uint32_t accent)
    {
        return DeriveSoftAccentFillText(accent, 0xFFFFFFu);
    }

    inline float ReadingInset(float width, bool split)
    {
        const float column = split ? 760.0f : 860.0f;
        const float space = (std::max)(0.0f, (width - 320.0f) * 0.5f);
        return (std::min)(space, (std::max)((width - column) * 0.5f,
            (std::min)(split ? 12.0f : 36.0f, width * 0.04f)));
    }

    inline float PaneWidth(float usable, float ratio)
    {
        const float minimum = (std::min)(280.0f, usable * 0.5f);
        return (std::clamp)(usable * ratio, minimum, usable - minimum);
    }

    inline float SidebarProgress(float seconds)
    {
        const float remaining = 1.0f - (std::clamp)(seconds / 0.18f, 0.0f, 1.0f);
        return 1.0f - remaining * remaining * remaining;
    }
}
