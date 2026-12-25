#include "ProcThreeTreeEditorPlugin.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Picking/EditorPickProviders.h"
#include "PluginAPI/EnginePlugin.h"
#include "ProcThreeTreeCommands.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeDragPayload.h"
#include "ProcThreeTreeInspector.h"
#include "ProcThreeTreeRuntime.h"
#include "ProcThreeTreeStudioPanel.h"
#include "ProcThreeTreeViewportTools.h"
#include "SceneView/SceneViewport/SceneViewportDropRegistry.h"
#include "Types/ScopedSubscription.h"
#include "UI/Interaction/DropTarget.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>

namespace GameEngine::ProcThreeTreeEditor
{
namespace
{

constexpr uint32_t kCreatePlantCommand = 0x6701u;
constexpr uint32_t kOpenStudioCommand = 0x6702u;
constexpr const char* kIconPath = "editor:Icons/leaf.svg";

std::mutex g_SelectionMutex;
ActiveSelectionSnapshot g_LastSelection{};

GUID GuidFromArray(const std::array<uint8_t, 16>& bytes)
{
    GUID::Data data{};
    std::copy(bytes.begin(), bytes.end(), data.begin());
    return GUID(data);
}

bool ResolvePick(ECS::World& world, ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    const auto* comp = world.GetComponent<Components::ProcThreeTree>(entity);
    if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::ProcThreeTree>() ||
        comp->RuntimeCombinedMeshHandleId == 0u)
        return false;
    outPick.MeshGpuHandleId = comp->RuntimeCombinedMeshHandleId;
    outPick.ModelAssetGuid = GuidFromArray(comp->RuntimeMeshGuid);
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

class ProcThreeTreeEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.procthreetree.editor",
            "Tree Generator Editor",
            "2.24.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::ProcThreeTree>(
            [](const InspectorContext& ctx) { BuildProcThreeTreeInspector(ctx); });
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Tree Generator", kCreatePlantCommand, MenuItemFlag_None, 42, kIconPath);
        builder.AddItem("Tree Generator...", kOpenStudioCommand, MenuItemFlag_None, 43, kIconPath);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        SetLastActiveSelection(context.World,
                               context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{},
                               context.Undo);
        if (commandId == kOpenStudioCommand)
        {
            Editor::EditorPanelRegistry::Get().OpenPanel("ProcThreeTreeStudio");
            return true;
        }
        if (commandId != kCreatePlantCommand || !context.World)
            return false;

        EntityMutationCallbacks cb{};
        cb.SelectEntity = context.SelectEntity;
        cb.NotifyEntityCreated = context.NotifyEntityCreated;
        cb.NotifyWorldStructureChanged = context.NotifyWorldStructureChanged;
        auto cmd = std::make_unique<CreateProcThreeTreeCommand>(
            context.World,
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{},
            0,
            "English Oak",
            R"({"species":"English Oak","seed":334})",
            std::move(cb));
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        const auto* comp = world.GetComponent<Components::ProcThreeTree>(entity);
        if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::ProcThreeTree>())
            return;
        if (comp->RuntimeCombinedMeshHandleId != 0u)
        {
            Editor::SelectionMaskPart part{};
            part.MeshGpuHandleId = comp->RuntimeCombinedMeshHandleId;
            outParts.push_back(part);
        }
    }
};

ProcThreeTreeEditorPlugin& GetPlugin()
{
    static ProcThreeTreeEditorPlugin plugin;
    return plugin;
}

ScopedSubscription s_ToolsMenuSub;

} // namespace

void SetLastActiveSelection(ECS::World* world,
                            ECS::EntityHandle entity,
                            Editor::UndoRedoService* undo,
                            Editor::EditorChangeNotifications* notifications)
{
    std::lock_guard<std::mutex> lock(g_SelectionMutex);
    g_LastSelection = {world, entity, undo, notifications};
}

ActiveSelectionSnapshot GetLastActiveSelection()
{
    std::lock_guard<std::mutex> lock(g_SelectionMutex);
    return g_LastSelection;
}

UI::Interaction::DropFeedback CanDropLibrarySpecies(const Editor::SceneViewportCustomDrop& drop)
{
    const auto* payload = drop.Request.payload.TryGet<ProcThreeTreeLibraryDragPayload>();
    if (!payload || payload->Species.empty())
        return {false, "Empty Tree Generator item"};
    if (!drop.World)
        return {false, "No world"};
    return {true, {}};
}

