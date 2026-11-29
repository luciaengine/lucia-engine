#include "SceneView/ForestStageOverlay.h"

#include "Automation/UiReplayCommandIds.h"
#include "Editor/Registries/EditorMenuRegistry.h"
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
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/DraggableModal.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/StyleProperties.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string_view>

namespace GameEngine::Editor
{
namespace
{
constexpr const char* kLayout = "UI/controls/ForestStageOverlay/ForestStageOverlay.uxml";
constexpr const char* kStyle = "UI/controls/ForestStageOverlay/ForestStageOverlay.css";
constexpr float kMinCullDistance = 50.0f;
constexpr float kCullRangePercent = 100.0f;
constexpr unsigned kBaselineSamples = 30;
constexpr unsigned kQueryWarmupFrames = 12;
constexpr std::array<std::string_view, 7> kFields{
    "forest-stage-status", "forest-stage-lods", "forest-stage-instances", "forest-stage-culled",
    "forest-hzb-status", "forest-stage-benchmark", "forest-stage-title"
};

class RenderStagesPanel final : public DraggableModal
{
public:
    void BindTitle()
    {
        BindDragHandle(FindById("forest-stage-title"_sid));
    }

    void OnPostLayout() override
    {
        if (!m_Positioned || HasClass("hidden") || !GetParent())
            return;
        float x, y;
        GetWindowOrigin(x, y);
        if (x < 0.0f || y < 0.0f || x > MaxX() || y > MaxY())
            PlaceWindow(x, y);
    }

private:
    float MaxX() const { return std::max(0.0f, GetParent()->GetLayoutWidth() - GetLayoutWidth()); }
    float MaxY() const { return std::max(0.0f, GetParent()->GetLayoutHeight() - GetLayoutHeight()); }

    void GetWindowOrigin(float& x, float& y) const override
    {
        x = GetLayoutX() - GetParent()->GetLayoutX();
        y = GetLayoutY() - GetParent()->GetLayoutY();
    }

    void PlaceWindow(float x, float y) override
    {
        x = std::clamp(x, 0.0f, MaxX());
        y = std::clamp(y, 0.0f, MaxY());
        Style()
            .Set(Style::Position, PositionType::Absolute)
            .Set(Style::PositionLeft, StyleLength::Px(x))
            .Set(Style::PositionTop, StyleLength::Px(y));
        m_Positioned = true;
    }

