#pragma once

#include "ECS/ECS.h"

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Editor::SceneTools
{
class GizmoRenderContext;
}

namespace GameEngine::IntertidalEditor
{

void DrawIntertidalWaterGizmo(Editor::SceneTools::GizmoRenderContext& context,
                              const ECS::World& world,
                              ECS::EntityHandle entity);

} // namespace GameEngine::IntertidalEditor
