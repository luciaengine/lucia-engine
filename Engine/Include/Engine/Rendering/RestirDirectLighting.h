#pragma once

#include "Engine/Rendering/Pipeline/Nodes/LightUploadNode.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>
#include <span>

namespace GameEngine::Engine::Renderer
{

/// Per-pixel ReSTIR reservoir holding the selected light sample and MIS state.
struct RestirReservoir
{
    uint32_t LightIndex = 0xFFFFFFFFu;
    uint32_t SampleCountM = 0u;
    float WeightSum = 0.0f;
    float TargetPdf = 0.0f;
    float UnbiasedWeightW = 0.0f;
    float SamplePosX = 0.0f;
    float SamplePosY = 0.0f;
    float SamplePosZ = 0.0f;
};
static_assert(sizeof(RestirReservoir) == 32u, "must match restir_di_common.glsl RestirReservoir");
static_assert(sizeof(Pipeline::Nodes::LightUploadNode::GPULightPacked) == 144u,
              "RestirLight ABI assumes 144-byte GPULightPacked");

/// Per-frame visibility parameters for ReSTIR DI (96 bytes, std140 parity).
struct RestirVisibilityParamsGPU
{
    glm::mat4 ViewProj{1.0f};
    glm::vec4 ShadowParams{0.0f};  // x=enableShadowMask, y=enableScreenSpace, z=maxDist, w=thickness
    glm::uvec4 ShadowCounts{0u};   // x=steps
};
static_assert(sizeof(RestirVisibilityParamsGPU) == 96u, "RestirVisibilityParamsGPU must match restir_di std140 UBO");

/// Frame configuration for ReSTIR DI many-light direct illumination.
struct RestirDiSettings
{
    bool Enabled = true;
    uint32_t CandidateCount = 32u;
    uint32_t SpatialNeighbors = 5u;
    float SpatialRadiusPixels = 16.0f;
    uint32_t MaxTemporalM = 20u;
    bool EnableTemporalReuse = true;
    bool EnableSpatialReuse = true;
    bool EnableDenoise = true;
    bool EnableVisibility = false;
    bool EnableScreenSpaceShadows = false;
    bool EnableRayQueryVisibility = false;
    float RayQueryNormalBias = 0.02f;
    glm::mat4 ViewProj{1.0f};
    glm::mat4 InvViewProj{1.0f};
    glm::mat4 PrevInvViewProj{1.0f};
    glm::vec3 CameraPosRel{0.0f};
    glm::vec3 PrevCameraPosRel{0.0f};
    float ShadowRayMaxDistance = 6.0f;
    float ShadowRayThickness = 0.25f;
    uint32_t ShadowRaySteps = 16u;
    uint32_t FrameIndex = 0u;
};

/// Exact brute-force CPU direct illumination evaluator over GPULightPacked lights
/// matching restir_di_common.glsl GE_RestirEvalLight for ground-truth validation.
inline Mathematics::Vector3 RestirBruteForceDirectRadiance(
    const Mathematics::Vector3& pos,
    const Mathematics::Vector3& normal,
    const Mathematics::Vector3& albedo,
    float metallic,
    std::span<const Pipeline::Nodes::LightUploadNode::GPULightPacked> lights)
{
    constexpr float kInvPi = 0.318309886f;
    const float diffuseScale = (1.0f - Math::Clamp01(metallic)) * kInvPi;
    const float nx = normal[0];
    const float ny = normal[1];
    const float nz = normal[2];

    Mathematics::Vector3 sum(0.0f, 0.0f, 0.0f);
    for (const auto& light : lights)
    {
        if (light.castsLight == 0u || light.intensity <= 0.0f)
            continue;
        if (light.type != 1u && light.type != 2u)
            continue;

        const float dx = light.position[0] - pos[0];
        const float dy = light.position[1] - pos[1];
        const float dz = light.position[2] - pos[2];
        const float distSq = dx * dx + dy * dy + dz * dz;
        const float dist = std::sqrt(std::max(distSq, 1e-6f));
        const float invDist = 1.0f / dist;
        const float lx = dx * invDist;
        const float ly = dy * invDist;
        const float lz = dz * invDist;

        const float ndotl = std::max(nx * lx + ny * ly + nz * lz, 0.0f);
        if (ndotl <= 0.0f)
            continue;

        float atten = 1.0f / (distSq + 1e-3f);
        if (light.range > 0.0f)
        {
            const float r = dist / light.range;
            if (r >= 1.0f)
                continue;
            const float r4 = r * r * r * r;
            const float w = Math::Clamp01(1.0f - r4);
            atten *= w * w;
        }

        if (light.type == 2u)
        {
            const float dLen = std::sqrt(std::max(
                light.directionWS[0] * light.directionWS[0] +
                    light.directionWS[1] * light.directionWS[1] +
                    light.directionWS[2] * light.directionWS[2],
                1e-6f));
            const float cosTheta = (-lx * light.directionWS[0] - ly * light.directionWS[1] - lz * light.directionWS[2]) / dLen;
            const float spot = std::clamp(
                (cosTheta - light.spotCosOuter) / std::max(light.spotCosInner - light.spotCosOuter, 1e-4f),
                0.0f, 1.0f);
            atten *= spot;
        }

        const float factor = light.intensity * atten * ndotl * diffuseScale;
        sum[0] += light.color[0] * albedo[0] * factor;
        sum[1] += light.color[1] * albedo[1] * factor;
        sum[2] += light.color[2] * albedo[2] * factor;
    }
    return sum;
}

} // namespace GameEngine::Engine::Renderer
