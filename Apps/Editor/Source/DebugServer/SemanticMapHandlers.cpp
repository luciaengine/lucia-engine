#include "DebugServer/SemanticMapHandlers.h"

#include "AssetCore/GUID.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "DebugServer/EditorDebugServer.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/LevelDesign/LevelMeshConversion.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "LevelDesign/SemanticWorldMap.h"
#include "Mathematics/Quaternion.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsCollider.h"
#include "PlayMode/PlayModeManager.h"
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
    xf.Basis = Mathematics::Matrix3x3::Identity();
    world.AddComponentImmediate(root, xf);
    return root;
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

        const ECS::EntityHandle partEntity = world.CreateEntity();
        world.AddComponentImmediate(partEntity, Components::MakeName(prefix + "_" + std::to_string(i)));
        world.AddComponentImmediate(partEntity, Components::Parent{chunkEntity});
        Components::Transform xf{};
        xf.Basis = Mathematics::Matrix3x3::Identity();
        world.AddComponentImmediate(partEntity, xf);

        Components::MeshRenderer mr{};
        mr.meshId = 0u;
        mr.modelAssetGuid.Set(meshGuid);
        mr.meshGpuHandleId = handle.IsValid() ? static_cast<uint64>(handle) : 0u;
        world.AddComponentImmediate(partEntity, mr);
    }
}

void SyncChunkToWorld(ECS::World& world,
                      Engine::Renderer::RenderServices* rs,
                      ECS::EntityHandle root,
                      SemanticChunkCoord coord,
                      const SemanticChunkBuild* build,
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

} // namespace

void RegisterSemanticMapHandlers(EditorDebugServer& server,
                                 Editor::SceneEditorController* scene,
                                 Editor::PlayModeManager* play)
{
    auto state = std::make_shared<SemanticWorldMap>();
    server.RegisterHandler("semantic_world_map",
        [state, scene, play](const EditorDebugServer::RequestContext& ctx) -> json
        {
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
                    *state = SemanticWorldMap(ReadConfig(ctx.params));
                    const ECS::EntityHandle existing = FindChildByName(*world, ECS::EntityHandle{}, kRootName);
                    if (existing.IsValid())
                        DestroySubtree(*world, existing);
                    scene->MarkSceneDirty();
                    return {{"reset", true}, {"totalChunks", 0}};
                }
                if (op == "import_json")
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
                                         propsCount, collidersCount);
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
