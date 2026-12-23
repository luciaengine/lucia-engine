#include "DebugServer/SplatDemo/SplatDemoHandlers.h"
#include "DebugServer/SplatDemo/StormMeadowSceneBuilder.h"

#include "Assets/AssetManager.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/GaussianSplatRenderer.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/Particles.h"
#include "Components/Rendering/PostProcessEffects/ShadowSettingsEffect.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "DebugServer/EditorDebugServer.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/Systems/GaussianSplatExtractionSystem.h"
#include "Engine/Rendering/WorldDistanceField.h"
#include "GaussianSplatting/SplatCloud.h"
#include "GaussianSplatting/SplatRegionEditor.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Ray.h"
#include "Mathematics/Vector3.h"
#include "Particles/Assets/ParticleStackAsset.h"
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

size_t SyncSplatShadowProxies(ECS::World& world,
                              Engine::Renderer::RenderServices* rs,
                              ECS::EntityHandle splatEntity)
{
    if (!world.IsValid(splatEntity))
        return 0u;

    std::vector<ECS::EntityHandle> oldProxies;
    world.Query<ECS::Read<Components::Parent>, ECS::Read<Components::Name>>()
        .Each([&](ECS::EntityHandle child,
                  const Components::Parent& parent,
                  const Components::Name& name)
              {
                  if (parent.Entity == splatEntity && name.View().starts_with("SplatShadowProxy_"))
                      oldProxies.push_back(child);
              });
    for (ECS::EntityHandle oldChild : oldProxies)
        world.DestroyEntity(oldChild);

    if (!rs)
        return 0u;

    const auto cloud = LoadLiveCloud(world, splatEntity);
    if (!cloud || cloud->Empty())
        return 0u;

    const auto regions = GaussianSplatExtractionSystem::GetEntityRegionTable(
        world.GetWorldId(), splatEntity.Bits());
    const GaussianSplatting::SplatCloud effectiveCloud =
        regions ? regions->BakeTransformedCloud(*cloud) : *cloud;
    const GaussianSplatting::SplatOccupancyGrid grid =
        GaussianSplatting::SplatOccupancyGrid::Build(effectiveCloud, 0.25f, 0.05f);
    const std::vector<Mathematics::AABB> boxes = grid.ExtractCollisionBoxes(48u);

    const GUID cubeGuid = Engine::Renderer::PrimitiveGenerator::CubeGuid();
    const GUID matGuid = Engine::Renderer::PrimitiveGenerator::DefaultMaterialGuid();
    const Components::LocalBounds cubeBounds =
        Engine::Renderer::PrimitiveGenerator::MakePrimitiveLocalBounds(rs, cubeGuid);

    size_t spawned = 0u;
    for (const Mathematics::AABB& b : boxes)
    {
        if (b.max.y <= 0.24f)
            continue;
        const float32 minY = std::max(b.min.y, 0.0f);
        const float32 height = b.max.y - minY;
        if (height <= 0.05f)
            continue;

        const Mathematics::Vector3 center{
            0.5f * (b.min.x + b.max.x),
            0.5f * (minY + b.max.y),
            0.5f * (b.min.z + b.max.z)};
        const Mathematics::Vector3 size{
            std::max((b.max.x - b.min.x) * 0.85f, 0.05f),
            height,
            std::max((b.max.z - b.min.z) * 0.85f, 0.05f)};

        const ECS::EntityHandle proxy = world.CreateEntity();
        world.AddComponentImmediate(proxy, Components::MakeName("SplatShadowProxy_" + std::to_string(spawned)));
        world.AddComponentImmediate(proxy, Components::Parent{splatEntity});
        world.AddComponentImmediate(
            proxy, Components::Transform::FromTRS(
                       Mathematics::WorldPosition(center.x, center.y, center.z),
                       Mathematics::Quaternion::Identity(),
                       size));

        Components::MeshRenderer mr =
            Engine::Renderer::PrimitiveGenerator::MakePrimitiveMeshRenderer(rs, cubeGuid, matGuid);
        mr.shadowCasting = Components::ShadowCasting::ShadowsOnly;
        mr.receiveShadows = false;
        world.AddComponentImmediate(proxy, mr);
        world.AddComponentImmediate(proxy, cubeBounds);
        ++spawned;
    }

    return spawned;
}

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
                if (op == "load_storm_meadow")
                {
                    Editor::StormMeadowConfig cfg{};
                    cfg.SplatCount = ctx.params.value("splatCount", 3000000u);
                    cfg.Seed = ctx.params.value("seed", 1337u);
                    cfg.WindStrength = ctx.params.value("windStrength", 1.0f);
                    cfg.AnimationSpeed = ctx.params.value("animationSpeed", 1.0f);
                    cfg.AtmosphericFogStrength = ctx.params.value("fogStrength", 1.0f);
                    cfg.SunRimStrength = ctx.params.value("sunRimStrength", 1.0f);
                    cfg.DuneHeightScale = ctx.params.value("duneHeightScale", 1.0f);
                    cfg.DustIntensity = ctx.params.value("dustIntensity", 1.0f);

                    const Editor::StormMeadowSpawnResult spawned = Editor::SpawnStormMeadowScene(*world, cfg);
                    scene->MarkSceneDirty();
                    return {
                        {"entity", std::string(Editor::kStormMeadowSplatsName)},
                        {"splatCount", spawned.SplatCount},
                        {"windStrength", cfg.WindStrength},
                        {"generatorShader", std::string(Editor::kStormMeadowGeneratorShader)},
                        {"modifierShader", std::string(Editor::kStormMeadowModifierShader)},
                        {"recommendedCamera",
                         {{"position", {0.0, 21.5, -42.0}},
                          {"yawDeg", 90.0},
                          {"pitchDeg", -13.0}}},
                    };
                }

                if (op == "set_storm_meadow_params")
                {
                    const ECS::EntityHandle splatsEntity = Editor::FindStormMeadowSplatsEntity(*world);
                    if (!splatsEntity.IsValid())
                        return RefuseRequest("No StormMeadow_Splats entity; call op=load_storm_meadow first");
                    const auto* cur = world->GetComponent<Components::GaussianSplatRenderer>(splatsEntity);
                    if (!cur)
                        return RefuseRequest("StormMeadow_Splats missing GaussianSplatRenderer");

                    Editor::StormMeadowConfig cfg{};
                    cfg.SplatCount = ctx.params.value("splatCount", cur->ProceduralSplatCount);
                    cfg.Seed = ctx.params.value("seed", cur->ProceduralSeed);
                    cfg.WindStrength = ctx.params.value("windStrength", cur->WindStrength);
                    cfg.AnimationSpeed = ctx.params.value("animationSpeed", cur->AnimationSpeed);
                    cfg.AtmosphericFogStrength = ctx.params.value("fogStrength", cur->AtmosphericFogStrength);
                    cfg.SunRimStrength = ctx.params.value("sunRimStrength", cur->SunRimStrength);
                    cfg.DuneHeightScale = ctx.params.value("duneHeightScale", cur->ModifierParam0);
                    cfg.DustIntensity = ctx.params.value("dustIntensity", cur->ModifierParam1);

                    Editor::UpdateStormMeadowParams(*world, cfg);
                    scene->MarkSceneDirty();
                    return {
                        {"updated", true},
                        {"splatCount", cfg.SplatCount},
                        {"windStrength", cfg.WindStrength},
                        {"animationSpeed", cfg.AnimationSpeed},
                        {"fogStrength", cfg.AtmosphericFogStrength},
                        {"sunRimStrength", cfg.SunRimStrength},
                        {"duneHeightScale", cfg.DuneHeightScale},
                        {"dustIntensity", cfg.DustIntensity},
                    };
                }

                if (op == "clear_storm_meadow")
                {
                    const bool cleared = Editor::ClearStormMeadowScene(*world);
                    if (cleared)
                        scene->MarkSceneDirty();
                    return {{"cleared", cleared}};
                }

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
                    const size_t shadowProxies =
                        SyncSplatShadowProxies(*world, EngineCore::GetInstance().GetRenderServices(), entity);
                    scene->MarkSceneDirty();

                    return {
                        {"entity", std::string(kDemoEntityName)},
                        {"splatCount", demo.Size()},
                        {"shadowProxies", shadowProxies},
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
                    const size_t shadowProxies =
                        SyncSplatShadowProxies(*world, EngineCore::GetInstance().GetRenderServices(), entity);
                    return {{"regionId", regionId}, {"visible", reg.Visible}, {"shadowProxies", shadowProxies}};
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
                    const size_t shadowProxies =
                        SyncSplatShadowProxies(*world, EngineCore::GetInstance().GetRenderServices(), entity);
                    return {{"sourceRegionId", srcId}, {"newRegionId", newId},
                            {"splatCount", nextCloud->Size()}, {"shadowProxies", shadowProxies}};
                }

                if (op == "sync_shadow_proxies")
                {
                    const size_t shadowProxies =
                        SyncSplatShadowProxies(*world, EngineCore::GetInstance().GetRenderServices(), entity);
                    return {{"shadowProxies", shadowProxies}};
                }

                if (op == "set_sdf_shadows")
                {
                    const bool enabled = ctx.params.value("enabled", true);
                    const float32 softness = std::clamp(ctx.params.value("softness", 0.06f), 0.005f, 0.5f);
                    const float32 maxDistance = std::clamp(ctx.params.value("max_distance", 48.0f), 4.0f, 256.0f);
                    const bool dfao = ctx.params.value("dfao", false);
                    const float32 dfaoIntensity = Math::Clamp01(ctx.params.value("dfao_intensity", 0.85f));
                    const bool localShadows = ctx.params.value("local_shadows", false);
                    const bool hasMaxShadowDist = ctx.params.contains("max_shadow_distance");
                    const float32 maxShadowDist = hasMaxShadowDist
                        ? std::max(ctx.params.value("max_shadow_distance", 200.0f), 0.5f)
                        : 200.0f;
                    const bool removeProxies = ctx.params.value("remove_proxies", enabled);

                    constexpr std::string_view kVolumeName = "SplatDemo_ShadowVolume";
                    ECS::EntityHandle volEntity{};
                    world->Query<ECS::Read<Components::Name>>()
                        .Each([&](ECS::EntityHandle e, const Components::Name& name)
                        {
                            if (name.View() == kVolumeName)
                                volEntity = e;
                        });
                    if (!volEntity.IsValid())
                    {
                        volEntity = world->CreateEntity();
                        world->AddComponentImmediate(volEntity, Components::MakeName(std::string(kVolumeName)));
                    }
                    if (!world->HasComponent<Components::Transform>(volEntity))
                        world->AddComponentImmediate(volEntity, Components::Transform{});
                    if (!world->HasComponent<Components::WorldTransform>(volEntity))
                        world->AddComponentImmediate(volEntity, Components::WorldTransform{});
                    if (!world->HasComponent<Components::PostProcessVolume>(volEntity))
                    {
                        Components::PostProcessVolume vol{};
                        vol.IsGlobal = true;
                        vol.Priority = 100;
                        vol.Weight = 1.0f;
                        world->AddComponentImmediate(volEntity, vol);
                    }
                    Components::ShadowSettingsEffect shadow{};
                    if (const auto* existing = world->GetComponent<Components::ShadowSettingsEffect>(volEntity))
                        shadow = *existing;
                    shadow.Enabled = true;
                    shadow.DistanceFieldShadows = enabled;
                    shadow.DistanceFieldShadowSoftness = softness;
                    shadow.DistanceFieldShadowMaxDistance = maxDistance;
                    shadow.DistanceFieldAO = dfao;
                    shadow.DistanceFieldAOIntensity = dfaoIntensity;
                    shadow.DistanceFieldLocalShadows = localShadows;
                    if (hasMaxShadowDist)
                        shadow.MaxShadowDistance = maxShadowDist;
                    if (world->HasComponent<Components::ShadowSettingsEffect>(volEntity))
                        *world->GetComponentForWrite<Components::ShadowSettingsEffect>(volEntity) = shadow;
                    else
                        world->AddComponentImmediate(volEntity, shadow);

                    size_t removedProxies = 0u;
                    if (removeProxies)
                    {
                        std::vector<ECS::EntityHandle> oldProxies;
                        world->Query<ECS::Read<Components::Parent>, ECS::Read<Components::Name>>()
                            .Each([&](ECS::EntityHandle child,
                                      const Components::Parent& parent,
                                      const Components::Name& name)
                            {
                                if (parent.Entity == entity && name.View().starts_with("SplatShadowProxy_"))
                                    oldProxies.push_back(child);
                            });
                        for (ECS::EntityHandle oldChild : oldProxies)
                        {
                            world->DestroyEntity(oldChild);
                            ++removedProxies;
                        }
                    }

                    if (ctx.params.contains("debug_mode") && ctx.params["debug_mode"].is_string())
                    {
                        const std::string modeStr = ctx.params["debug_mode"].get<std::string>();
                        using WdfDbg = Engine::Renderer::WdfDebugMode;
                        WdfDbg dbgMode = WdfDbg::Off;
                        if (modeStr == "distance")
                            dbgMode = WdfDbg::DistanceContours;
                        else if (modeStr == "dfao")
                            dbgMode = WdfDbg::DfaoVisibility;
                        else if (modeStr == "bent_normals")
                            dbgMode = WdfDbg::BentNormals;
                        else if (modeStr == "local_shadows")
                            dbgMode = WdfDbg::LocalShadowMask;
                        if (auto* rs = EngineCore::GetInstance().GetRenderServices())
                        {
                            if (auto* wdf = rs->GetFeature<Engine::Renderer::WorldDistanceFieldFeature>())
                                wdf->SetDebugMode(dbgMode);
                        }
                    }

                    std::string activeDebugMode = "off";
                    if (auto* rs = EngineCore::GetInstance().GetRenderServices())
                    {
                        if (auto* wdf = rs->GetFeature<Engine::Renderer::WorldDistanceFieldFeature>())
                        {
                            using WdfDbg = Engine::Renderer::WdfDebugMode;
                            switch (wdf->GetDebugMode())
                            {
                            case WdfDbg::DistanceContours: activeDebugMode = "distance"; break;
                            case WdfDbg::DfaoVisibility: activeDebugMode = "dfao"; break;
                            case WdfDbg::BentNormals: activeDebugMode = "bent_normals"; break;
                            case WdfDbg::LocalShadowMask: activeDebugMode = "local_shadows"; break;
                            default: break;
                            }
                        }
                    }

                    return {{"enabled", enabled},
                            {"softness", softness},
                            {"maxDistance", maxDistance},
                            {"dfao", dfao},
                            {"dfaoIntensity", dfaoIntensity},
                            {"localShadows", localShadows},
                            {"debugMode", activeDebugMode},
                            {"maxShadowDistance", shadow.MaxShadowDistance},
                            {"removedProxies", removedProxies}};
                }

                if (op == "setup_full_wdf_showcase")
                {
                    auto findByName = [&](std::string_view target) -> ECS::EntityHandle
                    {
                        ECS::EntityHandle found{};
                        world->Query<ECS::Read<Components::Name>>()
                            .Each([&](ECS::EntityHandle e, const Components::Name& name)
                            {
                                if (!found.IsValid() && name.View() == target)
                                    found = e;
                            });
                        return found;
                    };

                    // 1. Warm amber point-light lantern between the two watchtowers.
                    constexpr std::string_view kLanternName = "SplatDemo_LanternLight";
                    ECS::EntityHandle lantern = findByName(kLanternName);
                    if (!lantern.IsValid())
                    {
                        lantern = world->CreateEntity();
                        world->AddComponentImmediate(lantern, Components::MakeName(std::string(kLanternName)));
                    }
                    Components::Transform lanternXf{};
                    lanternXf.Position = Mathematics::WorldPosition(10.5, 2.2, -1.2);
                    lanternXf.Basis = Mathematics::Matrix3x3::Identity();
                    if (world->HasComponent<Components::Transform>(lantern))
                        *world->GetComponentForWrite<Components::Transform>(lantern) = lanternXf;
                    else
                        world->AddComponentImmediate(lantern, lanternXf);
                    if (!world->HasComponent<Components::WorldTransform>(lantern))
                    {
                        Components::WorldTransform wt{};
                        wt.Position = lanternXf.Position;
                        world->AddComponentImmediate(lantern, wt);
                    }

                    Components::Light lanternLight{};
                    lanternLight.Type = Components::LightType::Point;
                    lanternLight.Color[0] = 1.0f;
                    lanternLight.Color[1] = 0.65f;
                    lanternLight.Color[2] = 0.28f;
                    lanternLight.Intensity = 45.0f;
                    lanternLight.Range = 14.0f;
                    lanternLight.AreaRadius = 0.35f;
                    lanternLight.CastsLight = true;
                    lanternLight.CastsShadows = false;
                    if (world->HasComponent<Components::Light>(lantern))
                        *world->GetComponentForWrite<Components::Light>(lantern) = lanternLight;
                    else
                        world->AddComponentImmediate(lantern, lanternLight);

                    // 2. Sparks emitter above the watchtower roof colliding against the WDF.
                    constexpr std::string_view kSparksName = "SplatDemo_Sparks";
                    ECS::EntityHandle sparks = findByName(kSparksName);
                    if (!sparks.IsValid())
                    {
                        sparks = world->CreateEntity();
                        world->AddComponentImmediate(sparks, Components::MakeName(std::string(kSparksName)));
                    }
                    Components::Transform sparksXf{};
                    sparksXf.Position = Mathematics::WorldPosition(12.4, 5.2, 0.0);
                    sparksXf.Basis = Mathematics::Matrix3x3::Identity();
                    if (world->HasComponent<Components::Transform>(sparks))
                        *world->GetComponentForWrite<Components::Transform>(sparks) = sparksXf;
                    else
                        world->AddComponentImmediate(sparks, sparksXf);
                    if (!world->HasComponent<Components::WorldTransform>(sparks))
                    {
                        Components::WorldTransform wt{};
                        wt.Position = sparksXf.Position;
                        world->AddComponentImmediate(sparks, wt);
                    }

                    bool sparksStackLoaded = false;
                    Components::ParticleEmitter3D emitter{};
                    emitter.Emitting = true;
                    emitter.Amount = 64u;
                    emitter.Seed = 42u;
                    if (auto* assetMgr = EngineCore::GetInstance().TryGetAssetManager())
                    {
                        constexpr std::string_view kStackJson =
                            R"({"version":1,"entryPhase":1,"lifetime":4.0,"phases":[{"id":1,"label":"Sparks","processors":[)"
                            R"({"type":"emitRate","id":2,"stage":"emission","parameters":{"rate":16}},)"
                            R"({"type":"acceleration","id":3,"stage":"update","parameters":{"acceleration":[0,-9.8,0]}},)"
                            R"({"type":"collision","id":4,"stage":"update","parameters":{"source":"distanceField","bounce":0.65,"radius":0.1}})"
                            R"(]}]})";
                        const GUID stackGuid = GUID::Generate();
                        auto asset = std::make_shared<Particles::ParticleStackAsset>(stackGuid, "splat_demo_sparks.particlestack");
                        const std::vector<uint8> bytes(kStackJson.begin(), kStackJson.end());
                        if (asset->LoadFromData(bytes))
                        {
                            assetMgr->RegisterLoadedAsset(stackGuid, asset);
                            emitter.Stack.Set(stackGuid);
                            sparksStackLoaded = true;
                        }
                    }
                    if (world->HasComponent<Components::ParticleEmitter3D>(sparks))
                        *world->GetComponentForWrite<Components::ParticleEmitter3D>(sparks) = emitter;
                    else
                        world->AddComponentImmediate(sparks, emitter);
                    if (!world->HasComponent<Components::ParticlePlayback>(sparks))
                        world->AddComponentImmediate(sparks, Components::ParticlePlayback{});

                    scene->MarkSceneDirty();
                    return {{"lantern", std::string(kLanternName)},
                            {"lanternPosition", {10.5, 2.2, -1.2}},
                            {"sparks", std::string(kSparksName)},
                            {"sparksPosition", {12.4, 5.2, 0.0}},
                            {"sparksStackLoaded", sparksStackLoaded}};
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
