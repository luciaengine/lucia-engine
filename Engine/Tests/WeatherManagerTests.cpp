#include "Engine/Rendering/LensSnow.h"
#include "Engine/Weather/SnowGeometry.h"
#include "Engine/Weather/SnowPowderSim.h"
#include "Engine/Weather/SnowTrackField.h"
#include "Engine/Weather/Snowpack.h"
#include "ECSModules/Rendering/Systems/SnowPhysicsSystem.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/SphereColliderShape.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "Components/Weather/WeatherManager.h"
#include "Components/Weather/SurfaceWeathering.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Engine/Weather/RainShelter.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "ECSModules/Rendering/Systems/TransformHierarchySystem.h"
#include "Components/Weather/WeatherReceiver.h"
#include "Components/Rendering/Particles.h"
#include "Components/Rendering/Ocean.h"
#include "Components/Rendering/PostProcessEffects/AtmosphericCloudLayer.h"
#include "Components/Rendering/PostProcessEffects/RainSettingsEffect.h"
#include "Components/Rendering/PostProcessEffects/VolumetricClouds.h"
#include "Components/Rendering/PostProcessEffects/VolumetricFogEffect.h"
#include "Engine/Weather/WeatherSystem.h"
#include "ECS/ECSTemplates.h"
#include "Scene/SceneIO.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>

using namespace GameEngine;

TEST(WeatherManager, CrossesNewYearAndBlendsFromTheCurrentWeather)
{
    ECS::World world;
    Components::WeatherManager manager{};
    manager.DayOfYear = 365;
    manager.TimeOfDayHours = 23.0;
    manager.DayLengthSeconds = 24;
    manager.Condition = Components::WeatherCondition::Rain;
    manager.TransitionSeconds = 4;
    auto entity = world.Create(manager);
    Engine::WeatherSystem system;
    system.Update(world, 2);
    const auto* weather = entity.Get<Components::WeatherManager>();
    EXPECT_EQ(weather->DayOfYear, 1);
    EXPECT_EQ(weather->TimeOfDayHours, 1);
    EXPECT_EQ(weather->Season, Components::WeatherSeason::Winter);
    EXPECT_FLOAT_EQ(weather->Rain, 0.5f);
    entity.GetForWrite<Components::WeatherManager>()->Condition = Components::WeatherCondition::Snow;
    system.Update(world, 2);
    EXPECT_FLOAT_EQ(weather->Rain, 0.25f);
    EXPECT_FLOAT_EQ(weather->Snow, 0.5f);
}

TEST(WeatherManager, DrivesOnlyConnectedFogAndParticleEmitters)
{
    ECS::World world;
    Components::WeatherManager manager{};
    manager.Condition = Components::WeatherCondition::Hail;
    manager.TransitionSeconds = 0;
    world.Create(manager);
    Components::WeatherReceiver receiver{};
    receiver.Particles = Components::WeatherParticleKind::Snow;
    auto linked = world.Create(receiver, Components::VolumetricFogEffect{}, Components::ParticleEmitter3D{});
    auto independent = world.Create(Components::VolumetricFogEffect{});
    Engine::WeatherSystem system;
    system.Update(world, 0);
    EXPECT_FALSE(linked.Get<Components::ParticleEmitter3D>()->Emitting);
    EXPECT_GT(linked.Get<Components::VolumetricFogEffect>()->Intensity, 0);
    EXPECT_NE(linked.Get<Components::VolumetricFogEffect>()->Intensity, independent.Get<Components::VolumetricFogEffect>()->Intensity);
    linked.GetForWrite<Components::WeatherReceiver>()->Particles = Components::WeatherParticleKind::Hail;
    system.Update(world, 0);
    EXPECT_TRUE(linked.Get<Components::ParticleEmitter3D>()->Emitting);
}


TEST(WeatherManager, SavedSceneResumesTheTransitionAndDriesAfterRain)
{
    const TestUtils::ScopedTempDir directory(TestUtils::MakeUniqueTempDirectory("weather_scene"));
    const auto path = directory.Path() / "weather.scene";
    ECS::World source;
    Components::WeatherManager manager{};
    manager.Condition = Components::WeatherCondition::Rain;
    manager.TransitionSeconds = 4;
    manager.DryingSeconds = 10;
    auto entity = source.Create(manager);
    Engine::WeatherSystem system;
    system.Update(source, 1);
    ASSERT_FLOAT_EQ(entity.Get<Components::WeatherManager>()->Wetness, 0.25f);
    ASSERT_TRUE(Scene::WriteSceneFile(source, path));
    ECS::World loaded;
    ASSERT_TRUE(Scene::ReadSceneInto(loaded, path, {}));
    const auto active = Engine::WeatherSystem::FindManager(loaded);
    ASSERT_TRUE(active.IsValid());
    system.Update(loaded, 3);
    auto* weather = loaded.GetComponentForWrite<Components::WeatherManager>(active);
    EXPECT_FLOAT_EQ(weather->Rain, 1);
    EXPECT_FLOAT_EQ(weather->Wetness, 1);
    weather->Condition = Components::WeatherCondition::Clear;
    weather->TransitionSeconds = 0;
    system.Update(loaded, 2);
    EXPECT_FLOAT_EQ(weather->Rain, 0);
    EXPECT_FLOAT_EQ(weather->Wetness, 0.8f);
}

TEST(WeatherManager, CalendarUsesMeteorologicalSeasonsInBothHemispheres)
{
    ECS::World world;
    auto entity = world.Create(Components::WeatherManager{});
    Engine::WeatherSystem system;
    auto* weather = entity.GetForWrite<Components::WeatherManager>();
    for (const auto& [day, season] : {std::pair{60, Components::WeatherSeason::Spring},
                                      std::pair{152, Components::WeatherSeason::Summer},
                                      std::pair{244, Components::WeatherSeason::Autumn},
                                      std::pair{335, Components::WeatherSeason::Winter}})
    {
        weather->DayOfYear = day;
        weather->SouthernHemisphere = false;
        system.Update(world, 0);
        EXPECT_EQ(weather->Season, season);
        weather->SouthernHemisphere = true;
        system.Update(world, 0);
        EXPECT_EQ(static_cast<int>(weather->Season), (static_cast<int>(season) + 2) % 4);
    }
}

