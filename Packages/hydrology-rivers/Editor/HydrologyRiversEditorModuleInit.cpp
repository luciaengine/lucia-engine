#include "HydrologyRiversComponent.h"
#include "HydrologyRiversInspector.h"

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

namespace GameEngine::HydrologyRivers
{
namespace
{

constexpr const char* kAssetSourceAlias = "hydrology-rivers";
constexpr const char* kChromeStyleAssetPath = "UI/HydrologyRiversChrome.css";
constexpr std::string_view kProviderId = "HydrologyRivers";

bool ResolvePick(ECS::World& world,
                 ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    const auto* comp = world.GetComponent<Components::HydrologyRiver>(entity);
    if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::HydrologyRiver>())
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

class HydrologyRiversEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.hydrology-rivers.editor",
            "Hydrology & Rivers Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::HydrologyRiver>(
            [](const InspectorContext& ctx) { BuildHydrologyRiversInspector(ctx); });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        const auto* comp = world.GetComponent<Components::HydrologyRiver>(entity);
        if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::HydrologyRiver>())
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

HydrologyRiversEditorPlugin& GetPlugin()
{
    static HydrologyRiversEditorPlugin plugin;
    return plugin;
}

struct HydrologyRiversEditorRegistrar
{
    HydrologyRiversEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::HydrologyRiver>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Hydrology River";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "hydrology-rivers-inspector-icon";
        traits.InspectorTooltip =
            "Priority-flood drainage, lake water balance, vector river networks, confined meander migration, and valley carving.";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::HydrologyRiver>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::HydrologyRiver&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

HydrologyRiversEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::HydrologyRivers
