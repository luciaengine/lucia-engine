#include "ProcgenCitiesPanel.h"

#include "CityTextures.h"
#include "AssetCore/AssetTypes.h"
#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Components/Name.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "ProcgenCityComponent.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Mathematics/BezierCurve.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Toggle.h"
#include "UI/InspectorSection.h"
#include "UI/ResolvedStyle.h"
#include "UI/UIManager.h"
#include "UI/UIPrimitive.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>

namespace GameEngine::ProcgenCities
{
namespace
{

ProcgenCitiesPanel* s_CityPanel = nullptr;
std::optional<CityPlan> s_PendingPlan;

static_assert(std::is_trivially_copyable_v<CitySettings>,
              "CitySettings snapshots rely on trivial byte-copying for undo/redo.");

class CityPlanView final : public UIElement
{
public:
    using Point = Mathematics::Vector2;
    std::function<void(const CityBlock&, Point)> Paint;

    enum class Mode { View, Edit, Draw };
    std::shared_ptr<const CitySettings> Settings;
    std::function<void(const TrackSpline&)> Apply;
    std::function<void()> RefreshTools;
    std::function<void(std::string_view)> Message;

    Mode Tool() const { return m_Mode; }
    bool CanRemove() const { return m_Selected < m_Curve.Count && m_Curve.Count > 4; }

    void SetMode(Mode mode)
    {
        m_Mode = mode;
        m_Selected = 0;
        CancelGesture();
        RefreshTools();
    }

    void RemovePoint()
    {
        if (!CanRemove())
            return;
        auto next = m_Curve;
        auto begin = next.Knots.begin();
        std::move(begin + m_Selected + 1, begin + next.Count, begin + m_Selected);
        next.Knots[--next.Count] = {};
        if (next.AutoTangents)
            SmoothTrack(next);
        Commit(next);
    }

    void Smooth()
    {
        auto next = m_Curve;
        SmoothTrack(next);
        Commit(next);
    }

    void SetPlan(CityGenerationResult& plan, std::size_t limit)
    {
        if (m_Plan != Settings->Plan || !Settings->RaceCircuit)
        {
            m_Mode = Settings->RaceCircuit && Settings->Plan >= CityPlan::DrawnCity ? Mode::Edit : Mode::View;
            m_Selected = 0;
        }
        m_Plan = Settings->Plan;
        m_Curve = Settings->RaceCircuit ? EditableTrack(*Settings) : TrackSpline{};
        if (m_Selected >= m_Curve.Count)
            m_Selected = 0;
        CancelGesture();
        m_Roads = std::move(plan.Roads);
        m_Blocks = std::move(plan.BlocksAndLots.Blocks);
        m_Lots = std::move(plan.BlocksAndLots.Lots);
        m_Lots.resize(std::min(limit, m_Lots.size()));
        Point lo{}, hi{};
        for (const auto& node : m_Roads.Nodes)
        {
            lo.x = std::min(lo.x, node.Position.x);
            lo.y = std::min(lo.y, node.Position.y);
            hi.x = std::max(hi.x, node.Position.x);
            hi.y = std::max(hi.y, node.Position.y);
        }
        m_Center = (hi + lo) * 0.5f;
        m_Extent = {std::max(hi.x - lo.x, 1.0f), std::max(hi.y - lo.y, 1.0f)};
        MarkDirty(VisualDirty);
    }

private:
    RoadGraph m_Roads;
    std::vector<CityBlock> m_Blocks;
    std::vector<BuildingLot> m_Lots;
    Point m_Center{};
    Point m_Extent{1, 1};

    float Scale() const
    {
        const float fit = m_Mode == Mode::Draw ? 0.68f : m_Mode == Mode::Edit ? 0.78f : 0.89f;
        return fit * std::min(GetLayoutWidth() / m_Extent.x, GetLayoutHeight() / m_Extent.y);
    }

    enum class Drag { None, Anchor, Incoming, Outgoing, Stroke };
    Mode m_Mode = Mode::View;
    Drag m_Drag = Drag::None;
    TrackSpline m_Curve, m_Draft;
    std::vector<Point> m_Ink, m_Preview;
    std::size_t m_Selected = 0;
    Point m_Press{};
    CityPlan m_Plan = CityPlan::Downtown;

    void CancelGesture()
    {
        m_Drag = Drag::None;
        m_Ink.clear();
        m_Preview.clear();
        m_Draft = m_Curve;
        MarkDirty(VisualDirty);
    }

    void Commit(const TrackSpline& curve)
    {
        if (const auto error = CheckTrack(curve, *Settings); !error.empty())
        {
            if (m_Selected >= m_Curve.Count)
                m_Selected = 0;
            CancelGesture();
            Message(error);
            return;
        }
        m_Mode = Mode::Edit;
        m_Selected = std::min(m_Selected, curve.Count - 1);
        m_Drag = Drag::None;
        m_Ink.clear();
        m_Preview.clear();
        Apply(curve);
        RefreshTools();
        MarkDirty(VisualDirty);
    }

    void InsertAt(Point point)
    {
        // Pick the closest location on the cubic, including the closing span.
        float best = 9.0f / Scale();
        float t = 0;
        std::size_t span = 0;
        for (std::size_t i = 0; i < m_Curve.Count; ++i)
        {
            const auto& a = m_Curve.Knots[i];
            const auto& b = m_Curve.Knots[(i + 1) % m_Curve.Count];
            for (int step = 1; step < 64; ++step)
            {
                const float u = static_cast<float>(step) / 64;
                const auto p = Math::CubicBezier(a.Position, a.Position + a.Outgoing,
                                                 b.Position + b.Incoming, b.Position, u);
                const float distance = Distance2(point, p);
                if (distance < best)
                {
                    best = distance;
                    span = i;
                    t = u;
                }
            }
        }
        if (t == 0)
            return;
        auto next = m_Curve;
        if (!SplitTrackBend(next, span, t))
        {
            Message("Point limit reached. Remove a point before adding another.");
            return;
        }
        m_Selected = span + 1;
        Commit(next);
    }

    void Press(Point point, UIEvent& event)
    {
        m_Press = point;
        m_Draft = m_Curve;
        if (m_Mode == Mode::Draw)
        {
            m_Drag = Drag::Stroke;
            m_Ink = {point};
        }
        else
        {
            const float hit = 9.0f / Scale();
            const auto& knot = m_Curve.Knots[m_Selected];
            if (Distance2(point, knot.Position) < hit)
                m_Drag = Drag::Anchor;
            else if (Distance2(point, knot.Position + knot.Incoming) < hit)
                m_Drag = Drag::Incoming;
            else if (Distance2(point, knot.Position + knot.Outgoing) < hit)
                m_Drag = Drag::Outgoing;
            else
            {
                for (std::size_t i = 0; i < m_Curve.Count; ++i)
                {
                    if (Distance2(point, m_Curve.Knots[i].Position) < hit)
                    {
                        m_Selected = i;
                        m_Drag = Drag::Anchor;
                        break;
                    }
                }
            }
            if (m_Drag == Drag::None)
            {
                InsertAt(point);
                return;
            }
        }
        event.Capture(this);
        RefreshTools();
        MarkDirty(VisualDirty);
    }

    void Move(Point point)
    {
        if (m_Drag == Drag::Stroke)
        {
            if (Distance2(point, m_Ink.back()) * Scale() >= 2.0f)
                m_Ink.push_back(point);
        }
        else
        {
            m_Draft = m_Curve;
            auto& knot = m_Draft.Knots[m_Selected];
            const auto delta = point - m_Press;
            if (m_Drag == Drag::Anchor)
            {
                knot.Position = knot.Position + delta;
                if (m_Draft.AutoTangents)
                    SmoothTrack(m_Draft);
            }
            else
            {
                // Keep both handles collinear while retaining the other handle's length.
                auto& handle = m_Drag == Drag::Incoming ? knot.Incoming : knot.Outgoing;
                auto& opposite = m_Drag == Drag::Incoming ? knot.Outgoing : knot.Incoming;
                const auto direction = NormalizeOr2(handle + delta, NormalizeOr2(handle, {1, 0}));
                handle = direction * std::max(Length2(handle + delta), 5.0f / Scale());
                opposite = direction * -Length2(opposite);
                m_Draft.AutoTangents = false;
            }
            m_Preview = SampleTrack(m_Draft, 256);
        }
        MarkDirty(VisualDirty);
    }