TEST(WeatherManager, ExposedAndShelteredGatesShareMetalAndKeepRustThroughDryingAndReload)
{
    ECS::World world;
    const auto scene = std::filesystem::path(GE_REPO_SOURCE_DIR) / "Tests/EditorHarness/planar-rain/Assets/Scenes/WeatheringGates.scene";
    ASSERT_TRUE(Scene::ReadSceneInto(world, scene, {}));
    Engine::Renderer::TransformHierarchySystem transforms;
    transforms.Update(world, 0);
    const auto& shelters = Engine::CollectRainShelters(world);
    EXPECT_TRUE(shelters.Covers({1.6f, 1.2f, 0}));
    EXPECT_FALSE(shelters.Covers({1.6f, 3.0f, 0}));
    EXPECT_FALSE(shelters.Covers({-1.6f, 1.2f, 0}));
    const auto check = [](ECS::World& state, float wet, float64 rust)
    {
        int outsideCount = 0;
        int shelteredCount = 0;
        const GUID metal("0618a157-f1a6-4a05-85f0-27661acb5006");
        state.Query<ECS::Read<Components::SurfaceWeathering>, ECS::Read<Components::WorldTransform>,
                    ECS::Read<Components::MeshRenderer>>().Each(
            [&](const Components::SurfaceWeathering& surface, const Components::WorldTransform& pose,
                const Components::MeshRenderer& mesh)
            {
                EXPECT_EQ(mesh.materialAssetGuid.Guid, metal);
                const bool outside = pose.Position.X < 0;
                EXPECT_FLOAT_EQ(surface.Wetness, outside ? wet : 0);
                EXPECT_DOUBLE_EQ(surface.Rust, outside ? rust : 0.0);
                if (outside) ++outsideCount;
                else ++shelteredCount;
            });
        EXPECT_EQ(outsideCount, 1);
        EXPECT_EQ(shelteredCount, 1);
    };
    Engine::WeatherSystem weather;
    weather.Update(world, 8);
    check(world, 1.0f, 0.4);
    world.GetComponentForWrite<Components::WeatherManager>(weather.FindManager(world))->Condition =
        Components::WeatherCondition::Clear;
    weather.Update(world, 8);
    check(world, 0, 0.5);
    const TestUtils::ScopedTempDir directory(TestUtils::MakeUniqueTempDirectory("gate_weathering"));
    const auto save = directory.Path() / "Gates.scene";
    ASSERT_TRUE(Scene::WriteSceneFile(world, save));
    ECS::World loaded;
    ASSERT_TRUE(Scene::ReadSceneInto(loaded, save, {}));
    Engine::Renderer::TransformHierarchySystem loadedTransforms;
    loadedTransforms.Update(loaded, 0);
    weather.Update(loaded, 60);
    check(loaded, 0, 0.5);
    loaded.GetComponentForWrite<Components::WeatherManager>(weather.FindManager(loaded))->Condition =
        Components::WeatherCondition::Rain;
    weather.Update(loaded, 2);
    check(loaded, 1, 0.6);
}

TEST(WeatherManager, SlowOxidationAdvancesEvenOnShortTicks)
{
    ECS::World world;
    Components::WeatherManager manager{};
    manager.Condition = Components::WeatherCondition::Rain;
    manager.TransitionSeconds = 0;
    world.Create(manager);
    Components::SurfaceWeathering surface{};
    surface.SecondsToRust = 31536000;
    surface.Rust = 0.5;
    auto gate = world.Create(Components::WorldTransform{}, surface);
    Engine::WeatherSystem weather;
    weather.Update(world, 1.0f / 60.0f);
    EXPECT_GT(gate.Get<Components::SurfaceWeathering>()->Rust, 0.5);
}


TEST(WeatherManager, OrdinaryRoofFollowsItsMeshAndLeavesTheOpeningExposed)
{
    ECS::World world;
    Components::MeshRenderer mesh{};
    mesh.modelAssetGuid.Set(Engine::Renderer::PrimitiveGenerator::CubeGuid());
    mesh.shadowCasting = Components::ShadowCasting::Off;
    Components::WorldTransform pose{};
    pose.Basis[0].x = 2;
    pose.Basis[1].y = 0.1f;
    pose.Basis[2].z = 3;
    pose.Position.Y = 3;
    pose.Position.X = -2;
    auto left = world.Create(mesh, pose);
    pose.Position.X = 2;
    auto right = world.Create(mesh, pose);
    // A broad ground mesh shares the same map without consuming the roof's resolution.
    Components::WorldTransform ground{};
    ground.Basis[0].x = 20000;
    ground.Basis[2].z = 20000;
    ground.Position.Y = -2;
    Components::MeshRenderer plane{};
    plane.modelAssetGuid.Set(Engine::Renderer::PrimitiveGenerator::PlaneGuid());
    world.Create(plane, ground);

    const auto& field = Engine::CollectRainShelters(world);
    Mathematics::Vector3 hit{};
    ASSERT_TRUE(field.IntersectDrop({2, 5, 0}, {2, -3, 0}, 0, hit));
    EXPECT_GT(hit.y, 3);
    ASSERT_TRUE(field.IntersectDrop({0, 5, 0}, {0, -3, 0}, 0, hit));
    EXPECT_NEAR(hit.y, -2, 0.001f);
    EXPECT_FALSE(field.IntersectDrop({2, 5, 0}, {2, 4, 0}, 0, hit));
    EXPECT_TRUE(field.Covers({-2, 1, 0}));
    EXPECT_TRUE(field.Covers({2, 1, 0}));
    EXPECT_FALSE(field.Covers({0, 1, 0}));
    EXPECT_FALSE(field.Covers({2, 4, 0}));
    EXPECT_FALSE(field.Covers({2, 3, 0}, right.GetHandle().Bits()));
    left.GetForWrite<Components::WorldTransform>()->Position.X = 0;
    EXPECT_TRUE(Engine::CollectRainShelters(world).Covers({0, 1, 0}));
    EXPECT_FALSE(Engine::CollectRainShelters(world).Covers({-2, 1, 0}));
    right.SetEnabled<Components::MeshRenderer>(false);
    EXPECT_FALSE(Engine::CollectRainShelters(world).Covers({2, 1, 0}));
    right.SetEnabled<Components::MeshRenderer>(true);
    EXPECT_TRUE(Engine::CollectRainShelters(world).Covers({2, 1, 0}));
}

TEST(WeatherManager, MovingRoofReusesMeshRangesUntilTheLastInstanceLeaves)
{
    ECS::World world;
    Components::MeshRenderer roof{};
    roof.modelAssetGuid.Set(Engine::Renderer::PrimitiveGenerator::CubeGuid());
    Components::WorldTransform pose{};
    pose.Position.Y = 3.0f;
    auto entity = world.Create(roof, pose);
    const auto& first = Engine::CollectRainShelters(world);
    const auto builds = first.RangeBuildCount;
    EXPECT_TRUE(first.Covers({0, 1, 0}));

    entity.GetForWrite<Components::WorldTransform>()->Position.X = 8.0f;
    const auto& moved = Engine::CollectRainShelters(world);
    EXPECT_EQ(moved.RangeBuildCount, builds);
    EXPECT_FALSE(moved.Covers({0, 1, 0}));
    EXPECT_TRUE(moved.Covers({8, 1, 0}));

    entity.SetEnabled<Components::MeshRenderer>(false);
    EXPECT_FALSE(Engine::CollectRainShelters(world).Covers({8, 1, 0}));
    entity.SetEnabled<Components::MeshRenderer>(true);
    EXPECT_EQ(Engine::CollectRainShelters(world).RangeBuildCount, builds + 1);
}

