#include "TreadmarksComponent.h"
#include "TreadmarksInspector.h"
#include "TreadmarksPanel.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/ScopedSubscription.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>

namespace GameEngine::TreadmarksEditor
{
namespace
{

constexpr std::uint32_t kCreateTreadmarksSurfaceCommand = 0x51A10009u;
constexpr const char* kTreadmarksIconPath = "treadmarks-js:Icons/treadmarks-js.svg";

std::unique_ptr<UIElement> MakeTreadmarksPanel()
{
    return std::make_unique<TreadmarksPanel>();
}

class CreateTreadmarksSurfaceCommand final : public Editor::IEditorCommand
{
  public:
    CreateTreadmarksSurfaceCommand(ECS::World* world,
                                   ECS::EntityHandle parent,
                                   Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create Treadmarks Surface"; }
    std::string GetDescription() const override { return "Create Treadmarks Surface"; }

    void Do() override
    {
        if (!m_World)
            return;
        m_Created = m_World->CreateEntity();
        Components::Name name{};
        std::strncpy(name.value, "Treadmarks Surface", sizeof(name.value) - 1u);
        m_World->AddComponentImmediate(m_Created, name);
        m_World->AddComponentImmediate(m_Created, Components::Transform{});
        if (m_Parent.IsValid() && m_World->IsValid(m_Parent))
            m_World->AddComponentImmediate(m_Created, Components::Parent{m_Parent});
        m_World->AddComponentImmediate(m_Created, Components::TreadmarksSurface{});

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
        m_World->DestroyEntity(m_Created);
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

class TreadmarksEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDesc{
            "com.lucia.treadmarks-js.editor",
            "TreadmarksJS Editor",
            "0.1.0",
            true};
        return kDesc;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::TreadmarksSurface>(
            [](const InspectorContext& ctx) { BuildTreadmarksInspector(ctx); });
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Environment/Treadmarks Surface",
                        kCreateTreadmarksSurfaceCommand,
                        MenuItemFlag_None,
                        -71,
                        kTreadmarksIconPath);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateTreadmarksSurfaceCommand || !context.World)
            return false;

        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateTreadmarksSurfaceCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }
};

TreadmarksEditorPlugin& GetPlugin()
{
    static TreadmarksEditorPlugin plugin;
    return plugin;
}

struct TreadmarksEditorModuleRegistrar
{
    ScopedSubscription MenuSubscription;

    TreadmarksEditorModuleRegistrar()
    {
        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::TreadmarksSurface>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Treadmarks Surface";
        traits.InspectorCategory = "Environment";
        traits.InspectorTooltip =
            "Deformable footprints, tyre ruts, rubber skid marks, clay pickup & carry-out, "
            "leaf clearing, puddle ripples, ejecta plumes, and synthesized footstep audio.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = TreadmarksPanel::kPanelId;
        panel.Title = "TreadmarksJS";
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeTreadmarksPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Environment/TreadmarksJS",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(TreadmarksPanel::kPanelId); },
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

TreadmarksEditorModuleRegistrar s_TreadmarksEditorRegistrar;

} // namespace
} // namespace GameEngine::TreadmarksEditor
