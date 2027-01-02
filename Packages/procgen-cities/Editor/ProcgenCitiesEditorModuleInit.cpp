#include "ProcgenCitiesPipeline.h"
#include "ProcgenCityComponent.h"
#include "ProcgenCityInspector.h"
#include "ProcgenCityMeshBuilder.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "InspectorRegistry.h"
#include "Picking/EditorPickProviders.h"
#include "Platform/ContextMenu.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/ScopedSubscription.h"
#include "UI/EditorIcons.h"

#include <memory>

namespace GameEngine::ProcgenCities
{
namespace
{

constexpr uint32_t kCmdCreateProceduralCity = 0x5C100001u;

bool ResolvePick(ECS::World& world, ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    const auto* comp = world.GetComponent<Components::ProcgenCity>(entity);
    if (!comp || comp->UseRichSceneHierarchy ||
        !ECS::Entity(&world, entity).IsEnabled<Components::ProcgenCity>())
        return false;
    const uint64_t handleId =
        Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
            kProcgenCityProviderId, world.GetWorldId(), entity);
    if (handleId == 0u)
        return false;
    Engine::Renderer::ExternalProceduralMeshInfo info{};
    Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kProcgenCityProviderId, world, entity, info);
    outPick.MeshGpuHandleId = handleId;
    outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

class ProcgenCitiesEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "procgen-cities.editor",
            "Procgen Cities Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::ProcgenCity>(
            [](const InspectorContext& ctx) { BuildProcgenCityInspector(ctx); });
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Procedural City", kCmdCreateProceduralCity,
                        MenuItemFlag_None, -82, EditorIcons::kNavGrid);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCmdCreateProceduralCity || !context.World)
            return false;
        const ECS::EntityHandle parent = context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        (void)CreateProceduralCityEntity(
            *context.World, parent, CityPlan::Downtown, context.Undo,
            context.NotifyWorldStructureChanged, context.SelectEntity);
        return true;
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        const auto* comp = world.GetComponent<Components::ProcgenCity>(entity);
        if (!comp || comp->UseRichSceneHierarchy ||
            !ECS::Entity(&world, entity).IsEnabled<Components::ProcgenCity>())
            return;
        const uint64_t handleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                kProcgenCityProviderId, world.GetWorldId(), entity);
        if (handleId != 0u)
        {
            Editor::SelectionMaskPart part{};
            part.MeshGpuHandleId = handleId;
            outParts.push_back(part);
        }
    }
};

ProcgenCitiesEditorPlugin& GetEditorPlugin()
{
    static ProcgenCitiesEditorPlugin plugin;
    return plugin;
}

struct ProcgenCitiesEditorRegistrar
{
    ScopedSubscription Presets;
    ScopedSubscription Examples;

    ProcgenCitiesEditorRegistrar()
    {
        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ProcgenCity>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Procedural City";
        traits.InspectorCategory = "Procedural";
        traits.InspectorIconClass = "procgen-cities-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-procgen-cities";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::ProcgenCity>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::ProcgenCity&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        // Styles remain registered globally so CityPlanView and preset thumbnails style properly in Inspector.
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kCityAssetSourceAlias, kCityChromeStyleAssetPath});
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kCityAssetSourceAlias, kCityStyleAssetPath});

        Editor::EditorPresetFolder folder{"cities", "Cities & Tracks", kCityAssetSourceAlias, {}};
        Editor::EditorPresetFolder examples{"drawn-tracks", "Drawn Tracks", kCityAssetSourceAlias, {}};
        for (std::size_t i = 0; i < kCityPresets.size(); ++i)
        {
            const auto& preset = kCityPresets[i];
            auto& target = static_cast<CityPlan>(i) >= CityPlan::DrawnCity ? examples : folder;
            target.Items.push_back({preset.Key, preset.Label, preset.Description,
                                    std::string("city-preset-") + preset.Key,
                                    std::string("UI/Presets/") + preset.Key + ".png",
                                    [i] { OpenCityPresetInScene(static_cast<CityPlan>(i)); }});
        }
        Presets = Editor::EditorAssetsVirtualLibraryRegistry::Get().RegisterPresetFolder(std::move(folder));
        Examples = Editor::EditorAssetsVirtualLibraryRegistry::Get().RegisterPresetFolder(std::move(examples));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetEditorPlugin());
    }
};

ProcgenCitiesEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenCities
