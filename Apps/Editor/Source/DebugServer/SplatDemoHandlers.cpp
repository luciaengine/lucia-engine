#include "DebugServer/SplatDemoHandlers.h"

#include "Components/Name.h"
#include "Components/Rendering/GaussianSplatRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "DebugServer/EditorDebugServer.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/Systems/GaussianSplatExtractionSystem.h"
#include "GaussianSplatting/SplatCloud.h"
#include "GaussianSplatting/SplatRegionEditor.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Ray.h"
#include "Mathematics/Vector3.h"
#include "PlayMode/PlayModeManager.h"
#include "Scene/SceneEditorController.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine
{
namespace
{

using json = nlohmann::json;
using Editor::RefuseRequest;
using Engine::Renderer::GaussianSplatExtractionSystem;

constexpr std::string_view kDemoEntityName = "SplatDemoScene";

ECS::EntityHandle FindDemoEntity(ECS::World& world)
{
    ECS::EntityHandle found{};
    world.Query<ECS::Read<Components::Name>>()
        .Each([&](ECS::EntityHandle e, const Components::Name& name)
              {
                  if (!found.IsValid() && name.View() == kDemoEntityName)
                      found = e;
              });
    return found;
}

Mathematics::Vector3 ReadVec3(const json& arr)
{
    return {arr.at(0).get<float32>(), arr.at(1).get<float32>(), arr.at(2).get<float32>()};
}

std::shared_ptr<const GaussianSplatting::SplatCloud> LoadLiveCloud(ECS::World& world, ECS::EntityHandle entity)
{
    if (auto overrideCloud =
            GaussianSplatExtractionSystem::GetEntityCloudOverride(world.GetWorldId(), entity.Bits()))
    {
        return overrideCloud;
    }
    const auto* comp = world.GetComponent<Components::GaussianSplatRenderer>(entity);
    if (!comp || comp->AssetPath[0] == '\0')
        return nullptr;
    return GaussianSplatExtractionSystem::LoadSplatCloudFromAssetPath(comp->AssetPath);
}

} // namespace

void RegisterSplatDemoHandlers(EditorDebugServer& server,
                               Editor::SceneEditorController* scene,
                               Editor::PlayModeManager* play)
{
    server.RegisterHandler("splat_region_demo",
        [scene, play](const EditorDebugServer::RequestContext& ctx) -> json
        {
            auto* world = EngineCore::GetInstance().GetPrimaryWorld();
            if (!world || !scene || scene->IsSceneBuildInProgress() ||
                (play && play->GetState() != Editor::PlayModeState::Edit))
            {
                return RefuseRequest("Finish scene loading and exit Play mode before splat demo operations");
            }

            try
            {
                const std::string op = ctx.params.value("op", "load_demo");
                if (op == "clear")
                {
                    const ECS::EntityHandle existing = FindDemoEntity(*world);
                    if (existing.IsValid())
                    {
                        GaussianSplatExtractionSystem::ClearEntityRegionTable(
                            world->GetWorldId(), existing.Bits());
                        world->DestroyEntity(existing);
                        scene->MarkSceneDirty();
                    }
                    return {{"cleared", true}};
                }

                if (op == "load_demo")
                {
                    const ECS::EntityHandle existing = FindDemoEntity(*world);
                    if (existing.IsValid())
                    {
                        GaussianSplatExtractionSystem::ClearEntityRegionTable(
                            world->GetWorldId(), existing.Bits());
                        world->DestroyEntity(existing);
                    }

                    const GaussianSplatting::SplatCloud demo = GaussianSplatting::BuildDemoSplatScene();
                    const std::vector<uint8> sogBytes = GaussianSplatting::SaveSplatCloudToSog(demo);
                    const std::filesystem::path dir =
                        std::filesystem::temp_directory_path() / "lucia_splat_demo";
                    std::error_code ec;
                    std::filesystem::create_directories(dir, ec);
                    const std::filesystem::path outPath = dir / "demo_splat_scene.sog";
                    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
                    if (!out)
                        return RefuseRequest("Failed to write demo splat file: " + outPath.string());
                    out.write(reinterpret_cast<const char*>(sogBytes.data()),
                              static_cast<std::streamsize>(sogBytes.size()));
                    out.close();

                    const ECS::EntityHandle entity = world->CreateEntity();
                    world->AddComponentImmediate(entity, Components::MakeName(kDemoEntityName));
                    Components::Transform xf{};
                    xf.Position = Mathematics::WorldPosition(14.0, 0.08, 0.0);
                    xf.Basis = Mathematics::Matrix3x3::Identity();
                    world->AddComponentImmediate(entity, xf);

                    Components::GaussianSplatRenderer splat{};
                    splat.SetAssetPath(outPath.string());
                    splat.Visible = true;
                    splat.OpacityScale = 1.0f;
                    splat.MaxShDegree = 0u;
                    world->AddComponentImmediate(entity, splat);

                    GaussianSplatExtractionSystem::ClearEntityRegionTable(
                        world->GetWorldId(), entity.Bits());
                    GaussianSplatExtractionSystem::InvalidateAllCaches();
                    scene->MarkSceneDirty();

                    return {
                        {"entity", std::string(kDemoEntityName)},
                        {"splatCount", demo.Size()},
                        {"origin", {14.0, 0.08, 0.0}},
                        {"path", outPath.string()},
                    };
                }

                const ECS::EntityHandle entity = FindDemoEntity(*world);
                if (!entity.IsValid())
                    return RefuseRequest("No SplatDemoScene entity; call op=load_demo first");

                if (op == "pick_and_segment")
                {
                    const auto cloud = LoadLiveCloud(*world, entity);
                    if (!cloud || cloud->Empty())
                        return RefuseRequest("Failed to load splat cloud for SplatDemoScene");

                    const float32 voxelSize = ctx.params.value("voxelSize", 0.25f);
                    const GaussianSplatting::SplatOccupancyGrid grid =
                        GaussianSplatting::SplatOccupancyGrid::Build(*cloud, voxelSize, 0.05f);
                    const Mathematics::Vector3 origin = ReadVec3(ctx.params.at("origin"));
                    const Mathematics::Vector3 dir = ReadVec3(ctx.params.at("direction"));
                    const std::optional<uint32> seed = grid.PickCell(Mathematics::Ray3D{origin, dir});
                    if (!seed.has_value())
                        return RefuseRequest("Ray missed all occupied splat voxels");

                    GaussianSplatting::SplatRegionGrowParams params{};
                    params.StopAtGroundPlane = ctx.params.value("stopAtGround", true);
                    params.GroundY = ctx.params.value("groundY", 0.0f);
                    params.GroundMarginMeters = ctx.params.value("groundMargin", 0.20f);
                    params.MaxColorDistance = ctx.params.value("maxColorDistance", 0.35f);

                    const GaussianSplatting::SplatRegionSelection sel =
                        GaussianSplatting::GrowConnectedRegion(grid, *seed, params);
                    if (sel.SplatIndices.empty())
                        return RefuseRequest("Region growth returned zero splats");

                    auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>();
                    if (const auto existing =
                            GaussianSplatExtractionSystem::GetEntityRegionTable(
                                world->GetWorldId(), entity.Bits()))
                    {
                        *nextTable = *existing;
                    }
                    const uint32 regionId = nextTable->CreateRegionFromSelection(*cloud, sel);
                    GaussianSplatExtractionSystem::SetEntityCloudOverride(
                        world->GetWorldId(), entity.Bits(), cloud, nextTable);

                    return {
                        {"regionId", regionId},
                        {"splatCount", sel.SplatIndices.size()},
                        {"cellCount", sel.CellIndices.size()},
                        {"pivot", {sel.Pivot.x, sel.Pivot.y, sel.Pivot.z}},
                        {"boundsMin", {sel.Bounds.min.x, sel.Bounds.min.y, sel.Bounds.min.z}},
                        {"boundsMax", {sel.Bounds.max.x, sel.Bounds.max.y, sel.Bounds.max.z}},
                    };
                }

                if (op == "transform_region")
                {
                    const auto existing =
                        GaussianSplatExtractionSystem::GetEntityRegionTable(
                            world->GetWorldId(), entity.Bits());
                    if (!existing)
                        return RefuseRequest("No active regions; call op=pick_and_segment first");
                    const uint32 regionId = ctx.params.at("regionId").get<uint32>();
                    if (regionId >= existing->Regions.size())
                        return RefuseRequest("Invalid regionId");

                    auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>(*existing);
                    GaussianSplatting::SplatRegionTransform reg = nextTable->Regions[regionId];
                    if (ctx.params.contains("translation"))
                        reg.Translation = ReadVec3(ctx.params.at("translation"));
                    if (ctx.params.contains("yawDeg"))
                    {
                        reg.Rotation = Mathematics::Quaternion::FromAxisAngle(
                            {0.0f, 1.0f, 0.0f}, Mathematics::ToRadians(ctx.params.at("yawDeg").get<float32>()));
                    }
                    if (ctx.params.contains("scale"))
                        reg.Scale = ReadVec3(ctx.params.at("scale"));
                    if (ctx.params.contains("visible"))
                        reg.Visible = ctx.params.at("visible").get<bool>();
                    if (ctx.params.contains("opacityScale"))
                        reg.OpacityScale = ctx.params.at("opacityScale").get<float32>();

                    nextTable->SetRegionTransform(regionId, reg);
                    GaussianSplatExtractionSystem::SetEntityRegionTable(
                        world->GetWorldId(), entity.Bits(), nextTable);
                    return {{"regionId", regionId}, {"visible", reg.Visible}};
                }

                if (op == "duplicate_region")
                {
                    const auto existing =
                        GaussianSplatExtractionSystem::GetEntityRegionTable(
                            world->GetWorldId(), entity.Bits());
                    const auto cloud = LoadLiveCloud(*world, entity);
                    if (!existing || !cloud)
                        return RefuseRequest("No active regions or cloud; call op=pick_and_segment first");
                    const uint32 srcId = ctx.params.at("regionId").get<uint32>();
                    if (srcId >= existing->Regions.size())
                        return RefuseRequest("Invalid regionId");
                    const Mathematics::Vector3 offset = ReadVec3(ctx.params.at("offset"));

                    auto nextCloud = std::make_shared<GaussianSplatting::SplatCloud>(*cloud);
                    auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>(*existing);
                    const uint32 newId = nextTable->DuplicateRegion(*nextCloud, srcId, offset);
                    GaussianSplatExtractionSystem::SetEntityCloudOverride(
                        world->GetWorldId(), entity.Bits(), nextCloud, nextTable);
                    return {{"sourceRegionId", srcId}, {"newRegionId", newId}, {"splatCount", nextCloud->Size()}};
                }

                return RefuseRequest("Unknown splat_region_demo op: " + op);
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
