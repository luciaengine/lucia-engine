#include "IntertidalCamera.h"
#include "IntertidalComponent.h"
#include "IntertidalGpu.h"
#include "IntertidalPace.h"
#include "IntertidalSceneSchema.h"
#include "IntertidalSession.h"
#include "IntertidalSettings.h"
#include "IntertidalSystem.h"
#include "IntertidalWaves.h"

#include "Components/Rendering/Light.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/SkyEnvironment.h"
#include "Components/Transform.h"
#include "ECS/Components.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Intertidal;

namespace
{

void WritePpmIfRequested(const char* name, const std::vector<std::uint8_t>& rgba,
                         std::uint32_t width, std::uint32_t height)
{
    const char* dumpDir = std::getenv("GE_INTERTIDAL_TEST_DUMP_DIR");
    if (!dumpDir || dumpDir[0] == '\0' || rgba.size() < static_cast<std::size_t>(width) * height * 4u)
        return;

    std::filesystem::create_directories(dumpDir);
    const std::filesystem::path outPath = std::filesystem::path(dumpDir) / (std::string(name) + ".ppm");
    std::ofstream out(outPath, std::ios::binary);
    if (!out)
        return;
    out << "P6\n" << width << " " << height << "\n255\n";
    for (std::size_t i = 0; i < static_cast<std::size_t>(width) * height; ++i)
    {
        out.put(static_cast<char>(rgba[i * 4u + 0u]));
        out.put(static_cast<char>(rgba[i * 4u + 1u]));
        out.put(static_cast<char>(rgba[i * 4u + 2u]));
    }
}

double ComputeRgbVariance(const std::vector<std::uint8_t>& rgba)
{
    if (rgba.size() < 4u)
        return 0.0;
    const std::size_t pixels = rgba.size() / 4u;
    double sum = 0.0;
    double sumSq = 0.0;
    for (std::size_t i = 0; i < pixels; ++i)
    {
        const double luma =
            0.299 * rgba[i * 4u + 0u] + 0.587 * rgba[i * 4u + 1u] + 0.114 * rgba[i * 4u + 2u];
        sum += luma;
        sumSq += luma * luma;
    }
    const double mean = sum / static_cast<double>(pixels);
    return (sumSq / static_cast<double>(pixels)) - mean * mean;
}

} // namespace

TEST(IntertidalSettings, BlocksMatchUpstreamDefaults)
{
    const IntertidalSettings defaults{};
    const auto look = BuildLookBlock(defaults);
    EXPECT_NEAR(look[0], 0.03f, 1e-4f);
    EXPECT_NEAR(look[1], 0.31f, 1e-4f);
    EXPECT_NEAR(look[2], 0.335f, 1e-4f);
    EXPECT_NEAR(look[3], 1.0f, 1e-5f);
    EXPECT_NEAR(look[4], 17.0f, 1e-3f);
    EXPECT_NEAR(look[5], 7.0f, 1e-3f);
    EXPECT_NEAR(look[6], 6.2f, 1e-3f);
    EXPECT_NEAR(look[7], 1.0f, 1e-5f);
    EXPECT_NEAR(look[8], 1.0f, 1e-4f);
    EXPECT_NEAR(look[9], 1.0f, 1e-4f);
    EXPECT_NEAR(look[10], 1.0f, 1e-4f);
    EXPECT_NEAR(look[11], 1.0f, 1e-5f);
    EXPECT_NEAR(look[12], 0.0f, 1e-5f);
    EXPECT_NEAR(look[13], 0.0f, 1e-5f);
    EXPECT_NEAR(look[14], 0.0f, 1e-5f);
    EXPECT_NEAR(look[15], 1.0f, 1e-5f);

    const auto light = BuildLightBlock(defaults);
    EXPECT_NEAR(light[3], 0.0f, 1e-6f);
    EXPECT_NEAR(light[4], 4.95f, 1e-2f);
    EXPECT_NEAR(light[5], 4.75f, 1e-2f);
    EXPECT_NEAR(light[6], 4.4f, 1e-2f);
    EXPECT_NEAR(light[8], 1.0f, 1e-2f);
    EXPECT_NEAR(light[12], 1.0f, 1e-2f);
    EXPECT_NEAR(light[16], 0.0f, 1e-3f);

    const auto motion = BuildMotionBlock(defaults);
    EXPECT_NEAR(motion[9], 1.0f, 1e-5f);  // APIC
    EXPECT_NEAR(motion[11], 0.0f, 1e-5f); // calm = 0 at waves = 1
    EXPECT_NEAR(motion[13], 5.0f, 1e-5f); // stiffness
    EXPECT_NEAR(motion[14], 3.0f, 1e-5f); // viscosity

    IntertidalSettings calm = defaults;
    calm.MotionWaves = 0.0f;
    EXPECT_NEAR(BuildMotionBlock(calm)[11], 1.0f, 1e-5f);

    const SunAngles noon = SunAt(0.5f);
    EXPECT_NEAR(noon.DirectionDeg, 0.0f, 1e-4f);
    EXPECT_NEAR(noon.HeightDeg, 55.0f, 1e-3f);
    EXPECT_NEAR(DayOf(noon.DirectionDeg), 0.5f, 1e-3f);
}

TEST(IntertidalSettings, SceneLightingFollowsSunDirectionAndTint)
{
    IntertidalSettings s{};
    s.UseSceneLighting = true;
    s.SceneSunDirectionZUp = {0.6f, 0.6f, 0.52915f};
    s.SceneSunTint = {1.0f, 0.5f, 0.25f};
    s.SceneSunScale = 1.5f;
    s.SceneSkyTint = {0.7f, 0.85f, 1.2f};
    s.SceneSkyScale = 0.8f;

    const auto lit = BuildLightBlock(s);
    const Mathematics::Vector3 expectedDir = s.SceneSunDirectionZUp.NormalizeOr({0.0f, 0.625f, 0.78f});
    EXPECT_NEAR(lit[0], expectedDir.x, 1e-4f);
    EXPECT_NEAR(lit[1], expectedDir.y, 1e-4f);
    EXPECT_NEAR(lit[2], expectedDir.z, 1e-4f);
    EXPECT_GT(lit[4], lit[5]);
    EXPECT_GT(lit[5], lit[6]);
    EXPECT_GT(lit[10], lit[8]);

    // Zero scene sun scale yields moonless/ambient-only lighting without inventing a fake sun.
    s.SceneSunScale = 0.0f;
    const auto moonless = BuildLightBlock(s);
    EXPECT_FLOAT_EQ(moonless[4], 0.0f);
    EXPECT_FLOAT_EQ(moonless[5], 0.0f);
    EXPECT_FLOAT_EQ(moonless[6], 0.0f);
    EXPECT_FLOAT_EQ(moonless[16], 0.0f);
    EXPECT_GT(moonless[8], 0.0f);
}

