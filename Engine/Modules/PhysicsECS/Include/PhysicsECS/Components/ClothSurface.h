#pragma once

#include "Types/Types.h"

namespace GameEngine::Components
{

// ECS component simulating an XPBD cloth surface bound to a runtime ClothMesh instance.
struct ClothSurface
{
    bool enabled = true;
    uint32 cols = 8u;
    uint32 rows = 8u;
    float32 width = 2.0f;
    float32 height = 2.0f;
    float32 structuralCompliance = 1.0e-5f;
    float32 shearCompliance = 1.0e-4f;
    float32 bendCompliance = 1.0e-3f;
    float32 damping = 0.02f;
    float32 aerodynamicDrag = 0.5f;
    uint32 substeps = 4u;

    bool pinTopRow = false;
    bool pinTopCorners = true;

    float32 windX = 0.0f;
    float32 windY = 0.0f;
    float32 windZ = 0.0f;

    uint32 vertexCount = 0u;
    bool initialized = false;
    std::uint64_t clothRuntimeId = 0u; // @ge-hidden
};

} // namespace GameEngine::Components
