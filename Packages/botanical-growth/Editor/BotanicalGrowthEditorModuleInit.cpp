#include "BotanicalGrowthComponent.h"
#include "BotanicalGrowthInspector.h"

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

namespace GameEngine::BotanicalGrowth
{
namespace
{

constexpr const char* kAssetSourceAlias = "botanical-growth";
constexpr const char* kChromeStyleAssetPath = "UI/BotanicalGrowthChrome.css";
constexpr std::string_view kProviderId = "BotanicalGrowth";

bool ResolvePick(ECS::World& world,
                 ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    const auto* comp = world.GetComponent<Components::BotanicalGrowth>(entity);
    if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::BotanicalGrowth>())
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

class BotanicalGrowthEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.botanical-growth.editor",
            "Botanical Growth Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::BotanicalGrowth>(
            [](const InspectorContext& ctx) { BuildBotanicalGrowthInspector(ctx); });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        const auto* comp = world.GetComponent<Components::BotanicalGrowth>(entity);
        if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::BotanicalGrowth>())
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

BotanicalGrowthEditorPlugin& GetPlugin()
{
    static BotanicalGrowthEditorPlugin plugin;
    return plugin;
}

struct BotanicalGrowthEditorRegistrar
{
    BotanicalGrowthEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::BotanicalGrowth>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Botanical Growth";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "botanical-growth-inspector-icon";
        traits.InspectorTooltip =
            "Growth birth times, causal morph rigs, trellis climbing, Hermite collar welding, analytic bark sculpting, and differential growth sheets.";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::BotanicalGrowth>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::BotanicalGrowth&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

BotanicalGrowthEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::BotanicalGrowth