TEST(WeatherManager, UnresolvedMeshGuidsDoNotForceFullRainShelterRescanEveryCall)
{
    ECS::World world;
    Components::MeshRenderer roof{};
    roof.modelAssetGuid.Set(Engine::Renderer::PrimitiveGenerator::CubeGuid());
    Components::WorldTransform roofPose{};
    roofPose.Basis[0].x = 2.0f;
    roofPose.Basis[1].y = 0.2f;
    roofPose.Basis[2].z = 2.0f;
    roofPose.Position.Y = 3.0f;
    auto roofEntity = world.Create(roof, roofPose);

    Components::MeshRenderer unresolved{};
    unresolved.modelAssetGuid.Set(GUID::Derive(GUID{}, "missing-shelter-mesh"));
    for (int i = 0; i < 64; ++i)
    {
        Components::WorldTransform pose{};
        pose.Position.X = static_cast<float>(i);
        world.Create(unresolved, pose);
    }

    const Engine::RainShelterField& first = Engine::CollectRainShelters(world);
    const uint64 scan1 = first.ScanCount;
    EXPECT_GT(scan1, 0u);
    EXPECT_TRUE(first.Covers({0.0f, 1.0f, 0.0f}));

    EXPECT_EQ(Engine::CollectRainShelters(world).ScanCount, scan1);
    EXPECT_EQ(Engine::CollectRainShelters(world).ScanCount, scan1);

    roofEntity.GetForWrite<Components::WorldTransform>()->Position.X = 10.0f;
    const Engine::RainShelterField& moved = Engine::CollectRainShelters(world);
    EXPECT_EQ(moved.ScanCount, scan1 + 1);
    EXPECT_FALSE(moved.Covers({0.0f, 1.0f, 0.0f}));
    EXPECT_TRUE(moved.Covers({10.0f, 1.0f, 0.0f}));
}

TEST(WeatherManager, RainShelterCacheIsolatesMultipleWorldsWithoutThrashing)
{
    ECS::World worldA;
    Components::MeshRenderer roofA{};
    roofA.modelAssetGuid.Set(Engine::Renderer::PrimitiveGenerator::CubeGuid());
    Components::WorldTransform poseA{};
    poseA.Position = {0.0f, 3.0f, 0.0f};
    worldA.Create(roofA, poseA);

    ECS::World worldB;
    Components::MeshRenderer roofB{};
    roofB.modelAssetGuid.Set(Engine::Renderer::PrimitiveGenerator::CubeGuid());
    Components::WorldTransform poseB{};
    poseB.Position = {20.0f, 3.0f, 0.0f};
    worldB.Create(roofB, poseB);

    const Engine::RainShelterField& fieldA1 = Engine::CollectRainShelters(worldA);
    const uint64 scanA1 = fieldA1.ScanCount;
    const uint64 buildsA1 = fieldA1.RangeBuildCount;
    EXPECT_TRUE(fieldA1.Covers({0.0f, 1.0f, 0.0f}));
    EXPECT_FALSE(fieldA1.Covers({20.0f, 1.0f, 0.0f}));

    const Engine::RainShelterField& fieldB1 = Engine::CollectRainShelters(worldB);
    const uint64 scanB1 = fieldB1.ScanCount;
    const uint64 buildsB1 = fieldB1.RangeBuildCount;
    EXPECT_TRUE(fieldB1.Covers({20.0f, 1.0f, 0.0f}));
    EXPECT_FALSE(fieldB1.Covers({0.0f, 1.0f, 0.0f}));

    const Engine::RainShelterField& fieldA2 = Engine::CollectRainShelters(worldA);
    EXPECT_EQ(fieldA2.ScanCount, scanA1);
    EXPECT_EQ(fieldA2.RangeBuildCount, buildsA1);
    EXPECT_TRUE(fieldA2.Covers({0.0f, 1.0f, 0.0f}));
    EXPECT_FALSE(fieldA2.Covers({20.0f, 1.0f, 0.0f}));

    const Engine::RainShelterField& fieldB2 = Engine::CollectRainShelters(worldB);
    EXPECT_EQ(fieldB2.ScanCount, scanB1);
    EXPECT_EQ(fieldB2.RangeBuildCount, buildsB1);
    EXPECT_TRUE(fieldB2.Covers({20.0f, 1.0f, 0.0f}));
    EXPECT_FALSE(fieldB2.Covers({0.0f, 1.0f, 0.0f}));
}

TEST(WeatherManager, WeatherDrivesFullVolumetricCloudMorphologyFromClearToStorm)
{
    ECS::World world;
    Components::WeatherManager manager{};
    manager.Condition = Components::WeatherCondition::Clear;
    manager.TransitionSeconds = 0.0f;
    auto managerEntity = world.Create(manager);

    auto receiverEntity = world.Create(
        Components::WeatherReceiver{},
        Components::VolumetricClouds{},
        Components::AtmosphericCloudLayer{});

    Engine::WeatherSystem system;
    system.Update(world, 0.0f);

    const auto clearClouds = *receiverEntity.Get<Components::VolumetricClouds>();
    EXPECT_FLOAT_EQ(clearClouds.DensityMultiplier, 0.0f);
    EXPECT_LT(clearClouds.DensityOffset, -4.5f);

    auto* mutableManager = managerEntity.GetForWrite<Components::WeatherManager>();
    mutableManager->Condition = Components::WeatherCondition::Storm;
    system.Update(world, 0.0f);

    const auto stormClouds = *receiverEntity.Get<Components::VolumetricClouds>();
    EXPECT_GT(stormClouds.DensityMultiplier, 0.9f);
    EXPECT_GT(stormClouds.DensityOffset, clearClouds.DensityOffset);
    EXPECT_GT(stormClouds.Thickness, clearClouds.Thickness);
    EXPECT_LT(stormClouds.Altitude, clearClouds.Altitude);
    EXPECT_GT(stormClouds.LightAbsorptionTowardSun, clearClouds.LightAbsorptionTowardSun);
    EXPECT_LT(stormClouds.DarknessThreshold, clearClouds.DarknessThreshold);
    EXPECT_LT(stormClouds.BaseBrightness, clearClouds.BaseBrightness);
    EXPECT_GT(stormClouds.BaseSpeed, clearClouds.BaseSpeed);
}

