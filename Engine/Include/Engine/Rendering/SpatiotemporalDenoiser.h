#pragma once

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>

namespace GameEngine::Engine::Renderer
{

/// Configuration for the shared SVGF / ReBLUR-style spatiotemporal denoiser.
struct SpatiotemporalDenoiserSettings
{
    bool Enabled = true;
    uint32_t AtrousIterations = 3u;       // Step sizes 1, 2, 4, ... (clamped 0..5)
    float MinTemporalAlpha = 0.10f;       // Floor EMA blend weight for radiance history
    float MinMomentsAlpha = 0.20f;        // Floor EMA blend weight for 1st/2nd luminance moments
    float MaxHistoryLength = 32.0f;       // Clamped temporal sample accumulation count
    float DepthRejectThreshold = 0.10f;   // Relative linear depth disocclusion threshold
    float NormalRejectThreshold = 0.90f;  // Dot-product normal compatibility threshold
    float PlaneRejectThreshold = 0.25f;   // Relative plane-distance disocclusion threshold
    float PhiDepth = 1.0f;                // Edge-stopping weight sensitivity for depth
    float PhiNormal = 128.0f;             // Cosine power edge-stopping weight for normals
    float PhiLuma = 4.0f;                 // Variance-normalized luminance edge-stopping weight
    glm::mat4 InvViewProj{1.0f};
    glm::mat4 PrevInvViewProj{1.0f};
    glm::vec3 CameraPos{0.0f};
    glm::vec3 PrevCameraPos{0.0f};
};

/// Evaluates the combined depth, normal, and variance-normalized luminance edge-stopping
/// weight used by svgf_atrous.comp.
inline float EvaluateSvgfEdgeWeight(
    float zP,
    float zQ,
    const glm::vec3& nP,
    const glm::vec3& nQ,
    float lumaP,
    float lumaQ,
    float varianceP,
    uint32_t stepSize,
    const SpatiotemporalDenoiserSettings& settings)
{
    const float safeDepthScale =
        std::max(settings.PhiDepth * std::max(zP, 1e-3f) * static_cast<float>(std::max(stepSize, 1u)), 1e-4f);
    const float wZ = std::exp(-std::abs(zQ - zP) / safeDepthScale);

    const float ndotn = Math::Clamp01(glm::dot(nP, nQ));
    const float wN = std::pow(ndotn, std::max(settings.PhiNormal, 1.0f));

    const float lumaDenom = std::max(settings.PhiLuma * std::sqrt(std::max(varianceP, 0.0f)) + 1e-4f, 1e-4f);
    const float wL = std::exp(-std::abs(lumaQ - lumaP) / lumaDenom);

    return wZ * wN * wL;
}

} // namespace GameEngine::Engine::Renderer
