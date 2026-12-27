#include "VoxelWorldSceneBuilder.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Mathematics/Quaternion.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Scene/PrefabAuthoring.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <unordered_map>

namespace GameEngine::VoxelWorld
{
namespace
{

enum class BucketKind : std::uint8_t
{
    Turf = 0,
    Stone = 1,
    Snow = 2,
    Emissive = 3,
    Count = 4
};

struct BucketMeta
{
    const char* Name;
    const char* ObjFile;
    const char* MatFile;
    float R, G, B;
    float Roughness;
    float Metallic;
    bool Emissive;
};

constexpr std::array<BucketMeta, static_cast<std::size_t>(BucketKind::Count)> kBuckets = {{
    {"VoxelTurf", "voxel_turf.obj", "voxel_turf.mat", 0.30f, 0.56f, 0.24f, 0.85f, 0.0f, false},
    {"VoxelStone", "voxel_stone.obj", "voxel_stone.mat", 0.44f, 0.45f, 0.48f, 0.90f, 0.02f, false},
    {"VoxelSnow", "voxel_snow.obj", "voxel_snow.mat", 0.90f, 0.93f, 0.96f, 0.65f, 0.0f, false},
    {"VoxelEmissive", "voxel_emissive.obj", "voxel_emissive.mat", 1.00f, 0.72f, 0.32f, 0.35f, 0.0f, true},
}};

BucketKind ClassifyMaterial(VoxelMaterialId mat)
{
    if (mat == kMaterialStone)
        return BucketKind::Stone;
    if (mat == kMaterialSnow)
        return BucketKind::Snow;
    if (mat == kMaterialEmissive)
        return BucketKind::Emissive;
    return BucketKind::Turf;
}

Components::Name MakeName(const std::string& text)
{
    Components::Name name{};
    std::strncpy(name.value, text.c_str(), sizeof(name.value) - 1u);
    return name;
}

bool WriteTextFile(const std::filesystem::path& path, const std::string& text)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

std::string MakePbrMaterialJson(const BucketMeta& meta)
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(meta.Name);
    doc.properties["baseColor"] = std::vector<float>{meta.R, meta.G, meta.B, 1.0f};
    doc.properties["roughness"] = meta.Roughness;
    doc.properties["metallic"] = meta.Metallic;
    if (meta.Emissive)
    {
        doc.properties["emissive"] = std::vector<float>{meta.R, meta.G, meta.B};
        doc.properties["emissionLuminance"] = 18.0f;
    }
    return SerializeMaterialDocument(doc).dump(2) + "\n";
}

GUID ResolveOrDeriveGuid(AssetRegistry* registry, const std::filesystem::path& path)
{
    if (registry)
    {
        const GUID existing = registry->GetAssetGUID(path);
        if (!existing.IsNull())
            return existing;
    }
    return GUID::Derive(GUID::Null(), "voxel-world:" + path.generic_string());
}

void ExpandBounds(Mathematics::Vector3& minPt, Mathematics::Vector3& maxPt, const Mathematics::Vector3& p)
{
    minPt.x = std::min(minPt.x, p.x);
    minPt.y = std::min(minPt.y, p.y);
    minPt.z = std::min(minPt.z, p.z);
    maxPt.x = std::max(maxPt.x, p.x);
    maxPt.y = std::max(maxPt.y, p.y);
    maxPt.z = std::max(maxPt.z, p.z);
}

Components::LocalBounds MakeBounds(const Mathematics::Vector3& minPt, const Mathematics::Vector3& maxPt)
{
    Components::LocalBounds bounds{};
    if (minPt.x <= maxPt.x)
    {
        bounds.Box.center = (minPt + maxPt) * 0.5f;
        bounds.Box.halfExtents = (maxPt - minPt) * 0.5f;
    }
    else
    {
        bounds.Box.halfExtents = Mathematics::Vector3(0.5f, 0.5f, 0.5f);
    }
    return bounds;
}

ECS::EntityHandle CreateGroupEntity(ECS::World& world,
                                    ECS::EntityHandle parent,
                                    const std::string& label,
                                    int32_t order,
                                    const Components::Transform& transform = {})
{
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate<Components::Name>(entity, MakeName(label));
    world.AddComponentImmediate<Components::Transform>(entity, transform);
    world.AddComponentImmediate<Components::HierarchyOrder>(entity, Components::HierarchyOrder{order});
    if (parent.IsValid() && world.IsValid(parent))
        world.AddComponentImmediate<Components::Parent>(entity, Components::Parent{parent});
    return entity;
}

bool IsPrefabAsset(AssetRegistry* registry, const GUID& guid)
{
    if (!registry || guid.IsNull())
        return false;
    AssetMetadata meta{};
    return registry->TryGetAssetMetadata(guid, meta) && meta.Type == AssetType::Prefab;
}

ECS::EntityHandle SpawnModelOrPrefab(ECS::World& world,
                                     AssetRegistry* registry,
                                     ECS::EntityHandle parent,
                                     const std::string& label,
                                     int32_t order,
                                     const GUID& assetGuid,
                                     const GUID& materialOverride,
                                     const Components::Transform& transform,
                                     const Components::LocalBounds& fallbackBounds)
{
    if (IsPrefabAsset(registry, assetGuid))
    {
        const ECS::EntityHandle placed = Scene::PlacePrefab(world, assetGuid, transform, parent);
        if (placed.IsValid() && world.IsValid(placed))
        {
            world.AddComponentImmediate(placed, MakeName(label));
            world.AddComponentImmediate(placed, Components::HierarchyOrder{order});
            return placed;
        }
    }

    const ECS::EntityHandle entity = CreateGroupEntity(world, parent, label, order, transform);
    Components::MeshRenderer mr{};
    mr.modelAssetGuid.Set(assetGuid);
    if (!materialOverride.IsNull())
        mr.materialAssetGuid.Set(materialOverride);
    world.AddComponentImmediate<Components::MeshRenderer>(entity, mr);
    world.AddComponentImmediate<Components::LocalBounds>(entity, fallbackBounds);
    return entity;
}

struct ObjAccumulator
{
    std::ostringstream Vertices;
    std::ostringstream Uvs;
    std::ostringstream Normals;
    std::ostringstream Faces;
    std::uint32_t VertexCount = 0;
    std::size_t TriangleCount = 0;
    Mathematics::Vector3 MinPt{
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max()};
    Mathematics::Vector3 MaxPt{
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest()};

