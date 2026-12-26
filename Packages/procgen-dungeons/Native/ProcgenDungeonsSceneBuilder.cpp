#include "ProcgenDungeonsSceneBuilder.h"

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

namespace GameEngine::ProcgenDungeons
{
namespace
{

constexpr float kFloorThickness = 0.2f;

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

std::string MakePbrMaterialJson(const std::string& name, float r, float g, float b, float roughness, float metallic)
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{r, g, b, 1.0f};
    doc.properties["roughness"] = roughness;
    doc.properties["metallic"] = metallic;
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
    return GUID::Derive(GUID::Null(), "procgen-dungeons:" + path.generic_string());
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

struct ObjWriter
{
    std::ostringstream Vertices;
    std::ostringstream Uvs;
    std::ostringstream Normals;
    std::ostringstream Faces;
    std::uint32_t VertexCount = 0;

    ObjWriter()
    {
        Vertices << std::fixed << std::setprecision(4);
        Uvs << std::fixed << std::setprecision(4);
        Normals << std::fixed << std::setprecision(4);
    }

    void AddQuad(const Mathematics::Vector3& p0,
                 const Mathematics::Vector3& p1,
                 const Mathematics::Vector3& p2,
                 const Mathematics::Vector3& p3,
                 const Mathematics::Vector3& n,
                 Mathematics::Vector3& minPt,
                 Mathematics::Vector3& maxPt,
                 float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f)
    {
        const std::uint32_t base = VertexCount + 1u;
        const Mathematics::Vector3 pts[4] = {p0, p1, p2, p3};
        const float us[4] = {u0, u1, u1, u0};
        const float vs[4] = {v0, v0, v1, v1};
        for (int i = 0; i < 4; ++i)
        {
            ExpandBounds(minPt, maxPt, pts[i]);
            Vertices << "v " << pts[i].x << " " << pts[i].y << " " << pts[i].z << "\n";
            Uvs << "vt " << us[i] << " " << (1.0f - vs[i]) << "\n";
            Normals << "vn " << n.x << " " << n.y << " " << n.z << "\n";
        }
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << " "
              << (base + 1u) << "/" << (base + 1u) << "/" << (base + 1u) << "\n";
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 3u) << "/" << (base + 3u) << "/" << (base + 3u) << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << "\n";
        VertexCount += 4u;
    }

    void AddBox(float minX, float maxX, float minY, float maxY, float minZ, float maxZ,
                Mathematics::Vector3& minPt, Mathematics::Vector3& maxPt)
    {
        AddQuad({minX, maxY, minZ}, {maxX, maxY, minZ}, {maxX, maxY, maxZ}, {minX, maxY, maxZ},
                {0.0f, 1.0f, 0.0f}, minPt, maxPt);
        AddQuad({minX, minY, maxZ}, {maxX, minY, maxZ}, {maxX, minY, minZ}, {minX, minY, minZ},
                {0.0f, -1.0f, 0.0f}, minPt, maxPt);
        AddQuad({minX, minY, minZ}, {minX, maxY, minZ}, {minX, maxY, maxZ}, {minX, minY, maxZ},
                {-1.0f, 0.0f, 0.0f}, minPt, maxPt);
        AddQuad({maxX, minY, maxZ}, {maxX, maxY, maxZ}, {maxX, maxY, minZ}, {maxX, minY, minZ},
                {1.0f, 0.0f, 0.0f}, minPt, maxPt);
        AddQuad({maxX, minY, minZ}, {maxX, maxY, minZ}, {minX, maxY, minZ}, {minX, minY, minZ},
                {0.0f, 0.0f, -1.0f}, minPt, maxPt);
        AddQuad({minX, minY, maxZ}, {minX, maxY, maxZ}, {maxX, maxY, maxZ}, {maxX, minY, maxZ},
                {0.0f, 0.0f, 1.0f}, minPt, maxPt);
    }

    std::string Finish(const std::string& objectName, const std::string& materialName) const
    {
        return "o " + objectName + "\nusemtl " + materialName + "\n" +
               Vertices.str() + Uvs.str() + Normals.str() + Faces.str();
    }
};

bool HasWalkableNeighbor8(const Grid2D<DungeonCell>& grid, int x, int y)
{
    for (int dy = -1; dy <= 1; ++dy)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            if (dx == 0 && dy == 0)
                continue;
            const int nx = x + dx;
            const int ny = y + dy;
            if (nx >= 0 && ny >= 0 && nx < grid.GetWidth() && ny < grid.GetHeight() &&
                IsWalkableDungeonCell(grid.At(nx, ny)))
                return true;
        }
    }
    return false;
}