std::vector<ECS::EntityHandle> PerformDropLibrarySpecies(const Editor::SceneViewportCustomDrop& drop)
{
    const auto* payload = drop.Request.payload.TryGet<ProcThreeTreeLibraryDragPayload>();
    if (!payload || payload->Species.empty() || !drop.World)
        return {};
    std::string recipeJson;
    std::string err;
    if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GetRecipeDefaults(payload->Species, "{}", recipeJson, err))
        recipeJson = "{\"species\":\"" + payload->Species + "\",\"seed\":334}";

    ECS::EntityHandle entity = drop.World->CreateEntity();
    Components::Name name{};
    std::strncpy(name.value, payload->Species.c_str(), sizeof(name.value) - 1u);
    drop.World->AddComponent<Components::Name>(entity, name);
    drop.World->AddComponent<Components::Transform>(
        entity,
        Components::Transform::FromTRS(drop.DropPosition,
                                       Mathematics::Quaternion::Identity(),
                                       Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
    Components::HierarchyOrder order{};
    std::vector<ECS::EntityHandle> alive;
    drop.World->GetAliveEntitiesSnapshot(alive);
    for (const ECS::EntityHandle& e : alive)
    {
        if (const auto* existing = drop.World->GetComponent<Components::HierarchyOrder>(e))
            order.order = std::max(order.order, existing->order + 1);
    }
    drop.World->AddComponent<Components::HierarchyOrder>(entity, order);

    Components::ProcThreeTree comp{};
    ProcThreeTree::SetRecipeJson(comp, recipeJson);
    drop.World->AddComponent<Components::ProcThreeTree>(entity, comp);
    return {entity};
}

void RegisterProcThreeTreeEditorPlugin()
{
    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ProcThreeTree>();

    Editor::EditorComponentTraits traits;
    traits.DisplayName = "Tree Generator";
    traits.InspectorIconClass = "procthreetree-inspector-icon";
    traits.HierarchyRowClass = "procthreetree-entity-icon";
    traits.IsPickInstanceRoot = true;
    traits.GizmoPivotAtEntityOrigin = true;
    Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

    Editor::Picking::EditorPickProvider pickProvider;
    pickProvider.Resolve = &ResolvePick;
    pickProvider.Enumerate = [](ECS::World& world,
                                const std::function<void(ECS::EntityHandle,
                                                         const Editor::Picking::SyntheticMeshPick&)>& emit) {
        world.Query<ECS::Read<Components::ProcThreeTree>>().Each(
            [&world, &emit](ECS::EntityHandle entity, const Components::ProcThreeTree&) {
                Editor::Picking::SyntheticMeshPick pick;
                if (ResolvePick(world, entity, pick))
                    emit(entity, pick);
            });
    };
    Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

    Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
        {"procthreetree", "Editor/UI/ProcThreeTreeEditorChrome.css"});

    Editor::EditorPanelDescriptor panel;
    panel.PanelId = "ProcThreeTreeStudio";
    panel.Title = "Tree Generator";
    panel.TabIconClass = "procthreetree-studio-tab-icon";
    panel.AssetSourceAlias = "procthreetree";
    panel.LayoutAssetPath = "Editor/UI/panels/ProcThreeTreeStudioPanel.uxml";
    panel.StyleAssetPath = "Editor/UI/panels/ProcThreeTreeStudioPanel.css";
    panel.Factory = []() -> std::unique_ptr<UIElement> {
        return std::make_unique<ProcThreeTreeStudioPanel>();
    };
    Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

    s_ToolsMenuSub = Editor::EditorMenuRegistry::Get().RegisterMenuItem(
        {"Tools/Tree Generator...", 0, []() {
             Editor::EditorPanelRegistry::Get().OpenPanel("ProcThreeTreeStudio");
         }, {}, {}, false});

    Editor::SceneViewportDropAcceptor dropAcceptor{};
    dropAcceptor.CanDrop = &CanDropLibrarySpecies;
    dropAcceptor.PerformDrop = &PerformDropLibrarySpecies;
    Editor::SceneViewportDropRegistry::Get().Register(
        UI::Interaction::GetPayloadTypeId<ProcThreeTreeLibraryDragPayload>(), dropAcceptor);

    Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    RegisterProcThreeTreeViewportTools();
}

void UnregisterProcThreeTreeEditorPlugin()
{
    Editor::SceneViewportDropRegistry::Get().Unregister(
        UI::Interaction::GetPayloadTypeId<ProcThreeTreeLibraryDragPayload>());
    UnregisterProcThreeTreeViewportTools();
    s_ToolsMenuSub = {};
}

} // namespace GameEngine::ProcThreeTreeEditor
