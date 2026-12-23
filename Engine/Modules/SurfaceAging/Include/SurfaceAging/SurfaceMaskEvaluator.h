#pragma once

#include "Components/Rendering/SurfaceAging.h"
#include "Mathematics/Vector3.h"
#include "Types/Color.h"
#include "Types/Types.h"

namespace GameEngine::SurfaceAging
{

/// Input geometry/spatial sample for evaluating all procedural aging masks at a surface point.
struct SurfaceSampleInput
{
    Mathematics::Vector3 WorldPosition{};
    Mathematics::Vector3 LocalPosition{};
    Mathematics::Vector3 WorldNormal{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 LocalNormal{0.0f, 1.0f, 0.0f};
    // Signed curvature in [-1, 1]: positive on convex edges/ridges, negative in concave valleys/crevices.
    float32 SignedCurvature = 0.0f;
    float32 Convexity = 0.0f;
    float32 Cavity = 0.0f;
    float32 LocalHeight01 = 0.5f;
    float32 GroundHeight = 0.0f;
};

struct OrientationMaskWeights
{
    float32 Top = 0.0f;
    float32 Side = 0.0f;
    float32 Underside = 0.0f;
    float32 Selected = 1.0f;
};

/// Evaluated procedural mask stack at a single surface sample.
struct SurfaceAgingMaskSample
{
    float32 CurvatureMask = 0.0f;
    OrientationMaskWeights Orientation{};
    float32 HeightMask = 1.0f;
    float32 LocalBrushDelta = 0.0f; // [-1, +1] (-1 = erased, 0 = neutral, +1 = boosted)

    float32 EdgeWear = 0.0f;
    float32 WearTear = 0.0f;
    float32 Cavities = 0.0f;
    float32 Dirt = 0.0f;
    float32 TopDust = 0.0f;
    float32 SideStreaks = 0.0f;
    float32 GroundSplash = 0.0f;

    // Decaying paint decomposition:
    // PaintCoverage = 1 on intact paint, 0 on exposed substrate.
    float32 PaintCoverage = 1.0f;
    float32 PaintDecay = 0.0f;
    float32 PaintBlister = 0.0f;
    float32 PaintCrack = 0.0f;
    float32 PaintPeelEdge = 0.0f;
    Mathematics::Vector3 PaintPeelGradientWS{0.0f, -1.0f, 0.0f};

    float32 Moss = 0.0f;
};

/// Full PBR surface state before/after procedural aging compositing.
struct SurfaceAgingPbrSample
{
    ColorLinear BaseColor{0.55f, 0.55f, 0.55f, 1.0f};
    Mathematics::Vector3 NormalWS{0.0f, 1.0f, 0.0f};
    float32 Roughness = 0.5f;
    float32 Metallic = 0.0f;
    float32 AmbientOcclusion = 1.0f;
    float32 Height = 0.5f;
    float32 Fuzz = 0.0f;
};

/// Evaluates the curvature mask according to Mode, Threshold, Falloff, and BandMin/BandMax.
float32 EvaluateCurvatureMask(float32 signedCurvature, const Components::SurfaceCurvatureSettings& settings);

/// Evaluates Top / Side / Underside weights and the active target weight with optional noise breakup.
OrientationMaskWeights EvaluateOrientationWeights(const Mathematics::Vector3& worldNormal,
                                                  const Mathematics::Vector3& localNormal,
                                                  const Mathematics::Vector3& worldPos,
                                                  const Components::SurfaceOrientationSettings& settings,
                                                  uint32 seed);

/// Evaluates a layer-specific orientation override weight using the shared orientation weights.
float32 SelectOrientationWeight(const OrientationMaskWeights& weights,
                                Components::SurfaceOrientationTarget target,
                                const Components::SurfaceOrientationSettings& settings);

/// Evaluates height masking in ObjectLocal, WorldSpace, or GroundProximity mode.
float32 EvaluateHeightMask(float32 localHeight01, float32 worldY, const Mathematics::Vector3& worldPos,
                           const Components::SurfaceHeightMaskSettings& settings, uint32 seed);

/// Evaluates the non-destructive local brush boost/erase delta in [-1, 1] at a local-space position.
float32 EvaluateLocalBrushDelta(const Mathematics::Vector3& localPos,
                                const Components::SurfaceAgingBrushMask* brushMask,
                                Components::SurfaceAgingMaskLayer layer);

/// Evaluates the exact deterministic paint-decay field shared between CPU 3D peel placement and GPU `surface_aging.glsl`.
/// Positive values (> 0) indicate intact paint; zero (== 0) is the torn peel contour; negative values (< 0) indicate exposed substrate.
float32 EvaluateSharedPaintDecayField(const Components::SurfaceAging& config,
                                      const Mathematics::Vector3& worldPos,
                                      float32 signedCurvature,
                                      float32 topWeight,
                                      float32 sideWeight,
                                      float32 heightMask,
                                      float32 brushDelta);

/// Evaluates the shared paint-decay field and its tangent-projected world-space gradient pointing toward intact paint (+grad fC).
float32 EvaluateSharedPaintDecayFieldAndGradient(const Components::SurfaceAging& config,
                                                 const Mathematics::Vector3& worldPos,
                                                 const Mathematics::Vector3& worldNormal,
                                                 float32 signedCurvature,
                                                 float32 topWeight,
                                                 float32 sideWeight,
                                                 float32 heightMask,
                                                 float32 brushDelta,
                                                 Mathematics::Vector3& outTangentGradToIntact);

/// Evaluates all unified masks and all 6 degradation layers at `input`.
SurfaceAgingMaskSample EvaluateSurfaceAgingMasks(const Components::SurfaceAging& config,
                                                 const SurfaceSampleInput& input,
                                                 const Components::SurfaceAgingBrushMask* brushMask = nullptr);

/// Evaluates full PBR compositing (albedo, normal, roughness, metallic, AO, height, fuzz) or
/// returns the active debug visualization color when `config.DebugView != Final`.
SurfaceAgingPbrSample EvaluateSurfaceAgingPbr(const Components::SurfaceAging& config,
                                              const SurfaceSampleInput& input,
                                              const SurfaceAgingPbrSample& basePbr,
                                              const Components::SurfaceAgingBrushMask* brushMask = nullptr,
                                              SurfaceAgingMaskSample* outMasks = nullptr);

/// Maps a debug view enum and evaluated mask sample to a readable false-color visualization RGB.
ColorLinear EvaluateDebugViewColor(Components::SurfaceAgingDebugView view,
                                   const SurfaceAgingMaskSample& masks,
                                   float32 signedCurvature);

} // namespace GameEngine::SurfaceAging