TEST(WeatherManager, WeatherDrivesOceanWindSpeed)
{
    ECS::World world;
    Components::WeatherManager manager{};
    manager.Condition = Components::WeatherCondition::Clear;
    manager.TransitionSeconds = 0.0f;
    auto managerEntity = world.Create(manager);

    auto receiverEntity = world.Create(
        Components::WeatherReceiver{},
        Components::OceanRenderer{});

    Engine::WeatherSystem system;
    system.Update(world, 0.0f);
    const float calmWind = receiverEntity.Get<Components::OceanRenderer>()->GlobalWindSpeed;

    managerEntity.GetForWrite<Components::WeatherManager>()->Condition = Components::WeatherCondition::Storm;
    system.Update(world, 0.0f);
    const float stormWind = receiverEntity.Get<Components::OceanRenderer>()->GlobalWindSpeed;

    EXPECT_GT(stormWind, calmWind);
    EXPECT_LE(stormWind, 40.0f);
}

TEST(WeatherManager, SteadyWeatherDoesNotOverwriteManualRainEditAndLeavesLensRainIndependent)
{
    ECS::World world;
    Components::WeatherManager manager{};
    manager.Condition = Components::WeatherCondition::Storm;
    manager.TransitionSeconds = 0.0f;
    auto managerEntity = world.Create(manager);

    Components::RainSettingsEffect rainSettings{};
    rainSettings.LensRainIntensity = 0.35f;
    auto receiverEntity = world.Create(
        Components::WeatherReceiver{},
        rainSettings);

    Engine::WeatherSystem system;
    system.Update(world, 0.0f);
    EXPECT_FLOAT_EQ(receiverEntity.Get<Components::RainSettingsEffect>()->RainIntensity, 1.0f);
    EXPECT_FLOAT_EQ(receiverEntity.Get<Components::RainSettingsEffect>()->LensRainIntensity, 0.35f);

    // Manual edit while weather stays Storm must persist.
    receiverEntity.GetForWrite<Components::RainSettingsEffect>()->RainIntensity = 0.0f;
    system.Update(world, 1.0f / 60.0f);
    EXPECT_FLOAT_EQ(receiverEntity.Get<Components::RainSettingsEffect>()->RainIntensity, 0.0f);
    EXPECT_FLOAT_EQ(receiverEntity.Get<Components::RainSettingsEffect>()->LensRainIntensity, 0.35f);

    // Changing weather condition resumes driving RainIntensity without touching LensRainIntensity.
    managerEntity.GetForWrite<Components::WeatherManager>()->Condition = Components::WeatherCondition::Clear;
    system.Update(world, 0.0f);
    EXPECT_FLOAT_EQ(receiverEntity.Get<Components::RainSettingsEffect>()->RainIntensity, 0.0f);
    EXPECT_FLOAT_EQ(receiverEntity.Get<Components::RainSettingsEffect>()->LensRainIntensity, 0.35f);

    managerEntity.GetForWrite<Components::WeatherManager>()->Condition = Components::WeatherCondition::Rain;
    system.Update(world, 0.0f);
    EXPECT_FLOAT_EQ(receiverEntity.Get<Components::RainSettingsEffect>()->RainIntensity, 1.0f);
    EXPECT_FLOAT_EQ(receiverEntity.Get<Components::RainSettingsEffect>()->LensRainIntensity, 0.35f);
}

TEST(GlobalSnow, LensCrystalsLandOnlyLookingUpAndMeltAfterLookingAway)
{
    Engine::Renderer::LensSnow lens;
    for (int i = 0; i < 16; ++i)
        EXPECT_FALSE(lens.Advance(i * 0.25f, 0.2f, 4));
    for (int i = 16; i <= 24; ++i)
        EXPECT_FALSE(lens.Advance(i * 0.25f, 1, 0));
    for (int i = 25; i <= 32; ++i)
        lens.Advance(i * 0.25f, 1, 4);
    EXPECT_FLOAT_EQ(lens.Landings[0], 8);
    EXPECT_FLOAT_EQ(lens.Landings[1], 7);
    EXPECT_TRUE(lens.Advance(9, 0, 4));
    EXPECT_FLOAT_EQ(lens.Landings[0], 8);
    EXPECT_LT(lens.Landings[1], 0);
    EXPECT_FALSE(lens.Advance(10, 0, 0));
}

TEST(GlobalSnow, HeavySnowAddsFlakeLayersWithoutAcceleratingAccumulation)
{
    Engine::Snowpack pack;
    Components::SnowEffect settings{};
    pack.Advance(settings, 0, 1);
    EXPECT_FLOAT_EQ(pack.Data().Cover.y, 0.75f);
    settings.Snowfall = 1;
    pack.Advance(settings, 0, 1);
    EXPECT_FLOAT_EQ(pack.Data().Cover.y, 1);
    settings.Snowfall = 34;
    pack.Advance(settings, 0, 1);
    EXPECT_FLOAT_EQ(pack.Data().Cover.y, 2);
    settings.Snowfall = 120;
    pack.Advance(settings, 0.25f, 1);
    EXPECT_FLOAT_EQ(pack.Data().Cover.y, 4);
    EXPECT_FLOAT_EQ(pack.Data().Cover.x, settings.StartDepth + 0.0005f);
    pack.Advance(settings, 0, 0.5f);
    EXPECT_FLOAT_EQ(pack.Data().Cover.y, 2);
    settings.Temperature = 2;
    pack.Advance(settings, 0, 1);
    EXPECT_FLOAT_EQ(pack.Data().Cover.y, 0);
}

TEST(GlobalSnow, DepositsRefillsTracksFreezesAndThaws)
{
    Engine::Snowpack pack;
    Components::SnowEffect settings{};
    settings.StartDepth = 0.08f;
    settings.Accumulation = 10.0f;
    settings.Snowfall = 1.0f;
    settings.FreezeSeconds = 4;
    settings.Temperature = -5;
    pack.Advance(settings, 0.0f, 1);
    pack.Step({1, 0, 2}, -1.5f, 0.03f);
    ASSERT_EQ(pack.Data().Optics.z, 1);
    for (int i = 0; i < 16; ++i)
        pack.Advance(settings, 0.25f, 1);
    EXPECT_NEAR(pack.Data().Cover.x, 0.12f, 1e-5f);
    EXPECT_EQ(pack.Data().Optics.z, 0);
    EXPECT_FLOAT_EQ(pack.Data().Cover.w, 1);
    EXPECT_GT(pack.Data().Cover.z, 0.9f);
    settings.Temperature = 10;
    for (int i = 0; i < 80; ++i)
        pack.Advance(settings, 0.25f, 1);
    EXPECT_FLOAT_EQ(pack.Data().Cover.x, 0);
    EXPECT_FLOAT_EQ(pack.Data().Cover.y, 0);
    EXPECT_FLOAT_EQ(pack.Data().Cover.z, 0);
    EXPECT_FLOAT_EQ(pack.Data().Cover.w, 0);
}

