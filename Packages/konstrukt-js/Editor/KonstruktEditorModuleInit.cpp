#include "KonstruktComponent.h"
#include "KonstruktMeshBuilder.h"
#include "KonstruktStructureInspector.h"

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

namespace GameEngine::KonstruktJs
{
namespace
{

bool ResolvePick(ECS::World& world,
                 ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    if (!world.HasComponent<Components::KonstruktStructure>(entity) ||
        !ECS::Entity(&world, entity).IsEnabled<Components::KonstruktStructure>())
        return false;
    const uint64_t handleId =
        Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
            kKonstruktProviderId, world.GetWorldId(), entity);
    if (handleId == 0u)
        return false;
    Engine::Renderer::ExternalProceduralMeshInfo info{};
    Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kKonstruktProviderId, world, entity, info);
    outPick.MeshGpuHandleId = handleId;
    outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

class KonstruktJsEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "konstrukt-js.editor",
            "KonstruktJS Structures Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::KonstruktStructure>(
            [](const InspectorContext& ctx) { BuildKonstruktStructureInspector(ctx); });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        if (!world.HasComponent<Components::KonstruktStructure>(entity) ||
            !ECS::Entity(&world, entity).IsEnabled<Components::KonstruktStructure>())
            return;
        const uint64_t handleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                kKonstruktProviderId, world.GetWorldId(), entity);
        if (handleId != 0u)
        {
            Editor::SelectionMaskPart part{};
            part.MeshGpuHandleId = handleId;
            outParts.push_back(part);
        }
    }
};

KonstruktJsEditorPlugin& GetEditorPlugin()
{
    static KonstruktJsEditorPlugin plugin;
    return plugin;
}

struct KonstruktJsEditorRegistrar
{
    KonstruktJsEditorRegistrar()
    {
        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::KonstruktStructure>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Konstrukt Structure";
        traits.InspectorCategory = "Procedural";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::KonstruktStructure>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::KonstruktStructure&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetEditorPlugin());
    }
};

KonstruktJsEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::KonstruktJs
