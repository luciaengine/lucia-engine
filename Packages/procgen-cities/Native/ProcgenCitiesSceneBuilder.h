#pragma once

#include "AssetCore/GUID.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ProcgenCitiesPipeline.h"

#include <filesystem>
#include <functional>
#include <memory>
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

namespace GameEngine::ProcgenCities
{

struct CourseTerrainSnapshot;
TerrainQuery OriginalCourseTerrain(const std::shared_ptr<const CourseTerrainSnapshot>& snapshot);

// User-configurable object/material replacements and spawn options for creating a 3D city in the active scene.
struct CitySceneOverrides
{
    GUID CommercialBuildingAsset;
    GUID ResidentialBuildingAsset;
    GUID ParkPropAsset;
    std::array<GUID, kVergeLayers> VergeAssets{};
    float VergeScale = 1.0f;
    GUID RoadMaterialAsset;
    GUID BuildingMaterialAsset;
    float ReplacementScale = 1.0f;
    int MaxBuildings = 160;
    bool ReplacePrevious = true;
    // Keep the uncut surface for in-place generation and undo. Never sample the cut as a new hill.
    std::shared_ptr<const CourseTerrainSnapshot> OriginalTerrain;

    bool operator==(const CitySceneOverrides&) const = default;
    void Sanitize();
};

struct CitySceneSpawnReport
{
    ECS::EntityHandle RootEntity{};
    std::shared_ptr<const CourseTerrainSnapshot> OriginalTerrain;
    int RoadSegmentsBuilt = 0;
    int BuildingsSpawned = 0;
    int ReplacedBuildingsSpawned = 0;
    int ParksSpawned = 0;
    std::vector<std::filesystem::path> WrittenFiles;
    std::string Summary;
};

using RegisterAssetsFn = std::function<void(const std::vector<std::filesystem::path>&)>;

// Builds a Wavefront OBJ string containing raised 3D road ribbons for the generated road network.
// Outputs local AABB min/max bounds in Lucia coordinates.
std::string BuildRoadNetworkObj(
    const RoadGraph& roads,
    const LaneGraphParams& lanes,
    Mathematics::Vector3& outMin,
    Mathematics::Vector3& outMax);

// Builds a Wavefront OBJ string for a single generated building recentered around pivotXZ on the ground plane.
std::string BuildBuildingObj(
    const GeneratedBuilding& building,
    const Mathematics::Vector2& pivotXZ,
    Mathematics::Vector3& outMin,
    Mathematics::Vector3& outMax,
    bool useAtlas = true);

// Generates a 3D city hierarchy (Roads, Buildings, Parks) inside world, writing procedural OBJ/material
// assets under outputAssetDir and replacing any category that has a valid Model/Prefab/Material override.
CitySceneSpawnReport SpawnCityInWorld(
    ECS::World& world,
    const CitySettings& settings,
    const CitySceneOverrides& overrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform = {},
    const TerrainQuery& terrain = {});

} // namespace GameEngine::ProcgenCities