    void OnEvent(UIEvent& event) override
    {
        if (event.Id == kEventMouseCancel)
        {
            CancelGesture();
            return;
        }
        const bool press = event.Id == kEventMouseDown && event.Button == 0;
        const bool release = event.Id == kEventMouseUp && event.Button == 0;
        if (Scale() <= 0 || (!press && (m_Drag == Drag::None || (!release && event.Id != kEventMouseMove))))
            return;
        event.Stop();
        const float dx = GetLayoutWidth() * 0.5f;
        const float dy = GetLayoutHeight() * 0.5f;
        const Point point = m_Center + Point(std::clamp(event.X - GetLayoutX() - dx, -dx, dx),
                                             std::clamp(GetLayoutY() + dy - event.Y, -dy, dy)) / Scale();
        if (m_Mode == Mode::View)
        {
            for (const auto& block : m_Blocks)
            {
                if (PointInPolygon(block.OuterBoundary, point))
                {
                    Paint(block, point);
                    return;
                }
            }
            return;
        }
        if (press)
        {
            Press(point, event);
            return;
        }
        if (auto* manager = GetOwnerManager())
            manager->CancelCaptureOnEscape();
        Move(point);
        if (!release)
            return;
        if (m_Drag == Drag::Stroke)
        {
            m_Selected = 0;
            Commit(FitTrackStroke(m_Ink, *Settings));
        }
        else if (Distance2(point, m_Press) * Scale() >= 1.0f)
            Commit(m_Draft);
        else
            CancelGesture();
    }

    void OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle& style,
                              float x, float y, float width, float height) override
    {
        if (ctx.OffThread)
        {
            if (ctx.EscalateFlag)
                *ctx.EscalateFlag = true;
            return;
        }
        auto color = [&](StringId name) {
            return UI::PackFromARGB(style.GetCustomColor(name).value_or(style.Visual.Color));
        };
        const auto homes = color("--city-homes"_sid);
        const auto offices = color("--city-offices"_sid);
        const auto park = color("--city-park"_sid);
        const auto roads = color("--city-road"_sid);
        const auto circuit = color("--city-circuit"_sid);
        const auto bright = UI::PackFromARGB(style.Visual.Color);
        const float scale = Scale() * ctx.ContentScale;
        const Point origin(x + width * 0.5f, y + height * 0.5f);
        auto project = [&](Point p) { return origin + Point(p.x - m_Center.x, m_Center.y - p.y) * scale; };
        auto line = [&](Point a, Point b, float weight, std::uint32_t tint) {
            ctx.Emit(UI::MakeLine(a.x, a.y, b.x, b.y, weight, tint));
        };
        for (const auto& block : m_Blocks)
        {
            const auto tint = block.Zone == ZoneType::Commercial ? offices :
                              block.Zone == ZoneType::Park ? park : homes;
            const auto center = project(block.Centroid);
            auto a = project(block.InsetBoundary.back());
            for (const auto& vertex : block.InsetBoundary)
            {
                const auto b = project(vertex);
                ctx.Emit(UI::MakeTriangle(a.x, a.y, b.x, b.y, center.x, center.y, tint));
                if (block.ZonedByUser)
                    line(a, b, 1.5f * ctx.ContentScale, bright);
                a = b;
            }
        }
        std::size_t sample = 0;
        for (const auto& road : m_Roads.Segments)
        {
            const auto a = project(m_Roads.Nodes[road.StartNode].Position);
            const auto b = project(m_Roads.Nodes[road.EndNode].Position);
            const float size = road.Tier == RoadTier::Highway ? 4.0f : 1.8f;
            const bool ghost = m_Mode == Mode::Draw || !m_Preview.empty();
            const auto weight = road.Circuit && m_Mode != Mode::View ? 2.5f * ctx.ContentScale :
                                std::max(ctx.ContentScale, size * scale);
            const bool tunnel = road.Tunnel && !ghost;
            line(a, b, tunnel ? 5 * ctx.ContentScale : weight,
                 tunnel ? color("--city-handle"_sid) : road.Circuit && !ghost ? circuit : roads);
            if (road.Circuit && sample++ == 32)
            {
                const auto normal = PerpLeft(NormalizeOr2(b - a, {1, 0})) * (7.0f * ctx.ContentScale);
                line(a - normal, a + normal, 3.0f * ctx.ContentScale, bright);
            }
        }
        for (const auto& lot : m_Lots)
        {
            const auto& box = lot.Footprint;
            line(project(box.Center - box.AxisU * (box.HalfWidth * 0.65f)),
                 project(box.Center + box.AxisU * (box.HalfWidth * 0.65f)), box.HalfDepth * scale, bright);
        }
        if (m_Mode == Mode::View)
            return;
        const auto accent = color("--city-handle"_sid);
        const auto outline = color("--city-outline"_sid);
        auto dot = [&](Point center, float radius, std::uint32_t tint) {
            const float r = radius * ctx.ContentScale;
            ctx.Emit(UI::MakeRect(center.x - r, center.y - r, r * 2, r * 2, tint, r, r, r, r));
        };
        if (m_Mode == Mode::Draw)
        {
            for (std::size_t i = 1; i < m_Ink.size(); ++i)
                line(project(m_Ink[i - 1]), project(m_Ink[i]), 3 * ctx.ContentScale, circuit);
            if (!m_Ink.empty())
            {
                const auto start = project(m_Ink.front());
                line(project(m_Ink.back()), start, ctx.ContentScale, roads);
                dot(start, 6, accent);
                dot(start, 3, outline);
                dot(project(m_Ink.back()), 4, bright);
            }
            return;
        }
        for (std::size_t i = 0; i < m_Preview.size(); ++i)
            line(project(m_Preview[i]), project(m_Preview[(i + 1) % m_Preview.size()]), 3 * ctx.ContentScale, circuit);
        if (!m_Draft.Count)
            return;
        const auto& active = m_Draft.Knots[m_Selected];
        const auto center = project(active.Position);
        for (const auto& offset : {active.Incoming, active.Outgoing})
        {
            const auto handle = project(active.Position + offset);
            line(center, handle, 1.5f * ctx.ContentScale, accent);
            dot(handle, 5, outline);
            dot(handle, 3.5f, accent);
        }
        for (std::size_t i = 0; i < m_Draft.Count; ++i)
        {
            const auto p = project(m_Draft.Knots[i].Position);
            dot(p, 6, outline);
            dot(p, 4.5f, i == m_Selected ? accent : bright);
            if (i != m_Selected)
                dot(p, 2.5f, outline);
        }
    }
};

void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (auto* hbar = scroll->GetHorizontalScrollbar())
        hbar->AddClass("inspector-scroll-horizontal-bar");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

UIElement& AddSection(UIElement& parent, const std::string& title)
{
    auto section = std::make_unique<InspectorSection>(title);
    section->SetShowEnabledToggle(false);
    section->HideOptions();
    UIElement* body = section->GetContentRoot();
    parent.AddChild(std::move(section));
    return *body;
}

void AddHintLine(UIElement& parent, const std::string& text)
{
    auto label = std::make_unique<Label>();
    label->AddClass("procgen-cities-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

CitySceneSpawnReport ExecuteCitySpawn(const CitySettings& settings,
                                      const CitySceneOverrides& overrides,
                                      const Components::Transform& rootTransform)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
        return {};
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Procedural" / "ProcgenCities";
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };
    const CitySceneSpawnReport report = SpawnCityInWorld(
        *world, settings, overrides, outDir, registerAssets, &am.GetRegistry(), rootTransform);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    if (report.RootEntity.IsValid())
        Editor::EditorSceneCommands::Get().SelectEntity(report.RootEntity);
    return report;
}

void DestroyCityRoot(ECS::World* world, ECS::EntityHandle root)
{
    if (!world || !root.IsValid() || !world->IsValid(root))
        return;
    Components::DestroySubtree(*world, root);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
}

} // namespace

struct ProcgenCitiesPanel::SettingsSnapshotState
{
    std::weak_ptr<CitySettings> Target;
    std::weak_ptr<bool> Alive;
    ProcgenCitiesPanel* Panel = nullptr;