    ObjAccumulator()
    {
        Vertices << std::fixed << std::setprecision(4);
        Uvs << std::fixed << std::setprecision(4);
        Normals << std::fixed << std::setprecision(4);
    }

    void AddQuadFromMesh(const VoxelMesh& mesh,
                         const VoxelQuad& quad,
                         const Mathematics::Vector3& chunkOffset,
                         float voxelScale)
    {
        const std::uint32_t base = VertexCount + 1u;
        for (int i = 0; i < 4; ++i)
        {
            const VoxelVertex& v = mesh.Vertices[quad.VertexIndices[static_cast<std::size_t>(i)]];
            const Mathematics::Vector3 p = (v.Position + chunkOffset) * voxelScale;
            ExpandBounds(MinPt, MaxPt, p);
            // Match engine OBJ importer Z-flip convention.
            Vertices << "v " << p.x << " " << p.y << " " << -p.z << "\n";
            Uvs << "vt " << v.U << " " << (1.0f - v.V) << "\n";
            Normals << "vn " << v.Normal.x << " " << v.Normal.y << " " << -v.Normal.z << "\n";
        }
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << " "
              << (base + 1u) << "/" << (base + 1u) << "/" << (base + 1u) << "\n";
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 3u) << "/" << (base + 3u) << "/" << (base + 3u) << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << "\n";
        VertexCount += 4u;
        TriangleCount += 2u;
    }

