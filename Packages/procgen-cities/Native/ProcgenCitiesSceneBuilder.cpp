#include "ProcgenCitiesSceneBuilder.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "ECS/ECSTemplates.h"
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
#include <sstream>
#include <unordered_map>

namespace GameEngine::ProcgenCities
{
namespace
{

constexpr float kRoadThickness = 0.15f;
constexpr float kParkHeight = 0.12f;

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
    return GUID::Derive(GUID::Null(), "procgen-cities:" + path.generic_string());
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
                 float u0, float v0, float u1, float v1)
    {
        // Convert Lucia LH coordinates to standard RH OBJ (mirror Z and flip triangle winding).
        const std::uint32_t base = VertexCount + 1u;
        const Mathematics::Vector3 pts[4] = {p0, p1, p2, p3};
        const float us[4] = {u0, u1, u1, u0};
        const float vs[4] = {v0, v0, v1, v1};
        for (int i = 0; i < 4; ++i)
        {
            Vertices << "v " << pts[i].x << " " << pts[i].y << " " << -pts[i].z << "\n";
            Uvs << "vt " << us[i] << " " << (1.0f - vs[i]) << "\n";
            Normals << "vn " << n.x << " " << n.y << " " << -n.z << "\n";
        }
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << " "
              << (base + 1u) << "/" << (base + 1u) << "/" << (base + 1u) << "\n";
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 3u) << "/" << (base + 3u) << "/" << (base + 3u) << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << "\n";
        VertexCount += 4u;
    }

    std::string Finish(const std::string& objectName, const std::string& materialName) const
    {
        return "o " + objectName + "\nusemtl " + materialName + "\n" +
               Vertices.str() + Uvs.str() + Normals.str() + Faces.str();
    }
};

} // namespace

void CitySceneOverrides::Sanitize()
{
    ReplacementScale = ClampFinite(ReplacementScale, 0.1f, 5.0f, 1.0f);
    MaxBuildings = std::clamp(MaxBuildings, 10, 200);
}

std::string BuildRoadNetworkObj(
    const RoadGraph& roads,
    const LaneGraphParams& lanes,
    Mathematics::Vector3& outMin,
    Mathematics::Vector3& outMax)
{
    outMin = Mathematics::Vector3(std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::max());
    outMax = Mathematics::Vector3(std::numeric_limits<float>::lowest(),
                                  std::numeric_limits<float>::lowest(),
                                  std::numeric_limits<float>::lowest());

    std::unordered_map<std::uint32_t, const RoadNode*> nodeMap;
    nodeMap.reserve(roads.Nodes.size());
    for (const RoadNode& node : roads.Nodes)
        nodeMap.emplace(node.Id, &node);

    ObjWriter writer;
    for (const RoadSegment& seg : roads.Segments)
    {
        const auto sIt = nodeMap.find(seg.StartNode);
        const auto eIt = nodeMap.find(seg.EndNode);
        if (sIt == nodeMap.end() || eIt == nodeMap.end())
            continue;
        const RoadNode& a = *sIt->second;
        const RoadNode& b = *eIt->second;
        const Mathematics::Vector2 delta = b.Position - a.Position;
        const float length = Length2(delta);
        if (length < 0.05f)
            continue;

        const Mathematics::Vector2 dir = delta / length;
        const Mathematics::Vector2 right = PerpRight(dir);
        const int lanesPerSide = (seg.Tier == RoadTier::Highway)
                                     ? std::max(1, lanes.HighwayLanesPerDirection)
                                     : std::max(1, lanes.LocalLanesPerDirection);
        const float width = std::max(seg.Tier == RoadTier::Highway ? 9.0f : 5.5f,
                                     static_cast<float>(lanesPerSide * 2) * lanes.LaneWidth);
        const float halfW = width * 0.5f;

        const Mathematics::Vector3 aL(a.Position.x - right.x * halfW, a.Elevation + kRoadThickness, a.Position.y - right.y * halfW);
        const Mathematics::Vector3 aR(a.Position.x + right.x * halfW, a.Elevation + kRoadThickness, a.Position.y + right.y * halfW);
        const Mathematics::Vector3 bR(b.Position.x + right.x * halfW, b.Elevation + kRoadThickness, b.Position.y + right.y * halfW);
        const Mathematics::Vector3 bL(b.Position.x - right.x * halfW, b.Elevation + kRoadThickness, b.Position.y - right.y * halfW);

        ExpandBounds(outMin, outMax, aL);
        ExpandBounds(outMin, outMax, aR);
        ExpandBounds(outMin, outMax, bR);
        ExpandBounds(outMin, outMax, bL);

        writer.AddQuad(aL, aR, bR, bL, Mathematics::Vector3(0.0f, 1.0f, 0.0f),
                       0.0f, 0.0f, 1.0f, length / std::max(1.0f, width));
    }

    return writer.Finish("CityRoads", "city_road");
}

