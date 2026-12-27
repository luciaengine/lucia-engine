#include "Ocean/Systems/RegisterOceanSystems.h"
#include "Ocean/Systems/LakeExtractionSystem.h"
#include "Ocean/Systems/ShallowWaterSystem.h"
#include "Ocean/Systems/OceanExtractionSystem.h"
#include "Ocean/Systems/OceanBuoyancySystem.h"
#include "Ocean/Systems/WaterRippleSystem.h"
#include "Ocean/OceanRenderNode.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/RenderServices.h"
#include "ECS/Systems.h"
#include "ECS/SystemScheduling.h"

#include <memory>

namespace GameEngine::Ocean
{

void AddOceanSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                               Engine::Renderer::RenderServices* renderServices)
{
    // Extraction phase: reads OceanSurface + camera (needs TransformHierarchy +
    // Camera) and pushes per-frame wave params to the render feature.
    // It also samples OceanSplineInput splines through pointers into
    // SplineService storage, which SplineExtraction grows (CreateSpline) and
    // rewrites (RebuildCache). Systems within one wave execute in parallel, so
    // that ordering has to be a declared edge, not a by-product of which other
    // dependencies happen to push the two apart.
    builder.Add<OceanExtractionSystem>("OceanExtraction", ECS::SystemPhase::Extraction, 1,
                                       {"TransformHierarchy", "Camera", "SplineExtraction"},
                                       renderServices);
    // Buoyancy is a simulation system: the physics backend clears the forces of a
    // body after each step, so it applies them once per step. PhysicsStep declares
    // the edge that puts buoyancy before the step it feeds, never concurrent with it.
    builder.Add<OceanBuoyancySystem>("OceanBuoyancy", ECS::SystemPhase::Extraction, 6,
                                     {"OceanExtraction"}, renderServices);
    // Render extraction publishes this frame's rain, shelter and wind fields.
    // Pool controls must be current before the other surfaces process contacts.
    builder.Add<WaterRippleSystem>("WaterRipple", ECS::SystemPhase::Extraction, 7,
                                   {"TransformHierarchy", "RenderExtraction"}, renderServices);
    builder.Add<LakeExtractionSystem>("LakeExtraction", ECS::SystemPhase::Extraction, 8,
                                      {"WaterRipple"}, renderServices);
    builder.Add<ShallowWaterSystem>("ShallowWater", ECS::SystemPhase::Extraction, 8,
                                    {"WaterRipple"}, renderServices);
}

void RegisterOceanPipelineNodes(Engine::Renderer::Pipeline::RenderPipelineNodeRegistry& registry)
{
    registry.RegisterNode<OceanRenderNode>(
        "OceanRender", /*perView*/ true,
        Engine::Renderer::Pipeline::RenderPipelineNodeResourceFields{
            .StaticPublishNames = {Engine::Renderer::Pipeline::Names::View::DepthResolvedPostOcean,
                                   Engine::Renderer::Pipeline::Names::View::DepthBeforeWater}});
}

} // namespace GameEngine::Ocean
