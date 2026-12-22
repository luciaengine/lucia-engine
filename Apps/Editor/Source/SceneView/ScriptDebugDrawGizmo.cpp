#include "SceneView/ScriptDebugDrawGizmo.h"

#include "Rendering/DebugDrawService.h"

#include <vector>

namespace GameEngine::Editor::SceneTools
{

void ScriptDebugDrawGizmo::Render(GizmoRenderContext& context)
{
    std::vector<Rendering::DebugLine> lines;
    Rendering::DebugDrawService::SnapshotLines(lines);
    for (const auto& line : lines)
        context.DrawColoredLine(context.ToDrawFrame(line.from), context.ToDrawFrame(line.to), line.color);
}

} // namespace GameEngine::Editor::SceneTools
