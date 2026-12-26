#pragma once

#include "AssetCore/GUID.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ProcgenWorlds.h"

#include <cstdint>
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

namespace GameEngine::ProcgenWorlds
{

enum class WorldSpawnKind : std::uint8_t
{
    WorldMapTerrain = 0,
    SphericalPlanet = 1
};

// User-configurable landmark, prop, and material overrides for spawning generated worlds or planets in the scene.
struct WorldSceneOverrides
{
    GUID LandmarkAsset;
    GUID BiomePropAsset;
    GUID LandMaterialAsset;
    GUID WaterMaterialAsset;
    float WorldSizeMeters = 120.0f;
    float ElevationScaleMeters = 24.0f;
    float PlanetRadiusMeters = 20.0f;
    float PlanetReliefMeters = 2.5f;
    int PropScatterCount = 24;
    float ReplacementScale = 1.0f;
    bool ReplacePrevious = true;

    bool operator==(const WorldSceneOverrides&) const = default;
    void Sanitize();
};

struct WorldSceneSpawnReport
{
    ECS::EntityHandle RootEntity{};
    WorldSpawnKind Kind = WorldSpawnKind::WorldMapTerrain;
    int VertexCount = 0;
    int TriangleCount = 0;
    int LandmarksSpawned = 0;
    int PropsSpawned = 0;
    std::vector<std::filesystem::path> WrittenFiles;
    std::string Summary;
};

using RegisterAssetsFn = std::function<void(const std::vector<std::filesystem::path>&)>;

WorldSceneSpawnReport SpawnWorldMapInWorld(
    ECS::World& world,
    const ProcgenWorldsSettings& settings,
    const WorldSceneOverrides& overrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform = {});

WorldSceneSpawnReport SpawnPlanetInWorld(
    ECS::World& world,
    const ProcgenWorldsSettings& settings,
    const WorldSceneOverrides& overrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform = {});

} // namespace GameEngine::ProcgenWorlds
