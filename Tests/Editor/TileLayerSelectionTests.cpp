// The tile layer that a scene selection draws: the newest selected entity with a map and a layer id.
// The Tile Palette reads it each frame, so a layer reference that changes under a selection is seen.

#include <gtest/gtest.h>

#include "AssetCore/AssetTypes.h"
#include "AssetCore/GUID.h"
#include "Components/AssetRef.h"
#include "Components/TileMap/TileMapLayerRef.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "TileMap/TileLayer/TileLayerSelection.h"

#include <vector>

using namespace GameEngine;
using Editor::TileLayerSelection;

namespace
{

Components::TileMapLayerRef MakeLayerRef(const GUID& map, uint32 layerId)
{
    Components::TileMapLayerRef reference{};
    reference.TileMap = Components::AssetRef<AssetType::TileMap>(map);
    reference.LayerId = layerId;
    return reference;
}

} // namespace

TEST(TileLayerSelection, ASelectionWithNoLayerReferenceDrawsNoLayer)
{
    ECS::World world;
    const std::vector<ECS::EntityHandle> selected{world.CreateEntity()};

    EXPECT_EQ(TileLayerSelection::Resolve(world, selected), TileLayerSelection{});
    EXPECT_EQ(TileLayerSelection::Resolve(world, {}), TileLayerSelection{});
}

TEST(TileLayerSelection, ALayerReferenceAddedToTheSelectedEntityChangesTheResult)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    const std::vector<ECS::EntityHandle> selected{entity};
    const TileLayerSelection before = TileLayerSelection::Resolve(world, selected);

    const GUID map = GUID::Generate();
    world.AddComponentImmediate(entity, MakeLayerRef(map, 3));

    const TileLayerSelection after = TileLayerSelection::Resolve(world, selected);
    EXPECT_NE(after, before);
    EXPECT_EQ(after.Entity, entity);
    EXPECT_EQ(after.Map, map);
    EXPECT_EQ(after.LayerId, 3u);
}

TEST(TileLayerSelection, AnEditedLayerIdChangesTheResult)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    const GUID map = GUID::Generate();
    world.AddComponentImmediate(entity, MakeLayerRef(map, 1));
    const std::vector<ECS::EntityHandle> selected{entity};
    const TileLayerSelection before = TileLayerSelection::Resolve(world, selected);

    world.GetComponentForWrite<Components::TileMapLayerRef>(entity)->LayerId = 2;

    const TileLayerSelection after = TileLayerSelection::Resolve(world, selected);
    EXPECT_NE(after, before);
    EXPECT_EQ(after.LayerId, 2u);
}

TEST(TileLayerSelection, AReferenceWithNoMapOrNoLayerIdIsSkipped)
{
    ECS::World world;
    const ECS::EntityHandle noLayerId = world.CreateEntity();
    world.AddComponentImmediate(noLayerId, MakeLayerRef(GUID::Generate(), 0));
    const ECS::EntityHandle noMap = world.CreateEntity();
    world.AddComponentImmediate(noMap, MakeLayerRef(GUID::Null(), 4));

    const std::vector<ECS::EntityHandle> selected{noLayerId, noMap};
    EXPECT_EQ(TileLayerSelection::Resolve(world, selected), TileLayerSelection{});
}

TEST(TileLayerSelection, TheEntitySelectedLastWins)
{
    ECS::World world;
    const ECS::EntityHandle first = world.CreateEntity();
    world.AddComponentImmediate(first, MakeLayerRef(GUID::Generate(), 1));
    const ECS::EntityHandle second = world.CreateEntity();
    const GUID secondMap = GUID::Generate();
    world.AddComponentImmediate(second, MakeLayerRef(secondMap, 2));
    const ECS::EntityHandle plain = world.CreateEntity();

    const std::vector<ECS::EntityHandle> selected{first, second, plain};
    const TileLayerSelection layer = TileLayerSelection::Resolve(world, selected);
    EXPECT_EQ(layer.Entity, second);
    EXPECT_EQ(layer.Map, secondMap);
    EXPECT_EQ(layer.LayerId, 2u);
}
