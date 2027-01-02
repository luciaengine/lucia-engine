#include "NedoBakerComponent.h"
#include "NedoBakerInspector.h"
#include "NedoBakerPanel.h"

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

namespace GameEngine::NedoBakerEditor
{
namespace
{

constexpr std::uint32_t kCreateNedoBakerCommand = 0x51A10008u;
constexpr const char* kNedoBakerIconPath = "nedo-baker:Icons/nedo-baker.svg";

std::unique_ptr<UIElement> MakeNedoBakerPanel()
{
    return std::make_unique<NedoBakerPanel>();
}

class CreateNedoBakerCommand final : public Editor::IEditorCommand
{
  public:
    CreateNedoBakerCommand(ECS::World* world,
                           ECS::EntityHandle parent,
                           Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create NeDO Cloth Baker"; }
    std::string GetDescription() const override { return "Create NeDO Cloth Baker"; }

    void Do() override
    {
        if (!m_World)
            return;
        m_Created = m_World->CreateEntity();
        Components::Name name{};
        std::strncpy(name.value, "NeDO Cloth Baker", sizeof(name.value) - 1u);
        m_World->AddComponentImmediate(m_Created, name);
        m_World->AddComponentImmediate(m_Created, Components::Transform{});
        if (m_Parent.IsValid() && m_World->IsValid(m_Parent))
            m_World->AddComponentImmediate(m_Created, Components::Parent{m_Parent});
        m_World->AddComponentImmediate(m_Created, Components::NedoBaker{});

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

class NedoBakerEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDesc{
            "com.lucia.nedo-baker.editor",
            "NeDO Cloth Baker Editor",
            "0.7.1",
            true};
        return kDesc;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::NedoBaker>(
            [](const InspectorContext& ctx) { BuildNedoBakerInspector(ctx); });
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Physics/NeDO Cloth Baker",
                        kCreateNedoBakerCommand,
                        MenuItemFlag_None,
                        -72,
                        kNedoBakerIconPath);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateNedoBakerCommand || !context.World)
            return false;

        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateNedoBakerCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }
};

NedoBakerEditorPlugin& GetPlugin()
{
    static NedoBakerEditorPlugin plugin;
    return plugin;
}

struct NedoBakerEditorModuleRegistrar
{
    ScopedSubscription MenuSubscription;

    NedoBakerEditorModuleRegistrar()
    {
        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::NedoBaker>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "NeDO Cloth Baker";
        traits.InspectorCategory = "Physics";
        traits.InspectorTooltip =
            "Standalone WebGPU neural cloth baker using 44 WGSL compute shaders, Metal FP16 acceleration, "
            "Apache-2.0 checkpoints (05 / 08), analysis, compare, and OBJ / PC2 / rollout export.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = NedoBakerPanel::kPanelId;
        panel.Title = "NeDO Cloth Baker";
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeNedoBakerPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Physics/NeDO Cloth Baker",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(NedoBakerPanel::kPanelId); },
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

NedoBakerEditorModuleRegistrar s_NedoBakerEditorRegistrar;

} // namespace
} // namespace GameEngine::NedoBakerEditor
