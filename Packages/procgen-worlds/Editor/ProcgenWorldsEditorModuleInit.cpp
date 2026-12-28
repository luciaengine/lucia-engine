#include "ProcgenWorldComponent.h"
#include "ProcgenWorldInspector.h"
#include "ProcgenWorldMeshBuilder.h"
#include "ProcgenWorldsPanel.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "InspectorRegistry.h"
#include "Picking/EditorPickProviders.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::ProcgenWorlds
{
namespace
{

std::unique_ptr<UIElement> MakeProcgenWorldsPanel()
{
    return std::make_unique<ProcgenWorldsPanel>();
}

bool ResolvePick(ECS::World& world, ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    if (!world.HasComponent<Components::ProcgenWorld>(entity) ||
        !ECS::Entity(&world, entity).IsEnabled<Components::ProcgenWorld>())
        return false;
    const uint64_t handleId =
        Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
            kProcgenWorldProviderId, world.GetWorldId(), entity);
    if (handleId == 0u)
        return false;
    Engine::Renderer::ExternalProceduralMeshInfo info{};
    Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kProcgenWorldProviderId, world, entity, info);
    outPick.MeshGpuHandleId = handleId;
    outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

class ProcgenWorldsEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "procgen-worlds.editor",
            "Procgen Worlds Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::ProcgenWorld>(
            [](const InspectorContext& ctx) { BuildProcgenWorldInspector(ctx); });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        if (!world.HasComponent<Components::ProcgenWorld>(entity) ||
            !ECS::Entity(&world, entity).IsEnabled<Components::ProcgenWorld>())
            return;
        const uint64_t handleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                kProcgenWorldProviderId, world.GetWorldId(), entity);
        if (handleId != 0u)
        {
            Editor::SelectionMaskPart part{};
            part.MeshGpuHandleId = handleId;
            outParts.push_back(part);
        }
    }
};

ProcgenWorldsEditorPlugin& GetEditorPlugin()
{
    static ProcgenWorldsEditorPlugin plugin;
    return plugin;
}

struct ProcgenWorldsEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    ProcgenWorldsEditorRegistrar()
    {
        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ProcgenWorld>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Procedural World";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "procgen-worlds-inspector-icon";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::ProcgenWorld>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::ProcgenWorld&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {ProcgenWorldsPanel::kAssetSourceAlias, ProcgenWorldsPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = ProcgenWorldsPanel::kPanelId;
        panel.Title = "Procgen Worlds";
        panel.TabIconClass = ProcgenWorldsPanel::kTabIconClass;
        panel.AssetSourceAlias = ProcgenWorldsPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = ProcgenWorldsPanel::kLayoutAssetPath;
        panel.StyleAssetPath = ProcgenWorldsPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeProcgenWorldsPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Procgen Worlds",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(ProcgenWorldsPanel::kPanelId); }
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetEditorPlugin());
    }
};

ProcgenWorldsEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenWorlds
