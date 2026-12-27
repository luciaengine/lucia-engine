#include "RavineComponent.h"
#include "RavineGizmo.h"
#include "RavineInspector.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "SceneView/ComponentGizmoRegistry.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstring>
#include <memory>

namespace GameEngine::RavineEditor
{
namespace
{

constexpr uint32_t kCreateRavineGorgeCommand = 0x6301u;
constexpr const char* kRavineIconPath = "ravine:Icons/ravine-gorge.svg";

class CreateRavineGorgeCommand final : public Editor::IEditorCommand
{
public:
    CreateRavineGorgeCommand(ECS::World* world,
                             ECS::EntityHandle parent,
                             Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create Ravine Gorge"; }

    void Do() override
    {
        if (!m_World)
            return;
        m_Created = m_World->CreateEntity();
        Components::Name name{};
        std::strncpy(name.value, "Ravine Gorge", sizeof(name.value) - 1u);
        m_World->AddComponent<Components::Name>(m_Created, name);

        const Components::Transform xf = Components::Transform::FromTRS(
            Mathematics::WorldPosition{},
            Mathematics::Quaternion::Identity(),
            Mathematics::Vector3{1.0f, 1.0f, 1.0f});
        m_World->AddComponent<Components::Transform>(m_Created, xf);

        if (m_Parent.IsValid() && m_World->IsValid(m_Parent))
            m_World->AddComponent<Components::Parent>(m_Created, Components::Parent{m_Parent});

        m_World->AddComponent<Components::RavineGorge>(m_Created, Components::RavineGorge{});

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

class RavineEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.ravine.editor",
            "Ravine Procedural Gorge Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::RavineGorge>(
            [](const InspectorContext& ctx) { BuildRavineInspector(ctx); });
    }

    void OnEditorShutdown() override
    {
        Editor::SceneTools::ComponentGizmoRegistry::Get().Unregister(
            ECS::GetComponentTypeId<Components::RavineGorge>());
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Ravine Gorge",
                        kCreateRavineGorgeCommand,
                        MenuItemFlag_None,
                        -83,
                        kRavineIconPath);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateRavineGorgeCommand || !context.World)
            return false;

        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateRavineGorgeCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }
};

RavineEditorPlugin& GetPlugin()
{
    static RavineEditorPlugin plugin;
    return plugin;
}

struct RavineEditorRegistrar
{
    RavineEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {"ravine", "UI/RavineChrome.css"});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::RavineGorge>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Ravine Gorge";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "ravine-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-ravine";
        traits.InspectorTooltip =
            "Standalone procedural rainforest gorge, waterfall, and 3D plunge-pool simulation running on native wgpu.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::EditorComponentTraits statusTraits;
        statusTraits.DisplayName = "Ravine Gorge Status";
        statusTraits.HideInInspector = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::RavineGorgeStatus>(), std::move(statusTraits));

        Editor::SceneTools::ComponentGizmoRegistry::Get().Register(typeId, &DrawRavineGorgeGizmo);
        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

RavineEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::RavineEditor
