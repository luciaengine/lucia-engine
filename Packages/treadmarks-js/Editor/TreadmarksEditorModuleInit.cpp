#include "TreadmarksComponent.h"
#include "TreadmarksExtractionSystem.h"
#include "TreadmarksInspector.h"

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

namespace GameEngine::TreadmarksEditor
{
namespace
{

constexpr std::uint32_t kCreateTreadmarksSurfaceCommand = 0x51A10009u;
constexpr const char* kTreadmarksIconPath = "treadmarks-js:Icons/treadmarks-js.svg";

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

bool ResolvePick(ECS::World& world, ECS::EntityHandle entity,
                 Editor::Picking::SyntheticMeshPick& outPick)
{
    if (!world.HasComponent<Components::TreadmarksSurface>(entity) ||
        !ECS::Entity(&world, entity).IsEnabled<Components::TreadmarksSurface>())
        return false;
    const uint64_t handleId =
        Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
            Treadmarks::kTreadmarksProviderId, world.GetWorldId(), entity);
    if (handleId == 0u)
        return false;
    Engine::Renderer::ExternalProceduralMeshInfo info{};
    Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        Treadmarks::kTreadmarksProviderId, world, entity, info);
    outPick.MeshGpuHandleId = handleId;
    outPick.ModelAssetGuid = info.MeshGuid;
    outPick.RenderLayers = Rendering::RenderLayerMask::Default();
    return true;
}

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

    bool ContributesSelectionMask() const override { return true; }

    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override
    {
        if (!world.HasComponent<Components::TreadmarksSurface>(entity) ||
            !ECS::Entity(&world, entity).IsEnabled<Components::TreadmarksSurface>())
            return;
        const uint64_t handleId =
            Engine::Renderer::ProceduralMeshInstanceService::Get().GetMeshGpuHandleId(
                Treadmarks::kTreadmarksProviderId, world.GetWorldId(), entity);
        if (handleId != 0u)
        {
            Editor::SelectionMaskPart part{};
            part.MeshGpuHandleId = handleId;
            outParts.push_back(part);
        }
    }
};

TreadmarksEditorPlugin& GetPlugin()
{
    static TreadmarksEditorPlugin plugin;
    return plugin;
}

struct TreadmarksEditorModuleRegistrar
{
    TreadmarksEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {"treadmarks-js", "UI/TreadmarksJsChrome.css"});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::TreadmarksSurface>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Treadmarks Surface";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "treadmarks-js-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-treadmarks-js";
        traits.IsPickInstanceRoot = true;
        traits.GizmoPivotAtEntityOrigin = true;
        traits.InspectorTooltip =
            "Deformable footprints, tyre ruts, rubber skid marks, clay pickup & carry-out, "
            "leaf clearing, puddle ripples, ejecta plumes, and synthesized footstep audio.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::Picking::EditorPickProvider pickProvider;
        pickProvider.Resolve = &ResolvePick;
        pickProvider.Enumerate = [](ECS::World& world,
                                    const std::function<void(ECS::EntityHandle,
                                                             const Editor::Picking::SyntheticMeshPick&)>& emit) {
            world.Query<ECS::Read<Components::TreadmarksSurface>>().Each(
                [&world, &emit](ECS::EntityHandle entity, const Components::TreadmarksSurface&) {
                    Editor::Picking::SyntheticMeshPick pick;
                    if (ResolvePick(world, entity, pick))
                        emit(entity, pick);
                });
        };
        Editor::Picking::EditorPickProviderRegistry::Get().Register(typeId, std::move(pickProvider));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

TreadmarksEditorModuleRegistrar s_TreadmarksEditorRegistrar;

} // namespace
} // namespace GameEngine::TreadmarksEditor
