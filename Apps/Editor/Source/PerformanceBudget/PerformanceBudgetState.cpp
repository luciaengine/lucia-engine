#include "PerformanceBudget/PerformanceBudgetState.h"

#include "Components/Rendering/PostProcessEffects/AmbientOcclusionEffect.h"
#include "Components/Rendering/PostProcessEffects/PathTracingEffect.h"
#include "Components/Rendering/PostProcessEffects/ScreenSpaceReflectionsEffect.h"
#include "Components/Rendering/PostProcessEffects/ShadowSettingsEffect.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Editor/Settings/SceneViewSettings.h"
#include "Editor/Settings/SettingsStore.h"
#include "Engine/Rendering/AntiAliasingProjectSettings.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "PerformanceBudget/PerformanceBudgetSampler.h"

#include <algorithm>
#include <format>
#include <utility>

namespace GameEngine::Editor
{
namespace
{

constexpr std::string_view kPlatformPrefKey = "editor.performanceBudget.platform";
constexpr std::string_view kResolutionPrefKey = "editor.performanceBudget.resolution";
constexpr std::string_view kResolutionPlatformPrefKey = "editor.performanceBudget.resolutionPlatform";
constexpr std::string_view kUpscalingPrefKey = "editor.performanceBudget.upscaling";
constexpr std::string_view kScopePrefKey = "editor.performanceBudget.scope";
constexpr std::string_view kTargetFpsPrefKey = "editor.performanceBudget.targetFps";
constexpr std::string_view kPreviewDeviceLookPrefKey = "editor.performanceBudget.previewDeviceLook";

float MedianOf(std::vector<float>& values)
{
    if (values.empty())
        return 0.0f;
    const std::size_t mid = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(mid), values.end());
    const float upper = values[mid];
    if ((values.size() & 1u) != 0u)
        return upper;
    const auto lowerIt = std::max_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(mid));
    return 0.5f * (*lowerIt + upper);
}

void ApplyLiveGpuMedian(const std::vector<LiveGpuPassTimings>& history, LiveGpuPassTimings& outTimings)
{
    if (history.empty())
        return;
    std::vector<float> scratch;
    scratch.reserve(history.size());
    const auto medianField = [&](auto member) -> float {
        scratch.clear();
        for (const LiveGpuPassTimings& sample : history)
            scratch.push_back(sample.*member);
        return MedianOf(scratch);
    };
    outTimings.HasValidTimings = true;
    outTimings.TotalGpuMs = medianField(&LiveGpuPassTimings::TotalGpuMs);
    outTimings.GeometryMs = medianField(&LiveGpuPassTimings::GeometryMs);
    outTimings.ShadowsLightingMs = medianField(&LiveGpuPassTimings::ShadowsLightingMs);
    outTimings.DrawPassesMs = medianField(&LiveGpuPassTimings::DrawPassesMs);
    outTimings.PostReflectionsMs = medianField(&LiveGpuPassTimings::PostReflectionsMs);
}

} // namespace

PerformanceBudgetState& PerformanceBudgetState::Get()
{
    static PerformanceBudgetState s_Instance;
    return s_Instance;
}

TargetPlatform PerformanceBudgetState::GetPlatform()
{
    EnsureLoaded();
    return m_Platform;
}

void PerformanceBudgetState::SetPlatform(TargetPlatform platform)
{
    EnsureLoaded();
    if (m_Platform == platform)
        return;
    m_Platform = platform;
    m_Resolution = TargetResolution::Native;
    m_LiveGpuHistory.clear();
    Persist();
    if (m_Platform != TargetPlatform::None)
        m_Sample = CaptureWithHostTimings();
    RecomputeReport();
    PrewarmActiveProfileShaders();
    SyncDevicePreview();
    RefreshShaderWarmupStatus();
    m_Changed.Invoke();
}

TargetResolution PerformanceBudgetState::GetResolution()
{
    EnsureLoaded();
    return m_Resolution;
}