std::string BuildBuildingObj(
    const GeneratedBuilding& building,
    const Mathematics::Vector2& pivotXZ,
    Mathematics::Vector3& outMin,
    Mathematics::Vector3& outMax)
{
    outMin = Mathematics::Vector3(std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::max());
    outMax = Mathematics::Vector3(std::numeric_limits<float>::lowest(),
                                  std::numeric_limits<float>::lowest(),
                                  std::numeric_limits<float>::lowest());

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(4);
    ss << "o Building_" << building.Id << "\n";
    ss << "usemtl building\n";

    for (const Mathematics::Vector3& pos : building.Mesh.Positions)
    {
        const Mathematics::Vector3 local(pos.x - pivotXZ.x, pos.y, pos.z - pivotXZ.y);
        ExpandBounds(outMin, outMax, local);
        ss << "v " << local.x << " " << local.y << " " << -local.z << "\n";
    }
    for (const Mathematics::Vector3& pos : building.Mesh.Positions)
    {
        const Mathematics::Vector3 local(pos.x - pivotXZ.x, pos.y, pos.z - pivotXZ.y);
        ss << "vt " << (local.x * 0.2f) << " " << (1.0f - local.y * 0.2f) << "\n";
    }
    for (const Mathematics::Vector3& n : building.Mesh.Normals)
    {
        ss << "vn " << n.x << " " << n.y << " " << -n.z << "\n";
    }
    for (std::size_t i = 0; i + 2 < building.Mesh.Indices.size(); i += 3)
    {
        const std::uint32_t a = building.Mesh.Indices[i] + 1u;
        const std::uint32_t b = building.Mesh.Indices[i + 2] + 1u;
        const std::uint32_t c = building.Mesh.Indices[i + 1] + 1u;
        ss << "f " << a << "/" << a << "/" << a << " "
           << b << "/" << b << "/" << b << " "
           << c << "/" << c << "/" << c << "\n";
    }
    return ss.str();
}

