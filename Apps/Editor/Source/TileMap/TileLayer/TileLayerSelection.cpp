#include "TileMap/TileLayer/TileLayerSelection.h"

#include "Components/TileMap/TileMapLayerRef.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"

namespace GameEngine
{
namespace Editor
{

TileLayerSelection TileLayerSelection::Resolve(const ECS::World& world, std::span<const ECS::EntityHandle> selected)
{
    for (auto it = selected.rbegin(); it != selected.rend(); ++it)
    {
        const auto* layerRef = world.GetComponent<Components::TileMapLayerRef>(*it);
        if (layerRef == nullptr || layerRef->LayerId == 0 || layerRef->TileMap.IsNull())
            continue;
        return TileLayerSelection{*it, layerRef->TileMap.ToGuid(), layerRef->LayerId};
    }
    return {};
}

} // namespace Editor
} // namespace GameEngine