    void AddRemeshMesh(const RemeshMesh& mesh, float voxelScale)
    {
        const std::uint32_t base = VertexCount + 1u;
        for (std::size_t i = 0; i < mesh.Vertices.size(); ++i)
        {
            const Mathematics::Vector3 p = mesh.Vertices[i] * voxelScale;
            const Mathematics::Vector3 n = (i < mesh.Normals.size())
                ? mesh.Normals[i]
                : Mathematics::Vector3(0.0f, 1.0f, 0.0f);
            ExpandBounds(MinPt, MaxPt, p);
            Vertices << "v " << p.x << " " << p.y << " " << -p.z << "\n";
            Uvs << "vt " << (p.x * 0.125f) << " " << (p.z * 0.125f) << "\n";
            Normals << "vn " << n.x << " " << n.y << " " << -n.z << "\n";
        }
        for (std::size_t i = 0; i + 2u < mesh.Indices.size(); i += 3u)
        {
            const std::uint32_t i0 = base + mesh.Indices[i];
            const std::uint32_t i1 = base + mesh.Indices[i + 1u];
            const std::uint32_t i2 = base + mesh.Indices[i + 2u];
            Faces << "f " << i0 << "/" << i0 << "/" << i0 << " "
                  << i2 << "/" << i2 << "/" << i2 << " "
                  << i1 << "/" << i1 << "/" << i1 << "\n";
            ++TriangleCount;
        }
        VertexCount += static_cast<std::uint32_t>(mesh.Vertices.size());
    }

    std::string Finish(const std::string& objectName, const std::string& materialName) const
    {
        return "o " + objectName + "\nusemtl " + materialName + "\n" +
               Vertices.str() + Uvs.str() + Normals.str() + Faces.str();
    }
};

GUID OverrideForBucket(const VoxelSceneOverrides& overrides, BucketKind kind)
{
    switch (kind)
    {
    case BucketKind::Turf: return overrides.TurfMaterialAsset;
    case BucketKind::Stone: return overrides.StoneMaterialAsset;
    case BucketKind::Snow: return overrides.SnowMaterialAsset;
    case BucketKind::Emissive: return overrides.EmissiveMaterialAsset;
    case BucketKind::Count: break;
    }
    return {};
}

std::uint64_t HashMix(std::uint64_t x)
{
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ULL;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

} // namespace

void VoxelWorldSettings::Sanitize()
{
    BiomeSeed = std::clamp(BiomeSeed, 1, 99999);
    LoadRadius = std::clamp(LoadRadius, 1, 4);
}

void VoxelSceneOverrides::Sanitize()
{
    if (!std::isfinite(VoxelScale))
        VoxelScale = 1.0f;
    VoxelScale = std::clamp(VoxelScale, 0.25f, 4.0f);
    ScatterPropCount = std::clamp(ScatterPropCount, 0, 64);
}

std::filesystem::path ExportSparseVolumeAsset(
    const VoxelChunk& chunk,
    int seed,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets)
{
    std::error_code ec;
    std::filesystem::create_directories(outputAssetDir, ec);
    const std::filesystem::path outPath =
        outputAssetDir / ("voxel_world_seed_" + std::to_string(seed) + ".lsv8");
    SparseVolume8 volume;
    volume.BuildFromChunk(chunk);
    if (!volume.WriteToFile(outPath.string()))
        return {};
    if (registerAssets)
        registerAssets({outPath});
    return outPath;
}

