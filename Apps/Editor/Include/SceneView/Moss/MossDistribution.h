#pragma once

#include "Mathematics/Interpolation.h"
#include <algorithm>
#include <cmath>

namespace GameEngine::Editor
{
inline constexpr float kMossBrushMinDensity = 0.25f;
inline constexpr float kMossBrushMaxDensity = 2.5f;
inline constexpr float kMossBrushDefaultDensity = 1.0f;

inline float ClampMossDensity(float density)
{
    return std::clamp(density, kMossBrushMinDensity, kMossBrushMaxDensity);
}

inline int MossAutoSampleCount(float density)
{
    return std::max(1, static_cast<int>(std::lround(30.0f * ClampMossDensity(density))));
}

inline float MossAutoPatchSpacing(float patchRadius, float density)
{
    return patchRadius * 0.5f / std::sqrt(ClampMossDensity(density));
}

// A coherent field breaks up the slope bands; the seed shifts the same field on each stroke.
inline float MossCoverage(float up, float x, float y, float z, unsigned seed)
{
    const float phase = static_cast<float>(seed % 4096u) * 0.618f;
    const float patches = 0.5f + 0.25f * std::sin(x * 2.3f + z * 1.7f + phase) + 0.25f * std::sin(z * 3.1f - y * 1.9f - phase);
    const float shelter = Math::Clamp01((up + 0.3f) / 1.2f);
    return shelter * (0.25f + 0.75f * patches);
}
} // namespace GameEngine::Editor
