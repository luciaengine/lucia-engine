#pragma once

#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace GameEngine::Engine::Renderer
{

inline constexpr uint32_t kClusterLODInvalidTextureIndex = 0xFFFFFFFFu;

/// Deferred PBR material payload indexed by ClusterLODVisibleClusterGPU::reserved (materialId).
struct alignas(16) ClusterLODVisMaterialGPU
{
    Mathematics::Vector4 BaseColorAndAlpha{1.0f, 1.0f, 1.0f, 1.0f};
    Mathematics::Vector4 EmissiveAndRoughness{0.0f, 0.0f, 0.0f, 0.5f};
    Mathematics::Vector4 MetallicAoAndFlags{0.0f, 1.0f, 1.0f, 0.0f};
    Mathematics::Vector4 UvScaleOffset{1.0f, 1.0f, 0.0f, 0.0f};
    Mathematics::Vector4 CoatAndTransmission{0.0f, 0.08f, 0.0f, 0.0f};      // x=coatWeight, y=coatRoughness, z=transmissionWeight, w=coatIor
    Mathematics::Vector4 SheenColorAndRoughness{0.0f, 0.0f, 0.0f, 0.3f};   // rgb=sheenColor, w=sheenRoughness
    Mathematics::Vector4 SubsurfaceColorAndThickness{0.0f, 0.0f, 0.0f, 0.0f}; // rgb=subsurfaceColor, w=thickness
    uint32_t TextureIndices[4]{kClusterLODInvalidTextureIndex, kClusterLODInvalidTextureIndex,
                               kClusterLODInvalidTextureIndex, 0u};
};
static_assert(sizeof(ClusterLODVisMaterialGPU) == 128u, "ClusterLODVisMaterialGPU must match std430");

/// Uniform lighting + VirtualShadow toggle block for ClusterLOD visibility-buffer shading.
struct alignas(16) ClusterLODVisShadeParamsGPU
{
    Mathematics::Vector4 SunDirectionAndIntensity{0.0f, 1.0f, 0.0f, 3.0f};
    Mathematics::Vector4 SunColorAndHasVsm{1.0f, 1.0f, 1.0f, 0.0f};
    Mathematics::Vector4 AmbientSkyAndGround{0.08f, 0.10f, 0.14f, 0.25f};
    uint32_t ViewportAndMaterialCount[4]{0u, 0u, 1u, 0u};
};
static_assert(sizeof(ClusterLODVisShadeParamsGPU) == 64u, "ClusterLODVisShadeParamsGPU must match std140");

/// Per-tile work record emitted by cluster_lod_vis_classify.comp.
struct alignas(16) ClusterLODVisTileRecord
{
    uint32_t TileX = 0u;
    uint32_t TileY = 0u;
    uint32_t MaterialMask = 0u;
    uint32_t ActivePixelCount = 0u;
};
static_assert(sizeof(ClusterLODVisTileRecord) == 16u, "ClusterLODVisTileRecord must match std430");

/// Configuration for ClusterLOD visibility-buffer deferred shading.
struct ClusterLODVisShadeSettings
{
    bool Enabled = true;
    bool UseVirtualShadowMask = false;
};

/// Perspective-correct barycentrics and analytical screen-space partial derivatives.
struct VisBarycentricResult
{
    Mathematics::Vector3 B{};
    Mathematics::Vector3 DBdx{};
    Mathematics::Vector3 DBdy{};
};

/// Analytical perspective-correct barycentrics + (dB/dx, dB/dy) matching vis_buffer_derivatives.glsl.
inline VisBarycentricResult ComputePerspectiveBarycentricDerivatives(
    const Mathematics::Vector4& c0,
    const Mathematics::Vector4& c1,
    const Mathematics::Vector4& c2,
    float viewportW,
    float viewportH,
    float px,
    float py)
{
    VisBarycentricResult out{};
    const float w0 = std::max(c0[3], 1e-5f);
    const float w1 = std::max(c1[3], 1e-5f);
    const float w2 = std::max(c2[3], 1e-5f);

    const float s0x = ((c0[0] / w0) * 0.5f + 0.5f) * viewportW;
    const float s0y = (0.5f - (c0[1] / w0) * 0.5f) * viewportH;
    const float s1x = ((c1[0] / w1) * 0.5f + 0.5f) * viewportW;
    const float s1y = (0.5f - (c1[1] / w1) * 0.5f) * viewportH;
    const float s2x = ((c2[0] / w2) * 0.5f + 0.5f) * viewportW;
    const float s2y = (0.5f - (c2[1] / w2) * 0.5f) * viewportH;

    const float area2 = (s1x - s0x) * (s2y - s0y) - (s1y - s0y) * (s2x - s0x);
    const float invArea = (std::abs(area2) > 1e-6f) ? (1.0f / area2) : 0.0f;

    const float l0 = ((s2x - s1x) * (py - s1y) - (s2y - s1y) * (px - s1x)) * invArea;
    const float l1 = ((s0x - s2x) * (py - s2y) - (s0y - s2y) * (px - s2x)) * invArea;
    const float l2 = 1.0f - l0 - l1;

    const float dl0dx = -(s2y - s1y) * invArea;
    const float dl0dy = (s2x - s1x) * invArea;
    const float dl1dx = -(s0y - s2y) * invArea;
    const float dl1dy = (s0x - s2x) * invArea;
    const float dl2dx = -(dl0dx + dl1dx);
    const float dl2dy = -(dl0dy + dl1dy);

    const float invW0 = 1.0f / w0;
    const float invW1 = 1.0f / w1;
    const float invW2 = 1.0f / w2;

    const float pw0 = l0 * invW0;
    const float pw1 = l1 * invW1;
    const float pw2 = l2 * invW2;
    const float sumInvW = pw0 + pw1 + pw2;
    const float scale = (std::abs(sumInvW) > 1e-8f) ? (1.0f / sumInvW) : 1.0f;

    out.B[0] = pw0 * scale;
    out.B[1] = pw1 * scale;
    out.B[2] = pw2 * scale;

    const float dpw0dx = dl0dx * invW0;
    const float dpw1dx = dl1dx * invW1;
    const float dpw2dx = dl2dx * invW2;
    const float dpw0dy = dl0dy * invW0;
    const float dpw1dy = dl1dy * invW1;
    const float dpw2dy = dl2dy * invW2;

    const float dSumDx = dpw0dx + dpw1dx + dpw2dx;
    const float dSumDy = dpw0dy + dpw1dy + dpw2dy;

    out.DBdx[0] = (dpw0dx - out.B[0] * dSumDx) * scale;
    out.DBdx[1] = (dpw1dx - out.B[1] * dSumDx) * scale;
    out.DBdx[2] = (dpw2dx - out.B[2] * dSumDx) * scale;

    out.DBdy[0] = (dpw0dy - out.B[0] * dSumDy) * scale;
    out.DBdy[1] = (dpw1dy - out.B[1] * dSumDy) * scale;
    out.DBdy[2] = (dpw2dy - out.B[2] * dSumDy) * scale;
    return out;
}

/// CPU mirror of GE_PackPrepassReceiver + GE_EncodeVirtualShadowSunMask.
inline uint32_t PackVirtualShadowSunMaskTexel(float receiverDepth, bool resolved, float visibility)
{
    const uint32_t value = resolved
        ? static_cast<uint32_t>(std::round(Math::Clamp01(visibility) * 254.0f))
        : 255u;
    const uint32_t depthBits = std::bit_cast<uint32_t>(receiverDepth);
    return (depthBits & 0xFFFFFF00u) | (value & 255u);
}

} // namespace GameEngine::Engine::Renderer
