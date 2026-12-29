#include "GeoloJsComponent.h"
#include "GeoloJsInspector.h"
#include "GeoloJsMeshBuilder.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "InspectorRegistry.h"
#include "Picking/EditorPickProviders.h"
#include "PluginAPI/EnginePlugin.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace GameEngine::GeoloJs
{
namespace
{

bool ResolvePick(ECS::World& world,
                 ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    if (!world.HasComponent<Components::GeoloFormation>(entity) ||
        !ECS::Entity(&world, entity).IsEnabled<Components::GeoloFormation>())
        return false;

    auto& service = Engine::Renderer::ProceduralMeshInstanceService::Get();
    const uint64_t handleId =
        service.GetMeshGpuHandleId(kGeoloJsProviderId, world.GetWorldId(), entity);
    if (handleId == 0u)
        return false;

    Engine::Renderer::ExternalProceduralMeshInfo info{};
    service.ResolveExternalMesh(kGeoloJsProviderId, world, entity, info);
    outPick.MeshGpuHandleId = handleId;
    outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

class GeoloJsEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "geolo-js.editor",
            "GeoloJS Formations & Stone Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::GeoloFormation>(
            [](const InspectorContext& ctx) { BuildGeoloJsInspector(ctx); });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        if (!world.HasComponent<Components::GeoloFormation>(entity) ||
            !ECS::Entity(&world, entity).IsEnabled<Components::GeoloFormation>())
            return;

        const uint64_t handleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                kGeoloJsProviderId, world.GetWorldId(), entity);
        if (handleId != 0u)
        {
            Editor::SelectionMaskPart part{};
            part.MeshGpuHandleId = handleId;
            outParts.push_back(part);
        }
    }
};

GeoloJsEditorPlugin& GetEditorPlugin()
{
    static GeoloJsEditorPlugin plugin;
    return plugin;
}

struct GeoloJsEditorRegistrar
{
    GeoloJsEditorRegistrar()
    {
        const ECS::ComponentTypeId typeId =
            ECS::GetComponentTypeId<Components::GeoloFormation>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "GeoloJS Formation";
        traits.InspectorCategory = "Procedural";
        traits.InspectorTooltip =
            "Procedural bedrock outcrops, fractured slabs, stratified boulders, river cobbles, gravel beds, basalt columns, hoodoos, arches, concretions, karst blades, tufa, and landforms.";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::GeoloFormation>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::GeoloFormation&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetEditorPlugin());
    }
};

GeoloJsEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GeoloJs
