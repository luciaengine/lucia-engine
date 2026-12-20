#pragma once

#include "Mathematics/Interpolation.h"
#include <cmath>

namespace GameEngine::Editor
{
// A coherent field breaks up the slope bands; the seed shifts the same field on each stroke.
inline float MossCoverage(float up, float x, float y, float z, unsigned seed)
{
    const float phase = static_cast<float>(seed % 4096u) * 0.618f;
    const float patches = 0.5f + 0.25f * std::sin(x * 2.3f + z * 1.7f + phase) + 0.25f * std::sin(z * 3.1f - y * 1.9f - phase);
    const float shelter = Math::Clamp01((up + 0.3f) / 1.2f);
    return shelter * (0.25f + 0.75f * patches);
}
} // namespace GameEngine::Editor
