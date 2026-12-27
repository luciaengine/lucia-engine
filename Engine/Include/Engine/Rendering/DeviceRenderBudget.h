#pragma once

#include "Components/Rendering/PostProcessEffects/ShadowSettingsEffect.h"
#include "Components/Rendering/SurfaceBlend.h"
#include "Engine/Rendering/AmbientOcclusion/GtaoQuality.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/ResolvedPathTracingSettings.h"
#include "Engine/Rendering/ResolvedShadowSettings.h"
#include "Mathematics/Interpolation.h"
#include "Types/Types.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace GameEngine::Engine::Renderer
{

/// Ranks directional shadow filter modes strictly by GPU sampling cost.
/// Needed because DirectionalShadowFilter enum integers are not cost-ordered.
inline constexpr int ShadowFilterCostRank(Components::DirectionalShadowFilter filter)
{
    switch (filter)
    {
    case Components::DirectionalShadowFilter::Grid3x3:
        return 0;
    case Components::DirectionalShadowFilter::Grid5x5:
        return 1;
    case Components::DirectionalShadowFilter::PoissonPCF:
        return 2;
    case Components::DirectionalShadowFilter::DilatedPCF:
        return 3;
    case Components::DirectionalShadowFilter::PCSS:
        return 4;
    case Components::DirectionalShadowFilter::MSM4:
        return 5;
    }
    return 2;
}

/// Lightweight per-frame rendering quality ceiling applied non-destructively to
/// live extraction and render features by DeviceProfileManager and Editor Device Preview.
/// Keeps RenderServices free of any dependency on DeviceTierProfile.h.
struct DeviceRenderBudget
{
    // Ray tracing caps
    bool RayTracingEnabled = true;
    bool RayTracingShadowsAllowed = true;
    Components::RayTracedShadowQuality RayTracingShadowQuality = Components::RayTracedShadowQuality::Quality;
    bool RayTracingAoAllowed = true;
    uint32 RayTracingAoSamplesPerPixel = 2u;
    bool RayTracingReflectionsAllowed = true;
    uint8 RayTracingReflectionMode = 2u; // 0 = ScreenSpace, 1 = RayTraced, 2 = Hybrid
    uint32 RayTracingReflectionSamplesPerPixel = 2u;
    bool RayTracingPathTracingAllowed = true;
    uint32 RayTracingPathTracingMaxBounces = 4u;
    uint32 RayTracingPathTracingSamplesPerPixel = 2u;
    uint32 RayTracingPathTracingMaxDenoisePasses = 3u;

    // Volumetric fog & fog glow
    bool VolumetricFogEnabled = true;
    uint32 VolumetricFogXyCellSizePixels = 8u;
    uint32 VolumetricFogZSliceCount = 128u;
    float VolumetricFogMaxDistanceScale = 1.0f;
    bool VolumetricFogTemporalEnabled = true;
    bool VolumetricFogFilterEnabled = true;
    bool FogGlowAllowed = true;
    int32 FogGlowMaxQuality = 2;
    int32 FogGlowMaxOctaves = 6;

    // Volumetric clouds
    bool VolumetricCloudsAllowed = true;
    int32 VolumetricCloudsMaxQuality = 3;

    // Rain
    bool RainEnabled = true;
    float RainIntensityScale = 1.0f;
    bool LensRainAllowed = true;

    // Screen-space & post-process effects
    bool SsrAllowed = true;
    int32 SsrMaxSteps = 64;
    int32 SsrMaxSampleQuality = 2;
    bool SsrMultiBounceAllowed = true;
    bool AoAllowed = true;
    GtaoQuality AmbientOcclusionQuality = GtaoQuality::Ultra;
    int32 BloomMaxOctaves = 6;
    bool BloomDepthVeilAllowed = true;
    bool DofAllowed = true;
    int32 DofMaxSamplingQuality = 2;
    bool MotionBlurAllowed = true;
    int32 MotionBlurMaxSamples = 16;
    bool SubsurfaceAllowed = true;
    int32 SubsurfaceMaxHalfKernelTaps = 8;
    Components::SurfaceBlendQuality SurfaceBlendQuality = Components::SurfaceBlendQuality::Ultra;

    // Directional shadows
    Components::DirectionalShadowFilter ShadowFilter = Components::DirectionalShadowFilter::PCSS;
    float ShadowDistanceScale = 1.0f;
    bool ScreenSpaceShadowsAllowed = true;
    bool DistanceFieldShadowsAllowed = true;
    bool DistanceFieldAoAllowed = true;

    // Ocean (0 = Low, 1 = Medium, 2 = High, matching Ocean::OceanQuality)
    uint32 OceanQuality = 2u;
    uint32 OceanGeometryDownSampleFactor = 1u;
    bool OceanPlanarReflectionsAllowed = true;
    bool OceanRefractionAllowed = true;
    bool OceanUnderwaterCausticsAllowed = true;

    // Terrain grass
    float GrassDensityScale = 1.0f;
    float GrassDistanceScale = 1.0f;
    bool GrassCastShadows = true;
    float GrassSwayDistanceScale = 1.0f;

    void ApplyTo(PostProcessSettings& pp) const
    {
        // Volumetric fog
        if (!VolumetricFogEnabled)
        {
            pp.VolumetricFogIntensity = 0.0f;
            pp.VolumetricFogDensity = 0.0f;
        }
        else
        {
            pp.VolumetricFogXYCellSizePixels =
                std::max(pp.VolumetricFogXYCellSizePixels, static_cast<int32>(std::clamp(VolumetricFogXyCellSizePixels, 1u, 64u)));
            pp.VolumetricFogZSliceCount =
                std::min(pp.VolumetricFogZSliceCount, static_cast<int32>(std::clamp(VolumetricFogZSliceCount, 8u, 256u)));
            pp.VolumetricFogMaxDistance =
                std::max(0.01f, pp.VolumetricFogMaxDistance * std::clamp(VolumetricFogMaxDistanceScale, 0.1f, 1.0f));
            pp.VolumetricFogTemporalEnabled = (pp.VolumetricFogTemporalEnabled != 0 && VolumetricFogTemporalEnabled) ? 1 : 0;
        }

        // Fog glow
        if (!FogGlowAllowed)
        {
            pp.FogGlowEnabled = 0;
            pp.FogGlowIntensity = 0.0f;
        }
        else
        {
            pp.FogGlowQuality = std::min(pp.FogGlowQuality, std::clamp(FogGlowMaxQuality, 0, 2));
            pp.FogGlowOctaves = std::min(pp.FogGlowOctaves, std::clamp(FogGlowMaxOctaves, 1, 6));
        }

        // Volumetric clouds
        if (!VolumetricCloudsAllowed)
        {
            pp.CloudsDensityMultiplier = 0.0f;
        }
        else
        {
            pp.CloudsQuality = std::min(pp.CloudsQuality, std::clamp(VolumetricCloudsMaxQuality, 0, 3));
        }

        // Rain
        if (!RainEnabled)
        {
            pp.RainSettingsActive = 0;
            pp.RainIntensity = 0.0f;
            pp.LensRainIntensity = 0.0f;
        }
        else
        {
            const float rainScale = Math::Clamp01(RainIntensityScale);
            pp.RainIntensity *= rainScale;
            if (!LensRainAllowed)
                pp.LensRainIntensity = 0.0f;
            else
                pp.LensRainIntensity *= rainScale;
        }

        // Screen-space & ray-traced reflections
        if (!SsrAllowed)
        {
            pp.SSSRIntensity = 0.0f;
            pp.ReflectionMode = 0;
        }
        else
        {
            pp.SSSRMaxSteps = std::min(pp.SSSRMaxSteps, std::max(0, SsrMaxSteps));
            pp.SSSRSampleQuality = std::min(pp.SSSRSampleQuality, std::clamp(SsrMaxSampleQuality, 0, 2));
            if (!SsrMultiBounceAllowed)
                pp.SSSRMultiBounce = 0;
            if (!RayTracingEnabled || !RayTracingReflectionsAllowed || RayTracingReflectionMode == 0u)
                pp.ReflectionMode = 0;
            else
                pp.ReflectionMode = std::min<int32>(pp.ReflectionMode, static_cast<int32>(RayTracingReflectionMode));
        }

        // Ambient occlusion
        if (!AoAllowed)
        {
            pp.AOIntensity = 0.0f;
            pp.AOMode = 0;
        }
        else if (!RayTracingEnabled || !RayTracingAoAllowed)
        {
            pp.AOMode = 0;
            pp.AORtSamplesPerPixel = 0;
        }
        else
        {
            pp.AORtSamplesPerPixel =
                std::min(pp.AORtSamplesPerPixel, static_cast<int32>(std::max(1u, RayTracingAoSamplesPerPixel)));
        }

        // Bloom
        pp.BloomOctaves = std::min(pp.BloomOctaves, std::clamp(BloomMaxOctaves, 1, 8));
        if (!BloomDepthVeilAllowed)
            pp.BloomDepthVeilEnabled = 0;

        // Depth of field
        if (!DofAllowed)
            pp.DofIntensity = 0.0f;
        else
            pp.DofSamplingQuality = std::min(pp.DofSamplingQuality, std::clamp(DofMaxSamplingQuality, 0, 2));

        // Motion blur
        if (!MotionBlurAllowed)
            pp.MotionBlurIntensity = 0.0f;
        else
            pp.MotionBlurSampleCount = std::min(pp.MotionBlurSampleCount, std::max(1, MotionBlurMaxSamples));

        // Subsurface scattering
        if (!SubsurfaceAllowed)
            pp.SubsurfaceScatterScale = 0.0f;
        else
            pp.SubsurfaceHalfKernelTaps = std::min(pp.SubsurfaceHalfKernelTaps, std::max(1, SubsurfaceMaxHalfKernelTaps));

        // Surface blend
        pp.SurfaceBlendQuality = std::min(pp.SurfaceBlendQuality, static_cast<int32>(SurfaceBlendQuality));
    }

    void ApplyTo(ResolvedShadowSettings& shadows, bool deviceSupportsRT = true) const
    {
        if (shadows.Mode == Components::DirectionalShadowMode::RayTraced &&
            (!RayTracingEnabled || !RayTracingShadowsAllowed || !deviceSupportsRT))
        {
            shadows.Mode = Components::DirectionalShadowMode::Cascades;
        }
        if (static_cast<uint32>(shadows.RayTracedQuality) > static_cast<uint32>(RayTracingShadowQuality))
            shadows.RayTracedQuality = RayTracingShadowQuality;
        if (ShadowFilterCostRank(shadows.Filter) > ShadowFilterCostRank(ShadowFilter))
            shadows.Filter = ShadowFilter;
        shadows.MaxShadowDistance =
            std::max(1.0f, shadows.MaxShadowDistance * std::clamp(ShadowDistanceScale, 0.1f, 1.0f));
        shadows.ScreenSpaceShadows = shadows.ScreenSpaceShadows && ScreenSpaceShadowsAllowed;
        shadows.DistanceFieldShadows = shadows.DistanceFieldShadows && DistanceFieldShadowsAllowed;
        shadows.DistanceFieldAO = shadows.DistanceFieldAO && DistanceFieldAoAllowed;
    }

    void ApplyTo(ResolvedPathTracingSettings& pt) const
    {
        if (!RayTracingEnabled || !RayTracingPathTracingAllowed)
        {
            pt.Enabled = false;
            return;
        }
        pt.MaxBounces = std::clamp(pt.MaxBounces, 0, static_cast<int32>(RayTracingPathTracingMaxBounces));
        pt.SamplesPerPixel =
            std::clamp(pt.SamplesPerPixel, 1, static_cast<int32>(std::max(1u, RayTracingPathTracingSamplesPerPixel)));
        pt.DenoiseIterations =
            std::clamp(pt.DenoiseIterations, 0, static_cast<int32>(RayTracingPathTracingMaxDenoisePasses));
    }

    bool operator==(const DeviceRenderBudget&) const = default;
};

} // namespace GameEngine::Engine::Renderer
