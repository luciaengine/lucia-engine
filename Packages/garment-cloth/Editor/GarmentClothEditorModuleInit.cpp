#include "GarmentClothComponent.h"
#include "GarmentClothInspector.h"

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

#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace GameEngine::GarmentCloth
{
namespace
{

constexpr const char* kAssetSourceAlias = "garment-cloth";
constexpr const char* kChromeStyleAssetPath = "UI/GarmentClothChrome.css";
constexpr std::string_view kProviderId = "GarmentCloth";

bool ResolvePick(ECS::World& world,
                 ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    const auto* comp = world.GetComponent<Components::GarmentCloth>(entity);
    if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::GarmentCloth>())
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

class GarmentClothEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.garment-cloth.editor",
            "Garment Cloth Editor",
            "0.1.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::GarmentCloth>(
            [](const InspectorContext& ctx) { BuildGarmentClothInspector(ctx); });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        const auto* comp = world.GetComponent<Components::GarmentCloth>(entity);
        if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::GarmentCloth>())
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

GarmentClothEditorPlugin& GetPlugin()
{
    static GarmentClothEditorPlugin plugin;
    return plugin;
}

struct GarmentClothEditorRegistrar
{
    GarmentClothEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::GarmentCloth>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Garment Cloth";
        traits.InspectorCategory = "Physics";
        traits.InspectorIconClass = "garment-cloth-inspector-icon";
        traits.InspectorTooltip =
            "Automatic cloth rig building, proxy mesh skinning, hand-cloth probes, and constrained Delaunay sewing patterns.";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::GarmentCloth>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::GarmentCloth&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

GarmentClothEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GarmentCloth
