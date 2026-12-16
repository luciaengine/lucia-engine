#include "PerformanceBudget/PerformanceBudgetModel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace GameEngine::Editor
{
namespace
{

constexpr double kBytesPerMiB = 1024.0 * 1024.0;
constexpr double kMiBPerGiB = 1024.0;

constexpr std::array<PlatformProfile, 2> kProfiles = {{
    {
        TargetPlatform::SteamDeck,
        "steam_deck",
        "Steam Deck",
        "800p · RDNA 2 8 CU · 16 GB Unified",
        1.8f,       // BaselineFrameMs
        2048.0f,    // TargetVramMiB (matches MaterialMipBudget::ForPlatform)
        150000.0f,  // TrianglesPerMs
        220.0f,     // DrawCallsPerMs
        0.08f,      // RenderPassMs
        0.015f,     // BarrierMs
        0.75f,      // ShadowCascadeMs
        1.15f,      // PunctualShadowLightMs
        0.35f,      // ShadowCasterPerHundredMs
        0.12f,      // ActiveLightMs
        0.85f,      // PostProcessVolumeMs
        2.20f,      // PlanarReflectionMs
        0.25f,      // ReflectionProbeMs
        2.10f,      // DdgiVolumeMs
        1.30f,      // ForestStandMs
        0.06f,      // SkinnedMeshMs
        2.40f,      // GaussianSplatMs
        0.04f,      // DecalMs
        0.40f,      // PhysicsBodyPerHundredMs
        0.35f,      // EntityPerThousandMs
        4.5f,       // VramOverrunPenaltyMsPerGiB
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::SteamMachine,
        "steam_machine",
        "Steam Machine",
        "1080p–4K · RDNA 3 28 CU · 8 GB VRAM",
        0.9f,       // BaselineFrameMs
        6144.0f,    // TargetVramMiB
        550000.0f,  // TrianglesPerMs
        550.0f,     // DrawCallsPerMs
        0.03f,      // RenderPassMs
        0.006f,     // BarrierMs
        0.25f,      // ShadowCascadeMs
        0.38f,      // PunctualShadowLightMs
        0.12f,      // ShadowCasterPerHundredMs
        0.04f,      // ActiveLightMs
        0.30f,      // PostProcessVolumeMs
        0.75f,      // PlanarReflectionMs
        0.09f,      // ReflectionProbeMs
        0.70f,      // DdgiVolumeMs
        0.45f,      // ForestStandMs
        0.025f,     // SkinnedMeshMs
        0.85f,      // GaussianSplatMs
        0.015f,     // DecalMs
        0.18f,      // PhysicsBodyPerHundredMs
        0.15f,      // EntityPerThousandMs
        2.2f,       // VramOverrunPenaltyMsPerGiB
        true,       // SupportsRayQuery
        true,       // SupportsPathTracing
        8,          // MaxMsaaSamples
    },
}};

constexpr std::array<ResolutionPreset, 6> kResolutionPresets = {{
    {TargetResolution::Native, "native", "Platform Default", 0, 0},
    {TargetResolution::P720, "720p", "720p (1280x720)", 1280, 720},
    {TargetResolution::P800, "800p", "800p (1280x800)", 1280, 800},
    {TargetResolution::P1080, "1080p", "1080p (1920x1080)", 1920, 1080},
    {TargetResolution::P1440, "1440p", "1440p (2560x1440)", 2560, 1440},
    {TargetResolution::P2160, "2160p", "4K (3840x2160)", 3840, 2160},
}};

BudgetSeverity CategorySeverity(float sharePercent)
{
    if (sharePercent >= 35.0f)
        return BudgetSeverity::OverBudget;
    if (sharePercent >= 20.0f)
        return BudgetSeverity::Tight;
    return BudgetSeverity::Good;
}

float ComputeLikelihoodPercent(float usageRatio)
{
    if (usageRatio <= 0.0f)
        return 100.0f;
    if (usageRatio <= 0.65f)
        return 100.0f - (usageRatio / 0.65f) * 5.0f;
    if (usageRatio <= 1.0f)
        return 95.0f - ((usageRatio - 0.65f) / 0.35f) * 40.0f;
    return std::clamp(50.0f / std::pow(usageRatio, 1.5f), 2.0f, 50.0f);
}

std::string FormatCount(std::uint64_t value)
{
    if (value >= 1000000ull)
        return std::format("{:.2f}M", static_cast<double>(value) / 1000000.0);
    if (value >= 1000ull)
        return std::format("{:.1f}K", static_cast<double>(value) / 1000.0);
    return std::format("{}", value);
}

CostCategoryBreakdown MakeCategory(std::string name,
                                   float estimatedMs,
                                   float budgetMs,
                                   std::string metricsSummary,
                                   std::string reductionTip)
{
    const float sharePercent = budgetMs > 0.0f ? (estimatedMs / budgetMs) * 100.0f : 0.0f;
    CostCategoryBreakdown breakdown;
    breakdown.Name = std::move(name);
    breakdown.EstimatedMs = estimatedMs;
    breakdown.ShareOfBudgetPercent = sharePercent;
    breakdown.MetricsSummary = std::move(metricsSummary);
    breakdown.ReductionTip = std::move(reductionTip);
    breakdown.Severity = CategorySeverity(sharePercent);
    return breakdown;
}

} // namespace

const PlatformProfile* FindPlatformProfile(TargetPlatform platform)
{
    for (const PlatformProfile& profile : kProfiles)
    {
        if (profile.Platform == platform)
            return &profile;
    }
    return nullptr;
}

std::string_view PlatformId(TargetPlatform platform)
{
    if (const PlatformProfile* profile = FindPlatformProfile(platform))
        return profile->Id;
    return "none";
}

TargetPlatform ParsePlatformId(std::string_view id)
{
    if (id == "steam_deck")
        return TargetPlatform::SteamDeck;
    if (id == "steam_machine")
        return TargetPlatform::SteamMachine;
    return TargetPlatform::None;
}

const ResolutionPreset* FindResolutionPreset(TargetResolution resolution)
{
    for (const ResolutionPreset& preset : kResolutionPresets)
    {
        if (preset.Resolution == resolution)
            return &preset;
    }
    return nullptr;
}

TargetResolution DefaultResolutionForPlatform(TargetPlatform platform)
{
    switch (platform)
    {
    case TargetPlatform::SteamDeck:
        return TargetResolution::P800;
    case TargetPlatform::SteamMachine:
    case TargetPlatform::None:
    default:
        return TargetResolution::P1080;
    }
}

TargetResolution ResolveEffectiveResolution(TargetPlatform platform, TargetResolution requested)
{
    if (requested == TargetResolution::Native)
        return DefaultResolutionForPlatform(platform);
    return FindResolutionPreset(requested) ? requested : DefaultResolutionForPlatform(platform);
}

std::string_view ResolutionId(TargetResolution resolution)
{
    if (const ResolutionPreset* preset = FindResolutionPreset(resolution))
        return preset->Id;
    return "native";
}

TargetResolution ParseResolutionId(std::string_view id)
{
    for (const ResolutionPreset& preset : kResolutionPresets)
    {
        if (preset.Id == id)
            return preset.Resolution;
    }
    return TargetResolution::Native;
}

int ClampTargetFps(int fps)
{
    return std::clamp(fps, kMinTargetFps, kMaxTargetFps);
}

PerformanceBudgetReport EvaluatePerformanceBudget(TargetPlatform platform,
                                                  int targetFps,
                                                  const PerformanceBudgetSample& sample,
                                                  TargetResolution resolution)
{
    PerformanceBudgetReport report;
    report.Platform = platform;
    report.RequestedResolution = resolution;
    report.EffectiveResolution = ResolveEffectiveResolution(platform, resolution);
    if (const ResolutionPreset* effectivePreset = FindResolutionPreset(report.EffectiveResolution))
    {
        report.ResolutionWidth = effectivePreset->Width;
        report.ResolutionHeight = effectivePreset->Height;
    }
    report.TargetFps = ClampTargetFps(targetFps);
    report.BudgetMs = 1000.0f / static_cast<float>(report.TargetFps);
    report.TopHeavyMeshes = sample.TopHeavyMeshes;

    const PlatformProfile* profile = FindPlatformProfile(platform);
    if (!profile)
        return report;

    const ResolutionPreset* nativePreset = FindResolutionPreset(DefaultResolutionForPlatform(platform));
    const double nativePixels = (nativePreset && nativePreset->Width > 0 && nativePreset->Height > 0)
        ? static_cast<double>(nativePreset->Width) * static_cast<double>(nativePreset->Height)
        : 1920.0 * 1080.0;
    const double effectivePixels = (report.ResolutionWidth > 0 && report.ResolutionHeight > 0)
        ? static_cast<double>(report.ResolutionWidth) * static_cast<double>(report.ResolutionHeight)
        : nativePixels;
    const float pixelScale = std::clamp(static_cast<float>(effectivePixels / nativePixels), 0.35f, 10.0f);
    const float pixelBoundFactor = 0.25f + 0.75f * pixelScale;
    const float shadingFactor = 0.55f + 0.45f * pixelScale;

    // 1. Geometry & Meshes
    const float geometryMs =
        (static_cast<float>(sample.EstimatedSceneTriangles) / profile->TrianglesPerMs +
         static_cast<float>(sample.SkinnedMeshCount) * profile->SkinnedMeshMs) *
            shadingFactor +
        static_cast<float>(sample.GaussianSplatCount) * profile->GaussianSplatMs * pixelBoundFactor;
    std::string geometryTip;
    if (sample.HighPolyMeshesWithoutLodCount > 0)
    {
        geometryTip = std::format(
            "Enable Auto-LOD or import lower LODs on {} high-poly mesh(es) without LODs, and simplify dense geometry.",
            sample.HighPolyMeshesWithoutLodCount);
    }
    else if (sample.GaussianSplatCount > 0)
    {
        geometryTip = "Reduce Gaussian splat count or max SH degree, and enable mesh LODs on dense assets.";
    }
    else
    {
        geometryTip = "Merge static background meshes, tighten LOD transition distances, or lower submesh triangle density.";
    }
    const std::string geometryMetrics = std::format(
        "{} tris · {} meshes · {} skinned",
        FormatCount(sample.EstimatedSceneTriangles),
        sample.MeshRendererCount,
        sample.SkinnedMeshCount);

    // 2. Shadows & Lighting
    const float shadowsLightingMs =
        (static_cast<float>(sample.DirectionalShadowCascades) * profile->ShadowCascadeMs +
         static_cast<float>(sample.PunctualShadowLightCount) * profile->PunctualShadowLightMs +
         (static_cast<float>(sample.ShadowCastingMeshCount) / 100.0f) * profile->ShadowCasterPerHundredMs +
         static_cast<float>(sample.ActiveLightCount) * profile->ActiveLightMs +
         static_cast<float>(sample.DdgiVolumeCount) * profile->DdgiVolumeMs) *
        shadingFactor;
    std::string shadowsTip;
    if (sample.PunctualShadowLightCount > 0)
    {
        shadowsTip = std::format(
            "Disable CastsShadows on {} punctual light(s) or drop their ShadowResolutionTier to Low (256).",
            sample.PunctualShadowLightCount);
    }
    else if (sample.DirectionalShadowCascades > 2)
    {
        shadowsTip = std::format(
            "Reduce directional CascadeCount from {} to 2–3 and set small props' ShadowCasting to Off.",
            sample.DirectionalShadowCascades);
    }
    else if (sample.DdgiVolumeCount > 0)
    {
        shadowsTip = "Use Half/Quarter DDGI glossy resolve scale or fewer dynamic probe updates, and disable shadows on small meshes.";
    }
    else
    {
        shadowsTip = "Disable ShadowCasting on small props and reduce active overlapping lights.";
    }
    const std::string shadowsMetrics = std::format(
        "{} lights · {} dir cascades · {} punctual shadow · {} casters",
        sample.ActiveLightCount,
        sample.DirectionalShadowCascades,
        sample.PunctualShadowLightCount,
        sample.ShadowCastingMeshCount);

    // 3. Draw Calls & Passes
    const std::uint32_t effectiveDrawCalls = std::max(sample.DrawCalls, sample.MeshRendererCount);
    const float drawPassesMs =
        profile->BaselineFrameMs * pixelBoundFactor +
        static_cast<float>(effectiveDrawCalls) / profile->DrawCallsPerMs +
        static_cast<float>(sample.RenderPasses) * profile->RenderPassMs +
        static_cast<float>(sample.RenderBarriers) * profile->BarrierMs +
        static_cast<float>(sample.DecalCount) * profile->DecalMs * pixelBoundFactor;
    const std::string drawMetrics = std::format(
        "{} draws · {} passes · {} decals",
        effectiveDrawCalls,
        sample.RenderPasses,
        sample.DecalCount);
    const std::string drawTip = sample.DecalCount > 8
        ? "Consolidate materials to increase instancing, merge static geometry, and limit overlapping decals."
        : "Batch meshes sharing materials, enable GPU instancing, and trim optional render passes.";

    // 4. Post-Process & Reflections
    const float postReflMs =
        (static_cast<float>(sample.PostProcessVolumeCount) * profile->PostProcessVolumeMs +
         static_cast<float>(sample.PlanarReflectionCount) * profile->PlanarReflectionMs +
         static_cast<float>(sample.ReflectionProbeCount) * profile->ReflectionProbeMs +
         static_cast<float>(sample.ForestStandCount) * profile->ForestStandMs) *
        pixelBoundFactor;
    std::string postReflTip;
    if (sample.PlanarReflectionCount > 0)
    {
        postReflTip = std::format(
            "Lower ResolutionScale on {} planar reflection(s) or replace them with baked reflection probes.",
            sample.PlanarReflectionCount);
    }
    else if (pixelScale > 1.15f)
    {
        postReflTip = std::format(
            "Lower render resolution from {}x{} or enable temporal upscaling / render scale to cut pixel fillrate.",
            report.ResolutionWidth,
            report.ResolutionHeight);
    }
    else if (sample.ForestStandCount > 0)
    {
        postReflTip = "Lower ForestStand NearMeshBudget or DetailDistance so distant trees stay on impostor cards.";
    }
    else
    {
        postReflTip = "Merge overlapping PostProcessVolumes and keep expensive screen-space effects disabled when unneeded.";
    }
    const std::string postReflMetrics = std::format(
        "{} post volumes · {} planar · {} probes · {} forest stands",
        sample.PostProcessVolumeCount,
        sample.PlanarReflectionCount,
        sample.ReflectionProbeCount,
        sample.ForestStandCount);

    // 5. VRAM & Textures
    const float vramMiB = static_cast<float>(static_cast<double>(sample.VramTotalBytes) / kBytesPerMiB);
    const float extraRtMiB = std::max(0.0f, (pixelScale - 1.0f) * 64.0f);
    const float effectiveVramMiB = vramMiB + extraRtMiB;
    const float vramUsageRatio = profile->TargetVramMiB > 0.0f ? (effectiveVramMiB / profile->TargetVramMiB) : 0.0f;
    const float vramOverMiB = std::max(0.0f, effectiveVramMiB - profile->TargetVramMiB);
    const float vramMs =
        std::min(vramUsageRatio, 1.0f) * 0.45f +
        (vramOverMiB / static_cast<float>(kMiBPerGiB)) * profile->VramOverrunPenaltyMsPerGiB;
    const std::string vramMetrics = std::format(
        "{:.0f} / {:.0f} MiB VRAM",
        effectiveVramMiB,
        profile->TargetVramMiB);
    const std::string vramTip = vramOverMiB > 0.0f
        ? std::format("VRAM exceeds {:.0f} MiB target by {:.0f} MiB: cap max texture resolution and compress/stream large textures.",
                      profile->TargetVramMiB, vramOverMiB)
        : "Keep material textures compressed and enable mip streaming on large environment assets.";

    // 6. Simulation & Physics
    const float physicsScale = (platform == TargetPlatform::SteamDeck) ? 1.35f : 1.0f;
    const float simulationMs =
        (static_cast<float>(sample.PhysicsBodyCount) / 100.0f) * profile->PhysicsBodyPerHundredMs +
        (static_cast<float>(sample.EntityCount) / 1000.0f) * profile->EntityPerThousandMs +
        sample.HostPhysicsMs * 0.5f * physicsScale;
    const std::string simMetrics = std::format(
        "{} entities · {} physics bodies",
        sample.EntityCount,
        sample.PhysicsBodyCount);
    const std::string simTip = sample.PhysicsBodyCount > 100
        ? "Replace complex mesh colliders with primitive shapes and put distant static bodies to sleep."
        : "Keep update scripts lightweight and avoid per-frame allocations on scene entities.";

    report.Categories.push_back(MakeCategory(
        "Geometry & Meshes", geometryMs, report.BudgetMs, geometryMetrics, geometryTip));
    report.Categories.push_back(MakeCategory(
        "Shadows & Lighting", shadowsLightingMs, report.BudgetMs, shadowsMetrics, shadowsTip));
    report.Categories.push_back(MakeCategory(
        "Draw Calls & Passes", drawPassesMs, report.BudgetMs, drawMetrics, drawTip));
    report.Categories.push_back(MakeCategory(
        "Post-Process & Reflections", postReflMs, report.BudgetMs, postReflMetrics, postReflTip));
    report.Categories.push_back(MakeCategory(
        "VRAM & Textures", vramMs, report.BudgetMs, vramMetrics, vramTip));
    report.Categories.push_back(MakeCategory(
        "Simulation & Physics", simulationMs, report.BudgetMs, simMetrics, simTip));

    float totalEstimatedMs = 0.0f;
    for (const CostCategoryBreakdown& category : report.Categories)
        totalEstimatedMs += category.EstimatedMs;

    std::sort(report.Categories.begin(), report.Categories.end(),
              [](const CostCategoryBreakdown& a, const CostCategoryBreakdown& b) {
                  if (a.EstimatedMs != b.EstimatedMs)
                      return a.EstimatedMs > b.EstimatedMs;
                  return a.Name < b.Name;
              });

    report.EstimatedFrameMs = totalEstimatedMs;
    report.IsOverBudget = totalEstimatedMs > report.BudgetMs;
    report.OverBudgetMs = std::max(0.0f, totalEstimatedMs - report.BudgetMs);
    const float usageRatio = report.BudgetMs > 0.0f ? (totalEstimatedMs / report.BudgetMs) : 0.0f;
    report.LikelihoodPercent = ComputeLikelihoodPercent(usageRatio);

    if (report.IsOverBudget)
        report.OverallSeverity = BudgetSeverity::OverBudget;
    else if (report.LikelihoodPercent < 75.0f || !report.UnsupportedFeatures.empty())
        report.OverallSeverity = BudgetSeverity::Tight;
    else
        report.OverallSeverity = BudgetSeverity::Good;

    if (sample.UsesPathTracing && !profile->SupportsPathTracing)
    {
        report.UnsupportedFeatures.push_back({
            "Path Tracing",
            std::format("Hardware path tracing is unavailable on {}.", profile->DisplayName),
            "Disable PathTracingEffect on the PostProcessVolume or keep it desktop-only.",
        });
    }
    if (sample.UsesRayTracedShadows && !profile->SupportsRayQuery)
    {
        report.UnsupportedFeatures.push_back({
            "Ray-Traced Directional Shadows",
            std::format("Ray-query shadow masks are unavailable on {}; falls back to raster Cascades.",
                        profile->DisplayName),
            "Set ShadowSettingsEffect::Mode to Cascades for consistent results.",
        });
    }
    if (sample.UsesRayTracedReflections && !profile->SupportsRayQuery)
    {
        report.UnsupportedFeatures.push_back({
            "Ray-Traced Reflections",
            std::format("Ray-query reflections are unavailable on {}; falls back to ScreenSpace.",
                        profile->DisplayName),
            "Set ScreenSpaceReflectionsEffect::ReflectionMode to ScreenSpace (0).",
        });
    }
    if (sample.UsesRayTracedAO && !profile->SupportsRayQuery)
    {
        report.UnsupportedFeatures.push_back({
            "Ray-Traced Ambient Occlusion",
            std::format("Ray-traced AO is unavailable on {}; falls back to GTAO.",
                        profile->DisplayName),
            "Set AmbientOcclusionEffect::Mode to GTAO.",
        });
    }
    if (sample.ProjectMsaaSamples > profile->MaxMsaaSamples)
    {
        report.UnsupportedFeatures.push_back({
            std::format("{}x MSAA", sample.ProjectMsaaSamples),
            std::format("{} caps MSAA at {}x.", profile->DisplayName, profile->MaxMsaaSamples),
            std::format("Lower Project Settings MSAA to {}x or switch anti-aliasing to TAA/FXAA.",
                        profile->MaxMsaaSamples),
        });
    }

    if (!report.IsOverBudget && !report.UnsupportedFeatures.empty())
        report.OverallSeverity = BudgetSeverity::Tight;

    return report;
}

std::string BuildPerformanceFixPrompt(const PerformanceBudgetReport& report,
                                      const PerformanceBudgetSample& sample)
{
    const PlatformProfile* profile = FindPlatformProfile(report.Platform);
    if (!profile)
        return "Analyze the active scene and suggest performance optimizations.";

    std::string prompt = std::format(
        "Optimize the currently open scene to hit {} FPS ({:.2f} ms frame budget) at {}x{} on {} ({}).\n"
        "Estimated frame time is {:.2f} ms ({:.0f}% likelihood to hit {} FPS",
        report.TargetFps,
        report.BudgetMs,
        report.ResolutionWidth,
        report.ResolutionHeight,
        profile->DisplayName,
        profile->SpecsSummary,
        report.EstimatedFrameMs,
        report.LikelihoodPercent,
        report.TargetFps);

    if (report.IsOverBudget)
        prompt += std::format(", +{:.2f} ms over budget).\n\n", report.OverBudgetMs);
    else
        prompt += ").\n\n";

    prompt += "Top estimated cost drivers:\n";
    const std::size_t categoryCount = std::min<std::size_t>(report.Categories.size(), 4);
    for (std::size_t i = 0; i < categoryCount; ++i)
    {
        const CostCategoryBreakdown& cat = report.Categories[i];
        prompt += std::format("- {}: {:.2f} ms ({:.0f}% of budget) [{}] — {}\n",
                              cat.Name,
                              cat.EstimatedMs,
                              cat.ShareOfBudgetPercent,
                              cat.MetricsSummary,
                              cat.ReductionTip);
    }

    if (!sample.TopHeavyMeshes.empty())
    {
        prompt += "\nHeaviest mesh entities:\n";
        for (const HeavyMeshEntry& mesh : sample.TopHeavyMeshes)
        {
            prompt += std::format("- {} ({} tris, {})\n",
                                  mesh.Name,
                                  mesh.Triangles,
                                  mesh.HasLod ? "has LODs" : "no LODs");
        }
    }

    if (!report.UnsupportedFeatures.empty())
    {
        prompt += std::format("\nUnsupported features on {}:\n", profile->DisplayName);
        for (const UnsupportedFeatureWarning& warning : report.UnsupportedFeatures)
        {
            prompt += std::format("- {}: {} ({})\n",
                                  warning.FeatureName,
                                  warning.Reason,
                                  warning.FixHint);
        }
    }

    prompt += "\nInspect the scene entities and render settings, explain the biggest bottlenecks, disable or switch any features unavailable on the target platform to supported alternatives, and apply safe optimizations (such as LODs, shadow casting flags, cascade count, light shadow tiers, or reflection scale) without altering the scene's look unnecessarily.";
    return prompt;
}

} // namespace GameEngine::Editor