bool IsWallAt(const Grid2D<DungeonCell>& grid, int x, int y)
{
    if (x < 0 || y < 0 || x >= grid.GetWidth() || y >= grid.GetHeight())
        return true;
    return grid.At(x, y) == DungeonCell::Wall;
}

std::string BuildDoorFrameObj(float tileSize, float wallHeight,
                              Mathematics::Vector3& outMin, Mathematics::Vector3& outMax)
{
    outMin = Mathematics::Vector3(std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::max());
    outMax = Mathematics::Vector3(std::numeric_limits<float>::lowest(),
                                  std::numeric_limits<float>::lowest(),
                                  std::numeric_limits<float>::lowest());
    ObjWriter writer;
    const float halfW = tileSize * 0.5f;
    const float pillarW = tileSize * 0.16f;
    const float depth = tileSize * 0.22f;
    const float lintelH = wallHeight * 0.22f;
    const float doorH = std::max(1.8f, wallHeight - lintelH);
    // Left pillar, right pillar, and top lintel.
    writer.AddBox(-halfW, -halfW + pillarW, 0.0f, doorH, -depth * 0.5f, depth * 0.5f, outMin, outMax);
    writer.AddBox(halfW - pillarW, halfW, 0.0f, doorH, -depth * 0.5f, depth * 0.5f, outMin, outMax);
    writer.AddBox(-halfW, halfW, doorH, wallHeight, -depth * 0.5f, depth * 0.5f, outMin, outMax);
    return writer.Finish("DungeonDoor", "dungeon_door");
}

} // namespace

void DungeonSceneOverrides::Sanitize()
{
    TileSize = std::isfinite(TileSize) ? std::clamp(TileSize, 1.0f, 8.0f) : 3.0f;
    WallHeight = std::isfinite(WallHeight) ? std::clamp(WallHeight, 1.5f, 10.0f) : 3.5f;
    ReplacementScale = std::isfinite(ReplacementScale) ? std::clamp(ReplacementScale, 0.1f, 5.0f) : 1.0f;
}

DungeonConfig BuildDungeonConfig(const ProcgenDungeonsSettings& rawSettings)
{
    ProcgenDungeonsSettings settings = rawSettings;
    settings.Sanitize();

    DungeonConfig config{};
    config.Mode = settings.Mode;
    config.Width = settings.MapWidth;
    config.Height = settings.MapHeight;
    config.Seed = static_cast<std::uint64_t>(settings.Seed);
    config.MinRoomSize = 4;
    config.MaxRoomSize = 9;
    config.TargetRoomCount = settings.TargetRooms;
    config.RoomPadding = 2;
    config.LoopEdgeRatio = settings.LoopEdgeRatio;
    config.CavernFillProbability = settings.CavernFill;
    config.CavernIterations = settings.CavernIterations;
    config.MarkDoors = settings.MarkDoors;
    return config;
}

