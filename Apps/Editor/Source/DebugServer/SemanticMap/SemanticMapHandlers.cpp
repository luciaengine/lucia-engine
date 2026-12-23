#include "DebugServer/SemanticMap/SemanticMapHandlers.h"

#include "AssetCore/GUID.h"
#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Assets/ModelAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "DebugServer/EditorDebugServer.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/LevelDesign/LevelMeshConversion.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "LevelDesign/MeshOps.h"
#include "LevelDesign/SemanticWorldMap.h"
#include "Mathematics/Quaternion.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsCollider.h"
#include "PlayMode/PlayModeManager.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Scene/SceneEditorController.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine
{
namespace
{

using json = nlohmann::json;
using Editor::RefuseRequest;
using LevelDesign::SemanticCell;
using LevelDesign::SemanticCellKind;
using LevelDesign::SemanticChunkBuild;
using LevelDesign::SemanticChunkCoord;
using LevelDesign::SemanticWorldMap;
using LevelDesign::SemanticWorldMapConfig;

constexpr std::string_view kRootName = "SemanticWorld";

bool ParseCellKind(const std::string& name, SemanticCellKind& outKind)
{
    if (name == "empty") { outKind = SemanticCellKind::Empty; return true; }
    if (name == "grass") { outKind = SemanticCellKind::Grass; return true; }
    if (name == "road") { outKind = SemanticCellKind::Road; return true; }
    if (name == "sidewalk") { outKind = SemanticCellKind::Sidewalk; return true; }
    if (name == "building") { outKind = SemanticCellKind::Building; return true; }
    if (name == "trees") { outKind = SemanticCellKind::Trees; return true; }
    if (name == "water") { outKind = SemanticCellKind::Water; return true; }
    if (name == "plaza") { outKind = SemanticCellKind::Plaza; return true; }
    if (name == "props") { outKind = SemanticCellKind::Props; return true; }
    return false;
}

SemanticCell ReadCell(const json& params)
{
    SemanticCell cell{};
    const std::string kindStr = params.value("kind", "grass");
    if (!ParseCellKind(kindStr, cell.Kind))
        throw std::invalid_argument("Unknown semantic cell kind: " + kindStr);
    cell.ElevationMeters = params.value("elevation", 0.0f);
    cell.Stories = static_cast<uint8>(std::clamp(params.value("stories", 2), 1, 255));
    cell.Variant = static_cast<uint8>(std::clamp(params.value("variant", 0), 0, 255));
    return cell;
}

SemanticWorldMapConfig ReadConfig(const json& params)
{
    SemanticWorldMapConfig cfg{};
    if (!params.contains("config") || !params["config"].is_object())
        return cfg;
    const json& c = params["config"];
    cfg.CellSizeMeters = c.value("cellSizeMeters", cfg.CellSizeMeters);
    cfg.ChunkCells = c.value("chunkCells", cfg.ChunkCells);
    cfg.StoryHeightMeters = c.value("storyHeightMeters", cfg.StoryHeightMeters);
    cfg.RoadRecessMeters = c.value("roadRecessMeters", cfg.RoadRecessMeters);
    cfg.SidewalkCurbMeters = c.value("sidewalkCurbMeters", cfg.SidewalkCurbMeters);
    cfg.WaterDepthMeters = c.value("waterDepthMeters", cfg.WaterDepthMeters);
    cfg.WorldSeed = c.value("worldSeed", cfg.WorldSeed);
    cfg.PitchedRoofs = c.value("pitchedRoofs", cfg.PitchedRoofs);
    cfg.FacadeWindows = c.value("facadeWindows", cfg.FacadeWindows);
    return cfg;
}

std::string ChunkEntityName(SemanticChunkCoord coord)
{
    return "SemanticChunk_" + std::to_string(coord.X) + "_" + std::to_string(coord.Z);
}

void DestroySubtree(ECS::World& world, ECS::EntityHandle root)
{
    if (!world.IsValid(root))
        return;

    std::vector<ECS::EntityHandle> children;
    world.Query<ECS::Read<Components::Parent>>()
        .Each([&](ECS::EntityHandle e, const Components::Parent& parent)
              {
                  if (parent.Entity == root)
                      children.push_back(e);
              });
    for (ECS::EntityHandle child : children)
        DestroySubtree(world, child);
    world.DestroyEntity(root);
}

ECS::EntityHandle FindChildByName(ECS::World& world, ECS::EntityHandle parentEntity, std::string_view targetName)
{
    ECS::EntityHandle found{};
    world.Query<ECS::Read<Components::Name>>()
        .Each([&](ECS::EntityHandle e, const Components::Name& name)
              {
                  if (found.IsValid() || name.View() != targetName)
                      return;
                  const auto* p = world.GetComponent<Components::Parent>(e);
                  const ECS::EntityHandle actualParent = p ? p->Entity : ECS::EntityHandle{};
                  if (actualParent == parentEntity)
                      found = e;
              });
    return found;
}

ECS::EntityHandle FindOrCreateRoot(ECS::World& world)
{
    const ECS::EntityHandle existing = FindChildByName(world, ECS::EntityHandle{}, kRootName);
    if (existing.IsValid())
        return existing;
    const ECS::EntityHandle root = world.CreateEntity();
    world.AddComponentImmediate(root, Components::MakeName(kRootName));
    Components::Transform xf{};
    xf.Position = Mathematics::WorldPosition(0.0, 0.55, 0.0);
    xf.Basis = Mathematics::Matrix3x3::Identity();
    world.AddComponentImmediate(root, xf);
    return root;
}

struct SemanticMaterialSpec
{
    const char* Name;
    float R, G, B;
    float Roughness;
    float Metallic;
    float EmissiveR = 0.0f;
    float EmissiveG = 0.0f;
    float EmissiveB = 0.0f;
};

const SemanticMaterialSpec* FindMaterialSpec(std::string_view name)
{
    static constexpr SemanticMaterialSpec kSpecs[] = {
        {"grass",         0.22f, 0.46f, 0.18f, 0.90f, 0.00f},
        {"road",          0.16f, 0.17f, 0.19f, 0.85f, 0.00f},
        {"sidewalk",      0.64f, 0.62f, 0.59f, 0.82f, 0.00f},
        {"plaza",         0.74f, 0.67f, 0.56f, 0.78f, 0.00f},
        {"water",         0.10f, 0.38f, 0.58f, 0.12f, 0.05f},
        {"building_wall",   0.80f, 0.75f, 0.67f, 0.80f, 0.00f},
        {"building_roof",   0.60f, 0.25f, 0.18f, 0.72f, 0.00f},
        {"building_window", 0.14f, 0.22f, 0.34f, 0.10f, 0.22f, 0.05f, 0.08f, 0.12f},
        {"tree_trunk",    0.34f, 0.22f, 0.13f, 0.92f, 0.00f},
        {"tree_foliage",  0.16f, 0.42f, 0.16f, 0.85f, 0.00f},
        {"lamp_metal",    0.18f, 0.19f, 0.21f, 0.35f, 0.85f},
        {"lamp_glow",     1.00f, 0.90f, 0.65f, 0.20f, 0.00f, 3.0f, 2.4f, 1.3f},
        {"prop_wood",     0.54f, 0.36f, 0.20f, 0.78f, 0.00f},
    };
    for (const auto& spec : kSpecs)
    {
        if (name == spec.Name)
            return &spec;
    }
    return &kSpecs[0];
}

GUID GetOrRegisterSemanticMaterial(Engine::Renderer::RenderServices* rs, std::string_view name)
{
    const SemanticMaterialSpec* spec = FindMaterialSpec(name);
    const std::string key = std::string("engine/semantic_map/mat/") + spec->Name;
    const GUID matGuid = GUID::Derive(GUID::Null(), key.c_str());
    if (!rs)
        return matGuid;
    if (rs->Materials().Registry().Find(matGuid))
        return matGuid;

    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(std::string("Semantic_") + spec->Name);
    doc.properties["baseColor"] = std::vector<float>{spec->R, spec->G, spec->B, 1.0f};
    doc.properties["roughness"] = spec->Roughness;
    doc.properties["metallic"] = spec->Metallic;
    doc.properties["emissive"] = std::vector<float>{spec->EmissiveR, spec->EmissiveG, spec->EmissiveB};
    rs->RegisterAndPrewarmMaterial(matGuid, doc);
    return matGuid;
}

void AttachLocalBounds(ECS::World& world,
                       Engine::Renderer::RenderServices* rs,
                       ECS::EntityHandle entity,
                       const GUID& meshGuid)
{
    if (!rs)
        return;
    const auto* entry = rs->GetMeshGPURegistry().FindByKey(Rendering::MeshGPUKey{meshGuid, 0u});
    if (!entry)
        return;
    Components::LocalBounds lb{};
    lb.Box = entry->bounds;
    lb.DynamicObject = false;
    world.AddComponentImmediate(entity, lb);
}

void SpawnPropSubPart(ECS::World& world,
                      Engine::Renderer::RenderServices* rs,
                      ECS::EntityHandle parent,
                      std::string_view partName,
                      const std::string& meshKey,
                      const LevelDesign::PolyMesh& polyMesh,
                      std::string_view materialName,
                      float32 localYOffset)
{
    if (!rs)
        return;
    const GUID meshGuid = GUID::Derive(GUID::Null(), meshKey.c_str());
    auto& meshReg = rs->GetMeshGPURegistry();
    Rendering::MeshGPUHandle handle = meshReg.FindHandle(Rendering::MeshGPUKey{meshGuid, 0u});
    if (!handle.IsValid())
    {
        const LevelDesign::BuiltLevelMesh built = LevelDesign::BuildLevelMesh(polyMesh);
        const Mesh engineMesh = LevelDesign::ConvertBuiltLevelMeshToEngineMesh(built, partName, 0u);
        handle = meshReg.RegisterSubmesh(Rendering::MeshGPUKey{meshGuid, 0u}, engineMesh);
    }

    const ECS::EntityHandle child = world.CreateEntity();
    world.AddComponentImmediate(child, Components::MakeName(partName));
    world.AddComponentImmediate(child, Components::Parent{parent});
    Components::Transform xf{};
    xf.Position = Mathematics::WorldPosition(0.0, localYOffset, 0.0);
    xf.Basis = Mathematics::Matrix3x3::Identity();
    world.AddComponentImmediate(child, xf);

    Components::MeshRenderer mr{};
    mr.meshId = 0u;
    mr.modelAssetGuid.Set(meshGuid);
    mr.materialAssetGuid.Set(GetOrRegisterSemanticMaterial(rs, materialName));
    mr.meshGpuHandleId = handle.IsValid() ? static_cast<uint64>(handle) : 0u;
    world.AddComponentImmediate(child, mr);
    AttachLocalBounds(world, rs, child, meshGuid);
}

void EnsureDemoSunLight(ECS::World& world)
{
    bool hasDirLight = false;
    world.Query<ECS::Read<Components::Light>>()
        .Each([&](ECS::EntityHandle, const Components::Light& light)
              {
                  if (light.Type == Components::LightType::Directional)
                      hasDirLight = true;
              });
    if (hasDirLight)
        return;

    const ECS::EntityHandle sun = world.CreateEntity();
    world.AddComponentImmediate(sun, Components::MakeName("SemanticDemoSun"));
    const auto rot = Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, 0.65f) *
                     Mathematics::Quaternion::FromAxisAngle({1.0f, 0.0f, 0.0f}, 0.85f);
    world.AddComponentImmediate(sun, Components::Transform::FromTRS({0.0, 20.0, 0.0}, rot, {1.0f, 1.0f, 1.0f}));
    Components::Light light{};
    light.Type = Components::LightType::Directional;
    light.Color[0] = 1.0f;
    light.Color[1] = 0.96f;
    light.Color[2] = 0.88f;
    light.Intensity = 3.2f;
    light.CastsShadows = true;
    world.AddComponentImmediate(sun, light);
}

void PopulateDemoTown(SemanticWorldMap& map)
{
    SemanticWorldMapConfig cfg{};
    cfg.CellSizeMeters = 2.0f;
    cfg.ChunkCells = 5u;
    cfg.StoryHeightMeters = 3.2f;
    cfg.PitchedRoofs = true;
    map = SemanticWorldMap(cfg);

    // 30m x 30m (3x3 chunks: cells 0..14 x 0..14)
    map.PaintRect(0, 0, 14, 14, {SemanticCellKind::Grass});

    // Canal along east side
    map.PaintRect(11, 0, 12, 14, {SemanticCellKind::Water});

    // Main boulevard & cross-street
    map.PaintRect(0, 6, 14, 7, {SemanticCellKind::Road});
    map.PaintRect(5, 0, 6, 14, {SemanticCellKind::Road});

    // Sidewalks flanking roads & canal
    map.PaintRect(0, 5, 10, 5, {SemanticCellKind::Sidewalk});
    map.PaintRect(0, 8, 10, 8, {SemanticCellKind::Sidewalk});
    map.PaintRect(4, 0, 4, 14, {SemanticCellKind::Sidewalk});
    map.PaintRect(7, 0, 7, 14, {SemanticCellKind::Sidewalk});
    map.PaintRect(10, 0, 10, 14, {SemanticCellKind::Sidewalk});
    // Keep road intersections clear of sidewalk curbs
    map.PaintRect(0, 6, 14, 7, {SemanticCellKind::Road});
    map.PaintRect(5, 0, 6, 14, {SemanticCellKind::Road});

    // Central plaza with props
    map.PaintRect(8, 8, 9, 10, {SemanticCellKind::Plaza});
    map.SetCell(8, 9, {SemanticCellKind::Props});
    map.SetCell(9, 10, {SemanticCellKind::Props});

    // Varied building blocks (0=flat, 1=gable, 2=pyramid)
    map.PaintRect(0, 0, 1, 2, {SemanticCellKind::Building, 0.0f, 3u, 1u});
    map.PaintRect(2, 0, 3, 1, {SemanticCellKind::Building, 0.0f, 2u, 2u});
    map.PaintRect(0, 3, 3, 4, {SemanticCellKind::Building, 0.0f, 2u, 0u});
    map.PaintRect(8, 0, 9, 2, {SemanticCellKind::Building, 0.0f, 4u, 2u});
    map.PaintRect(8, 3, 9, 4, {SemanticCellKind::Building, 0.0f, 2u, 1u});
    map.PaintRect(0, 9, 1, 11, {SemanticCellKind::Building, 0.0f, 3u, 1u});
    map.PaintRect(2, 9, 3, 11, {SemanticCellKind::Building, 0.0f, 1u, 2u});
    map.PaintRect(0, 12, 3, 13, {SemanticCellKind::Building, 0.0f, 2u, 0u});

    // Trees along canal park & south of plaza
    for (int z = 0; z <= 14; z += 2)
    {
        if (z == 6 || z == 7)
            continue;
        map.SetCell(13, z, {SemanticCellKind::Trees});
        if (z + 1 <= 14 && z + 1 != 6 && z + 1 != 7)
            map.SetCell(14, z + 1, {SemanticCellKind::Trees});
    }
    map.SetCell(8, 12, {SemanticCellKind::Trees});
    map.SetCell(9, 13, {SemanticCellKind::Trees});
}

void SpawnMeshParts(ECS::World& world,
                    Engine::Renderer::RenderServices* rs,
                    ECS::EntityHandle chunkEntity,
                    const std::string& prefix,
                    const LevelDesign::PolyMesh& polyMesh)
{
    if (!rs || polyMesh.Empty())
        return;
    const LevelDesign::BuiltLevelMesh built = LevelDesign::BuildLevelMesh(polyMesh);
    const std::vector<Mesh> parts = LevelDesign::SplitBuiltLevelMeshByMaterial(built);
    auto& meshReg = rs->GetMeshGPURegistry();

    for (size_t i = 0u; i < parts.size(); ++i)
    {
        if (parts[i].Vertices.empty() || parts[i].Indices.empty())
            continue;
        const std::string keyName = "engine/semantic_map/" + prefix + "_" + std::to_string(i);
        const GUID meshGuid = GUID::Derive(GUID::Null(), keyName);
        const Rendering::MeshGPUHandle handle =
            meshReg.RegisterSubmesh(Rendering::MeshGPUKey{meshGuid, 0u}, parts[i]);

        const uint32 slot = parts[i].MaterialIndex;
        const std::string_view matName =
            slot < polyMesh.Materials.size() ? std::string_view(polyMesh.Materials[slot]) : std::string_view("grass");

        const ECS::EntityHandle partEntity = world.CreateEntity();
        world.AddComponentImmediate(partEntity, Components::MakeName(prefix + "_" + std::to_string(i)));
        world.AddComponentImmediate(partEntity, Components::Parent{chunkEntity});
        Components::Transform xf{};
        xf.Basis = Mathematics::Matrix3x3::Identity();
        world.AddComponentImmediate(partEntity, xf);

        Components::MeshRenderer mr{};
        mr.meshId = 0u;
        mr.modelAssetGuid.Set(meshGuid);
        mr.materialAssetGuid.Set(GetOrRegisterSemanticMaterial(rs, matName));
        mr.meshGpuHandleId = handle.IsValid() ? static_cast<uint64>(handle) : 0u;
        world.AddComponentImmediate(partEntity, mr);
        AttachLocalBounds(world, rs, partEntity, meshGuid);
    }
}

bool TrySpawnCustomPropModel(ECS::World& world,
                             Engine::Renderer::RenderServices* rs,
                             ECS::EntityHandle parent,
                             const std::string& assetRef)
{
    if (!rs || assetRef.empty())
        return false;
    AssetManager* am = EngineCore::GetInstance().TryGetAssetManager();
    if (!am)
        return false;

    GUID guid(assetRef);
    if (guid.IsNull())
        guid = am->GetRegistry().GetAssetGUID(std::filesystem::path(assetRef));
    if (guid.IsNull())
        return false;

    const auto model = std::dynamic_pointer_cast<ModelAsset>(am->GetAsset(guid));
    if (!model || model->GetMeshCount() == 0u)
        return false;

    const Rendering::MeshGPUHandle handle =
        rs->GetMeshGPURegistry().RegisterSubmesh(Rendering::MeshGPUKey{guid, 0u}, model->GetMesh(0u));
    if (!handle.IsValid())
        return false;

    Components::MeshRenderer mr{};
    mr.meshId = 0u;
    mr.modelAssetGuid.Set(guid);
    mr.meshGpuHandleId = static_cast<uint64>(handle);
    world.AddComponentImmediate(parent, mr);
    AttachLocalBounds(world, rs, parent, guid);
    return true;
}

void SyncChunkToWorld(ECS::World& world,
                      Engine::Renderer::RenderServices* rs,
                      ECS::EntityHandle root,
                      SemanticChunkCoord coord,
                      const SemanticChunkBuild* build,
                      const FlatMap<std::string, std::string>& propAssets,
                      size_t& outProps,
                      size_t& outColliders)
{
    const std::string name = ChunkEntityName(coord);
    const ECS::EntityHandle existing = FindChildByName(world, root, name);
    if (existing.IsValid())
        DestroySubtree(world, existing);

    if (!build)
        return;

    const ECS::EntityHandle chunkEntity = world.CreateEntity();
    world.AddComponentImmediate(chunkEntity, Components::MakeName(name));
    world.AddComponentImmediate(chunkEntity, Components::Parent{root});
    Components::Transform rootXf{};
    rootXf.Basis = Mathematics::Matrix3x3::Identity();
    world.AddComponentImmediate(chunkEntity, rootXf);

    SpawnMeshParts(world, rs, chunkEntity, name + "_Terrain", build->TerrainAndRoadsMesh);
    SpawnMeshParts(world, rs, chunkEntity, name + "_Struct", build->StructuresMesh);

    for (size_t i = 0u; i < build->CollisionBoxes.size(); ++i)
    {
        const Mathematics::AABB& b = build->CollisionBoxes[i];
        const Mathematics::Vector3 center = (b.min + b.max) * 0.5f;
        const Mathematics::Vector3 half = (b.max - b.min) * 0.5f;

        const ECS::EntityHandle col = world.CreateEntity();
        world.AddComponentImmediate(col, Components::MakeName(name + "_Col_" + std::to_string(i)));
        world.AddComponentImmediate(col, Components::Parent{chunkEntity});
        Components::Transform xf{};
        xf.Position = Mathematics::WorldPosition(center.x, center.y, center.z);
        xf.Basis = Mathematics::Matrix3x3::Identity();
        world.AddComponentImmediate(col, xf);

        Components::PhysicsBody body{};
        body.motionType = Physics::MotionType::Static;
        world.AddComponentImmediate(col, body);
        Components::PhysicsCollider collider{};
        collider.layer = Physics::Layers::Static;
        world.AddComponentImmediate(col, collider);
        Components::BoxColliderShape box{};
        box.halfExtentsX = std::max(half.x, 0.01f);
        box.halfExtentsY = std::max(half.y, 0.01f);
        box.halfExtentsZ = std::max(half.z, 0.01f);
        world.AddComponentImmediate(col, box);
        ++outColliders;
    }

    for (size_t i = 0u; i < build->Props.size(); ++i)
    {
        const auto& prop = build->Props[i];
        const ECS::EntityHandle marker = world.CreateEntity();
        world.AddComponentImmediate(
            marker, Components::MakeName("Prop_" + prop.Category + "_" + std::to_string(i)));
        world.AddComponentImmediate(marker, Components::Parent{chunkEntity});
        const auto q = Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, prop.YawRadians);
        const Components::Transform xf = Components::Transform::FromTRS(
            Mathematics::WorldPosition(prop.Position.x, prop.Position.y, prop.Position.z),
            q,
            {prop.Scale, prop.Scale, prop.Scale});
        world.AddComponentImmediate(marker, xf);

        const std::string* customAsset = propAssets.Find(prop.Category);
        if (customAsset && TrySpawnCustomPropModel(world, rs, marker, *customAsset))
        {
            ++outProps;
            continue;
        }

        if (prop.Category == "tree")
        {
            SpawnPropSubPart(world, rs, marker, "TreeTrunk", "engine/semantic_map/prop/tree_trunk",
                             LevelDesign::MakeCylinder(0.16f, 1.3f, 10u), "tree_trunk", 0.65f);
            SpawnPropSubPart(world, rs, marker, "TreeCanopyLow", "engine/semantic_map/prop/tree_cone_low",
                             LevelDesign::MakeCone(0.85f, 1.8f, 10u), "tree_foliage", 1.95f);
            SpawnPropSubPart(world, rs, marker, "TreeCanopyHigh", "engine/semantic_map/prop/tree_cone_high",
                             LevelDesign::MakeCone(0.62f, 1.5f, 10u), "tree_foliage", 2.95f);
        }
        else if (prop.Category == "street_lamp")
        {
            SpawnPropSubPart(world, rs, marker, "LampPole", "engine/semantic_map/prop/lamp_pole",
                             LevelDesign::MakeCylinder(0.07f, 3.2f, 8u), "lamp_metal", 1.6f);
            SpawnPropSubPart(world, rs, marker, "LampHead", "engine/semantic_map/prop/lamp_head",
                             LevelDesign::MakeBox({0.28f, 0.28f, 0.28f}), "lamp_glow", 3.25f);
        }
        else if (prop.Category == "prop")
        {
            SpawnPropSubPart(world, rs, marker, "PropCrate", "engine/semantic_map/prop/crate",
                             LevelDesign::MakeBox({0.8f, 0.65f, 0.8f}), "prop_wood", 0.325f);
        }
        ++outProps;
    }
}

