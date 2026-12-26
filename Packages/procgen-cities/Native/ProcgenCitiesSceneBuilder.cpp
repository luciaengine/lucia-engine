#include "ProcgenCitiesSceneBuilder.h"

#include "CityTextures.h"
#include "AssetCore/AssetTypes.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Assets/LodAssetSettings.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/PhysicsBody.h"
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

constexpr float kRoadThickness = 0.015f;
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

std::string MakePbrMaterialJson(const std::string& name, float r, float g, float b, float roughness, float metallic,
                                const std::string& texture = {}, const GUID& textureId = {})
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{r, g, b, 1.0f};
    doc.properties["roughness"] = roughness;
    doc.properties["metallic"] = metallic;
    if (!texture.empty())
    {
        doc.texturePaths["albedoMap"] = texture;
        doc.textures["albedoMap"] = textureId.IsNull() ? texture : textureId.ToString();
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

void AddStaticBox(ECS::World& world, ECS::EntityHandle entity, const Mathematics::Vector3& halfExtents,
                  const Physics::PhysicsMaterial& material = {})
{
    Components::PhysicsBody body{};
    body.motionType = Physics::MotionType::Static;
    body.material = material;
    Components::PhysicsCollider collider{};
    collider.layer = Physics::Layers::Static;
    world.AddComponentImmediate(entity, body);
    world.AddComponentImmediate(entity, collider);
    world.AddComponentImmediate(entity, Components::BoxColliderShape{halfExtents.x, halfExtents.y, halfExtents.z});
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
        // The project OBJ loader preserves coordinates and UVs as written.
        const std::uint32_t base = VertexCount + 1u;
        const Mathematics::Vector3 pts[4] = {p0, p1, p2, p3};
        const float us[4] = {u0, u1, u1, u0};
        const float vs[4] = {v0, v0, v1, v1};
        for (int i = 0; i < 4; ++i)
        {
            Vertices << "v " << pts[i].x << " " << pts[i].y << " " << pts[i].z << "\n";
            Uvs << "vt " << us[i] << " " << (1.0f - vs[i]) << "\n";
            Normals << "vn " << n.x << " " << n.y << " " << n.z << "\n";
        }
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 1u) << "/" << (base + 1u) << "/" << (base + 1u) << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << "\n";
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << " "
              << (base + 3u) << "/" << (base + 3u) << "/" << (base + 3u) << "\n";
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

        const auto startRight = seg.Circuit ? a.CircuitRight : right;
        const auto endRight = seg.Circuit ? b.CircuitRight : right;
        // Extend ordinary ribbons under the adjoining cross street to close wedge gaps.
        const float overlap = seg.Circuit ? 0.0f : std::min(halfW * 0.4f, length * 0.25f);
        const auto start = a.Position - dir * overlap;
        const auto end = b.Position + dir * overlap;
        const float lift = kRoadThickness + (seg.Circuit ? 0.006f : seg.Tier == RoadTier::Highway ? 0.003f : 0.0f);
        const Mathematics::Vector3 aL(start.x - startRight.x * halfW, a.Elevation + lift, start.y - startRight.y * halfW);
        const Mathematics::Vector3 aR(start.x + startRight.x * halfW, a.Elevation + lift, start.y + startRight.y * halfW);
        const Mathematics::Vector3 bR(end.x + endRight.x * halfW, b.Elevation + lift, end.y + endRight.y * halfW);
        const Mathematics::Vector3 bL(end.x - endRight.x * halfW, b.Elevation + lift, end.y - endRight.y * halfW);

        ExpandBounds(outMin, outMax, aL);
        ExpandBounds(outMin, outMax, aR);
        ExpandBounds(outMin, outMax, bR);
        ExpandBounds(outMin, outMax, bL);

        writer.AddQuad(aR, aL, bL, bR, Mathematics::Vector3(0.0f, 1.0f, 0.0f),
                       0.0f, 0.0f, 1.0f, std::max(1.0f, std::round(length / 6.0f)));
    }

    return writer.Finish("CityRoads", "city_road");
}