TEST(GlobalSnow, TracksFollowGroundedStrideAndResetOnDisable)
{
    ECS::World world;
    Engine::SnowExtraction extraction;
    Components::CharacterController controller{};
    controller.grounded = true;
    auto walker = world.Create(controller, Components::WorldTransform{});
    auto volume = world.Create(Components::PostProcessVolume{}, Components::SnowEffect{});
    extraction.Extract(world, 0.1f, volume.GetHandle());
    walker.GetForWrite<Components::WorldTransform>()->Position.Z = 1.12;
    auto snow = extraction.Extract(world, 0.1f, volume.GetHandle());
    ASSERT_EQ(snow.Optics.z, 2);
    EXPECT_LT(snow.Prints[0].x * snow.Prints[1].x, 0);
    walker.GetForWrite<Components::CharacterController>()->grounded = false;
    walker.GetForWrite<Components::WorldTransform>()->Position.Z = 2.24;
    EXPECT_EQ(extraction.Extract(world, 0.1f, volume.GetHandle()).Optics.z, 2);
    volume.GetForWrite<Components::SnowEffect>()->Enabled = false;
    EXPECT_EQ(extraction.Extract(world, 0.1f, volume.GetHandle()).Cover.x, 0);
    volume.GetForWrite<Components::SnowEffect>()->Enabled = true;
    EXPECT_EQ(extraction.Extract(world, 0.1f, volume.GetHandle()).Optics.z, 0);
}

TEST(GlobalSnow, CompactionEasesTravelAndReducesTheNextSpray)
{
    Engine::Snowpack pack;
    Components::SnowEffect settings{};
    settings.StartDepth = 0.12f;
    settings.Snowfall = 0;
    pack.Advance(settings, 0, 1);
    const Mathematics::Vector3 point{0, 0, 0};
    const float loose = pack.GroundSpeedScale(point);
    EXPECT_LT(loose, 1);
    pack.Step(point, -1, 0.06f, 3, -1);
    const auto first = pack.Data().Kicks[0];
    EXPECT_GT(first.z, 0);
    EXPECT_EQ(first.w, -1);
    const float packed = pack.GroundSpeedScale(point);
    EXPECT_GT(packed, loose);
    EXPECT_EQ(pack.GroundSpeedScale({0, 1, 0}), loose);
    pack.Step(point, -1, 0.06f, 3, 1);
    EXPECT_EQ(pack.Data().Optics.z, 1);
    EXPECT_GT(pack.GroundSpeedScale(point), packed);
    EXPECT_LT(pack.Data().Kicks[0].z, first.z);
    EXPECT_GT(pack.Data().Kicks[0].z, 0);
    for (int i = 1; i <= 24; ++i)
        pack.Step({static_cast<float>(i), 0, 0}, 0, 0.05f);
    EXPECT_EQ(pack.Data().Kicks[0].x, 0);
    EXPECT_EQ(pack.GroundSpeedScale(point), loose);
    pack.Step(point, 0, 0.04f, 3);
    pack.Step({30, 0, 0}, 0, 0.04f, 3);
    EXPECT_EQ(pack.Data().Kicks[0].x, 23);
    EXPECT_EQ(pack.Data().Kicks[1].x, 24);
    for (int i = 0; i < 3; ++i)
        pack.Advance(settings, 0.25f, 1);
    EXPECT_EQ(pack.Data().Kicks[0].x, 0);
    EXPECT_EQ(pack.Data().Kicks[1].x, 0);
    EXPECT_EQ(pack.Data().Optics.z, 24);
}

TEST(GlobalSnow, RoofAndTeleportDoNotPlowSnow)
{
    ECS::World world;
    Components::MeshRenderer mesh{};
    mesh.modelAssetGuid.Set(Engine::Renderer::PrimitiveGenerator::CubeGuid());
    Components::WorldTransform roof{};
    roof.Position.Y = 3;
    roof.Basis[2].z = 4;
    world.Create(mesh, roof);
    auto volume = world.Create(Components::PostProcessVolume{}, Components::SnowEffect{});
    Components::CharacterController controller{};
    controller.grounded = true;
    auto walker = world.Create(controller, Components::WorldTransform{});
    Engine::SnowExtraction extraction;
    const auto sample = [&]() { return extraction.Extract(world, 0.2f, volume.GetHandle()); };
    sample();
    walker.GetForWrite<Components::WorldTransform>()->Position.Z = 0.6;
    EXPECT_EQ(sample().Optics.z, 0);
    EXPECT_EQ(walker.Get<Components::CharacterController>()->groundSpeedScale, 1);
    walker.GetForWrite<Components::WorldTransform>()->Position.X = 5;
    sample();
    EXPECT_LT(walker.Get<Components::CharacterController>()->groundSpeedScale, 1);
    walker.GetForWrite<Components::WorldTransform>()->Position.X = 12;
    EXPECT_EQ(sample().Optics.z, 0);
    walker.GetForWrite<Components::WorldTransform>()->Position.Z = 1.2;
    EXPECT_GT(sample().Kicks[0].z, 0);
    volume.GetForWrite<Components::SnowEffect>()->Tracks = 0;
    EXPECT_EQ(sample().Kicks[0].x, 0);
}

TEST(GlobalSnow, CapsRaiseTheProfileAndDoNotCrossAirBetweenLedges)
{
    Mesh source;
    for (float x : {0.0f, 2.0f})
    {
        const auto start = static_cast<uint32>(source.Vertices.size());
        for (const auto& v : {Vertex{{x, 0, 0}}, Vertex{{x+1, 0, 0}}, Vertex{{x+1, 0.2f, 1}}, Vertex{{x, 0.2f, 1}}})
            source.Vertices.push_back(v);
        for (uint32 i : {0u, 2u, 1u, 0u, 3u, 2u})
            source.Indices.push_back(start + i);
    }
    const auto cap = Engine::BuildSnowCover(source, Mathematics::Matrix3x3::Identity(), false);
    ASSERT_FALSE(cap.Indices.empty());
    EXPECT_GT(cap.MaxBounds[1], 0.3f);
    for (const auto& v : cap.Vertices)
        EXPECT_TRUE(v.Position[0] <= 1.15f || v.Position[0] >= 1.85f);
    for (auto index : cap.Indices)
        ASSERT_LT(index, cap.Vertices.size());
    const auto canopy = Engine::BuildSnowCover(source, Mathematics::Matrix3x3::Identity(), true);
    ASSERT_FALSE(canopy.Indices.empty());
    EXPECT_GT(canopy.MaxBounds[1], 0.2f);
    EXPECT_LT(canopy.MinBounds[1], 0);
    // Each connected shelf produces one closed surface (two sphere topologies).
    EXPECT_EQ(canopy.Indices.size() / 3 + 8, 2 * canopy.Vertices.size());
    EXPECT_EQ(canopy.Color0.size(), 4 * canopy.Vertices.size());
    for (const auto& v : canopy.Vertices)
    {
        const float support = 0.2f * v.Position[2];
        EXPECT_NEAR(v.Position[1], support, 0.055f);
        EXPECT_FLOAT_EQ(v.TexCoords[1], 1.0f);
    }
    for (const auto& v : cap.Vertices)
        EXPECT_FLOAT_EQ(v.TexCoords[1], 0.0f);
    for (auto index : canopy.Indices)
        ASSERT_LT(index, canopy.Vertices.size());
    for (auto& vertex : source.Vertices)
        vertex.Position[1] = 3.0f * vertex.Position[2];
    EXPECT_TRUE(Engine::BuildSnowCover(source, Mathematics::Matrix3x3::Identity(), false).Indices.empty());
    EXPECT_TRUE(Engine::BuildSnowCover({}, Mathematics::Matrix3x3::Identity(), false).Indices.empty());
}