json ChunkArrayJson(const std::vector<SemanticChunkCoord>& coords)
{
    json arr = json::array();
    for (const auto& c : coords)
        arr.push_back({{"x", c.X}, {"z", c.Z}});
    return arr;
}

SemanticWorldMap& SharedMapStorage()
{
    static SemanticWorldMap s_Map;
    return s_Map;
}

} // namespace

LevelDesign::SemanticWorldMap& GetSharedSemanticWorldMap()
{
    return SharedMapStorage();
}

void SyncSemanticMapDirtyChunks(ECS::World& world, Editor::SceneEditorController* scene)
{
    SemanticWorldMap& map = SharedMapStorage();
    const std::vector<SemanticChunkCoord> rebuilt = map.RebuildDirtyChunks();
    if (rebuilt.empty())
        return;

    auto* rs = EngineCore::GetInstance().GetRenderServices();
    size_t propsCount = 0u;
    size_t collidersCount = 0u;
    const ECS::EntityHandle root = FindOrCreateRoot(world);
    for (const SemanticChunkCoord& coord : rebuilt)
    {
        SyncChunkToWorld(world, rs, root, coord, map.FindChunk(coord),
                         map.Config().PropAssets, propsCount, collidersCount);
    }
    if (scene)
        scene->MarkSceneDirty();
}