TEST(IntertidalWaves, DeterministicLayoutAndSurges)
{
    std::array<float, 180> paramsA{};
    std::array<float, 180> paramsB{};
    WriteWaves(paramsA.data(), 0.0f, 1.25f, 1.0f);
    WriteWaves(paramsB.data(), 0.0f, 1.25f, 1.0f);
    EXPECT_EQ(paramsA, paramsB);

    EXPECT_NEAR(paramsA[kParamSwellWord + 2u], 1.25f, 1e-5f);
    EXPECT_NEAR(paramsA[kParamSwellWord + 3u], 1.0f, 1e-5f);

    // At t = 0.0, multiple surges are active within [-2.6, 2.6].
    int activeSurges = 0;
    for (std::size_t i = 0; i < kMaxSurges; ++i)
    {
        if (paramsA[kParamSurgeWord + 4u * i + 1u] > 0.0f)
            ++activeSurges;
    }
    EXPECT_GE(activeSurges, 2);

    // All 12 chop waves must have positive wavenumber and angular frequency.
    for (std::size_t i = 0; i < kChopWaveCount; ++i)
    {
        EXPECT_GT(paramsA[kParamChopWavesWord + 4u * i + 2u], 0.0f);
        EXPECT_GT(paramsA[kParamChopWavesWord + 4u * i + 3u], 0.0f);
        EXPECT_GT(paramsA[kParamChopStateWord + 4u * i + 0u], 0.0f);
    }
}

TEST(IntertidalCamera, OrbitZoomClampAndSeaPlaneHit)
{
    IntertidalCamera cam;
    const auto hit = cam.Hit(0.0f, 0.0f, 16.0f / 9.0f, kSeaLevelMeters);
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit->z, kSeaLevelMeters, 1e-4f);

    cam.Orbit(5000.0f, -5000.0f);
    EXPECT_NEAR(cam.Goal().YawRad, -0.75f, 1e-4f);
    EXPECT_NEAR(cam.Goal().PitchRad, 0.24f, 1e-4f);

    cam.Zoom(0.01f);
    EXPECT_NEAR(cam.Goal().Distance, 0.55f, 1e-4f);
    cam.Zoom(100.0f);
    EXPECT_NEAR(cam.Goal().Distance, 1.75f, 1e-4f);

    EXPECT_TRUE(cam.Update(0.016f));
    cam.Home();
    for (int i = 0; i < 60; ++i)
        cam.Update(0.05f);
    EXPECT_NEAR(cam.Current().YawRad, 0.0f, 1e-3f);
}

TEST(IntertidalPace, ScalesDownUnderLoadAndRecovers)
{
    IntertidalPace pace;
    EXPECT_FLOAT_EQ(pace.Scale(), 0.75f);
    EXPECT_FLOAT_EQ(pace.TimeScale(), 1.0f);

    PaceLoad heavy{};
    heavy.IntervalMs = 30.0f;
    heavy.BusyMs = 28.0f;
    heavy.HasGpuTimings = false;
    for (int i = 0; i < 60; ++i)
        pace.Update(heavy, true);
    EXPECT_LT(pace.Scale(), 0.75f);

    pace.Reset();
    EXPECT_FLOAT_EQ(pace.TimeScale(), 1.0f);
}

TEST(IntertidalSceneSchema, RoundTripsAllFields)
{
    RegisterIntertidalSceneSchemas();
    const auto* schema = Scene::SceneSchemaRegistry::Find("IntertidalWater");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::IntertidalWater authored{};
    authored.Enabled = false;
    authored.Mode = IntertidalMode::BasaltCove;
    authored.Solver = IntertidalSolver::Sph;
    authored.Quality = IntertidalQuality::High;
    authored.ViewMode = IntertidalViewMode::Particles;
    authored.BoundaryFeather = 0.27f;
    authored.SeabedDepth = 0.22f;
    authored.ObstaclePadding = 0.04f;
    authored.IncludeFoamOnObstacles = false;
    authored.UseSceneLighting = false;
    authored.UseSceneWind = true;
    authored.SplitRatio = 0.52f;
    authored.WaterClarity = 1.85f;
    authored.FoamCohesion = 2.1f;
    authored.SprayDrag = 0.65f;
    world.AddComponentImmediate(entity, authored);

    std::vector<std::string> lines;
    const Scene::SceneWriteContext writeCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, writeCtx, lines);
    EXPECT_GE(lines.size(), 30u);

    const ECS::EntityHandle restoredEntity = world.CreateEntity();
    Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::string lhs = line.substr(0u, eq);
        const std::string rhs = line.substr(eq + 3u);
        const std::size_t dot = lhs.find('.');
        ASSERT_NE(dot, std::string::npos);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, restoredEntity, readCtx, lhs.substr(dot + 1u), rhs, &err))
            << err;
    }

    const auto* restored = world.GetComponent<Components::IntertidalWater>(restoredEntity);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->Enabled, authored.Enabled);
    EXPECT_EQ(restored->Mode, authored.Mode);
    EXPECT_EQ(restored->Solver, authored.Solver);
    EXPECT_EQ(restored->Quality, authored.Quality);
    EXPECT_EQ(restored->ViewMode, authored.ViewMode);
    EXPECT_NEAR(restored->BoundaryFeather, authored.BoundaryFeather, 1e-4f);
    EXPECT_NEAR(restored->SeabedDepth, authored.SeabedDepth, 1e-4f);
    EXPECT_NEAR(restored->ObstaclePadding, authored.ObstaclePadding, 1e-4f);
    EXPECT_EQ(restored->IncludeFoamOnObstacles, authored.IncludeFoamOnObstacles);
    EXPECT_EQ(restored->UseSceneLighting, authored.UseSceneLighting);
    EXPECT_EQ(restored->UseSceneWind, authored.UseSceneWind);
    EXPECT_NEAR(restored->SplitRatio, authored.SplitRatio, 1e-4f);
    EXPECT_NEAR(restored->WaterClarity, authored.WaterClarity, 1e-4f);
    EXPECT_NEAR(restored->FoamCohesion, authored.FoamCohesion, 1e-4f);
    EXPECT_NEAR(restored->SprayDrag, authored.SprayDrag, 1e-4f);
}