    static bool Capture(
        const SettingsSnapshotState& state,
        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(CitySettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(CitySettings));
        return true;
    }

    static bool Apply(
        const SettingsSnapshotState& state,
        const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(CitySettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(CitySettings));
        settings->Sanitize();
        return true;
    }

    static void Notify(const SettingsSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        const bool isCommit = (kind == Editor::EditChangeKind::Commit);
        const bool isUndoRedo = (kind == Editor::EditChangeKind::UndoRedo);
        state.Panel->PushSettingsToLiveEntity(isCommit || isUndoRedo);
        state.Panel->RefreshMetrics();
        if (isCommit)
        {
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                    panel->AutoRegenerateInPlace();
            });
        }
        else if (isUndoRedo)
        {
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                    panel->RebuildControls();
            });
        }
    }
};

struct ProcgenCitiesPanel::GenerateCityCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    ProcgenCitiesPanel* Panel = nullptr;
    ECS::EntityHandle OldRoot{};
    Components::Transform RootTransform{};
    CitySettings OldSettings{};
    CitySceneOverrides OldOverrides{};
    bool HadOld = false;
    CitySettings NewSettings{};
    CitySceneOverrides NewOverrides{};
    ECS::EntityHandle SpawnedRoot{};

    const char* GetName() const override { return "Generate Procgen City"; }
    std::string GetDescription() const override { return "Generate Procgen City"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        const CitySceneSpawnReport report = ExecuteCitySpawn(NewSettings, NewOverrides, RootTransform);
        NewOverrides.OriginalTerrain = report.OriginalTerrain;
        SpawnedRoot = report.RootEntity;
        if (!SpawnedRoot.IsValid())
        {
            if (Alive.lock() && Panel)
                Panel->SetStatus(report.Summary);
            return;
        }
        if (OldRoot.IsValid() && world && world->IsValid(OldRoot))
            DestroyCityRoot(world, OldRoot);
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = SpawnedRoot;
            Panel->m_LastGeneratedSettings = NewSettings;
            Panel->m_LastGeneratedOverrides = NewOverrides;
            Panel->m_HasLastGeneratedSnapshot = SpawnedRoot.IsValid();
            if (NewOverrides.OriginalTerrain)
                Panel->RefreshMetrics();
            Panel->SetStatus(report.Summary);
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!SpawnedRoot.IsValid())
            return;
        DestroyCityRoot(world, SpawnedRoot);
        SpawnedRoot = {};
        if (HadOld)
        {
            const CitySceneSpawnReport report = ExecuteCitySpawn(OldSettings, OldOverrides, RootTransform);
            OldRoot = report.RootEntity;
            if (Alive.lock() && Panel)
            {
                Panel->m_LastGeneratedRoot = OldRoot;
                Panel->m_LastGeneratedSettings = OldSettings;
                Panel->m_LastGeneratedOverrides = OldOverrides;
                Panel->m_HasLastGeneratedSnapshot = OldRoot.IsValid();
                Panel->SetStatus("Restored previous city.");
            }
        }
        else if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Removed generated city.");
        }
    }
};

struct ProcgenCitiesPanel::ClearCityCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    ProcgenCitiesPanel* Panel = nullptr;
    ECS::EntityHandle TargetRoot{};
    Components::Transform RootTransform{};
    CitySettings SavedSettings{};
    CitySceneOverrides SavedOverrides{};
    bool CanRegenerate = false;

    const char* GetName() const override { return "Clear Procgen City"; }
    std::string GetDescription() const override { return "Clear Procgen City"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyCityRoot(world, TargetRoot);
        TargetRoot = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Cleared generated city from scene.");
        }
    }

    void Undo() override
    {
        if (!CanRegenerate)
            return;
        const CitySceneSpawnReport report = ExecuteCitySpawn(SavedSettings, SavedOverrides, RootTransform);
        TargetRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = TargetRoot;
            Panel->m_LastGeneratedSettings = SavedSettings;
            Panel->m_LastGeneratedOverrides = SavedOverrides;
            Panel->m_HasLastGeneratedSnapshot = TargetRoot.IsValid();
            Panel->SetStatus("Restored cleared city.");
        }
    }
};

ProcgenCitiesPanel::ProcgenCitiesPanel()
    : AssetBoundDockPanel("Procgen Cities", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<CitySettings>(LoadCityPlan(CityPlan::Downtown))),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();
}

ProcgenCitiesPanel::~ProcgenCitiesPanel()
{
    if (s_CityPanel == this)
        s_CityPanel = nullptr;
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void ProcgenCitiesPanel::OpenPreset(CityPlan plan)
{
    s_PendingPlan = plan;
    Editor::EditorPanelRegistry::Get().OpenPanel(kPanelId);
    if (s_CityPanel && s_PendingPlan)
    {
        s_PendingPlan.reset();
        s_CityPanel->ApplyPreset(plan);
    }
}

void ProcgenCitiesPanel::ApplyPreset(CityPlan plan)
{
    ApplyImmediateEdit("Load city plan", LoadCityPlan(plan));
    PostSafeAction([alive = m_Alive, this] {
        if (*alive)
            RebuildControls();
    });
}

void ProcgenCitiesPanel::OnLayoutBound()
{
    s_CityPanel = this;
    if (s_PendingPlan)
    {
        *m_Settings = LoadCityPlan(*s_PendingPlan);
        s_PendingPlan.reset();
    }
    MountScrollContent(
        FindById<ScrollView>("ProcgenCitiesScroll"_sid).Get(),
        FindById<UIElement>("ProcgenCitiesContent"_sid).Get());

    if (auto* spawnBtn = FindById<Button>("ProcgenCitiesSpawnComponentButton"_sid).Get())
        spawnBtn->SetOnClick([this](UIEvent&) { SpawnComponentInScene(); });

    if (auto* generateButton = FindById<Button>("ProcgenCitiesGenerateButton"_sid).Get())
        generateButton->SetOnClick([this](UIEvent&) { GenerateInScene(); });

    if (auto* clearButton = FindById<Button>("ProcgenCitiesClearButton"_sid).Get())
        clearButton->SetOnClick([this](UIEvent&) { ClearGenerated(); });

    if (auto* host = FindById<UIElement>("CityPlanHost"_sid).Get())
    {
        host->RemoveAllChildren();
        auto map = std::make_unique<CityPlanView>();
        map->SetId("CityPlan");
        map->AddClass("city-plan");
        map->Settings = m_Settings;
        map->RefreshTools = [this] { RefreshTrackTools(); };
        map->Message = [this](std::string_view text) {
            if (auto* help = FindById<Label>("CityPlanHelp"_sid).Get())
                help->SetText(std::string(text));
        };
        map->Apply = [this](const TrackSpline& curve) {
            auto next = *m_Settings;
            next.Track = curve;
            ApplyImmediateEdit("Edit track spline", next);
        };
        map->Paint = [this](const CityBlock& block, Mathematics::Vector2 point) {
            CitySettings next = *m_Settings;
            auto& lots = next.Lots;
            const auto begin = lots.Pins.begin();
            const auto end = begin + lots.PinCount;
            const auto keep = std::remove_if(begin, end, [&](const ZonePin& pin) {
                return PointInPolygon(block.OuterBoundary, {pin.X, pin.Z});
            });
            std::fill(keep, end, ZonePin{});
            lots.PinCount = static_cast<std::size_t>(keep - begin);
            if (m_Brush)
            {
                if (lots.PinCount == lots.Pins.size())
                {
                    SetStatus("Zone limit reached. Use Auto to release a block.");
                    return;
                }
                lots.Pins[lots.PinCount++] = {point.x, point.y, *m_Brush};
            }
            ApplyImmediateEdit("Zone city block", next);
        };
        host->AddChild(std::move(map));
    }

    auto trackButton = [this](StringId id, auto action) {
        if (auto* button = FindById<Button>(id).Get())
            button->SetOnClick([this, action](UIEvent&) {
                if (auto* map = FindById<CityPlanView>("CityPlan"_sid).Get())
                    action(*map);
            });
    };
    using Mode = CityPlanView::Mode;
    trackButton("TrackEdit"_sid, [](CityPlanView& map) {
        map.SetMode(map.Tool() == Mode::Edit ? Mode::View : Mode::Edit);
    });
    trackButton("TrackDraw"_sid, [](CityPlanView& map) {
        map.SetMode(map.Tool() == Mode::Draw ? Mode::View : Mode::Draw);
    });
    trackButton("TrackSmooth"_sid, [](CityPlanView& map) { map.Smooth(); });
    trackButton("TrackRemove"_sid, [](CityPlanView& map) { map.RemovePoint(); });
    trackButton("TrackReset"_sid, [this](CityPlanView& map) {
        auto next = *m_Settings;
        next.Track = LoadCityPlan(next.Plan).Track;
        map.SetMode(Mode::View);
        ApplyImmediateEdit("Reset track shape", next);
    });

    auto brush = [this](StringId id, std::optional<ZoneType> zone) {
        if (auto* button = FindById<Button>(id).Get())
        {
            button->SetOnClick([this, zone](UIEvent&) {
                m_Brush = zone;
                RefreshBrush();
            });
        }
    };
    brush("CityHomes"_sid, ZoneType::Residential);
    brush("CityOffices"_sid, ZoneType::Commercial);
    brush("CityPark"_sid, ZoneType::Park);
    brush("CityAuto"_sid, std::nullopt);
    RefreshBrush();

    if (auto* clear = FindById<Button>("CityClearZones"_sid).Get())
        clear->SetOnClick([this](UIEvent&) {
            CitySettings next = *m_Settings;
            next.Lots.Pins = {};
            next.Lots.PinCount = 0;
            ApplyImmediateEdit("Clear zoning overrides", next);
        });

    if (auto* dropdown = FindById<Dropdown>("CityPreset"_sid).Get())
    {
        std::vector<Dropdown::Option> options;
        for (const auto& preset : kCityPresets)
        {
            Dropdown::Option opt{};
            opt.value = preset.Key;
            opt.label = preset.Label;
            opt.description = preset.Description;
            opt.pictureClass = std::string("city-preset-") + preset.Key;
            options.push_back(std::move(opt));
        }
        dropdown->SetMode(Dropdown::Mode::Ui);
        dropdown->SetOnValueChanged({});
        dropdown->SetOptions(options, static_cast<int>(m_Settings->Plan));
        dropdown->SetOnValueChanged([this, dropdown](const std::string&) {
            ApplyPreset(static_cast<CityPlan>(dropdown->GetSelectedIndex()));
        });
    }
    if (auto* reset = FindById<Button>("ProcgenCitiesResetButton"_sid).Get())
        reset->SetOnClick([this](UIEvent&) { ApplyPreset(m_Settings->Plan); });

    EnsureProceduralDefaults();
    RebuildControls();
}

void ProcgenCitiesPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void ProcgenCitiesPanel::SetStatus(const std::string& message)
{
    if (auto* statusLabel = FindById<Label>("ProcgenCitiesStatus"_sid).Get())
        statusLabel->SetText(message);
}

void ProcgenCitiesPanel::SpawnComponentInScene()
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
    {
        SetStatus("No active scene world available.");
        return;
    }

    ECS::EntityHandle entity = world->CreateEntity();
    world->AddComponent<Components::Name>(entity, Components::MakeName("Procedural City"));
    world->AddComponent<Components::Transform>(entity, Components::Transform{});
    const Components::ProcgenCity comp = MakeCityComponent(
        *m_Settings, m_Overrides.MaxBuildings);
    world->AddComponent<Components::ProcgenCity>(entity, comp);
    m_LastLiveEntity = entity;

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    Editor::EditorSceneCommands::Get().SelectEntity(entity);
    SetStatus("Spawned live Procedural City entity into active scene.");
}

