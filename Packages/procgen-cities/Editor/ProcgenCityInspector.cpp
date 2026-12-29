#include "ProcgenCityInspector.h"

#include "CityTextures.h"
#include "AssetCore/AssetTypes.h"
#include "Assets/AssetManager.h"
#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Name.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Mathematics/BezierCurve.h"
#include "ProcgenCitiesPipeline.h"
#include "ProcgenCitiesSceneBuilder.h"
#include "ProcgenCityComponent.h"
#include "Types/FlatMap.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Toggle.h"
#include "UI/InspectorSection.h"
#include "UI/ResolvedStyle.h"
#include "UI/UIManager.h"
#include "UI/UIPrimitive.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::ProcgenCities
{
namespace
{

struct EntityKey
{
    uint64_t WorldId = 0u;
    uint64_t EntityBits = 0u;

    bool operator==(const EntityKey& other) const noexcept
    {
        return WorldId == other.WorldId && EntityBits == other.EntityBits;
    }

    bool operator<(const EntityKey& other) const noexcept
    {
        if (WorldId != other.WorldId)
            return WorldId < other.WorldId;
        return EntityBits < other.EntityBits;
    }
};

enum class PlanMode { View, Edit, Draw };

struct CityEditorState
{
    std::shared_ptr<CitySettings> Settings = std::make_shared<CitySettings>(LoadCityPlan(CityPlan::Downtown));
    CitySceneOverrides Overrides{};
    std::optional<ZoneType> Brush = ZoneType::Residential;
    PlanMode Mode = PlanMode::View;
    GUID DefaultRoadMaterial{};
    GUID LastSpawnedRoadMaterial{};
    GUID LastSpawnedCommercialMaterial{};
    GUID LastSpawnedBuildingMaterial{};
    std::chrono::steady_clock::time_point LastRegenTime{};
    bool PendingRegen = false;
    bool IsRegenerating = false;
    std::shared_ptr<bool> Alive = std::make_shared<bool>(true);
};

FlatMap<EntityKey, std::shared_ptr<CityEditorState>>& EditorStateMap()
{
    static FlatMap<EntityKey, std::shared_ptr<CityEditorState>> s_States;
    return s_States;
}

std::string MakeCityNameString(const std::string& text)
{
    return text.empty() ? std::string("Procedural City") : text;
}

Components::Name MakeCityName(const std::string& text)
{
    Components::Name name{};
    std::strncpy(name.value, text.c_str(), sizeof(name.value) - 1u);
    return name;
}

void NotifyCityComponentChanged(Editor::EditorChangeNotifications* notifications,
                                ECS::World* world,
                                ECS::EntityHandle entity,
                                bool preview)
{
    if (!notifications || !world)
        return;
    Editor::EditorChangeNotifications::ComponentChangedEvent ev{};
    ev.world = world;
    ev.entity = entity;
    ev.componentType = ECS::GetComponentTypeId<Components::ProcgenCity>();
    ev.kind = preview ? Editor::EditorChangeNotifications::ChangeKind::Preview
                      : Editor::EditorChangeNotifications::ChangeKind::Commit;
    notifications->NotifyComponentChanged(ev);
}

void EnsureStateDefaults(CityEditorState& state)
{
    if (!EngineCore::GetInstance().IsInitialized())
        return;
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path root = am.GetAssetRoot();
    if (root.empty())
        return;

    const std::filesystem::path defaultsDir = root / "Procedural" / "ProcgenCities" / "Defaults";
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };
    const CityDefaultAssets defaults = EnsureCityDefaultAssets(defaultsDir, registerAssets, &am.GetRegistry());
    state.DefaultRoadMaterial = defaults.RoadMaterial;
    if (state.Overrides.BuildingMaterialAsset.IsNull())
        state.Overrides.BuildingMaterialAsset = defaults.BuildingMaterial;
    if (state.Overrides.ParkPropAsset.IsNull())
        state.Overrides.ParkPropAsset = defaults.TreeProp;
    if (state.Overrides.VergeAssets[0].IsNull())
        state.Overrides.VergeAssets[0] = defaults.TreeProp;
    if (state.Overrides.VergeAssets[1].IsNull())
        state.Overrides.VergeAssets[1] = defaults.StoneProp;
    if (state.Overrides.VergeAssets[2].IsNull())
        state.Overrides.VergeAssets[2] = defaults.LeafLitterProp;
    if (state.Overrides.VergeAssets[3].IsNull())
        state.Overrides.VergeAssets[3] = defaults.GrassProp;
}

std::shared_ptr<CityEditorState> GetOrCreateCityState(ECS::World& world, ECS::EntityHandle entity)
{
    const EntityKey key{world.GetWorldId(), entity.Bits()};
    auto& map = EditorStateMap();
    if (auto* existing = map.Find(key); existing && *existing)
        return *existing;

    auto state = std::make_shared<CityEditorState>();
    if (const auto* comp = world.GetComponent<Components::ProcgenCity>(entity))
    {
        const CityPlan plan = (comp->Plan < static_cast<uint8_t>(CityPlan::Count))
                                  ? static_cast<CityPlan>(comp->Plan)
                                  : CityPlan::Downtown;
        *state->Settings = LoadCityPlan(plan);
        const CitySettings fromComp = ToCitySettings(*comp);
        state->Settings->Seed = fromComp.Seed;
        state->Settings->Plan = fromComp.Plan;
        state->Settings->Surface = fromComp.Surface;
        state->Settings->Circuit = fromComp.Circuit;
        state->Settings->RaceCircuit = fromComp.RaceCircuit;
        state->Settings->Roads.WorldRadius = fromComp.Roads.WorldRadius;
        state->Settings->Roads.GridAngleDegrees = fromComp.Roads.GridAngleDegrees;
        state->Settings->Roads.StreetBend = fromComp.Roads.StreetBend;
        state->Settings->Roads.RadialBlend = fromComp.Roads.RadialBlend;
        state->Settings->Roads.HighwaySpacing = fromComp.Roads.HighwaySpacing;
        state->Settings->Roads.LocalSpacing = fromComp.Roads.LocalSpacing;
        state->Settings->Lots.HighwayHalfWidth = fromComp.Lots.HighwayHalfWidth;
        state->Settings->Lots.LocalHalfWidth = fromComp.Lots.LocalHalfWidth;
        state->Settings->Buildings.FloorHeight = fromComp.Buildings.FloorHeight;
        state->Settings->Buildings.CommercialMinFloors = fromComp.Buildings.CommercialMinFloors;
        state->Settings->Buildings.CommercialMaxFloors = fromComp.Buildings.CommercialMaxFloors;
        state->Settings->Buildings.ResidentialMinFloors = fromComp.Buildings.ResidentialMinFloors;
        state->Settings->Buildings.ResidentialMaxFloors = fromComp.Buildings.ResidentialMaxFloors;
        state->Settings->Sanitize();
        state->Overrides.MaxBuildings = std::clamp(comp->MaxBuildings, 10, 200);
    }
    EnsureStateDefaults(*state);
    map.GetOrInsert(key) = state;
    return state;
}

void CaptureDroppedChildMaterials(ECS::World& world, ECS::EntityHandle root, CityEditorState& state)
{
    if (!root.IsValid() || !world.IsValid(root))
        return;
    std::vector<ECS::EntityHandle> groups;
    Components::ChildrenOf(world, root, groups);
    for (const ECS::EntityHandle group : groups)
    {
        const auto* gname = world.GetComponent<Components::Name>(group);
        if (!gname)
            continue;
        const std::string_view gv(gname->value);
        std::vector<ECS::EntityHandle> items;
        Components::ChildrenOf(world, group, items);
        for (const ECS::EntityHandle item : items)
        {
            const auto* mr = world.GetComponent<Components::MeshRenderer>(item);
            const auto* iname = world.GetComponent<Components::Name>(item);
            if (!mr || !iname)
                continue;
            const GUID mat = mr->materialAssetGuid.ToGuid();
            if (mat.IsNull())
                continue;
            const std::string_view iv(iname->value);
            if (gv == "Roads" && iv == "City_Roads")
            {
                if (!state.LastSpawnedRoadMaterial.IsNull() && mat != state.LastSpawnedRoadMaterial)
                    state.Overrides.RoadMaterialAsset = mat;
            }
            else if (gv == "Buildings" && iv.starts_with("Building_Commercial_"))
            {
                if (!state.LastSpawnedCommercialMaterial.IsNull() && mat != state.LastSpawnedCommercialMaterial)
                    state.Overrides.BuildingMaterialAsset = mat;
            }
            else if ((gv == "Buildings" && iv.starts_with("Building_Residential_")) ||
                     (gv == "Parks" && iv == "Starter houses"))
            {
                if (!state.LastSpawnedBuildingMaterial.IsNull() && mat != state.LastSpawnedBuildingMaterial)
                    state.Overrides.BuildingMaterialAsset = mat;
            }
        }
    }
}

void SyncComponentFromState(ECS::World& world,
                            ECS::EntityHandle entity,
                            const CityEditorState& state,
                            bool bumpRevision,
                            Editor::EditorChangeNotifications* notifications,
                            bool preview)
{
    const auto* existing = world.GetComponent<Components::ProcgenCity>(entity);
    if (!existing)
        return;
    Components::ProcgenCity next = MakeCityComponent(*state.Settings, state.Overrides.MaxBuildings);
    next.CastsShadows = existing->CastsShadows;
    next.RoadThickness = existing->RoadThickness;
    next.UseRichSceneHierarchy = true;
    next.Revision = bumpRevision ? (existing->Revision + 1u) : existing->Revision;
    SanitizeCityComponent(next);
    world.AddComponentImmediate(entity, next);
    NotifyCityComponentChanged(notifications, &world, entity, preview);
}

CitySceneSpawnReport RegenerateCityEntityInPlace(
    ECS::World& world,
    ECS::EntityHandle entity,
    CityEditorState& state,
    const std::function<void()>& notifyStructureChanged = {})
{
    if (state.IsRegenerating || !entity.IsValid() || !world.IsValid(entity))
        return {};
    state.IsRegenerating = true;
    state.Settings->Sanitize();
    state.Overrides.Sanitize();
    CaptureDroppedChildMaterials(world, entity, state);

    Components::Transform rootTransform{};
    if (const auto* existingXf = world.GetComponent<Components::Transform>(entity))
        rootTransform = *existingXf;

    std::filesystem::path outDir;
    AssetRegistry* registry = nullptr;
    if (EngineCore::GetInstance().IsInitialized())
    {
        auto& am = EngineCore::GetInstance().GetAssetManager();
        outDir = am.GetAssetRoot() / "Procedural" / "ProcgenCities";
        registry = &am.GetRegistry();
    }
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };

    const CitySceneSpawnReport report = SpawnCityInWorld(
        world, *state.Settings, state.Overrides, outDir, registerAssets, registry,
        rootTransform, {}, /*existingRoot=*/entity);
    if (report.RootEntity.IsValid())
    {
        state.Overrides.OriginalTerrain = report.OriginalTerrain;
        if (!report.RoadMaterialUsed.IsNull())
            state.LastSpawnedRoadMaterial = report.RoadMaterialUsed;
        if (!report.CommercialMaterialUsed.IsNull())
            state.LastSpawnedCommercialMaterial = report.CommercialMaterialUsed;
        if (!report.BuildingMaterialUsed.IsNull())
            state.LastSpawnedBuildingMaterial = report.BuildingMaterialUsed;
    }

    if (notifyStructureChanged)
        notifyStructureChanged();
    else
        Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(&world);

    state.IsRegenerating = false;
    return report;
}

