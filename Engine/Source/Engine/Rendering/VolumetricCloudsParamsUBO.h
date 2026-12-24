#pragma once

// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).

#include "Types/Types.h"

namespace GameEngine::Mathematics
{
struct Vector3Int;
}

namespace GameEngine::Engine::Renderer
{

// std140 layout shared by CloudParamsBlock in Includes/volumetric_clouds_common.glsl
// and VolumetricCloudsParamsUploadNode. Scalar members only (132 scalars = 528 bytes),
// so field order here IS the GPU ABI — keep in lockstep with CloudParamsBlock.
struct VolumetricCloudsParamsUBO
{
    // Legacy / PostProcessSettings compatibility prefix (0..220)
    float radius = 9000.0f;
    float altitude = 900.0f;
    float thickness = 1400.0f;
    int32 numStepsLight = 8;
    float stepSize = 11.0f;
    float rayOffsetStrength = 10.0f;
    float cloudScale = 0.18f;
    float densityMultiplier = 0.0f;
    float densityOffset = -5.2f;
    float shapeOffsetX = 0.0f;
    float shapeOffsetY = 0.0f;
    float shapeOffsetZ = 0.0f;
    float shapeWeightR = 1.0f;
    float shapeWeightG = 0.48f;
    float shapeWeightB = 0.15f;
    float shapeWeightA = 0.0f;
    float detailNoiseScale = 10.0f;
    float detailNoiseWeight = 0.1f;
    float detailWeightR = 1.0f;
    float detailWeightG = 0.5f;
    float detailWeightB = 0.25f;
    float detailOffsetX = 0.0f;
    float detailOffsetY = 0.0f;
    float detailOffsetZ = 0.0f;
    float lightAbsorptionThroughCloud = 1.0f;
    float lightAbsorptionTowardSun = 1.0f;
    float darknessThreshold = 0.2f;
    float phaseForward = 0.83f;
    float phaseBack = 0.3f;
    float phaseBase = 0.8f;
    float phaseFactor = 0.15f;
    float timeScale = 1.0f;
    float baseSpeed = 0.25f;
    float detailSpeed = 0.5f;
    float sunDirX = 0.35f;
    float sunDirY = 0.65f;
    float sunDirZ = 0.68f;
    float sunColorR = 1.0f;
    float sunColorG = 0.9f;
    float sunColorB = 0.8f;
    float sunIntensity = 1.0f;
    float historyWeight = 0.85f;
    // The noise coordinates of the view's render origin (FillVolumetricCloudsNoiseOrigin), per noise volume.
    float shapeOriginX = 0.0f;
    float shapeOriginY = 0.0f;
    float shapeOriginZ = 0.0f;
    float detailOriginX = 0.0f;
    float detailOriginY = 0.0f;
    float detailOriginZ = 0.0f;
    // Active thunderstorm lightning illumination in render-origin-relative space.
    float lightningPosX = 0.0f;
    float lightningPosY = 0.0f;
    float lightningPosZ = 0.0f;
    float lightningRadius = 0.0f;
    float lightningColorR = 0.0f;
    float lightningColorG = 0.0f;
    float lightningColorB = 0.0f;
    float lightningIntensity = 0.0f;

    // Tailfin runtime parameters (224..444)
    float cloudBase = 900.0f;
    float cloudTop = 2300.0f;
    float cloudCoverage = 0.42f;
    float cloudDensityMult = 0.0f;
    float cloudSigma = 1.22f;
    float overcastMix = 0.0f;
    float stormDarkening = 0.0f;
    float sunVisibility = 1.0f;
    float skyCover = 0.0f;
    float rainColumn = 0.0f;
    float aerialExtinction = 0.0000105f;
    float heroClearance = 0.0f;
    float heroClearPosX = 0.0f;
    float heroClearPosZ = 0.0f;
    float imcCoreStrength = 0.0f;
    float localInCloud = 0.0f;

    float windOffsetRelX = 0.0f;
    float windOffsetRelZ = 0.0f;
    float windAdvectStepX = 0.0f;
    float windAdvectStepZ = 0.0f;
    float nearCenterRelX = 0.0f;
    float nearCenterRelZ = 0.0f;
    float farCenterRelX = 0.0f;
    float farCenterRelZ = 0.0f;
    float cascadeBaseY = 550.0f;
    float cascadeHeightY = 1960.0f;
    float subpixelX = 0.0f;
    float subpixelY = 0.0f;
    float temporalFrame = 0.0f;
    float motionFactor = 0.0f;
    float earthHorizonDip = 0.0f;
    float shaderAnimationTime = 0.0f;

    float zenithColorR = 0.08f;
    float zenithColorG = 0.22f;
    float zenithColorB = 0.55f;
    float midSkyColorR = 0.14f;
    float midSkyColorG = 0.36f;
    float midSkyColorB = 0.72f;
    float horizonColorR = 0.48f;
    float horizonColorG = 0.68f;
    float horizonColorB = 0.88f;
    float horizonWarmColorR = 0.85f;
    float horizonWarmColorG = 0.88f;
    float horizonWarmColorB = 0.92f;
    float cloudTopAmbientR = 0.35f;
    float cloudTopAmbientG = 0.52f;
    float cloudTopAmbientB = 0.78f;
    float cloudBaseAmbientR = 0.16f;
    float cloudBaseAmbientG = 0.24f;
    float cloudBaseAmbientB = 0.38f;
    float groundBounceColorR = 0.12f;
    float groundBounceColorG = 0.14f;
    float groundBounceColorB = 0.12f;
    float lightningAxisX = 0.0f;
    float lightningAxisY = -1.0f;
    float lightningAxisZ = 0.0f;

    // Quality tier controls (448..460)
    int32 marchMaxSteps = 48;
    float marchStepScale = 1.0f;
    float detailLodScale = 1.0f;
    float localLightDist = 4500.0f;

    // Toroidal cascade origins & wind-driven internal cloud motion (464..524)
    float nearOriginRelX = 0.0f;
    float nearOriginRelZ = 0.0f;
    float farOriginRelX = 0.0f;
    float farOriginRelZ = 0.0f;
    float cloudFlowX = 0.0f;
    float cloudFlowY = 0.0f;
    float cloudFlowZ = 0.0f;
    float cloudFlowW = 0.0f;
    float cloudFlowStepX = 0.0f;
    float cloudFlowStepY = 0.0f;
    float cloudFlowStepZ = 0.0f;
    float cloudFlowStepW = 0.0f;
    float cloudEddyX = 0.0f;
    float cloudEddyY = 0.0f;
    float cloudEddyZ = 0.0f;
    float cloudEddyW = 0.13f;
};

static_assert(sizeof(VolumetricCloudsParamsUBO) == 528,
              "VolumetricCloudsParamsUBO must be 528 bytes");

/// Noise tiles per meter of the cloud shape volume at CloudScale 1. Mirror of kBaseScale in
/// volumetric_clouds_march.frag.
inline constexpr float64 kVolumetricCloudsNoiseFrequency = 1.0 / 1000.0;

void FillVolumetricCloudsParamsUBO(const struct PostProcessSettings& settings,
                                   VolumetricCloudsParamsUBO& out);

/// Writes the noise coordinates of a render origin sector for the shape and the detail volume.
void FillVolumetricCloudsNoiseOrigin(const Mathematics::Vector3Int& renderOriginSector,
                                     VolumetricCloudsParamsUBO& out);

} // namespace GameEngine::Engine::Renderer
