#include "TerrainGrass/RegisterTerrainGrass.h"
#include "TerrainGrass/TerrainGrassRenderNode.h"

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

namespace GameEngine::TerrainGrass
{

void RegisterTerrainGrassPipelineNodes(Engine::Renderer::Pipeline::RenderPipelineNodeRegistry& registry)
{
    registry.RegisterNode<TerrainGrassRenderNode>(
        "TerrainGrass", /*perView*/ true, /*resourceFields*/ {}, /*feedsDepthPrepass*/ true);
}

} // namespace GameEngine::TerrainGrass
