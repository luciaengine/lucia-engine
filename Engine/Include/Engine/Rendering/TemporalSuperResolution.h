#pragma once

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>

namespace GameEngine::Engine::Renderer
{

/// Configuration for Cross-Platform Temporal Super-Resolution (TSR) + RCAS sharpening.
struct TemporalSuperResolutionSettings
{
    bool Enabled = true;
    float JitterX = 0.0f;            // Sub-pixel jitter in low-res render pixels [-0.5, +0.5)
    float JitterY = 0.0f;
    float BaseHistoryBlend = 0.90f;  // Maximum temporal history weight
    float ReactiveScale = 1.0f;      // Reactive mask multiplier suppressing ghosting
    float VarianceClipGamma = 1.25f; // YCoCg neighborhood sigma multiplier
    bool EnableRcas = true;          // Optional RCAS contrast-adaptive sharpening pass
    float Sharpness = 0.35f;         // RCAS sharpness in [0, 1]
    bool ResetHistory = false;
};

namespace Detail
{
    inline float ComputeRadicalInverse(uint32_t index, uint32_t base)
    {
        float f = 1.0f;
        float r = 0.0f;
        uint32_t i = index;
        while (i > 0u)
        {
            f /= static_cast<float>(base);
            r += f * static_cast<float>(i % base);
            i /= base;
        }
        return r;
    }
} // namespace Detail

/// Computes low-discrepancy Halton(2, 3) sub-pixel jitter in [-0.5, +0.5).
inline glm::vec2 ComputeTsrHaltonJitter(uint32_t frameIndex, uint32_t sequenceLength = 16u)
{
    const uint32_t len = std::max(1u, sequenceLength);
    const uint32_t idx = (frameIndex % len) + 1u;
    const float jx = Detail::ComputeRadicalInverse(idx, 2u) - 0.5f;
    const float jy = Detail::ComputeRadicalInverse(idx, 3u) - 0.5f;
    return glm::vec2(jx, jy);
}

/// Evaluates effective temporal history blend weight after reactive mask suppression.
inline float EvaluateTsrReactiveBlend(
    float baseHistoryBlend,
    float reactiveMask,
    float reactiveScale,
    bool disoccluded)
{
    if (disoccluded)
        return 0.0f;
    const float r = Math::Clamp01(reactiveMask * std::max(reactiveScale, 0.0f));
    return std::clamp(baseHistoryBlend * (1.0f - r), 0.0f, 0.95f);
}

} // namespace GameEngine::Engine::Renderer
