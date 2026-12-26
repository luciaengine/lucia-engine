#include "ProcgenWorldsSceneBuilder.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Mathematics/Quaternion.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Scene/PrefabAuthoring.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numbers>
#include <sstream>

namespace GameEngine::ProcgenWorlds
{
namespace
{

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

bool WriteRgbaTga(const std::filesystem::path& path,
                  std::uint32_t width,
                  std::uint32_t height,
                  const std::vector<std::uint8_t>& rgba)
{
    if (width == 0 || height == 0 || rgba.size() < static_cast<std::size_t>(width) * height * 4u)
        return false;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;

    std::uint8_t header[18]{};
    header[2] = 2; // uncompressed true-color
    header[12] = static_cast<std::uint8_t>(width & 0xFFu);
    header[13] = static_cast<std::uint8_t>((width >> 8u) & 0xFFu);
    header[14] = static_cast<std::uint8_t>(height & 0xFFu);
    header[15] = static_cast<std::uint8_t>((height >> 8u) & 0xFFu);
    header[16] = 32;
    header[17] = 0x28; // top-left origin, 8-bit alpha
    out.write(reinterpret_cast<const char*>(header), sizeof(header));

    const std::size_t pixels = static_cast<std::size_t>(width) * height;
    std::vector<std::uint8_t> bgra(pixels * 4u);
    for (std::size_t i = 0; i < pixels; ++i)
    {
        bgra[i * 4u + 0u] = rgba[i * 4u + 2u];
        bgra[i * 4u + 1u] = rgba[i * 4u + 1u];
        bgra[i * 4u + 2u] = rgba[i * 4u + 0u];
        bgra[i * 4u + 3u] = rgba[i * 4u + 3u];
    }
    out.write(reinterpret_cast<const char*>(bgra.data()), static_cast<std::streamsize>(bgra.size()));
    return out.good();
}

void WriteColorToRgba(std::vector<std::uint8_t>& rgba, std::size_t pixelIdx, const ColorLinear& linear)
{
    const ColorSRGB srgb = linear.ToSRGB();
    rgba[pixelIdx * 4u + 0u] = static_cast<std::uint8_t>(std::clamp(srgb.r, 0.0f, 1.0f) * 255.0f + 0.5f);
    rgba[pixelIdx * 4u + 1u] = static_cast<std::uint8_t>(std::clamp(srgb.g, 0.0f, 1.0f) * 255.0f + 0.5f);
    rgba[pixelIdx * 4u + 2u] = static_cast<std::uint8_t>(std::clamp(srgb.b, 0.0f, 1.0f) * 255.0f + 0.5f);
    rgba[pixelIdx * 4u + 3u] = 255u;
}

std::string MakePbrMaterialJson(const std::string& name, float r, float g, float b, float roughness, float metallic)
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{r, g, b, 1.0f};
    doc.properties["roughness"] = roughness;
    doc.properties["metallic"] = metallic;
    return SerializeMaterialDocument(doc).dump(2) + "\n";
}

std::string MakeTexturedMaterialJson(const std::string& name,
                                     const std::filesystem::path& texPath,
                                     AssetRegistry* registry,
                                     float roughness)
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{1.0f, 1.0f, 1.0f, 1.0f};
    doc.properties["roughness"] = roughness;
    doc.properties["metallic"] = 0.0f;
    const std::string relName = texPath.filename().string();
    doc.texturePaths["albedoMap"] = relName;
    if (registry)
    {
        const GUID texGuid = registry->GetAssetGUID(texPath);
        if (!texGuid.IsNull())
            doc.textures["albedoMap"] = texGuid.ToString();
        else
            doc.textures["albedoMap"] = relName;
    }
    else
    {
        doc.textures["albedoMap"] = relName;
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
    return GUID::Derive(GUID::Null(), "procgen-worlds:" + path.generic_string());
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
    if (Engine::Renderer::PrimitiveGenerator::IsPrimitive(assetGuid))
        mr = Engine::Renderer::PrimitiveGenerator::MakePrimitiveMeshRenderer(
            EngineCore::GetInstance().GetRenderServices(), assetGuid, materialOverride);
    else
        mr.modelAssetGuid.Set(assetGuid);
    if (!materialOverride.IsNull())
        mr.materialAssetGuid.Set(materialOverride);
    world.AddComponentImmediate<Components::MeshRenderer>(entity, mr);
    world.AddComponentImmediate<Components::LocalBounds>(entity, fallbackBounds);
    return entity;
}

std::uint32_t HashMix(std::uint32_t value)
{
    value ^= value >> 16u;
    value *= 0x7FEB352Du;
    value ^= value >> 15u;
    value *= 0x846CA68Bu;
    value ^= value >> 16u;
    return value;
}

} // namespace

void WorldSceneOverrides::Sanitize()
{
    WorldSizeMeters = std::isfinite(WorldSizeMeters) ? std::clamp(WorldSizeMeters, 20.0f, 500.0f) : 120.0f;
    ElevationScaleMeters = std::isfinite(ElevationScaleMeters) ? std::clamp(ElevationScaleMeters, 2.0f, 120.0f) : 24.0f;
    PlanetRadiusMeters = std::isfinite(PlanetRadiusMeters) ? std::clamp(PlanetRadiusMeters, 4.0f, 200.0f) : 20.0f;
    PlanetReliefMeters = std::isfinite(PlanetReliefMeters) ? std::clamp(PlanetReliefMeters, 0.2f, 25.0f) : 2.5f;
    PropScatterCount = std::clamp(PropScatterCount, 0, 200);
    ReplacementScale = std::isfinite(ReplacementScale) ? std::clamp(ReplacementScale, 0.1f, 10.0f) : 1.0f;
}

WorldSceneSpawnReport SpawnWorldMapInWorld(
    ECS::World& world,
    const ProcgenWorldsSettings& rawSettings,
    const WorldSceneOverrides& rawOverrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform)
{
    ProcgenWorldsSettings settings = rawSettings;
    settings.Sanitize();
    WorldSceneOverrides overrides = rawOverrides;
    overrides.Sanitize();

    const WorldMapData map = GenerateWorldMap(settings.WorldMap);
    WorldSceneSpawnReport report{};
    report.Kind = WorldSpawnKind::WorldMapTerrain;
    if (!map.IsValid())
        return report;

    std::error_code ec;
    std::filesystem::create_directories(outputAssetDir, ec);
    const std::string seedPrefix = "world_" + std::to_string(settings.WorldMap.Seed);

    const std::uint32_t w = map.Width;
    const std::uint32_t h = map.Height;
    const float worldSize = overrides.WorldSizeMeters;
    const float elevScale = overrides.ElevationScaleMeters;
    const float seaY = settings.WorldMap.SeaLevel * elevScale;
    const float cellW = worldSize / static_cast<float>(std::max(1u, w - 1u));
    const float cellD = worldSize / static_cast<float>(std::max(1u, h - 1u));

    auto sampleHeight = [&](std::uint32_t x, std::uint32_t y) -> float {
        const std::uint32_t cx = std::min(x, w - 1u);
        const std::uint32_t cy = std::min(y, h - 1u);
        const std::uint32_t idx = map.CellIndex(cx, cy);
        const float riverCarve = std::min(0.08f, map.FlowAccumulation[idx] * 0.008f);
        return std::max(0.0f, map.Elevation[idx] - riverCarve) * elevScale;
    };

    // 1. Write biome texture (4x nearest upscale with river highlights).
    constexpr std::uint32_t kScale = 4u;
    const std::uint32_t texW = w * kScale;
    const std::uint32_t texH = h * kScale;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(texW) * texH * 4u, 255u);
    const ColorLinear riverColor(0.08f, 0.28f, 0.55f, 1.0f);
    for (std::uint32_t y = 0; y < texH; ++y)
    {
        const std::uint32_t sy = y / kScale;
        for (std::uint32_t x = 0; x < texW; ++x)
        {
            const std::uint32_t sx = x / kScale;
            const std::uint32_t idx = map.CellIndex(sx, sy);
            const ColorLinear color = (map.FlowAccumulation[idx] >= 6.0f && map.Biomes[idx] != WorldBiome::Ocean)
                                          ? riverColor
                                          : WorldBiomeColor(map.Biomes[idx]);
            WriteColorToRgba(rgba, static_cast<std::size_t>(y) * texW + x, color);
        }
    }
    const auto biomeTexPath = outputAssetDir / (seedPrefix + "_biomes.tga");
    if (WriteRgbaTga(biomeTexPath, texW, texH, rgba))
        report.WrittenFiles.push_back(biomeTexPath);

    // 2. Write displaced heightfield OBJ.
    std::ostringstream obj;
    obj << std::fixed << std::setprecision(4);
    obj << "o WorldTerrain\nusemtl world_terrain\n";
    Mathematics::Vector3 tMin(std::numeric_limits<float>::max(),
                              std::numeric_limits<float>::max(),
                              std::numeric_limits<float>::max());
    Mathematics::Vector3 tMax(std::numeric_limits<float>::lowest(),
                              std::numeric_limits<float>::lowest(),
                              std::numeric_limits<float>::lowest());

    for (std::uint32_t y = 0; y < h; ++y)
    {
        const float pz = -worldSize * 0.5f + static_cast<float>(y) * cellD;
        for (std::uint32_t x = 0; x < w; ++x)
        {
            const float px = -worldSize * 0.5f + static_cast<float>(x) * cellW;
            const float py = sampleHeight(x, y);
            ExpandBounds(tMin, tMax, {px, py, pz});
            obj << "v " << px << " " << py << " " << pz << "\n";
        }
    }
    for (std::uint32_t y = 0; y < h; ++y)
    {
        const float v = static_cast<float>(y) / static_cast<float>(std::max(1u, h - 1u));
        for (std::uint32_t x = 0; x < w; ++x)
        {
            const float u = static_cast<float>(x) / static_cast<float>(std::max(1u, w - 1u));
            obj << "vt " << u << " " << v << "\n";
        }
    }
    for (std::uint32_t y = 0; y < h; ++y)
    {
        for (std::uint32_t x = 0; x < w; ++x)
        {
            const float hL = sampleHeight(x > 0u ? x - 1u : 0u, y);
            const float hR = sampleHeight(x + 1u < w ? x + 1u : w - 1u, y);
            const float hD = sampleHeight(x, y > 0u ? y - 1u : 0u);
            const float hU = sampleHeight(x, y + 1u < h ? y + 1u : h - 1u);
            Mathematics::Vector3 n(hL - hR, 2.0f * std::min(cellW, cellD), hD - hU);
            const float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
            if (len > 1e-6f)
                n = n / len;
            else
                n = {0.0f, 1.0f, 0.0f};
            obj << "vn " << n.x << " " << n.y << " " << n.z << "\n";
        }
    }
    int triCount = 0;
    for (std::uint32_t y = 0; y + 1u < h; ++y)
    {
        for (std::uint32_t x = 0; x + 1u < w; ++x)
        {
            const std::uint32_t i00 = y * w + x + 1u;
            const std::uint32_t i10 = i00 + 1u;
            const std::uint32_t i01 = i00 + w;
            const std::uint32_t i11 = i01 + 1u;
            obj << "f " << i00 << "/" << i00 << "/" << i00 << " "
                << i01 << "/" << i01 << "/" << i01 << " "
                << i11 << "/" << i11 << "/" << i11 << "\n";
            obj << "f " << i00 << "/" << i00 << "/" << i00 << " "
                << i11 << "/" << i11 << "/" << i11 << " "
                << i10 << "/" << i10 << "/" << i10 << "\n";
            triCount += 2;
        }
    }
    report.VertexCount = static_cast<int>(w * h);
    report.TriangleCount = triCount;

    const auto terrainObjPath = outputAssetDir / (seedPrefix + "_terrain.obj");
    if (WriteTextFile(terrainObjPath, obj.str()))
        report.WrittenFiles.push_back(terrainObjPath);

    // 3. Ocean material and flat ocean plane.
    const auto oceanMatPath = outputAssetDir / "world_ocean.material";
    if (WriteTextFile(oceanMatPath, MakePbrMaterialJson("World Ocean", 0.12f, 0.36f, 0.55f, 0.15f, 0.0f)))
        report.WrittenFiles.push_back(oceanMatPath);
    const auto landmarkMatPath = outputAssetDir / "world_landmark.material";
    if (WriteTextFile(landmarkMatPath, MakePbrMaterialJson("World Landmark", 0.90f, 0.72f, 0.25f, 0.40f, 0.25f)))
        report.WrittenFiles.push_back(landmarkMatPath);

    // Register texture first so the terrain material binds its real GUID.
    if (registerAssets && !report.WrittenFiles.empty())
        registerAssets(report.WrittenFiles);

    const auto terrainMatPath = outputAssetDir / (seedPrefix + "_terrain.material");
    if (WriteTextFile(terrainMatPath, MakeTexturedMaterialJson("World Terrain", biomeTexPath, registry, 0.90f)))
    {
        report.WrittenFiles.push_back(terrainMatPath);
        if (registerAssets)
            registerAssets({terrainMatPath});
    }

    const GUID landMatGuid = !overrides.LandMaterialAsset.IsNull()
                                 ? overrides.LandMaterialAsset
                                 : ResolveOrDeriveGuid(registry, terrainMatPath);
    const GUID oceanMatGuid = !overrides.WaterMaterialAsset.IsNull()
                                  ? overrides.WaterMaterialAsset
                                  : ResolveOrDeriveGuid(registry, oceanMatPath);
    const GUID landmarkMatGuid = ResolveOrDeriveGuid(registry, landmarkMatPath);

    report.RootEntity = CreateGroupEntity(world, {}, "Procgen World Map", 0, rootTransform);
    SpawnModelOrPrefab(world, registry, report.RootEntity, "World_Terrain", 0,
                       ResolveOrDeriveGuid(registry, terrainObjPath), landMatGuid,
                       Components::Transform{}, MakeBounds(tMin, tMax));

    const auto oceanXf = Components::Transform::FromTRS(
        Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(0.0f, seaY, 0.0f)),
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3(worldSize, 1.0f, worldSize));
    const Components::LocalBounds planeBounds{{{}, {0.5f, 0.05f, 0.5f}}};
    SpawnModelOrPrefab(world, registry, report.RootEntity, "World_Ocean", 1,
                       Engine::Renderer::PrimitiveGenerator::PlaneGuid(), oceanMatGuid,
                       oceanXf, planeBounds);

    const ECS::EntityHandle landmarksGroup = CreateGroupEntity(world, report.RootEntity, "Landmarks", 2);
    const Mathematics::Vector3 repScale(overrides.ReplacementScale,
                                        overrides.ReplacementScale,
                                        overrides.ReplacementScale);
    int32_t landmarkOrder = 0;
    for (const VoronoiRegion& region : map.Regions)
    {
        if (!region.IsLand)
            continue;
        const std::uint32_t rx = static_cast<std::uint32_t>(std::clamp(static_cast<int>(region.Centroid.x + 0.5f), 0, static_cast<int>(w - 1u)));
        const std::uint32_t ry = static_cast<std::uint32_t>(std::clamp(static_cast<int>(region.Centroid.y + 0.5f), 0, static_cast<int>(h - 1u)));
        const float px = -worldSize * 0.5f + static_cast<float>(rx) * cellW;
        const float pz = -worldSize * 0.5f + static_cast<float>(ry) * cellD;
        const float py = sampleHeight(rx, ry);
        const bool replaced = !overrides.LandmarkAsset.IsNull();
        const auto xf = Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(px, replaced ? py : py + 1.5f, pz)),
            Mathematics::Quaternion::Identity(),
            replaced ? repScale : Mathematics::Vector3(1.2f, 3.0f, 1.2f));
        SpawnModelOrPrefab(world, registry, landmarksGroup,
                           "RegionLandmark_" + std::to_string(region.Id), landmarkOrder++,
                           replaced ? overrides.LandmarkAsset : Engine::Renderer::PrimitiveGenerator::CubeGuid(),
                           replaced ? GUID::Null() : landmarkMatGuid,
                           xf, Components::LocalBounds{{{}, {0.5f, 0.5f, 0.5f}}});
        ++report.LandmarksSpawned;
    }

    if (!overrides.BiomePropAsset.IsNull() && overrides.PropScatterCount > 0)
    {
        std::vector<std::uint32_t> landCells;
        for (std::uint32_t y = 0; y < h; ++y)
            for (std::uint32_t x = 0; x < w; ++x)
                if (map.Biomes[map.CellIndex(x, y)] != WorldBiome::Ocean)
                    landCells.push_back(map.CellIndex(x, y));

        if (!landCells.empty())
        {
            const ECS::EntityHandle propsGroup = CreateGroupEntity(world, report.RootEntity, "Props", 3);
            const int count = std::min(overrides.PropScatterCount, static_cast<int>(landCells.size()));
            for (int i = 0; i < count; ++i)
            {
                const std::uint32_t pick = HashMix(settings.WorldMap.Seed + static_cast<std::uint32_t>(i * 7919)) %
                                           static_cast<std::uint32_t>(landCells.size());
                const std::uint32_t cellIdx = landCells[pick];
                const std::uint32_t cx = cellIdx % w;
                const std::uint32_t cy = cellIdx / w;
                const float px = -worldSize * 0.5f + static_cast<float>(cx) * cellW;
                const float pz = -worldSize * 0.5f + static_cast<float>(cy) * cellD;
                const float py = sampleHeight(cx, cy);
                const float yaw = static_cast<float>(HashMix(cellIdx ^ settings.WorldMap.Seed) % 628u) * 0.01f;
                const auto xf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(px, py, pz)),
                    Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), yaw),
                    repScale);
                SpawnModelOrPrefab(world, registry, propsGroup,
                                   "BiomeProp_" + std::to_string(i), i,
                                   overrides.BiomePropAsset, {}, xf,
                                   Components::LocalBounds{{{}, {0.5f, 0.5f, 0.5f}}});
                ++report.PropsSpawned;
            }
        }
    }

    report.Summary = "Created world map: " + std::to_string(report.TriangleCount) + " tris, " +
                     std::to_string(report.LandmarksSpawned) + " landmarks" +
                     (report.PropsSpawned > 0
                          ? ", " + std::to_string(report.PropsSpawned) + " props."
                          : ".");
    return report;
}

