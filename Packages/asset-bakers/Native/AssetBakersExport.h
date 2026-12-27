#pragma once

#include "AssetBakers.h"
#include "AssetCore/GUID.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"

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

namespace GameEngine::AssetBakers
{

enum class BakerSampleMesh : std::uint8_t
{
    CreaseCorner = 0,
    Torus = 1,
    Cylinder = 2,
    Sphere = 3,
    Cone = 4,
    Box = 5
};

const char* BakerSampleMeshLabel(BakerSampleMesh sample);
MeshData BuildSampleMesh(BakerSampleMesh sample);

// User-configurable input mesh, export resolution, and scene replacement overrides.
struct AssetBakerIoSettings
{
    BakerSampleMesh SampleMesh = BakerSampleMesh::CreaseCorner;
    int ExportResolution = 128;
    GUID SourceModelAsset;
    GUID MaterialOverrideAsset;
    GUID ReplacementPrimitiveAsset;
    bool SpawnInScene = true;
    bool ReplacePrevious = true;

    bool operator==(const AssetBakerIoSettings&) const = default;
    void Sanitize();
};

struct AssetBakerExportReport
{
    ECS::EntityHandle RootEntity{};
    int EntitiesSpawned = 0;
    int TexturesWritten = 0;
    int JsonFilesWritten = 0;
    std::vector<std::filesystem::path> WrittenFiles;
    std::string Summary;
};

using RegisterAssetsFn = std::function<void(const std::vector<std::filesystem::path>&)>;

// Minimal OBJ loader (positions, normals, UVs, triangulated faces) used for baking/CAD-fitting.
bool TryLoadMeshDataFromObjFile(const std::filesystem::path& objPath, MeshData& outMesh);

// Resolves a registered ModelAsset GUID to a MeshData when backed by an .obj file on disk.
bool TryResolveSourceMesh(AssetRegistry* registry, const GUID& modelGuid, MeshData& outMesh);

// Executes the active Asset Bakers pipeline, writes PNG/OBJ/MAT/JSON assets under outputAssetDir,
// registers written files, and optionally spawns scene entities with overrides applied.
AssetBakerExportReport RunAssetBakerAndExport(
    ECS::World* world,
    const AssetBakersSettings& settings,
    const AssetBakerIoSettings& io,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const MeshData* explicitMesh = nullptr,
    const Components::Transform& rootTransform = {});

} // namespace GameEngine::AssetBakers
