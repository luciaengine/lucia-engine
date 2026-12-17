#pragma once

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>

namespace GameEngine::Engine::Renderer
{

/// Per-pixel ReSTIR Specular / Glossy GI reservoir (64 bytes, GLSL std430 parity).
struct RestirSpecularReservoirGPU
{
    glm::vec4 HitPosAndDist{0.0f};        // xyz = hit world position (or sky ray dir), w = hitDist (>0 hit, 0 sky)
    glm::vec4 HitNormalAndValid{0.0f};    // xyz = hit world normal, w = valid flag (1.0 valid, 0.0 invalid)
    glm::vec4 RadianceAndWeightSum{0.0f}; // rgb = incoming radiance, w = weightSum
    float TargetPdf = 0.0f;
    float UnbiasedWeightW = 0.0f;
    uint32_t SampleCountM = 0u;
    uint32_t Flags = 0u;                  // bit 0: isSkyHit
};
static_assert(sizeof(RestirSpecularReservoirGPU) == 64u,
              "RestirSpecularReservoirGPU must stay 64 bytes for GLSL std430 parity");

/// Per-frame UBO for ReSTIR Specular trace / reuse / resolve (144 bytes, GLSL std140 parity).
struct RestirSpecularParamsGPU
{
    glm::mat4 ViewProj{1.0f};
    glm::vec4 CameraPosAndBaseCellSize{0.0f};
    glm::vec4 SkyRadianceAndMaxDist{0.0f};
    glm::vec4 TraceParams{0.0f};  // x=enableScreenTrace, y=screenTraceMaxDist, z=thickness, w=roughnessCutoff
    glm::vec4 ReuseParams{0.0f};  // x=spatialRadiusPx, y=maxTemporalM, z=roughnessRejectThresh, w=jacobianClampMax
    glm::uvec4 Counts{0u};        // x=width, y=height, z=maxHashCells, w=frameIndex
    glm::mat4 InvViewProj{1.0f};
    glm::mat4 PrevInvViewProj{1.0f};
    glm::vec4 PrevCameraPosAndFlags{0.0f}; // xyz=prevCameraPos, w>0.5 => R32_FLOAT PrevDepth
    glm::vec4 DepthFlags{0.0f};            // x>0.5 => R32_FLOAT Depth
};
static_assert(sizeof(RestirSpecularParamsGPU) == 304u,
              "RestirSpecularParamsGPU must stay 304 bytes for GLSL std140 parity");

/// Configuration for 1-spp GGX VNDF ReSTIR Specular / Glossy GI.
struct RestirSpecularSettings
{
    bool Enabled = true;
    glm::vec3 CameraPos{0.0f, 0.0f, 0.0f};
    glm::vec3 PrevCameraPos{0.0f, 0.0f, 0.0f};
    glm::mat4 ViewProj{1.0f};
    glm::mat4 InvViewProj{1.0f};
    glm::mat4 PrevInvViewProj{1.0f};
    glm::vec3 SkyRadiance{0.04f, 0.07f, 0.14f};
    uint32_t MaxHashCells = 0u;
    float BaseCellSize = 0.25f;
    bool EnableScreenSpaceTrace = true;
    bool EnableRayQuery = false;
    float ScreenTraceMaxDistance = 4.0f;
    float ScreenTraceThickness = 0.25f;
    float MaxHashTraceDistance = 8.0f;
    float RoughnessCutoff = 0.85f;
    bool EnableTemporalReuse = true;
    bool EnableSpatialReuse = true;
    uint32_t SpatialNeighbors = 4u;
    float SpatialRadiusPixels = 12.0f;
    uint32_t MaxTemporalM = 16u;
    float RoughnessRejectThreshold = 0.20f;
    float JacobianClampMax = 10.0f;
    uint32_t FrameIndex = 0u;
};

/// Heitz 2018 GGX Visible Normal Distribution Function (VNDF) half-vector sampler in local Z-up space.
inline glm::vec3 SampleGgxVndfHalfVector(const glm::vec3& vLocal, float alpha, float u1, float u2)
{
    const float safeAlpha = std::max(alpha, 1e-4f);
    const glm::vec3 vH = glm::normalize(glm::vec3(safeAlpha * vLocal.x, safeAlpha * vLocal.y, std::max(vLocal.z, 1e-4f)));

    const float lenSq = vH.x * vH.x + vH.y * vH.y;
    const glm::vec3 t1 = (lenSq > 0.0f) ? glm::vec3(-vH.y, vH.x, 0.0f) / std::sqrt(lenSq) : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 t2 = glm::cross(vH, t1);

    const float r = std::sqrt(std::clamp(u1, 0.0f, 0.999999f));
    const float phi = 6.28318530718f * u2;
    const float diskX = r * std::cos(phi);
    float diskY = r * std::sin(phi);
    const float s = 0.5f * (1.0f + vH.z);
    diskY = (1.0f - s) * std::sqrt(std::max(0.0f, 1.0f - diskX * diskX)) + s * diskY;

    const glm::vec3 nH = diskX * t1 + diskY * t2 + std::sqrt(std::max(0.0f, 1.0f - diskX * diskX - diskY * diskY)) * vH;
    return glm::normalize(glm::vec3(safeAlpha * nH.x, safeAlpha * nH.y, std::max(0.0f, nH.z)));
}

/// Evaluates Cook-Torrance GGX specular BRDF (f_s without cosine factor NdotL).
inline glm::vec3 EvaluateGgxSpecularBrdf(
    const glm::vec3& V,
    const glm::vec3& L,
    const glm::vec3& N,
    const glm::vec3& albedo,
    float metallic,
    float roughness)
{
    constexpr float kPi = 3.14159265359f;
    const float ndotv = glm::dot(N, V);
    const float ndotl = glm::dot(N, L);
    if (ndotv <= 1e-4f || ndotl <= 1e-4f)
        return glm::vec3(0.0f);

    const glm::vec3 hSum = V + L;
    const float hLen = glm::length(hSum);
    if (hLen < 1e-5f)
        return glm::vec3(0.0f);
    const glm::vec3 H = hSum / hLen;

    const float ndoth = std::max(glm::dot(N, H), 0.0f);
    const float vdoth = std::max(glm::dot(V, H), 0.0f);
    const float a = std::max(roughness * roughness, 1e-3f);
    const float a2 = a * a;

    const float denom = ndoth * ndoth * (a2 - 1.0f) + 1.0f;
    const float D = a2 / std::max(kPi * denom * denom, 1e-7f);

    const float lambdaV = ndotl * std::sqrt(std::max(0.0f, (ndotv - a2 * ndotv) * ndotv + a2));
    const float lambdaL = ndotv * std::sqrt(std::max(0.0f, (ndotl - a2 * ndotl) * ndotl + a2));
    const float Vis = 0.5f / std::max(lambdaV + lambdaL, 1e-6f);

    const glm::vec3 f0 = glm::mix(glm::vec3(0.04f), glm::max(albedo, glm::vec3(0.0f)), Math::Clamp01(metallic));
    const float oneMinus = 1.0f - Math::Clamp01(vdoth);
    const float oneMinus5 = oneMinus * oneMinus * oneMinus * oneMinus * oneMinus;
    const glm::vec3 F = f0 + (glm::vec3(1.0f) - f0) * oneMinus5;

    return F * (D * Vis);
}

} // namespace GameEngine::Engine::Renderer