std::string BuildBuildingObj(
    const GeneratedBuilding& building,
    const Mathematics::Vector2& pivotXZ,
    Mathematics::Vector3& outMin,
    Mathematics::Vector3& outMax,
    bool useAtlas)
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
        ss << "v " << local.x << " " << local.y << " " << local.z << "\n";
    }
    // Each facade quad is two independent triangles in bottom-left, top-left, top-right order.
    static constexpr int kU[] = {0, 0, 1, 0, 1, 1};
    static constexpr int kV[] = {1, 0, 0, 1, 0, 1};
    for (std::size_t i = 0; i < building.Mesh.Positions.size(); ++i)
    {
        if (!useAtlas)
        {
            const auto& p = building.Mesh.Positions[i];
            ss << "vt " << (p.x - pivotXZ.x) * 0.2f << " " << 1.0f - p.y * 0.2f << "\n";
            continue;
        }
        int tile = 0;
        switch (building.Mesh.TriangleTags[i / 3])
        {
        case MeshPartTag::Reveal: tile = 1; break;
        case MeshPartTag::Mullion: tile = 2; break;
        case MeshPartTag::Door: tile = 3; break;
        case MeshPartTag::Window: tile = 4 + static_cast<int>((building.Id + i / 6) % 4); break;
        default: break;
        }
        if (tile == 0)
        {
            const auto finish = building.Mesh.TriangleTags[i / 3] == MeshPartTag::Roof ? 0u : building.Id % 4;
            ss << "vt " << (finish % 2 + 0.5f) / 8.0f << " " << (finish / 2 + 0.5f) / 4.0f << "\n";
            continue;
        }
        const float u = (tile % 4 + 0.05f + 0.9f * kU[i % 6]) / 4.0f;
        const float v = (tile / 4 + 0.05f + 0.9f * kV[i % 6]) / 2.0f;
        ss << "vt " << u << " " << v << "\n";
    }
    for (const Mathematics::Vector3& n : building.Mesh.Normals)
    {
        ss << "vn " << n.x << " " << n.y << " " << n.z << "\n";
    }
    for (std::size_t i = 0; i + 2 < building.Mesh.Indices.size(); i += 3)
    {
        const std::uint32_t a = building.Mesh.Indices[i] + 1u;
        const std::uint32_t b = building.Mesh.Indices[i + 1] + 1u;
        const std::uint32_t c = building.Mesh.Indices[i + 2] + 1u;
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

    // Register the atlas before serializing its material so the binding uses the project GUID.
    const auto facade = outputAssetDir / "city_facades.png";
    const auto asphalt = outputAssetDir / "city_asphalt.png";
    if (!WriteFacadeAtlas(facade) || !WriteRoadSurface(asphalt))
    {
        report.Summary = "Could not write city textures. Check the generated asset folder.";
        return report;
    }
    report.WrittenFiles = {facade, asphalt};
    if (registerAssets)
        registerAssets(report.WrittenFiles);
    const GUID facadeId = registry ? registry->GetAssetGUID(facade) : GUID::Null();
    const GUID asphaltId = registry ? registry->GetAssetGUID(asphalt) : GUID::Null();
    if (registry && (facadeId.IsNull() || asphaltId.IsNull()))
    {
        report.Summary = "City texture import failed. Check the asset log before generating again.";
        return report;
    }
    const auto groundMatPath = outputAssetDir / "city_ground.material";
    if (WriteTextFile(groundMatPath, MakePbrMaterialJson("City Ground", 0.22f, 0.27f, 0.25f, 0.95f, 0.0f)))
        report.WrittenFiles.push_back(groundMatPath);
    const auto roadMatPath = outputAssetDir / "city_road.material";
    const auto commMatPath = outputAssetDir / "city_commercial.material";
    const auto resMatPath = outputAssetDir / "city_residential.material";
    const auto parkMatPath = outputAssetDir / "city_park.material";
    if (WriteTextFile(roadMatPath, MakePbrMaterialJson("City Road", 1.0f, 1.0f, 1.0f, 0.85f, 0.0f, asphalt.filename().string(), asphaltId)))
        report.WrittenFiles.push_back(roadMatPath);
    if (WriteTextFile(commMatPath, MakePbrMaterialJson("City Commercial", 0.49f, 0.54f, 0.60f, 0.45f, 0.15f, facade.filename().string(), facadeId)))
        report.WrittenFiles.push_back(commMatPath);
    if (WriteTextFile(resMatPath, MakePbrMaterialJson("City Residential", 0.79f, 0.70f, 0.61f, 0.78f, 0.0f, facade.filename().string(), facadeId)))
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
            if (!building.Mesh.IsValid() || !WriteTextFile(pb.ObjPath, BuildBuildingObj(building, pb.PivotXZ, bMin, bMax, overrides.BuildingMaterialAsset.IsNull())))
                continue;
            report.WrittenFiles.push_back(pb.ObjPath);
            pb.Bounds = MakeBounds(bMin, bMax);
        }
        pendingBuildings.push_back(std::move(pb));
    }

    if (registerAssets && !report.WrittenFiles.empty())
        registerAssets(report.WrittenFiles);

    // Simplifying the narrow window reveals can collapse the wall across an opening.
    // Preserve explicit import choices when regenerating a building.
    if (registry)
    {
        for (const auto& building : pendingBuildings)
        {
            if (building.Replaced || !LodAssetSettings::Load(*registry, building.ObjPath).UseGlobal)
                continue;
            registry->SetMetaValue(building.ObjPath, LodAssetSettings::kGenerateKey, "0");
            registry->SetMetaValue(building.ObjPath, LodAssetSettings::kUseGlobalKey, "0");
        }
    }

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
        if (!terrain)
        {
            // One continuous static deck avoids wheel impacts at ribbon boundaries.
            const float size = 2.0f * (std::max({std::abs(roadMin.x), std::abs(roadMin.z),
                                                  std::abs(roadMax.x), std::abs(roadMax.z)}) + 10.0f);
            const auto deck = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3({0.0f, -0.5f, 0.0f}),
                Mathematics::Quaternion::Identity(), {size, 1.0f, size});
            const auto ground = SpawnModelOrPrefab(world, registry, roadsGroup, "Driving Surface", 1,
                Engine::Renderer::PrimitiveGenerator::CubeGuid(), ResolveOrDeriveGuid(registry, groundMatPath),
                deck, MakeBounds({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}));
            // Use dry asphalt grip across the continuous circuit deck, including junctions.
            Physics::PhysicsMaterial surface{};
            if (settings.RaceCircuit)
                surface.friction = 1.0f;
            AddStaticBox(world, ground, {0.5f, 0.5f, 0.5f}, surface);
        }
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
            const auto entity = SpawnModelOrPrefab(world, registry, buildingsGroup, label, buildingOrder++,
                                                   meshGuid, matGuid, xf, pb.Bounds);
            const auto& footprint = pb.Building->Floors.front().Footprint;
            const float halfHeight = pb.Building->TotalHeight * 0.5f;
            const auto box = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3({0.0f, halfHeight, 0.0f}),
                Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, -pb.YawRad), {1.0f, 1.0f, 1.0f});
            AddStaticBox(world, CreateGroupEntity(world, entity, "Building Collision", 0, box),
                         {footprint.HalfWidth, halfHeight, footprint.HalfDepth});
        }
        ++report.BuildingsSpawned;
    }

    int32_t parkOrder = 0;
    for (const CityBlock& block : result.BlocksAndLots.Blocks)
    {
        if (block.Zone != ZoneType::Park || block.InsetBoundary.empty())
            continue;
        // A square inside the nearest boundary edge leaves the carriageway clear on angled blocks.
        float clearance = std::numeric_limits<float>::max();
        auto start = block.InsetBoundary.back();
        for (const auto& end : block.InsetBoundary)
        {
            const auto edge = end - start;
            const float lengthSquared = Dot2(edge, edge);
            const float t = lengthSquared > 0.0f
                                ? Math::Clamp01(Dot2(block.Centroid - start, edge) / lengthSquared)
                                : 0.0f;
            clearance = std::min(clearance, Length2(block.Centroid - (start + edge * t)));
            start = end;
        }
        const float size = clearance * 1.4f;
        if (size < 0.5f)
            continue;
        const Components::Transform parkXf = Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(
                Mathematics::Vector3(block.Centroid.x, kParkHeight * 0.5f, block.Centroid.y)),
            Mathematics::Quaternion::Identity(),
            Mathematics::Vector3(size, kParkHeight, size));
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