TEST(IntertidalShaders, LoadsAll81UpstreamShadersAndParsesBindings)
{
    const std::filesystem::path dir = ResolveDefaultShadersDirectory();
    ASSERT_FALSE(dir.empty());

    ShaderLibrary lib;
    std::string err;
    ASSERT_TRUE(lib.LoadFromDirectory(dir, &err)) << err;
    EXPECT_EQ(lib.Size(), 81u);

    const std::string* post = lib.Find("post");
    ASSERT_NE(post, nullptr);
    const auto postSlots = ParseWgslBindings(*post);
    EXPECT_EQ(postSlots.size(), 4u);

    const std::string* emit = lib.Find("emit");
    ASSERT_NE(emit, nullptr);
    std::array<std::uint32_t, 3> wg{};
    EXPECT_TRUE(ParseWgslWorkgroupSize(*emit, "main", wg));
    EXPECT_EQ(wg[0], 256u);

    // Commented-out declarations must be ignored.
    const auto commented = ParseWgslBindings(
        "// @group(0) @binding(9) var<uniform> fake: vec4f;\n"
        "/* @group(1) @binding(8) var<storage, read> fake2: array<u32>; */\n"
        "@group(0) @binding(0) var<uniform> realBuf: vec4f;\n");
    ASSERT_EQ(commented.size(), 1u);
    EXPECT_EQ(commented[0].Name, "realBuf");
}

TEST(IntertidalLighting, LuxCalibrationAndTintMatchPhotometry)
{
    ECS::World world;
    const ECS::EntityHandle sun = world.CreateEntity();
    Components::Light light{};
    light.Type = Components::LightType::Directional;
    light.CastsLight = true;
    light.Color[0] = 1.0f;
    light.Color[1] = 0.94f;
    light.Color[2] = 0.85f;
    light.IntensityUnit = Components::LightUnit::Lux;
    light.Intensity = 70000.0f;
    world.AddComponentImmediate(sun, light);

    const Components::Transform sunXf = Components::Transform::FromTRS(
        Mathematics::WorldPosition{},
        Mathematics::Quaternion::FromAxisAngle({1.0f, 0.0f, 0.0f}, 62.0f * 0.0174532925f),
        Mathematics::Vector3{1.0f, 1.0f, 1.0f});
    world.AddComponentImmediate(sun, sunXf);

    Components::Transform waterXf{};
    IntertidalSettings settings{};
    settings.UseSceneLighting = true;

    SampleSceneLighting(world, waterXf, settings);
    EXPECT_NEAR(settings.SceneSunScale, 1.0f, 1e-3f);
    const auto block = BuildLightBlock(settings);
    EXPECT_GT(block[4], 3.0f) << "70000 Lux sun must produce full direct sunlight, not 0.5%";

    // 100000 Lux scales proportionally above 1.0.
    light.Intensity = 100000.0f;
    world.AddComponentImmediate(sun, light);
    SampleSceneLighting(world, waterXf, settings);
    EXPECT_NEAR(settings.SceneSunScale, 100000.0f / 70000.0f, 1e-3f);

    // 0 Lux turns sunlight off.
    light.Intensity = 0.0f;
    world.AddComponentImmediate(sun, light);
    SampleSceneLighting(world, waterXf, settings);
    EXPECT_FLOAT_EQ(settings.SceneSunScale, 0.0f);

    // Unitless intensity passes through directly.
    light.IntensityUnit = Components::LightUnit::Unitless;
    light.Intensity = 1.5f;
    world.AddComponentImmediate(sun, light);
    SampleSceneLighting(world, waterXf, settings);
    EXPECT_NEAR(settings.SceneSunScale, 1.5f, 1e-3f);

    // Warm Kelvin color temperature shifts tint red > blue.
    light.Intensity = 1.0f;
    light.Color[0] = 1.0f;
    light.Color[1] = 1.0f;
    light.Color[2] = 1.0f;
    light.UseColorTemperature = true;
    light.ColorTemperature = 3200.0f;
    world.AddComponentImmediate(sun, light);
    SampleSceneLighting(world, waterXf, settings);
    EXPECT_GT(settings.SceneSunTint.x, settings.SceneSunTint.z);
}

TEST(IntertidalLighting, DirectionBelowHorizonAndDisableAreHandled)
{
    ECS::World world;
    const ECS::EntityHandle sun = world.CreateEntity();
    Components::Light light{};
    light.Type = Components::LightType::Directional;
    light.CastsLight = true;
    light.IntensityUnit = Components::LightUnit::Lux;
    light.Intensity = 70000.0f;
    world.AddComponentImmediate(sun, light);

    Components::Transform sunXf = Components::Transform::FromTRS(
        Mathematics::WorldPosition{},
        Mathematics::Quaternion::FromAxisAngle({1.0f, 0.0f, 0.0f}, 30.0f * 0.0174532925f),
        Mathematics::Vector3{1.0f, 1.0f, 1.0f});
    world.AddComponentImmediate(sun, sunXf);

    Components::Transform waterXf{};
    IntertidalSettings settings{};
    settings.UseSceneLighting = true;
    SampleSceneLighting(world, waterXf, settings);
    const Mathematics::Vector3 dirHigh = settings.SceneSunDirectionZUp;

    // Rotating the sun past the horizon updates direction and keeps BuildLightBlock finite with 0 direct sun.
    sunXf = Components::Transform::FromTRS(
        Mathematics::WorldPosition{},
        Mathematics::Quaternion::FromAxisAngle({1.0f, 0.0f, 0.0f}, -30.0f * 0.0174532925f),
        Mathematics::Vector3{1.0f, 1.0f, 1.0f});
    world.AddComponentImmediate(sun, sunXf);
    SampleSceneLighting(world, waterXf, settings);
    EXPECT_GT(dirHigh.z, 0.2f);
    EXPECT_LT(settings.SceneSunDirectionZUp.z, -0.2f);
    const auto nightBlock = BuildLightBlock(settings);
    for (float v : nightBlock)
        EXPECT_TRUE(std::isfinite(v));
    EXPECT_NEAR(nightBlock[4], 0.0f, 1e-4f);

    // Disabling CastsLight or entity turns scene sun off cleanly.
    sunXf = Components::Transform::FromTRS(
        Mathematics::WorldPosition{},
        Mathematics::Quaternion::FromAxisAngle({1.0f, 0.0f, 0.0f}, 60.0f * 0.0174532925f),
        Mathematics::Vector3{1.0f, 1.0f, 1.0f});
    world.AddComponentImmediate(sun, sunXf);
    light.CastsLight = false;
    world.AddComponentImmediate(sun, light);
    SampleSceneLighting(world, waterXf, settings);
    EXPECT_FLOAT_EQ(settings.SceneSunScale, 0.0f);

    light.CastsLight = true;
    world.AddComponentImmediate(sun, light);
    const ECS::EntityHandle sky = world.CreateEntity();
    Components::SkyEnvironment skyComp{};
    skyComp.SunLight = sun;
    world.AddComponentImmediate(sky, skyComp);
    world.AddComponentImmediate(sun, ECS::Disabled{});
    SampleSceneLighting(world, waterXf, settings);
    EXPECT_FLOAT_EQ(settings.SceneSunScale, 0.0f);
}