void PerformanceBudgetState::SetResolution(TargetResolution resolution)
{
    EnsureLoaded();
    if (m_Resolution == resolution)
        return;
    m_Resolution = resolution;
    Persist();
    RecomputeReport();
    m_Changed.Invoke();
}

TargetUpscaling PerformanceBudgetState::GetUpscaling()
{
    EnsureLoaded();
    return m_Upscaling;
}

void PerformanceBudgetState::SetUpscaling(TargetUpscaling upscaling)
{
    EnsureLoaded();
    if (m_Upscaling == upscaling)
        return;
    m_Upscaling = upscaling;
    Persist();
    RecomputeReport();
    PrewarmActiveProfileShaders();
    SyncDevicePreview();
    RefreshShaderWarmupStatus();
    m_Changed.Invoke();
}

BudgetScope PerformanceBudgetState::GetScope()
{
    EnsureLoaded();
    return m_Scope;
}

void PerformanceBudgetState::SetScope(BudgetScope scope)
{
    EnsureLoaded();
    if (m_Scope == scope)
        return;
    m_Scope = scope;
    m_LiveGpuHistory.clear();
    Persist();
    if (m_Platform != TargetPlatform::None)
        m_Sample = CaptureWithHostTimings();
    RecomputeReport();
    PrewarmActiveProfileShaders();
    SyncDevicePreview();
    RefreshShaderWarmupStatus();
    m_Changed.Invoke();
}

int PerformanceBudgetState::GetTargetFps()
{
    EnsureLoaded();
    return m_TargetFps;
}

void PerformanceBudgetState::PreviewTargetFps(int fps)
{
    EnsureLoaded();
    const int clamped = ClampTargetFps(fps);
    if (m_TargetFps == clamped)
        return;
    m_TargetFps = clamped;
    RecomputeReport();
    SyncDevicePreview();
    m_Changed.Invoke();
}

void PerformanceBudgetState::CommitTargetFps(int fps)
{
    EnsureLoaded();
    const int clamped = ClampTargetFps(fps);
    const bool changed = (m_TargetFps != clamped);
    m_TargetFps = clamped;
    Persist();
    if (changed)
    {
        RecomputeReport();
        SyncDevicePreview();
    }
    m_Changed.Invoke();
}

bool PerformanceBudgetState::GetPreviewDeviceLook()
{
    EnsureLoaded();
    return m_PreviewDeviceLook;
}

void PerformanceBudgetState::SetPreviewDeviceLook(bool enabled)
{
    EnsureLoaded();
    if (m_PreviewDeviceLook == enabled)
        return;
    m_PreviewDeviceLook = enabled;
    Persist();
    if (m_PreviewDeviceLook)
        PrewarmActiveProfileShaders();
    SyncDevicePreview();
    RefreshShaderWarmupStatus();
    m_Changed.Invoke();
}

std::optional<Settings::DeviceTierProfile> PerformanceBudgetState::GetActiveDeviceTierProfile()
{
    EnsureLoaded();
    const std::optional<Settings::DeviceTier> tier = DeviceTierForTargetPlatform(m_Platform);
    if (!tier.has_value())
        return std::nullopt;

    const Settings::PerformancePreference preference = PerformancePreferenceForUpscaling(m_Upscaling);
    const Settings::DeviceTierProfile base = EngineCore::GetInstance().IsInitialized()
        ? EngineCore::GetInstance().GetDeviceProfileManager().GetProfile(*tier)
        : Settings::DeviceTierProfileSet::Defaults().Tiers[static_cast<std::size_t>(*tier)];
    Settings::DeviceTierProfile resolved =
        Settings::DeviceTierProfileSet::ApplyPerformancePreference(base, preference);
    resolved.TargetFps = static_cast<float>(m_TargetFps);
    resolved.Quality.DynamicResolutionTargetFps = static_cast<float>(m_TargetFps);
    if (m_Upscaling != TargetUpscaling::Native)
    {
        if (const UpscalingPreset* preset = FindUpscalingPreset(m_Upscaling))
        {
            resolved.Quality.RenderScale = std::clamp(
                std::min(resolved.Quality.RenderScale, preset->RenderScale),
                Engine::Renderer::kMinRenderScale,
                Engine::Renderer::kMaxRenderScale);
            resolved.Quality.RenderScaleMode = Engine::Renderer::DynamicResolutionMode::Fixed;
        }
    }
    return resolved;
}

ShaderWarmupStatus PerformanceBudgetState::GetShaderWarmupStatus()
{
    EnsureLoaded();
    return m_ShaderWarmup;
}

void PerformanceBudgetState::PrewarmActiveProfileShaders()
{
    if (!m_HostServices.PrewarmPreviewShaders || m_Platform == TargetPlatform::None)
        return;
    const std::optional<Settings::DeviceTierProfile> profile = GetActiveDeviceTierProfile();
    if (!profile.has_value())
        return;
    const uint32_t samples =
        profile->Quality.AntiAliasing == Engine::Renderer::AntiAliasingMode::MSAA
            ? std::max(1u, profile->Quality.MsaaSamples)
            : 1u;
    m_HostServices.PrewarmPreviewShaders(samples);
}

bool PerformanceBudgetState::RefreshShaderWarmupStatus()
{
    ShaderWarmupStatus next{};
    if (m_HostServices.QueryShaderWarmupStatus)
        next = m_HostServices.QueryShaderWarmupStatus();
    if (next == m_ShaderWarmup)
        return false;
    m_ShaderWarmup = next;
    return true;
}

void PerformanceBudgetState::RestoreDevicePreview()
{
    if (!m_DevicePreviewApplied)
        return;
    m_DevicePreviewApplied = false;
    if (m_HostServices.RestoreDevicePreview)
        m_HostServices.RestoreDevicePreview();
}

void PerformanceBudgetState::SetHostServices(PerformanceBudgetHostServices services)
{
    m_HostServices = std::move(services);
}

bool PerformanceBudgetState::SelectEntity(ECS::EntityHandle entity)
{
    EnsureLoaded();
    if (!entity.IsValid() || !m_HostServices.SelectEntity)
        return false;
    m_HostServices.SelectEntity(entity);
    return true;
}

void PerformanceBudgetState::HoverEntity(ECS::EntityHandle entity)
{
    if (m_HostServices.HoverEntity)
        m_HostServices.HoverEntity(entity);
}

bool PerformanceBudgetState::ShowPlatformMenu(int anchorX,
                                              int anchorY,
                                              TargetPlatform currentPlatform,
                                              const std::function<void(TargetPlatform)>& onSelected)
{
    EnsureLoaded();
    if (!m_HostServices.ShowPlatformMenu)
        return false;
    return m_HostServices.ShowPlatformMenu(anchorX, anchorY, currentPlatform, onSelected);
}

bool PerformanceBudgetState::ApplyUnsupportedFeatureFix(const UnsupportedFeatureWarning& warning,
                                                        std::string& outFeedback)
{
    EnsureLoaded();
    if (warning.FixKind == UnsupportedFeatureFixKind::None)
    {
        outFeedback = warning.FixHint;
        return false;
    }

    if (warning.FixKind == UnsupportedFeatureFixKind::ClampProjectMsaa)
    {
        EngineCore& engine = EngineCore::GetInstance();
        if (!engine.IsInitialized() || engine.GetWorkspaceRoot().empty())
        {
            outFeedback = "Open a project workspace to update Project Settings MSAA.";
            return false;
        }
        const int targetSamples = std::max(1, warning.TargetMaxMsaaSamples);
        Rendering::AntiAliasingProjectSettings aa =
            Rendering::AntiAliasingProjectSettings::Load(engine.GetWorkspaceRoot());
        aa.ModeChosen = true;
        aa.AAMode = Engine::Renderer::AntiAliasingMode::MSAA;
        aa.MsaaSamples = static_cast<uint32_t>(targetSamples);
        SettingsStore projectStore = OpenProjectSettings(engine.GetWorkspaceRoot());
        (void)projectStore.Load();
        nlohmann::json rendering = nlohmann::json::object();
        if (projectStore.Json().is_object() && projectStore.Json().contains("rendering") &&
            projectStore.Json()["rendering"].is_object())
        {
            rendering = projectStore.Json()["rendering"];
        }
        aa.WriteTo(rendering);
        projectStore.SetJson("rendering", rendering);
        if (!projectStore.Save())
        {
            outFeedback = "Failed to save Anti-Aliasing project settings.";
            return false;
        }
        m_Sample.ProjectMsaaSamples = targetSamples;
        RecomputeReport();
        m_Changed.Invoke();
        outFeedback = std::format("Clamped Project Settings MSAA to {}x.", targetSamples);
        return true;
    }

    if (!warning.Entity.IsValid() || !m_HostServices.CommitEntityEdit)
    {
        outFeedback = warning.FixHint;
        return false;
    }

    std::string label = "Adjust Scene Feature for Target Platform";
    switch (warning.FixKind)
    {
    case UnsupportedFeatureFixKind::DisablePathTracing:
        label = "Disable Path Tracing";
        break;
    case UnsupportedFeatureFixKind::SwitchShadowsToCascades:
        label = "Switch Directional Shadows to Cascades";
        break;
    case UnsupportedFeatureFixKind::SwitchSsrToScreenSpace:
        label = "Switch Reflections to ScreenSpace";
        break;
    case UnsupportedFeatureFixKind::SwitchAoToGtao:
        label = "Switch Ambient Occlusion to GTAO";
        break;
    default:
        break;
    }

    const UnsupportedFeatureFixKind fixKind = warning.FixKind;
    const ECS::EntityHandle targetEntity = warning.Entity;
    const bool committed = m_HostServices.CommitEntityEdit(
        targetEntity,
        label,
        [fixKind, targetEntity](ECS::World& world) -> bool {
            switch (fixKind)
            {
            case UnsupportedFeatureFixKind::DisablePathTracing:
                if (auto* pt = world.GetComponentForWrite<Components::PathTracingEffect>(targetEntity);
                    pt && pt->Enabled)
                {
                    pt->Enabled = false;
                    return true;
                }
                return false;
            case UnsupportedFeatureFixKind::SwitchShadowsToCascades:
                if (auto* shadows = world.GetComponentForWrite<Components::ShadowSettingsEffect>(targetEntity);
                    shadows && shadows->Mode == Components::DirectionalShadowMode::RayTraced)
                {
                    shadows->Mode = Components::DirectionalShadowMode::Cascades;
                    return true;
                }
                return false;
            case UnsupportedFeatureFixKind::SwitchSsrToScreenSpace:
                if (auto* ssr = world.GetComponentForWrite<Components::ScreenSpaceReflectionsEffect>(targetEntity);
                    ssr && ssr->ReflectionMode != 0u)
                {
                    ssr->ReflectionMode = 0u;
                    return true;
                }
                return false;
            case UnsupportedFeatureFixKind::SwitchAoToGtao:
                if (auto* ao = world.GetComponentForWrite<Components::AmbientOcclusionEffect>(targetEntity);
                    ao && ao->Mode == Components::AOMode::RayTraced)
                {
                    ao->Mode = Components::AOMode::GTAO;
                    return true;
                }
                return false;
            default:
                return false;
            }
        });

    if (!committed)
    {
        outFeedback = "Feature is already compatible or the entity could not be edited.";
        return false;
    }

    EngineCore& engine = EngineCore::GetInstance();
    if (engine.IsInitialized() && engine.GetPrimaryWorld())
    {
        m_Sample = CaptureWithHostTimings();
    }
    else
    {
        switch (fixKind)
        {
        case UnsupportedFeatureFixKind::DisablePathTracing:
            m_Sample.UsesPathTracing = false;
            break;
        case UnsupportedFeatureFixKind::SwitchShadowsToCascades:
            m_Sample.UsesRayTracedShadows = false;
            break;
        case UnsupportedFeatureFixKind::SwitchSsrToScreenSpace:
            m_Sample.UsesRayTracedReflections = false;
            break;
        case UnsupportedFeatureFixKind::SwitchAoToGtao:
            m_Sample.UsesRayTracedAO = false;
            break;
        default:
            break;
        }
    }

    RecomputeReport();
    m_Changed.Invoke();
    outFeedback = label + " (Undo supported).";
    return true;
}

