#include "SceneView/ForestStageOverlay.h"

#include "Editor/Settings/SceneViewSettings.h"
#include "ECSModules/Rendering/Systems/HLODSelectSystem.h"
#include "EditorContext.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODFeature.h"
#include "Engine/Rendering/ForestStageVisualization.h"
#include "Engine/Rendering/HlodRuntime.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "SceneView/SceneViewController.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Label.h"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>

namespace GameEngine::Editor
{
namespace
{
constexpr const char* kLayout = "UI/controls/ForestStageOverlay/ForestStageOverlay.uxml";
constexpr const char* kStyle = "UI/controls/ForestStageOverlay/ForestStageOverlay.css";
constexpr unsigned kBaselineSamples = 30;
constexpr unsigned kQueryWarmupFrames = 12;
constexpr std::array<std::string_view, 6> kFields{
    "forest-stage-status", "forest-stage-lods", "forest-stage-instances", "forest-stage-culled",
    "forest-stage-features", "forest-stage-benchmark"
};

void SetText(UIElement& panel, std::string_view id, const std::string& text)
{
    if (auto* label = dynamic_cast<Label*>(panel.FindById(HashStringId(id))); label && label->GetText() != text)
        label->SetText(text);
}

void UpdateCounts(UIElement& panel, const std::optional<Engine::Renderer::ForestStageCounts>& counts)
{
    if (!counts)
    {
        SetText(panel, kFields[0], "Waiting for packed forest draw data");
        for (size_t row = 1; row <= 3; ++row)
            SetText(panel, kFields[row], {});
        return;
    }
    SetText(panel, kFields[0], "Voxel stage unavailable for packed forests");
    std::string lodText = "Mesh parts drawn";
    for (size_t lod = 0; lod < counts->LodParts.size(); ++lod)
        lodText += std::format("  LOD {}: {}", lod, counts->LodParts[lod]);
    SetText(panel, kFields[1], lodText);
    SetText(panel, kFields[2], std::format("Impostors: {}  Splats: {}  Overview pages: {}",
        counts->Impostors, counts->Splats, counts->OverviewPages));
    SetText(panel, kFields[3], std::format("Culled: {} frustum pages · {} GPU detail trees",
        counts->FrustumCulledPages, counts->GpuCulledTrees));
}

std::string FeatureText(Engine::Renderer::RenderServices& services, ECS::World& world, bool hzb)
{
    using namespace Engine::Renderer;
    const auto* feature = services.GetFeature<ClusterLODFeature>();
    const auto clusterActivity = feature ? feature->ReadActivity(world.GetWorldId()) : ClusterLODFeature::Activity{};
    const auto& hlod = services.GetHlodRuntime();
    const bool hlodEnabled = HLODSelectSystem::IsRuntimeEnabled();
    const auto activeHlod = hlodEnabled && hlod.IsBoundTo(world)
        ? std::ranges::count(hlod.GetClusters(), true, &Hlod::RuntimeCluster::ProxyActive)
        : 0;
    const std::string cluster = clusterActivity.Enabled
        ? std::format("on ({} split)", clusterActivity.SplitInstances) : "off";
    const std::string hlodText = hlodEnabled ? std::format("on ({} proxies)", activeHlod) : "off";
    return std::format("Cluster LOD: {} · HLOD: {} · Forest HZB: {}", cluster, hlodText,
                       hzb ? "in use" : "not in use");
}
} // namespace

ForestStageOverlay::ForestStageOverlay(const EditorContext& context)
    : m_Context(context)
{
    if (m_Context.RenderGraphTicks)
        m_Tick = m_Context.RenderGraphTicks->Register(
            [this](uint64_t window, UIManager*, Rendering::RenderGraph::RGFrame& frame)
            { TickBenchmark(window, frame); },
            [this]() { m_Tick = RenderGraphTickRegistry::kInvalidHandle; });
}

ForestStageOverlay::~ForestStageOverlay()
{
    if (m_Tick != RenderGraphTickRegistry::kInvalidHandle)
        m_Context.RenderGraphTicks->Unregister(m_Tick);
}

void ForestStageOverlay::TickBenchmark(uint64_t windowId, Rendering::RenderGraph::RGFrame& frame)
{
    if (windowId != m_Context.ThumbnailHostWindowId)
        return;
    if (!SceneViewSettings::Get().GetForestBenchmarkEnabled())
    {
        if (m_OwnsProfiling)
            frame.SetProfilingEnabled(false);
        m_OwnsProfiling = false;
        m_AwaitingProfiling = false;
        m_BaselineSamples = m_LiveSamples = m_WarmupFrames = 0;
        m_BaselineMs = m_LiveMs = 0.0;
        return;
    }
    if (!frame.ProfilingEnabled())
    {
        frame.SetProfilingEnabled(true);
        m_OwnsProfiling = frame.ProfilingEnabled();
        m_AwaitingProfiling = !m_OwnsProfiling;
        return;
    }
    if (m_WarmupFrames < kQueryWarmupFrames)
    {
        ++m_WarmupFrames;
        return;
    }
    const auto sample = frame.LastResolveStats();
    if (sample.ResolvedPasses == 0 || sample.DistinctSpanGpuMs <= 0.0 || frame.PipelineStatisticsEnabled())
        return;
    if (m_BaselineSamples < kBaselineSamples)
    {
        ++m_BaselineSamples;
        m_BaselineMs += (sample.DistinctSpanGpuMs - m_BaselineMs) / m_BaselineSamples;
        if (m_BaselineSamples == kBaselineSamples)
            m_WarmupFrames = 0;
        return;
    }
    m_LiveSamples = std::min(m_LiveSamples + 1, kBaselineSamples);
    m_LiveMs += (sample.DistinctSpanGpuMs - m_LiveMs) / m_LiveSamples;
}

void ForestStageOverlay::Present(ViewOverlayView view, UIElement& layer, const ViewOverlayCamera& camera)
{
    if (view != ViewOverlayView::Scene)
        return;
    auto panel = ControlLayoutLoader::Load(kLayout, kFields);
    if (!panel)
        return;
    panel->RequestSubtreeStyleAssetPath(kStyle, "editor");
    m_Views.push_back({UIElement::MakeWeakRef(panel.get()), camera});
    layer.AddChild(std::move(panel));
}

void ForestStageOverlay::Update()
{
    std::erase_if(m_Views, [](const View& view) { return !view.Panel.Get(); });
    const auto& settings = SceneViewSettings::Get();
    const bool benchmark = settings.GetForestBenchmarkEnabled();
    const bool enabled = settings.GetForestStagesEnabled() || benchmark;
    const bool collectStages = benchmark ? m_BaselineSamples == kBaselineSamples : enabled;
    for (const View& view : m_Views)
    {
        auto* panel = view.Panel.Get();
        auto* camera = view.Camera ? view.Camera() : nullptr;
        auto* services = camera ? camera->GetRenderServices() : nullptr;
        if (services)
            EnableForestStageVisualization(*services, collectStages);
        if (!enabled || !services || camera->GetViewId() == 0)
        {
            if (!panel->HasClass("hidden"))
                panel->AddClass("hidden");
            continue;
        }
        if (panel->HasClass("hidden"))
            panel->RemoveClass("hidden");
        auto& world = camera->GetWorld();
        const auto counts = ReadForestStageCounts(*services, camera->GetViewId(), world.GetWorldId());
        UpdateCounts(*panel, counts);
        SetText(*panel, kFields[4], FeatureText(*services, world, counts && counts->UsedForestHzb));
        std::string timing;
        if (benchmark)
        {
            if (m_AwaitingProfiling)
                timing = "GPU timing unavailable on this build or device";
            else if (m_BaselineSamples < kBaselineSamples)
                timing = std::format("Baseline: {}/{} frames · Hold the camera still",
                                     m_BaselineSamples, kBaselineSamples);
            else if (m_LiveSamples == 0)
                timing = "Baseline ready · Waiting for live GPU samples";
            else
                timing = std::format("Window GPU spans: {:.2f} ms · {:+.2f} ms vs diagnostics off",
                                     m_LiveMs, m_LiveMs - m_BaselineMs);
        }
        SetText(*panel, kFields[5], timing);
    }
}
} // namespace GameEngine::Editor