DungeonSceneSpawnReport SpawnDungeonInWorld(
    ECS::World& world,
    const ProcgenDungeonsSettings& rawSettings,
    const DungeonSceneOverrides& rawOverrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform)
{
    ProcgenDungeonsSettings settings = rawSettings;
    settings.Sanitize();
    DungeonSceneOverrides overrides = rawOverrides;
    overrides.Sanitize();

    const DungeonResult dungeon = GenerateDungeon(BuildDungeonConfig(settings));
    DungeonSceneSpawnReport report{};
    if (dungeon.Grid.GetWidth() <= 0 || dungeon.Grid.GetHeight() <= 0)
        return report;

    const float tile = overrides.TileSize;
    const float wallH = overrides.WallHeight;
    const float halfMapW = static_cast<float>(dungeon.Grid.GetWidth()) * 0.5f;
    const float halfMapH = static_cast<float>(dungeon.Grid.GetHeight()) * 0.5f;
    auto cellToWorld = [&](int cx, int cy) -> Mathematics::Vector3 {
        return Mathematics::Vector3(
            (static_cast<float>(cx) + 0.5f - halfMapW) * tile,
            0.0f,
            (static_cast<float>(cy) + 0.5f - halfMapH) * tile);
    };

    std::error_code ec;
    std::filesystem::create_directories(outputAssetDir, ec);
    const std::string seedPrefix = "dungeon_" + std::to_string(settings.Seed);

    const auto floorMatPath = outputAssetDir / "dungeon_floor.material";
    const auto wallMatPath = outputAssetDir / "dungeon_wall.material";
    const auto doorMatPath = outputAssetDir / "dungeon_door.material";
    const auto startMatPath = outputAssetDir / "dungeon_start.material";
    const auto endMatPath = outputAssetDir / "dungeon_end.material";
    if (WriteTextFile(floorMatPath, MakePbrMaterialJson("Dungeon Floor", 0.25f, 0.52f, 0.54f, 0.85f, 0.0f)))
        report.WrittenFiles.push_back(floorMatPath);
    if (WriteTextFile(wallMatPath, MakePbrMaterialJson("Dungeon Wall", 0.09f, 0.16f, 0.23f, 0.90f, 0.0f)))
        report.WrittenFiles.push_back(wallMatPath);
    if (WriteTextFile(doorMatPath, MakePbrMaterialJson("Dungeon Door", 0.48f, 0.34f, 0.22f, 0.70f, 0.0f)))
        report.WrittenFiles.push_back(doorMatPath);
    if (WriteTextFile(startMatPath, MakePbrMaterialJson("Dungeon Start", 0.22f, 0.71f, 0.42f, 0.50f, 0.0f)))
        report.WrittenFiles.push_back(startMatPath);
    if (WriteTextFile(endMatPath, MakePbrMaterialJson("Dungeon End", 0.94f, 0.12f, 0.08f, 0.35f, 0.4f)))
        report.WrittenFiles.push_back(endMatPath);

    std::vector<IntPoint> walkableCells;
    std::vector<IntPoint> wallCells;
    std::vector<IntPoint> doorCells;
    for (int y = 0; y < dungeon.Grid.GetHeight(); ++y)
    {
        for (int x = 0; x < dungeon.Grid.GetWidth(); ++x)
        {
            const DungeonCell cell = dungeon.Grid.At(x, y);
            if (IsWalkableDungeonCell(cell))
            {
                walkableCells.push_back({x, y});
                if (cell == DungeonCell::Door)
                    doorCells.push_back({x, y});
            }
            else if (HasWalkableNeighbor8(dungeon.Grid, x, y))
            {
                wallCells.push_back({x, y});
            }
        }
    }
    report.WalkableTiles = static_cast<int>(walkableCells.size());
    report.WallTiles = static_cast<int>(wallCells.size());

    const auto floorObjPath = outputAssetDir / (seedPrefix + "_floor.obj");
    Mathematics::Vector3 floorMin{}, floorMax{};
    if (overrides.FloorTileAsset.IsNull() && !walkableCells.empty())
    {
        floorMin = Mathematics::Vector3(std::numeric_limits<float>::max(),
                                        std::numeric_limits<float>::max(),
                                        std::numeric_limits<float>::max());
        floorMax = Mathematics::Vector3(std::numeric_limits<float>::lowest(),
                                        std::numeric_limits<float>::lowest(),
                                        std::numeric_limits<float>::lowest());
        ObjWriter writer;
        for (const IntPoint& p : walkableCells)
        {
            const Mathematics::Vector3 c = cellToWorld(p.X, p.Y);
            const float hw = tile * 0.5f;
            writer.AddQuad({c.x - hw, 0.02f, c.z - hw}, {c.x + hw, 0.02f, c.z - hw},
                           {c.x + hw, 0.02f, c.z + hw}, {c.x - hw, 0.02f, c.z + hw},
                           {0.0f, 1.0f, 0.0f}, floorMin, floorMax);
            writer.AddQuad({c.x - hw, -kFloorThickness, c.z + hw}, {c.x + hw, -kFloorThickness, c.z + hw},
                           {c.x + hw, -kFloorThickness, c.z - hw}, {c.x - hw, -kFloorThickness, c.z - hw},
                           {0.0f, -1.0f, 0.0f}, floorMin, floorMax);
        }
        if (WriteTextFile(floorObjPath, writer.Finish("DungeonFloor", "dungeon_floor")))
            report.WrittenFiles.push_back(floorObjPath);
    }

    const auto wallObjPath = outputAssetDir / (seedPrefix + "_walls.obj");
    Mathematics::Vector3 wallMin{}, wallMax{};
    if (overrides.WallTileAsset.IsNull() && !wallCells.empty())
    {
        wallMin = Mathematics::Vector3(std::numeric_limits<float>::max(),
                                       std::numeric_limits<float>::max(),
                                       std::numeric_limits<float>::max());
        wallMax = Mathematics::Vector3(std::numeric_limits<float>::lowest(),
                                       std::numeric_limits<float>::lowest(),
                                       std::numeric_limits<float>::lowest());
        ObjWriter writer;
        for (const IntPoint& p : wallCells)
        {
            const Mathematics::Vector3 c = cellToWorld(p.X, p.Y);
            const float hw = tile * 0.5f;
            const float x0 = c.x - hw;
            const float x1 = c.x + hw;
            const float z0 = c.z - hw;
            const float z1 = c.z + hw;
            // Top cap.
            writer.AddQuad({x0, wallH, z0}, {x1, wallH, z0}, {x1, wallH, z1}, {x0, wallH, z1},
                           {0.0f, 1.0f, 0.0f}, wallMin, wallMax);
            // Only emit side faces exposed to walkable space.
            if (!IsWallAt(dungeon.Grid, p.X - 1, p.Y))
                writer.AddQuad({x0, 0.0f, z1}, {x0, wallH, z1}, {x0, wallH, z0}, {x0, 0.0f, z0},
                               {-1.0f, 0.0f, 0.0f}, wallMin, wallMax);
            if (!IsWallAt(dungeon.Grid, p.X + 1, p.Y))
                writer.AddQuad({x1, 0.0f, z0}, {x1, wallH, z0}, {x1, wallH, z1}, {x1, 0.0f, z1},
                               {1.0f, 0.0f, 0.0f}, wallMin, wallMax);
            if (!IsWallAt(dungeon.Grid, p.X, p.Y - 1))
                writer.AddQuad({x0, 0.0f, z0}, {x0, wallH, z0}, {x1, wallH, z0}, {x1, 0.0f, z0},
                               {0.0f, 0.0f, -1.0f}, wallMin, wallMax);
            if (!IsWallAt(dungeon.Grid, p.X, p.Y + 1))
                writer.AddQuad({x1, 0.0f, z1}, {x1, wallH, z1}, {x0, wallH, z1}, {x0, 0.0f, z1},
                               {0.0f, 0.0f, 1.0f}, wallMin, wallMax);
        }
        if (WriteTextFile(wallObjPath, writer.Finish("DungeonWalls", "dungeon_wall")))
            report.WrittenFiles.push_back(wallObjPath);
    }

    const auto doorObjPath = outputAssetDir / "dungeon_door.obj";
    Mathematics::Vector3 doorMin{}, doorMax{};
    if (overrides.DoorAsset.IsNull() && !doorCells.empty())
    {
        if (WriteTextFile(doorObjPath, BuildDoorFrameObj(tile, wallH, doorMin, doorMax)))
            report.WrittenFiles.push_back(doorObjPath);
    }

    if (registerAssets && !report.WrittenFiles.empty())
        registerAssets(report.WrittenFiles);

    const GUID floorMatGuid = !overrides.FloorMaterialAsset.IsNull()
                                  ? overrides.FloorMaterialAsset
                                  : ResolveOrDeriveGuid(registry, floorMatPath);
    const GUID wallMatGuid = !overrides.WallMaterialAsset.IsNull()
                                 ? overrides.WallMaterialAsset
                                 : ResolveOrDeriveGuid(registry, wallMatPath);
    const GUID doorMatGuid = ResolveOrDeriveGuid(registry, doorMatPath);
    const GUID startMatGuid = ResolveOrDeriveGuid(registry, startMatPath);
    const GUID endMatGuid = ResolveOrDeriveGuid(registry, endMatPath);

    const Mathematics::Vector3 repScale(overrides.ReplacementScale,
                                        overrides.ReplacementScale,
                                        overrides.ReplacementScale);
    const Components::LocalBounds unitBounds{
        {{0.0f, 0.0f, 0.0f}, {tile * 0.5f, wallH * 0.5f, tile * 0.5f}}};

    report.RootEntity = CreateGroupEntity(world, {}, "Procgen Dungeon", 0, rootTransform);
    const ECS::EntityHandle floorsGroup = CreateGroupEntity(world, report.RootEntity, "Floors", 0);
    const ECS::EntityHandle wallsGroup = CreateGroupEntity(world, report.RootEntity, "Walls", 1);
    const ECS::EntityHandle doorsGroup = CreateGroupEntity(world, report.RootEntity, "Doors", 2);
    const ECS::EntityHandle markersGroup = CreateGroupEntity(world, report.RootEntity, "Markers", 3);

    if (!overrides.FloorTileAsset.IsNull())
    {
        int32_t order = 0;
        for (const IntPoint& p : walkableCells)
        {
            const auto xf = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3(cellToWorld(p.X, p.Y)),
                Mathematics::Quaternion::Identity(), repScale);
            SpawnModelOrPrefab(world, registry, floorsGroup,
                               "Floor_" + std::to_string(p.X) + "_" + std::to_string(p.Y),
                               order++, overrides.FloorTileAsset, overrides.FloorMaterialAsset, xf, unitBounds);
            ++report.ReplacedInstances;
        }
    }
    else if (!walkableCells.empty())
    {
        SpawnModelOrPrefab(world, registry, floorsGroup, "Dungeon_Floors", 0,
                           ResolveOrDeriveGuid(registry, floorObjPath), floorMatGuid,
                           Components::Transform{}, MakeBounds(floorMin, floorMax));
    }

    if (!overrides.WallTileAsset.IsNull())
    {
        int32_t order = 0;
        for (const IntPoint& p : wallCells)
        {
            const auto xf = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3(cellToWorld(p.X, p.Y)),
                Mathematics::Quaternion::Identity(), repScale);
            SpawnModelOrPrefab(world, registry, wallsGroup,
                               "Wall_" + std::to_string(p.X) + "_" + std::to_string(p.Y),
                               order++, overrides.WallTileAsset, overrides.WallMaterialAsset, xf, unitBounds);
            ++report.ReplacedInstances;
        }
    }
    else if (!wallCells.empty())
    {
        SpawnModelOrPrefab(world, registry, wallsGroup, "Dungeon_Walls", 0,
                           ResolveOrDeriveGuid(registry, wallObjPath), wallMatGuid,
                           Components::Transform{}, MakeBounds(wallMin, wallMax));
    }

    int32_t doorOrder = 0;
    const GUID procDoorGuid = ResolveOrDeriveGuid(registry, doorObjPath);
    for (const IntPoint& p : doorCells)
    {
        const bool wallsEastWest = IsWallAt(dungeon.Grid, p.X - 1, p.Y) && IsWallAt(dungeon.Grid, p.X + 1, p.Y);
        const float yaw = wallsEastWest ? 0.0f : (std::numbers::pi_v<float> * 0.5f);
        const bool replaced = !overrides.DoorAsset.IsNull();
        const auto xf = Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(cellToWorld(p.X, p.Y)),
            Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), yaw),
            replaced ? repScale : Mathematics::Vector3(1.0f, 1.0f, 1.0f));
        SpawnModelOrPrefab(world, registry, doorsGroup,
                           "Door_" + std::to_string(doorOrder), doorOrder,
                           replaced ? overrides.DoorAsset : procDoorGuid,
                           replaced ? GUID::Null() : doorMatGuid,
                           xf, replaced ? unitBounds : MakeBounds(doorMin, doorMax));
        if (replaced)
            ++report.ReplacedInstances;
        ++doorOrder;
        ++report.DoorsSpawned;
    }

    auto spawnMarker = [&](const std::string& label, const IntPoint& cell,
                           const GUID& overrideAsset, const GUID& matGuid, int32_t order) {
        const Mathematics::Vector3 pos = cellToWorld(cell.X, cell.Y);
        const bool replaced = !overrideAsset.IsNull();
        const Mathematics::Vector3 markerPos = replaced
                                                   ? pos
                                                   : Mathematics::Vector3(pos.x, 0.6f, pos.z);
        const Mathematics::Vector3 markerScale = replaced
                                                     ? repScale
                                                     : Mathematics::Vector3(tile * 0.35f, 1.2f, tile * 0.35f);
        const auto xf = Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(markerPos),
            Mathematics::Quaternion::Identity(), markerScale);
        Components::LocalBounds markerBounds{};
        markerBounds.Box.halfExtents = Mathematics::Vector3(0.5f, 0.5f, 0.5f);
        SpawnModelOrPrefab(world, registry, markersGroup, label, order,
                           replaced ? overrideAsset : Engine::Renderer::PrimitiveGenerator::CubeGuid(),
                           replaced ? GUID::Null() : matGuid, xf, markerBounds);
        if (replaced)
            ++report.ReplacedInstances;
    };
    spawnMarker("Dungeon_Start", dungeon.StartPoint, overrides.StartPropAsset, startMatGuid, 0);
    spawnMarker("Dungeon_End", dungeon.EndPoint, overrides.EndPropAsset, endMatGuid, 1);

    report.Summary = "Created dungeon: " + std::to_string(report.WalkableTiles) + " floor tiles, " +
                     std::to_string(report.WallTiles) + " perimeter walls, " +
                     std::to_string(report.DoorsSpawned) + " doors" +
                     (report.ReplacedInstances > 0
                          ? " (" + std::to_string(report.ReplacedInstances) + " replaced)."
                          : ".");
    return report;
}

} // namespace GameEngine::ProcgenDungeons
