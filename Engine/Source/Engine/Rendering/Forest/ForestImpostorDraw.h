#pragma once

#include "Engine/Rendering/DrawCommand.h"
#include "ForestPlacementCull.h"
#include "Mathematics/Vector4.h"

namespace GameEngine::Rendering
{
enum class PrimitiveTopology;
enum class VertexAttributeFlags : uint32_t;
struct CameraData;
}

namespace GameEngine::Engine::Renderer
{

class Material;
class RenderServices;
struct DepthEmitContext;
struct ForwardEmitContext;
struct ForestSplatCells;
struct ImpostorFoliageSway;

/// True when `context` is a world pass with a declared depth prepass and `material` has a warm,
/// texture-ready prepass head pipeline matching `DepthDrawRecorder::PrepareMaterialContributor`.
bool IsForestContributorPrepassReady(
    RenderServices& services, const ForwardEmitContext& context, const Material& material,
    Rendering::MaterialKeyword passKeywords, Rendering::VertexAttributeFlags depthVertexFlags,
    Rendering::VertexAttributeFlags colorPassVertexFlags, Rendering::PrimitiveTopology topology);

/// The splat bake of a session on the GPU: the cells of ForestSplatCells and their disk indices.
struct ForestSplatGeometry
{
    const ForestSplatCells* Cells;
    Rendering::BufferHandle CellBuffer;
    Rendering::BufferHandle Indices;
};

/// Emits the cards of the culled placements with the packed card material in color.Material, in the
/// color pass. cardIndices holds the indices 0 through 5; its owner keeps it alive. distanceGrowth
/// enlarges the cards with their distance from the camera eye: x = start in meters, y = maximum fraction.
bool EmitForestImpostorDraw(const ForwardEmitContext& context,
    const ForestPlacementCull::DrawBuffers& buffers, Rendering::BufferHandle cardIndices,
    const ImpostorFoliageSway& sway, DrawCommand color, bool singleQuad, const Mathematics::Vector2& distanceGrowth);

/// Emits the cards of the culled placements into sun cascade `cascade` of the context's view, facing
/// the light, with the packed card material in card.Material. Call only from a depth producer that
/// received DepthEmitContext::Cascades. distanceGrowth is the color cards' value, so that a shadow card
/// has the size of the card that the camera sees.
bool EmitForestImpostorShadowDraw(const DepthEmitContext& context, uint32 cascade,
    const ForestPlacementCull::DrawBuffers& buffers, Rendering::BufferHandle cardIndices,
    const ImpostorFoliageSway& sway, DrawCommand card, bool singleQuad, const Mathematics::Vector2& distanceGrowth,
    uint64_t placementContentKey = 0);

/// What a color card faces (forestCard.viewer in forest_impostor.glsl) and where the distance growth of
/// every card measures from (forestCard.growthEye): the camera eye relative to the render origin, with w = 1.
Mathematics::Vector4 ForestCardEyeViewer(const Rendering::CameraData& camera);

} // namespace GameEngine::Engine::Renderer

namespace GameEngine::Engine::Renderer
{
/// Emits the animated splats of the culled placements (forest_splat_cull.comp rows) with the forest splat
/// material in color.Material, in the color pass. The geometry's owner keeps its buffers alive.
bool EmitForestSplatDraw(const ForwardEmitContext& context, const ForestPlacementCull::DrawBuffers& buffers,
    const ForestSplatGeometry& splats, DrawCommand color, const ForestSplatGeometry& coarse = {});
} // namespace GameEngine::Engine::Renderer