CitySceneSpawnReport SpawnCityInWorld(
    ECS::World& world,
    const CitySettings& rawSettings,
    const CitySceneOverrides& rawOverrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform,
    const TerrainQuery& terrain)
{
    CitySettings settings = rawSettings;
    settings.Sanitize();
    CitySceneOverrides overrides = rawOverrides;
    overrides.Sanitize();

    const CityGenerationResult result = GenerateCityPipeline(settings, terrain);
    CitySceneSpawnReport report{};

    const std::string seedPrefix = "city_" + std::to_string(settings.Seed);
    std::error_code ec;
    std::filesystem::create_directories(outputAssetDir, ec);

    // 1. Write default materials and road mesh before registering in one batch.
    const auto roadMatPath = outputAssetDir / "city_road.material";
    const auto commMatPath = outputAssetDir / "city_commercial.material";
    const auto resMatPath = outputAssetDir / "city_residential.material";
    const auto parkMatPath = outputAssetDir / "city_park.material";
    if (WriteTextFile(roadMatPath, MakePbrMaterialJson("City Road", 0.18f, 0.19f, 0.21f, 0.85f, 0.0f)))
        report.WrittenFiles.push_back(roadMatPath);
    if (WriteTextFile(commMatPath, MakePbrMaterialJson("City Commercial", 0.49f, 0.54f, 0.60f, 0.45f, 0.15f)))
        report.WrittenFiles.push_back(commMatPath);
    if (WriteTextFile(resMatPath, MakePbrMaterialJson("City Residential", 0.79f, 0.70f, 0.61f, 0.78f, 0.0f)))
        report.WrittenFiles.push_back(resMatPath);
    if (WriteTextFile(parkMatPath, MakePbrMaterialJson("City Park", 0.29f, 0.48f, 0.30f, 0.90f, 0.0f)))
        report.WrittenFiles.push_back(parkMatPath);

    Mathematics::Vector3 roadMin{}, roadMax{};
    const auto roadsObjPath = outputAssetDir / (seedPrefix + "_roads.obj");
    if (!result.Roads.Segments.empty())
    {
        const std::string roadObj = BuildRoadNetworkObj(result.Roads, settings.Lanes, roadMin, roadMax);
        if (WriteTextFile(roadsObjPath, roadObj))
        {
            report.WrittenFiles.push_back(roadsObjPath);
            report.RoadSegmentsBuilt = static_cast<int>(result.Roads.Segments.size());
        }
    }

    // 2. Map lot ids for building pivot and frontage yaw.
    std::unordered_map<std::uint32_t, const BuildingLot*> lotMap;
    lotMap.reserve(result.BlocksAndLots.Lots.size());
    for (const BuildingLot& lot : result.BlocksAndLots.Lots)
        lotMap.emplace(lot.Id, &lot);

    struct PendingBuilding
    {
        const GeneratedBuilding* Building = nullptr;
        Mathematics::Vector2 PivotXZ{};
        float YawRad = 0.0f;
        bool Replaced = false;
        GUID ReplacementAsset{};
        std::filesystem::path ObjPath;
        Components::LocalBounds Bounds{};
    };
    std::vector<PendingBuilding> pendingBuildings;
    const std::size_t buildingLimit = std::min<std::size_t>(result.Buildings.size(), static_cast<std::size_t>(overrides.MaxBuildings));
    pendingBuildings.reserve(buildingLimit);

    for (std::size_t i = 0; i < buildingLimit; ++i)
    {
        const GeneratedBuilding& building = result.Buildings[i];
        PendingBuilding pb{};
        pb.Building = &building;
        if (const auto lotIt = lotMap.find(building.LotId); lotIt != lotMap.end())
        {
            pb.PivotXZ = lotIt->second->Footprint.Center;
            pb.YawRad = lotIt->second->FrontageAngleRadians;
        }
        else if (!building.Mesh.Positions.empty())
        {
            Mathematics::Vector3 sum(0.0f, 0.0f, 0.0f);
            for (const auto& p : building.Mesh.Positions)
                sum = sum + p;
            sum = sum / static_cast<float>(building.Mesh.Positions.size());
            pb.PivotXZ = Mathematics::Vector2(sum.x, sum.z);
        }

        const GUID overrideAsset = (building.Zone == ZoneType::Commercial)
                                       ? overrides.CommercialBuildingAsset
                                       : overrides.ResidentialBuildingAsset;
        if (!overrideAsset.IsNull())
        {
            pb.Replaced = true;
            pb.ReplacementAsset = overrideAsset;
            pb.Bounds.Box.halfExtents = Mathematics::Vector3(4.0f, building.TotalHeight * 0.5f, 4.0f);
            pb.Bounds.Box.center = Mathematics::Vector3(0.0f, building.TotalHeight * 0.5f, 0.0f);
        }
        else
        {
            Mathematics::Vector3 bMin{}, bMax{};
            pb.ObjPath = outputAssetDir / (seedPrefix + "_bldg_" + std::to_string(building.Id) + ".obj");
            if (!building.Mesh.IsValid() || !WriteTextFile(pb.ObjPath, BuildBuildingObj(building, pb.PivotXZ, bMin, bMax)))
                continue;
            report.WrittenFiles.push_back(pb.ObjPath);
            pb.Bounds = MakeBounds(bMin, bMax);
        }
        pendingBuildings.push_back(std::move(pb));
    }

    if (registerAssets && !report.WrittenFiles.empty())
        registerAssets(report.WrittenFiles);

    const GUID roadMatGuid = !overrides.RoadMaterialAsset.IsNull()
                                 ? overrides.RoadMaterialAsset
                                 : ResolveOrDeriveGuid(registry, roadMatPath);
    const GUID commMatGuid = !overrides.BuildingMaterialAsset.IsNull()
                                 ? overrides.BuildingMaterialAsset
                                 : ResolveOrDeriveGuid(registry, commMatPath);
    const GUID resMatGuid = !overrides.BuildingMaterialAsset.IsNull()
                                ? overrides.BuildingMaterialAsset
                                : ResolveOrDeriveGuid(registry, resMatPath);
    const GUID parkMatGuid = ResolveOrDeriveGuid(registry, parkMatPath);

    // 3. Create scene hierarchy.
    report.RootEntity = CreateGroupEntity(world, {}, "Procgen City", 0, rootTransform);
    const ECS::EntityHandle roadsGroup = CreateGroupEntity(world, report.RootEntity, "Roads", 0);
    const ECS::EntityHandle buildingsGroup = CreateGroupEntity(world, report.RootEntity, "Buildings", 1);
    const ECS::EntityHandle parksGroup = CreateGroupEntity(world, report.RootEntity, "Parks", 2);

    if (report.RoadSegmentsBuilt > 0)
    {
        const GUID roadMeshGuid = ResolveOrDeriveGuid(registry, roadsObjPath);
        Components::Transform xf{};
        SpawnModelOrPrefab(world, registry, roadsGroup, "City_Roads", 0, roadMeshGuid, roadMatGuid,
                           xf, MakeBounds(roadMin, roadMax));
    }

    int32_t buildingOrder = 0;
    for (const PendingBuilding& pb : pendingBuildings)
    {
        const std::string zoneName = std::string(ZoneTypeLabel(pb.Building->Zone));
        const std::string label = "Building_" + zoneName + "_" + std::to_string(pb.Building->Id);
        const auto pos = Mathematics::WorldPosition::FromVector3(
            Mathematics::Vector3(pb.PivotXZ.x, 0.0f, pb.PivotXZ.y));
        if (pb.Replaced)
        {
            const Components::Transform xf = Components::Transform::FromTRS(
                pos,
                Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), pb.YawRad),
                Mathematics::Vector3(overrides.ReplacementScale, overrides.ReplacementScale, overrides.ReplacementScale));
            SpawnModelOrPrefab(world, registry, buildingsGroup, label, buildingOrder++,
                               pb.ReplacementAsset, overrides.BuildingMaterialAsset, xf, pb.Bounds);
            ++report.ReplacedBuildingsSpawned;
        }
        else
        {
            const Components::Transform xf = Components::Transform::FromTRS(
                pos, Mathematics::Quaternion::Identity(), Mathematics::Vector3(1.0f, 1.0f, 1.0f));
            const GUID meshGuid = ResolveOrDeriveGuid(registry, pb.ObjPath);
            const GUID matGuid = (pb.Building->Zone == ZoneType::Commercial) ? commMatGuid : resMatGuid;
            SpawnModelOrPrefab(world, registry, buildingsGroup, label, buildingOrder++,
                               meshGuid, matGuid, xf, pb.Bounds);
        }
        ++report.BuildingsSpawned;
    }

    int32_t parkOrder = 0;
    for (const CityBlock& block : result.BlocksAndLots.Blocks)
    {
        if (block.Zone != ZoneType::Park || block.InsetBoundary.empty())
            continue;
        float minX = block.InsetBoundary[0].x;
        float maxX = minX;
        float minZ = block.InsetBoundary[0].y;
        float maxZ = minZ;
        for (const auto& p : block.InsetBoundary)
        {
            minX = std::min(minX, p.x);
            maxX = std::max(maxX, p.x);
            minZ = std::min(minZ, p.y);
            maxZ = std::max(maxZ, p.y);
        }
        const float sizeX = std::max(2.0f, maxX - minX);
        const float sizeZ = std::max(2.0f, maxZ - minZ);
        const Components::Transform parkXf = Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(
                Mathematics::Vector3(block.Centroid.x, kParkHeight * 0.5f, block.Centroid.y)),
            Mathematics::Quaternion::Identity(),
            Mathematics::Vector3(sizeX, kParkHeight, sizeZ));
        Components::LocalBounds unitBounds{};
        unitBounds.Box.halfExtents = Mathematics::Vector3(0.5f, 0.5f, 0.5f);
        SpawnModelOrPrefab(world, registry, parksGroup,
                           "Park_" + std::to_string(block.Id), parkOrder++,
                           Engine::Renderer::PrimitiveGenerator::CubeGuid(), parkMatGuid,
                           parkXf, unitBounds);

        if (!overrides.ParkPropAsset.IsNull())
        {
            const Components::Transform propXf = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3(
                    Mathematics::Vector3(block.Centroid.x, kParkHeight, block.Centroid.y)),
                Mathematics::Quaternion::Identity(),
                Mathematics::Vector3(overrides.ReplacementScale, overrides.ReplacementScale, overrides.ReplacementScale));
            SpawnModelOrPrefab(world, registry, parksGroup,
                               "ParkProp_" + std::to_string(block.Id), parkOrder++,
                               overrides.ParkPropAsset, {}, propXf, unitBounds);
        }
        ++report.ParksSpawned;
    }

    report.Summary = "Created city: " + std::to_string(report.RoadSegmentsBuilt) + " roads, " +
                     std::to_string(report.BuildingsSpawned) + " buildings (" +
                     std::to_string(report.ReplacedBuildingsSpawned) + " replaced), " +
                     std::to_string(report.ParksSpawned) + " parks.";
    return report;
}

} // namespace GameEngine::ProcgenCities
