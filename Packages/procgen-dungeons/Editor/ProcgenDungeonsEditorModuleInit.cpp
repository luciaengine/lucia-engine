#include "ProcgenDungeonComponent.h"
#include "ProcgenDungeonInspector.h"
#include "ProcgenDungeonMeshBuilder.h"
#include "ProcgenDungeonsPanel.h"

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

namespace GameEngine::ProcgenDungeons
{
namespace
{

std::unique_ptr<UIElement> MakeProcgenDungeonsPanel()
{
    return std::make_unique<ProcgenDungeonsPanel>();
}

bool ResolvePick(ECS::World& world, ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    if (!world.HasComponent<Components::ProcgenDungeon>(entity) ||
        !ECS::Entity(&world, entity).IsEnabled<Components::ProcgenDungeon>())
        return false;
    const uint64_t handleId =
        Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
            kProcgenDungeonProviderId, world.GetWorldId(), entity);
    if (handleId == 0u)
        return false;
    Engine::Renderer::ExternalProceduralMeshInfo info{};
    Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kProcgenDungeonProviderId, world, entity, info);
    outPick.MeshGpuHandleId = handleId;
    outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

class ProcgenDungeonsEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "procgen-dungeons.editor",
            "Procgen Dungeons Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::ProcgenDungeon>(
            [](const InspectorContext& ctx) { BuildProcgenDungeonInspector(ctx); });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        if (!world.HasComponent<Components::ProcgenDungeon>(entity) ||
            !ECS::Entity(&world, entity).IsEnabled<Components::ProcgenDungeon>())
            return;
        const uint64_t handleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                kProcgenDungeonProviderId, world.GetWorldId(), entity);
        if (handleId != 0u)
        {
            Editor::SelectionMaskPart part{};
            part.MeshGpuHandleId = handleId;
            outParts.push_back(part);
        }
    }
};

ProcgenDungeonsEditorPlugin& GetEditorPlugin()
{
    static ProcgenDungeonsEditorPlugin plugin;
    return plugin;
}

struct ProcgenDungeonsEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    ProcgenDungeonsEditorRegistrar()
    {
        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ProcgenDungeon>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Procedural Dungeon";
        traits.InspectorCategory = "Procedural";
        traits.InspectorIconClass = "procgen-dungeons-inspector-icon";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::ProcgenDungeon>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::ProcgenDungeon&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {ProcgenDungeonsPanel::kAssetSourceAlias, ProcgenDungeonsPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = ProcgenDungeonsPanel::kPanelId;
        panel.Title = "Procgen Dungeons";
        panel.TabIconClass = ProcgenDungeonsPanel::kTabIconClass;
        panel.AssetSourceAlias = ProcgenDungeonsPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = ProcgenDungeonsPanel::kLayoutAssetPath;
        panel.StyleAssetPath = ProcgenDungeonsPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeProcgenDungeonsPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Procgen Dungeons",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(ProcgenDungeonsPanel::kPanelId); }
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetEditorPlugin());
    }
};

ProcgenDungeonsEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenDungeons
