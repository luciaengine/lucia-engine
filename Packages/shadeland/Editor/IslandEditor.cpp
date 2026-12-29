#include "IslandTools.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "Components/Rendering/PostProcessEffects/ComicOutlineEffect.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "SceneView/SceneViewToolStripRegistry.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstring>
#include <memory>

namespace GameEngine::Shadeland
{
namespace
{

constexpr uint32_t kCreateShadelandIslandCommand = 0x6205u;


class CreateShadelandIslandCommand final : public Editor::IEditorCommand
{
public:
    CreateShadelandIslandCommand(ECS::World* world,
                                 ECS::EntityHandle parent,
                                 Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create Procedural Island"; }

    void Do() override
    {
        if (!m_World)
            return;
        m_Created = m_World->CreateEntity();
        Components::Name name{};
        std::strncpy(name.value, "Procedural Island", sizeof(name.value) - 1u);
        m_World->AddComponentImmediate<Components::Name>(m_Created, name);

        const Components::Transform xf = Components::Transform::FromTRS(
            Mathematics::WorldPosition{},
            Mathematics::Quaternion::Identity(),
            Mathematics::Vector3{1.0f, 1.0f, 1.0f});
        m_World->AddComponentImmediate<Components::Transform>(m_Created, xf);

        if (m_Parent.IsValid() && m_World->IsValid(m_Parent))
            m_World->AddComponentImmediate<Components::Parent>(m_Created, Components::Parent{m_Parent});

        Components::ShadelandIsland terrain{};
        terrain.Layout = 1;
        m_World->AddComponentImmediate(m_Created, terrain);

        const auto child = [&](const char* label) {
            const auto entity = m_World->CreateEntity();
            Components::Name childName{};
            std::strncpy(childName.value, label, sizeof(childName.value) - 1u);
            m_World->AddComponentImmediate(entity, childName);
            m_World->AddComponentImmediate(entity, xf);
            m_World->AddComponentImmediate(entity, Components::Parent{m_Created});
            return entity;
        };
        m_Children = {child("Stylised Ocean"), child("Sky"), child("Post Process Volume")};
        m_World->AddComponentImmediate(m_Children[0], Components::ShadelandOcean{});
        m_World->AddComponentImmediate(m_Children[1], Components::ShadelandSky{});
        m_World->AddComponentImmediate(m_Children[2], Components::PostProcessVolume{});
        Components::ComicOutlineEffect comic{};
        Components::ApplyComicOutlinePreset(comic, Components::ComicOutlinePreset::Shadeland);
        m_World->AddComponentImmediate(m_Children[2], comic);

        if (m_NotifyEntityCreated)
        {
            m_NotifyEntityCreated(m_Created);
            for (const auto entity : m_Children)
                m_NotifyEntityCreated(entity);
        }
        if (m_NotifyWorldStructureChanged)
            m_NotifyWorldStructureChanged();
        if (m_SelectEntity)
            m_SelectEntity(m_Created);
    }

    void Undo() override
    {
        if (!m_World || !m_Created.IsValid() || !m_World->IsValid(m_Created))
            return;
        for (const auto entity : m_Children)
            if (m_World->IsValid(entity))
                m_World->DestroyEntity(entity);
        m_Children = {};
        m_World->DestroyEntity(m_Created);
        m_Created = {};
        if (m_NotifyWorldStructureChanged)
            m_NotifyWorldStructureChanged();
    }

private:
    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Parent{};
    ECS::EntityHandle m_Created{};
    std::array<ECS::EntityHandle, 3> m_Children{};
    std::function<void(ECS::EntityHandle)> m_SelectEntity;
    std::function<void(ECS::EntityHandle)> m_NotifyEntityCreated;
    std::function<void()> m_NotifyWorldStructureChanged;
};

class ShadelandEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.shadeland.editor",
            "Shadeland Island Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::ShadelandOcean>(BuildOceanInspector);
        InspectorRegistry::Get().RegisterComponentInspector<Components::ShadelandSky>(BuildSkyInspector);
        InspectorRegistry::Get().RegisterComponentInspector<Components::ShadelandIsland>(
            [](const InspectorContext& ctx) { BuildInspector(ctx); });
    }

    void OnEditorShutdown() override
    {
        Editor::SceneViewToolStripRegistry::Get().Unregister(kToolId);
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Procedural Island",
                        kCreateShadelandIslandCommand,
                        MenuItemFlag_None,
                        -84,
                        kIcon);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateShadelandIslandCommand || !context.World)
            return false;

        // The ocean and sky span the scene. Select the existing environment on a repeated Create.
        ECS::EntityHandle existing{};
        context.World->Query<ECS::Read<Components::ShadelandIsland>>().Each(
            [&](ECS::EntityHandle entity, const Components::ShadelandIsland&) { existing = entity; });
        if (existing.IsValid())
        {
            if (context.SelectEntity)
                context.SelectEntity(existing);
            return true;
        }
        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateShadelandIslandCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }
};

ShadelandEditorPlugin& GetPlugin()
{
    static ShadelandEditorPlugin plugin;
    return plugin;
}

struct ShadelandEditorRegistrar
{
    ShadelandEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {"shadeland", "UI/Island.css"});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ShadelandIsland>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Shadeland Terrain";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "shadeland-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-shadeland";
        traits.InspectorTooltip =
            "Right-click the island brush in Scene View to sculpt, paint or place objects.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        const auto registerPart = [](ECS::ComponentTypeId id, const char* label, const char* icon) {
            Editor::EditorComponentTraits part;
            part.DisplayName = label;
            part.EnableToggleTooltip = std::string("Show or hide ") + label + " on this island.";
            part.InspectorCategory = "Environment";
            part.InspectorIconClass = std::string("inspector-section-icon-") + icon;
            part.HierarchyRowClass = std::string("hierarchy-entity-") + icon;
            Editor::EditorComponentTraitsRegistry::Get().Register(id, std::move(part));
        };
        registerPart(ECS::GetComponentTypeId<Components::ShadelandOcean>(), "Stylised Ocean", "ocean");
        registerPart(ECS::GetComponentTypeId<Components::ShadelandSky>(), "Shadeland Sky", "sky");
        RegisterTools();
        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

ShadelandEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::Shadeland
