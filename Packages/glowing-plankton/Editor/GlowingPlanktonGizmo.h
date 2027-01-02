#pragma once

#include "ECS/Entity.h"

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Editor::SceneTools
{
struct GizmoRenderContext;
}

namespace GameEngine::GlowingPlanktonEditor
{
void DrawGlowingPlanktonGizmo(Editor::SceneTools::GizmoRenderContext& context,
                              const ECS::World& world,
                              ECS::EntityHandle entity);
}
