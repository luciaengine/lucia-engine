#include "AlltagComponent.h"
#include "AlltagMeshBuilder.h"
#include "AlltagObjectInspector.h"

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

#include <functional>
#include <vector>

namespace GameEngine::AlltagJs
{
namespace
{

bool ResolvePick(ECS::World& world,
                 ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    if (!world.HasComponent<Components::AlltagObject>(entity) ||
        !ECS::Entity(&world, entity).IsEnabled<Components::AlltagObject>())
        return false;
    const uint64_t handleId =
        Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
            kAlltagProviderId, world.GetWorldId(), entity);
    if (handleId == 0u)
        return false;
    Engine::Renderer::ExternalProceduralMeshInfo info{};
    Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kAlltagProviderId, world, entity, info);
    outPick.MeshGpuHandleId = handleId;
    outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

class AlltagJsEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "alltag-js.editor",
            "AlltagJS Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::AlltagObject>(
            [](const InspectorContext& ctx) { BuildAlltagObjectInspector(ctx); });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        if (!world.HasComponent<Components::AlltagObject>(entity) ||
            !ECS::Entity(&world, entity).IsEnabled<Components::AlltagObject>())
            return;
        const uint64_t handleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                kAlltagProviderId, world.GetWorldId(), entity);
        if (handleId != 0u)
        {
            Editor::SelectionMaskPart part{};
            part.MeshGpuHandleId = handleId;
            outParts.push_back(part);
        }
    }
};

AlltagJsEditorPlugin& GetEditorPlugin()
{
    static AlltagJsEditorPlugin plugin;
    return plugin;
}

struct AlltagJsEditorRegistrar
{
    AlltagJsEditorRegistrar()
    {
        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::AlltagObject>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "AlltagJS Prop";
        traits.InspectorCategory = "Procedural";
        traits.InspectorIconClass = "alltag-js-inspector-icon";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::AlltagObject>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::AlltagObject&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetEditorPlugin());
    }
};

AlltagJsEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::AlltagJs
