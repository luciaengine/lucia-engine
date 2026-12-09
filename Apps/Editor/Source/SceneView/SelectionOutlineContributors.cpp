#include "SceneView/SelectionOutlineContributors.h"

#include "Components/Transform.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Rendering/Camera/CameraTypes.h"
#include "SceneView/SceneViewEye.h"

#include <algorithm>

namespace GameEngine::Editor
{
namespace
{
bool OutlineListContains(std::span<const ECS::EntityHandle> entities, ECS::EntityHandle entity)
{
    return std::find(entities.begin(), entities.end(), entity) != entities.end();
}

// Active, and not hidden by the Scene View eye: a hidden selected entity keeps its gizmo and draws
// no outline, so the eye takes the mesh out of the way whatever the selection.
bool DrawsSelectionOutline(ECS::World& world, ECS::EntityHandle entity)
{
    return world.IsValid(entity) && ECS::Entity(&world, entity).IsEnabledInHierarchy() &&
           !IsHiddenInSceneView(world, entity);
}
} // namespace

void CollectSelectionOutlineContributors(ECS::World& world, const SelectionOutlineSources& sources,
                                         std::vector<ECS::EntityHandle>& outContributors)
{
    outContributors.clear();
    outContributors.reserve(sources.Selected.size() + sources.SelectedDescendants.size() +
                            sources.HoveredDescendants.size() + 1u);
    if (sources.IncludeSelected)
    {
        for (const ECS::EntityHandle entity : sources.Selected)
            if (DrawsSelectionOutline(world, entity))
                outContributors.push_back(entity);
        for (const ECS::EntityHandle descendant : sources.SelectedDescendants)
            if (!OutlineListContains(sources.Selected, descendant) && DrawsSelectionOutline(world, descendant))
                outContributors.push_back(descendant);
    }
    if (!sources.Hovered.IsValid())
        return;
    const auto listedAsSelected = [&](ECS::EntityHandle entity)
    { return sources.IncludeSelected && OutlineListContains(sources.Selected, entity); };
    if (!listedAsSelected(sources.Hovered) && DrawsSelectionOutline(world, sources.Hovered))
        outContributors.push_back(sources.Hovered);
    for (const ECS::EntityHandle descendant : sources.HoveredDescendants)
        if (!listedAsSelected(descendant) && DrawsSelectionOutline(world, descendant))
            outContributors.push_back(descendant);
}

Mathematics::Matrix4x4 SelectionMaskClipFromLocal(const Rendering::CameraData& camera,
                                                  const Components::WorldTransform& transform)
{
    // The translation is the position relative to the render origin, subtracted in double and rounded once,
    // so the mask lands on the mesh pass's pixels at any distance from the world origin.
    const Mathematics::Vector3 fromOrigin = Engine::Renderer::ViewRelativePoint(camera, transform.GetPosition());
    return camera.viewProjRel * transform.ToMatrix4x4(fromOrigin);
}

} // namespace GameEngine::Editor