void ProcgenCitiesPanel::EnsureProceduralDefaults()
{
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path root = am.GetAssetRoot();
    if (root.empty())
        return;

    const std::filesystem::path defaultsDir = root / "Procedural" / "ProcgenCities" / "Defaults";
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };
    const CityDefaultAssets defaults = EnsureCityDefaultAssets(defaultsDir, registerAssets, &am.GetRegistry());

    // Populate empty override slots only; keep every slot editable/clearable and never overwrite scenes.
    if (m_Overrides.RoadMaterialAsset.IsNull())
        m_Overrides.RoadMaterialAsset = defaults.RoadMaterial;
    if (m_Overrides.BuildingMaterialAsset.IsNull())
        m_Overrides.BuildingMaterialAsset = defaults.BuildingMaterial;
    if (m_Overrides.ParkPropAsset.IsNull())
        m_Overrides.ParkPropAsset = defaults.TreeProp;
    if (m_Overrides.VergeAssets[0].IsNull())
        m_Overrides.VergeAssets[0] = defaults.TreeProp;
    if (m_Overrides.VergeAssets[1].IsNull())
        m_Overrides.VergeAssets[1] = defaults.StoneProp;
    if (m_Overrides.VergeAssets[2].IsNull())
        m_Overrides.VergeAssets[2] = defaults.LeafLitterProp;
    if (m_Overrides.VergeAssets[3].IsNull())
        m_Overrides.VergeAssets[3] = defaults.GrassProp;
}

ECS::EntityHandle ProcgenCitiesPanel::FindLiveEntity(ECS::World* world)
{
    if (!world)
        return {};
    if (m_LastLiveEntity.IsValid() && world->IsValid(m_LastLiveEntity) &&
        world->GetComponent<Components::ProcgenCity>(m_LastLiveEntity))
        return m_LastLiveEntity;

    ECS::EntityHandle found{};
    world->Query<ECS::Read<Components::ProcgenCity>>().Each(
        [&](ECS::EntityHandle entity, const Components::ProcgenCity&) {
            if (!found.IsValid())
                found = entity;
        });
    m_LastLiveEntity = found;
    return found;
}

void ProcgenCitiesPanel::PushSettingsToLiveEntity(bool bumpRevision)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = FindLiveEntity(world);
    if (!world || !entity.IsValid())
        return;
    const auto* existing = world->GetComponent<Components::ProcgenCity>(entity);
    if (!existing)
        return;
    Components::ProcgenCity next = MakeCityComponent(*m_Settings, m_Overrides.MaxBuildings);
    next.CastsShadows = existing->CastsShadows;
    next.RoadThickness = existing->RoadThickness;
    next.Revision = bumpRevision ? (existing->Revision + 1u) : existing->Revision;
    SanitizeCityComponent(next);
    world->AddComponentImmediate(entity, next);
}

void ProcgenCitiesPanel::AutoRegenerateInPlace()
{
    if (m_IsAutoRegenerating || !m_Overrides.ReplacePrevious)
        return;
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world || !m_LastGeneratedRoot.IsValid() || !world->IsValid(m_LastGeneratedRoot))
        return;

    m_IsAutoRegenerating = true;
    Components::Transform rootTransform{};
    if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastGeneratedRoot))
        rootTransform = *existingXf;
    CitySceneOverrides nextOverrides = m_Overrides;
    if (m_Settings->Terrain == TrackTerrain::Scene)
        nextOverrides.OriginalTerrain = m_LastGeneratedOverrides.OriginalTerrain;
    const CitySceneSpawnReport report = ExecuteCitySpawn(*m_Settings, nextOverrides, rootTransform);
    if (report.RootEntity.IsValid())
    {
        if (m_LastGeneratedRoot.IsValid() && world->IsValid(m_LastGeneratedRoot))
            DestroyCityRoot(world, m_LastGeneratedRoot);
        nextOverrides.OriginalTerrain = report.OriginalTerrain;
        m_LastGeneratedRoot = report.RootEntity;
        m_LastGeneratedSettings = *m_Settings;
        m_LastGeneratedOverrides = nextOverrides;
        m_HasLastGeneratedSnapshot = true;
    }
    SetStatus(report.Summary);
    m_IsAutoRegenerating = false;
}

