#include "WateryJsComponent.h"
#include "WateryJsInspector.h"
#include "WateryJsMeshBuilder.h"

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

namespace GameEngine::WateryJs
{
namespace
{

constexpr const char* kAssetSourceAlias = "watery-js";
constexpr const char* kChromeStyleAssetPath = "UI/WateryJsChrome.css";

bool ResolvePick(ECS::World& world,
                 ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    const auto* comp = world.GetComponent<Components::WateryWaterBody>(entity);
    if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::WateryWaterBody>())
        return false;

    const auto& service = Engine::Renderer::ProceduralMeshInstanceService::Get();
    const std::uint64_t meshHandleId = service.GetMeshGpuHandleId(kWateryJsProviderId, world.GetWorldId(), entity);
    if (meshHandleId == 0u)
        return false;

    Engine::Renderer::ExternalProceduralMeshInfo info{};
    service.ResolveExternalMesh(kWateryJsProviderId, world, entity, info);
    outPick.MeshGpuHandleId = meshHandleId;
    outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

class WateryJsEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.watery-js.editor",
            "WateryJS Water Bodies Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::WateryWaterBody>(
            [](const InspectorContext& ctx) { BuildWateryJsInspector(ctx); });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        const auto* comp = world.GetComponent<Components::WateryWaterBody>(entity);
        if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::WateryWaterBody>())
            return;
        const std::uint64_t meshHandleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                kWateryJsProviderId, world.GetWorldId(), entity);
        if (meshHandleId != 0u)
        {
            Editor::SelectionMaskPart part{};
            part.MeshGpuHandleId = meshHandleId;
            outParts.push_back(part);
        }
    }
};

WateryJsEditorPlugin& GetPlugin()
{
    static WateryJsEditorPlugin plugin;
    return plugin;
}

struct WateryJsEditorRegistrar
{
    WateryJsEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::WateryWaterBody>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "WateryJS Water Body";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "watery-js-inspector-icon";
        traits.InspectorTooltip =
            "Procedural lakes, ponds, river courses, breaking waves, optics, buoyancy, wakes, and fractured ice sheets.";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::WateryWaterBody>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::WateryWaterBody&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

WateryJsEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::WateryJs
