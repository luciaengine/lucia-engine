#include "Inspectors/BuiltInInspectorRegistration.h"

#include "Components/Animation/AnimatedSprite2D.h"
#include "Components/GameplayTags.h"
#include "Components/Navigation/NavigationSource.h"
#include "Components/Rendering/DDGIVolume.h"
#include "Components/Rendering/DecalProjector.h"
#include "Components/SpatialGridMover.h"
#include "Components/Terrain/GroundStreamingSource.h"
#include "ECS/ECS.h"
#include "Editor/Entities/EditorComponentTraits.h"

#include <array>
#include <string_view>
#include <utility>

namespace GameEngine
{

namespace
{

// The editor traits of a component that needs only names and style classes. An empty text keeps the default.
struct DataOnlyComponentTraits
{
    ECS::ComponentTypeId TypeId = 0;
    std::string_view DisplayName;
    std::string_view InspectorCategory;
    std::string_view InspectorTooltip;
    std::string_view InspectorIconClass;
    std::string_view HierarchyRowClass;
};

constexpr std::array kDataOnlyComponentTraits = {
    DataOnlyComponentTraits{
        .TypeId = ECS::GetComponentTypeId<Components::SpatialGridMover>(),
        .DisplayName = "Spatial Grid Mover",
        .InspectorCategory = "AI",
        .InspectorTooltip = "The spatial grid indexes this entity as a sphere at its position, so AI senses, "
                            "triggers and combat find it with a query.",
    },
    DataOnlyComponentTraits{
        .TypeId = ECS::GetComponentTypeId<Components::NavigationSource>(),
        .DisplayName = "Navigation Source",
        .InspectorCategory = "Navigation",
        .InspectorTooltip = "Whether the navigation bake reads the meshes of this entity and of its children that "
                            "set no policy of their own. Colliders keep their own rule.",
    },
    // The row shows the sprite glyph until its frame crop arrives (Editor/Hierarchy/SpritePreview).
    DataOnlyComponentTraits{
        .TypeId = ECS::GetComponentTypeId<Components::AnimatedSprite2D>(),
        .HierarchyRowClass = "hierarchy-entity-animated-sprite",
    },
    DataOnlyComponentTraits{
        .TypeId = ECS::GetComponentTypeId<Components::DecalProjector>(),
        .DisplayName = "Decal Projector",
        .InspectorCategory = "Rendering",
        .InspectorIconClass = "inspector-section-icon-decal-projector",
        .HierarchyRowClass = "hierarchy-entity-decal-projector",
    },
    DataOnlyComponentTraits{
        .TypeId = ECS::GetComponentTypeId<Components::GroundStreamingSource>(),
        .DisplayName = "Ground Streaming Source",
        .InspectorCategory = "Physics",
        .InspectorTooltip = "Keeps ground collision around this entity on every streamed terrain, wherever the "
                            "cameras are: for a kinematic body that casts rays for its ground, a far raycast or a "
                            "spawn point.",
    },
    // Both classes resolve to the same icon in views.css, so the inspector section and the hierarchy row agree.
    DataOnlyComponentTraits{
        .TypeId = ECS::GetComponentTypeId<Components::DDGIVolume>(),
        .DisplayName = "DDGI Volume",
        .InspectorIconClass = "inspector-section-icon-ddgi-volume",
        .HierarchyRowClass = "hierarchy-entity-ddgi-volume",
    },
};

} // namespace

void RegisterBuiltInComponentTraits()
{
    Editor::EditorComponentTraits tags;
    tags.HideInInspector = true;
    Editor::EditorComponentTraitsRegistry::Get().Register(ECS::GetComponentTypeId<Components::GameplayTags>(), std::move(tags));
    for (const DataOnlyComponentTraits& entry : kDataOnlyComponentTraits)
    {
        Editor::EditorComponentTraits traits;
        traits.DisplayName = entry.DisplayName;
        traits.InspectorCategory = entry.InspectorCategory;
        traits.InspectorTooltip = entry.InspectorTooltip;
        traits.InspectorIconClass = entry.InspectorIconClass;
        traits.HierarchyRowClass = entry.HierarchyRowClass;
        Editor::EditorComponentTraitsRegistry::Get().Register(entry.TypeId, std::move(traits));
    }
}

} // namespace GameEngine
