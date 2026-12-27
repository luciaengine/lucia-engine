#include "IntertidalComponent.h"
#include "IntertidalGizmo.h"
#include "IntertidalInspector.h"
#include "IntertidalViewportTools.h"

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

namespace GameEngine::IntertidalEditor
{
namespace
{

constexpr uint32_t kCreateIntertidalWaterCommand = 0x6201u;
constexpr const char* kIntertidalIconPath = "intertidal:Icons/intertidal-water.svg";

class CreateIntertidalWaterCommand final : public Editor::IEditorCommand
{
public:
    CreateIntertidalWaterCommand(ECS::World* world,
                                 ECS::EntityHandle parent,
                                 Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create Intertidal Water"; }

    void Do() override
    {
        if (!m_World)
            return;
        m_Created = m_World->CreateEntity();
        Components::Name name{};
        std::strncpy(name.value, "Intertidal Water", sizeof(name.value) - 1u);
        m_World->AddComponent<Components::Name>(m_Created, name);

        const Components::Transform xf = Components::Transform::FromTRS(
            Mathematics::WorldPosition{},
            Mathematics::Quaternion::Identity(),
            Mathematics::Vector3{5.0f, 5.0f, 5.0f});
        m_World->AddComponent<Components::Transform>(m_Created, xf);

        if (m_Parent.IsValid() && m_World->IsValid(m_Parent))
            m_World->AddComponent<Components::Parent>(m_Created, Components::Parent{m_Parent});

        m_World->AddComponent<Components::IntertidalWater>(m_Created, Components::IntertidalWater{});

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

class IntertidalEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.intertidal.editor",
            "Intertidal Water Editor",
            "0.2.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::IntertidalWater>(
            [](const InspectorContext& ctx) { BuildIntertidalInspector(ctx); });
    }

    void OnEditorShutdown() override
    {
        UnregisterIntertidalViewportTools();
        Editor::SceneTools::ComponentGizmoRegistry::Get().Unregister(
            ECS::GetComponentTypeId<Components::IntertidalWater>());
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Environment/Intertidal Water",
                        kCreateIntertidalWaterCommand,
                        MenuItemFlag_None,
                        46,
                        kIntertidalIconPath);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateIntertidalWaterCommand || !context.World)
            return false;

        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateIntertidalWaterCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }
};

IntertidalEditorPlugin& GetPlugin()
{
    static IntertidalEditorPlugin plugin;
    return plugin;
}

struct IntertidalEditorRegistrar
{
    IntertidalEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {"intertidal", "UI/IntertidalChrome.css"});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::IntertidalWater>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Intertidal Water";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "intertidal-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-intertidal";
        traits.InspectorTooltip =
            "Standalone WebGPU breaking-wave simulation with scene-intersection SDF baking, foam, bubbles, and spray.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::SceneTools::ComponentGizmoRegistry::Get().Register(typeId, &DrawIntertidalWaterGizmo);
        RegisterIntertidalViewportTools();

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

IntertidalEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::IntertidalEditor
