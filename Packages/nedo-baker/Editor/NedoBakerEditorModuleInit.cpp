#include "NedoBakerComponent.h"
#include "NedoBakerExtractionSystem.h"
#include "NedoBakerInspector.h"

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
#include "PluginAPI/EnginePlugin.h"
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

bool ResolvePick(ECS::World& world, ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    if (!world.HasComponent<Components::NedoBaker>(entity) ||
        !ECS::Entity(&world, entity).IsEnabled<Components::NedoBaker>())
        return false;
    const uint64_t handleId =
        Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
            NedoBaker::kNedoBakerProviderId, world.GetWorldId(), entity);
    if (handleId == 0u)
        return false;
    Engine::Renderer::ExternalProceduralMeshInfo info{};
    Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        NedoBaker::kNedoBakerProviderId, world, entity, info);
    outPick.MeshGpuHandleId = handleId;
    outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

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

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        if (!world.HasComponent<Components::NedoBaker>(entity) ||
            !ECS::Entity(&world, entity).IsEnabled<Components::NedoBaker>())
            return;
        const uint64_t handleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                NedoBaker::kNedoBakerProviderId, world.GetWorldId(), entity);
        if (handleId != 0u)
        {
            Editor::SelectionMaskPart part{};
            part.MeshGpuHandleId = handleId;
            outParts.push_back(part);
        }
    }
};

NedoBakerEditorPlugin& GetPlugin()
{
    static NedoBakerEditorPlugin plugin;
    return plugin;
}

struct NedoBakerEditorModuleRegistrar
{
    NedoBakerEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {"nedo-baker", "UI/NedoBakerChrome.css"});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::NedoBaker>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "NeDO Cloth Baker";
        traits.InspectorCategory = "Physics";
        traits.InspectorIconClass = "nedo-baker-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-nedo-baker";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        traits.InspectorTooltip =
            "WebGPU neural cloth baker using 44 WGSL compute shaders, Metal FP16 acceleration, "
            "Apache-2.0 checkpoints (05 / 08), analysis, compare, and OBJ / PC2 / rollout export.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::NedoBaker>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::NedoBaker&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

NedoBakerEditorModuleRegistrar s_NedoBakerEditorRegistrar;

} // namespace
} // namespace GameEngine::NedoBakerEditor
