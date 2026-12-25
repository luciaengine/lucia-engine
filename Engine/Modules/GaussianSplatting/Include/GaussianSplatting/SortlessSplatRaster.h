#pragma once

#include "GaussianSplatting/SplatCloud.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::GaussianSplatting
{

/// GPU compute packed opaque surface disc representation (7 x float4 = 112 bytes, 16-byte aligned).
struct alignas(16) PackedSurfaceDiscSplat
{
    Mathematics::Vector4 PositionAndRadius{0.0f, 0.0f, 0.0f, 0.01f};
    Mathematics::Vector4 NormalAndOpacity{0.0f, 1.0f, 0.0f, 1.0f};
    Mathematics::Vector4 TangentUAndScaleU{1.0f, 0.0f, 0.0f, 0.01f};
    Mathematics::Vector4 TangentVAndScaleV{0.0f, 0.0f, 1.0f, 0.01f};
    Mathematics::Vector4 BaseColorAndConfidence{0.5f, 0.5f, 0.5f, 1.0f};
    Mathematics::Vector4 ColorGradU{0.0f, 0.0f, 0.0f, 0.0f};
    Mathematics::Vector4 ColorGradV{0.0f, 0.0f, 0.0f, 0.0f};
};

static_assert(sizeof(PackedSurfaceDiscSplat) == 112u);
static_assert(alignof(PackedSurfaceDiscSplat) == 16u);

/// GPU compute uniform contract for two-pass order-independent surface disc rasterization (176 bytes).
struct alignas(16) SortlessRasterUniforms
{
    Mathematics::Matrix4x4 ViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Matrix4x4 View = Mathematics::Matrix4x4::Identity();
    Mathematics::Vector4 CameraPosAndNearZ{0.0f, 0.0f, 0.0f, 0.05f};
    uint32 ViewportWidth = 0u;
    uint32 ViewportHeight = 0u;
    uint32 DiscCount = 0u;
    uint32 UseSolidHullReject = 0u;
    float32 DepthBandRelative = 0.02f;
    float32 MinOpacityThreshold = 0.25f;
    float32 PlaneFitRegularization = 0.15f;
    float32 MinInvDepth = 0.0f;
};

static_assert(sizeof(SortlessRasterUniforms) == 176u);
static_assert(alignof(SortlessRasterUniforms) == 16u);

struct SortlessRasterConfig
{
    /// Relative inverse-depth tolerance band used to blend near-coplanar front discs without z-fighting.
    float32 DepthBandRelative = 0.02f;
    /// Minimum linear opacity required for a disc to participate in opaque surface depth & resolve.
    float32 MinOpacityThreshold = 0.25f;
    /// Elliptical disc footprint scale factor in tangent space (1.0 = 1-sigma, 2.0 = 2-sigma).
    float32 DiscRadiusMultiplier = 2.0f;
    /// Tikhonov ridge regularization for per-pixel 3x3 linear color-plane fit.
    float32 PlaneFitRegularization = 0.15f;
    /// Min/max inverse-depth bounds for order-preserving 32-bit atomic max integer encoding.
    float32 MinInvDepth = 0.0f;
    float32 MaxInvDepth = 100.0f;
    /// Background color written for pixels with no surviving surface disc.
    Mathematics::Vector4 BackgroundColor{0.0f, 0.0f, 0.0f, 0.0f};
    /// Enables Pass 2 local color-plane fit at true screen positions (false = weighted mean).
    bool EnableLocalColorPlaneFit = true;
    /// Rejects discs behind the provided solid hull depth buffer during Pass 1.
    bool EnableSolidHullReject = true;
};

struct SortlessRasterBuffer
{
    uint32 Width = 0u;
    uint32 Height = 0u;
    /// Pass 1 output: atomic max encoded inverse depth per pixel (0 = empty/far).
    std::vector<uint32> AtomicMaxInvDepth;
    /// Optional pre-pass solid hull inverse depth (0 = open).
    std::vector<float32> SolidHullInvDepth;
    /// Pass 2 output: order-independent linear RGBA color.
    std::vector<Mathematics::Vector4> ColorRgba;
    /// Pass 2 output: order-independent blended unit world normal.
    std::vector<Mathematics::Vector3> NormalWorld;
    /// Number of winning discs blended at each pixel.
    std::vector<uint32> ContributingDiscCount;

    bool Empty() const { return Width == 0u || Height == 0u; }
};

struct SortlessRasterStats
{
    uint32 ProjectedDiscCount = 0u;
    uint32 CulledDiscCount = 0u;
    uint32 PixelsShaded = 0u;
    uint32 DepthSamplesRejectedByHull = 0u;
    uint32 PlaneFitSolves = 0u;
};

/// Monotonic order-preserving mapping of positive inverse depth into a 32-bit unsigned atomic key.
uint32 EncodeInverseDepthAtomicKey(float32 invDepth,
                                    float32 minInvDepth = 0.0f,
                                    float32 maxInvDepth = 100.0f);

/// Decodes an atomic inverse-depth key back to world-inverse-depth units.
float32 DecodeInverseDepthAtomicKey(uint32 key,
                                    float32 minInvDepth = 0.0f,
                                    float32 maxInvDepth = 100.0f);

/// Extracts GPU-packed oriented opaque surface discs from a SplatCloud.
/// When `estimateLocalColorPlanes` is true, fits local tangent color gradients from neighbor splats.
std::vector<PackedSurfaceDiscSplat> BuildSurfaceDiscsFromCloud(
    const SplatCloud& cloud,
    const Mathematics::Vector3& cameraPos,
    bool estimateLocalColorPlanes = true,
    float32 neighborSearchMultiplier = 4.0f);

/// CPU reference implementation of two-pass order-independent opaque surface disc rasterization:
/// Pass 1 performs solid-hull depth reject and atomic max inverse depth.
/// Pass 2 resolves front-band discs with a regularized local linear color-plane fit at true screen positions.
SortlessRasterBuffer RasterizeSurfaceDiscsSortless(
    std::span<const PackedSurfaceDiscSplat> discs,
    const Mathematics::Vector3& cameraPos,
    const Mathematics::Matrix4x4& viewMatrix,
    const Mathematics::Matrix4x4& projMatrix,
    uint32 viewportWidth,
    uint32 viewportHeight,
    float32 nearZ,
    std::span<const float32> solidHullInvDepth = {},
    const SortlessRasterConfig& config = {},
    SortlessRasterStats* outStats = nullptr);

} // namespace GameEngine::GaussianSplatting