void LoadSemanticMapDemoTown(ECS::World& world, Editor::SceneEditorController* scene)
{
    const ECS::EntityHandle existing = FindChildByName(world, ECS::EntityHandle{}, kRootName);
    if (existing.IsValid())
        DestroySubtree(world, existing);
    PopulateDemoTown(SharedMapStorage());
    EnsureDemoSunLight(world);
    SyncSemanticMapDirtyChunks(world, scene);
}

void ResetSemanticMapWorld(ECS::World& world,
                           Editor::SceneEditorController* scene,
                           const SemanticWorldMapConfig& cfg)
{
    SharedMapStorage() = SemanticWorldMap(cfg);
    const ECS::EntityHandle existing = FindChildByName(world, ECS::EntityHandle{}, kRootName);
    if (existing.IsValid())
        DestroySubtree(world, existing);
    if (scene)
        scene->MarkSceneDirty();
}

void RegisterSemanticMapHandlers(EditorDebugServer& server,
                                 Editor::SceneEditorController* scene,
                                 Editor::PlayModeManager* play)
{
    server.RegisterHandler("semantic_world_map",
        [scene, play](const EditorDebugServer::RequestContext& ctx) -> json
        {
            SemanticWorldMap* state = &SharedMapStorage();
            auto* world = EngineCore::GetInstance().GetPrimaryWorld();
            if (!world || !scene || scene->IsSceneBuildInProgress() ||
                (play && play->GetState() != Editor::PlayModeState::Edit))
            {
                return RefuseRequest("Finish scene loading and exit Play mode before editing semantic map");
            }

            try
            {
                const std::string op = ctx.params.value("op", "status");
                if (op == "status")
                {
                    return {
                        {"totalChunks", state->AllChunks().size()},
                        {"dirtyChunks", ChunkArrayJson(state->DirtyChunks())},
                        {"chunks", ChunkArrayJson(state->AllChunks())},
                    };
                }
                if (op == "export_json")
                    return state->ToJson();
                if (op == "reset")
                {
                    ResetSemanticMapWorld(*world, scene, ReadConfig(ctx.params));
                    return {{"reset", true}, {"totalChunks", 0}};
                }
                if (op == "set_prop_asset")
                {
                    const std::string category = ctx.params.at("category").get<std::string>();
                    const std::string assetPath = ctx.params.value("assetPath", std::string{});
                    state->SetPropAsset(category, assetPath);
                    const auto all = state->AllChunks();
                    auto* rs = EngineCore::GetInstance().GetRenderServices();
                    size_t propsCount = 0u;
                    size_t collidersCount = 0u;
                    if (!all.empty())
                    {
                        const ECS::EntityHandle root = FindOrCreateRoot(*world);
                        for (const SemanticChunkCoord& coord : all)
                        {
                            SyncChunkToWorld(*world, rs, root, coord, state->FindChunk(coord),
                                             state->Config().PropAssets, propsCount, collidersCount);
                        }
                        scene->MarkSceneDirty();
                    }
                    return {{"category", category}, {"assetPath", assetPath}, {"rebuiltChunks", ChunkArrayJson(all)}};
                }
                if (op == "load_demo")
                {
                    const ECS::EntityHandle existing = FindChildByName(*world, ECS::EntityHandle{}, kRootName);
                    if (existing.IsValid())
                        DestroySubtree(*world, existing);
                    PopulateDemoTown(*state);
                    EnsureDemoSunLight(*world);
                }
                else if (op == "import_json")
                {
                    SemanticWorldMap loaded;
                    std::string err;
                    if (!ctx.params.contains("map") ||
                        !SemanticWorldMap::FromJson(ctx.params.at("map"), loaded, &err))
                    {
                        return RefuseRequest(err.empty() ? "Missing or invalid 'map' JSON" : err);
                    }
                    const ECS::EntityHandle existing = FindChildByName(*world, ECS::EntityHandle{}, kRootName);
                    if (existing.IsValid())
                        DestroySubtree(*world, existing);
                    *state = std::move(loaded);
                }
                else if (op == "set_cell")
                {
                    state->SetCell(ctx.params.at("x").get<int32>(),
                                   ctx.params.at("z").get<int32>(),
                                   ReadCell(ctx.params));
                }
                else if (op == "paint_rect")
                {
                    state->PaintRect(ctx.params.at("minX").get<int32>(),
                                     ctx.params.at("minZ").get<int32>(),
                                     ctx.params.at("maxX").get<int32>(),
                                     ctx.params.at("maxZ").get<int32>(),
                                     ReadCell(ctx.params));
                }
                else if (op == "paint_brush")
                {
                    state->PaintBrush(ctx.params.at("worldX").get<float32>(),
                                      ctx.params.at("worldZ").get<float32>(),
                                      ctx.params.at("radiusMeters").get<float32>(),
                                      ReadCell(ctx.params));
                }
                else if (op == "paint_polyline")
                {
                    std::vector<Mathematics::Vector2> pts;
                    for (const json& pt : ctx.params.at("points"))
                        pts.push_back({pt.at(0).get<float32>(), pt.at(1).get<float32>()});
                    state->PaintPolyline(pts, ctx.params.at("halfWidthMeters").get<float32>(), ReadCell(ctx.params));
                }
                else
                {
                    return RefuseRequest("Unknown semantic_world_map op: " + op);
                }

                const std::vector<SemanticChunkCoord> rebuilt = state->RebuildDirtyChunks();
                auto* rs = EngineCore::GetInstance().GetRenderServices();
                size_t propsCount = 0u;
                size_t collidersCount = 0u;
                if (!rebuilt.empty())
                {
                    const ECS::EntityHandle root = FindOrCreateRoot(*world);
                    for (const SemanticChunkCoord& coord : rebuilt)
                    {
                        SyncChunkToWorld(*world, rs, root, coord, state->FindChunk(coord),
                                         state->Config().PropAssets, propsCount, collidersCount);
                    }
                    scene->MarkSceneDirty();
                }

                return {
                    {"rebuiltChunks", ChunkArrayJson(rebuilt)},
                    {"totalChunks", state->AllChunks().size()},
                    {"propsInRebuilt", propsCount},
                    {"collidersInRebuilt", collidersCount},
                };
            }
            catch (const json::exception& e)
            {
                return RefuseRequest(e.what());
            }
            catch (const std::invalid_argument& e)
            {
                return RefuseRequest(e.what());
            }
        });
}

} // namespace GameEngine
