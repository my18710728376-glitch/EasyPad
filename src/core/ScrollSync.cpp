#include "core/ScrollSync.h"

#include <algorithm>
#include <cmath>

namespace easypad
{
    namespace scrollSync
    {
        float clampRatio(float ratio)
        {
            if (!std::isfinite(ratio))
            {
                return 0.0f;
            }
            return std::max(0.0f, std::min(1.0f, ratio));
        }

        float ratioFromOffset(float offset, float range)
        {
            if (!std::isfinite(offset) || !std::isfinite(range) || range <= 0.0f)
            {
                return 0.0f;
            }
            return clampRatio(offset / range);
        }

        float advanceRatio(float ratio, float notches, float step, float range)
        {
            if (!std::isfinite(notches) || !std::isfinite(step) || !std::isfinite(range)
                || step <= 0.0f || range <= 0.0f)
            {
                return clampRatio(ratio);
            }
            return clampRatio(ratio - notches * step / range);
        }

        float offsetFromRatio(float ratio, float range)
        {
            if (!std::isfinite(range) || range <= 0.0f)
            {
                return 0.0f;
            }
            return clampRatio(ratio) * range;
        }
    }
}
