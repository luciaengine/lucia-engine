#include "Engine/Rendering/CascadeCacheLogFormat.h"

#include <format>

namespace GameEngine
{
namespace Engine::Renderer
{

std::string FormatCascadeCacheCauseHistogram(const CascadeShadowCache::Stats& window,
                                             uint64_t casterContentVersion)
{
    const auto count = [&window](CascadeCacheDirtyCause c)
    { return window.CauseCounts[static_cast<size_t>(c)]; };
    return std::format("first {} contrib {} contribchg {} underdraw {} phys {} casters {}@v{} "
                       "camera {} fit {} config {} settle {} deformed {}",
                       count(CascadeCacheDirtyCause::FirstRender),
                       count(CascadeCacheDirtyCause::ContributorPresent),
                       count(CascadeCacheDirtyCause::ContributorChanged),
                       count(CascadeCacheDirtyCause::ExecUnderDraw),
                       count(CascadeCacheDirtyCause::PhysicalChanged),
                       count(CascadeCacheDirtyCause::CasterContentChanged), casterContentVersion,
                       count(CascadeCacheDirtyCause::CameraChanged),
                       count(CascadeCacheDirtyCause::CascadeFitChanged),
                       count(CascadeCacheDirtyCause::ConfigChanged),
                       count(CascadeCacheDirtyCause::CullNotSettled),
                       count(CascadeCacheDirtyCause::CasterDeformed));
}

bool WindowMissesAreExpected(const CascadeShadowCache::Stats& window,
                             const DepthUnderDrawReasonCounts& underDrawReasons)
{
    const auto count = [&window](CascadeCacheDirtyCause c)
    { return window.CauseCounts[static_cast<size_t>(c)]; };
    const uint64_t missW = window.Evaluated - window.Skipped;
    if (missW == 0)
        return false;
    const uint64_t motionW = count(CascadeCacheDirtyCause::CameraChanged) +
                             count(CascadeCacheDirtyCause::CascadeFitChanged) +
                             count(CascadeCacheDirtyCause::CullNotSettled) +
                             count(CascadeCacheDirtyCause::CasterDeformed);
    const uint64_t pendingW =
        underDrawReasons[static_cast<size_t>(DepthUnderDrawReason::EmptySlice)] +
        underDrawReasons[static_cast<size_t>(DepthUnderDrawReason::MaterialPending)] +
        underDrawReasons[static_cast<size_t>(DepthUnderDrawReason::MeshPending)] +
        underDrawReasons[static_cast<size_t>(DepthUnderDrawReason::MeshNotDrawable)] +
        underDrawReasons[static_cast<size_t>(DepthUnderDrawReason::TexturesPending)] +
        underDrawReasons[static_cast<size_t>(DepthUnderDrawReason::DepthVariantPending)] +
        underDrawReasons[static_cast<size_t>(DepthUnderDrawReason::BindPending)] +
        underDrawReasons[static_cast<size_t>(DepthUnderDrawReason::ScatterPending)];
    return (motionW + pendingW) * 100 >= missW * 95;
}

} // namespace Engine::Renderer
} // namespace GameEngine
