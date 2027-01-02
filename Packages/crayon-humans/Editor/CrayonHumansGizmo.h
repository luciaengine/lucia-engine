#pragma once

#include "CrayonCharacterPreset.h"

namespace GameEngine::Editor::SceneTools
{
class GizmoRenderContext;
}

namespace GameEngine::ECS
{
class World;
struct EntityHandle;
}

namespace GameEngine::CrayonHumans
{

/// Draws live 3D height ruler, proportion measurement rings, optional skeleton overlay,
/// and cloth wind direction arrow for an entity carrying Components::CrayonCharacter.
void DrawCrayonCharacterGizmo(Editor::SceneTools::GizmoRenderContext& context,
                              const ECS::World& world,
                              ECS::EntityHandle entity);

/// Frames the Scene View camera onto the requested region of a CrayonCharacter entity.
void FrameCrayonCharacterInSceneView(const ECS::World& world,
                                     ECS::EntityHandle entity,
                                     CrayonCameraFocus focus);

} // namespace GameEngine::CrayonHumans
