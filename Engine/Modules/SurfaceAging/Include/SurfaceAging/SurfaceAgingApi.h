#pragma once

#include "Components/Rendering/SurfaceAging.h"
#include "ECS/ECS.h"
#include "Mathematics/Vector3.h"
#include "SurfaceAging/GeometryAnalysis.h"
#include "SurfaceAging/MicroScatterGenerator.h"
#include "SurfaceAging/MossPlacementGenerator.h"
#include "SurfaceAging/PaintPeelGenerator.h"
#include "SurfaceAging/SurfaceAgingPresets.h"
#include "SurfaceAging/SurfaceMaskEvaluator.h"

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::SurfaceAging
{

struct SurfaceAgingStats
{
    uint32 PeelFlakeCount = 0u;
    uint32 MossTuftCount = 0u;
    uint32 MicroScatterCount = 0u;
    bool OverlayActive = false;
};

/// Adds or updates a SurfaceAging component on `entity` and applies the requested preset.
bool ApplyPresetToEntity(ECS::World& world, ECS::EntityHandle entity,
                         Components::SurfaceAgingPreset preset);

/// Sets the active viewport debug mask visualization on `entity`.
bool SetEntityDebugView(ECS::World& world, ECS::EntityHandle entity,
                        Components::SurfaceAgingDebugView view);

/// Appends a non-destructive local brush stroke (boost / erase / smooth) in `entity`'s local space.
/// When the stroke capacity is full, overwrites the oldest stroke and bumps Revision.
bool AppendBrushStroke(ECS::World& world, ECS::EntityHandle entity,
                       const Components::SurfaceAgingBrushStroke& stroke);

/// Clears all local brush strokes on `entity`.
bool ClearBrushMask(ECS::World& world, ECS::EntityHandle entity);

/// Queries the evaluated mask stack for `entity` at `worldPosition` and `worldNormal`.
/// Falls back to flat curvature/default height when geometry analysis data is not provided.
SurfaceAgingMaskSample QueryEntityMasksAtPoint(ECS::World& world, ECS::EntityHandle entity,
                                               const Mathematics::Vector3& worldPosition,
                                               const Mathematics::Vector3& worldNormal,
                                               float32 signedCurvature = 0.0f,
                                               float32 localHeight01 = 0.5f);

/// Reads the current generated 3D peel / moss tuft / micro-scatter counts on `entity`.
SurfaceAgingStats GetEntityAgingStats(const ECS::World& world, ECS::EntityHandle entity);

} // namespace GameEngine::SurfaceAging
