#pragma once

#include "GaussianSplatting/SplatCloud.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::GaussianSplatting
{

enum class SplatSdfShape : uint32
{
    Sphere = 0u,
    Box = 1u,
    Capsule = 2u,
    Plane = 3u,
};

inline constexpr uint32 kSplatSdfFlagInvert = 1u << 0u;
inline constexpr uint32 kPackedSplatSdfTexelsPerEdit = 5u;

struct SplatSdfEdit
{
    SplatSdfShape Shape = SplatSdfShape::Sphere;
    bool Enabled = true;
    Mathematics::Vector3 Center{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    /// Shape dimensions:
    /// - Sphere:  x = radius
    /// - Box:     (x, y, z) = half-extents
    /// - Capsule: x = radius, y = half-height along local Y axis
    /// - Plane:   normal is local +Y through Center (signed distance = local y)
    Mathematics::Vector3 HalfExtents{1.0f, 1.0f, 1.0f};
    /// Smooth cubic Hermite falloff width outside the primitive surface (meters).
    float32 BlendRadius = 0.25f;
    /// Linear RGB recolor target and blend influence `w` in [0, 1].
    Mathematics::Vector4 RecolorRgba{1.0f, 1.0f, 1.0f, 0.0f};
    /// World-space displacement applied weighted by influence.
    Mathematics::Vector3 Offset{0.0f, 0.0f, 0.0f};
    /// Opacity attenuation factor in [0, 1] (1.0 deletes affected splats completely).
    float32 DeleteInfluence = 0.0f;
    uint32 Flags = 0u;
};

/// 16-byte aligned GPU-ready packed SDF edit record (5 RGBA32F texels = 80 bytes).
struct alignas(16) PackedSplatSdfEditTexels
{
    Mathematics::Vector4 CenterAndShape{0.0f, 0.0f, 0.0f, 0.0f};   // xyz = center, w = packed shape | (flags << 8)
    Mathematics::Vector4 RotationXyzw{0.0f, 0.0f, 0.0f, 1.0f};     // x, y, z, w unit quaternion
    Mathematics::Vector4 ExtentsAndBlend{1.0f, 1.0f, 1.0f, 0.25f}; // xyz = half-extents, w = blend radius
    Mathematics::Vector4 RecolorRgba{1.0f, 1.0f, 1.0f, 0.0f};     // rgb = linear target, a = influence
    Mathematics::Vector4 OffsetAndDelete{0.0f, 0.0f, 0.0f, 0.0f};  // xyz = offset, w = delete influence
};

static_assert(sizeof(PackedSplatSdfEditTexels) == kPackedSplatSdfTexelsPerEdit * sizeof(Mathematics::Vector4));
static_assert(alignof(PackedSplatSdfEditTexels) == 16u);

struct SplatSdfApplyStats
{
    uint32 InputSplatCount = 0u;
    uint32 OutputSplatCount = 0u;
    uint32 AffectedSplatCount = 0u;
    uint32 DeletedSplatCount = 0u;
    uint32 RecoloredSplatCount = 0u;
    uint32 OffsetSplatCount = 0u;
};

/// Computes the signed distance from `worldPoint` to the edit primitive surface (negative inside).
float32 EvaluateSplatSdfDistance(const SplatSdfEdit& edit,
                                 const Mathematics::Vector3& worldPoint);

/// Computes the smooth influence weight in [0, 1] at `worldPoint` (0 when disabled).
float32 EvaluateSplatSdfInfluence(const SplatSdfEdit& edit,
                                  const Mathematics::Vector3& worldPoint);

/// Deterministically applies an ordered stack of SDF edits to a SplatCloud.
SplatCloud ApplySplatSdfEdits(const SplatCloud& source,
                              std::span<const SplatSdfEdit> edits,
                              float32 deleteOpacityCutoff = 1.0e-3f,
                              SplatSdfApplyStats* outStats = nullptr);

/// Packs enabled SDF edits into GPU-ready 80-byte aligned records.
std::vector<PackedSplatSdfEditTexels> PackSplatSdfEditsForGpu(
    std::span<const SplatSdfEdit> edits,
    bool skipDisabled = true);

/// Packs enabled SDF edits into a flat RGBA32F texel buffer (5 texels per edit).
std::vector<Mathematics::Vector4> PackSplatSdfEditsAsTexelBuffer(
    std::span<const SplatSdfEdit> edits,
    bool skipDisabled = true);

/// Unpacks a GPU-packed SDF edit record back into its authoring representation.
SplatSdfEdit UnpackSplatSdfEditFromGpu(const PackedSplatSdfEditTexels& packed);

} // namespace GameEngine::GaussianSplatting
