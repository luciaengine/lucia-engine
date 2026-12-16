#pragma once

#include "LevelDesign/PolyMesh.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::LevelDesign
{

struct ConveyorDesc
{
    std::vector<Mathematics::Vector3> PathPoints;
    float32 BeltWidth = 1.2f;
    float32 BeltThickness = 0.14f;
    float32 RailHeight = 0.15f;
    float32 RailThickness = 0.06f;
    float32 BeltSpeedMps = 2.0f;
    uint32 BeltMaterialSlot = 0u;
    uint32 RailMaterialSlot = 1u;
};

/// Builds a closed-profile industrial conveyor PolyMesh (belt + raised left/right side guide rails).
PolyMesh BuildConveyorMesh(const ConveyorDesc& desc);

/// Evaluates world-space belt surface velocity at `worldPoint` if the point lies on/just above the belt top surface.
/// Returns Vector3{0,0,0} when off the belt. Suitable for JoltPhysicsBackend contact-velocity injection.
Mathematics::Vector3 EvaluateConveyorSurfaceVelocity(const ConveyorDesc& desc,
                                                     const Mathematics::Vector3& worldPoint,
                                                     float32 verticalTolerance = 0.25f);

} // namespace GameEngine::LevelDesign