VoxelSceneSpawnReport SpawnVoxelWorldInWorld(
    ECS::World& world,
    const VoxelWorldSettings& rawSettings,
    const VoxelSceneOverrides& rawOverrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform)
{
    VoxelWorldSettings settings = rawSettings;
    settings.Sanitize();
    VoxelSceneOverrides overrides = rawOverrides;
    overrides.Sanitize();

    VoxelSceneSpawnReport report;
    const int genRadius = std::clamp(settings.LoadRadius, 1, 2);
    const std::uint32_t seed = static_cast<std::uint32_t>(settings.BiomeSeed);
    const float scale = overrides.VoxelScale;

    std::unordered_map<VoxelChunkCoord, VoxelChunk, VoxelChunkCoordHash> chunks;
    for (int cz = -genRadius; cz <= genRadius; ++cz)
    {
        for (int cx = -genRadius; cx <= genRadius; ++cx)
        {
            const VoxelChunkCoord coord{cx, 0, cz};
            chunks.emplace(coord, GenerateTerrainChunk(coord, seed));
        }
    }
    report.ChunksSpawned = static_cast<int>(chunks.size());

    const auto findChunk = [&chunks](VoxelChunkCoord coord) -> const VoxelChunk* {
        const auto it = chunks.find(coord);
        return it != chunks.end() ? &it->second : nullptr;
    };

    const VoxelChunk* centerChunk = findChunk({0, 0, 0});
    VoxelChunk fallbackCenter;
    if (!centerChunk)
    {
        fallbackCenter = GenerateTerrainChunk({0, 0, 0}, seed);
        centerChunk = &fallbackCenter;
    }

    const std::string rootName = "VoxelWorld_Seed" + std::to_string(settings.BiomeSeed);
    const ECS::EntityHandle rootEntity = CreateGroupEntity(world, {}, rootName, 0, rootTransform);
    report.RootEntity = rootEntity;

    std::error_code ec;
    std::filesystem::create_directories(outputAssetDir, ec);
    std::vector<std::filesystem::path> filesToRegister;

    const ECS::EntityHandle meshGroup = CreateGroupEntity(world, rootEntity, "Meshes", 0);
    int32_t meshOrder = 0;

    if (settings.ActiveRemeshMode == RemeshMode::GreedyVoxel)
    {
        std::array<ObjAccumulator, static_cast<std::size_t>(BucketKind::Count)> buckets;
        const float centerShift = -0.5f * static_cast<float>(kChunkSize);

        for (const auto& [coord, chunk] : chunks)
        {
            VoxelChunkNeighbors neighbors;
            neighbors.NegX = findChunk({coord.X - 1, coord.Y, coord.Z});
            neighbors.PosX = findChunk({coord.X + 1, coord.Y, coord.Z});
            neighbors.NegZ = findChunk({coord.X, coord.Y, coord.Z - 1});
            neighbors.PosZ = findChunk({coord.X, coord.Y, coord.Z + 1});

            const VoxelMesh mesh = MeshChunkGreedy(chunk, &neighbors);
            const Mathematics::Vector3 chunkOffset(
                static_cast<float>(coord.X * kChunkSize) + centerShift,
                0.0f,
                static_cast<float>(coord.Z * kChunkSize) + centerShift);

            for (const VoxelQuad& quad : mesh.Quads)
            {
                const std::size_t b = static_cast<std::size_t>(ClassifyMaterial(quad.Material));
                buckets[b].AddQuadFromMesh(mesh, quad, chunkOffset, scale);
            }
        }

        for (std::size_t b = 0; b < buckets.size(); ++b)
        {
            if (buckets[b].TriangleCount == 0u)
                continue;

            const BucketMeta& meta = kBuckets[b];
            const std::filesystem::path objPath = outputAssetDir / meta.ObjFile;
            const std::filesystem::path matPath = outputAssetDir / meta.MatFile;
            const GUID overrideMat = OverrideForBucket(overrides, static_cast<BucketKind>(b));

            if (WriteTextFile(objPath, buckets[b].Finish(meta.Name, meta.Name)))
                filesToRegister.push_back(objPath);
            if (overrideMat.IsNull() && WriteTextFile(matPath, MakePbrMaterialJson(meta)))
                filesToRegister.push_back(matPath);

            const GUID meshGuid = ResolveOrDeriveGuid(registry, objPath);
            const GUID matGuid = !overrideMat.IsNull() ? overrideMat : ResolveOrDeriveGuid(registry, matPath);
            if (!overrideMat.IsNull())
                ++report.ReplacedMaterials;

            SpawnModelOrPrefab(world, registry, meshGroup, meta.Name, meshOrder++,
                               meshGuid, matGuid, {}, MakeBounds(buckets[b].MinPt, buckets[b].MaxPt));
            report.TrianglesGenerated += buckets[b].TriangleCount;
        }
    }
    else
    {
        const SdfGrid sdf = BuildSdfFromChunk(*centerChunk, 2);
        const bool useQef = (settings.ActiveRemeshMode == RemeshMode::DualContouringQef);
        const RemeshMesh remeshed = RemeshSdf(sdf, useQef, 0.05f);

        ObjAccumulator acc;
        acc.AddRemeshMesh(remeshed, scale);
        if (acc.TriangleCount > 0u)
        {
            const BucketMeta& meta = kBuckets[static_cast<std::size_t>(BucketKind::Turf)];
            const std::filesystem::path objPath = outputAssetDir / "voxel_remesh.obj";
            const std::filesystem::path matPath = outputAssetDir / meta.MatFile;
            if (WriteTextFile(objPath, acc.Finish("VoxelRemesh", meta.Name)))
                filesToRegister.push_back(objPath);
            if (overrides.TurfMaterialAsset.IsNull() && WriteTextFile(matPath, MakePbrMaterialJson(meta)))
                filesToRegister.push_back(matPath);

            const GUID meshGuid = ResolveOrDeriveGuid(registry, objPath);
            const GUID matGuid = !overrides.TurfMaterialAsset.IsNull()
                ? overrides.TurfMaterialAsset
                : ResolveOrDeriveGuid(registry, matPath);
            if (!overrides.TurfMaterialAsset.IsNull())
                ++report.ReplacedMaterials;

            const float shift = -0.5f * static_cast<float>(kChunkSize) * scale;
            const Components::Transform remeshXf = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(shift, 0.0f, shift)),
                Mathematics::Quaternion::Identity(),
                Mathematics::Vector3(1.0f, 1.0f, 1.0f));
            SpawnModelOrPrefab(world, registry, meshGroup, "VoxelRemesh_Surface", meshOrder++,
                               meshGuid, matGuid, remeshXf, MakeBounds(acc.MinPt, acc.MaxPt));
            report.TrianglesGenerated += acc.TriangleCount;
        }
    }

    const float centerShift = -0.5f * static_cast<float>(kChunkSize);
    if (settings.EnableLighting)
    {
        const ECS::EntityHandle lightGroup = CreateGroupEntity(world, rootEntity, "Lights", 1);
        constexpr int kMaxLights = 4;
        for (int z = 0; z < kChunkSize && report.LightsSpawned < kMaxLights; ++z)
        {
            for (int y = 0; y < kChunkSize && report.LightsSpawned < kMaxLights; ++y)
            {
                for (int x = 0; x < kChunkSize && report.LightsSpawned < kMaxLights; ++x)
                {
                    if (centerChunk->Get(x, y, z) != kMaterialEmissive)
                        continue;
                    const Mathematics::Vector3 pos(
                        (static_cast<float>(x) + 0.5f + centerShift) * scale,
                        (static_cast<float>(y) + 1.0f) * scale,
                        (static_cast<float>(z) + 0.5f + centerShift) * scale);
                    const Components::Transform xf = Components::Transform::FromTRS(
                        Mathematics::WorldPosition::FromVector3(pos),
                        Mathematics::Quaternion::Identity(),
                        Mathematics::Vector3(1.0f, 1.0f, 1.0f));
                    const ECS::EntityHandle le = CreateGroupEntity(
                        world, lightGroup, "EmissiveLight_" + std::to_string(report.LightsSpawned),
                        report.LightsSpawned, xf);
                    Components::Light light{};
                    light.Type = Components::LightType::Point;
                    light.Color[0] = 1.0f;
                    light.Color[1] = 0.72f;
                    light.Color[2] = 0.35f;
                    light.Intensity = 8.0f * scale;
                    light.Range = 10.0f * scale;
                    light.CastsShadows = false;
                    world.AddComponentImmediate<Components::Light>(le, light);
                    ++report.LightsSpawned;
                }
            }
        }
    }

    if (!overrides.SurfacePropAsset.IsNull() && overrides.ScatterPropCount > 0)
    {
        std::vector<Mathematics::Vector3> candidates;
        for (int z = 1; z < kChunkSize - 1; ++z)
        {
            for (int x = 1; x < kChunkSize - 1; ++x)
            {
                for (int y = kChunkSize - 2; y >= 1; --y)
                {
                    const VoxelMaterialId mat = centerChunk->Get(x, y, z);
                    if (mat != kMaterialAir && centerChunk->Get(x, y + 1, z) == kMaterialAir)
                    {
                        if (mat == kMaterialTurf || mat == kMaterialSnow)
                        {
                            candidates.emplace_back(
                                (static_cast<float>(x) + 0.5f + centerShift) * scale,
                                static_cast<float>(y + 1) * scale,
                                (static_cast<float>(z) + 0.5f + centerShift) * scale);
                        }
                        break;
                    }
                }
            }
        }

        if (!candidates.empty())
        {
            const ECS::EntityHandle propGroup = CreateGroupEntity(world, rootEntity, "Props", 2);
            const int count = std::min(overrides.ScatterPropCount, static_cast<int>(candidates.size()));
            const std::size_t stride = std::max<std::size_t>(1u, candidates.size() / static_cast<std::size_t>(count));
            const Components::LocalBounds propBounds = MakeBounds({-0.5f, 0.0f, -0.5f}, {0.5f, 1.0f, 0.5f});
            for (int i = 0; i < count; ++i)
            {
                const std::size_t idx = (static_cast<std::size_t>(i) * stride) % candidates.size();
                const std::uint64_t h = HashMix(static_cast<std::uint64_t>(seed) * 1315423911ULL + static_cast<std::uint64_t>(i));
                const float yaw = static_cast<float>(h & 0xFFFFu) / 65535.0f * 6.2831853f;
                const Components::Transform xf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(candidates[idx]),
                    Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), yaw),
                    Mathematics::Vector3(scale, scale, scale));
                SpawnModelOrPrefab(world, registry, propGroup, "SurfaceProp_" + std::to_string(i), i,
                                   overrides.SurfacePropAsset, {}, xf, propBounds);
                ++report.PropsSpawned;
            }
        }
    }

    if (overrides.ExportSparseVolume)
    {
        const std::filesystem::path lsvPath =
            ExportSparseVolumeAsset(*centerChunk, settings.BiomeSeed, outputAssetDir, {});
        if (!lsvPath.empty())
        {
            report.SparseVolumePath = lsvPath;
            filesToRegister.push_back(lsvPath);
        }
    }

    if (!filesToRegister.empty())
    {
        if (registerAssets)
            registerAssets(filesToRegister);
        report.WrittenFiles = std::move(filesToRegister);
    }

    std::ostringstream summary;
    summary << "Spawned " << report.ChunksSpawned << " chunk(s), "
            << report.TrianglesGenerated << " tris, "
            << report.LightsSpawned << " light(s), "
            << report.PropsSpawned << " prop(s)";
    if (!report.SparseVolumePath.empty())
        summary << " | saved " << report.SparseVolumePath.filename().string();
    report.Summary = summary.str();
    return report;
}

} // namespace GameEngine::VoxelWorld