void ScheduleRegenerate(UIElement* host,
                        ECS::World* world,
                        ECS::EntityHandle entity,
                        const std::shared_ptr<CityEditorState>& state,
                        bool immediate)
{
    if (!world || !state || state->IsRegenerating)
        return;
    const auto now = std::chrono::steady_clock::now();
    if (!immediate)
    {
        if (state->PendingRegen)
            return;
        if (state->LastRegenTime.time_since_epoch().count() != 0 &&
            (now - state->LastRegenTime) < std::chrono::milliseconds(150))
            return;
    }
    if (!host)
    {
        state->LastRegenTime = now;
        (void)RegenerateCityEntityInPlace(*world, entity, *state);
        return;
    }
    state->PendingRegen = true;
    host->PostSafeAction([world, entity, state] {
        if (!*state->Alive || !world->IsValid(entity))
        {
            state->PendingRegen = false;
            return;
        }
        state->PendingRegen = false;
        state->LastRegenTime = std::chrono::steady_clock::now();
        (void)RegenerateCityEntityInPlace(*world, entity, *state);
    });
}

class ModifyCityStateCommand final : public Editor::IEditorCommand
{
public:
    ModifyCityStateCommand(ECS::World* world,
                           ECS::EntityHandle entity,
                           std::shared_ptr<CityEditorState> state,
                           CitySettings beforeSettings,
                           CitySettings afterSettings,
                           CitySceneOverrides beforeOverrides,
                           CitySceneOverrides afterOverrides,
                           Components::ProcgenCity beforeComp,
                           Components::ProcgenCity afterComp,
                           std::string label,
                           Editor::EditorChangeNotifications* notifications,
                           std::function<void()> requestRefresh)
        : m_World(world)
        , m_Entity(entity)
        , m_State(std::move(state))
        , m_BeforeSettings(beforeSettings)
        , m_AfterSettings(afterSettings)
        , m_BeforeOverrides(std::move(beforeOverrides))
        , m_AfterOverrides(std::move(afterOverrides))
        , m_BeforeComp(beforeComp)
        , m_AfterComp(afterComp)
        , m_Label(std::move(label))
        , m_Notifications(notifications)
        , m_RequestRefresh(std::move(requestRefresh))
    {
    }

    const char* GetName() const override { return m_Label.c_str(); }
    std::string GetDescription() const override { return m_Label; }
    void Do() override { Apply(m_AfterSettings, m_AfterOverrides, m_AfterComp, false); }
    void Undo() override { Apply(m_BeforeSettings, m_BeforeOverrides, m_BeforeComp, true); }
    void Redo() override { Apply(m_AfterSettings, m_AfterOverrides, m_AfterComp, true); }

private:
    void Apply(const CitySettings& settings,
               const CitySceneOverrides& overrides,
               const Components::ProcgenCity& comp,
               bool refresh)
    {
        if (!m_World || !m_Entity.IsValid() || !m_World->IsValid(m_Entity) || !m_State)
            return;
        *m_State->Settings = settings;
        m_State->Settings->Sanitize();
        m_State->Overrides = overrides;
        m_State->Overrides.Sanitize();
        Components::ProcgenCity clean = comp;
        clean.UseRichSceneHierarchy = true;
        SanitizeCityComponent(clean);
        m_World->AddComponentImmediate(m_Entity, clean);
        NotifyCityComponentChanged(m_Notifications, m_World, m_Entity, false);
        (void)RegenerateCityEntityInPlace(*m_World, m_Entity, *m_State);
        if (refresh && m_RequestRefresh)
            m_RequestRefresh();
    }

    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Entity{};
    std::shared_ptr<CityEditorState> m_State;
    CitySettings m_BeforeSettings{};
    CitySettings m_AfterSettings{};
    CitySceneOverrides m_BeforeOverrides{};
    CitySceneOverrides m_AfterOverrides{};
    Components::ProcgenCity m_BeforeComp{};
    Components::ProcgenCity m_AfterComp{};
    std::string m_Label;
    Editor::EditorChangeNotifications* m_Notifications = nullptr;
    std::function<void()> m_RequestRefresh;
};

class CreateProceduralCityCommand final : public Editor::IEditorCommand
{
public:
    CreateProceduralCityCommand(ECS::World* world,
                                ECS::EntityHandle parent,
                                CityPlan plan,
                                std::function<void()> notifyStructureChanged,
                                std::function<void(ECS::EntityHandle)> selectEntity)
        : m_World(world)
        , m_Parent(parent)
        , m_Plan(plan)
        , m_Notify(std::move(notifyStructureChanged))
        , m_Select(std::move(selectEntity))
    {
    }