TEST(GlobalSnow, TrackFieldBootPrintCompactsSoleAndPlowsForwardRim)
{
    EXPECT_LT(Engine::SnowTrackField::BootSoleSdf({0.0f, 0.06f}), 0.0f);
    EXPECT_LT(Engine::SnowTrackField::BootSoleSdf({0.0f, -0.095f}), 0.0f);
    EXPECT_GT(Engine::SnowTrackField::BootSoleSdf({0.25f, 0.0f}), 0.0f);

    Engine::SnowTrackField field(96u, 1.5f);
    field.PressBoot({0.0f, 0.0f, 0.0f}, 0.02f, 0.0f, false, 0.12f);

    const Engine::SnowTrackCell inside = field.SampleWorld(0.0f, 0.06f);
    EXPECT_LT(inside.HeightDelta, -0.05f);
    EXPECT_GT(inside.Compaction, 0.5f);

    float maxFrontRim = 0.0f;
    float maxRearRim = 0.0f;
    float maxLooseRim = 0.0f;
    for (float z = 0.16f; z <= 0.28f; z += 0.015f)
    {
        for (float x = -0.10f; x <= 0.10f; x += 0.015f)
        {
            const Engine::SnowTrackCell front = field.SampleWorld(x, z);
            const Engine::SnowTrackCell rear = field.SampleWorld(x, -z);
            maxFrontRim = std::max(maxFrontRim, front.HeightDelta);
            maxRearRim = std::max(maxRearRim, rear.HeightDelta);
            maxLooseRim = std::max(maxLooseRim, front.LooseRim);
        }
    }
    EXPECT_GT(maxFrontRim, 0.002f);
    EXPECT_GT(maxFrontRim, maxRearRim * 0.9f);
    EXPECT_GT(maxLooseRim, 0.05f);

    Engine::SnowTrackField leftField(96u, 1.5f);
    leftField.PressBoot({0.0f, 0.0f, 0.0f}, 0.02f, 0.0f, true, 0.12f);
    const Engine::SnowTrackCell rightEdge = field.SampleWorld(0.052f, 0.08f);
    const Engine::SnowTrackCell leftEdge = leftField.SampleWorld(-0.052f, 0.08f);
    EXPECT_NEAR(rightEdge.HeightDelta, leftEdge.HeightDelta, 0.025f);
}

TEST(GlobalSnow, TrackFieldSphereSweepCarvesTrenchAndSidePiles)
{
    Engine::SnowTrackField field(96u, 3.0f);
    field.PressSphere({-0.6f, 0.14f, 0.0f}, {0.6f, 0.14f, 0.0f}, 0.18f, 0.12f);

    const Engine::SnowTrackCell trench = field.SampleWorld(0.0f, 0.0f);
    EXPECT_LT(trench.HeightDelta, -0.08f);
    EXPECT_GT(trench.Compaction, 0.1f);

    float sidePile = 0.0f;
    for (float z = 0.20f; z <= 0.45f; z += 0.02f)
        sidePile = std::max(sidePile, field.SampleWorld(0.0f, z).HeightDelta);
    EXPECT_GT(sidePile, 0.002f);
}

TEST(GlobalSnow, TrackFieldSlumpPreservesCompactedWallsMoreThanLooseRims)
{
    Engine::SnowTrackField looseField(64u, 2.0f);
    Engine::SnowTrackField firmField(64u, 2.0f);
    looseField.PressSphere({0.0f, 0.08f, 0.0f}, {0.0f, 0.08f, 0.0f}, 0.18f, 0.12f);
    firmField.PressBoot({0.0f, 0.0f, 0.0f}, 0.01f, 0.0f, false, 0.12f);

    const float initialLooseDrop = std::abs(looseField.SampleWorld(0.0f, 0.0f).HeightDelta - looseField.SampleWorld(0.0f, 0.22f).HeightDelta);
    const float initialFirmDrop = std::abs(firmField.SampleWorld(0.0f, 0.05f).HeightDelta - firmField.SampleWorld(0.09f, 0.05f).HeightDelta);
    EXPECT_GT(initialLooseDrop, 0.02f);
    EXPECT_GT(initialFirmDrop, 0.02f);

    looseField.StepSlump(8u, 0.12f);
    firmField.StepSlump(8u, 0.12f);

    const float looseCenterAfter = looseField.SampleWorld(0.0f, 0.0f).HeightDelta;
    const float looseRimAfter = looseField.SampleWorld(0.0f, 0.22f).HeightDelta;
    const float firmCenterAfter = firmField.SampleWorld(0.0f, 0.05f).HeightDelta;
    const float firmRimAfter = firmField.SampleWorld(0.09f, 0.05f).HeightDelta;
    EXPECT_TRUE(std::isfinite(looseCenterAfter) && std::isfinite(looseRimAfter));
    EXPECT_TRUE(std::isfinite(firmCenterAfter) && std::isfinite(firmRimAfter));

    // Compacted boot wall stays closer to its initial vertical drop than the loose sphere rim.
    const float looseRetained = std::abs(looseCenterAfter - looseRimAfter) / initialLooseDrop;
    const float firmRetained = std::abs(firmCenterAfter - firmRimAfter) / initialFirmDrop;
    EXPECT_GT(firmRetained, looseRetained * 0.9f);
}

