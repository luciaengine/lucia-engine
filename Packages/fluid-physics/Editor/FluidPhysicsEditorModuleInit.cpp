#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "FluidPhysicsComponent.h"
#include "FluidPhysicsInspector.h"
#include "InspectorRegistry.h"
#include "Picking/EditorPickProviders.h"
#include "PluginAPI/EnginePlugin.h"
#include "Rendering/RenderLayerMask.h"

#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace GameEngine::FluidPhysics
{
namespace
{

constexpr const char* kAssetSourceAlias = "fluid-physics";
constexpr const char* kChromeStyleAssetPath = "UI/FluidPhysicsPanelChrome.css";
constexpr std::string_view kProviderId = "FluidPhysics";

bool ResolvePick(ECS::World& world,
                 ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    const auto* comp = world.GetComponent<Components::FluidPhysics>(entity);
    if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::FluidPhysics>())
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

class FluidPhysicsEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.fluid-physics.editor",
            "Fluid Physics Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::FluidPhysics>(
            [](const InspectorContext& ctx) { BuildFluidPhysicsInspector(ctx); });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        const auto* comp = world.GetComponent<Components::FluidPhysics>(entity);
        if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::FluidPhysics>())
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

FluidPhysicsEditorPlugin& GetPlugin()
{
    static FluidPhysicsEditorPlugin s_Plugin;
    return s_Plugin;
}

struct FluidPhysicsEditorModuleRegistrar
{
    FluidPhysicsEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::FluidPhysics>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Fluid Physics";
        traits.InspectorCategory = "Physics";
        traits.InspectorIconClass = "fluid-physics-inspector-icon";
        traits.InspectorTooltip = "SPH liquid, FLIP/PIC grid, granular soil deposition, and stiff rod solver settings.";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::FluidPhysics>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::FluidPhysics&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

FluidPhysicsEditorModuleRegistrar s_FluidPhysicsEditorModuleRegistrar;

} // namespace
} // namespace GameEngine::FluidPhysics
