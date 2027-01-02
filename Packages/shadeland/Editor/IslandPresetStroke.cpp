#include "IslandPresetStroke.h"

#include "Components/GameplayTags.h"
#include "Components/Hierarchy.h"
#include "Components/RuntimeOnlyEntity.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"
#include "InspectorRegistry.h"
#include "Scene/SceneSchemaRegistry.h"
#include "SceneView/SceneViewport/SceneViewportDropRegistry.h"
#include "Types/Types.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Shadeland
{
namespace
{
constexpr std::string_view kPaintedTag = "Shadeland.Preset";
using Commands = Editor::EditorSceneCommands;
}

std::vector<BrushPreset> LibraryPresets()
{
    std::vector<BrushPreset> presets;
    const auto library = Editor::EditorAssetsVirtualLibraryRegistry::Get().FindById("preset_library");
    if (!library)
        return presets;
    auto collectStylized = [&](auto&& self, const std::vector<Editor::VirtualLibraryFolder>& folders) -> void {
        for (const auto& node : folders)
        {
            if (node.Path == "stylized")
            {
                for (const auto& group : node.Children)
                {
                    // The aggregate and output-variant folders repeat items from the habitat folders.
                    if (group.Path == "stylized/all" || group.Path == "stylized/rocks" ||
                        group.Path == "stylized/painted" || group.Path == "stylized/pixel" ||
                        group.Path == "stylized/saved")
                        continue;
                    for (const auto& item : library->ListItems(group.Path, {}))
                        if (!item.IsFolder)
                            presets.push_back({item.VirtualUri, item.Label, group.Label});
                }
                return;
            }
            if (!node.Children.empty())
                self(self, node.Children);
        }
    };
    collectStylized(collectStylized, library->GetFolders());
    return presets;
}

void IslandPresetStroke::Begin(const InspectorContext& context, const std::string& uri)
{
    *this = {};
    if (!context.Undo)
        return;
    m_History = Commands::Get().GetEntityHistoryFactory();
    m_World = context.World->GetWorldId();
    if (uri.empty() || !m_History)
        return;
    const auto library = Editor::EditorAssetsVirtualLibraryRegistry::Get().FindByUri(uri);
    Editor::VirtualLibraryItem item;
    if (!library || !library->TryGetItem(uri, item))
        return;

    // Keep an identical recipe for the entire drag, even if a saved preset
    // changes on disk. The library's normal drop handles component creation.
    m_Request.payload = library->BuildDragPayload({uri});
    if (item.SearchTags.find("trees canopy") != std::string::npos)
        m_Spacing = 4;
    else if (item.TypeKey == "Stylized rock")
        m_Spacing = 2;
    m_Rotate = item.SearchTags.find(" saved Painted") == std::string::npos &&
               item.SearchTags.find(" saved Pixel art") == std::string::npos;
}

void IslandPresetStroke::Apply(const InspectorContext& context, const PresetDab& dab)
{
    if (!m_History || context.World->GetWorldId() != m_World || dab.Radius <= 0)
        return;
    if (dab.Erase)
        return Erase(context, dab);
    if (!m_Request.payload.TypeId)
        return;
    const auto position = Mathematics::WorldPosition::FromVector3(dab.Position);
    const auto yaw = Mathematics::Quaternion::FromAxisAngle({0, 1, 0}, m_Rotate ? dab.Yaw : 0);
    const auto transform = Components::Transform::FromTRS(position, yaw, {dab.Scale, dab.Scale, dab.Scale});
    auto& world = *context.World;
    const Editor::SceneViewportCustomDrop drop{m_Request, &world, nullptr, position};
    for (const auto entity : Editor::SceneViewportDropRegistry::Get().PerformDrop(drop))
    {
        if (!world.IsValid(entity))
            continue;
        Components::GameplayTags tags;
        tags.TryAdd(kPaintedTag);
        world.AddComponentImmediate(entity, tags);
        world.AddComponentImmediate(entity, Components::Parent{context.Entity});
        world.AddComponentImmediate(entity, transform);
        m_Created.push_back(entity);
    }
}

void IslandPresetStroke::Erase(const InspectorContext& context, const PresetDab& dab)
{
    auto& world = *context.World;
    // The scene schema has a stable name even when an automatic registrar
    // first installed this component under its qualified C++ type name.
    const auto* schema = Scene::SceneSchemaRegistry::Find("ProcThreeTree");
    if (!schema)
        return;
    std::vector<ECS::EntityHandle> remove;
    world.Query<ECS::Read<Components::Parent>, ECS::Read<Components::Transform>, ECS::Read<Components::GameplayTags>>()
        .Each([&](ECS::EntityHandle entity, const Components::Parent& parent, const Components::Transform& pose,
                  const Components::GameplayTags& tags) {
            if (parent.Entity == context.Entity && tags.Contains(kPaintedTag, true) && schema->IsPresent(world, entity) &&
                std::hypot(pose.Position.X - dab.Position.x, pose.Position.Z - dab.Position.z) <= dab.Radius)
                remove.push_back(entity);
        });
    if (remove.empty())
        return;

    // A user may have attached scenery to a painted tree. Never orphan it.
    FastHashSet<ECS::EntityIndex> parents;
    world.Query<ECS::Read<Components::Parent>>().IncludeDisabled().Each(
        [&](ECS::EntityHandle entity, const Components::Parent& parent) {
            if (!world.HasComponent<Components::RuntimeOnlyEntity>(entity))
                parents.insert(parent.Entity.Index);
        });
    std::erase_if(remove, [&](ECS::EntityHandle entity) {
        if (parents.contains(entity.Index))
            return true;
        if (!std::erase(m_Created, entity))
            return false;
        world.DestroyEntityImmediate(entity);
        return true;
    });
    if (remove.empty())
        return;
    auto command = m_History(Commands::EntityChange::Deleted, "Erase Shadeland presets", &world,
                             context.ChangeNotifications, std::move(remove));
    command->Do();
    m_Removed.push_back(std::move(command));
}

void IslandPresetStroke::Commit(const InspectorContext& context)
{
    if (!Changed() || context.World->GetWorldId() != m_World)
        return;
    for (auto& command : m_Removed)
        context.Undo->CommitAlreadyApplied(std::move(command));
    if (!m_Created.empty())
        context.Undo->CommitAlreadyApplied(m_History(Commands::EntityChange::Created, "Paint Shadeland presets",
                                                     context.World, context.ChangeNotifications, std::move(m_Created)));
    *this = {};
    Commands::Get().NotifyWorldStructureChanged(context.World);
}
}
