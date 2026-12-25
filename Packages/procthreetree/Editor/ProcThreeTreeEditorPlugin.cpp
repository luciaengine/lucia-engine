#include "ProcThreeTreeEditorPlugin.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "InspectorRegistry.h"
#include "Logger/Logger.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Picking/EditorPickProviders.h"
#include "PluginAPI/EnginePlugin.h"
#include "ProcThreeTreeAssetExporter.h"
#include "ProcThreeTreeCommands.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeDragPayload.h"
#include "ProcThreeTreeInspector.h"
#include "ProcThreeTreeRuntime.h"
#include "ProcThreeTreeStudioPanel.h"
#include "ProcThreeTreeViewportTools.h"
#include "ProcThreeTreeVirtualLibrary.h"
#include "SceneView/SceneViewport/SceneViewportDropRegistry.h"
#include "Types/ScopedSubscription.h"
#include "UI/Interaction/DropTarget.h"
#include "UndoRedo/UndoRedoService.h"

#include <nlohmann/json.hpp>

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
            "Preset Library Editor",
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

    void OnEditorShutdown() override
    {
        UnregisterProcThreeTreeEditorPlugin();
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Preset Library Plant", kCreatePlantCommand, MenuItemFlag_None, 42, kIconPath);
        builder.AddItem("Preset Library...", kOpenStudioCommand, MenuItemFlag_None, 43, kIconPath);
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

bool s_Registered = false;
ScopedSubscription s_ToolsMenuSub;
std::shared_ptr<ProcThreeTreeVirtualLibrary> s_VirtualLibrary;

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
    if (!payload || (payload->Species.empty() && payload->SpeciesList.empty()))
        return {false, "Empty Preset Library item"};
    if (!drop.World)
        return {false, "No world"};
    return {true, {}};
}

std::vector<ECS::EntityHandle> PerformDropLibrarySpecies(const Editor::SceneViewportCustomDrop& drop)
{
    const auto* payload = drop.Request.payload.TryGet<ProcThreeTreeLibraryDragPayload>();
    if (!payload || !drop.World)
        return {};

    std::vector<std::string> speciesToSpawn;
    if (!payload->SpeciesList.empty())
        speciesToSpawn = payload->SpeciesList;
    else if (!payload->Species.empty())
        speciesToSpawn.push_back(payload->Species);
    if (speciesToSpawn.empty())
        return {};

    const std::string overrides = payload->Variant.empty()
        ? std::string("{}")
        : (std::string("{\"habit\":\"") + payload->Variant + "\",\"variant\":\"" + payload->Variant + "\"}");

    int32_t nextOrder = 0;
    std::vector<ECS::EntityHandle> alive;
    drop.World->GetAliveEntitiesSnapshot(alive);
    for (const ECS::EntityHandle& e : alive)
    {
        if (const auto* existing = drop.World->GetComponent<Components::HierarchyOrder>(e))
            nextOrder = std::max(nextOrder, existing->order + 1);
    }

    std::vector<ECS::EntityHandle> spawned;
    spawned.reserve(speciesToSpawn.size());
    for (size_t i = 0; i < speciesToSpawn.size(); ++i)
    {
        const std::string& species = speciesToSpawn[i];
        if (species.empty())
            continue;
        std::string recipeJson;
        std::string err;
        if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GetRecipeDefaults(species, overrides, recipeJson, err))
            recipeJson = "{\"species\":\"" + species + "\",\"seed\":334}";

        ECS::EntityHandle entity = drop.World->CreateEntity();
        Components::Name name{};
        std::strncpy(name.value, species.c_str(), sizeof(name.value) - 1u);
        drop.World->AddComponent<Components::Name>(entity, name);
        Mathematics::WorldPosition pos = drop.DropPosition;
        pos.X += static_cast<double>(i) * 3.0;
        drop.World->AddComponent<Components::Transform>(
            entity,
            Components::Transform::FromTRS(pos,
                                           Mathematics::Quaternion::Identity(),
                                           Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
        Components::HierarchyOrder order{};
        order.order = nextOrder++;
        drop.World->AddComponent<Components::HierarchyOrder>(entity, order);

        Components::ProcThreeTree comp{};
        ProcThreeTree::SetRecipeJson(comp, recipeJson);
        drop.World->AddComponent<Components::ProcThreeTree>(entity, comp);
        spawned.push_back(entity);
    }
    return spawned;
}

std::filesystem::path ResolveLibrarySpeciesPreviewModel(const UI::Interaction::DragPayload& payload)
{
    const auto* libPayload = payload.TryGet<ProcThreeTreeLibraryDragPayload>();
    if (!libPayload)
        return {};
    const std::string species = !libPayload->Species.empty()
                                    ? libPayload->Species
                                    : (!libPayload->SpeciesList.empty() ? libPayload->SpeciesList.front() : std::string{});
    if (species.empty())
        return {};
    const std::filesystem::path glb = ProcThreeTreeAssetExporter::ResolvePresetPreviewGlbPath(
        species, libPayload->Variant);
    std::error_code ec;
    if (!std::filesystem::exists(glb, ec) || ec || std::filesystem::file_size(glb, ec) == 0 || ec)
        return {};
    if (EngineCore::GetInstance().GetAssetManager().ResolveAssetGuid(glb).IsNull())
        Editor::EditorSceneCommands::Get().RegisterImportedAssets({glb});
    return glb;
}

UI::Interaction::DropFeedback CanDropMatsynthMaterial(const Editor::SceneViewportCustomDrop& drop)
{
    const auto* payload = drop.Request.payload.TryGet<ProcThreeTreeMatsynthDragPayload>();
    if (!payload || payload->PresetName.empty())
        return {false, "Empty material preset"};
    if (!drop.World)
        return {false, "No world"};
    return {true, {}};
}

std::vector<ECS::EntityHandle> PerformDropMatsynthMaterial(const Editor::SceneViewportCustomDrop& drop)
{
    const auto* payload = drop.Request.payload.TryGet<ProcThreeTreeMatsynthDragPayload>();
    if (!payload || !drop.World)
        return {};

    // Bake the material into Assets/PresetLibrary/Materials/<slug>/ so it is a real project asset.
    {
        const std::filesystem::path assetsRoot = EngineCore::GetInstance().GetAssetManager().GetSourceRoot("assets");
        if (!assetsRoot.empty())
        {
            const ExportOutputSummary summary =
                ProcThreeTreeAssetExporter::BakeMatsynthMaterial(assetsRoot, payload->PresetName, payload->Size, payload->Seed);
            if (summary.Success)
                Logger::Log::Info("Preset Library: {}", summary.Message);
            else
                Logger::Log::Warning("Preset Library: {}", summary.Message);
        }
    }

    // If a Preset Library entity is currently selected, apply the procedural material to it.
    const ActiveSelectionSnapshot sel = GetLastActiveSelection();
    if (sel.World == drop.World && sel.Entity.IsValid() && drop.World->IsValid(sel.Entity))
    {
        if (auto* comp = drop.World->GetComponent<Components::ProcThreeTree>(sel.Entity))
        {
            const std::string oldJson = ProcThreeTree::GetRecipeJson(*comp);
            nlohmann::json recipe = nlohmann::json::parse(oldJson, nullptr, false);
            if (!recipe.is_object())
                recipe = nlohmann::json::object();
            recipe["matsynthMaterial"] = payload->PresetName;
            recipe["matsynthSize"] = payload->Size;
            recipe["matsynthSeed"] = payload->Seed;
            const std::string newJson = recipe.dump();
            if (sel.Undo)
            {
                sel.Undo->Execute(std::make_unique<ModifyProcThreeTreeRecipeCommand>(
                    drop.World, sel.Entity, oldJson, newJson,
                    "Apply Material " + payload->PresetName, sel.Notifications));
            }
            else
            {
                Components::ProcThreeTree updated = *comp;
                ProcThreeTree::SetRecipeJson(updated, newJson);
                drop.World->AddComponentImmediate(sel.Entity, updated);
                NotifyProcThreeTreeChanged(sel.Notifications, drop.World, sel.Entity);
            }
            return {sel.Entity};
        }
    }
    return {};
}

void RegisterProcThreeTreeEditorPlugin()
{
    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ProcThreeTree>();

    Editor::EditorComponentTraits traits;
    traits.DisplayName = "Preset Library";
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
    panel.Title = "Preset Library";
    panel.TabIconClass = "procthreetree-studio-tab-icon";
    panel.AssetSourceAlias = "procthreetree";
    panel.LayoutAssetPath = "Editor/UI/panels/ProcThreeTreeStudioPanel.uxml";
    panel.StyleAssetPath = "Editor/UI/panels/ProcThreeTreeStudioPanel.css";
    panel.Factory = []() -> std::unique_ptr<UIElement> {
        return std::make_unique<ProcThreeTreeStudioPanel>();
    };
    Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

    s_ToolsMenuSub = Editor::EditorMenuRegistry::Get().RegisterMenuItem(
        {"Tools/Preset Library...", 0, []() {
             Editor::EditorPanelRegistry::Get().OpenPanel("ProcThreeTreeStudio");
         }, {}, {}, false});

    Editor::SceneViewportDropAcceptor dropAcceptor{};
    dropAcceptor.CanDrop = &CanDropLibrarySpecies;
    dropAcceptor.PerformDrop = &PerformDropLibrarySpecies;
    dropAcceptor.ResolvePreviewModelPath = &ResolveLibrarySpeciesPreviewModel;
    Editor::SceneViewportDropRegistry::Get().Register(
        UI::Interaction::GetPayloadTypeId<ProcThreeTreeLibraryDragPayload>(), dropAcceptor);

    Editor::SceneViewportDropAcceptor matDropAcceptor{};
    matDropAcceptor.CanDrop = &CanDropMatsynthMaterial;
    matDropAcceptor.PerformDrop = &PerformDropMatsynthMaterial;
    Editor::SceneViewportDropRegistry::Get().Register(
        UI::Interaction::GetPayloadTypeId<ProcThreeTreeMatsynthDragPayload>(), matDropAcceptor);

    s_VirtualLibrary = std::make_shared<ProcThreeTreeVirtualLibrary>();
    Editor::EditorAssetsVirtualLibraryRegistry::Get().RegisterLibrary(s_VirtualLibrary);

    Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    RegisterProcThreeTreeViewportTools();
    s_Registered = true;
}

void UnregisterProcThreeTreeEditorPlugin()
{
    if (!s_Registered)
        return;
    s_Registered = false;

    Editor::EditorAssetsVirtualLibraryRegistry::Get().UnregisterLibrary(ProcThreeTreeVirtualLibrary::kLibraryId);
    if (s_VirtualLibrary)
    {
        s_VirtualLibrary->Shutdown();
        s_VirtualLibrary.reset();
    }
    Editor::SceneViewportDropRegistry::Get().Unregister(
        UI::Interaction::GetPayloadTypeId<ProcThreeTreeMatsynthDragPayload>());
    Editor::SceneViewportDropRegistry::Get().Unregister(
        UI::Interaction::GetPayloadTypeId<ProcThreeTreeLibraryDragPayload>());
    UnregisterProcThreeTreeViewportTools();
    s_ToolsMenuSub = {};
    SetLastActiveSelection(nullptr, {}, nullptr, nullptr);
}

} // namespace GameEngine::ProcThreeTreeEditor
