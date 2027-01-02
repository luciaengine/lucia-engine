#include "AjianMotionComponent.h"
#include "AjianMotionDemoRig.h"
#include "AjianMotionGizmo.h"
#include "AjianMotionInspector.h"
#include "AjianMotionPanel.h"
#include "AjianMotionVirtualLibrary.h"

#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"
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
#include <string>

namespace GameEngine::AjianMotion
{
namespace
{

constexpr std::uint32_t kCreateAjianMotionRigCommand = 0x51A10002u;
constexpr const char* kAjianMotionIconPath = "ajian-motion:Editor/Icons/ajian-motion.svg";

std::shared_ptr<AjianMotionVirtualLibrary> s_AjianMotionLibrary;

std::unique_ptr<UIElement> MakeAjianMotionPanel()
{
    return std::make_unique<AjianMotionPanel>();
}

class CreateAjianMotionRigCommand final : public Editor::IEditorCommand
{
  public:
    CreateAjianMotionRigCommand(ECS::World* world,
                                ECS::EntityHandle parent,
                                Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create Ajian Motion Rig"; }
    std::string GetDescription() const override { return "Create Ajian Motion Rig"; }

    void Do() override
    {
        if (!m_World)
            return;

        const Components::Transform xf = Components::Transform::FromTRS(
            Mathematics::WorldPosition{},
            Mathematics::Quaternion::Identity(),
            Mathematics::Vector3{1.0f, 1.0f, 1.0f});
        const AjianDemoSpawnReport report = SpawnAjianDemoEntity(*m_World, xf, Components::AjianMotion{});
        if (report.RootEntity.IsValid() && m_World->IsValid(report.RootEntity))
        {
            m_Created = report.RootEntity;
            if (m_Parent.IsValid() && m_World->IsValid(m_Parent))
                m_World->AddComponentImmediate(m_Created, Components::Parent{m_Parent});
        }
        else
        {
            m_Created = m_World->CreateEntity();
            m_World->AddComponentImmediate(m_Created, Components::MakeName("Ajian Motion Rig"));
            m_World->AddComponentImmediate(m_Created, xf);
            if (m_Parent.IsValid() && m_World->IsValid(m_Parent))
                m_World->AddComponentImmediate(m_Created, Components::Parent{m_Parent});
            m_World->AddComponentImmediate(m_Created, Components::AjianMotion{});
        }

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

class AjianMotionEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.ajian-motion.editor",
            "Ajian Motion Editor",
            "0.3.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::AjianMotion>(
            [](const InspectorContext& ctx) { BuildAjianMotionInspector(ctx); });
    }

    void OnEditorShutdown() override
    {
        if (s_AjianMotionLibrary)
        {
            Editor::EditorAssetsVirtualLibraryRegistry::Get().UnregisterLibrary(
                AjianMotionVirtualLibrary::kLibraryId);
            s_AjianMotionLibrary->Shutdown();
            s_AjianMotionLibrary.reset();
        }
        Editor::SceneTools::ComponentGizmoRegistry::Get().Unregister(
            ECS::GetComponentTypeId<Components::AjianMotion>());
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Animation/Ajian Motion Rig",
                        kCreateAjianMotionRigCommand,
                        MenuItemFlag_None,
                        -80,
                        kAjianMotionIconPath);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateAjianMotionRigCommand || !context.World)
            return false;

        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateAjianMotionRigCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }
};

AjianMotionEditorPlugin& GetPlugin()
{
    static AjianMotionEditorPlugin plugin;
    return plugin;
}

struct AjianMotionEditorModuleRegistrar
{
    ScopedSubscription MenuSubscription;

    AjianMotionEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {AjianMotionPanel::kAssetSourceAlias, AjianMotionPanel::kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::AjianMotion>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Ajian Motion";
        traits.InspectorCategory = "Animation";
        traits.InspectorIconClass = "ajian-motion-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-ajian-motion";
        traits.InspectorTooltip =
            "MIT character-free locomotion studio, 35 Skills65 presets, sparse 7/13/21-pose reconstruction, editable gestures, and 51-joint JSON / BVH export.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::SceneTools::ComponentGizmoRegistry::Get().Register(typeId, &DrawAjianMotionGizmo);

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = AjianMotionPanel::kPanelId;
        panel.Title = "Ajian Motion";
        panel.TabIconClass = AjianMotionPanel::kTabIconClass;
        panel.AssetSourceAlias = AjianMotionPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = AjianMotionPanel::kLayoutAssetPath;
        panel.StyleAssetPath = AjianMotionPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeAjianMotionPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Animation/Ajian Motion",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(AjianMotionPanel::kPanelId); },
        });

        s_AjianMotionLibrary = std::make_shared<AjianMotionVirtualLibrary>();
        Editor::EditorAssetsVirtualLibraryRegistry::Get().RegisterLibrary(s_AjianMotionLibrary);

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

AjianMotionEditorModuleRegistrar s_AjianMotionEditorRegistrar;

} // namespace
} // namespace GameEngine::AjianMotion