void PerformanceBudgetState::RefreshFromEngine()
{
    EnsureLoaded();
    const bool warmupChanged = RefreshShaderWarmupStatus();
    if (m_Platform == TargetPlatform::None)
    {
        if (warmupChanged)
            m_Changed.Invoke();
        return;
    }
    m_Sample = CaptureWithHostTimings();
    RecomputeReport();
    m_Changed.Invoke();
}

void PerformanceBudgetState::SetSampleForTesting(PerformanceBudgetSample sample)
{
    EnsureLoaded();
    m_Sample = std::move(sample);
    RecomputeReport();
    m_Changed.Invoke();
}

void PerformanceBudgetState::ResetForTesting()
{
    m_Loaded = true;
    m_PersistEnabled = false;
    m_PreviewDeviceLook = false;
    m_DevicePreviewApplied = false;
    m_Platform = kDefaultTargetPlatform;
    m_Resolution = TargetResolution::Native;
    m_Upscaling = TargetUpscaling::Native;
    m_Scope = BudgetScope::WholeScene;
    m_TargetFps = kDefaultTargetFps;
    m_HostServices = {};
    m_LiveGpuHistory.clear();
    m_Sample = {};
    m_ShaderWarmup = {};
    RecomputeReport();
    m_Changed.Invoke();
}

const PerformanceBudgetSample& PerformanceBudgetState::GetSample()
{
    EnsureLoaded();
    return m_Sample;
}

const PerformanceBudgetReport& PerformanceBudgetState::GetReport()
{
    EnsureLoaded();
    return m_Report;
}

void PerformanceBudgetState::EnsureLoaded()
{
    if (m_Loaded)
        return;
    m_Loaded = true;

    SettingsStore prefs = OpenEditorPreferences();
    if (prefs.Load())
    {
        std::string platformId;
        if (prefs.TryGetString(kPlatformPrefKey, platformId))
            m_Platform = ParsePlatformId(platformId);

        std::string resolutionId;
        std::string resolutionPlatformId;
        if (prefs.TryGetString(kResolutionPrefKey, resolutionId) &&
            prefs.TryGetString(kResolutionPlatformPrefKey, resolutionPlatformId) &&
            resolutionPlatformId == PlatformId(m_Platform))
        {
            m_Resolution = ParseResolutionId(resolutionId);
        }
        else
        {
            m_Resolution = TargetResolution::Native;
        }

        std::string upscalingId;
        if (prefs.TryGetString(kUpscalingPrefKey, upscalingId))
            m_Upscaling = ParseUpscalingId(upscalingId);

        std::string scopeId;
        if (prefs.TryGetString(kScopePrefKey, scopeId))
            m_Scope = ParseBudgetScopeId(scopeId);

        int64_t fps = kDefaultTargetFps;
        if (prefs.TryGetInt64(kTargetFpsPrefKey, fps))
            m_TargetFps = ClampTargetFps(static_cast<int>(fps));

        bool previewDeviceLook = false;
        if (prefs.TryGetBool(kPreviewDeviceLookPrefKey, previewDeviceLook))
            m_PreviewDeviceLook = previewDeviceLook;
    }

    if (m_Platform != TargetPlatform::None)
        m_Sample = CaptureWithHostTimings();
    RecomputeReport();
    if (m_PreviewDeviceLook && m_Platform != TargetPlatform::None)
        SyncDevicePreview();
}