    bool m_Positioned = false;
};

const auto s_RenderStagesPanel = UIRegistration::RegisterWithFactory<RenderStagesPanel>(
    "RenderStagesPanel", [] { return std::make_unique<RenderStagesPanel>(); });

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
    lodText += std::format(" · {} tris", counts->PackedMeshTriangles);
    if (counts->PackedClusterParts > 0)
        lodText += std::format(" · {} clustered ({} cutout)", counts->PackedClusterParts,
                               counts->PackedClusterMaskedParts);
    if (counts->FarthestMeshMeters > 0.0)
        lodText += std::format(" · Mesh reach {:.0f} m · {} blending", counts->FarthestMeshMeters, counts->FadingTrees);
    SetText(panel, kFields[1], lodText);
    std::string instances = std::format("Impostors: {}  Splats: {}  Overview pages: {}",
        counts->Impostors, counts->Splats, counts->OverviewPages);
    if (counts->ArchiveCardPages > 0)
        instances += std::format(" · Full-range pages: {}", counts->ArchiveCardPages);
    SetText(panel, kFields[2], instances);
    SetText(panel, kFields[3], std::format("Culled: {} pages · {} GPU detail trees",
        counts->FrustumCulledPages, counts->GpuCulledTrees));
}

void UpdateFeatureStatus(UIElement& panel, Engine::Renderer::RenderServices& services, ECS::World& world,
                         const Engine::Renderer::ForestStageControls& controls, bool hzb)
{
    using namespace Engine::Renderer;
    const auto* feature = services.GetFeature<ClusterLODFeature>();
    const auto clusterActivity = feature ? feature->ReadActivity(world.GetWorldId()) : ClusterLODFeature::Activity{};
    const auto& hlod = services.GetHlodRuntime();
    const bool hlodEnabled = HLODSelectSystem::IsRuntimeEnabled();
    const bool hasProxies = hlod.IsBoundTo(world) && !hlod.GetClusters().empty();
    const auto activeHlod = hlodEnabled && hasProxies
        ? std::ranges::count(hlod.GetClusters(), true, &Hlod::RuntimeCluster::ProxyActive) : 0;
    if (auto* cluster = dynamic_cast<Checkbox*>(panel.FindById(HashStringId("forest-cluster"))))
    {
        cluster->SetEnabled(clusterActivity.Available);
        cluster->SetValueWithoutNotify(clusterActivity.Enabled);
    }
    if (auto* proxy = dynamic_cast<Checkbox*>(panel.FindById(HashStringId("forest-hlod"))))
        proxy->SetValueWithoutNotify(hlodEnabled);
    SetText(panel, "forest-cluster-status", !clusterActivity.Available ? "Unavailable in this session"
        : clusterActivity.Enabled ? std::format("{} split instances", clusterActivity.SplitInstances) : "Disabled");
    SetText(panel, "forest-hlod-status", !hlodEnabled ? "Disabled"
        : hasProxies ? std::format("{} active proxies", activeHlod) : "No baked proxies");
    SetText(panel, "forest-hzb-status", !controls.Hzb ? "Disabled" : hzb ? "In use" : "No active forest HZB");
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
    if (!SceneViewSettings::Get().GetRenderStagesEnabled())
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
    m_AwaitingProfiling = false;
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

void ForestStageOverlay::SetForestHandoff(float percent)
{
    m_Controls.MeshLodStartPercent = std::min(m_Controls.MeshLodStartPercent, percent);
    m_Controls.ImpostorStartPercent = percent;
    m_Controls.MeshLodEndPercent = percent > 0.0f ? percent : Engine::Renderer::kForestRangeEnd;
    UpdateImpostorEnd();
}

void ForestStageOverlay::UpdateImpostorEnd()
{
    // Without a canopy overview, the archive cards supply the distant trees. A manual
    // end still takes precedence, and moving the handoff never overwrites that choice.
    const float automaticEnd = m_Controls.CanopyOverview
        ? Engine::Renderer::ForestStageControls{}.DetailDistancePercent : Engine::Renderer::kForestRangeEnd;
    m_Controls.DetailDistancePercent = std::max(m_RequestedImpostorEnd.value_or(automaticEnd),
                                               m_Controls.ImpostorStartPercent);
}

void ForestStageOverlay::SyncForestRanges(UIElement& panel)
{
    m_SyncingRanges = true;
    const auto sync = [&panel](const char* id, float start, float end)
    {
        auto* range = dynamic_cast<Slider*>(panel.FindById(HashStringId(id)));
        if (range && (range->GetRangeStart() != start || range->GetValue() != end))
            range->SetRangeValues(start, end);
    };
    sync("forest-mesh-distance", m_Controls.MeshLodStartPercent, m_Controls.MeshLodEndPercent);
    sync("forest-impostor-range", m_Controls.ImpostorStartPercent, m_Controls.DetailDistancePercent);
    m_SyncingRanges = false;
}

void ForestStageOverlay::Present(ViewOverlayView view, UIElement& layer, const ViewOverlayCamera& camera)
{
    if (view != ViewOverlayView::Scene)
        return;
    auto panel = ControlLayoutLoader::Load(kLayout, kFields);
    auto* stagesPanel = dynamic_cast<RenderStagesPanel*>(panel.get());
    if (!stagesPanel)
        return;
    stagesPanel->BindTitle();
    panel->RequestSubtreeStyleAssetPath(kStyle, "editor");
    using Controls = Engine::Renderer::ForestStageControls;
    auto bindCheckbox = [this, &panel](const char* id, bool Controls::* field)
    {
        if (auto* control = dynamic_cast<Checkbox*>(panel->FindById(HashStringId(id))))
        {
            control->SetValueWithoutNotify(m_Controls.*field);
            control->SetOnValueChanged([this, field](bool value) { m_Controls.*field = value; });
        }
    };
    auto bindSlider = [this, &panel](const char* id, float Controls::* field)
    {
        if (auto* control = dynamic_cast<Slider*>(panel->FindById(HashStringId(id))))
        {
            control->SetValueWithoutNotify(m_Controls.*field);
            control->SetOnValueChanging([this, field](float value) { m_Controls.*field = value; });
        }
    };
    bindCheckbox("forest-mesh-lods", &Controls::MeshLods);
    bindCheckbox("forest-impostors", &Controls::Impostors);
    bindSlider("forest-impostor-size", &Controls::ImpostorSizePercent);
    if (auto* size = panel->FindById(HashStringId("forest-impostor-size")))
        size->SetTooltip("Distant tree size at Far clip or Cull limit. 100% uses the model size. "
                         "Individual stands can limit growth to the bounds baked into their archive.");
    bindCheckbox("forest-silhouette-strips", &Controls::SilhouetteStrips);
    if (auto* strips = panel->FindById(HashStringId("forest-silhouette-strips")))
        strips->SetTooltip("Compare eight fitted silhouette strips with a full quad for each tree impostor.");
    if (auto* canopy = dynamic_cast<Checkbox*>(panel->FindById(HashStringId("forest-canopy-overview"))))
    {
        canopy->SetValueWithoutNotify(m_Controls.CanopyOverview);
        canopy->SetOnValueChanged([this](bool value)
        {
            m_Controls.CanopyOverview = value;
            UpdateImpostorEnd();
        });
        canopy->SetTooltip("Draw textured canopy quads where the forest has no individual trees. "
                           "When off, the automatic impostor range extends to the camera's far clip.");
    }
    bindCheckbox("forest-distant-shadows", &Controls::DistantShadows);
    if (auto* shadows = panel->FindById(HashStringId("forest-distant-shadows")))
        shadows->SetTooltip("Cast low-detail shadows beyond the individual tree casters, within the camera's shadow range.");
    bindCheckbox("forest-hzb", &Controls::Hzb);
    bindSlider("forest-mesh-budget", &Controls::LodBudgetPercent);
    if (auto* range = dynamic_cast<Slider*>(panel->FindById(HashStringId("forest-mesh-distance"))))
    {
        range->SetRangeValues(m_Controls.MeshLodStartPercent, m_Controls.MeshLodEndPercent);
        range->SetTooltip("Distances as percentages of each stand's detail distance. The right handle is "
                          "linked to the impostor handoff. Meshes fade out before this limit. The mesh budget can shorten their reach.");
        range->SetOnValueChanging([this, range](float end)
        {
            if (m_SyncingRanges)
                return;
            m_Controls.MeshLodStartPercent = range->GetRangeStart();
            if (end != m_Controls.MeshLodEndPercent)
                SetForestHandoff(end);
        });
    }
    if (auto* range = dynamic_cast<Slider*>(panel->FindById(HashStringId("forest-impostor-range"))))
    {
        range->SetRangeValues(m_Controls.ImpostorStartPercent, m_Controls.DetailDistancePercent);
        range->SetTooltip("Start and end as percentages of each stand's detail distance. The left handle follows "
                          "Mesh LOD end and sets the end of the blend. Return it to zero for automatic handoff. The far right draws impostors "
                          "through the culling range.");
        range->SetOnValueChanging([this, range](float end)
        {
            if (m_SyncingRanges)
                return;
            if (end != m_Controls.DetailDistancePercent)
                m_RequestedImpostorEnd = end;
            if (range->GetRangeStart() != m_Controls.ImpostorStartPercent)
                SetForestHandoff(range->GetRangeStart());
            else
                UpdateImpostorEnd();
        });
    }
    if (auto* distance = dynamic_cast<Slider*>(panel->FindById(HashStringId("forest-cull-distance"))))
    {
        const float farClip = std::max(kMinCullDistance + 1.0f, SceneViewSettings::Get().GetFarClip());
        const float position = m_Controls.CullDistance > 0.0f
            ? kCullRangePercent * std::log(m_Controls.CullDistance / kMinCullDistance) /
                std::log(farClip / kMinCullDistance)
            : kCullRangePercent;
        distance->SetValueWithoutNotify(position);
        distance->SetTooltip("Maximum forest page distance. Camera range uses the Scene View far clip.");
        distance->SetOnValueChanging([this](float value)
        {
            const float far = std::max(kMinCullDistance, SceneViewSettings::Get().GetFarClip());
            m_Controls.CullDistance = value < kCullRangePercent
                ? kMinCullDistance * std::pow(far / kMinCullDistance, value / kCullRangePercent) : 0.0f;
        });
    }
    if (auto* control = dynamic_cast<Checkbox*>(panel->FindById(HashStringId("forest-cluster"))))
        control->SetOnValueChanged([camera](bool enabled)
        {
            auto* view = camera ? camera() : nullptr;
            auto* services = view ? view->GetRenderServices() : nullptr;
            if (auto* cluster = services ? services->GetFeature<Engine::Renderer::ClusterLODFeature>() : nullptr)
                cluster->SetRuntimeEnabled(enabled);
        });
    if (auto* control = dynamic_cast<Checkbox*>(panel->FindById(HashStringId("forest-hlod"))))
        control->SetOnValueChanged([](bool enabled)
        { Engine::Renderer::HLODSelectSystem::SetRuntimeEnabled(enabled); });
    if (auto* bake = dynamic_cast<Button*>(panel->FindById(HashStringId("forest-hlod-bake"))))
    {
        bake->SetTooltip("Bake HLOD proxies for eligible static meshes in the saved scene. Add an HLOD Volume first.");
        bake->SetOnClick([bake, panelRef = UIElement::MakeWeakRef(panel.get())](UIEvent&)
        {
            bake->PostAction([panelRef]()
            {
                auto* overlay = panelRef.Get();
                if (!overlay)
                    return;
                std::string error;
                const auto result = EditorMenuRegistry::Get().InvokeCommand(UiReplayCommandIds::BakeHlodProject, &error);
                auto* message = dynamic_cast<Label*>(overlay->FindById(HashStringId("forest-hlod-bake-result")));
                if (!message)
                    return;
                message->SetText(result == EditorCommandResult::Succeeded ? "HLOD bake finished."
                    : error.empty() ? "HLOD bake is unavailable." : std::format("HLOD bake failed ({})", error));
                message->RemoveClass("hidden");
            });
        });
    }
    m_Views.push_back({UIElement::MakeWeakRef(panel.get()), camera});
    layer.AddChild(std::move(panel));
}

void ForestStageOverlay::Update()
{
    std::erase_if(m_Views, [](const View& view) { return !view.Panel.Get(); });
    const auto& settings = SceneViewSettings::Get();
    const bool enabled = settings.GetRenderStagesEnabled();
    const bool collectStages = enabled && (m_AwaitingProfiling || m_BaselineSamples == kBaselineSamples);
    for (const View& view : m_Views)
    {
        auto* panel = view.Panel.Get();
        auto* camera = view.Camera ? view.Camera() : nullptr;
        auto* services = camera ? camera->GetRenderServices() : nullptr;
        if (services)
        {
            EnableForestStageVisualization(*services, collectStages);
            SetForestStageControls(*services, enabled ? m_Controls : Engine::Renderer::ForestStageControls{});
        }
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
        UpdateFeatureStatus(*panel, *services, world, m_Controls, counts && counts->UsedForestHzb);
        SyncForestRanges(*panel);
        SetText(*panel, "forest-mesh-range-value", m_Controls.MeshLods
            ? std::format("{:.0f}% budget", m_Controls.LodBudgetPercent) : "LOD 0");
        const bool autoLod = m_Controls.ImpostorStartPercent == 0.0f && m_Controls.MeshLodStartPercent == 0.0f &&
            m_Controls.MeshLodEndPercent == Engine::Renderer::kForestRangeEnd;
        SetText(*panel, "forest-mesh-distance-value", !m_Controls.MeshLods ? "LOD 0" : autoLod ? "Auto" :
            std::format("{:.0f}–{:.0f}%", m_Controls.MeshLodStartPercent, m_Controls.MeshLodEndPercent));
        if (auto* slider = panel->FindById(HashStringId("forest-mesh-distance")))
            slider->SetEnabled(m_Controls.MeshLods);
        const float cullDistance = m_Controls.CullDistance;
        SetText(*panel, "forest-cull-distance-value", cullDistance <= 0.0f ? "Camera range"
            : cullDistance < 1000.0f ? std::format("{:.0f} m", cullDistance)
            : std::format("{:.1f} km", cullDistance / 1000.0f));
        const std::string start = m_Controls.ImpostorStartPercent > 0.0f
            ? std::format("{:.0f}%", m_Controls.ImpostorStartPercent) : "Auto";
        const std::string end = m_Controls.DetailDistancePercent >= Engine::Renderer::kForestRangeEnd
            ? (m_Controls.CullDistance > 0.0f ? "Cull limit" : "Far clip")
            : std::format("{:.0f}%", m_Controls.DetailDistancePercent);
        SetText(*panel, "forest-impostor-range-value", m_Controls.Impostors
            ? std::format("{}–{}", start, end) : "Off");
        if (auto* slider = panel->FindById(HashStringId("forest-mesh-budget")))
            slider->SetEnabled(m_Controls.MeshLods);
        if (auto* slider = panel->FindById(HashStringId("forest-impostor-range")))
            slider->SetEnabled(m_Controls.Impostors);
        if (auto* slider = panel->FindById(HashStringId("forest-impostor-size")))
            slider->SetEnabled(m_Controls.Impostors && m_Controls.DetailDistancePercent >= Engine::Renderer::kForestRangeEnd);
        SetText(*panel, "forest-impostor-size-value", std::format("{:.0f}% size", m_Controls.ImpostorSizePercent));
        std::string timing;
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
        SetText(*panel, kFields[5], timing);
    }
}
} // namespace GameEngine::Editor
