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

namespace GameEngine::Audio2Face
{

/// Draws the 3D Scene View gizmo for an Audio2Face entity: face framing reticle,
/// live jaw-open arc indicator, left/right eye gaze & saccade rays, and RMS speech energy ring.
void DrawAudio2FaceGizmo(Editor::SceneTools::GizmoRenderContext& context,
                         const ECS::World& world,
                         ECS::EntityHandle entity);

} // namespace GameEngine::Audio2Face
