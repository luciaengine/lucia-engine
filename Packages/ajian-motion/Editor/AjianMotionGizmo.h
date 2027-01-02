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

namespace GameEngine::AjianMotion
{

void DrawAjianMotionGizmo(Editor::SceneTools::GizmoRenderContext& context,
                          const ECS::World& world,
                          ECS::EntityHandle entity);

} // namespace GameEngine::AjianMotion