TEST(IntertidalObstacles, AutomaticSdfHashTracksMoveParentDisableAndLimit)
{
    ECS::World world;
    const ECS::EntityHandle water = world.CreateEntity();
    const Components::Transform waterXf = Components::Transform::FromTRS(
        Mathematics::WorldPosition{},
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3{5.0f, 5.0f, 5.0f});
    Components::IntertidalWater waterComp{};
    world.AddComponentImmediate(water, waterXf);
    Components::WorldTransform waterWt{};
    waterWt.Position = Mathematics::WorldPosition{};
    waterWt.Basis = Mathematics::Matrix3x3(glm::mat3(5.0f));
    waterWt.Version = 1u;
    world.AddComponentImmediate(water, waterWt);
    world.AddComponentImmediate(water, waterComp);

    auto addBox = [&](const Mathematics::WorldPosition& pos,
                      const Mathematics::Vector3& halfExtents) -> ECS::EntityHandle {
        const ECS::EntityHandle e = world.CreateEntity();
        world.AddComponentImmediate(e, Components::Transform::FromTRS(
            pos, Mathematics::Quaternion::Identity(), Mathematics::Vector3{1.0f, 1.0f, 1.0f}));
        Components::MeshRenderer mr{};
        world.AddComponentImmediate(e, mr);
        Components::LocalBounds lb{};
        lb.Box = Mathematics::BoundingBox{Mathematics::Vector3{0.0f, 0.0f, 0.0f}, halfExtents};
        world.AddComponentImmediate(e, lb);
        return e;
    };

    // Add 70 distant meshes outside the domain; they must never crowd out the intersecting box.
    for (int i = 0; i < 70; ++i)
        addBox(Mathematics::WorldPosition{100.0 + static_cast<double>(i) * 5.0, 0.0, 0.0}, {1.0f, 1.0f, 1.0f});

    const ECS::EntityHandle rock = addBox(Mathematics::WorldPosition{0.0, 0.0, 0.0}, {1.0f, 1.5f, 1.0f});

    const auto base = BuildSceneSdfInput(world, nullptr, water, waterXf, waterComp);
    ASSERT_EQ(base.Obstacles.size(), 1u);
    EXPECT_FLOAT_EQ(base.Obstacles[0].HalfExtentsRadius[3], 0.0f);
    // Identity resolved WorldTransform must preserve upright axes (no accidental 180-degree flip).
    EXPECT_NEAR(base.Obstacles[0].AxisX[0], 1.0f, 1e-4f);
    EXPECT_NEAR(base.Obstacles[0].AxisY[1], 1.0f, 1e-4f);
    EXPECT_NEAR(base.Obstacles[0].AxisZ[2], 1.0f, 1e-4f);

    // 1. Moving local Transform changes obstacle center and ContentHash.
    world.AddComponentImmediate(rock, Components::Transform::FromTRS(
        Mathematics::WorldPosition{1.0, 0.0, 0.0},
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3{1.0f, 1.0f, 1.0f}));
    const auto moved = BuildSceneSdfInput(world, nullptr, water, waterXf, waterComp);
    ASSERT_EQ(moved.Obstacles.size(), 1u);
    EXPECT_NE(moved.ContentHash, base.ContentHash);
    EXPECT_GT(moved.Obstacles[0].CenterShape[0], base.Obstacles[0].CenterShape[0]);

    // 2. Moving via resolved WorldTransform (simulating parent movement) updates center and hash.
    Components::WorldTransform wt{};
    wt.Position = Mathematics::WorldPosition{-1.0, 0.0, 0.0};
    wt.Basis = Mathematics::Matrix3x3::Identity();
    wt.Version = 2u;
    world.AddComponentImmediate(rock, wt);
    const auto parentMoved = BuildSceneSdfInput(world, nullptr, water, waterXf, waterComp);
    ASSERT_EQ(parentMoved.Obstacles.size(), 1u);
    EXPECT_NE(parentMoved.ContentHash, moved.ContentHash);
    EXPECT_LT(parentMoved.Obstacles[0].CenterShape[0], base.Obstacles[0].CenterShape[0]);

    // 3. Disabling MeshRenderer component removes obstacle and changes hash.
    world.AddComponentImmediate(rock, ECS::ComponentDisabled<Components::MeshRenderer>{});
    const auto rendererOff = BuildSceneSdfInput(world, nullptr, water, waterXf, waterComp);
    EXPECT_TRUE(rendererOff.Obstacles.empty());
    EXPECT_NE(rendererOff.ContentHash, parentMoved.ContentHash);

    // Re-enabling MeshRenderer and disabling entity also removes obstacle.
    world.RemoveComponentImmediate<ECS::ComponentDisabled<Components::MeshRenderer>>(rock);
    const auto restored = BuildSceneSdfInput(world, nullptr, water, waterXf, waterComp);
    ASSERT_EQ(restored.Obstacles.size(), 1u);
    EXPECT_EQ(restored.ContentHash, parentMoved.ContentHash);

    world.AddComponentImmediate(rock, ECS::Disabled{});
    const auto entityOff = BuildSceneSdfInput(world, nullptr, water, waterXf, waterComp);
    EXPECT_TRUE(entityOff.Obstacles.empty());
    EXPECT_NE(entityOff.ContentHash, restored.ContentHash);
}

TEST(IntertidalStir, MovingObstacleGeneratesWakeAndClamps)
{
    std::unordered_map<std::uint64_t, Mathematics::Vector3> prev;
    prev[10u] = {1.0f, 0.8f, 0.34f};

    IntertidalSceneObstacle ob{};
    ob.HalfExtentsRadius = {0.15f, 0.15f, 0.30f, 0.0f};
    ob.CenterShape = {1.0f, 0.8f, 0.34f, 0.0f};

    IntertidalStirCommand out{};
    // Stationary obstacle emits no wake.
    EXPECT_FALSE(ComputeMovingObstacleStir(prev, {{10u, ob}}, 1.0f / 60.0f, out));

    // Normal motion at sea level emits a clamped wake impulse.
    ob.CenterShape = {1.02f, 0.8f, 0.34f, 0.0f};
    ASSERT_TRUE(ComputeMovingObstacleStir(prev, {{10u, ob}}, 1.0f / 60.0f, out));
    EXPECT_NEAR(out.PositionZUp.x, 1.02f, 1e-4f);
    EXPECT_GT(out.VelocityZUp.x, 0.5f);
    EXPECT_GT(out.Strength, 0.1f);
    EXPECT_LE(out.Strength, 0.85f);
    EXPECT_GE(out.Radius, 0.07f);
    EXPECT_LE(out.Radius, 0.35f);

    // Teleport (> 12 m/s) is ignored so snapping objects doesn't explode the simulation.
    ob.CenterShape = {2.5f, 0.8f, 0.34f, 0.0f};
    EXPECT_FALSE(ComputeMovingObstacleStir(prev, {{10u, ob}}, 1.0f / 60.0f, out));

    // Obstacle high above the water slab emits no wake.
    ob.CenterShape = {1.02f, 0.8f, 1.2f, 0.0f};
    EXPECT_FALSE(ComputeMovingObstacleStir(prev, {{10u, ob}}, 1.0f / 60.0f, out));
}

#if defined(GE_INTERTIDAL_HAS_WGPU)
TEST(IntertidalGpu, RunsAllSolversAndRendersAllFiveViews)
{
    IntertidalSession session;
    session.SetMode(IntertidalMode::BasaltCove);
    std::string err;
    ASSERT_TRUE(session.Initialize(IntertidalQuality::Lite, IntertidalSolver::Adaptive, {}, &err)) << err;

    // Warm up briefly so breaking surge + foam/spray are present.
    session.Warmup(0.6f);
    session.Tick(1.0f / 60.0f, 320u, 180u);

    const std::array<IntertidalViewMode, 5> modes{
        IntertidalViewMode::Beauty,
        IntertidalViewMode::Clay,
        IntertidalViewMode::Particles,
        IntertidalViewMode::Wetness,
        IntertidalViewMode::Mesh,
    };

    for (IntertidalViewMode mode : modes)
    {
        session.SetViewMode(mode);
        session.SetSplit(mode == IntertidalViewMode::Beauty ? 0.36f : 0.0f);
        session.RenderOnly(320u, 180u);

        std::vector<std::uint8_t> pixels;
        std::uint32_t w = 0u;
        std::uint32_t h = 0u;
        ASSERT_TRUE(session.ReadbackFrameRgba8(pixels, w, h));
        EXPECT_EQ(w, 320u);
        EXPECT_EQ(h, 180u);
        EXPECT_GT(ComputeRgbVariance(pixels), 25.0) << "View " << ViewModeName(mode) << " rendered flat/blank";

        const std::string dumpName = std::string("intertidal_adaptive_") + ViewModeName(mode);
        WritePpmIfRequested(dumpName.c_str(), pixels, w, h);
    }

    // Verify PIC/APIC solver compiles and runs cleanly.
    ASSERT_TRUE(session.SetSolver(IntertidalSolver::Apic, &err)) << err;
    session.SetViewMode(IntertidalViewMode::Beauty);
    session.RenderOnly(320u, 180u);
    {
        std::vector<std::uint8_t> pixels;
        std::uint32_t w = 0u, h = 0u;
        ASSERT_TRUE(session.ReadbackFrameRgba8(pixels, w, h));
        EXPECT_GT(ComputeRgbVariance(pixels), 25.0);
        WritePpmIfRequested("intertidal_apic_Beauty", pixels, w, h);
    }

    // Verify SPH solver compiles and runs cleanly.
    ASSERT_TRUE(session.SetSolver(IntertidalSolver::Sph, &err)) << err;
    session.SetViewMode(IntertidalViewMode::Beauty);
    session.RenderOnly(320u, 180u);
    {
        std::vector<std::uint8_t> pixels;
        std::uint32_t w = 0u, h = 0u;
        ASSERT_TRUE(session.ReadbackFrameRgba8(pixels, w, h));
        EXPECT_GT(ComputeRgbVariance(pixels), 25.0);
        WritePpmIfRequested("intertidal_sph_Beauty", pixels, w, h);
    }

    const auto gpuErrors = session.DrainGpuErrors();
    EXPECT_TRUE(gpuErrors.empty()) << (gpuErrors.empty() ? "" : gpuErrors.front());
}

