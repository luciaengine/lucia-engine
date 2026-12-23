#include "SceneView/BuiltInSceneViewTools.h"

#include "SceneView/Moss/MossBrush.h"
#include "SceneView/SceneViewToolStripRegistry.h"
#include "SceneView/SemanticMapBrush/SemanticMapBrushTool.h"
#include "SceneView/SplineTool/SplineToolStripEntry.h"
#include "SceneView/SplatRegionTool/SplatRegionTool.h"
#include "SceneView/SurfaceAging/SurfaceAgingTool.h"
#include "SceneView/SurfaceBlend/SurfaceBlendTool.h"
#include "Terrain/TerrainBrush/TerrainBrushToolStripEntry.h"

namespace GameEngine::Editor
{

void RegisterBuiltInSceneViewTools()
{
    SceneViewToolStripRegistry& registry = SceneViewToolStripRegistry::Get();
    registry.Register(MakeSplineToolStripEntry());
    registry.Register(MakeTerrainBrushToolStripEntry());
    registry.Register(MakeSplatRegionToolStripEntry());
    registry.Register(MakeSemanticMapBrushToolStripEntry());
    RegisterMossBrush();
    RegisterSurfaceBlendTool();
    RegisterSurfaceAgingTool();
}

} // namespace GameEngine::Editor
