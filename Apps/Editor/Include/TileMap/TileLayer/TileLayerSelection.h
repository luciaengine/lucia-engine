#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"
#include "Types/Types.h"

#include <span>

namespace GameEngine
{
namespace Editor
{

/**
 * @brief The tile layer that a scene selection draws: the entity, the .tilemap
 * asset and the stable layer id. A LayerId of 0 means the selection draws no layer.
 */
struct TileLayerSelection
{
    ECS::EntityHandle Entity;
    GUID Map;
    uint32 LayerId = 0;

    bool operator==(const TileLayerSelection&) const = default;

    /**
     * Reads the layer reference of each selected entity, newest first, and
     * returns the first one with a map and a layer id. A multi-selection
     * resolves to the entity that the user selected last.
     */
    static TileLayerSelection Resolve(const ECS::World& world, std::span<const ECS::EntityHandle> selected);
};

} // namespace Editor
} // namespace GameEngine
