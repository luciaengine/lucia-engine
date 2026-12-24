#include "ProcThreeTreeEditorPlugin.h"

#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "Picking/EditorPickProviders.h"
#include "PluginAPI/EnginePlugin.h"
#include "ProcThreeTreeCommands.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeInspector.h"
#include "ProcThreeTreeStudioPanel.h"
#include "ProcThreeTreeViewportTools.h"
#include "Types/ScopedSubscription.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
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
            "TreeGen Studio Editor",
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
        builder.AddItem("Create/TreeGen Studio Plant", kCreatePlantCommand, MenuItemFlag_None, 42, kIconPath);
        builder.AddItem("TreeGen Studio...", kOpenStudioCommand, MenuItemFlag_None, 43, kIconPath);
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

void RegisterProcThreeTreeEditorPlugin()
{
    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ProcThreeTree>();

    Editor::EditorComponentTraits traits;
    traits.DisplayName = "TreeGen Studio Plant";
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
    panel.Title = "TreeGen Studio";
    panel.TabIconClass = "procthreetree-studio-tab-icon";
    panel.AssetSourceAlias = "procthreetree";
    panel.LayoutAssetPath = "Editor/UI/panels/ProcThreeTreeStudioPanel.uxml";
    panel.StyleAssetPath = "Editor/UI/panels/ProcThreeTreeStudioPanel.css";
    panel.Factory = []() -> std::unique_ptr<UIElement> {
        return std::make_unique<ProcThreeTreeStudioPanel>();
    };
    Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

    s_ToolsMenuSub = Editor::EditorMenuRegistry::Get().RegisterMenuItem(
        {"Tools/TreeGen Studio...", 0, []() {
             Editor::EditorPanelRegistry::Get().OpenPanel("ProcThreeTreeStudio");
         }, {}, {}, false});

    Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    RegisterProcThreeTreeViewportTools();
}

void UnregisterProcThreeTreeEditorPlugin()
{
    UnregisterProcThreeTreeViewportTools();
    s_ToolsMenuSub = {};
}

} // namespace GameEngine::ProcThreeTreeEditor
