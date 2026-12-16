#include "PerformanceBudget/PerformanceBudgetState.h"

#include "Editor/Settings/SettingsStore.h"
#include "PerformanceBudget/PerformanceBudgetSampler.h"

#include <utility>

namespace GameEngine::Editor
{
namespace
{

constexpr std::string_view kPlatformPrefKey = "editor.performanceBudget.platform";
constexpr std::string_view kResolutionPrefKey = "editor.performanceBudget.resolution";
constexpr std::string_view kTargetFpsPrefKey = "editor.performanceBudget.targetFps";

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
    Persist();
    if (m_Platform != TargetPlatform::None)
        m_Sample = PerformanceBudgetSampler::CaptureLiveSample();
    RecomputeReport();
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
        RecomputeReport();
    m_Changed.Invoke();
}

void PerformanceBudgetState::RefreshFromEngine()
{
    EnsureLoaded();
    if (m_Platform == TargetPlatform::None)
        return;
    m_Sample = PerformanceBudgetSampler::CaptureLiveSample();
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
    m_Platform = TargetPlatform::None;
    m_Resolution = TargetResolution::Native;
    m_TargetFps = kDefaultTargetFps;
    m_Sample = {};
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
        if (prefs.TryGetString(kResolutionPrefKey, resolutionId))
            m_Resolution = ParseResolutionId(resolutionId);

        int64_t fps = kDefaultTargetFps;
        if (prefs.TryGetInt64(kTargetFpsPrefKey, fps))
            m_TargetFps = ClampTargetFps(static_cast<int>(fps));
    }

    if (m_Platform != TargetPlatform::None)
        m_Sample = PerformanceBudgetSampler::CaptureLiveSample();
    RecomputeReport();
}

void PerformanceBudgetState::Persist()
{
    SettingsStore prefs = OpenEditorPreferences();
    if (!prefs.Load())
        return;
    prefs.SetString(kPlatformPrefKey, PlatformId(m_Platform));
    prefs.SetString(kResolutionPrefKey, ResolutionId(m_Resolution));
    prefs.SetInt64(kTargetFpsPrefKey, static_cast<int64_t>(m_TargetFps));
    prefs.Save();
}

void PerformanceBudgetState::RecomputeReport()
{
    m_Report = EvaluatePerformanceBudget(m_Platform, m_TargetFps, m_Sample, m_Resolution);
}

} // namespace GameEngine::Editor
