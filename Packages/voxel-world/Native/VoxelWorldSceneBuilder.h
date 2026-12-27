#pragma once

#include "AssetCore/GUID.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "VoxelChunk.h"
#include "VoxelRemesh.h"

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

namespace GameEngine::VoxelWorld
{

struct VoxelWorldSettings
{
    std::int32_t BiomeSeed = 1337;
    std::int32_t LoadRadius = 2;
    RemeshMode ActiveRemeshMode = RemeshMode::DualContouringQef;
    bool EnableLighting = true;

    bool operator==(const VoxelWorldSettings&) const = default;
    void Sanitize();
};

// User-configurable material and surface-prop overrides for spawning a voxel world in the scene.
struct VoxelSceneOverrides
{
    GUID TurfMaterialAsset;
    GUID StoneMaterialAsset;
    GUID SnowMaterialAsset;
    GUID EmissiveMaterialAsset;
    GUID SurfacePropAsset;
    float VoxelScale = 1.0f;
    int ScatterPropCount = 8;
    bool ExportSparseVolume = true;
    bool ReplacePrevious = true;

    bool operator==(const VoxelSceneOverrides&) const = default;
    void Sanitize();
};

struct VoxelSceneSpawnReport
{
    ECS::EntityHandle RootEntity{};
    int ChunksSpawned = 0;
    std::size_t TrianglesGenerated = 0;
    int LightsSpawned = 0;
    int PropsSpawned = 0;
    int ReplacedMaterials = 0;
    std::filesystem::path SparseVolumePath;
    std::vector<std::filesystem::path> WrittenFiles;
    std::string Summary;
};

using RegisterAssetsFn = std::function<void(const std::vector<std::filesystem::path>&)>;

// Writes a sparse 8x8x8 volume (.lsv8) from a chunk and optionally notifies asset registration.
std::filesystem::path ExportSparseVolumeAsset(
    const VoxelChunk& chunk,
    int seed,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets = {});

// Generates 3D voxel geometry (greedy chunk buckets or remeshed SDF surface), optional emissive
// point lights, scattered surface props, and an optional .lsv8 sparse volume asset.
VoxelSceneSpawnReport SpawnVoxelWorldInWorld(
    ECS::World& world,
    const VoxelWorldSettings& settings,
    const VoxelSceneOverrides& overrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform = {});

} // namespace GameEngine::VoxelWorld
