#include "KimodoDemoSpawner.h"
#include "KimodoMotionComponent.h"
#include "KimodoMotionGizmo.h"
#include "KimodoMotionInspector.h"
#include "KimodoMotionPanel.h"

#include "Components/HierarchyQueries.h"
#include "ECS/ECS.h"
#include "ECS/World.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "Mathematics/Vector3.h"
#include "PluginAPI/EnginePlugin.h"
#include "SceneView/ComponentGizmoRegistry.h"
#include "Types/ScopedSubscription.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstdint>
#include <functional>
#include <memory>

namespace GameEngine::KimodoMotion
{
namespace
{

constexpr uint32_t kCreateKimodoMotionHumanoidCommand = 0x51A10004u;
constexpr int kCreateKimodoMotionMenuPriority = -78;
constexpr const char* kKimodoMotionIconPath = "kimodo-motion:Editor/Icons/kimodo-motion.svg";

class CreateKimodoMotionHumanoidCommand final : public Editor::IEditorCommand
{
  public:
    CreateKimodoMotionHumanoidCommand(ECS::World* world,
                                      ECS::EntityHandle parent,
                                      Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create Kimodo Motion Humanoid"; }
    std::string GetDescription() const override { return GetName(); }

    void Do() override
    {
        if (!m_World)
            return;
        const KimodoSpawnReport report = SpawnKimodoDemoHumanoid(
            *m_World,
            Mathematics::Vector3(0.0f, 0.0f, 0.0f),
            KimodoSkeletonKind::Soma,
            /*core30Only=*/true,
            "walk forward smoothly",
            m_Parent,
            /*notifyAndSelect=*/false);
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

std::unique_ptr<UIElement> MakeKimodoMotionPanel()
{
    return std::make_unique<KimodoMotionPanel>();
}

class KimodoMotionEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.kimodo-motion.editor",
            "Kimodo Motion Editor",
            "0.1.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::KimodoMotion>(
            [](const InspectorContext& ctx) { BuildKimodoMotionInspector(ctx); });
    }

    void OnEditorShutdown() override
    {
        Editor::SceneTools::ComponentGizmoRegistry::Get().Unregister(
            ECS::GetComponentTypeId<Components::KimodoMotion>());
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Animation/Kimodo Motion Humanoid",
                        kCreateKimodoMotionHumanoidCommand,
                        MenuItemFlag_None,
                        kCreateKimodoMotionMenuPriority,
                        kKimodoMotionIconPath);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateKimodoMotionHumanoidCommand || !context.World)
            return false;

        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateKimodoMotionHumanoidCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }
};

KimodoMotionEditorPlugin& GetPlugin()
{
    static KimodoMotionEditorPlugin plugin;
    return plugin;
}

struct KimodoMotionEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    KimodoMotionEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {KimodoMotionPanel::kAssetSourceAlias, KimodoMotionPanel::kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::KimodoMotion>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Kimodo Motion";
        traits.InspectorCategory = "Animation";
        traits.InspectorIconClass = "kimodo-motion-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-kimodo-motion";
        traits.InspectorTooltip =
            "Two-stage clean-room kinematic motion synthesis for SOMA (77/30-joint) and G1 (34-joint) skeletons.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = KimodoMotionPanel::kPanelId;
        panel.Title = "Kimodo Motion";
        panel.TabIconClass = KimodoMotionPanel::kTabIconClass;
        panel.AssetSourceAlias = KimodoMotionPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = KimodoMotionPanel::kLayoutAssetPath;
        panel.StyleAssetPath = KimodoMotionPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeKimodoMotionPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Animation/Kimodo Motion",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(KimodoMotionPanel::kPanelId); }
        });

        Editor::SceneTools::ComponentGizmoRegistry::Get().Register(typeId, &DrawKimodoMotionGizmo);
        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

KimodoMotionEditorRegistrar s_KimodoMotionEditorRegistrar;

} // namespace
} // namespace GameEngine::KimodoMotion