void ProcgenCitiesPanel::GenerateInScene()
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
    {
        SetStatus("No active scene world available.");
        return;
    }

    Components::Transform rootTransform{};
    ECS::EntityHandle oldRoot{};
    bool hadOld = false;
    if (m_Overrides.ReplacePrevious && m_LastGeneratedRoot.IsValid() && world->IsValid(m_LastGeneratedRoot))
    {
        if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastGeneratedRoot))
            rootTransform = *existingXf;
        oldRoot = m_LastGeneratedRoot;
        hadOld = m_HasLastGeneratedSnapshot;
    }

    auto cmd = std::make_unique<GenerateCityCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->OldRoot = oldRoot;
    cmd->RootTransform = rootTransform;
    cmd->OldSettings = m_LastGeneratedSettings;
    cmd->OldOverrides = m_LastGeneratedOverrides;
    cmd->HadOld = hadOld;
    cmd->NewSettings = *m_Settings;
    cmd->NewOverrides = m_Overrides;
    if (hadOld && m_Settings->Terrain == TrackTerrain::Scene)
        cmd->NewOverrides.OriginalTerrain = m_LastGeneratedOverrides.OriginalTerrain;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void ProcgenCitiesPanel::ClearGenerated()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world || !m_LastGeneratedRoot.IsValid() || !world->IsValid(m_LastGeneratedRoot))
    {
        SetStatus("No generated city to clear.");
        return;
    }

    auto cmd = std::make_unique<ClearCityCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->TargetRoot = m_LastGeneratedRoot;
    if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastGeneratedRoot))
        cmd->RootTransform = *existingXf;
    cmd->SavedSettings = m_LastGeneratedSettings;
    cmd->SavedOverrides = m_LastGeneratedOverrides;
    cmd->CanRegenerate = m_HasLastGeneratedSnapshot;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void ProcgenCitiesPanel::BeginEdit(const std::string& label)
{
    if (!m_Undo || m_ActiveEdit)
        return;
    SettingsSnapshotState state{m_Settings, m_Alive, this};
    Editor::UndoRedoService::SnapshotTarget target(
        state,
        &SettingsSnapshotState::Capture,
        &SettingsSnapshotState::Apply,
        &SettingsSnapshotState::Notify);
    m_ActiveEdit = m_Undo->BeginInteractiveEdit(label, std::move(target));
}

void ProcgenCitiesPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void ProcgenCitiesPanel::ApplyImmediateEdit(const std::string& label, const CitySettings& nextSettings)
{
    if (*m_Settings == nextSettings)
        return;
    if (m_Undo)
    {
        SettingsSnapshotState state{m_Settings, m_Alive, this};
        Editor::UndoRedoService::SnapshotTarget target(
            state,
            &SettingsSnapshotState::Capture,
            &SettingsSnapshotState::Apply,
            &SettingsSnapshotState::Notify);
        auto edit = m_Undo->BeginInteractiveEdit(label, std::move(target));
        edit.Preview([this, &nextSettings] {
            *m_Settings = nextSettings;
            m_Settings->Sanitize();
        });
        edit.Commit();
    }
    else
    {
        *m_Settings = nextSettings;
        m_Settings->Sanitize();
        PushSettingsToLiveEntity(true);
        AutoRegenerateInPlace();
    }
    RefreshMetrics();
}