TEST(GlobalSnow, TrackFieldBuryFillsWindShelteredHollowsAndDecaysCompaction)
{
    Engine::SnowTrackField field(64u, 2.0f);
    field.PressBoot({0.0f, 0.0f, 0.0f}, 0.01f, 0.0f, false, 0.12f);
    const Engine::SnowTrackCell before = field.SampleWorld(0.0f, 0.05f);
    ASSERT_LT(before.HeightDelta, -0.05f);
    ASSERT_GT(before.Compaction, 0.5f);

    // Wind blowing +X shelters cells downwind of the western rim.
    field.StepBury(0.15f, {1.0f, 0.0f});
    const Engine::SnowTrackCell after = field.SampleWorld(0.0f, 0.05f);
    EXPECT_GT(after.HeightDelta, before.HeightDelta);
    EXPECT_LT(after.Compaction, before.Compaction);
}

TEST(GlobalSnow, PowderBillowSliceIsDeterministicNormalizedAndTileable)
{
    constexpr uint32 kSize = 16u;
    std::vector<Mathematics::Vector2> sliceA(kSize * kSize);
    std::vector<Mathematics::Vector2> sliceB(kSize * kSize);
    std::vector<Mathematics::Vector2> sliceWrap(kSize * kSize);

    Engine::GeneratePowderBillowSlice(kSize, 0u, sliceA);
    Engine::GeneratePowderBillowSlice(kSize, 0u, sliceB);
    Engine::GeneratePowderBillowSlice(kSize, kSize - 1u, sliceWrap);

    float minCoarse = 1.0f;
    float maxCoarse = 0.0f;
    float minFine = 1.0f;
    float maxFine = 0.0f;
    for (size_t i = 0; i < sliceA.size(); ++i)
    {
        EXPECT_FLOAT_EQ(sliceA[i].x, sliceB[i].x);
        EXPECT_FLOAT_EQ(sliceA[i].y, sliceB[i].y);
        EXPECT_GE(sliceA[i].x, 0.0f);
        EXPECT_LE(sliceA[i].x, 1.0f);
        EXPECT_GE(sliceA[i].y, 0.0f);
        EXPECT_LE(sliceA[i].y, 1.0f);
        minCoarse = std::min(minCoarse, sliceA[i].x);
        maxCoarse = std::max(maxCoarse, sliceA[i].x);
        minFine = std::min(minFine, sliceA[i].y);
        maxFine = std::max(maxFine, sliceA[i].y);
    }
    EXPECT_GT(maxCoarse - minCoarse, 0.15f);
    EXPECT_GT(maxFine - minFine, 0.15f);

    // Adjacent wrapped texels across Z boundary (slice 0 vs slice kSize - 1) stay continuous.
    float maxSeamDelta = 0.0f;
    for (size_t i = 0; i < sliceA.size(); ++i)
        maxSeamDelta = std::max(maxSeamDelta, std::abs(sliceA[i].x - sliceWrap[i].x));
    EXPECT_LT(maxSeamDelta, 0.35f);
}

TEST(GlobalSnow, SnowExtractionDrivesLiveTrackFieldAndWindRefill)
{
    ECS::World world;
    Engine::SnowExtraction extraction;
    Components::CharacterController controller{};
    controller.grounded = true;
    auto walker = world.Create(controller, Components::WorldTransform{});
    Components::SnowEffect snowCfg{};
    snowCfg.StartDepth = 0.12f;
    snowCfg.Snowfall = 1.0f;
    snowCfg.Temperature = -8.0f;
    auto volume = world.Create(Components::PostProcessVolume{}, snowCfg);

    extraction.Extract(world, 0.1f, volume.GetHandle(), {1.0f, 0.0f}, 4.0f);
    walker.GetForWrite<Components::WorldTransform>()->Position.Z = 1.2;
    extraction.Extract(world, 0.1f, volume.GetHandle(), {1.0f, 0.0f}, 4.0f);

    const Engine::SnowTrackField* field = extraction.FindTrackField(world.GetWorldId());
    ASSERT_NE(field, nullptr);
    EXPECT_TRUE(field->HasMarked());
    EXPECT_GT(field->GetRevision(), 0u);

    float deepest = 0.0f;
    float maxCompaction = 0.0f;
    for (const Engine::SnowTrackCell& cell : field->GetCells())
    {
        deepest = std::min(deepest, cell.HeightDelta);
        maxCompaction = std::max(maxCompaction, cell.Compaction);
    }
    EXPECT_LT(deepest, -0.02f);
    EXPECT_GT(maxCompaction, 0.25f);

    const uint64 revAfterStep = field->GetRevision();
    for (int i = 0; i < 40; ++i)
        extraction.Extract(world, 0.25f, volume.GetHandle(), {1.0f, 0.0f}, 8.0f);

    float deepestAfterRefill = 0.0f;
    for (const Engine::SnowTrackCell& cell : field->GetCells())
        deepestAfterRefill = std::min(deepestAfterRefill, cell.HeightDelta);
    EXPECT_GT(deepestAfterRefill, deepest);
    EXPECT_GT(field->GetRevision(), revAfterStep);

    // Disabling snow drops the world state cleanly.
    volume.GetForWrite<Components::SnowEffect>()->Enabled = false;
    extraction.Extract(world, 0.1f, volume.GetHandle(), {1.0f, 0.0f}, 0.0f);
    EXPECT_EQ(extraction.FindTrackField(world.GetWorldId()), nullptr);
}

