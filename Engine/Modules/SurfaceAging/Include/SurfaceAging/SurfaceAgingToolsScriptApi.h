#pragma once

// The SurfaceAgingTools script API: procedural surface aging, unified geometry masks,
// local brush mask painting, presets, and terrain curvature sampling for C# and native scripts.
// Component data lives on the mirrored ECS component `SurfaceAging` (Components/Rendering/SurfaceAging.h).

#include "ECS/ECS.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

namespace GameEngine::ECS
{
class World;
} // namespace GameEngine::ECS

namespace GameEngine::SurfaceAging::Script
{

/// Curated starting presets for procedural surface aging and placement.
// @ge-script
enum class AgingPreset : uint8
{
    Custom = 0,
    WeatheredPaintedMetal = 1,
    AgedConcreteMoss = 2,
    AbandonedPlaster = 3,
    MuddyTerrainDebris = 4,
    SunBakedWood = 5,
    SubtleEdgeWear = 6,
};

/// Viewport mask visualization modes for inspecting individual procedural layers.
// @ge-script
enum class AgingDebugView : uint8
{
    Final = 0,
    EdgeWear = 1,
    WearTear = 2,
    Cavities = 3,
    Dirt = 4,
    DecayingPaint = 5,
    PaintPeelEdges = 6,
    Moss = 7,
    Curvature = 8,
    OrientationTopSide = 9,
    Height = 10,
    LocalBrushMask = 11,
};

/// Local Scene View / script mask brush mode.
// @ge-script
enum class AgingBrushMode : uint8
{
    Boost = 0,
    Erase = 1,
    Smooth = 2,
};

/// Target layer channel for local boost/erase brush strokes.
// @ge-script
enum class AgingMaskLayer : uint8
{
    Global = 0,
    EdgeWear = 1,
    WearTear = 2,
    Cavities = 3,
    Dirt = 4,
    DecayingPaint = 5,
    Moss = 6,
    MicroScatter = 7,
};

/// Evaluated procedural aging mask values at a single world point.
// @ge-script
struct MaskSample
{
    float32 Curvature = 0.0f;
    float32 TopOrientation = 0.0f;
    float32 SideOrientation = 0.0f;
    float32 UndersideOrientation = 0.0f;
    float32 HeightMask = 1.0f;
    float32 LocalBrushDelta = 0.0f;
    float32 EdgeWear = 0.0f;
    float32 WearTear = 0.0f;
    float32 Cavities = 0.0f;
    float32 Dirt = 0.0f;
    float32 PaintCoverage = 1.0f;
    float32 PaintPeelEdge = 0.0f;
    float32 Moss = 0.0f;
};

/// Counts of generated procedural 3D detail geometry attached to an entity.
// @ge-script
struct DetailCounts
{
    uint32 PeelFlakes = 0u;
    uint32 MossTufts = 0u;
    uint32 MicroScatter = 0u;
    bool OverlayActive = false;
};

/// Adds or configures SurfaceAging on `entity` with a curated preset.
// @ge-script @ge-context @ge-engine-thread
bool ApplyPreset(ECS::World& world, ECS::EntityHandle entity, AgingPreset preset);

/// Switches the active mask debug visualization on `entity`.
// @ge-script @ge-context @ge-engine-thread
bool SetDebugView(ECS::World& world, ECS::EntityHandle entity, AgingDebugView view);

/// Appends a non-destructive local-space brush boost, erase, or smooth stroke on `entity`.
// @ge-script @ge-context @ge-engine-thread
bool PaintMaskStroke(ECS::World& world, ECS::EntityHandle entity, Mathematics::Vector3 localCenter,
                     float32 radius, float32 strength, AgingBrushMode mode, AgingMaskLayer targetLayer);

/// Clears all local Scene View / script brush strokes on `entity`.
// @ge-script @ge-context @ge-engine-thread
bool ClearBrushMask(ECS::World& world, ECS::EntityHandle entity);

/// Evaluates all procedural surface aging masks at a point on `entity`.
// @ge-script @ge-context @ge-engine-thread
MaskSample QueryMasks(ECS::World& world, ECS::EntityHandle entity, Mathematics::Vector3 worldPosition,
                      Mathematics::Vector3 worldNormal, float32 signedCurvature, float32 localHeight01);

/// Returns counts of currently generated 3D peel flakes, moss tufts, and micro-scatter instances.
// @ge-script @ge-context @ge-engine-thread
DetailCounts GetDetailCounts(ECS::World& world, ECS::EntityHandle entity);

} // namespace GameEngine::SurfaceAging::Script
