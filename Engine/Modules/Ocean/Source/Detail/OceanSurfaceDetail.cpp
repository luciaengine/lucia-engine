#include "Ocean/OceanSurfaceDetail.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Ocean
{
namespace
{
constexpr float32 kMinAverageNormalLength = 0.01f;
constexpr float32 kMinDirectionLengthSq = 1.0e-8f;
constexpr float32 kMinGrazingDistanceMeters = 1.0f;
constexpr float64 kTwoPi = 2.0 * std::numbers::pi_v<float64>;

constexpr float32 kSheetBroadWeight = 0.52f;
constexpr float32 kSheetObliqueWeight = 0.31f;
constexpr float32 kSheetSquallWeight = 0.17f;

// Oblique sheet directions relative to (windDir, crossDir) keep interference non-repeating.
constexpr float64 kObliqueCos = 0.848048096156426;  // cos(32 deg)
constexpr float64 kObliqueSin = 0.529919264233205;  // sin(32 deg)
constexpr float64 kSquallCos = 0.754709580222772;   // cos(-41 deg)
constexpr float64 kSquallSin = -0.656059028990507;  // sin(-41 deg)

float32 EvaluateSheetWave(float64 projectionMeters,
                          float64 spatialFrequency,
                          float64 timeSeconds,
                          float64 temporalSpeed,
                          float64 phaseOffsetRadians)
{
    const float64 cycles = projectionMeters * spatialFrequency - timeSeconds * temporalSpeed;
    const float64 wrappedRadians = Math::Wrap(cycles * kTwoPi + phaseOffsetRadians, kTwoPi);
    const float32 wave = 0.5f + 0.5f * static_cast<float32>(std::sin(wrappedRadians));
    return Math::Clamp01(wave);
}
} // namespace

Mathematics::Vector2 OceanSurfaceDetail::NormalizeWindDirection(const Mathematics::Vector2& windDirection)
{
    if (!std::isfinite(windDirection.x) || !std::isfinite(windDirection.y))
        return Mathematics::Vector2(1.0f, 0.0f);
    const float32 lengthSq = windDirection.x * windDirection.x + windDirection.y * windDirection.y;
    if (lengthSq < kMinDirectionLengthSq)
        return Mathematics::Vector2(1.0f, 0.0f);
    const float32 invLength = 1.0f / std::sqrt(lengthSq);
    return Mathematics::Vector2(windDirection.x * invLength, windDirection.y * invLength);
}

float32 OceanSurfaceDetail::ComputeNormalVariance(float32 averageNormalLength, float32 varianceScale)
{
    if (!std::isfinite(averageNormalLength) || !std::isfinite(varianceScale) || varianceScale <= 0.0f)
        return 0.0f;
    const float32 clampedLength = std::clamp(averageNormalLength, kMinAverageNormalLength, 1.0f);
    const float32 rawVariance = (1.0f - clampedLength) / clampedLength;
    return rawVariance * varianceScale;
}

float32 OceanSurfaceDetail::ApplyVarianceToRoughness(float32 baseRoughness,
                                                     float32 normalVariance,
                                                     float32 maxRoughness)
{
    const float32 lowRoughness = std::isfinite(baseRoughness) ? Math::Clamp01(baseRoughness) : 0.0f;
    const float32 rawHigh = std::isfinite(maxRoughness) ? Math::Clamp01(maxRoughness) : 1.0f;
    const float32 highRoughness = std::max(rawHigh, lowRoughness);
    if (!std::isfinite(normalVariance) || normalVariance <= 0.0f)
        return lowRoughness;
    const float32 broadenedSq = lowRoughness * lowRoughness + normalVariance;
    const float32 broadened = std::sqrt(std::max(broadenedSq, 0.0f));
    return std::clamp(broadened, lowRoughness, highRoughness);
}

Mathematics::Vector3 OceanSurfaceDetail::EvaluateGustSheets(const Mathematics::Vector2& worldXZ,
                                                            const Mathematics::Vector2& windDirection,
                                                            float32 timeSeconds,
                                                            const OceanSurfaceDetailParams& params)
{
    const float64 posX = std::isfinite(worldXZ.x) ? static_cast<float64>(worldXZ.x) : 0.0;
    const float64 posZ = std::isfinite(worldXZ.y) ? static_cast<float64>(worldXZ.y) : 0.0;
    const float64 safeTime = std::isfinite(timeSeconds) ? static_cast<float64>(timeSeconds) : 0.0;
    const float64 baseFreq =
        std::isfinite(params.GustSpatialFrequency) ? std::max(static_cast<float64>(params.GustSpatialFrequency), 0.0) : 0.0;
    const float64 baseSpeed =
        std::isfinite(params.GustTemporalSpeed) ? static_cast<float64>(params.GustTemporalSpeed) : 0.0;

    const Mathematics::Vector2 unitWind = NormalizeWindDirection(windDirection);
    const float64 windX = static_cast<float64>(unitWind.x);
    const float64 windZ = static_cast<float64>(unitWind.y);
    const float64 crossX = -windZ;
    const float64 crossZ = windX;

    const float64 alongWind = posX * windX + posZ * windZ;
    const float64 acrossWind = posX * crossX + posZ * crossZ;

    const float64 obliqueProj = alongWind * kObliqueCos + acrossWind * kObliqueSin;
    const float64 squallProj = alongWind * kSquallCos + acrossWind * kSquallSin;

    const float32 broadSheet = EvaluateSheetWave(alongWind, baseFreq, safeTime, baseSpeed, 0.0);
    const float32 obliqueSheet = EvaluateSheetWave(obliqueProj, baseFreq * 1.73, safeTime, baseSpeed * 1.37, 1.9);
    const float32 squallSheet = EvaluateSheetWave(squallProj, baseFreq * 3.11, safeTime, baseSpeed * 2.19, 4.1);
    return Mathematics::Vector3(broadSheet, obliqueSheet, squallSheet);
}

float32 OceanSurfaceDetail::EvaluateGustMultiplier(const Mathematics::Vector3& sheetEnvelopes,
                                                   const OceanSurfaceDetailParams& params)
{
    const float32 rawBase = std::isfinite(params.GustBaseGain) ? std::max(params.GustBaseGain, 0.0f) : 1.0f;
    const float32 rawPeak = std::isfinite(params.GustPeakGain) ? std::max(params.GustPeakGain, 0.0f) : rawBase;
    const float32 minGain = std::min(rawBase, rawPeak);
    const float32 maxGain = std::max(rawBase, rawPeak);

    const float32 broad = std::isfinite(sheetEnvelopes.x) ? Math::Clamp01(sheetEnvelopes.x) : 0.5f;
    const float32 oblique = std::isfinite(sheetEnvelopes.y) ? Math::Clamp01(sheetEnvelopes.y) : 0.5f;
    const float32 squall = std::isfinite(sheetEnvelopes.z) ? Math::Clamp01(sheetEnvelopes.z) : 0.5f;

    const float32 blend =
        Math::Clamp01(broad * kSheetBroadWeight + oblique * kSheetObliqueWeight + squall * kSheetSquallWeight);
    return Math::Lerp(minGain, maxGain, blend);
}

OceanSurfaceDetailSample OceanSurfaceDetail::Evaluate(float32 averageNormalLength,
                                                      float32 distanceMeters,
                                                      float32 viewDotNormal,
                                                      const Mathematics::Vector2& worldXZ,
                                                      const Mathematics::Vector2& windDirection,
                                                      float32 timeSeconds,
                                                      const OceanSurfaceDetailParams& params)
{
    OceanSurfaceDetailSample sample{};
    const float32 normalVariance = ComputeNormalVariance(averageNormalLength, params.VarianceScale);
    const float32 safeDistance = std::isfinite(distanceMeters) ? std::max(distanceMeters, 0.0f) : 0.0f;
    const float32 safeRange = std::isfinite(params.GrazingDistanceMeters)
                                  ? std::max(params.GrazingDistanceMeters, kMinGrazingDistanceMeters)
                                  : kMinGrazingDistanceMeters;
    const float32 distanceFactor = Math::SmoothStep(0.0f, safeRange, safeDistance);
    const float32 safeViewDot = std::isfinite(viewDotNormal) ? Math::Clamp01(std::abs(viewDotNormal)) : 1.0f;
    const float32 grazingFactor = 1.0f - safeViewDot;
    const float32 safeBoost =
        std::isfinite(params.GrazingRoughnessBoost) ? Math::Clamp01(params.GrazingRoughnessBoost) : 0.0f;
    const float32 grazingRoughness = safeBoost * distanceFactor * (0.25f + 0.75f * grazingFactor * grazingFactor);

    sample.NormalVariance = normalVariance;
    sample.Roughness = ApplyVarianceToRoughness(params.BaseRoughness,
                                                normalVariance + grazingRoughness * grazingRoughness,
                                                params.MaxRoughness);
    sample.SheetEnvelopes = EvaluateGustSheets(worldXZ, windDirection, timeSeconds, params);
    sample.GustMultiplier = EvaluateGustMultiplier(sample.SheetEnvelopes, params);
    return sample;
}

} // namespace GameEngine::Ocean