WorldSceneSpawnReport SpawnPlanetInWorld(
    ECS::World& world,
    const ProcgenWorldsSettings& rawSettings,
    const WorldSceneOverrides& rawOverrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform)
{
    ProcgenWorldsSettings settings = rawSettings;
    settings.Sanitize();
    WorldSceneOverrides overrides = rawOverrides;
    overrides.Sanitize();

    const ProceduralPlanetData planet = GenerateProceduralPlanet(settings.Planet);
    WorldSceneSpawnReport report{};
    report.Kind = WorldSpawnKind::SphericalPlanet;
    if (!planet.IsValid())
        return report;

    std::error_code ec;
    std::filesystem::create_directories(outputAssetDir, ec);
    const std::string seedPrefix = "planet_" + std::to_string(settings.Planet.Seed);
    const float radius = overrides.PlanetRadiusMeters;
    const float relief = overrides.PlanetReliefMeters;

    // 1. Equirectangular biome texture.
    constexpr std::uint32_t kTexW = 256u;
    constexpr std::uint32_t kTexH = 128u;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(kTexW) * kTexH * 4u, 255u);
    for (std::uint32_t y = 0; y < kTexH; ++y)
    {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kTexH);
        const float lat = (0.5f - v) * std::numbers::pi_v<float>;
        const float cosLat = std::cos(lat);
        const float sinLat = std::sin(lat);
        for (std::uint32_t x = 0; x < kTexW; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kTexW);
            const float lon = (u - 0.5f) * 2.0f * std::numbers::pi_v<float>;
            const Mathematics::Vector3 dir(cosLat * std::cos(lon), sinLat, cosLat * std::sin(lon));
            const PlanetSample sample = SamplePlanetDirection(dir, settings.Planet, planet.ResolvedSeaLevel);
            WriteColorToRgba(rgba, static_cast<std::size_t>(y) * kTexW + x, PlanetBiomeColor(sample.Biome));
        }
    }
    const auto biomeTexPath = outputAssetDir / (seedPrefix + "_biomes.tga");
    if (WriteRgbaTga(biomeTexPath, kTexW, kTexH, rgba))
        report.WrittenFiles.push_back(biomeTexPath);

    // 2. Spherical displaced OBJ mesh.
    std::ostringstream obj;
    obj << std::fixed << std::setprecision(4);
    obj << "o ProceduralPlanet\nusemtl planet_surface\n";
    Mathematics::Vector3 pMin(std::numeric_limits<float>::max(),
                              std::numeric_limits<float>::max(),
                              std::numeric_limits<float>::max());
    Mathematics::Vector3 pMax(std::numeric_limits<float>::lowest(),
                              std::numeric_limits<float>::lowest(),
                              std::numeric_limits<float>::lowest());

    std::vector<Mathematics::Vector2> uv;
    uv.reserve(planet.Directions.size());
    for (std::size_t i = 0; i < planet.Directions.size(); ++i)
    {
        const auto& d = planet.Directions[i];
        const float r = radius + (planet.Radii[i] - 1.0f) * relief;
        const auto pos = d * r;
        ExpandBounds(pMin, pMax, pos);
        uv.emplace_back(std::atan2(d.z, d.x) / (2.0f * std::numbers::pi_v<float>) + 0.5f,
                        0.5f - std::asin(std::clamp(d.y, -1.0f, 1.0f)) / std::numbers::pi_v<float>);
        obj << "v " << pos.x << " " << pos.y << " " << pos.z << "\n";
        obj << "vn " << d.x << " " << d.y << " " << d.z << "\n";
    }

    // The biome texture already includes water. A separate water material gets disjoint
    // triangles sharing the land boundary, never a second sphere at the same depth.
    const bool splitWater = !overrides.WaterMaterialAsset.IsNull() || !overrides.LandMaterialAsset.IsNull();
    std::ostringstream landFaces;
    std::ostringstream waterFaces;
    std::uint32_t nextUv = 1;
    for (const PlanetTriangle& tri : planet.Triangles)
    {
        const auto center = (planet.Directions[tri.A] + planet.Directions[tri.B] + planet.Directions[tri.C])
                                .NormalizeOr(planet.Directions[tri.A]);
        const bool water = splitWater && SamplePlanetDirection(center, settings.Planet, planet.ResolvedSeaLevel).Biome == PlanetBiome::Ocean;
        auto& faces = water ? waterFaces : landFaces;
        const float low = std::min({uv[tri.A].x, uv[tri.B].x, uv[tri.C].x});
        const float high = std::max({uv[tri.A].x, uv[tri.B].x, uv[tri.C].x});
        faces << "f";
        for (const auto index : {tri.A, tri.B, tri.C})
        {
            // Unwrap each seam triangle locally before interpolation.
            float u = uv[index].x;
            if (high - low > 0.5f && u < 0.5f)
                u += 1.0f;
            obj << "vt " << u << " " << uv[index].y << "\n";
            faces << " " << index + 1 << "/" << nextUv++ << "/" << index + 1;
        }
        faces << "\n";
    }
    report.VertexCount = static_cast<int>(planet.Directions.size());
    report.TriangleCount = static_cast<int>(planet.Triangles.size());

    const auto planetObjPath = outputAssetDir / (seedPrefix + ".obj");
    const auto waterObjPath = outputAssetDir / (seedPrefix + "_ocean.obj");
    const auto oceanMatPath = outputAssetDir / "world_ocean.material";
    const bool hasLand = landFaces.tellp() > 0;
    const bool hasWater = waterFaces.tellp() > 0;
    if (hasLand && WriteTextFile(planetObjPath, obj.str() + landFaces.str()))
        report.WrittenFiles.push_back(planetObjPath);
    if (hasWater && WriteTextFile(waterObjPath, obj.str() + waterFaces.str()))
        report.WrittenFiles.push_back(waterObjPath);
    if (hasWater && WriteTextFile(oceanMatPath, MakePbrMaterialJson("World Ocean", 0.12f, 0.36f, 0.55f, 0.15f, 0.0f)))
        report.WrittenFiles.push_back(oceanMatPath);

    if (registerAssets && !report.WrittenFiles.empty())
        registerAssets(report.WrittenFiles);

    const auto planetMatPath = outputAssetDir / (seedPrefix + ".material");
    if (WriteTextFile(planetMatPath, MakeTexturedMaterialJson("Procedural Planet", biomeTexPath, registry, 0.85f)))
    {
        report.WrittenFiles.push_back(planetMatPath);
        if (registerAssets)
            registerAssets({planetMatPath});
    }

    const GUID landMatGuid = !overrides.LandMaterialAsset.IsNull()
                                 ? overrides.LandMaterialAsset
                                 : ResolveOrDeriveGuid(registry, planetMatPath);
    report.RootEntity = CreateGroupEntity(world, {}, "Procgen Planet", 0, rootTransform);
    const auto center = Mathematics::WorldPosition::FromVector3({0.0f, -pMin.y + 0.5f, 0.0f});
    const auto surface = Components::Transform::FromTRS(center, Mathematics::Quaternion::Identity(), {1.0f, 1.0f, 1.0f});
    if (hasLand)
        SpawnModelOrPrefab(world, registry, report.RootEntity, "Planet_Surface", 0,
                           ResolveOrDeriveGuid(registry, planetObjPath), landMatGuid, surface, MakeBounds(pMin, pMax));
    if (hasWater)
    {
        const GUID oceanMatGuid = !overrides.WaterMaterialAsset.IsNull()
                                      ? overrides.WaterMaterialAsset
                                      : ResolveOrDeriveGuid(registry, oceanMatPath);
        SpawnModelOrPrefab(world, registry, report.RootEntity, "Planet_Ocean", 1,
                           ResolveOrDeriveGuid(registry, waterObjPath), oceanMatGuid, surface, MakeBounds(pMin, pMax));
    }

    if (!overrides.LandmarkAsset.IsNull())
    {
        const ECS::EntityHandle landmarksGroup = CreateGroupEntity(world, report.RootEntity, "Landmarks", 2, surface);
        const Mathematics::Vector3 repScale(overrides.ReplacementScale,
                                            overrides.ReplacementScale,
                                            overrides.ReplacementScale);
        const std::size_t step = std::max<std::size_t>(1u, planet.Directions.size() / 8u);
        for (std::size_t i = 0; i < planet.Directions.size() && report.LandmarksSpawned < 8; i += step)
        {
            if (planet.Biomes[i] == PlanetBiome::Ocean)
                continue;
            const Mathematics::Vector3& d = planet.Directions[i];
            const float r = radius + (planet.Radii[i] - 1.0f) * relief;
            const Mathematics::Vector3 pos(d.x * r, d.y * r, d.z * r);
            const auto xf = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3(pos),
                Mathematics::Quaternion::Identity(),
                repScale);
            SpawnModelOrPrefab(world, registry, landmarksGroup,
                               "PlanetLandmark_" + std::to_string(report.LandmarksSpawned),
                               report.LandmarksSpawned,
                               overrides.LandmarkAsset, {}, xf,
                               Components::LocalBounds{{{}, {0.5f, 0.5f, 0.5f}}});
            ++report.LandmarksSpawned;
        }
    }

    report.Summary = "Created planet: " + std::to_string(report.VertexCount) + " verts, " +
                     std::to_string(report.TriangleCount) + " tris" +
                     (report.LandmarksSpawned > 0
                          ? ", " + std::to_string(report.LandmarksSpawned) + " landmarks."
                          : ".");
    return report;
}

} // namespace GameEngine::ProcgenWorlds
