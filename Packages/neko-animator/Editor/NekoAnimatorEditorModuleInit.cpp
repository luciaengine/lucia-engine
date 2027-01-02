#include "NekoAnimatorComponent.h"
#include "NekoAnimatorDemoRig.h"
#include "NekoAnimatorGizmo.h"
#include "NekoAnimatorInspector.h"
#include "NekoAnimatorPanel.h"

#include "Components/HierarchyQueries.h"
#include "ECS/ECS.h"
#include "ECS/World.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "SceneView/ComponentGizmoRegistry.h"
#include "Types/ScopedSubscription.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstdint>
#include <functional>
#include <memory>

namespace GameEngine::NekoAnimator
{
namespace
{

constexpr std::uint32_t kCreateNekoAnimatorRigCommand = 0x51A10001u;
constexpr const char* kNekoHierarchyIconPath = "neko-animator:Editor/Icons/neko-animator.svg";

std::unique_ptr<UIElement> MakeNekoAnimatorPanel()
{
    return std::make_unique<NekoAnimatorPanel>();
}

class CreateNekoAnimatorRigCommand final : public Editor::IEditorCommand
{
  public:
    CreateNekoAnimatorRigCommand(ECS::World* world,
                                 ECS::EntityHandle parent,
                                 Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create Neko Animator Rig"; }

    void Do() override
    {
        if (!m_World)
            return;
        const NekoDemoSpawnReport report = SpawnNekoDemoEntity(*m_World, {}, Components::NekoAnimator{}, m_Parent);
        m_Created = report.RootEntity;
        if (!m_Created.IsValid())
            return;
        if (m_NotifyEntityCreated)
            m_NotifyEntityCreated(m_Created);
        if (m_NotifyWorldStructureChanged)
            m_NotifyWorldStructureChanged();
        if (m_SelectEntity)
            m_SelectEntity(m_Created);
    }

    void Undo() override
    {
        if (!m_World || !m_Created.IsValid() || !m_World->IsValid(m_Created))
            return;
        Components::DestroySubtree(*m_World, m_Created);
        m_Created = {};
        if (m_NotifyWorldStructureChanged)
            m_NotifyWorldStructureChanged();
    }

  private:
    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Parent{};
    ECS::EntityHandle m_Created{};
    std::function<void(ECS::EntityHandle)> m_SelectEntity;
    std::function<void(ECS::EntityHandle)> m_NotifyEntityCreated;
    std::function<void()> m_NotifyWorldStructureChanged;
};

class NekoAnimatorEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.neko-animator.editor",
            "Neko Animator Editor",
            "0.3.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::NekoAnimator>(
            [](const InspectorContext& ctx) { BuildNekoAnimatorInspector(ctx); });
    }

    void OnEditorShutdown() override
    {
        Editor::SceneTools::ComponentGizmoRegistry::Get().Unregister(
            ECS::GetComponentTypeId<Components::NekoAnimator>());
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Animation/Neko Animator Rig",
                        kCreateNekoAnimatorRigCommand,
                        MenuItemFlag_None,
                        -81,
                        kNekoHierarchyIconPath);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateNekoAnimatorRigCommand || !context.World)
            return false;

        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateNekoAnimatorRigCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }
};

NekoAnimatorEditorPlugin& GetPlugin()
{
    static NekoAnimatorEditorPlugin plugin;
    return plugin;
}

struct NekoAnimatorEditorModuleRegistrar
{
    ScopedSubscription MenuSubscription;

    NekoAnimatorEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {NekoAnimatorPanel::kAssetSourceAlias, NekoAnimatorPanel::kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::NekoAnimator>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Neko Animator";
        traits.InspectorCategory = "Animation";
        traits.InspectorIconClass = "neko-animator-inspector-icon";
        traits.InspectorTooltip =
            "Multi-keyframe pose timeline, analytical 2-bone limb IK, world-space spatial pinning, "
            "per-bone joint limits, hand shapes, springs, helper bones, and clip action tools.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::EditorComponentTraits bridgeTraits;
        bridgeTraits.DisplayName = "Neko Animator Runtime Bridge";
        bridgeTraits.HideInInspector = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::NekoAnimatorRuntimeBridge>(), std::move(bridgeTraits));

        Editor::SceneTools::ComponentGizmoRegistry::Get().Register(typeId, &DrawNekoAnimatorGizmo);

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = NekoAnimatorPanel::kPanelId;
        panel.Title = "Neko Animator";
        panel.TabIconClass = NekoAnimatorPanel::kTabIconClass;
        panel.AssetSourceAlias = NekoAnimatorPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = NekoAnimatorPanel::kLayoutAssetPath;
        panel.StyleAssetPath = NekoAnimatorPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeNekoAnimatorPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Animation/Neko Animator",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(NekoAnimatorPanel::kPanelId); },
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

NekoAnimatorEditorModuleRegistrar s_NekoAnimatorEditorRegistrar;

} // namespace
} // namespace GameEngine::NekoAnimator
