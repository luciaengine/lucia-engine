#include "ProcgenCitiesPanel.h"
#include "ProcgenCityComponent.h"
#include "ProcgenCityInspector.h"
#include "ProcgenCityMeshBuilder.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "InspectorRegistry.h"
#include "Picking/EditorPickProviders.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::ProcgenCities
{
namespace
{

std::unique_ptr<UIElement> MakeProcgenCitiesPanel()
{
    return std::make_unique<ProcgenCitiesPanel>();
}

bool ResolvePick(ECS::World& world, ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    if (!world.HasComponent<Components::ProcgenCity>(entity) ||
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

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        if (!world.HasComponent<Components::ProcgenCity>(entity) ||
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
    ScopedSubscription MenuSubscription;
    ScopedSubscription Presets;
    ScopedSubscription Examples;

    ProcgenCitiesEditorRegistrar()
    {
        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ProcgenCity>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Procedural City";
        traits.InspectorCategory = "Procedural";
        traits.InspectorIconClass = "procgen-cities-inspector-icon";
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

        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {ProcgenCitiesPanel::kAssetSourceAlias, ProcgenCitiesPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = ProcgenCitiesPanel::kPanelId;
        panel.Title = "Procgen Cities";
        panel.TabIconClass = ProcgenCitiesPanel::kTabIconClass;
        panel.AssetSourceAlias = ProcgenCitiesPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = ProcgenCitiesPanel::kLayoutAssetPath;
        panel.StyleAssetPath = ProcgenCitiesPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeProcgenCitiesPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        Editor::EditorPresetFolder folder{"cities", "Cities & Tracks", ProcgenCitiesPanel::kAssetSourceAlias, {}};
        Editor::EditorPresetFolder examples{"drawn-tracks", "Drawn Tracks", ProcgenCitiesPanel::kAssetSourceAlias, {}};
        for (std::size_t i = 0; i < kCityPresets.size(); ++i)
        {
            const auto& preset = kCityPresets[i];
            auto& target = static_cast<CityPlan>(i) >= CityPlan::DrawnCity ? examples : folder;
            target.Items.push_back({preset.Key, preset.Label, preset.Description,
                                    std::string("city-preset-") + preset.Key,
                                    std::string("UI/Presets/") + preset.Key + ".png",
                                    [i] { ProcgenCitiesPanel::OpenPreset(static_cast<CityPlan>(i)); }});
        }
        Presets = Editor::EditorAssetsVirtualLibraryRegistry::Get().RegisterPresetFolder(std::move(folder));

        Examples = Editor::EditorAssetsVirtualLibraryRegistry::Get().RegisterPresetFolder(std::move(examples));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Procgen Cities",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(ProcgenCitiesPanel::kPanelId); }
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetEditorPlugin());
    }
};

ProcgenCitiesEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenCities
