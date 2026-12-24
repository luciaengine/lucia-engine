#pragma once

#include "AssetCore/AssetTypes.h"
#include "Components/AssetRef.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <type_traits>

namespace GameEngine::Components
{

/// References an unbaked `procedural_geometry` `.graph` asset (PCG scatter,
/// Geometry Script mesh recipe, or parametric Construction Script graph).
/// The scene serializes this recipe and its parameters, never baked meshes.
struct ProceduralGraphRef
{
    AssetRef<AssetType::Graph> graphGuid;
    uint32 seed = 1337u;
    Mathematics::Vector3 boundsExtent{10.0f, 10.0f, 10.0f};
    bool autoRebuild = true;
};

static_assert(std::is_trivially_copyable_v<ProceduralGraphRef>,
              "ProceduralGraphRef must be trivially copyable for ECS storage");

} // namespace GameEngine::Components