void PerformanceBudgetState::Persist()
{
    if (!m_PersistEnabled)
        return;
    SettingsStore prefs = OpenEditorPreferences();
    if (!prefs.Load())
        return;
    prefs.SetString(kPlatformPrefKey, PlatformId(m_Platform));
    prefs.SetString(kResolutionPrefKey, ResolutionId(m_Resolution));
    prefs.SetString(kResolutionPlatformPrefKey, PlatformId(m_Platform));
    prefs.SetString(kUpscalingPrefKey, UpscalingId(m_Upscaling));
    prefs.SetString(kScopePrefKey, BudgetScopeId(m_Scope));
    prefs.SetInt64(kTargetFpsPrefKey, static_cast<int64_t>(m_TargetFps));
    prefs.SetBool(kPreviewDeviceLookPrefKey, m_PreviewDeviceLook);
    prefs.Save();
}

PerformanceBudgetSample PerformanceBudgetState::CaptureWithHostTimings()
{
    PerformanceBudgetSample sample = PerformanceBudgetSampler::CaptureLiveSample(m_Scope);
    if (m_HostServices.ReadLiveGpuPassTimings)
    {
        m_HostServices.ReadLiveGpuPassTimings(m_Scope, sample.LiveGpu);
        if (sample.LiveGpu.HasFilteredGraphStats)
        {
            sample.RenderPasses = sample.LiveGpu.FilteredRenderPasses;
            sample.RenderBarriers = sample.LiveGpu.FilteredRenderBarriers;
        }
        if (m_ShaderWarmup.Compiling)
        {
            // Skip compilation-stalled frames during shader warmup; keep the previous median if available.
            if (!m_LiveGpuHistory.empty())
            {
                const bool hasStats = sample.LiveGpu.HasFilteredGraphStats;
                const std::uint32_t filteredPasses = sample.LiveGpu.FilteredRenderPasses;
                const std::uint32_t filteredBarriers = sample.LiveGpu.FilteredRenderBarriers;
                sample.LiveGpu = m_LiveGpuHistory.back();
                sample.LiveGpu.HasFilteredGraphStats = hasStats;
                sample.LiveGpu.FilteredRenderPasses = filteredPasses;
                sample.LiveGpu.FilteredRenderBarriers = filteredBarriers;
                ApplyLiveGpuMedian(m_LiveGpuHistory, sample.LiveGpu);
            }
            else
            {
                sample.LiveGpu.HasValidTimings = false;
            }
        }
        else if (sample.LiveGpu.HasValidTimings)
        {
            m_LiveGpuHistory.push_back(sample.LiveGpu);
            if (m_LiveGpuHistory.size() > kLiveGpuHistoryCapacity)
                m_LiveGpuHistory.erase(m_LiveGpuHistory.begin());
            ApplyLiveGpuMedian(m_LiveGpuHistory, sample.LiveGpu);
        }
    }
    return sample;
}

void PerformanceBudgetState::RecomputeReport()
{
    m_Report = EvaluatePerformanceBudget(m_Platform, m_TargetFps, m_Sample, m_Resolution, m_Upscaling, m_Scope);
    SceneViewSettings::Get().SetPerformanceBudgetWarning(m_Platform != TargetPlatform::None && m_Report.HasWarnings());
}

void PerformanceBudgetState::SyncDevicePreview()
{
    if (m_PreviewDeviceLook && m_Platform != TargetPlatform::None)
    {
        const std::optional<Settings::DeviceTier> tier = DeviceTierForTargetPlatform(m_Platform);
        const std::optional<Settings::DeviceTierProfile> profile = GetActiveDeviceTierProfile();
        if (tier.has_value() && profile.has_value())
        {
            if (m_HostServices.ApplyDevicePreview)
            {
                m_HostServices.ApplyDevicePreview(
                    *profile, *tier, PerformancePreferenceForUpscaling(m_Upscaling));
                m_DevicePreviewApplied = true;
            }
            return;
        }
    }

    if (m_DevicePreviewApplied)
        RestoreDevicePreview();
}

} // namespace GameEngine::Editor
