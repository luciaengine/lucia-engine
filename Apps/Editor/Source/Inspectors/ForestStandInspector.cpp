#include "Inspectors/ForestStandInspector.h"

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Components/Rendering/ForestStand.h"
#include "Core/Engine.h"
#include "ECS/Systems.h"
#include "ECSModules/Rendering/RenderingLoop.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Engine/Rendering/Forest/ForestStandSystem.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/InspectorNotice.h"

#include <algorithm>
#include <format>
#include <functional>
#include <string>
#include <utility>

namespace GameEngine
{
namespace
{

using Stand = Components::ForestStand;
using StandStatus = Engine::Renderer::ForestStandSystem::StandStatus;
using Far = Components::ForestFarRepresentation;

constexpr EnumEntry<Far> kFarRepresentations[] = {
    {Far::Cards, "Cards"},
    {Far::Splats, "Splats"},
};

// The problem of the stand on `entity`, or empty while it draws all it is set to draw.
std::string FindStandProblem(const ECS::World& world, ECS::EntityHandle entity)
{
    auto* loop = EngineCore::GetInstance().GetRenderingLoop();
    auto* systems = loop ? loop->GetSystemManager() : nullptr;
    const auto* stands = systems ? systems->GetSystem<Engine::Renderer::ForestStandSystem>() : nullptr;
    const StandStatus* status = stands ? stands->FindStatus(world.GetWorldId(), entity) : nullptr;
    if (!status)
        return {};
    if (!status->Problem.empty() || !status->DetailBudget)
        return status->Problem;
    const auto& budget = *status->DetailBudget;
    const char* view = status->DetailView == Rendering::ViewPurpose::Game ? "Game view" : "Scene View";
    std::string message = std::format("selects {} of {} visible pages within Detail Distance in the {}. The closest "
        "page omitted by the slot budget is {} from the camera.", budget.Selected, budget.Eligible, view,
        FormatMeters(*budget.NearestOmitted, 1));
    if (budget.Selected > budget.Resident)
    {
        const auto pending = budget.Selected - budget.Resident;
        message += std::format(" {} selected {} still loading.", pending, pending == 1 ? "page is" : "pages are");
    }
    return message;
}

// The notice of one stand and the problem it shows. The notice is null while there is no problem.
struct StandProblemFollower
{
    EditorUI::InspectorNotice* Notice = nullptr;
    const ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    std::function<void()> RequestRefresh;
    std::string Shown;
    bool RefreshRequested = false;
};

// The stand system sets the problem; the notice follows it. A problem that comes or goes rebuilds
// the inspector.
void FollowStandProblem(StandProblemFollower& follower)
{
    if (follower.RefreshRequested)
        return;
    std::string current = FindStandProblem(*follower.World, follower.Entity);
    if (current == follower.Shown)
        return;
    if (follower.Notice && !current.empty())
    {
        follower.Notice->SetText("This stand " + current);
        follower.Shown = std::move(current);
        return;
    }
    if (!follower.RequestRefresh)
        return;
    follower.RefreshRequested = true;
    follower.RequestRefresh();
}

void AddStandProblemNotice(const InspectorContext& ctx)
{
    StandProblemFollower follower{.World = ctx.World, .Entity = ctx.Entity,
                                  .RequestRefresh = ctx.RequestInspectorRefresh,
                                  .Shown = FindStandProblem(*ctx.World, ctx.Entity)};
    if (!follower.Shown.empty())
        follower.Notice = InspectorUI::AddNotice(ctx.Parent, "This stand " + follower.Shown,
                                                 EditorUI::InspectorNotice::Kind::Warning);
    if (ctx.SimulationRefreshCallbacks)
        ctx.SimulationRefreshCallbacks->push_back([follower]() mutable { FollowStandProblem(follower); });
}

// The tree model when the asset manager holds it, else null. The inspector does not load it.
const ModelAsset* FindResidentModel(const Stand& stand)
{
    const SharedPtr<Asset> asset = EngineCore::GetInstance().GetAssetManager().GetAsset(stand.TreeModel.ToGuid());
    return dynamic_cast<const ModelAsset*>(asset.get());
}

// The label of the part row: its mesh index, and the name of its material in the model file when known.
std::string PartRowLabel(const ModelAsset* model, uint32 part)
{
    if (!model || part >= model->GetMeshCount())
        return std::format("Part {}", part);
    const uint32 slot = model->GetMesh(part).MaterialIndex;
    if (slot >= model->GetMaterialCount() || model->GetMaterial(slot).Name.empty())
        return std::format("Part {}", part);
    return std::format("Part {} ({})", part, model->GetMaterial(slot).Name.c_str());
}

// One Material row for each part of the tree model, by mesh index. Without the resident model, the
// rows are the set entries and one empty row.
void AddPartMaterialRows(const InspectorContext& ctx, const Stand& stand, AssetRegistry& registry)
{
    if (stand.TreeModel.ToGuid().IsNull())
        return;
    const ModelAsset* model = FindResidentModel(stand);
    uint32 rows = 0;
    if (model)
        rows = std::min(model->GetMeshCount(), Components::kForestStandPartCapacity);
    else
    {
        for (uint32 part = 0; part < Components::kForestStandPartCapacity; ++part)
            if (!stand.PartMaterials[part].ToGuid().IsNull())
                rows = part + 1;
        rows = std::min(rows + 1, Components::kForestStandPartCapacity);
    }

    ECS::World* world = ctx.World;
    const ECS::EntityHandle entity = ctx.Entity;
    Editor::EditorChangeNotifications* notifications = ctx.ChangeNotifications;
    Editor::UndoRedoService* undo = ctx.Undo;
    for (uint32 part = 0; part < rows; ++part)
    {
        InspectorUI::AddAssetFieldRow(ctx.Parent, PartRowLabel(model, part), stand.PartMaterials[part].ToGuid(),
            {AssetType::Material}, &registry,
            [world, entity, notifications, undo, part](const GUID& picked)
            {
                InspectorDrag::CommitComponentWithUndo<Stand>(world, entity, notifications, undo,
                    "Change Forest Stand Part Material",
                    [part, picked](Stand& updated) { updated.PartMaterials[part].Set(picked); });
            },
            ctx.Thumbnails, "The material of this part of the tree model, for the near meshes and the impostor "
                            "card. Empty uses the material in the model file.");
    }
    if (model && model->GetMeshCount() > Components::kForestStandPartCapacity)
        InspectorUI::AddInfoCard(ctx.Parent, std::format("The tree model has {} parts. Parts after Part {} use the "
            "material in the model file.", model->GetMeshCount(), Components::kForestStandPartCapacity - 1));
}

void BuildForestStandInspector(const InspectorContext& ctx)
{
    if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
        return;
    const auto* stand = ctx.World->GetComponent<Stand>(ctx.Entity);
    if (!stand)
        return;

    ECS::World* world = ctx.World;
    const ECS::EntityHandle entity = ctx.Entity;
    Editor::EditorChangeNotifications* notifications = ctx.ChangeNotifications;
    Editor::UndoRedoService* undo = ctx.Undo;
    auto& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();

    AddStandProblemNotice(ctx);

    InspectorUI::AddAssetFieldRow(ctx.Parent, "Archive", stand->Archive.ToGuid(), {AssetType::ForestPlacementArchive},
        &registry,
        [world, entity, notifications, undo](const GUID& picked)
        {
            InspectorDrag::CommitComponentWithUndo<Stand>(world, entity, notifications, undo,
                "Change Forest Stand Archive",
                [picked](Stand& updated) { updated.Archive.Set(picked); });
        },
        nullptr, "The .geforest file that ForestPlacementCook wrote with this entity's overview mesh.");

    InspectorUI::AddAssetFieldRow(ctx.Parent, "Tree Model", stand->TreeModel.ToGuid(), {AssetType::Model}, &registry,
        [world, entity, notifications, undo, refresh = ctx.RequestInspectorRefresh](const GUID& picked)
        {
            InspectorDrag::CommitComponentWithUndo<Stand>(world, entity, notifications, undo,
                "Change Forest Stand Tree Model",
                [picked](Stand& updated) { updated.TreeModel.Set(picked); });
            // The part rows follow the parts of the tree model.
            if (refresh)
                refresh();
        },
        nullptr, "The tree model with its impostor setting on. Empty draws the overview only. The trees draw in one "
                 "view: in play mode the Game view, in edit mode the Scene View. The other view shows the overview, "
                 "and draws the trees when the first view is hidden.");
    AddPartMaterialRows(ctx, *stand, registry);

    auto distance = InspectorDrag::MakeComponentInteractiveHandlers<Stand, float>(world, entity, notifications, undo,
        "Change Forest Stand Detail Distance",
        [](Stand& updated, float value) { updated.DetailDistance = std::max(0.0f, value); }, {});
    InspectorDrag::AddFloatRowWithDrag(ctx.Parent, "Detail Distance", stand->DetailDistance,
        std::move(distance.Preview), std::move(distance.Commit), Stand{}.DetailDistance,
        "Meters from the camera within which pages can draw trees. The slot budget favors closer pages. "
        "0 draws the overview only.",
        0.0f);

    auto budget = InspectorDrag::MakeComponentInteractiveHandlers<Stand, int>(world, entity, notifications, undo,
        "Change Forest Stand Near Mesh Budget",
        [](Stand& updated, int value)
        { updated.NearMeshBudget = static_cast<uint32>(std::clamp<int>(value, 0, Stand::kMaxNearMeshBudget)); },
        {});
    IntField* budgetField = InspectorDrag::AddIntRowWithDrag(ctx.Parent, "Near Mesh Budget",
        static_cast<int>(std::min(stand->NearMeshBudget, Stand::kMaxNearMeshBudget)),
        std::move(budget.Preview), std::move(budget.Commit), 0,
        "The most trees near the camera that draw their mesh instead of the impostor card, at most 256, or 128 on "
        "the compatibility tier. 0 draws cards only.");
    budgetField->SetRange(0, static_cast<int>(Stand::kMaxNearMeshBudget));

    auto* farField = InspectorUI::AddEnumRow(ctx.Parent, "Far Representation", kFarRepresentations,
        stand->FarRepresentation,
        "Cards show the impostor baked from the tree model. Splats draw animated disks from the splat bake "
        "and fade into the overview beyond Detail Distance.");
    farField->SetOnValueChanged([world, entity, notifications, undo, refresh = ctx.RequestInspectorRefresh](Far picked)
        {
            InspectorDrag::CommitComponentWithUndo<Stand>(world, entity, notifications, undo,
                "Change Forest Stand Far Representation",
                [picked](Stand& updated) { updated.FarRepresentation = picked; });
            // The Splats row shows only for the Splats representation.
            if (refresh)
                refresh();
        });
    if (stand->FarRepresentation != Far::Splats)
        return;
    InspectorUI::AddAssetFieldRow(ctx.Parent, "Splats", stand->Splats.ToGuid(), {AssetType::ForestSplats}, &registry,
        [world, entity, notifications, undo](const GUID& picked)
        {
            InspectorDrag::CommitComponentWithUndo<Stand>(world, entity, notifications, undo,
                "Change Forest Stand Splats",
                [picked](Stand& updated) { updated.Splats.Set(picked); });
        },
        nullptr, "The .geforestsplats file that ForestPlacementCook --splats baked from the tree model. Without it "
                 "the stand draws cards.");
}

} // namespace

void RegisterForestStandInspector()
{
    Editor::EditorComponentTraits traits;
    traits.DisplayName = "Forest Stand";
    traits.InspectorCategory = "Rendering";
    Editor::EditorComponentTraitsRegistry::Get().Register(ECS::GetComponentTypeId<Stand>(), std::move(traits));

    InspectorRegistry::Get().RegisterComponentInspector<Stand>(&BuildForestStandInspector);
}

} // namespace GameEngine
