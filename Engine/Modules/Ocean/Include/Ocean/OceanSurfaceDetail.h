#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

namespace GameEngine::Ocean
{

/// Parameters for normal-variance roughness broadening and multi-sheet gust modulation.
struct OceanSurfaceDetailParams
{
    float32 BaseRoughness = 0.04f;
    float32 MaxRoughness = 0.92f;
    float32 VarianceScale = 1.0f;
    float32 GrazingDistanceMeters = 150.0f;
    float32 GrazingRoughnessBoost = 0.25f;
    float32 GustBaseGain = 0.72f;
    float32 GustPeakGain = 1.35f;
    float32 GustSpatialFrequency = 0.035f;
    float32 GustTemporalSpeed = 0.42f;
};

/// Result of evaluating filtered surface roughness and gust envelopes at a surface point.
struct OceanSurfaceDetailSample
{
    float32 NormalVariance = 0.0f;
    float32 Roughness = 0.04f;
    float32 GustMultiplier = 1.0f;
    /// Three normalized gust sheet envelopes in [0, 1]: broad swell, oblique gust, and fine squall.
    Mathematics::Vector3 SheetEnvelopes{0.5f, 0.5f, 0.5f};
};

/// Evaluates variance-to-roughness filtering and multi-sheet wind gust envelopes for ocean surfaces.
/// Stateless and thread-safe; mirrors Engine/Modules/Rendering/Shaders/Includes/ocean_surface_detail.glsl.
class OceanSurfaceDetail
{
public:
    /// Normalizes a 2D wind direction, falling back to (+X) when zero or non-finite.
    static Mathematics::Vector2 NormalizeWindDirection(const Mathematics::Vector2& windDirection);

    /// Computes Toksvig-style slope variance from a filtered normal's average length in [0, 1].
    static float32 ComputeNormalVariance(float32 averageNormalLength, float32 varianceScale = 1.0f);

    /// Broadens baseRoughness by normalVariance in squared-roughness space and clamps to [base, max].
    static float32 ApplyVarianceToRoughness(float32 baseRoughness,
                                            float32 normalVariance,
                                            float32 maxRoughness = 0.92f);

    /// Evaluates three advected wind gust envelope sheets, each bounded to [0, 1].
    static Mathematics::Vector3 EvaluateGustSheets(const Mathematics::Vector2& worldXZ,
                                                   const Mathematics::Vector2& windDirection,
                                                   float32 timeSeconds,
                                                   const OceanSurfaceDetailParams& params);

    /// Blends three gust sheet envelopes into a multiplier bounded by GustBaseGain and GustPeakGain.
    static float32 EvaluateGustMultiplier(const Mathematics::Vector3& sheetEnvelopes,
                                          const OceanSurfaceDetailParams& params);

    /// Evaluates normal variance, distance-and-grazing-broadened roughness, and wind gust modulation.
    static OceanSurfaceDetailSample Evaluate(float32 averageNormalLength,
                                             float32 distanceMeters,
                                             float32 viewDotNormal,
                                             const Mathematics::Vector2& worldXZ,
                                             const Mathematics::Vector2& windDirection,
                                             float32 timeSeconds,
                                             const OceanSurfaceDetailParams& params);
};

} // namespace GameEngine::Ocean