void ProcgenCitiesPanel::AddFloatSlider(
    UIElement& body,
    const std::string& label,
    float current,
    float low,
    float high,
    float* memberPtr,
    const char* tooltip)
{
    auto onPreview = [this, label, memberPtr](float value) {
        BeginEdit("Procgen Cities: " + label);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
        else
        {
            *memberPtr = value;
            PushSettingsToLiveEntity(false);
            RefreshMetrics();
        }
    };
    auto onCommit = [this, memberPtr](float value) {
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
        else
        {
            *memberPtr = value;
            PushSettingsToLiveEntity(true);
            AutoRegenerateInPlace();
        }
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
}

void ProcgenCitiesPanel::AddIntSlider(
    UIElement& body,
    const std::string& label,
    int current,
    int low,
    int high,
    int* memberPtr,
    const char* tooltip)
{
    auto onPreview = [this, label, memberPtr, low, high](float value) {
        BeginEdit("Procgen Cities: " + label);
        const int rounded = std::clamp(static_cast<int>(value + 0.5f), low, high);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([memberPtr, rounded] { *memberPtr = rounded; });
        else
        {
            *memberPtr = rounded;
            PushSettingsToLiveEntity(false);
            RefreshMetrics();
        }
    };
    auto onCommit = [this, memberPtr, low, high](float value) {
        const int rounded = std::clamp(static_cast<int>(value + 0.5f), low, high);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([memberPtr, rounded] { *memberPtr = rounded; });
        else
        {
            *memberPtr = rounded;
            PushSettingsToLiveEntity(true);
            AutoRegenerateInPlace();
        }
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto row = InspectorDrag::AddFloatSliderRow(
        &body, label, static_cast<float>(current), static_cast<float>(low), static_cast<float>(high),
        onPreview, onCommit, tooltip);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, static_cast<float>(current));
}

void ProcgenCitiesPanel::RefreshBrush()
{
    auto select = [this](StringId id, std::optional<ZoneType> zone) {
        if (auto* button = FindById<Button>(id).Get())
        {
            button->AddClass("secondary");
            button->RemoveClass("primary");
            if (zone == m_Brush)
                button->AddClass("procgen-cities-toggle-active");
            else
                button->RemoveClass("procgen-cities-toggle-active");
        }
    };
    select("CityHomes"_sid, ZoneType::Residential);
    select("CityOffices"_sid, ZoneType::Commercial);
    select("CityPark"_sid, ZoneType::Park);
    select("CityAuto"_sid, std::nullopt);
}

void ProcgenCitiesPanel::RefreshTrackTools()
{
    auto* map = FindById<CityPlanView>("CityPlan"_sid).Get();
    if (!map)
        return;
    const bool enabled = m_Settings->RaceCircuit;
    const bool edit = enabled && map->Tool() == CityPlanView::Mode::Edit;
    const bool draw = enabled && map->Tool() == CityPlanView::Mode::Draw;
    auto visible = [this](StringId id, bool show) {
        if (auto* element = FindById<UIElement>(id).Get())
        {
            if (show)
                element->RemoveClass("city-plan-hidden");
            else
                element->AddClass("city-plan-hidden");
        }
    };
    auto active = [this](StringId id, bool selected) {
        if (auto* button = FindById<Button>(id).Get())
        {
            button->AddClass("secondary");
            button->RemoveClass("primary");
            if (selected)
                button->AddClass("procgen-cities-toggle-active");
            else
                button->RemoveClass("procgen-cities-toggle-active");
        }
    };
    visible("TrackTools"_sid, enabled);
    visible("CityBrushes"_sid, !m_Settings->TrackOnly() && !edit && !draw);
    visible("TrackRemove"_sid, edit);
    visible("TrackSmooth"_sid, edit);
    active("TrackEdit"_sid, edit);
    active("TrackDraw"_sid, draw);
    if (auto* remove = FindById<Button>("TrackRemove"_sid).Get())
        remove->SetEnabled(map->CanRemove());
    if (auto* reset = FindById<Button>("TrackReset"_sid).Get())
        reset->SetEnabled(m_Settings->Track != LoadCityPlan(m_Settings->Plan).Track);
    if (auto* help = FindById<Label>("CityPlanHelp"_sid).Get())
    {
        if (draw)
            help->SetText(m_Settings->TrackOnly() ?
                "Draw one loop and release near the start. Escape cancels the stroke." :
                "Draw a loop around the city. The track expands to clear the district.");
        else if (edit)
            help->SetText("Drag a point or its gold handles. Click the curve to add a point. Generate to apply.");
        else
            help->SetText(m_Settings->TrackOnly() ? "Edit the course or sketch a new loop. White marks the finish." :
                          "Choose a zone and click a block. Auto restores its original zoning.");
    }
}

void ProcgenCitiesPanel::RefreshMetrics()
{
    const bool terrain = m_Settings->RaceCircuit && m_Settings->Terrain == TrackTerrain::Scene;
    const auto heights = terrain && m_Overrides.ReplacePrevious && m_LastGeneratedRoot.IsValid()
        ? OriginalCourseTerrain(m_LastGeneratedOverrides.OriginalTerrain) : TerrainQuery{};
    auto preview = GenerateCityPipeline(*m_Settings, heights);
    m_LastMetrics = preview.Metrics;
    const auto count = std::min(m_LastMetrics.Buildings, static_cast<std::size_t>(m_Overrides.MaxBuildings));
    float tallest = 0.0f;
    for (std::size_t i = 0; i < count; ++i)
        tallest = std::max(tallest, preview.Buildings[i].TotalHeight);
    float distance = 0.0f;
    float covered = 0.0f;
    for (const auto& road : preview.Roads.Segments)
    {
        if (road.Circuit)
        {
            const auto& a = preview.Roads.Nodes[road.StartNode];
            const auto& b = preview.Roads.Nodes[road.EndNode];
            const float length = std::hypot(Distance2(a.Position, b.Position), a.Elevation - b.Elevation);
            distance += length;
            if (road.Tunnel)
                covered += length;
        }
    }
    if (auto* dropdown = FindById<Dropdown>("CityPreset"_sid).Get())
        dropdown->SetSelectedIndexWithoutNotify(static_cast<int>(m_Settings->Plan));
    const bool trackOnly = m_Settings->TrackOnly();
    const std::string length = FormatFixed(distance / 1000.0f, 2) + " km";
    const auto error = m_Settings->RaceCircuit && m_Settings->Track.Count ?
        CheckTrack(EditableTrack(*m_Settings), *m_Settings) : std::string_view{};
    if (auto* generate = FindById<Button>("ProcgenCitiesGenerateButton"_sid).Get())
    {
        generate->SetEnabled(error.empty());
        generate->SetText(trackOnly ? "Generate Track" : "Generate City");
    }
    if (auto* map = FindById<CityPlanView>("CityPlan"_sid).Get())
        map->SetPlan(preview, count);
    RefreshTrackTools();
    if (auto* stats = FindById<Label>("CityPlanStats"_sid).Get())
    {
        if (trackOnly)
            stats->SetText(length + " lap  ·  " +
                           FormatFixed(std::max(9.0f, 2.0f * m_Settings->Lanes.HighwayLanesPerDirection *
                                             m_Settings->Lanes.LaneWidth), 1) + " m wide  ·  " +
                           (covered > 0 ? FormatFixed(covered, 0) + " m in tunnels" : "Closed circuit"));
        else
            stats->SetText((distance > 0.0f ? length + "  ·  " : "") + std::to_string(m_LastMetrics.ResidentialBlocks) + " residential  ·  " +
                       std::to_string(m_LastMetrics.CommercialBlocks) + " commercial  ·  " +
                       std::to_string(m_LastMetrics.ParkBlocks) + (m_LastMetrics.ParkBlocks == 1 ? " park  ·  " : " parks  ·  ") +
                       FormatFixed(tallest, 0) + " m tallest");
    }
    if (!error.empty())
        SetStatus(std::string(error));
    else if (terrain && !heights)
        SetStatus("Generate to sample scene terrain and preview tunnel locations.");
    else if (trackOnly)
    {
        const std::string plan = kCityPresets[static_cast<std::size_t>(m_Settings->Plan)].Label;
        SetStatus(plan + "  ·  " + length + " lap. Generate Track to update the scene.");
    }
    else if (!count)
        SetStatus("No buildings fit. Try smaller lots or zone more blocks for homes.");
    else if (count < m_LastMetrics.Buildings)
        SetStatus(std::to_string(count) + " of " + std::to_string(m_LastMetrics.Buildings) +
                  " buildings shown. Raise Max Buildings in Scene Output to include more.");
    else
        SetStatus(std::to_string(count) + " buildings planned. Generate City to update the scene.");

    if (auto* roadsLabel = FindById<Label>("ProcgenCitiesMetricsRoads"_sid).Get())
    {
        roadsLabel->SetText(
            "Roads: " + std::to_string(m_LastMetrics.RoadSegments) + " segments, " +
            std::to_string(m_LastMetrics.Intersections) + " intersections (" +
            std::to_string(m_LastMetrics.RoadNodes) + " nodes)");
    }

    if (auto* blocksLabel = FindById<Label>("ProcgenCitiesMetricsBlocks"_sid).Get())
    {
        blocksLabel->SetText(
            "Urban: " + std::to_string(m_LastMetrics.Blocks) + " blocks, " +
            std::to_string(m_LastMetrics.Lots) + " lots, " +
            std::to_string(m_LastMetrics.Buildings) + " buildings (" +
            std::to_string(m_LastMetrics.BuildingTriangles) + " tris)");
    }

    if (auto* lanesLabel = FindById<Label>("ProcgenCitiesMetricsLanes"_sid).Get())
    {
        lanesLabel->SetText(
            "Lanes: " + std::to_string(m_LastMetrics.Lanes) + " lanes, " +
            std::to_string(m_LastMetrics.TurnConnectors) + " connectors, " +
            std::to_string(m_LastMetrics.Crosswalks) + " crosswalks");
    }

    if (auto* geoLabel = FindById<Label>("ProcgenCitiesMetricsGeometry"_sid).Get())
    {
        geoLabel->SetText(
            "Grid & Assembly: " + std::to_string(m_LastMetrics.QuadGridFaces) +
            " quads (err " + FormatFixed(m_LastMetrics.QuadMeanAngleErrorDeg, 1) + " deg), " +
            std::to_string(m_LastMetrics.ModularPieces) + " modules");
    }
}

void ProcgenCitiesPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("ProcgenCitiesFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    if (m_Settings->TrackOnly())
    {
        UIElement& body = AddSection(*fields, "Course layout");
        AddFloatSlider(body, "Course Size", m_Settings->Roads.WorldRadius, 120.0f, 220.0f,
                       &m_Settings->Roads.WorldRadius, "Increase the length and radius of the course.");
        AddFloatSlider(body, "Lane Width", m_Settings->Lanes.LaneWidth, 2.4f, 5.0f,
                       &m_Settings->Lanes.LaneWidth, "Width of each lane. The circuit has a minimum width of 9 meters.");
        AddIntSlider(body, "Lanes Per Side", m_Settings->Lanes.HighwayLanesPerDirection, 1, 3,
                     &m_Settings->Lanes.HighwayLanesPerDirection, "Expand the running surface on both sides.");
        BuildTerrainSection(*fields);
        BuildSurfaceSection(*fields);
        BuildVergeSection(*fields);
        RefreshMetrics();
        return;
    }
    BuildRoadSection(*fields);
    if (m_Settings->RaceCircuit)
        BuildTerrainSection(*fields);
    BuildSurfaceSection(*fields);
    BuildVergeSection(*fields);
    BuildBlockLotSection(*fields);
    BuildBuildingSection(*fields);
    BuildSceneOutputSection(*fields);
    BuildLaneSection(*fields);
    BuildQuadGridSection(*fields);
    BuildModularSection(*fields);
    RefreshMetrics();
}

void ProcgenCitiesPanel::BuildTerrainSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Terrain and banking");
    std::vector<Dropdown::Option> options;
    for (const auto* name : {"Flat", "Scene terrain", "Hills"})
    {
        Dropdown::Option option{};
        option.value = name;
        option.label = name;
        options.push_back(std::move(option));
    }
    auto* source = InspectorUI::AddDropdownRow(&body, "Terrain", options, static_cast<int>(m_Settings->Terrain),
                                              "Use a flat base, grade the loaded terrain, or build a hillside course.");
    source->SetId("CourseTerrain");
    source->SetMode(Dropdown::Mode::Ui);
    source->SetOnValueChanged([this, source](const std::string&) {
        CitySettings next = *m_Settings;
        next.Terrain = static_cast<TrackTerrain>(source->GetSelectedIndex());
        ApplyImmediateEdit("Change course terrain", next);
        PostSafeAction([alive = m_Alive, this] {
            if (*alive)
                RebuildControls();
        });
    });
    AddFloatSlider(body, "Bank (degrees)", m_Settings->BankDegrees, 0, 12, &m_Settings->BankDegrees,
                   "Raise the outside edge of each corner. Straights and intersections stay level across the road.");
    if (m_Settings->Terrain == TrackTerrain::Flat)
        return;
    if (m_Settings->Terrain == TrackTerrain::Scene)
        AddHintLine(body, "Generate samples the loaded terrain and adds a removable road cut. Keep the loop inside the terrain.");
    else
        AddHintLine(body, "Gold sections of the loop pass through tunnels.");
    AddFloatSlider(body, "Max Grade (%)", m_Settings->GradePercent, 1, 12, &m_Settings->GradePercent,
                   "Limit climbs and descents. Lower grades cut deeper into hills.");
    AddFloatSlider(body, "Cut Falloff (m)", m_Settings->CutFalloff, 3, 30, &m_Settings->CutFalloff,
                   "Distance to blend the road bed into the hillside.");
    AddFloatSlider(body, "Tunnel Depth (m)", m_Settings->TunnelDepth, 0, 30, &m_Settings->TunnelDepth,
                   "Cover deep cuts with tunnels. Zero leaves all cuts open. The minimum cover depth is 7.5 meters.");
}

void ProcgenCitiesPanel::BuildSurfaceSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Road surface");
    std::vector<Dropdown::Option> options;
    for (std::size_t i = 0; i < kRoadSurfaceNames.size(); ++i)
    {
        Dropdown::Option option{};
        option.value = kRoadSurfaceNames[i];
        option.label = option.value;
        option.pictureClass = "city-preset-Road" + std::to_string(i);
        options.push_back(std::move(option));
    }
    auto* surface = InspectorUI::AddDropdownRow(&body, "Surface", options, static_cast<int>(m_Settings->Surface),
                                               "Generate a tileable road texture. Grip stays the same.");
    surface->SetId("CitySurface");
    surface->SetMode(Dropdown::Mode::Ui);
    surface->SetOnValueChanged([this, surface](const std::string&) {
        CitySettings next = *m_Settings;
        next.Surface = static_cast<RoadSurface>(surface->GetSelectedIndex());
        ApplyImmediateEdit("Change road surface", next);
    });
    AddFloatSlider(body, "Wear", m_Settings->Wear, 0, 1, &m_Settings->Wear, "Add weathering, patches and cracks.");
    auto& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
    InspectorUI::AddAssetFieldRow(&body, "Road Material", m_Overrides.RoadMaterialAsset, {AssetType::Material},
                                  &registry, [this](const GUID& g) { m_Overrides.RoadMaterialAsset = g; },
                                  nullptr, "Overrides the generated road surface. Clear to use the texture above.");
    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Replace Previous", "Replace the last generated plan in place instead of spawning another root.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Overrides.ReplacePrevious))
            toggle->SetOnValueChanged([this](bool enabled) { m_Overrides.ReplacePrevious = enabled; });
    }
}

void ProcgenCitiesPanel::BuildVergeSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, m_Settings->RaceCircuit ? "Trackside scenery" : "City scenery");
    AddHintLine(body, "Set coverage to zero to remove a layer. Assign a model or prefab to replace it.");
    AddFloatSlider(body, "Extra Setback", m_Settings->VergeOffset, 0, 20, &m_Settings->VergeOffset,
                   "Move scenery farther from the road in meters. Allow room for large replacements.");
    auto& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
    constexpr std::array names{"Trees", "Stones", "Leaf Litter", "Grass"};
    static_assert(names.size() == kVergeLayers);
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        AddFloatSlider(body, names[i], m_Settings->Coverage[i], 0, 1, &m_Settings->Coverage[i],
                       "Control how often this layer appears alongside the circuit.");
        InspectorUI::AddAssetFieldRow(&body, std::string(names[i]) + " Asset", m_Overrides.VergeAssets[i],
                                      {AssetType::Model, AssetType::Prefab}, &registry,
                                      [this, i](const GUID& asset) { m_Overrides.VergeAssets[i] = asset; },
                                      nullptr, "Clear to restore procedural scenery.");
    }
    auto scale = InspectorDrag::AddFloatSliderRow(
        &body, "Asset Scale", m_Overrides.VergeScale, 0.1f, 5.0f,
        [this](float v) { m_Overrides.VergeScale = v; },
        [this](float v) { m_Overrides.VergeScale = v; m_Overrides.Sanitize(); },
        "Uniform scale for all trackside replacements.");
    InspectorDrag::SetupLabelDragSlider(scale.Label, scale.Slider, nullptr, nullptr, m_Overrides.VergeScale);
}

void ProcgenCitiesPanel::BuildSceneOutputSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Scene Output & Object Overrides");
    AddHintLine(body, "Leave slots empty to generate procedural 3D meshes. Assign any Model, Prefab, or Material to replace generated objects.");

    AssetRegistry* registry = &EngineCore::GetInstance().GetAssetManager().GetRegistry();
    const std::vector<AssetType> objectTypes = {AssetType::Model, AssetType::Prefab};
    const std::vector<AssetType> materialTypes = {AssetType::Material};

    InspectorUI::AddAssetFieldRow(&body, "Commercial Building", m_Overrides.CommercialBuildingAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.CommercialBuildingAsset = g; },
                                  nullptr, "Model or Prefab used in place of generated commercial buildings.");
    InspectorUI::AddAssetFieldRow(&body, "Residential Building", m_Overrides.ResidentialBuildingAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.ResidentialBuildingAsset = g; },
                                  nullptr, "Model or Prefab used in place of generated residential buildings.");
    InspectorUI::AddAssetFieldRow(&body, "Park Prop", m_Overrides.ParkPropAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.ParkPropAsset = g; },
                                  nullptr, "Optional Model or Prefab placed at the center of each park block.");
    InspectorUI::AddAssetFieldRow(&body, "Building Material", m_Overrides.BuildingMaterialAsset,
                                  materialTypes, registry,
                                  [this](const GUID& g) { m_Overrides.BuildingMaterialAsset = g; },
                                  nullptr, "Optional Material override applied to generated buildings.");

    auto scaleRow = InspectorDrag::AddFloatSliderRow(
        &body, "Replacement Scale", m_Overrides.ReplacementScale, 0.1f, 5.0f,
        [this](float v) { m_Overrides.ReplacementScale = v; },
        [this](float v) { m_Overrides.ReplacementScale = v; m_Overrides.Sanitize(); },
        "Uniform scale multiplier applied to replacement Models and Prefabs.");
    InspectorDrag::SetupLabelDragSlider(scaleRow.Label, scaleRow.Slider, nullptr, nullptr, m_Overrides.ReplacementScale);

    auto maxBldgRow = InspectorDrag::AddFloatSliderRow(
        &body, "Max Buildings", static_cast<float>(m_Overrides.MaxBuildings), 10.0f, 200.0f,
        [this](float v) { m_Overrides.MaxBuildings = static_cast<int>(v + 0.5f); },
        [this](float v) { m_Overrides.MaxBuildings = static_cast<int>(v + 0.5f); m_Overrides.Sanitize(); RefreshMetrics(); },
        "Maximum number of buildings spawned into the scene.");
    InspectorDrag::SetupLabelDragSlider(maxBldgRow.Label, maxBldgRow.Slider, nullptr, nullptr, static_cast<float>(m_Overrides.MaxBuildings));
}

void ProcgenCitiesPanel::BuildRoadSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Street Layout");
    AddHintLine(body, "Street Bend curves the grid. Radial Blend turns roads toward the center.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Race Circuit", "Connect four streets to a closed course around the city.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->RaceCircuit))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                CitySettings next = *m_Settings;
                next.RaceCircuit = enabled;
                ApplyImmediateEdit("Toggle Race Circuit", next);
                PostSafeAction([alive = m_Alive, this] {
                    if (*alive)
                        RebuildControls();
                });
            });
        }
    }
    AddFloatSlider(body, "Street Bend", m_Settings->Roads.StreetBend, 0.0f, 1.0f,
                   &m_Settings->Roads.StreetBend, "Curve street corridors together through the center of the city.");
    AddFloatSlider(body, "World Radius", m_Settings->Roads.WorldRadius, 40.0f, 220.0f,
                   &m_Settings->Roads.WorldRadius, "Outer radius for street growth and density falloff.");
    AddFloatSlider(body, "Grid Angle", m_Settings->Roads.GridAngleDegrees, -90.0f, 90.0f,
                   &m_Settings->Roads.GridAngleDegrees, "Primary arterial orientation in degrees.");
    AddFloatSlider(body, "Radial Blend", m_Settings->Roads.RadialBlend, 0.0f, 1.0f,
                   &m_Settings->Roads.RadialBlend, "Blend weight between orthogonal grid and radial field.");
    AddFloatSlider(body, "Highway Spacing", m_Settings->Roads.HighwaySpacing, 24.0f, 96.0f,
                   &m_Settings->Roads.HighwaySpacing, "Spacing between primary arterial corridors.");
    AddFloatSlider(body, "Local Spacing", m_Settings->Roads.LocalSpacing, 12.0f, 48.0f,
                   &m_Settings->Roads.LocalSpacing, "Spacing between local residential streets.");
    AddFloatSlider(body, "Snap Radius", m_Settings->Roads.SnapRadius, 1.5f, 12.0f,
                   &m_Settings->Roads.SnapRadius, "Merge radius for snapping nearby road intersections.");
    AddFloatSlider(body, "Max Slope", m_Settings->Roads.MaxSlope, 0.1f, 1.0f,
                   &m_Settings->Roads.MaxSlope, "Maximum terrain rise-over-run permitted for road growth.");
}