TEST(GlobalSnow, PowderSimInjectsAdvectsAttenuatesAndSettlesIdle)
{
    Engine::SnowPowderSim sim;
    EXPECT_FALSE(sim.IsBusy());
    EXPECT_EQ(sim.GetRevision(), 0u);

    sim.CenterAround({0.0f, 0.0f, 0.0f}, 0.0f);
    sim.Push({0.0f, 0.6f, 0.0f}, 0.6f, {2.0f, 0.8f, 0.0f}, 0.5f, 1.8f);
    EXPECT_TRUE(sim.IsBusy());

    sim.Step(0.05f, {3.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.0f, false);
    const uint64 rev1 = sim.GetRevision();
    EXPECT_GT(rev1, 0u);
    EXPECT_GT(sim.SampleDensity(0.0f, 0.6f, 0.0f), 0.2f);

    // Packed RGBA8 volume encodes sun transmittance below 255 inside dense powder.
    const auto packed = sim.GetPackedVolumeRgba8();
    ASSERT_EQ(packed.size(), static_cast<size_t>(Engine::SnowPowderSim::kWidth) *
                                 Engine::SnowPowderSim::kHeight * Engine::SnowPowderSim::kDepth * 4u);
    uint8 minSunTrans = 255u;
    uint8 maxPackedDensity = 0u;
    for (size_t i = 0; i < packed.size(); i += 4u)
    {
        maxPackedDensity = std::max(maxPackedDensity, packed[i + 0u]);
        if (packed[i + 0u] > 10u)
            minSunTrans = std::min(minSunTrans, packed[i + 1u]);
    }
    EXPECT_GT(maxPackedDensity, 20u);
    EXPECT_LT(minSunTrans, 250u);

    // Strong +X wind shifts density centroid downwind over subsequent steps.
    for (int i = 0; i < 8; ++i)
        sim.Step(0.05f, {5.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.0f, false);
    float upwindMass = 0.0f;
    float downwindMass = 0.0f;
    for (float x = 0.25f; x <= 3.0f; x += 0.25f)
    {
        upwindMass += sim.SampleDensity(-x, 0.6f, 0.0f);
        downwindMass += sim.SampleDensity(x, 0.6f, 0.0f);
    }
    EXPECT_GT(downwindMass, upwindMass);

    // With no further impulses or wind pickup, the cloud dissipates cleanly back to idle.
    for (int i = 0; i < 240 && sim.IsBusy(); ++i)
        sim.Step(0.05f, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.0f, false);
    EXPECT_FALSE(sim.IsBusy());
}

TEST(GlobalSnow, IceHaloGatingFollowsActiveSnowFrostAndSunElevation)
{
    Engine::SnowGPU snow{};
    EXPECT_FLOAT_EQ(Engine::ComputeIceHaloIntensity(snow, 0.5f), 0.0f);

    snow.Cover = {0.12f, 0.75f, 0.85f, 0.5f};
    snow.Optics = {0.01f, 1.0f, 0.0f, 1.0f};
    EXPECT_FLOAT_EQ(Engine::ComputeIceHaloIntensity(snow, -0.1f), 0.0f);

    const float daylight = Engine::ComputeIceHaloIntensity(snow, 0.35f);
    EXPECT_GT(daylight, 0.3f);
    EXPECT_LE(daylight, 1.0f);

    snow.Optics.w = 0.0f;
    EXPECT_FLOAT_EQ(Engine::ComputeIceHaloIntensity(snow, 0.35f), 0.0f);
}

TEST(GlobalSnow, SnowPhysicsBodyCushionDampingDragSplashAndRut)
{
    const auto virgin = Engine::Renderer::SnowPhysicsSystem::ComputeContactResponse(
        0.10f, 0.30f, 0.0f, 0.14f, {2.0f, -3.0f, 0.0f}, 5.0f, 0.016f);
    const auto packed = Engine::Renderer::SnowPhysicsSystem::ComputeContactResponse(
        0.10f, 0.30f, 1.0f, 0.14f, {2.0f, -3.0f, 0.0f}, 5.0f, 0.016f);
    EXPECT_GT(virgin.Force.y, 0.0f);
    EXPECT_TRUE(virgin.ImpactSplash);
    EXPECT_GT(virgin.NextVelocity.y, -3.0f);
    EXPECT_LT(virgin.NextVelocity.x, packed.NextVelocity.x);

    ECS::World world;
    Components::PhysicsBody body{};
    body.motionType = Physics::MotionType::Dynamic;
    body.mass = 8.0f;
    body.linearVelocityY = -2.8f;
    Components::SphereColliderShape sphere{};
    sphere.radius = 0.30f;
    Components::WorldTransform xf{};
    xf.Position = {0.0, 0.34, 0.0};
    auto ball = world.Create(body, sphere, xf);

    Engine::SnowTrackField field(96u, 8.0f);
    Engine::SnowGPU gpu{};
    gpu.Cover = {0.16f, 0.5f, 0.5f, 0.5f};
    gpu.Optics = {0.01f, 1.0f, 0.0f, 1.0f};
    std::vector<Engine::SnowPowderEvent> events;
    Engine::Renderer::SnowPhysicsSystem system(nullptr);

    system.StepWorld(world, 0.016f, 0.16f, field, gpu, events);
    EXPECT_FALSE(events.empty());
    EXPECT_LT(field.SampleWorld(0.0f, 0.0f).HeightDelta, -0.05f);

    events.clear();
    ball.GetForWrite<Components::WorldTransform>()->Position.X = 0.45;
    ball.GetForWrite<Components::PhysicsBody>()->linearVelocityX = 2.5f;
    ball.GetForWrite<Components::PhysicsBody>()->linearVelocityY = 0.0f;
    system.StepWorld(world, 0.016f, 0.16f, field, gpu, events);
    EXPECT_LT(field.SampleWorld(0.22f, 0.0f).HeightDelta, -0.05f);
    EXPECT_FALSE(events.empty());
}

TEST(GlobalSnow, SnowPhysicsVehicleCarvesParallelTireRutsAndEmitsRoosterTails)
{
    ECS::World world;
    Components::PhysicsBody chassis{};
    chassis.motionType = Physics::MotionType::Dynamic;
    chassis.mass = 1200.0f;
    chassis.linearVelocityZ = 4.0f;
    Components::WheeledVehicle veh{};
    veh.enabled = true;
    veh.wheelCount = 4u;
    veh.chassisHalfWidth = 0.9f;
    veh.chassisHalfLength = 1.5f;
    veh.wheelRadius = 0.35f;
    veh.wheelWidth = 0.24f;
    veh.speedMps = 4.0f;
    veh.groundedWheelCount = 4u;
    Components::WorldTransform xf{};
    xf.Position = {0.0, 0.52, -0.5};
    auto car = world.Create(chassis, veh, xf);

    Engine::SnowTrackField field(96u, 10.0f);
    Engine::SnowGPU gpu{};
    gpu.Cover = {0.18f, 0.5f, 0.5f, 0.5f};
    gpu.Optics = {0.01f, 1.0f, 0.0f, 1.0f};
    std::vector<Engine::SnowPowderEvent> events;
    Engine::Renderer::SnowPhysicsSystem system(nullptr);

    system.StepWorld(world, 0.016f, 0.18f, field, gpu, events);
    EXPECT_GE(events.size(), 4u);

    events.clear();
    car.GetForWrite<Components::WorldTransform>()->Position.Z = 1.1;
    system.StepWorld(world, 0.016f, 0.18f, field, gpu, events);
    EXPECT_FALSE(events.empty());

    // Start rear axle at z = -2.0, front at z = +1.0; move forward +1.6 m so front axle sweeps z = [1.0, 2.6].
    EXPECT_LT(field.SampleWorld(-0.9f, 1.5f).HeightDelta, -0.04f);
    EXPECT_LT(field.SampleWorld(0.9f, 1.5f).HeightDelta, -0.04f);
    EXPECT_GT(field.SampleWorld(0.0f, 1.5f).HeightDelta, field.SampleWorld(-0.9f, 1.5f).HeightDelta + 0.03f);
    EXPECT_GT(field.SampleWorld(0.0f, 1.5f).HeightDelta, field.SampleWorld(0.9f, 1.5f).HeightDelta + 0.03f);
}
