#include "SceneView/NavDebugGizmo.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "PathfindingECS/NavigationService.h"
#include "Types/Color.h"

namespace GameEngine::Editor::SceneTools
{

void NavDebugGizmo::Render(GizmoRenderContext& context)
{
    if (!PathfindingECS::NavigationService::IsInitialized())
        return;

    const auto& debugData = PathfindingECS::NavigationService::GetDebugData();
    // The debug data holds exact world positions: each point narrows once into the drawn frame.

    // Draw debug lines (grids, paths, agent radii, reservations)
    for (const auto& line : debugData.Lines)
        context.DrawColoredLine(context.ToDrawFrame(line.From), context.ToDrawFrame(line.To), line.DrawColor);

    // Draw debug triangles (navmesh faces)
    if (!debugData.Triangles.empty())
    {
        // Triangles may have different colors, so batch by color.
        // For simplicity, draw each triangle individually since
        // DrawTriangles requires uniform color per call.
        context.SetTriangleLayer(1); // transparent layer for overlay

        for (const auto& triangle : debugData.Triangles)
        {
            // Each triangle draws from its first corner: the offsets of the others are small.
            const Mathematics::Vector3 offsets[3] = {Mathematics::Vector3(), triangle.B - triangle.A,
                                                     triangle.C - triangle.A};
            context.DrawTriangles(context.ToDrawFrame(triangle.A), offsets, 3, triangle.DrawColor);
        }
    }
}

} // namespace GameEngine::Editor::SceneTools