void ProcgenCitiesPanel::BuildBlockLotSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Blocks and Lots");
    AddHintLine(body, "Lots need enough frontage for a building and both side setbacks.");

    AddFloatSlider(body, "Front Setback", m_Settings->Lots.SetbackFront, 0.0f, 8.0f,
                   &m_Settings->Lots.SetbackFront, "Setback distance from the inset street edge.");
    AddFloatSlider(body, "Side Setback", m_Settings->Lots.SetbackSide, 0.0f, 6.0f,
                   &m_Settings->Lots.SetbackSide, "Minimum lateral gap between adjacent building lots.");
    AddFloatSlider(body, "Min Lot Width", m_Settings->Lots.MinLotWidth, 4.0f, 20.0f,
                   &m_Settings->Lots.MinLotWidth, "Minimum frontage width of a packed parcel.");
    AddFloatSlider(body, "Max Lot Width", m_Settings->Lots.MaxLotWidth, 8.0f, 36.0f,
                   &m_Settings->Lots.MaxLotWidth, "Maximum frontage width of a packed parcel.");
    AddFloatSlider(body, "Park Threshold", m_Settings->Lots.ParkAreaThreshold, 40.0f, 900.0f,
                   &m_Settings->Lots.ParkAreaThreshold, "Automatically reserve smaller blocks as parks, in square meters.");
    AddFloatSlider(body, "Commercial Ratio", m_Settings->Lots.CommercialRadiusRatio, 0.1f, 1.0f,
                   &m_Settings->Lots.CommercialRadiusRatio, "Normalized radius assigned to commercial zoning.");
}

void ProcgenCitiesPanel::BuildLaneSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Lane Graph");
    AddHintLine(body, "Synthesizes directed lanes, junction turn connectors, stop bars, and crosswalk markers.");

    AddFloatSlider(body, "Lane Width", m_Settings->Lanes.LaneWidth, 2.2f, 5.0f,
                   &m_Settings->Lanes.LaneWidth, "Lateral width of each traffic lane.");
    AddIntSlider(body, "Highway Lanes", m_Settings->Lanes.HighwayLanesPerDirection, 1, 4,
                 &m_Settings->Lanes.HighwayLanesPerDirection, "Directed lanes per side on arterial roads.");
    AddIntSlider(body, "Local Lanes", m_Settings->Lanes.LocalLanesPerDirection, 1, 3,
                 &m_Settings->Lanes.LocalLanesPerDirection, "Directed lanes per side on local streets.");
    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Right-Hand Traffic", "Flip driving lane offset side across road centerlines.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->Lanes.RightHandTraffic))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                CitySettings next = *m_Settings;
                next.Lanes.RightHandTraffic = enabled;
                ApplyImmediateEdit("Toggle Traffic Side", next);
            });
        }
    }
}

void ProcgenCitiesPanel::BuildBuildingSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Building Grammar");
    AddHintLine(body, "Set floor heights, window spacing and roof shapes. Each window has a recessed room.");

    AddFloatSlider(body, "Floor Height", m_Settings->Buildings.FloorHeight, 2.4f, 5.0f,
                   &m_Settings->Buildings.FloorHeight, "Story height for upper shaft and crown floors.");
    AddFloatSlider(body, "Bay Width", m_Settings->Buildings.BayWidth, 1.8f, 6.0f,
                   &m_Settings->Buildings.BayWidth, "Target horizontal bay rhythm along each facade.");
    AddFloatSlider(body, "Podium Setback", m_Settings->Buildings.PodiumSetback, 0.0f, 2.5f,
                   &m_Settings->Buildings.PodiumSetback, "Horizontal setback from podium to tower shaft.");
    AddFloatSlider(body, "Crown Setback", m_Settings->Buildings.CrownSetback, 0.0f, 3.0f,
                   &m_Settings->Buildings.CrownSetback, "Additional upper setback applied to crown floors.");
    AddIntSlider(body, "Commercial Max", m_Settings->Buildings.CommercialMaxFloors, 2, 24,
                 &m_Settings->Buildings.CommercialMaxFloors, "Upper floor count bound for commercial lots.");
    AddIntSlider(body, "Residential Max", m_Settings->Buildings.ResidentialMaxFloors, 1, 12,
                 &m_Settings->Buildings.ResidentialMaxFloors, "Upper floor count bound for residential lots.");
    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Roof Variety", "Allow gabled and hipped roofs on residential buildings.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->Buildings.EnableRoofVariety))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                CitySettings next = *m_Settings;
                next.Buildings.EnableRoofVariety = enabled;
                ApplyImmediateEdit("Toggle Roof Variety", next);
            });
        }
    }
}

void ProcgenCitiesPanel::BuildQuadGridSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Irregular Quad Grid");
    AddHintLine(body, "Hex-ring triangulation, random pair merging, all-quad refinement, and Laplacian/edge relaxation.");

    AddIntSlider(body, "Ring Count", m_Settings->QuadGrid.RingCount, 1, 8,
                 &m_Settings->QuadGrid.RingCount, "Number of concentric hexagonal rings.");
    AddFloatSlider(body, "Pair Merge Prob", m_Settings->QuadGrid.PairMergeProbability, 0.0f, 1.0f,
                   &m_Settings->QuadGrid.PairMergeProbability, "Probability of merging adjacent triangles into quads.");
    AddIntSlider(body, "Relax Iterations", m_Settings->QuadGrid.RelaxationIterations, 0, 80,
                 &m_Settings->QuadGrid.RelaxationIterations, "Iterations of combined Laplacian and edge-length relaxation.");
    AddFloatSlider(body, "Laplacian Weight", m_Settings->QuadGrid.LaplacianWeight, 0.0f, 1.0f,
                   &m_Settings->QuadGrid.LaplacianWeight, "Strength of vertex smoothing toward neighbor averages.");
    AddFloatSlider(body, "Edge Weight", m_Settings->QuadGrid.EdgeLengthWeight, 0.0f, 1.0f,
                   &m_Settings->QuadGrid.EdgeLengthWeight, "Strength of spring pull toward mean edge length.");
}

void ProcgenCitiesPanel::BuildModularSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Modular Voxel Assembly");
    AddHintLine(body, "Recursive weighted-random voxel assembly snapping typed connector markers with collision checks.");

    AddIntSlider(body, "Max Depth", m_Settings->Modular.MaxDepth, 1, 12,
                 &m_Settings->Modular.MaxDepth, "Maximum recursive socket expansion depth.");
    AddIntSlider(body, "Max Pieces", m_Settings->Modular.MaxPieces, 1, 180,
                 &m_Settings->Modular.MaxPieces, "Maximum total modular voxel pieces placed.");
    AddIntSlider(body, "Bounds Radius", m_Settings->Modular.BoundsHalfExtentX, 2, 24,
                 &m_Settings->Modular.BoundsHalfExtentX, "Horizontal X assembly volume half-extent in voxels.");
    AddIntSlider(body, "Bounds Height", m_Settings->Modular.BoundsMaxY, 2, 24,
                 &m_Settings->Modular.BoundsMaxY, "Maximum assembly elevation in voxels.");
    AddFloatSlider(body, "Termination Bias", m_Settings->Modular.TerminationBias, 0.0f, 0.9f,
                   &m_Settings->Modular.TerminationBias, "Bias toward placing roof cap terminators on open sockets.");
}

} // namespace GameEngine::ProcgenCities
