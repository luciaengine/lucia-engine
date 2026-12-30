#pragma once

#include <algorithm>
#include <cstdint>

namespace GameEngine::Platform
{

enum class DeviceTier : uint8_t
{
    Low = 0,
    Medium = 1,
    High = 2,
    Ultra = 3,
};

struct QualityCaps
{
    uint32_t MaxShadowResolution = 2048u;
    uint32_t MaxRuntimeDecals = 256u;
    uint32_t MaxSsaoQuality = 2u; // 0=Low, 1=Medium, 2=High
    float RenderScaleCap = 1.0f;
    bool AllowVolumetrics = true;
    bool AllowScreenSpaceReflections = true;
};

/// Returns monotonic downward-only quality caps for a given device tier.
QualityCaps GetQualityCapsForTier(DeviceTier tier);

/// Applies a tier cap to an authored quality setting without ever raising it above the authored value.
template <typename T>
inline T CapQualityDownward(T authoredValue, T tierCap)
{
    return std::min(authoredValue, tierCap);
}

const char* DeviceTierName(DeviceTier tier);

} // namespace GameEngine::Platform
