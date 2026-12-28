#include "SdfAndProcgeoComponent.h"
#include "SdfAndProcgeoInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "InspectorRegistry.h"
#include "Picking/EditorPickProviders.h"
#include "PluginAPI/EnginePlugin.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

constexpr const char* kAssetSourceAlias = "sdf-and-procgeo";
constexpr const char* kChromeStyleAssetPath = "UI/SdfAndProcgeoChrome.css";
constexpr const char* kProviderId = "SdfAndProcgeo";

bool ResolvePick(ECS::World& world,
                 ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    if (!world.HasComponent<Components::SdfProceduralGeometry>(entity) ||
        !ECS::Entity(&world, entity).IsEnabled<Components::SdfProceduralGeometry>())
        return false;

    auto& service = Engine::Renderer::ProceduralMeshInstanceService::Get();
    const uint64_t meshHandleId =
        service.GetMeshGpuHandleId(kProviderId, world.GetWorldId(), entity);
    if (meshHandleId == 0u)
        return false;

    outPick.MeshGpuHandleId = meshHandleId;
    Engine::Renderer::ExternalProceduralMeshInfo info{};
    if (service.ResolveExternalMesh(kProviderId, world, entity, info))
        outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

class SdfAndProcgeoEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.sdf-and-procgeo.editor",
            "SDF & Procedural Geometry Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::SdfProceduralGeometry>(
            [](const InspectorContext& ctx) { BuildSdfAndProcgeoInspector(ctx); });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        if (!world.HasComponent<Components::SdfProceduralGeometry>(entity) ||
            !ECS::Entity(&world, entity).IsEnabled<Components::SdfProceduralGeometry>())
            return;

        const uint64_t meshHandleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                kProviderId, world.GetWorldId(), entity);
        if (meshHandleId == 0u)
            return;

        Editor::SelectionMaskPart part{};
        part.MeshGpuHandleId = meshHandleId;
        outParts.push_back(part);
    }
};

SdfAndProcgeoEditorPlugin& GetPlugin()
{
    static SdfAndProcgeoEditorPlugin plugin;
    return plugin;
}

struct SdfAndProcgeoEditorRegistrar
{
    SdfAndProcgeoEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId =
            ECS::GetComponentTypeId<Components::SdfProceduralGeometry>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "SDF & Procedural Geometry";
        traits.InspectorCategory = "Procedural";
        traits.InspectorIconClass = "sdf-and-procgeo-inspector-icon";
        traits.InspectorTooltip =
            "Flat CSG bytecode raymarching, watertight rock formations, Bezier road junctions, branching SDF growth, and genome-driven organisms.";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::SdfProceduralGeometry>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::SdfProceduralGeometry&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

SdfAndProcgeoEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::SdfAndProcgeo
