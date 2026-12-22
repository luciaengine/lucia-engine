#pragma once

#include "SceneView/SceneViewGizmos.h"

namespace GameEngine::Editor::SceneTools
{

// Gizmo that renders timed 3D wireframe debug lines submitted via DebugDrawService / DebugDraw script API.
class ScriptDebugDrawGizmo : public IGizmo
{
public:
    ScriptDebugDrawGizmo() = default;
    void Render(GizmoRenderContext& context) override;
};

} // namespace GameEngine::Editor::SceneTools
