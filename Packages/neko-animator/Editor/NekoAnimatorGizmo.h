#pragma once

namespace GameEngine::Editor::SceneTools
{
class GizmoRenderContext;
}
namespace GameEngine::ECS
{
class World;
struct EntityHandle;
}

namespace GameEngine::NekoAnimator
{

void DrawNekoAnimatorGizmo(Editor::SceneTools::GizmoRenderContext& context,
                           const ECS::World& world,
                           ECS::EntityHandle entity);

} // namespace GameEngine::NekoAnimator
