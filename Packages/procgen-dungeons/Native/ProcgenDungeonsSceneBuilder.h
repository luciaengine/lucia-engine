#pragma once

#include "AssetCore/GUID.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ProcgenDungeons.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace GameEngine
{
class AssetRegistry;
}

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::ProcgenDungeons
{

// User-configurable tile, door, marker, and material replacements for spawning a 3D dungeon in the scene.
struct DungeonSceneOverrides
{
    GUID FloorTileAsset;
    GUID WallTileAsset;
    GUID DoorAsset;
    GUID StartPropAsset;
    GUID EndPropAsset;
    GUID FloorMaterialAsset;
    GUID WallMaterialAsset;
    float TileSize = 3.0f;
    float WallHeight = 3.5f;
    float ReplacementScale = 1.0f;
    bool ReplacePrevious = true;

    bool operator==(const DungeonSceneOverrides&) const = default;
    void Sanitize();
};

struct DungeonSceneSpawnReport
{
    ECS::EntityHandle RootEntity{};
    int WalkableTiles = 0;
    int WallTiles = 0;
    int DoorsSpawned = 0;
    int ReplacedInstances = 0;
    std::vector<std::filesystem::path> WrittenFiles;
    std::string Summary;
};

using RegisterAssetsFn = std::function<void(const std::vector<std::filesystem::path>&)>;

DungeonConfig BuildDungeonConfig(const ProcgenDungeonsSettings& settings);

// Generates a 3D dungeon hierarchy (Floors, Walls, Doors, Markers) in world, writing merged procedural
// OBJ/material assets under outputAssetDir and replacing any slot that has a valid Model/Prefab/Material override.
DungeonSceneSpawnReport SpawnDungeonInWorld(
    ECS::World& world,
    const ProcgenDungeonsSettings& settings,
    const DungeonSceneOverrides& overrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform = {});

} // namespace GameEngine::ProcgenDungeons
