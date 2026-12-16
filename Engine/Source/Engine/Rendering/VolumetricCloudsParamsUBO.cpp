// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).

#include "Engine/Rendering/VolumetricCloudsParamsUBO.h"

#include "Engine/Rendering/PostProcessSettings.h"
#include "Mathematics/Vector3Int.h"
#include "Mathematics/WorldPosition.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{
namespace
{

float SmoothstepScalar(float edge0, float edge1, float x)
{
    const float denom = edge1 - edge0;
    if (std::abs(denom) < 1e-6f)
        return x >= edge1 ? 1.0f : 0.0f;
    const float t = std::clamp((x - edge0) / denom, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

void FillVolumetricCloudsParamsUBO(const PostProcessSettings& settings,
                                   VolumetricCloudsParamsUBO& out)
{
    out.radius = settings.CloudsRadius;
    out.altitude = settings.CloudsAltitude;
    out.thickness = settings.CloudsThickness;
    out.numStepsLight = settings.CloudsNumStepsLight;
    out.stepSize = settings.CloudsStepSize;
    out.rayOffsetStrength = settings.CloudsRayOffsetStrength;
    out.cloudScale = settings.CloudsScale;
    out.densityMultiplier = settings.CloudsDensityMultiplier;
    out.densityOffset = settings.CloudsDensityOffset;
    out.shapeOffsetX = settings.CloudsShapeOffsetX;
    out.shapeOffsetY = settings.CloudsShapeOffsetY;
    out.shapeOffsetZ = settings.CloudsShapeOffsetZ;
    out.shapeWeightR = settings.CloudsShapeWeightR;
    out.shapeWeightG = settings.CloudsShapeWeightG;
    out.shapeWeightB = settings.CloudsShapeWeightB;
    out.shapeWeightA = settings.CloudsShapeWeightA;
    out.detailNoiseScale = settings.CloudsDetailScale;
    out.detailNoiseWeight = settings.CloudsDetailWeight;
    out.detailWeightR = settings.CloudsDetailWeightR;
    out.detailWeightG = settings.CloudsDetailWeightG;
    out.detailWeightB = settings.CloudsDetailWeightB;
    out.detailOffsetX = settings.CloudsDetailOffsetX;
    out.detailOffsetY = settings.CloudsDetailOffsetY;
    out.detailOffsetZ = settings.CloudsDetailOffsetZ;
    out.lightAbsorptionThroughCloud = settings.CloudsAbsorptionThroughCloud;
    out.lightAbsorptionTowardSun = settings.CloudsAbsorptionTowardSun;
    out.darknessThreshold = settings.CloudsDarknessThreshold;
    out.phaseForward = settings.CloudsPhaseForward;
    out.phaseBack = settings.CloudsPhaseBack;
    out.phaseBase = settings.CloudsPhaseBase;
    out.phaseFactor = settings.CloudsPhaseFactor;
    out.timeScale = settings.CloudsTimeScale;
    out.baseSpeed = settings.CloudsBaseSpeed;
    out.detailSpeed = settings.CloudsDetailSpeed;
    out.historyWeight = settings.CloudsHistoryWeight;

    // Derive Tailfin's physically based controls from Lucia's PostProcessSettings.
    const float thickness = std::max(settings.CloudsThickness, 1.0f);
    out.cloudBase = settings.CloudsAltitude;
    out.cloudTop = settings.CloudsAltitude + thickness;

    const float baseMargin = std::min(400.0f, thickness * 0.25f);
    const float topMargin = std::min(280.0f, thickness * 0.15f);
    out.cascadeBaseY = out.cloudBase - baseMargin;
    out.cascadeHeightY = std::max(out.cloudTop - out.cascadeBaseY + topMargin, 100.0f);

    out.cloudCoverage = std::clamp(0.50f + (settings.CloudsDensityOffset + 4.5f) * 0.14f, 0.06f, 0.98f);
    out.cloudDensityMult = 0.0235f * std::max(settings.CloudsDensityMultiplier, 0.0f);
    out.cloudSigma = std::max(0.1f, settings.CloudsAbsorptionThroughCloud * 1.22f);

    const float sunAbsStorm = SmoothstepScalar(1.05f, 1.85f, settings.CloudsAbsorptionTowardSun);
    const float darkFloorStorm = 1.0f - SmoothstepScalar(0.14f, 0.34f, settings.CloudsDarknessThreshold);
    out.stormDarkening = std::clamp(sunAbsStorm * 0.7f + darkFloorStorm * 0.45f, 0.0f, 1.0f);

    const float highCover = SmoothstepScalar(0.58f, 0.90f, out.cloudCoverage);
    const float stratusHint = (settings.CloudsDensityOffset > -3.8f && settings.CloudsAbsorptionTowardSun < 1.5f)
                                  ? 0.90f
                                  : 0.22f;
    out.overcastMix = std::clamp(highCover * stratusHint, 0.0f, 0.98f);
    out.skyCover = out.overcastMix;
    out.sunVisibility = std::clamp(1.0f - out.overcastMix * 0.75f - out.stormDarkening * 0.15f, 0.05f, 1.0f);
    out.rainColumn = std::clamp(settings.LensRainIntensity, 0.0f, 1.0f);
    out.aerialExtinction = 0.0000068f + (0.000022f - 0.0000068f) * std::max(out.overcastMix, out.stormDarkening * 0.7f);
    out.heroClearance = 0.0f;
    out.imcCoreStrength = 0.0f;
    out.localInCloud = 0.0f;
}

void FillVolumetricCloudsNoiseOrigin(const Mathematics::Vector3Int& renderOriginSector,
                                     VolumetricCloudsParamsUBO& out)
{
    const float64 shapeFrequency = kVolumetricCloudsNoiseFrequency * static_cast<float64>(out.cloudScale);
    const float64 detailFrequency = shapeFrequency * static_cast<float64>(out.detailNoiseScale);
    using Mathematics::SectorOriginPatternCoordinate;
    out.shapeOriginX = SectorOriginPatternCoordinate(renderOriginSector.X, shapeFrequency);
    out.shapeOriginY = SectorOriginPatternCoordinate(renderOriginSector.Y, shapeFrequency);
    out.shapeOriginZ = SectorOriginPatternCoordinate(renderOriginSector.Z, shapeFrequency);
    out.detailOriginX = SectorOriginPatternCoordinate(renderOriginSector.X, detailFrequency);
    out.detailOriginY = SectorOriginPatternCoordinate(renderOriginSector.Y, detailFrequency);
    out.detailOriginZ = SectorOriginPatternCoordinate(renderOriginSector.Z, detailFrequency);
}

} // namespace GameEngine::Engine::Renderer
