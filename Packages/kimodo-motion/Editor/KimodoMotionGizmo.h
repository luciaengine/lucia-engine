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

namespace GameEngine::KimodoMotion
{

/// Draws live Stage-1 root trajectory curve, waypoint & heading markers, foot-contact
/// lock rings, end-effector IK targets + reach lines, and SOMA/G1 skeleton stick rig.
void DrawKimodoMotionGizmo(Editor::SceneTools::GizmoRenderContext& context,
                           const ECS::World& world,
                           ECS::EntityHandle entity);

} // namespace GameEngine::KimodoMotion
