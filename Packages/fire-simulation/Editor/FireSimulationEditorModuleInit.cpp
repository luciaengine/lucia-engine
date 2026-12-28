#include "FireSimulationComponent.h"
#include "FireSimulationInspector.h"

#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "InspectorRegistry.h"
#include "Picking/EditorPickProviders.h"
#include "PluginAPI/EnginePlugin.h"
#include "Rendering/RenderLayerMask.h"

#include <string_view>

namespace GameEngine::FireSimulationEditor
{
namespace
{

constexpr const char* kAssetAlias = "fire-simulation";
constexpr const char* kChromeStyleAssetPath = "UI/FireSimulationChrome.css";
constexpr std::string_view kProviderId = "FireSimulation";

bool ResolvePick(ECS::World& world,
                 ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    const auto* comp = world.GetComponent<Components::FireSimulation>(entity);
    if (!comp || !comp->Enabled || !ECS::Entity(&world, entity).IsEnabled<Components::FireSimulation>())
        return false;

    const auto& service = Engine::Renderer::ProceduralMeshInstanceService::Get();
    const std::uint64_t meshHandleId = service.GetMeshGpuHandleId(kProviderId, world.GetWorldId(), entity);
    if (meshHandleId == 0u)
        return false;

    Engine::Renderer::ExternalProceduralMeshInfo info{};
    service.ResolveExternalMesh(kProviderId, world, entity, info);
    outPick.MeshGpuHandleId = meshHandleId;
    outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

class FireSimulationEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.fire-simulation.editor",
            "Fire Simulation Editor",
            "0.1.0",
            true
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::FireSimulation>(
            [](const InspectorContext& ctx) { BuildFireSimulationInspector(ctx); });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        const auto* comp = world.GetComponent<Components::FireSimulation>(entity);
        if (!comp || !comp->Enabled || !ECS::Entity(&world, entity).IsEnabled<Components::FireSimulation>())
            return;
        const std::uint64_t meshHandleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                kProviderId, world.GetWorldId(), entity);
        if (meshHandleId != 0u)
        {
            Editor::SelectionMaskPart part{};
            part.MeshGpuHandleId = meshHandleId;
            outParts.push_back(part);
        }
    }
};

FireSimulationEditorPlugin& GetPlugin()
{
    static FireSimulationEditorPlugin plugin;
    return plugin;
}

struct FireSimulationEditorModuleRegistrar
{
    FireSimulationEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetAlias, kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::FireSimulation>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Fire Simulation";
        traits.InspectorCategory = "Rendering";
        traits.InspectorIconClass = "fire-simulation-inspector-icon";
        traits.InspectorTooltip =
            "60 Hz double-buffered cellular fire spread and volumetric blackbody flame rendering.";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::FireSimulation>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::FireSimulation&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

FireSimulationEditorModuleRegistrar s_FireSimulationEditorRegistrar;

} // namespace
} // namespace GameEngine::FireSimulationEditor
