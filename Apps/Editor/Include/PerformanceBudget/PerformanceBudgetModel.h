#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor
{

inline constexpr const char* kPerformanceBudgetPanelId = "PerformanceBudget";
inline constexpr int kMinTargetFps = 30;
inline constexpr int kMaxTargetFps = 120;
inline constexpr int kDefaultTargetFps = 60;
inline constexpr int kTargetFpsStep = 5;

enum class TargetPlatform : std::uint8_t
{
    None = 0,
    SteamDeck = 1,
    SteamMachine = 2,
};

enum class TargetResolution : std::uint8_t
{
    Native = 0,
    P720 = 1,
    P800 = 2,
    P1080 = 3,
    P1440 = 4,
    P2160 = 5,
};

struct ResolutionPreset
{
    TargetResolution Resolution = TargetResolution::Native;
    std::string_view Id;
    std::string_view DisplayName;
    std::uint32_t Width = 0;
    std::uint32_t Height = 0;
};

enum class BudgetSeverity : std::uint8_t
{
    Good = 0,
    Tight = 1,
    OverBudget = 2,
};

/// Hardware performance profile for estimating frame time and budget pressure.
struct PlatformProfile
{
    TargetPlatform Platform = TargetPlatform::None;
    std::string_view Id;
    std::string_view DisplayName;
    std::string_view SpecsSummary;
    float BaselineFrameMs = 0.0f;
    float TargetVramMiB = 0.0f;
    float TrianglesPerMs = 1.0f;
    float DrawCallsPerMs = 1.0f;
    float RenderPassMs = 0.0f;
    float BarrierMs = 0.0f;
    float ShadowCascadeMs = 0.0f;
    float PunctualShadowLightMs = 0.0f;
    float ShadowCasterPerHundredMs = 0.0f;
    float ActiveLightMs = 0.0f;
    float PostProcessVolumeMs = 0.0f;
    float PlanarReflectionMs = 0.0f;
    float ReflectionProbeMs = 0.0f;
    float DdgiVolumeMs = 0.0f;
    float ForestStandMs = 0.0f;
    float SkinnedMeshMs = 0.0f;
    float GaussianSplatMs = 0.0f;
    float DecalMs = 0.0f;
    float PhysicsBodyPerHundredMs = 0.0f;
    float EntityPerThousandMs = 0.0f;
    float VramOverrunPenaltyMsPerGiB = 0.0f;
    bool SupportsRayQuery = false;
    bool SupportsPathTracing = false;
    int MaxMsaaSamples = 4;
};

struct HeavyMeshEntry
{
    std::string Name;
    std::uint64_t Triangles = 0;
    bool HasLod = false;
};

/// Snapshot of scene complexity and live engine counters fed into the estimator.
struct PerformanceBudgetSample
{
    std::uint32_t EntityCount = 0;
    std::uint32_t MeshRendererCount = 0;
    std::uint32_t SkinnedMeshCount = 0;
    std::uint32_t ShadowCastingMeshCount = 0;
    std::uint32_t ShadowCastingLightCount = 0;
    std::uint32_t DirectionalShadowCascades = 0;
    std::uint32_t PunctualShadowLightCount = 0;
    std::uint32_t ActiveLightCount = 0;
    std::uint32_t ReflectionProbeCount = 0;
    std::uint32_t PlanarReflectionCount = 0;
    std::uint32_t DdgiVolumeCount = 0;
    std::uint32_t PostProcessVolumeCount = 0;
    std::uint32_t DecalCount = 0;
    std::uint32_t ForestStandCount = 0;
    std::uint32_t GaussianSplatCount = 0;
    std::uint32_t HighPolyMeshesWithoutLodCount = 0;
    std::uint64_t EstimatedSceneTriangles = 0;
    std::vector<HeavyMeshEntry> TopHeavyMeshes;

    std::uint32_t DrawCalls = 0;
    std::uint32_t RenderPasses = 0;
    std::uint32_t RenderBarriers = 0;
    std::uint64_t VramTotalBytes = 0;
    std::uint64_t VramTextureBytes = 0;
    std::uint64_t VramBufferBytes = 0;
    std::uint32_t PhysicsBodyCount = 0;
    float HostFrameMs = 0.0f;
    float HostRenderCpuMs = 0.0f;
    float HostPhysicsMs = 0.0f;

    bool UsesPathTracing = false;
    bool UsesRayTracedShadows = false;
    bool UsesRayTracedReflections = false;
    bool UsesRayTracedAO = false;
    int ProjectMsaaSamples = 1;
};

struct UnsupportedFeatureWarning
{
    std::string FeatureName;
    std::string Reason;
    std::string FixHint;
};

struct CostCategoryBreakdown
{
    std::string Name;
    float EstimatedMs = 0.0f;
    float ShareOfBudgetPercent = 0.0f;
    std::string MetricsSummary;
    std::string ReductionTip;
    BudgetSeverity Severity = BudgetSeverity::Good;
};

struct PerformanceBudgetReport
{
    TargetPlatform Platform = TargetPlatform::None;
    TargetResolution RequestedResolution = TargetResolution::Native;
    TargetResolution EffectiveResolution = TargetResolution::P1080;
    std::uint32_t ResolutionWidth = 1920;
    std::uint32_t ResolutionHeight = 1080;
    int TargetFps = kDefaultTargetFps;
    float BudgetMs = 1000.0f / static_cast<float>(kDefaultTargetFps);
    float EstimatedFrameMs = 0.0f;
    float OverBudgetMs = 0.0f;
    float LikelihoodPercent = 0.0f;
    bool IsOverBudget = false;
    BudgetSeverity OverallSeverity = BudgetSeverity::Good;
    std::vector<CostCategoryBreakdown> Categories;
    std::vector<HeavyMeshEntry> TopHeavyMeshes;
    std::vector<UnsupportedFeatureWarning> UnsupportedFeatures;

    bool HasWarnings() const { return IsOverBudget || !UnsupportedFeatures.empty(); }
};

const PlatformProfile* FindPlatformProfile(TargetPlatform platform);
std::string_view PlatformId(TargetPlatform platform);
TargetPlatform ParsePlatformId(std::string_view id);
const ResolutionPreset* FindResolutionPreset(TargetResolution resolution);
TargetResolution DefaultResolutionForPlatform(TargetPlatform platform);
TargetResolution ResolveEffectiveResolution(TargetPlatform platform, TargetResolution requested);
std::string_view ResolutionId(TargetResolution resolution);
TargetResolution ParseResolutionId(std::string_view id);
int ClampTargetFps(int fps);

PerformanceBudgetReport EvaluatePerformanceBudget(
    TargetPlatform platform,
    int targetFps,
    const PerformanceBudgetSample& sample,
    TargetResolution resolution = TargetResolution::Native);

std::string BuildPerformanceFixPrompt(const PerformanceBudgetReport& report,
                                      const PerformanceBudgetSample& sample);

} // namespace GameEngine::Editor
