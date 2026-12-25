#pragma once

#include "ECS/ECS.h"
#include "Engine/Settings/DeviceTierProfile.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor
{

inline constexpr const char* kPerformanceBudgetPanelId = "PerformanceBudget";
inline constexpr int kMinTargetFps = 30;
inline constexpr int kMaxTargetFps = 120;
inline constexpr int kDefaultTargetFps = 60;
inline constexpr std::array<int, 5> kTargetFpsStops = {30, 45, 60, 90, 120};

enum class TargetPlatform : std::uint8_t
{
    None = 0,
    SteamDeck = 1,
    SteamMachine = 2,
    IOS = 3,
    Android = 4,
    Web = 5,
    AppleSilicon = 6,
    DesktopMid = 7,
    IOS_iPhone12 = 8,
    IOS_iPhone13 = 9,
    IOS_iPhone14 = 10,
    IOS_iPhone16Pro = 11,
    IOS_iPhone17Pro = 12,
    AppleSilicon_M1 = 13,
    AppleSilicon_M2 = 14,
    AppleSilicon_M4 = 15,
    AppleSilicon_M5 = 16,
    IOS_iPhone18Pro = 17,
    Android_GalaxyA55 = 18,
    Android_Pixel8 = 19,
    Android_Pixel9Pro = 20,
    Android_GalaxyS24Ultra = 21,
    Android_GalaxyS25Ultra = 22,
    Android_AynThor = 23,
    Android_AynOdin2 = 24,
    Android_AynOdin3 = 25,
    DesktopLow = 26,
    DesktopHigh = 27,
    Desktop_NvidiaRtx3060 = 28,
    Desktop_NvidiaRtx4070 = 29,
    Desktop_NvidiaRtx5070Ti = 30,
    Desktop_NvidiaRtx5090 = 31,
    Desktop_AmdRx6600 = 32,
    Desktop_AmdRx7800Xt = 33,
    Desktop_AmdRx9070Xt = 34,
    Desktop_AmdRx7900Xtx = 35,
};

inline constexpr TargetPlatform kDefaultTargetPlatform = TargetPlatform::SteamDeck;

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

enum class TargetUpscaling : std::uint8_t
{
    Native = 0,
    UltraQuality = 1,
    Quality = 2,
    Balanced = 3,
    Performance = 4,
};

struct UpscalingPreset
{
    TargetUpscaling Upscaling = TargetUpscaling::Native;
    std::string_view Id;
    std::string_view DisplayName;
    float RenderScale = 1.0f;
};

enum class UnsupportedFeatureFixKind : std::uint8_t
{
    None = 0,
    DisablePathTracing = 1,
    SwitchShadowsToCascades = 2,
    SwitchSsrToScreenSpace = 3,
    SwitchAoToGtao = 4,
    ClampProjectMsaa = 5,
};

enum class BudgetScope : std::uint8_t
{
    WholeScene = 0,
    GameView = 1,
};

enum class GpuArchitectureClass : std::uint8_t
{
    DesktopImmediate = 0,
    HandheldImmediate = 1,
    AppleTbdr = 2,
    MobileTbdr = 3,
    WebGpu = 4,
};

struct GpuBucketThroughputs
{
    float Geometry = 1.0f;
    float ShadowsLighting = 1.0f;
    float DrawPasses = 1.0f;
    float PostReflections = 1.0f;
};

struct ResolutionScalingSlopes
{
    float PixelBoundSlope = 0.75f;
    float ShadingSlope = 0.45f;
};

struct LiveGpuPassTimings
{
    bool HasValidTimings = false;
    bool FilteredToGameView = false;
    float TotalGpuMs = 0.0f;
    float GeometryMs = 0.0f;
    float ShadowsLightingMs = 0.0f;
    float DrawPassesMs = 0.0f;
    float PostReflectionsMs = 0.0f;
    float HostRelativeGpuThroughput = 1.0f;
    bool HasHostHardwareProfile = false;
    GpuArchitectureClass HostArchitecture = GpuArchitectureClass::DesktopImmediate;
    GpuBucketThroughputs HostBucketThroughputs{};
    std::uint32_t HostViewportWidth = 0;
    std::uint32_t HostViewportHeight = 0;
    bool HasFilteredGraphStats = false;
    std::uint32_t FilteredRenderPasses = 0;
    std::uint32_t FilteredRenderBarriers = 0;
    bool IsEncoderSpan = false;
    bool IsDebugBuild = false;
    std::uint32_t GeometryPassCount = 0;
    std::uint32_t ShadowsLightingPassCount = 0;
    std::uint32_t DrawPassesPassCount = 0;
    std::uint32_t PostReflectionsPassCount = 0;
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
    float RelativeGpuThroughput = 1.0f;
    bool SupportsRayQuery = false;
    bool SupportsPathTracing = false;
    bool SupportsDdgi = true;
    int MaxMsaaSamples = 4;
};

struct HeavyMeshEntry
{
    std::string Name;
    std::uint64_t Triangles = 0;
    bool HasLod = false;
    ECS::EntityHandle Entity{};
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
    float HostRelativeCpuThroughput = 1.0f;
    LiveGpuPassTimings LiveGpu;

    BudgetScope Scope = BudgetScope::WholeScene;
    bool HasActiveGameCamera = false;
    std::string GameCameraName;
    float GameCameraRenderScale = 0.0f;
    bool GameCameraStereo = false;

    bool UsesPathTracing = false;
    bool UsesRayTracedShadows = false;
    bool UsesRayTracedReflections = false;
    bool UsesRayTracedAO = false;
    int ProjectMsaaSamples = 1;
    ECS::EntityHandle PathTracingEntity{};
    ECS::EntityHandle RayTracedShadowsEntity{};
    ECS::EntityHandle RayTracedReflectionsEntity{};
    ECS::EntityHandle RayTracedAoEntity{};
    ECS::EntityHandle DdgiEntity{};
};

struct UnsupportedFeatureWarning
{
    std::string FeatureName;
    std::string Reason;
    std::string FixHint;
    ECS::EntityHandle Entity{};
    UnsupportedFeatureFixKind FixKind = UnsupportedFeatureFixKind::None;
    int TargetMaxMsaaSamples = 0;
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
    TargetUpscaling Upscaling = TargetUpscaling::Native;
    std::uint32_t InternalWidth = 1920;
    std::uint32_t InternalHeight = 1080;
    float RenderScale = 1.0f;
    int TargetFps = kDefaultTargetFps;
    float BudgetMs = 1000.0f / static_cast<float>(kDefaultTargetFps);
    float EstimatedFrameMs = 0.0f;
    float OverBudgetMs = 0.0f;
    float LikelihoodPercent = 0.0f;
    bool IsOverBudget = false;
    bool UsedLiveGpuTimings = false;
    bool UsedGameViewGpuTimings = false;
    float HostLiveGpuMs = 0.0f;
    float LiveGpuBlendWeight = 0.0f;
    BudgetScope Scope = BudgetScope::WholeScene;
    bool UsedGameCamera = false;
    std::string GameCameraName;
    BudgetSeverity OverallSeverity = BudgetSeverity::Good;
    std::vector<CostCategoryBreakdown> Categories;
    std::vector<HeavyMeshEntry> TopHeavyMeshes;
    std::vector<UnsupportedFeatureWarning> UnsupportedFeatures;

    bool HasWarnings() const { return IsOverBudget || !UnsupportedFeatures.empty(); }
};

const PlatformProfile* FindPlatformProfile(TargetPlatform platform);
std::optional<Settings::DeviceTier> DeviceTierForTargetPlatform(TargetPlatform platform);
std::string_view PlatformId(TargetPlatform platform);
TargetPlatform ParsePlatformId(std::string_view id);
const ResolutionPreset* FindResolutionPreset(TargetResolution resolution);
TargetResolution DefaultResolutionForPlatform(TargetPlatform platform);
TargetResolution ResolveEffectiveResolution(TargetPlatform platform, TargetResolution requested);
std::string_view ResolutionId(TargetResolution resolution);
TargetResolution ParseResolutionId(std::string_view id);
const UpscalingPreset* FindUpscalingPreset(TargetUpscaling upscaling);
Settings::PerformancePreference PerformancePreferenceForUpscaling(TargetUpscaling upscaling);
std::string_view UpscalingId(TargetUpscaling upscaling);
TargetUpscaling ParseUpscalingId(std::string_view id);
std::string_view BudgetScopeId(BudgetScope scope);
BudgetScope ParseBudgetScopeId(std::string_view id);
int SnapTargetFps(int fps);
int TargetFpsStopIndex(int fps);
int TargetFpsForStopIndex(int index);
int ClampTargetFps(int fps);

bool IsEditorOverheadRenderPass(std::string_view passName);
bool IsPassForTargetWorldView(std::string_view passName,
                              std::uint32_t targetViewId,
                              bool targetIsGameView);
GpuArchitectureClass PlatformGpuArchitecture(TargetPlatform platform);
ResolutionScalingSlopes ResolutionSlopesForArchitecture(GpuArchitectureClass architecture);
GpuBucketThroughputs TargetPlatformBucketThroughputs(TargetPlatform platform);
GpuArchitectureClass EstimateHostGpuArchitecture(std::string_view hardwareDescription);
float EstimateHostRelativeGpuThroughput(std::string_view hardwareDescription);
GpuBucketThroughputs EstimateHostGpuThroughputs(std::string_view hardwareDescription);
float ComputeLiveGpuBlendWeight(GpuArchitectureClass hostArch,
                                float hostThroughput,
                                GpuArchitectureClass targetArch,
                                float targetThroughput);
float TargetPlatformRelativeCpuThroughput(TargetPlatform platform);
float EstimateHostRelativeCpuThroughput(std::string_view cpuBrand);
std::uint64_t EstimateGaussianSplatGpuBufferBytes(std::size_t splatCount, std::uint32_t shDegree);
std::uint64_t EstimatePlayerRenderTargetVramBytes(const PerformanceBudgetSample& sample);

PerformanceBudgetReport EvaluatePerformanceBudget(
    TargetPlatform platform,
    int targetFps,
    const PerformanceBudgetSample& sample,
    TargetResolution resolution = TargetResolution::Native,
    TargetUpscaling upscaling = TargetUpscaling::Native,
    BudgetScope scope = BudgetScope::WholeScene);

std::string BuildPerformanceFixPrompt(const PerformanceBudgetReport& report,
                                      const PerformanceBudgetSample& sample);

} // namespace GameEngine::Editor
