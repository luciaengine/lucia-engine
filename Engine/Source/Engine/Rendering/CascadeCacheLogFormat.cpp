#include "Engine/Rendering/CascadeCacheLogFormat.h"

#include "Types/StringUtils.h"

#include <cassert>
#include <format>
#include <iterator>
#include <vector>

namespace GameEngine
{
namespace Engine::Renderer
{

const char* CascadeCacheDirtyCauseName(CascadeCacheDirtyCause cause)
{
    switch (cause)
    {
    case CascadeCacheDirtyCause::Cached: return "cached";
    case CascadeCacheDirtyCause::FirstRender: return "first";
    case CascadeCacheDirtyCause::ContributorPresent: return "contrib";
    case CascadeCacheDirtyCause::ExecUnderDraw: return "underdraw";
    case CascadeCacheDirtyCause::ContributorChanged: return "contribchg";
    case CascadeCacheDirtyCause::PhysicalChanged: return "phys";
    case CascadeCacheDirtyCause::CasterContentChanged: return "casters";
    case CascadeCacheDirtyCause::CameraChanged: return "camera";
    case CascadeCacheDirtyCause::CascadeFitChanged: return "fit";
    case CascadeCacheDirtyCause::ConfigChanged: return "config";
    case CascadeCacheDirtyCause::CullNotSettled: return "settle";
    case CascadeCacheDirtyCause::CasterDeformed: return "deformed";
    case CascadeCacheDirtyCause::CauseCount: break;
    }
    return "?";
}

const char* StaticCasterLayerModeName(StaticCasterLayerMode mode)
{
    switch (mode)
    {
    case StaticCasterLayerMode::Full: return "full";
    case StaticCasterLayerMode::Capture: return "capture";
    case StaticCasterLayerMode::Restore: return "restore";
    case StaticCasterLayerMode::ModeCount: break;
    }
    return "?";
}

std::string FormatCascadeCacheCauseHistogram(const CascadeShadowCache::StatsWindow& windows,
                                             uint64_t casterContentVersion)
{
    const CascadeShadowCache::Stats& window = windows.View;
    // The miss causes in Evaluate's order. Cached is a hit.
    constexpr CascadeCacheDirtyCause kMissCauses[] = {
        CascadeCacheDirtyCause::FirstRender,        CascadeCacheDirtyCause::ContributorPresent,
        CascadeCacheDirtyCause::ContributorChanged, CascadeCacheDirtyCause::ExecUnderDraw,
        CascadeCacheDirtyCause::PhysicalChanged,    CascadeCacheDirtyCause::CasterContentChanged,
        CascadeCacheDirtyCause::CameraChanged,      CascadeCacheDirtyCause::CascadeFitChanged,
        CascadeCacheDirtyCause::ConfigChanged,      CascadeCacheDirtyCause::CullNotSettled,
        CascadeCacheDirtyCause::CasterDeformed};
    // The kept static layers' modes in the order the line prints them.
    constexpr StaticCasterLayerMode kKeptModes[] = {StaticCasterLayerMode::Restore, StaticCasterLayerMode::Capture,
                                                    StaticCasterLayerMode::Full};
    std::vector<std::string> parts;
    parts.reserve(std::size(kMissCauses) + 1 + windows.Cascades.size() * (1 + std::size(kKeptModes)));
    for (const CascadeCacheDirtyCause cause : kMissCauses)
    {
        const char* name = CascadeCacheDirtyCauseName(cause);
        const uint64_t count = window.CauseCounts[static_cast<size_t>(cause)];
        parts.push_back(cause == CascadeCacheDirtyCause::CasterContentChanged
                            ? std::format("{} {}@v{}", name, count, casterContentVersion)
                            : std::format("{} {}", name, count));
    }
    parts.push_back("| kept");
    for (size_t cascade = 0; cascade < windows.Cascades.size(); ++cascade)
    {
        const CascadeShadowCache::Stats& cascadeWindow = windows.Cascades[cascade];
        if (cascadeWindow.Evaluated == 0)
            continue;
        parts.push_back(std::format("c{}", cascade));
        for (const StaticCasterLayerMode mode : kKeptModes)
            parts.push_back(std::format("{} {}", StaticCasterLayerModeName(mode),
                                        cascadeWindow.StaticModeCounts[static_cast<size_t>(mode)]));
    }
    return Join(parts, " ");
}

std::string FormatCascadeCacheCauseHistogramForCascade(const CascadeShadowCache::StatsWindow& windows,
                                                       uint32_t cascade, uint64_t casterContentVersion)
{
    assert(cascade < windows.Cascades.size());
    // A window that holds this cascade alone, as its one cascade and as the view sum.
    CascadeShadowCache::StatsWindow cascadeOnly{};
    cascadeOnly.Cascades[cascade] = windows.Cascades[cascade];
    cascadeOnly.View = windows.Cascades[cascade];
    return FormatCascadeCacheCauseHistogram(cascadeOnly, casterContentVersion);
}

bool IsCascadeCacheStormWindow(const CascadeShadowCache::Stats& window,
                               const DepthUnderDrawReasonCounts& underDrawReasons, bool enabled,
                               uint32_t windowFrames)
{
    // A restore of a kept static layer draws only the dynamic casters: it is a hit, as a skip is.
    const uint64_t hits =
        window.Skipped + window.StaticModeCounts[static_cast<size_t>(StaticCasterLayerMode::Restore)];
    // A sustained orbit or a swaying forest re-renders every frame for these causes. That is not a storm.
    constexpr CascadeCacheDirtyCause kMotionCauses[] = {
        CascadeCacheDirtyCause::CameraChanged, CascadeCacheDirtyCause::CascadeFitChanged,
        CascadeCacheDirtyCause::CullNotSettled, CascadeCacheDirtyCause::CasterDeformed};
    // An under-draw for one of these reasons waits on content or on an empty slice. Its re-render is owed.
    constexpr DepthUnderDrawReason kOwedReasons[] = {
        DepthUnderDrawReason::EmptySlice,          DepthUnderDrawReason::MaterialPending,
        DepthUnderDrawReason::MeshPending,         DepthUnderDrawReason::MeshNotDrawable,
        DepthUnderDrawReason::TexturesPending,     DepthUnderDrawReason::DepthVariantPending,
        DepthUnderDrawReason::BindPending,         DepthUnderDrawReason::ScatterPending};
    uint64_t expected = 0;
    for (const CascadeCacheDirtyCause cause : kMotionCauses)
        expected += window.CauseCounts[static_cast<size_t>(cause)];
    for (const DepthUnderDrawReason reason : kOwedReasons)
        expected += underDrawReasons[static_cast<size_t>(reason)];
    const uint64_t misses =
        window.Evaluated - window.CauseCounts[static_cast<size_t>(CascadeCacheDirtyCause::Cached)];
    // The window is expected when these causes make at least this percentage of its misses.
    constexpr uint64_t kExpectedMissPercent = 95;
    const bool expectedWindow = misses > 0 && expected * 100 >= misses * kExpectedMissPercent;
    return enabled && hits == 0 && window.Evaluated >= windowFrames && !expectedWindow;
}

std::array<bool, CascadeShadowCache::kMaxCascadesPerView> EvaluateCascadeCacheStormWindows(
    const CascadeShadowCache::StatsWindow& windows,
    const std::array<DepthUnderDrawReasonCounts, CascadeShadowCache::kMaxCascadesPerView>& cascadeReasons,
    bool enabled, uint32_t windowFrames)
{
    std::array<bool, CascadeShadowCache::kMaxCascadesPerView> stormWindows{};
    for (uint32_t cascade = 0; cascade < CascadeShadowCache::kMaxCascadesPerView; ++cascade)
    {
        stormWindows[cascade] =
            IsCascadeCacheStormWindow(windows.Cascades[cascade], cascadeReasons[cascade], enabled, windowFrames);
    }
    return stormWindows;
}

} // namespace Engine::Renderer
} // namespace GameEngine
