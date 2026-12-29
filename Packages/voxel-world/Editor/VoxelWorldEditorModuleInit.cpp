#include "VoxelWorldComponent.h"
#include "VoxelWorldInspector.h"
#include "VoxelWorldPanel.h"

#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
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
#include <vector>

namespace GameEngine::VoxelWorld
{
namespace
{

std::unique_ptr<UIElement> MakeVoxelWorldPanel()
{
    return std::make_unique<VoxelWorldPanel>();
}

bool ResolveVoxelWorldPick(ECS::World& world,
                           ECS::EntityHandle entity,
                           Editor::Picking::SyntheticMeshPick& outPick)
{
    const auto* comp = world.GetComponent<Components::VoxelWorldVolume>(entity);
    if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::VoxelWorldVolume>())
        return false;

    const auto& meshService = Engine::Renderer::ProceduralMeshInstanceService::Get();
    const uint64_t meshHandleId = meshService.GetMeshGpuHandleId(
        kVoxelWorldProviderId, world.GetWorldId(), entity);
    if (meshHandleId == 0u)
        return false;

    Engine::Renderer::ExternalProceduralMeshInfo info{};
    meshService.ResolveExternalMesh(kVoxelWorldProviderId, world, entity, info);

    outPick.MeshGpuHandleId = meshHandleId;
    outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

class VoxelWorldEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.voxel-world.editor",
            "Voxel World Editor",
            "0.2.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::VoxelWorldVolume>(
            [](const InspectorContext& ctx) {
                VoxelWorldEditor::BuildVoxelWorldVolumeInspector(ctx);
            });
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        const auto* comp = world.GetComponent<Components::VoxelWorldVolume>(entity);
        if (!comp || !ECS::Entity(&world, entity).IsEnabled<Components::VoxelWorldVolume>())
            return;

        const uint64_t meshHandleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                kVoxelWorldProviderId, world.GetWorldId(), entity);
        if (meshHandleId == 0u)
            return;

        Editor::SelectionMaskPart part{};
        part.MeshGpuHandleId = meshHandleId;
        outParts.push_back(part);
    }
};

VoxelWorldEditorPlugin& GetEditorPlugin()
{
    static VoxelWorldEditorPlugin plugin;
    return plugin;
}

struct VoxelWorldEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    VoxelWorldEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {VoxelWorldPanel::kAssetSourceAlias, VoxelWorldPanel::kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::VoxelWorldVolume>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Voxel World Volume";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "voxel-world-inspector-icon";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolveVoxelWorldPick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::VoxelWorldVolume>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::VoxelWorldVolume&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolveVoxelWorldPick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = VoxelWorldPanel::kPanelId;
        panel.Title = "Voxel World";
        panel.TabIconClass = VoxelWorldPanel::kTabIconClass;
        panel.AssetSourceAlias = VoxelWorldPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = VoxelWorldPanel::kLayoutAssetPath;
        panel.StyleAssetPath = VoxelWorldPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeVoxelWorldPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Voxel World",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(VoxelWorldPanel::kPanelId); }
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetEditorPlugin());
    }
};

VoxelWorldEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::VoxelWorld