    const char* GetName() const override { return "Create Procedural City"; }
    std::string GetDescription() const override { return "Create Procedural City"; }

    ECS::EntityHandle GetEntity() const { return m_Entity; }

    void Do() override
    {
        if (!m_World)
            return;
        m_Entity = m_World->CreateEntity();
        m_World->AddComponentImmediate<Components::Name>(m_Entity, MakeCityName("Procedural City"));
        m_World->AddComponentImmediate<Components::Transform>(m_Entity, Components::Transform{});
        if (m_Parent.IsValid() && m_World->IsValid(m_Parent))
            m_World->AddComponentImmediate<Components::Parent>(m_Entity, Components::Parent{m_Parent});

        auto state = std::make_shared<CityEditorState>();
        *state->Settings = LoadCityPlan(m_Plan);
        state->Settings->Sanitize();
        EnsureStateDefaults(*state);

        Components::ProcgenCity comp = MakeCityComponent(*state->Settings, state->Overrides.MaxBuildings);
        comp.UseRichSceneHierarchy = true;
        m_World->AddComponentImmediate<Components::ProcgenCity>(m_Entity, comp);
        EditorStateMap().GetOrInsert(EntityKey{m_World->GetWorldId(), m_Entity.Bits()}) = state;

        (void)RegenerateCityEntityInPlace(*m_World, m_Entity, *state, m_Notify);
        if (m_Select)
            m_Select(m_Entity);
        else
            Editor::EditorSceneCommands::Get().SelectEntity(m_Entity);
    }

    void Undo() override
    {
        if (!m_World || !m_Entity.IsValid() || !m_World->IsValid(m_Entity))
            return;
        EditorStateMap().Erase(EntityKey{m_World->GetWorldId(), m_Entity.Bits()});
        Components::DestroySubtree(*m_World, m_Entity);
        m_Entity = {};
        if (m_Notify)
            m_Notify();
        else
            Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(m_World);
    }

private:
    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Parent{};
    CityPlan m_Plan = CityPlan::Downtown;
    ECS::EntityHandle m_Entity{};
    std::function<void()> m_Notify;
    std::function<void(ECS::EntityHandle)> m_Select;
};

class CityPlanView final : public UIElement
{
public:
    using Point = Mathematics::Vector2;
    std::function<void(const CityBlock&, Point)> Paint;
    std::shared_ptr<const CitySettings> Settings;
    std::function<void(const TrackSpline&)> Preview;
    std::function<void(const TrackSpline&)> Apply;
    std::function<void()> RefreshTools;
    std::function<void(std::string_view)> Message;

    PlanMode Tool() const { return m_Mode; }
    bool CanRemove() const { return m_Selected < m_Curve.Count && m_Curve.Count > 4; }

    void SetMode(PlanMode mode)
    {
        m_Mode = mode;
        m_Selected = 0;
        CancelGesture();
        if (RefreshTools)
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

    void SetPlan(CityGenerationResult& plan, std::size_t limit, PlanMode preferredMode)
    {
        if (m_Plan != Settings->Plan || !Settings->RaceCircuit)
            m_Selected = 0;
        m_Mode = Settings->RaceCircuit ? preferredMode : PlanMode::View;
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
        const float fit = m_Mode == PlanMode::Draw ? 0.68f : m_Mode == PlanMode::Edit ? 0.78f : 0.89f;
        return fit * std::min(GetLayoutWidth() / m_Extent.x, GetLayoutHeight() / m_Extent.y);
    }

    enum class Drag { None, Anchor, Incoming, Outgoing, Stroke };
    PlanMode m_Mode = PlanMode::View;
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
            if (Message)
                Message(error);
            return;
        }
        m_Mode = PlanMode::Edit;
        m_Selected = std::min(m_Selected, curve.Count - 1);
        m_Drag = Drag::None;
        m_Ink.clear();
        m_Preview.clear();
        if (Apply)
            Apply(curve);
        if (RefreshTools)
            RefreshTools();
        MarkDirty(VisualDirty);
    }

    void InsertAt(Point point)
    {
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
            if (Message)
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
        if (m_Mode == PlanMode::Draw)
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
        if (RefreshTools)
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
                auto& handle = m_Drag == Drag::Incoming ? knot.Incoming : knot.Outgoing;
                auto& opposite = m_Drag == Drag::Incoming ? knot.Outgoing : knot.Incoming;
                const auto direction = NormalizeOr2(handle + delta, NormalizeOr2(handle, {1, 0}));
                handle = direction * std::max(Length2(handle + delta), 5.0f / Scale());
                opposite = direction * -Length2(opposite);
                m_Draft.AutoTangents = false;
            }
            m_Preview = SampleTrack(m_Draft, 256);
            if (Preview && CheckTrack(m_Draft, *Settings).empty())
                Preview(m_Draft);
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
        if (m_Mode == PlanMode::View)
        {
            if (Paint)
            {
                for (const auto& block : m_Blocks)
                {
                    if (PointInPolygon(block.OuterBoundary, point))
                    {
                        Paint(block, point);
                        return;
                    }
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
            const bool ghost = m_Mode == PlanMode::Draw || !m_Preview.empty();
            const auto weight = road.Circuit && m_Mode != PlanMode::View ? 2.5f * ctx.ContentScale :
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
        if (m_Mode == PlanMode::View)
            return;
        const auto accent = color("--city-handle"_sid);
        const auto outline = color("--city-outline"_sid);
        auto dot = [&](Point center, float radius, std::uint32_t tint) {
            const float r = radius * ctx.ContentScale;
            ctx.Emit(UI::MakeRect(center.x - r, center.y - r, r * 2, r * 2, tint, r, r, r, r));
        };
        if (m_Mode == PlanMode::Draw)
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

UIElement& AddSection(UIElement& parent, const std::string& title, bool expanded = true)
{
    auto section = std::make_unique<InspectorSection>(title);
    section->SetShowEnabledToggle(false);
    section->HideOptions();
    if (!expanded)
        section->SetCollapsed(true);
    UIElement* body = section->GetContentRoot();
    parent.AddChild(std::move(section));
    return *body;
}

void AddInfoHint(UIElement& parent, const std::string& text)
{
    InspectorUI::AddInfoCard(&parent, text);
}

Button* AddActionButton(UIElement& row, const std::string& label, std::function<void()> onClick)
{
    auto btn = std::make_unique<Button>();
    btn->AddClass("small");
    btn->AddClass("secondary");
    btn->AddClass("procgen-cities-action-button");
    btn->SetText(label);
    btn->SetOnClick([onClick = std::move(onClick)](UIEvent&) { onClick(); });
    Button* raw = btn.get();
    row.AddChild(std::move(btn));
    return raw;
}

} // namespace

ECS::EntityHandle CreateProceduralCityEntity(
    ECS::World& world,
    ECS::EntityHandle parentEntity,
    CityPlan plan,
    Editor::UndoRedoService* undo,
    const std::function<void()>& notifyStructureChanged,
    const std::function<void(ECS::EntityHandle)>& selectEntity)
{
    auto cmd = std::make_unique<CreateProceduralCityCommand>(
        &world, parentEntity, plan, notifyStructureChanged, selectEntity);
    CreateProceduralCityCommand* raw = cmd.get();
    if (undo)
        undo->Execute(std::move(cmd));
    else
        cmd->Do();
    return raw->GetEntity();
}

void OpenCityPresetInScene(CityPlan plan)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
        return;
    ECS::EntityHandle target{};
    world->Query<ECS::Read<Components::ProcgenCity>>().Each(
        [&](ECS::EntityHandle entity, const Components::ProcgenCity&) {
            if (!target.IsValid())
                target = entity;
        });
    if (!target.IsValid())
    {
        (void)CreateProceduralCityEntity(*world, {}, plan);
        return;
    }
    auto state = GetOrCreateCityState(*world, target);
    *state->Settings = LoadCityPlan(plan);
    state->Settings->Sanitize();
    SyncComponentFromState(*world, target, *state, true, nullptr, false);
    (void)RegenerateCityEntityInPlace(*world, target, *state);
    Editor::EditorSceneCommands::Get().SelectEntity(target);
}

void BuildProcgenCityInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* initialComp = world->GetComponent<Components::ProcgenCity>(ctx.Entity);
    if (!initialComp)
        return;

    auto state = GetOrCreateCityState(*world, ctx.Entity);
    const ECS::EntityHandle entity = ctx.Entity;
    UIElement* host = ctx.Parent;

    auto commitImmediate = [world, entity, state, notifications = ctx.ChangeNotifications,
                            undo = ctx.Undo, refresh = ctx.RequestInspectorRefresh](
                               const std::string& label,
                               const CitySettings& nextSettings,
                               const CitySceneOverrides& nextOverrides,
                               bool refreshUi) {
        if (!world->IsValid(entity))
            return;
        const auto* curComp = world->GetComponent<Components::ProcgenCity>(entity);
        if (!curComp)
            return;
        const CitySettings beforeSettings = *state->Settings;
        const CitySceneOverrides beforeOverrides = state->Overrides;
        const Components::ProcgenCity beforeComp = *curComp;

        CitySettings cleanSettings = nextSettings;
        cleanSettings.Sanitize();
        CitySceneOverrides cleanOverrides = nextOverrides;
        cleanOverrides.Sanitize();
        Components::ProcgenCity afterComp = MakeCityComponent(cleanSettings, cleanOverrides.MaxBuildings);
        afterComp.CastsShadows = beforeComp.CastsShadows;
        afterComp.RoadThickness = beforeComp.RoadThickness;
        afterComp.UseRichSceneHierarchy = true;
        afterComp.Revision = beforeComp.Revision + 1u;
        SanitizeCityComponent(afterComp);

        if (undo)
        {
            undo->Execute(std::make_unique<ModifyCityStateCommand>(
                world, entity, state, beforeSettings, cleanSettings, beforeOverrides, cleanOverrides,
                beforeComp, afterComp, label, notifications, refresh));
            if (refreshUi && refresh)
                refresh();
        }
        else
        {
            *state->Settings = cleanSettings;
            state->Overrides = cleanOverrides;
            world->AddComponentImmediate(entity, afterComp);
            NotifyCityComponentChanged(notifications, world, entity, false);
            (void)RegenerateCityEntityInPlace(*world, entity, *state);
            if (refreshUi && refresh)
                refresh();
        }
    };

    // Preset selector + Reset Plan
    {
        UIElement* row = InspectorUI::AddRow(host);
        InspectorUI::AddLabel(row, "Plan");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        dd->AddClass("city-preset");
        dd->SetMode(Dropdown::Mode::Ui);
        std::vector<Dropdown::Option> opts;
        opts.reserve(kCityPresets.size());
        for (const auto& preset : kCityPresets)
        {
            Dropdown::Option opt{};
            opt.value = preset.Key;
            opt.label = preset.Label;
            opt.description = preset.Description;
            opt.pictureClass = std::string("city-preset-") + preset.Key;
            opts.push_back(std::move(opt));
        }
        dd->SetOptions(opts, static_cast<int>(state->Settings->Plan));
        Dropdown* rawDd = dd.get();
        dd->SetOnValueChanged([state, rawDd, commitImmediate](const std::string&) {
            const auto plan = static_cast<CityPlan>(
                std::clamp(rawDd->GetSelectedIndex(), 0, static_cast<int>(CityPlan::Count) - 1));
            state->Mode = PlanMode::View;
            commitImmediate("Load City Plan", LoadCityPlan(plan), state->Overrides, true);
        });
        cell->AddChild(std::move(dd));
        AddActionButton(*row, "Reset", [state, commitImmediate] {
            commitImmediate("Reset City Plan", LoadCityPlan(state->Settings->Plan), state->Overrides, true);
        });
    }

    // Seed
    {
        auto field = std::make_unique<IntField>();
        field->SetValueWithoutNotify(static_cast<int>(state->Settings->Seed));
        field->SetOnValueChanged([state, commitImmediate](const int& v) {
            CitySettings next = *state->Settings;
            next.Seed = static_cast<uint32_t>(std::max(0, v));
            commitImmediate("Edit City Seed", next, state->Overrides, false);
        });
        InspectorUI::AddFieldRow(host, "Seed", std::move(field),
                                 "Deterministic seed for procedural city layout.");
    }

    // Interactive 2D plan view + track/zone toolbars
    auto preview = GenerateCityPipeline(
        *state->Settings,
        (state->Settings->RaceCircuit && state->Settings->Terrain == TrackTerrain::Scene)
            ? OriginalCourseTerrain(state->Overrides.OriginalTerrain)
            : TerrainQuery{});
    const std::size_t previewBuildings =
        std::min(preview.Metrics.Buildings, static_cast<std::size_t>(state->Overrides.MaxBuildings));

    auto planHost = std::make_unique<UIElement>();
    planHost->AddClass("city-plan-host");
    auto map = std::make_unique<CityPlanView>();
    map->AddClass("city-plan");
    map->Settings = state->Settings;
    CityPlanView* rawMap = map.get();

    auto statsLabel = std::make_unique<Label>();
    statsLabel->AddClass("procgen-cities-metric-summary");
    Label* rawStats = statsLabel.get();

    auto helpHolder = std::make_unique<UIElement>();
    UIElement* rawHelpHolder = helpHolder.get();

    auto refreshHelp = [state, rawHelpHolder](std::string_view overrideMsg = {}) {
        rawHelpHolder->RemoveAllChildren();
        std::string msg;
        if (!overrideMsg.empty())
            msg = std::string(overrideMsg);
        else if (state->Mode == PlanMode::Draw)
            msg = state->Settings->TrackOnly()
                      ? "Draw one loop and release near the start. Escape cancels the stroke."
                      : "Draw a loop around the city. The track expands to clear the district.";
        else if (state->Mode == PlanMode::Edit)
            msg = "Drag a point or its gold handles to update the 3D scene live. Click the curve to add a point.";
        else
            msg = state->Settings->TrackOnly()
                      ? "Edit the course or sketch a new loop. White marks the finish."
                      : "Choose a zone and click a block. Auto restores its original zoning.";
        AddInfoHint(*rawHelpHolder, msg);
    };

    auto updateStats = [state, rawStats](const CityGenerationResult& res, std::size_t count) {
        float distance = 0.0f;
        float covered = 0.0f;
        for (const auto& road : res.Roads.Segments)
        {
            if (road.Circuit)
            {
                const auto& a = res.Roads.Nodes[road.StartNode];
                const auto& b = res.Roads.Nodes[road.EndNode];
                const float len = std::hypot(Distance2(a.Position, b.Position), a.Elevation - b.Elevation);
                distance += len;
                if (road.Tunnel)
                    covered += len;
            }
        }
        const std::string lenStr = FormatFixed(distance / 1000.0f, 2) + " km";
        if (state->Settings->TrackOnly())
        {
            rawStats->SetText(lenStr + " lap · " +
                              FormatFixed(std::max(9.0f, 2.0f * state->Settings->Lanes.HighwayLanesPerDirection *
                                                             state->Settings->Lanes.LaneWidth), 1) +
                              " m wide · " + (covered > 0 ? FormatFixed(covered, 0) + " m in tunnels" : "Closed circuit"));
        }
        else
        {
            rawStats->SetText((distance > 0.0f ? lenStr + " · " : "") +
                              std::to_string(res.Metrics.ResidentialBlocks) + " residential · " +
                              std::to_string(res.Metrics.CommercialBlocks) + " commercial · " +
                              std::to_string(res.Metrics.ParkBlocks) +
                              (res.Metrics.ParkBlocks == 1 ? " park · " : " parks · ") +
                              std::to_string(count) + " buildings");
        }
    };

    map->Message = [refreshHelp](std::string_view text) { refreshHelp(text); };
    map->Preview = [host, world, entity, state, notifications = ctx.ChangeNotifications,
                    updateStats](const TrackSpline& curve) {
        state->Settings->Track = curve;
        SyncComponentFromState(*world, entity, *state, false, notifications, true);
        auto p = GenerateCityPipeline(*state->Settings);
        updateStats(p, std::min(p.Metrics.Buildings, static_cast<std::size_t>(state->Overrides.MaxBuildings)));
        ScheduleRegenerate(host, world, entity, state, false);
    };
    map->Apply = [state, commitImmediate](const TrackSpline& curve) {
        CitySettings next = *state->Settings;
        next.Track = curve;
        commitImmediate("Edit Track Spline", next, state->Overrides, true);
    };
    map->Paint = [state, commitImmediate](const CityBlock& block, Mathematics::Vector2 point) {
        CitySettings next = *state->Settings;
        auto& lots = next.Lots;
        const auto begin = lots.Pins.begin();
        const auto end = begin + lots.PinCount;
        const auto keep = std::remove_if(begin, end, [&](const ZonePin& pin) {
            return PointInPolygon(block.OuterBoundary, {pin.X, pin.Z});
        });
        std::fill(keep, end, ZonePin{});
        lots.PinCount = static_cast<std::size_t>(keep - begin);
        if (state->Brush)
        {
            if (lots.PinCount == lots.Pins.size())
                return;
            lots.Pins[lots.PinCount++] = {point.x, point.y, *state->Brush};
        }
        commitImmediate("Zone City Block", next, state->Overrides, true);
    };
    map->SetPlan(preview, previewBuildings, state->Mode);
    planHost->AddChild(std::move(map));
    host->AddChild(std::move(planHost));

    // Toolbar row for Track Editing / Zone Brushes
    {
        auto toolRow = std::make_unique<UIElement>();
        toolRow->AddClass("procgen-cities-header");
        UIElement* rawRow = toolRow.get();
        auto markActive = [](Button* btn, bool active) {
            if (!btn)
                return;
            if (active)
                btn->AddClass("procgen-cities-toggle-active");
            else
                btn->RemoveClass("procgen-cities-toggle-active");
        };
        if (state->Settings->RaceCircuit)
        {
            Button* editBtn = AddActionButton(*rawRow, "Edit", [state, rawMap, refresh = ctx.RequestInspectorRefresh] {
                state->Mode = (state->Mode == PlanMode::Edit) ? PlanMode::View : PlanMode::Edit;
                rawMap->SetMode(state->Mode);
                if (refresh)
                    refresh();
            });
            markActive(editBtn, state->Mode == PlanMode::Edit);
            Button* drawBtn = AddActionButton(*rawRow, "Draw", [state, rawMap, refresh = ctx.RequestInspectorRefresh] {
                state->Mode = (state->Mode == PlanMode::Draw) ? PlanMode::View : PlanMode::Draw;
                rawMap->SetMode(state->Mode);
                if (refresh)
                    refresh();
            });
            markActive(drawBtn, state->Mode == PlanMode::Draw);
            if (state->Mode == PlanMode::Edit)
            {
                AddActionButton(*rawRow, "Smooth", [rawMap] { rawMap->Smooth(); });
                Button* rmBtn = AddActionButton(*rawRow, "Remove Pt", [rawMap] { rawMap->RemovePoint(); });
                rmBtn->SetEnabled(rawMap->CanRemove());
            }
            Button* resetTrack = AddActionButton(*rawRow, "Reset Track", [state, commitImmediate] {
                CitySettings next = *state->Settings;
                next.Track = LoadCityPlan(next.Plan).Track;
                state->Mode = PlanMode::View;
                commitImmediate("Reset Track Shape", next, state->Overrides, true);
            });
            resetTrack->SetEnabled(state->Settings->Track != LoadCityPlan(state->Settings->Plan).Track);
        }
        if (!state->Settings->TrackOnly() && state->Mode == PlanMode::View)
        {
            auto addZoneBtn = [&](const char* label, std::optional<ZoneType> zone) {
                Button* b = AddActionButton(*rawRow, label, [state, zone, refresh = ctx.RequestInspectorRefresh] {
                    state->Brush = zone;
                    if (refresh)
                        refresh();
                });
                markActive(b, state->Brush == zone);
            };
            addZoneBtn("Homes", ZoneType::Residential);
            addZoneBtn("Offices", ZoneType::Commercial);
            addZoneBtn("Park", ZoneType::Park);
            addZoneBtn("Auto", std::nullopt);
            AddActionButton(*rawRow, "Clear Zones", [state, commitImmediate] {
                CitySettings next = *state->Settings;
                next.Lots.Pins = {};
                next.Lots.PinCount = 0;
                commitImmediate("Clear Zoning Overrides", next, state->Overrides, true);
            });
        }
        host->AddChild(std::move(toolRow));
    }

    updateStats(preview, previewBuildings);
    host->AddChild(std::move(statsLabel));
    refreshHelp();
    host->AddChild(std::move(helpHolder));

    // Slider / Toggle helpers bound to `state` with live 150ms throttled regeneration + undo on commit.
    auto addFloatSlider = [&](UIElement& section,
                              const std::string& label,
                              float current,
                              float low,
                              float high,
                              auto setter,
                              const char* tooltip) {
        auto beforeSettings = std::make_shared<CitySettings>(*state->Settings);
        auto beforeOverrides = std::make_shared<CitySceneOverrides>(state->Overrides);
        auto beforeComp = std::make_shared<Components::ProcgenCity>(*initialComp);
        auto dragging = std::make_shared<bool>(false);
        auto onPreview = [host, world, entity, state, notifications = ctx.ChangeNotifications,
                          setter, beforeSettings, beforeOverrides, beforeComp, dragging](float value) {
            if (!world->IsValid(entity))
                return;
            if (!*dragging)
            {
                *beforeSettings = *state->Settings;
                *beforeOverrides = state->Overrides;
                if (const auto* cur = world->GetComponent<Components::ProcgenCity>(entity))
                    *beforeComp = *cur;
                *dragging = true;
            }
            setter(*state->Settings, value);
            state->Settings->Sanitize();
            SyncComponentFromState(*world, entity, *state, false, notifications, true);
            ScheduleRegenerate(host, world, entity, state, false);
        };
        auto onCommit = [world, entity, state, notifications = ctx.ChangeNotifications,
                         undo = ctx.Undo, refresh = ctx.RequestInspectorRefresh,
                         label, setter, beforeSettings, beforeOverrides, beforeComp, dragging](float value) {
            if (!world->IsValid(entity))
                return;
            const CitySettings startS = *dragging ? *beforeSettings : *state->Settings;
            const CitySceneOverrides startO = *dragging ? *beforeOverrides : state->Overrides;
            const Components::ProcgenCity startC = *dragging ? *beforeComp : *world->GetComponent<Components::ProcgenCity>(entity);
            *dragging = false;
            CitySettings nextS = startS;
            setter(nextS, value);
            nextS.Sanitize();
            Components::ProcgenCity nextC = MakeCityComponent(nextS, state->Overrides.MaxBuildings);
            nextC.CastsShadows = startC.CastsShadows;
            nextC.RoadThickness = startC.RoadThickness;
            nextC.UseRichSceneHierarchy = true;
            nextC.Revision = startC.Revision + 1u;
            SanitizeCityComponent(nextC);
            if (undo)
            {
                undo->Execute(std::make_unique<ModifyCityStateCommand>(
                    world, entity, state, startS, nextS, startO, state->Overrides,
                    startC, nextC, "Edit City " + label, notifications, refresh));
            }
            else
            {
                *state->Settings = nextS;
                world->AddComponentImmediate(entity, nextC);
                NotifyCityComponentChanged(notifications, world, entity, false);
                (void)RegenerateCityEntityInPlace(*world, entity, *state);
            }
        };
        auto row = InspectorDrag::AddFloatSliderRow(&section, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    auto addIntSlider = [&](UIElement& section,
                            const std::string& label,
                            int current,
                            int low,
                            int high,
                            auto setter,
                            const char* tooltip) {
        addFloatSlider(
            section, label, static_cast<float>(current), static_cast<float>(low), static_cast<float>(high),
            [low, high, setter](CitySettings& s, float v) {
                setter(s, std::clamp(static_cast<int>(v + 0.5f), low, high));
            },
            tooltip);
    };

    auto addSettingsToggle = [&](UIElement& section,
                                 const char* label,
                                 bool value,
                                 auto setter,
                                 const char* tooltip,
                                 bool refreshOnChange) {
        if (UIElement* row = InspectorUI::AddRow(&section))
        {
            InspectorUI::AddLabel(row, label, tooltip);
            if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), value))
            {
                toggle->SetOnValueChanged([state, label, setter, refreshOnChange, commitImmediate](bool enabled) {
                    CitySettings next = *state->Settings;
                    setter(next, enabled);
                    commitImmediate(std::string("Toggle ") + label, next, state->Overrides, refreshOnChange);
                });
            }
        }
    };

    AssetRegistry* registry = EngineCore::GetInstance().IsInitialized()
                                  ? &EngineCore::GetInstance().GetAssetManager().GetRegistry()
                                  : nullptr;

    auto buildTerrainSection = [&] {
        UIElement& body = AddSection(*host, "Terrain & Banking", true);
        std::vector<Dropdown::Option> opts;
        for (const auto* name : {"Flat", "Scene terrain", "Hills"})
            opts.push_back({name, name});
        auto* source = InspectorUI::AddDropdownRow(
            &body, "Terrain", opts, static_cast<int>(state->Settings->Terrain),
            "Use a flat base, grade the loaded terrain, or build a hillside course.");
        source->SetMode(Dropdown::Mode::Ui);
        source->SetOnValueChanged([state, source, commitImmediate](const std::string&) {
            CitySettings next = *state->Settings;
            next.Terrain = static_cast<TrackTerrain>(source->GetSelectedIndex());
            commitImmediate("Change Course Terrain", next, state->Overrides, true);
        });
        addFloatSlider(body, "Bank (degrees)", state->Settings->BankDegrees, 0.0f, 12.0f,
                       [](CitySettings& s, float v) { s.BankDegrees = v; },
                       "Raise the outside edge of each corner. Straights and intersections stay level.");
        if (state->Settings->Terrain == TrackTerrain::Flat)
            return;
        if (state->Settings->Terrain == TrackTerrain::Scene)
            AddInfoHint(body, "Samples the loaded terrain and adds a removable road cut. Keep the loop inside the terrain.");
        else
            AddInfoHint(body, "Gold sections of the loop pass through tunnels.");
        addFloatSlider(body, "Max Grade (%)", state->Settings->GradePercent, 1.0f, 12.0f,
                       [](CitySettings& s, float v) { s.GradePercent = v; },
                       "Limit climbs and descents. Lower grades cut deeper into hills.");
        addFloatSlider(body, "Cut Falloff (m)", state->Settings->CutFalloff, 3.0f, 30.0f,
                       [](CitySettings& s, float v) { s.CutFalloff = v; },
                       "Distance to blend the road bed into the hillside.");
        addFloatSlider(body, "Tunnel Depth (m)", state->Settings->TunnelDepth, 0.0f, 30.0f,
                       [](CitySettings& s, float v) { s.TunnelDepth = v; },
                       "Cover deep cuts with tunnels. Zero leaves all cuts open.");
    };

    auto buildSurfaceSection = [&] {
        UIElement& body = AddSection(*host, "Road Surface", true);
        std::vector<Dropdown::Option> opts;
        for (std::size_t i = 0; i < kRoadSurfaceNames.size(); ++i)
        {
            Dropdown::Option opt{};
            opt.value = kRoadSurfaceNames[i];
            opt.label = opt.value;
            opt.pictureClass = "city-preset-Road" + std::to_string(i);
            opts.push_back(std::move(opt));
        }
        auto* surface = InspectorUI::AddDropdownRow(
            &body, "Surface", opts, static_cast<int>(state->Settings->Surface),
            "Generate a tileable procedural road texture.");
        surface->SetMode(Dropdown::Mode::Ui);
        surface->SetOnValueChanged([state, surface, commitImmediate](const std::string&) {
            CitySceneOverrides nextOverrides = state->Overrides;
            if (nextOverrides.RoadMaterialAsset == state->DefaultRoadMaterial)
                nextOverrides.RoadMaterialAsset = GUID::Null();
            CitySettings next = *state->Settings;
            next.Surface = static_cast<RoadSurface>(surface->GetSelectedIndex());
            commitImmediate("Change Road Surface", next, nextOverrides, false);
        });
        addFloatSlider(body, "Wear", state->Settings->Wear, 0.0f, 1.0f,
                       [](CitySettings& s, float v) { s.Wear = v; },
                       "Add weathering, patches, and cracks.");
        InspectorUI::AddAssetFieldRow(
            &body, "Road Material", state->Overrides.RoadMaterialAsset, {AssetType::Material},
            registry,
            [state, commitImmediate](const GUID& g) {
                CitySceneOverrides next = state->Overrides;
                next.RoadMaterialAsset = g;
                commitImmediate("Assign Road Material", *state->Settings, next, false);
            },
            ctx.Thumbnails, "Overrides the generated road surface. Clear to use the Surface dropdown.");
    };

    auto buildVergeSection = [&] {
        UIElement& body = AddSection(*host, state->Settings->RaceCircuit ? "Trackside Scenery" : "City Scenery", false);
        AddInfoHint(body, "Set coverage to zero to remove a layer. Assign a model or prefab to replace it.");
        addFloatSlider(body, "Extra Setback", state->Settings->VergeOffset, 0.0f, 20.0f,
                       [](CitySettings& s, float v) { s.VergeOffset = v; },
                       "Move scenery farther from the road in meters.");
        constexpr std::array names{"Trees", "Stones", "Leaf Litter", "Grass"};
        for (std::size_t i = 0; i < kVergeLayers; ++i)
        {
            addFloatSlider(body, names[i], state->Settings->Coverage[i], 0.0f, 1.0f,
                           [i](CitySettings& s, float v) { s.Coverage[i] = v; },
                           "Control how often this layer appears.");
            InspectorUI::AddAssetFieldRow(
                &body, std::string(names[i]) + " Asset", state->Overrides.VergeAssets[i],
                {AssetType::Model, AssetType::Prefab}, registry,
                [state, i, commitImmediate](const GUID& g) {
                    CitySceneOverrides next = state->Overrides;
                    next.VergeAssets[i] = g;
                    commitImmediate("Assign Scenery Asset", *state->Settings, next, false);
                },
                ctx.Thumbnails, "Clear to restore procedural scenery.");
        }
        auto scale = InspectorDrag::AddFloatSliderRow(
            &body, "Asset Scale", state->Overrides.VergeScale, 0.1f, 5.0f,
            [host, world, entity, state](float v) {
                state->Overrides.VergeScale = v;
                ScheduleRegenerate(host, world, entity, state, false);
            },
            [state, commitImmediate](float v) {
                CitySceneOverrides next = state->Overrides;
                next.VergeScale = v;
                commitImmediate("Edit Scenery Scale", *state->Settings, next, false);
            },
            "Uniform scale for trackside replacements.");
        InspectorDrag::SetupLabelDragSlider(scale.Label, scale.Slider, nullptr, nullptr, state->Overrides.VergeScale);
    };

    if (state->Settings->TrackOnly())
    {
        UIElement& layout = AddSection(*host, "Course Layout", true);
        addFloatSlider(layout, "Course Size", state->Settings->Roads.WorldRadius, 120.0f, 220.0f,
                       [](CitySettings& s, float v) { s.Roads.WorldRadius = v; },
                       "Increase the length and radius of the course.");
        addFloatSlider(layout, "Lane Width", state->Settings->Lanes.LaneWidth, 2.4f, 5.0f,
                       [](CitySettings& s, float v) { s.Lanes.LaneWidth = v; },
                       "Width of each lane.");
        addIntSlider(layout, "Lanes Per Side", state->Settings->Lanes.HighwayLanesPerDirection, 1, 3,
                     [](CitySettings& s, int v) { s.Lanes.HighwayLanesPerDirection = v; },
                     "Expand the running surface on both sides.");
        buildTerrainSection();
        buildSurfaceSection();
        buildVergeSection();
    }
    else
    {
        UIElement& roads = AddSection(*host, "Street Layout", true);
        AddInfoHint(roads, "Street Bend curves the grid. Radial Blend turns roads toward the center.");
        addSettingsToggle(roads, "Race Circuit", state->Settings->RaceCircuit,
                          [](CitySettings& s, bool v) { s.RaceCircuit = v; },
                          "Connect four streets to a closed course around the city.", true);
        addFloatSlider(roads, "Street Bend", state->Settings->Roads.StreetBend, 0.0f, 1.0f,
                       [](CitySettings& s, float v) { s.Roads.StreetBend = v; },
                       "Curve street corridors together through the center.");
        addFloatSlider(roads, "World Radius", state->Settings->Roads.WorldRadius, 40.0f, 220.0f,
                       [](CitySettings& s, float v) { s.Roads.WorldRadius = v; },
                       "Outer radius for street growth and density falloff.");
        addFloatSlider(roads, "Grid Angle", state->Settings->Roads.GridAngleDegrees, -90.0f, 90.0f,
                       [](CitySettings& s, float v) { s.Roads.GridAngleDegrees = v; },
                       "Primary arterial orientation in degrees.");
        addFloatSlider(roads, "Radial Blend", state->Settings->Roads.RadialBlend, 0.0f, 1.0f,
                       [](CitySettings& s, float v) { s.Roads.RadialBlend = v; },
                       "Blend weight between orthogonal grid and radial field.");
        addFloatSlider(roads, "Highway Spacing", state->Settings->Roads.HighwaySpacing, 24.0f, 96.0f,
                       [](CitySettings& s, float v) { s.Roads.HighwaySpacing = v; },
                       "Spacing between primary arterial corridors.");
        addFloatSlider(roads, "Local Spacing", state->Settings->Roads.LocalSpacing, 12.0f, 48.0f,
                       [](CitySettings& s, float v) { s.Roads.LocalSpacing = v; },
                       "Spacing between local residential streets.");
        addFloatSlider(roads, "Snap Radius", state->Settings->Roads.SnapRadius, 1.5f, 12.0f,
                       [](CitySettings& s, float v) { s.Roads.SnapRadius = v; },
                       "Merge radius for snapping nearby road intersections.");
        addFloatSlider(roads, "Max Slope", state->Settings->Roads.MaxSlope, 0.1f, 1.0f,
                       [](CitySettings& s, float v) { s.Roads.MaxSlope = v; },
                       "Maximum terrain rise-over-run permitted for road growth.");

        if (state->Settings->RaceCircuit)
            buildTerrainSection();
        buildSurfaceSection();
        buildVergeSection();

        UIElement& blocks = AddSection(*host, "Blocks & Lots", false);
        AddInfoHint(blocks, "Lots need enough frontage for a building and both side setbacks.");
        addFloatSlider(blocks, "Front Setback", state->Settings->Lots.SetbackFront, 0.0f, 8.0f,
                       [](CitySettings& s, float v) { s.Lots.SetbackFront = v; },
                       "Setback distance from the inset street edge.");
        addFloatSlider(blocks, "Side Setback", state->Settings->Lots.SetbackSide, 0.0f, 6.0f,
                       [](CitySettings& s, float v) { s.Lots.SetbackSide = v; },
                       "Minimum lateral gap between adjacent building lots.");
        addFloatSlider(blocks, "Min Lot Width", state->Settings->Lots.MinLotWidth, 4.0f, 20.0f,
                       [](CitySettings& s, float v) { s.Lots.MinLotWidth = v; },
                       "Minimum frontage width of a packed parcel.");
        addFloatSlider(blocks, "Max Lot Width", state->Settings->Lots.MaxLotWidth, 8.0f, 36.0f,
                       [](CitySettings& s, float v) { s.Lots.MaxLotWidth = v; },
                       "Maximum frontage width of a packed parcel.");
        addFloatSlider(blocks, "Park Threshold", state->Settings->Lots.ParkAreaThreshold, 40.0f, 900.0f,
                       [](CitySettings& s, float v) { s.Lots.ParkAreaThreshold = v; },
                       "Reserve smaller blocks as parks, in square meters.");
        addFloatSlider(blocks, "Commercial Ratio", state->Settings->Lots.CommercialRadiusRatio, 0.1f, 1.0f,
                       [](CitySettings& s, float v) { s.Lots.CommercialRadiusRatio = v; },
                       "Normalized radius assigned to commercial zoning.");

        UIElement& buildings = AddSection(*host, "Building Grammar", false);
        AddInfoHint(buildings, "Set floor heights, window spacing, and roof shapes. Each window has a recessed room.");
        addFloatSlider(buildings, "Floor Height", state->Settings->Buildings.FloorHeight, 2.4f, 5.0f,
                       [](CitySettings& s, float v) { s.Buildings.FloorHeight = v; },
                       "Story height for upper shaft and crown floors.");
        addFloatSlider(buildings, "Bay Width", state->Settings->Buildings.BayWidth, 1.8f, 6.0f,
                       [](CitySettings& s, float v) { s.Buildings.BayWidth = v; },
                       "Target horizontal bay rhythm along each facade.");
        addFloatSlider(buildings, "Podium Setback", state->Settings->Buildings.PodiumSetback, 0.0f, 2.5f,
                       [](CitySettings& s, float v) { s.Buildings.PodiumSetback = v; },
                       "Horizontal setback from podium to tower shaft.");
        addFloatSlider(buildings, "Crown Setback", state->Settings->Buildings.CrownSetback, 0.0f, 3.0f,
                       [](CitySettings& s, float v) { s.Buildings.CrownSetback = v; },
                       "Additional upper setback applied to crown floors.");
        addIntSlider(buildings, "Commercial Max", state->Settings->Buildings.CommercialMaxFloors, 2, 24,
                     [](CitySettings& s, int v) { s.Buildings.CommercialMaxFloors = v; },
                     "Upper floor count bound for commercial lots.");
        addIntSlider(buildings, "Residential Max", state->Settings->Buildings.ResidentialMaxFloors, 1, 12,
                     [](CitySettings& s, int v) { s.Buildings.ResidentialMaxFloors = v; },
                     "Upper floor count bound for residential lots.");
        addSettingsToggle(buildings, "Roof Variety", state->Settings->Buildings.EnableRoofVariety,
                          [](CitySettings& s, bool v) { s.Buildings.EnableRoofVariety = v; },
                          "Allow gabled and hipped roofs on residential buildings.", false);

        UIElement& output = AddSection(*host, "Scene Output & Object Overrides", false);
        AddInfoHint(output, "Leave slots empty to generate procedural 3D meshes. Dragging materials onto city roads or buildings preserves them here.");
        const std::vector<AssetType> objectTypes = {AssetType::Model, AssetType::Prefab};
        const std::vector<AssetType> materialTypes = {AssetType::Material};
        InspectorUI::AddAssetFieldRow(
            &output, "Commercial Building", state->Overrides.CommercialBuildingAsset, objectTypes, registry,
            [state, commitImmediate](const GUID& g) {
                CitySceneOverrides next = state->Overrides;
                next.CommercialBuildingAsset = g;
                commitImmediate("Assign Commercial Building", *state->Settings, next, false);
            },
            ctx.Thumbnails, "Model or Prefab used in place of generated commercial buildings.");
        InspectorUI::AddAssetFieldRow(
            &output, "Residential Building", state->Overrides.ResidentialBuildingAsset, objectTypes, registry,
            [state, commitImmediate](const GUID& g) {
                CitySceneOverrides next = state->Overrides;
                next.ResidentialBuildingAsset = g;
                commitImmediate("Assign Residential Building", *state->Settings, next, false);
            },
            ctx.Thumbnails, "Model or Prefab used in place of generated residential buildings.");
        InspectorUI::AddAssetFieldRow(
            &output, "Park Prop", state->Overrides.ParkPropAsset, objectTypes, registry,
            [state, commitImmediate](const GUID& g) {
                CitySceneOverrides next = state->Overrides;
                next.ParkPropAsset = g;
                commitImmediate("Assign Park Prop", *state->Settings, next, false);
            },
            ctx.Thumbnails, "Optional Model or Prefab placed at the center of each park block.");
        InspectorUI::AddAssetFieldRow(
            &output, "Building Material", state->Overrides.BuildingMaterialAsset, materialTypes, registry,
            [state, commitImmediate](const GUID& g) {
                CitySceneOverrides next = state->Overrides;
                next.BuildingMaterialAsset = g;
                commitImmediate("Assign Building Material", *state->Settings, next, false);
            },
            ctx.Thumbnails, "Optional Material override applied to generated buildings.");
        auto repScale = InspectorDrag::AddFloatSliderRow(
            &output, "Replacement Scale", state->Overrides.ReplacementScale, 0.1f, 5.0f,
            [host, world, entity, state](float v) {
                state->Overrides.ReplacementScale = v;
                ScheduleRegenerate(host, world, entity, state, false);
            },
            [state, commitImmediate](float v) {
                CitySceneOverrides next = state->Overrides;
                next.ReplacementScale = v;
                commitImmediate("Edit Replacement Scale", *state->Settings, next, false);
            },
            "Uniform scale applied to replacement Models and Prefabs.");
        InspectorDrag::SetupLabelDragSlider(repScale.Label, repScale.Slider, nullptr, nullptr, state->Overrides.ReplacementScale);
        auto maxBldg = InspectorDrag::AddFloatSliderRow(
            &output, "Max Buildings", static_cast<float>(state->Overrides.MaxBuildings), 10.0f, 200.0f,
            [host, world, entity, state](float v) {
                state->Overrides.MaxBuildings = static_cast<int>(v + 0.5f);
                ScheduleRegenerate(host, world, entity, state, false);
            },
            [state, commitImmediate](float v) {
                CitySceneOverrides next = state->Overrides;
                next.MaxBuildings = static_cast<int>(v + 0.5f);
                commitImmediate("Edit Max Buildings", *state->Settings, next, false);
            },
            "Maximum number of buildings spawned into the scene.");
        InspectorDrag::SetupLabelDragSlider(maxBldg.Label, maxBldg.Slider, nullptr, nullptr, static_cast<float>(state->Overrides.MaxBuildings));

        UIElement& lanes = AddSection(*host, "Lane Graph", false);
        AddInfoHint(lanes, "Synthesizes directed lanes, junction turn connectors, stop bars, and crosswalk markers.");
        addFloatSlider(lanes, "Lane Width", state->Settings->Lanes.LaneWidth, 2.2f, 5.0f,
                       [](CitySettings& s, float v) { s.Lanes.LaneWidth = v; },
                       "Lateral width of each traffic lane.");
        addIntSlider(lanes, "Highway Lanes", state->Settings->Lanes.HighwayLanesPerDirection, 1, 4,
                     [](CitySettings& s, int v) { s.Lanes.HighwayLanesPerDirection = v; },
                     "Directed lanes per side on arterial roads.");
        addIntSlider(lanes, "Local Lanes", state->Settings->Lanes.LocalLanesPerDirection, 1, 3,
                     [](CitySettings& s, int v) { s.Lanes.LocalLanesPerDirection = v; },
                     "Directed lanes per side on local streets.");
        addSettingsToggle(lanes, "Right-Hand Traffic", state->Settings->Lanes.RightHandTraffic,
                          [](CitySettings& s, bool v) { s.Lanes.RightHandTraffic = v; },
                          "Flip driving lane offset side across road centerlines.", false);

        UIElement& quad = AddSection(*host, "Irregular Quad Grid", false);
        AddInfoHint(quad, "Hex-ring triangulation, random pair merging, all-quad refinement, and relaxation.");
        addIntSlider(quad, "Ring Count", state->Settings->QuadGrid.RingCount, 1, 8,
                     [](CitySettings& s, int v) { s.QuadGrid.RingCount = v; },
                     "Number of concentric hexagonal rings.");
        addFloatSlider(quad, "Pair Merge Prob", state->Settings->QuadGrid.PairMergeProbability, 0.0f, 1.0f,
                       [](CitySettings& s, float v) { s.QuadGrid.PairMergeProbability = v; },
                       "Probability of merging adjacent triangles into quads.");
        addIntSlider(quad, "Relax Iterations", state->Settings->QuadGrid.RelaxationIterations, 0, 80,
                     [](CitySettings& s, int v) { s.QuadGrid.RelaxationIterations = v; },
                     "Iterations of Laplacian and edge-length relaxation.");
        addFloatSlider(quad, "Laplacian Weight", state->Settings->QuadGrid.LaplacianWeight, 0.0f, 1.0f,
                       [](CitySettings& s, float v) { s.QuadGrid.LaplacianWeight = v; },
                       "Strength of vertex smoothing toward neighbor averages.");
        addFloatSlider(quad, "Edge Weight", state->Settings->QuadGrid.EdgeLengthWeight, 0.0f, 1.0f,
                       [](CitySettings& s, float v) { s.QuadGrid.EdgeLengthWeight = v; },
                       "Strength of spring pull toward mean edge length.");

        UIElement& mod = AddSection(*host, "Modular Voxel Assembly", false);
        AddInfoHint(mod, "Recursive weighted-random voxel assembly snapping typed connector markers.");
        addIntSlider(mod, "Max Depth", state->Settings->Modular.MaxDepth, 1, 12,
                     [](CitySettings& s, int v) { s.Modular.MaxDepth = v; },
                     "Maximum recursive socket expansion depth.");
        addIntSlider(mod, "Max Pieces", state->Settings->Modular.MaxPieces, 1, 180,
                     [](CitySettings& s, int v) { s.Modular.MaxPieces = v; },
                     "Maximum total modular voxel pieces placed.");
        addIntSlider(mod, "Bounds Radius", state->Settings->Modular.BoundsHalfExtentX, 2, 24,
                     [](CitySettings& s, int v) { s.Modular.BoundsHalfExtentX = v; },
                     "Horizontal X assembly volume half-extent in voxels.");
        addIntSlider(mod, "Bounds Height", state->Settings->Modular.BoundsMaxY, 2, 24,
                     [](CitySettings& s, int v) { s.Modular.BoundsMaxY = v; },
                     "Maximum assembly elevation in voxels.");
        addFloatSlider(mod, "Termination Bias", state->Settings->Modular.TerminationBias, 0.0f, 0.9f,
                       [](CitySettings& s, float v) { s.Modular.TerminationBias = v; },
                       "Bias toward placing roof cap terminators on open sockets.");
    }

    if (UIElement* row = InspectorUI::AddRow(host))
    {
        InspectorUI::AddLabel(row, "Casts Shadows");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), initialComp->CastsShadows))
        {
            toggle->SetOnValueChanged([world, entity, notifications = ctx.ChangeNotifications,
                                       undo = ctx.Undo](bool v) {
                if (!world->IsValid(entity))
                    return;
                const auto* cur = world->GetComponent<Components::ProcgenCity>(entity);
                if (!cur || cur->CastsShadows == v)
                    return;
                Components::ProcgenCity next = *cur;
                next.CastsShadows = v;
                next.Revision = cur->Revision + 1u;
                if (undo)
                {
                    auto state = GetOrCreateCityState(*world, entity);
                    undo->Execute(std::make_unique<ModifyCityStateCommand>(
                        world, entity, state, *state->Settings, *state->Settings,
                        state->Overrides, state->Overrides, *cur, next,
                        "Toggle City Casts Shadows", notifications, nullptr));
                }
                else
                {
                    world->AddComponentImmediate(entity, next);
                    NotifyCityComponentChanged(notifications, world, entity, false);
                }
            });
        }
    }
}

} // namespace GameEngine::ProcgenCities