TEST(IntertidalCameraSceneMapping, MapsLuciaBasisAndRejectsOrtho)
{
    IntertidalSceneCameraMapping mapping{};
    const float proj = 1.0f / std::tan(45.0f * (3.14159265358979323846f / 360.0f));
    const float aspect = 16.0f / 9.0f;

    // Identity entity at origin, scale 5; Lucia camera looking down +Z from (0, 5, -10).
    ASSERT_TRUE(MapLuciaCameraToIntertidal(
        {0.0f, 5.0f, -10.0f}, {0.0f, 5.0f, -10.0f},
        {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
        proj / aspect, proj,
        {0.0f, 0.0f, 0.0f}, Mathematics::Quaternion::Identity(), {5.0f, 5.0f, 5.0f},
        mapping));

    EXPECT_NEAR(mapping.UniformScale, 5.0f, 1e-4f);
    EXPECT_NEAR(mapping.Camera.Eye().x, kIntertidalSceneCenter.x, 1e-4f);
    EXPECT_NEAR(mapping.Camera.Eye().y, kIntertidalSceneCenter.y - 2.0f, 1e-4f);
    EXPECT_NEAR(mapping.Camera.Eye().z, kIntertidalSceneCenter.z + 1.0f, 1e-4f);
    EXPECT_NEAR(mapping.Camera.Forward().y, 1.0f, 1e-4f);
    EXPECT_NEAR(mapping.Camera.Right().x, 1.0f, 1e-4f);
    EXPECT_NEAR(mapping.Camera.Up().z, 1.0f, 1e-4f);

    // Orthonormal RH basis: Cross(Right, Forward) == Up.
    const auto& r = mapping.Camera.Right();
    const auto& f = mapping.Camera.Forward();
    const auto& u = mapping.Camera.Up();
    EXPECT_NEAR(r.y * f.z - r.z * f.y, u.x, 1e-4f);
    EXPECT_NEAR(r.z * f.x - r.x * f.z, u.y, 1e-4f);
    EXPECT_NEAR(r.x * f.y - r.y * f.x, u.z, 1e-4f);

    // 90-degree Y rotation maps Lucia +Z forward to entity-local +X -> Intertidal +X.
    const Mathematics::Quaternion rotY90 =
        Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, -3.14159265358979323846f * 0.5f);
    ASSERT_TRUE(MapLuciaCameraToIntertidal(
        {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
        proj / aspect, proj,
        {0.0f, 0.0f, 0.0f}, rotY90, {1.0f, 1.0f, 1.0f},
        mapping));
    EXPECT_NEAR(mapping.Camera.Forward().x, 1.0f, 1e-3f);

    // Reject zero projection (invalid/degenerate).
    EXPECT_FALSE(MapLuciaCameraToIntertidal(
        {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
        0.0f, proj,
        {0.0f, 0.0f, 0.0f}, Mathematics::Quaternion::Identity(), {1.0f, 1.0f, 1.0f},
        mapping));
}

TEST(IntertidalGpu, RendersSceneViewHdrAndDepth)
{
    IntertidalSession session;
    session.SetMode(IntertidalMode::BasaltCove);
    std::string err;
    ASSERT_TRUE(session.Initialize(IntertidalQuality::Lite, IntertidalSolver::Adaptive, {}, &err)) << err;
    session.Warmup(0.4f);
    session.StepSimulation(1.0f / 60.0f);

    IntertidalSceneCameraMapping mapping{};
    const float proj = 1.0f / std::tan(45.0f * (3.14159265358979323846f / 360.0f));
    // Pitched slightly down so both rock/water geometry and distant sky are visible.
    ASSERT_TRUE(MapLuciaCameraToIntertidal(
        {0.0f, 2.5f, -5.0f}, {0.0f, 2.5f, -5.0f},
        {0.0f, -0.35f, 0.93675f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.93675f, 0.35f},
        proj / (16.0f / 9.0f), proj,
        {0.0f, 0.0f, 0.0f}, Mathematics::Quaternion::Identity(), {5.0f, 5.0f, 5.0f},
        mapping));

    std::vector<std::uint8_t> hdrBytes;
    std::vector<std::uint8_t> depthBytes;
    ASSERT_TRUE(session.RenderViewHdrAndDepth(42u, mapping.Camera, 160u, 90u, hdrBytes, depthBytes));
    EXPECT_EQ(hdrBytes.size(), static_cast<std::size_t>(160u * 90u * 8u));
    EXPECT_EQ(depthBytes.size(), static_cast<std::size_t>(160u * 90u * 4u));

    bool sawNonZeroHdr = false;
    for (std::uint8_t b : hdrBytes)
    {
        if (b != 0u)
        {
            sawNonZeroHdr = true;
            break;
        }
    }
    EXPECT_TRUE(sawNonZeroHdr);

    bool sawHit = false;
    bool sawMiss = false;
    const auto* dists = reinterpret_cast<const float*>(depthBytes.data());
    for (std::size_t i = 0; i < 160u * 90u; ++i)
    {
        if (dists[i] > 0.0f && dists[i] < 50.0f)
            sawHit = true;
        if (dists[i] >= 1000.0f)
            sawMiss = true;
    }
    EXPECT_TRUE(sawHit) << "Expected valid rock/water ray distances < 50 m";
    EXPECT_TRUE(sawMiss) << "Expected sky/miss ray distances >= 1000 m";

#if defined(__APPLE__)
    // Verify consecutive zero-copy GPU renders across a dolly sequence rotate distinct
    // Metal pack textures (no in-flight overwrite) and synchronize cleanly.
    std::array<void*, 4> seenHdr{};
    std::array<void*, 4> seenDepth{};
    const auto computeMedianHitDist = [](const std::vector<std::uint8_t>& depthBuf) -> float {
        const auto* ptr = reinterpret_cast<const float*>(depthBuf.data());
        const std::size_t count = depthBuf.size() / sizeof(float);
        std::vector<float> hits;
        hits.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            if (ptr[i] > 0.0f && ptr[i] < 50.0f)
                hits.push_back(ptr[i]);
        }
        if (hits.empty())
            return -1.0f;
        std::sort(hits.begin(), hits.end());
        return hits[hits.size() / 2u];
    };
    const float farMedianDist = computeMedianHitDist(depthBytes);
    ASSERT_GT(farMedianDist, 0.0f);

    IntertidalSceneCameraMapping dollyMapping{};
    for (std::size_t i = 0u; i < 4u; ++i)
    {
        const float dolly = static_cast<float>(i) * 0.45f;
        const float eyeX = 0.0f;
        const float eyeY = 2.5f - 0.35f * dolly;
        const float eyeZ = -5.0f + 0.93675f * dolly;
        ASSERT_TRUE(MapLuciaCameraToIntertidal(
            {eyeX, eyeY, eyeZ}, {eyeX, eyeY, eyeZ},
            {0.0f, -0.35f, 0.93675f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.93675f, 0.35f},
            proj / (16.0f / 9.0f), proj,
            {0.0f, 0.0f, 0.0f}, Mathematics::Quaternion::Identity(), {5.0f, 5.0f, 5.0f},
            dollyMapping));

        GpuNativeMetalTextureInfo hdrInfo{};
        GpuNativeMetalTextureInfo depthInfo{};
        ASSERT_TRUE(session.RenderViewGpuOnly(42u, dollyMapping.Camera, 160u, 90u, hdrInfo, depthInfo));
        ASSERT_NE(hdrInfo.NativeTexture, nullptr);
        ASSERT_NE(depthInfo.NativeTexture, nullptr);
        for (std::size_t j = 0u; j < i; ++j)
        {
            EXPECT_NE(hdrInfo.NativeTexture, seenHdr[j]) << "sceneHdr slot reused before ring wrapped";
            EXPECT_NE(depthInfo.NativeTexture, seenDepth[j]) << "sceneDepth slot reused before ring wrapped";
        }
        seenHdr[i] = hdrInfo.NativeTexture;
        seenDepth[i] = depthInfo.NativeTexture;
    }
    session.WaitForGpu();
    {
        std::vector<std::uint8_t> closeHdrBytes;
        std::vector<std::uint8_t> closeDepthBytes;
        ASSERT_TRUE(session.RenderViewHdrAndDepth(42u, dollyMapping.Camera, 160u, 90u, closeHdrBytes, closeDepthBytes));
        const float closeMedianDist = computeMedianHitDist(closeDepthBytes);
        ASSERT_GT(closeMedianDist, 0.0f);
        EXPECT_LT(closeMedianDist, farMedianDist) << "Expected closer ray distances after dollying forward";
    }
    {
        GpuNativeMetalTextureInfo hdrWrap{};
        GpuNativeMetalTextureInfo depthWrap{};
        ASSERT_TRUE(session.RenderViewGpuOnly(42u, dollyMapping.Camera, 160u, 90u, hdrWrap, depthWrap));
        EXPECT_EQ(hdrWrap.NativeTexture, seenHdr[1]) << "Expected ring buffer to wrap cleanly after 4 slots";
    }
    session.WaitForGpu();
#endif

    session.ReleaseViewRenderer(42u);
    const auto gpuErrors = session.DrainGpuErrors();
    EXPECT_TRUE(gpuErrors.empty()) << (gpuErrors.empty() ? "" : gpuErrors.front());
}

TEST(IntertidalGpu, SceneIntersectionBakesObstaclesAndHidesSyntheticRock)
{
    IntertidalSession session;
    session.SetMode(IntertidalMode::SceneIntersection);
    session.SetIntersectionLook(0.18f, true);

    IntertidalSceneSdfInput sdf{};
    sdf.SeabedZ = 0.06f;
    sdf.ObstaclePadding = 0.0f;
    sdf.ContentHash = 12345u;
    IntertidalSceneObstacle pillar{};
    pillar.CenterShape = {1.038f, 0.95f, 0.34f, 2.0f};
    pillar.HalfExtentsRadius = {0.22f, 0.22f, 0.45f, 0.0f};
    pillar.AxisX = {1.0f, 0.0f, 0.0f, 0.0f};
    pillar.AxisY = {0.0f, 1.0f, 0.0f, 0.0f};
    pillar.AxisZ = {0.0f, 0.0f, 1.0f, 0.0f};
    sdf.Obstacles.push_back(pillar);

    ASSERT_TRUE(session.UpdateSceneObstacles(sdf));
    std::string err;
    ASSERT_TRUE(session.Initialize(IntertidalQuality::Lite, IntertidalSolver::Adaptive, {}, &err)) << err;
    session.Warmup(0.5f);
    session.StepSimulation(1.0f / 60.0f);

    IntertidalSceneCameraMapping mapping{};
    const float proj = 1.0f / std::tan(45.0f * (3.14159265358979323846f / 360.0f));
    ASSERT_TRUE(MapLuciaCameraToIntertidal(
        {0.0f, 4.0f, -5.5f}, {0.0f, 4.0f, -5.5f},
        {0.0f, -0.59f, 0.807f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.807f, 0.59f},
        proj / (16.0f / 9.0f), proj,
        {0.0f, 0.0f, 0.0f}, Mathematics::Quaternion::Identity(), {5.0f, 5.0f, 5.0f},
        mapping));

    std::vector<std::uint8_t> hdrBytes;
    std::vector<std::uint8_t> depthBytes;
    ASSERT_TRUE(session.RenderViewHdrAndDepth(77u, mapping.Camera, 160u, 90u, hdrBytes, depthBytes));
    EXPECT_EQ(hdrBytes.size(), static_cast<std::size_t>(160u * 90u * 8u));
    EXPECT_EQ(depthBytes.size(), static_cast<std::size_t>(160u * 90u * 4u));

    const auto halfToFloat = [](std::uint16_t h) -> float {
        const std::uint32_t sign = (static_cast<std::uint32_t>(h & 0x8000u)) << 16u;
        const std::uint32_t exp = (h >> 10u) & 0x1Fu;
        const std::uint32_t mant = h & 0x03FFu;
        std::uint32_t bits = 0u;
        if (exp == 0u)
        {
            if (mant == 0u)
                bits = sign;
            else
            {
                std::uint32_t m = mant;
                std::uint32_t e = 127u - 15u + 1u;
                while ((m & 0x0400u) == 0u)
                {
                    m <<= 1u;
                    --e;
                }
                m &= 0x03FFu;
                bits = sign | (e << 23u) | (m << 13u);
            }
        }
        else if (exp == 31u)
        {
            bits = sign | 0x7F800000u | (mant << 13u);
        }
        else
        {
            bits = sign | ((exp + 112u) << 23u) | (mant << 13u);
        }
        float out = 0.0f;
        std::memcpy(&out, &bits, sizeof(out));
        return out;
    };

    const auto* dists = reinterpret_cast<const float*>(depthBytes.data());
    const auto* hdrHalf = reinterpret_cast<const std::uint16_t*>(hdrBytes.data());
    const float pixelSize = (2.0f * std::tan(mapping.Camera.FovRad() * 0.5f)) / 90.0f;
    std::vector<float> hitHeightsZ;
    std::size_t hitCount = 0u;
    std::size_t discardCount = 0u;
    std::size_t waterVisiblePixels = 0u;
    for (std::uint32_t y = 0u; y < 90u; ++y)
    {
        for (std::uint32_t x = 0u; x < 160u; ++x)
        {
            const std::size_t i = static_cast<std::size_t>(y) * 160u + x;
            const float r = halfToFloat(hdrHalf[i * 4u + 0u]);
            const float g = halfToFloat(hdrHalf[i * 4u + 1u]);
            const float b = halfToFloat(hdrHalf[i * 4u + 2u]);
            const float a = halfToFloat(hdrHalf[i * 4u + 3u]);
            if (dists[i] > 0.0f && dists[i] < 50.0f)
            {
                ++hitCount;
                if (a > 0.1f && (r > 0.0f || g > 0.0f || b > 0.0f))
                    ++waterVisiblePixels;

                const float ox = (static_cast<float>(x) + 0.5f - 80.0f) * pixelSize;
                const float oy = (static_cast<float>(y) + 0.5f - 45.0f) * pixelSize;
                const Mathematics::Vector3 rawRay{
                    mapping.Camera.Forward().x + mapping.Camera.Right().x * ox - mapping.Camera.Up().x * oy,
                    mapping.Camera.Forward().y + mapping.Camera.Right().y * ox - mapping.Camera.Up().y * oy,
                    mapping.Camera.Forward().z + mapping.Camera.Right().z * ox - mapping.Camera.Up().z * oy,
                };
                const Mathematics::Vector3 rayDir = rawRay.NormalizeOr({0.0f, 1.0f, 0.0f});
                hitHeightsZ.push_back(mapping.Camera.Eye().z + rayDir.z * dists[i]);
            }
            else if (dists[i] >= 1000.0f)
            {
                ++discardCount;
                EXPECT_LE(a, 0.002f) << "Discarded pixel must have near-zero alpha";
            }
        }
    }
    EXPECT_GT(hitCount, 100u) << "Expected water/foam pixels inside the simulation box";
    EXPECT_GT(waterVisiblePixels, 100u) << "Expected visible linear RGB + alpha on water hit pixels";
    EXPECT_GT(discardCount, 100u) << "Expected outside-box/dry-obstacle pixels discarded";
    ASSERT_FALSE(hitHeightsZ.empty());
    std::sort(hitHeightsZ.begin(), hitHeightsZ.end());
    const float medianZ = hitHeightsZ[hitHeightsZ.size() / 2u];
    EXPECT_GT(medianZ, 0.24f) << "Expected open-basin water surface near SEA_LEVEL (0.34 m), not collapsed";
    EXPECT_LT(medianZ, 0.48f) << "Expected open-basin water surface near SEA_LEVEL (0.34 m)";

    session.ReleaseViewRenderer(77u);
    const auto gpuErrors = session.DrainGpuErrors();
    EXPECT_TRUE(gpuErrors.empty()) << (gpuErrors.empty() ? "" : gpuErrors.front());
}

TEST(IntertidalGpu, CustomTriangleMeshSdfClipsWater)
{
    IntertidalSession session;
    session.SetMode(IntertidalMode::SceneIntersection);
    session.SetIntersectionLook(0.18f, true);

    IntertidalSceneSdfInput sdf{};
    sdf.SeabedZ = 0.06f;
    sdf.ObstaclePadding = 0.0f;
    sdf.ContentHash = 98765u;

    // Closed box mesh centered at (1.038, 0.90, 0.35) expressed as 12 explicit triangles.
    const float x0 = 0.84f, x1 = 1.24f;
    const float y0 = 0.70f, y1 = 1.10f;
    const float z0 = 0.00f, z1 = 0.72f;
    const std::array<std::array<float, 3>, 8> v{{
        {x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0},
        {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1},
    }};
    const std::array<std::array<int, 3>, 12> idx{{
        {0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7},
        {0, 1, 5}, {0, 5, 4}, {1, 2, 6}, {1, 6, 5},
        {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7},
    }};
    for (const auto& t : idx)
    {
        IntertidalSceneTriangle tri{};
        tri.V0 = {v[t[0]][0], v[t[0]][1], v[t[0]][2], 0.0f};
        tri.V1 = {v[t[1]][0], v[t[1]][1], v[t[1]][2], 0.0f};
        tri.V2 = {v[t[2]][0], v[t[2]][1], v[t[2]][2], 0.0f};
        sdf.Triangles.push_back(tri);
    }
    IntertidalSceneMeshRange range{};
    range.AabbMinStart = {x0, y0, z0, 0.0f};
    range.AabbMaxCount = {x1, y1, z1, static_cast<float>(sdf.Triangles.size())};
    sdf.MeshRanges.push_back(range);

    ASSERT_TRUE(session.UpdateSceneObstacles(sdf));
    std::string err;
    ASSERT_TRUE(session.Initialize(IntertidalQuality::Lite, IntertidalSolver::Adaptive, {}, &err)) << err;
    session.Warmup(0.4f);
    session.StepSimulation(1.0f / 60.0f);

    IntertidalSceneCameraMapping mapping{};
    const float proj = 1.0f / std::tan(45.0f * (3.14159265358979323846f / 360.0f));
    ASSERT_TRUE(MapLuciaCameraToIntertidal(
        {0.0f, 4.0f, -5.5f}, {0.0f, 4.0f, -5.5f},
        {0.0f, -0.59f, 0.807f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.807f, 0.59f},
        proj / (16.0f / 9.0f), proj,
        {0.0f, 0.0f, 0.0f}, Mathematics::Quaternion::Identity(), {5.0f, 5.0f, 5.0f},
        mapping));

    std::vector<std::uint8_t> hdrBytes;
    std::vector<std::uint8_t> depthBytes;
    ASSERT_TRUE(session.RenderViewHdrAndDepth(88u, mapping.Camera, 160u, 90u, hdrBytes, depthBytes));

    const auto* dists = reinterpret_cast<const float*>(depthBytes.data());
    std::size_t hits = 0u;
    std::size_t misses = 0u;
    for (std::size_t i = 0u; i < 160u * 90u; ++i)
    {
        if (dists[i] > 0.0f && dists[i] < 50.0f)
            ++hits;
        else if (dists[i] >= 1000.0f)
            ++misses;
    }
    EXPECT_GT(hits, 100u);
    EXPECT_GT(misses, 100u);

    session.ReleaseViewRenderer(88u);
    const auto gpuErrors = session.DrainGpuErrors();
    EXPECT_TRUE(gpuErrors.empty()) << (gpuErrors.empty() ? "" : gpuErrors.front());
}
#endif
