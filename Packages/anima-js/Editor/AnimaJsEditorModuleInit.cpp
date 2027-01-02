#include "AnimaJsComponent.h"
#include "AnimaJsInspector.h"
#include "AnimaJsMeshBuilder.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "InspectorRegistry.h"
#include "Picking/EditorPickProviders.h"
#include "Platform/ContextMenu.h"
#include "PluginAPI/EnginePlugin.h"
#include "UI/EditorIcons.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstring>
#include <memory>

namespace GameEngine::AnimaJs
{
namespace
{

constexpr uint32_t kCreateAnimaCreatureCommand = 0x51A10006u;

class CreateAnimaCreatureCommand final : public Editor::IEditorCommand
{
public:
    CreateAnimaCreatureCommand(ECS::World* world,
                               ECS::EntityHandle parent,
                               Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create Anima Creature"; }

    void Do() override
    {
        if (!m_World)
            return;
        m_Created = m_World->CreateEntity();
        Components::Name name{};
        std::strncpy(name.value, "Anima Creature", sizeof(name.value) - 1u);
        m_World->AddComponent<Components::Name>(m_Created, name);

        const Components::Transform xf = Components::Transform::FromTRS(
            Mathematics::WorldPosition{},
            Mathematics::Quaternion::Identity(),
            Mathematics::Vector3{1.0f, 1.0f, 1.0f});
        m_World->AddComponent<Components::Transform>(m_Created, xf);

        if (m_Parent.IsValid() && m_World->IsValid(m_Parent))
            m_World->AddComponent<Components::Parent>(m_Created, Components::Parent{m_Parent});

        m_World->AddComponent<Components::AnimaCreature>(m_Created, Components::AnimaCreature{});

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

bool ResolvePick(ECS::World& world, ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    if (!world.HasComponent<Components::AnimaCreature>(entity) ||
        !ECS::Entity(&world, entity).IsEnabled<Components::AnimaCreature>())
        return false;
    const uint64_t handleId =
        Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
            kAnimaJsProviderId, world.GetWorldId(), entity);
    if (handleId == 0u)
        return false;
    Engine::Renderer::ExternalProceduralMeshInfo info{};
    Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kAnimaJsProviderId, world, entity, info);
    outPick.MeshGpuHandleId = handleId;
    outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

class AnimaJsEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "anima-js.editor",
            "AnimaJS Wildlife Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::AnimaCreature>(
            [](const InspectorContext& ctx) { BuildAnimaCreatureInspector(ctx); });
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Anima Creature",
                        kCreateAnimaCreatureCommand,
                        MenuItemFlag_None,
                        -76,
                        "anima-js:Icons/anima-creature.svg");
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateAnimaCreatureCommand || !context.World)
            return false;

        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateAnimaCreatureCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        if (!world.HasComponent<Components::AnimaCreature>(entity) ||
            !ECS::Entity(&world, entity).IsEnabled<Components::AnimaCreature>())
            return;
        const uint64_t handleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                kAnimaJsProviderId, world.GetWorldId(), entity);
        if (handleId != 0u)
        {
            Editor::SelectionMaskPart part{};
            part.MeshGpuHandleId = handleId;
            outParts.push_back(part);
        }
    }
};

AnimaJsEditorPlugin& GetEditorPlugin()
{
    static AnimaJsEditorPlugin plugin;
    return plugin;
}

struct AnimaJsEditorRegistrar
{
    AnimaJsEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {"anima-js", "UI/AnimaJsChrome.css"});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::AnimaCreature>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Anima Creature";
        traits.InspectorCategory = "Procedural";
        traits.InspectorIconClass = "anima-js-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-anima-js";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::AnimaCreature>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::AnimaCreature&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetEditorPlugin());
    }
};

AnimaJsEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::AnimaJs
