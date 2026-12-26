#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/Ocean.h"
#include "Components/Rendering/ShallowWater.h"
#include "Ocean/Systems/ShallowWaterSystem.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/PlanarReflectionMath.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Mathematics/HalfFloat.h"
#include "Mathematics/WorldPosition.h"
#include "Ocean/ShallowWaterRenderFeature.h"
#include "Ocean/ShallowWaterSimulation.h"
#include "Ocean/ShallowWaterSpray.h"
#include "Ocean/Systems/OceanBuoyancySystem.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "PhysicsECS/Systems/PhysicsStepSystem.h"
#include "PhysicsECS/Systems/PhysicsWritebackSystem.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Ocean;

TEST(ShallowWaterSimulationTests, DefaultsMatchWaterShaderLab)
{
    const Components::ShallowWater sw{};
    EXPECT_EQ(sw.Shape, Components::ShallowWaterShape::Ellipse);
    EXPECT_FLOAT_EQ(sw.HalfExtents.x, 4.5f);
    EXPECT_FLOAT_EQ(sw.HalfExtents.y, 4.5f);
    EXPECT_FLOAT_EQ(sw.WaveSpeed, 1.48f);
    EXPECT_FLOAT_EQ(sw.FoamDecay, 0.934f);
    EXPECT_FLOAT_EQ(sw.Transparency, 1.0f);
    EXPECT_FLOAT_EQ(sw.Spray, 1.0f);
    EXPECT_TRUE(sw.AutoSplashPhysicsBodies);
}

TEST(ShallowWaterSimulationTests, LaplacianPropagatesSymmetricallyAndLimitsDisplayHeight)
{
    ShallowWaterSimulation sim;
    ShallowWaterSimDesc desc{};
    desc.Shape = Components::ShallowWaterShape::Rectangle;
    desc.HalfExtents = {4.5f, 4.5f};
    desc.Resolution = 129u;
    desc.SwellAmplitude = 0.0f;
    ASSERT_TRUE(sim.Configure(desc));

    sim.Push(0.0f, 0.0f, 0.3f, -2.0f, 0.4f);
    for (int i = 0; i < 30; ++i)
        sim.StepTick();

    const float hPosX = sim.SampleLocal(0.5f, 0.0f);
    const float hNegX = sim.SampleLocal(-0.5f, 0.0f);
    const float hPosZ = sim.SampleLocal(0.0f, 0.5f);
    const float hNegZ = sim.SampleLocal(0.0f, -0.5f);
    EXPECT_TRUE(std::isfinite(hPosX));
    EXPECT_NEAR(hPosX, hNegX, 1.0e-4f);
    EXPECT_NEAR(hPosX, hPosZ, 1.0e-4f);
    EXPECT_NEAR(hPosX, hNegZ, 1.0e-4f);
    EXPECT_GT(std::abs(hPosX), 1.0e-4f);

    EXPECT_LT(ShallowWaterSimulation::LimitedHeight(10.0f), 0.36f);
    EXPECT_GT(ShallowWaterSimulation::LimitedHeight(-10.0f), -0.36f);
}

TEST(ShallowWaterSimulationTests, ParallelPondMatchesSerialWavesFoamAndPackedNormals)
{
    JobSystem::WorkStealingThreadPool pool(3);
    ShallowWaterSimDesc desc{};
    desc.Resolution = 257;
    ShallowWaterSimulation serial;
    ASSERT_TRUE(serial.Configure(desc));
    serial.Impact(0.5f, -0.5f, 1.0f, 0.1f, 0.7f);
    ShallowWaterSimulation parallel = serial;
    std::vector<uint16_t> expected;
    std::vector<uint16_t> actual;
    for (int tick = 0; tick < 24; ++tick)
    {
        serial.StepTick();
        parallel.StepTick(ShallowWaterSimulation::kTickSeconds, &pool);
        ASSERT_EQ(serial.PeakFoam(), parallel.PeakFoam());
        ASSERT_EQ(serial.PeakEnergy(), parallel.PeakEnergy());
        serial.PackHalfFloatRGBA(expected);
        parallel.PackHalfFloatRGBA(actual, &pool);
        ASSERT_EQ(expected, actual) << tick;
    }
}

TEST(ShallowWaterSimulationTests, ImpactProducesBreakingCrestFoamAndHalfFloatPack)
{
    ShallowWaterSimulation sim;
    ShallowWaterSimDesc desc{};
    desc.Resolution = 97u;
    desc.SwellAmplitude = 0.0f;
    ASSERT_TRUE(sim.Configure(desc));

    const auto hit = sim.Impact(0.0f, 0.0f, 1.0f, 0.0f, 0.7f);
    EXPECT_FALSE(hit.Entry);
    for (int i = 0; i < 6; ++i)
        sim.StepTick();

    EXPECT_GT(sim.PeakFoam(), 0.0f);
    EXPECT_FALSE(sim.IsQuiescent());

    std::vector<uint16_t> packed;
    sim.PackHalfFloatRGBA(packed);
    ASSERT_EQ(packed.size(), static_cast<size_t>(desc.Resolution) * desc.Resolution * 4u);
    bool anyNonZero = false;
    for (uint16_t v : packed)
    {
        const float f = Mathematics::HalfToFloat(v);
        ASSERT_TRUE(std::isfinite(f));
        if (std::abs(f) > 1.0e-4f)
            anyNonZero = true;
    }
    EXPECT_TRUE(anyNonZero);
}

TEST(ShallowWaterSimulationTests, SprayEmitsSheetsAndDropletsFromEntryImpact)
{
    ShallowWaterSimulation sim;
    ShallowWaterSimDesc desc{};
    desc.Resolution = 97u;
    desc.SwellAmplitude = 0.0f;
    ASSERT_TRUE(sim.Configure(desc));

    ShallowWaterSpray spray;
    const auto hit = sim.Impact(0.0f, 0.0f, 1.06f, 0.19f, 1.1f);
    spray.OnImpact(hit);

    bool sawSheets = false;
    bool sawDroplets = false;
    for (int i = 0; i < 12; ++i)
    {
        sim.StepTick();
        spray.Step(ShallowWaterSimulation::kTickSeconds, sim, {0.0f, 5.0f, 0.0f}, 0.245f, false);
        if (spray.ActiveSheetCount() > 0u && !spray.SheetVertices().empty())
            sawSheets = true;
        if (spray.ActiveDropletCount() > 0u && !spray.DropletsGPU().empty())
            sawDroplets = true;
    }
    EXPECT_TRUE(sawSheets);
    EXPECT_TRUE(sawDroplets);
}

TEST(ShallowWaterSimulationTests, SampleSurfaceAndStandaloneBuoyancyWorkWithoutOcean)
{
    Engine::Renderer::RenderServices services;
    auto& feature = services.EnsureFeature<ShallowWaterRenderFeature>();

    ShallowWaterSnapshot snap{};
    snap.EntityBits = 42u;
    snap.Center = {0.0f, 2.0f, 0.0f};
    snap.ScaledHalfExtents = {4.5f, 4.5f};
    snap.Settings.Shape = Components::ShallowWaterShape::Ellipse;
    snap.Settings.GridResolution = 65u;
    snap.Settings.SwellAmplitude = 0.0f;

    const ShallowWaterSnapshot snaps[] = {snap};
    ShallowWaterLightingState lighting{};
    feature.SyncShallowWaters(services, 7u, snaps, {}, lighting, 0.016f);

    LakeSurfaceSample inside{};
    EXPECT_TRUE(feature.SampleSurface(7u, Mathematics::WorldPosition(0.0, 2.0, 0.0), inside));
    EXPECT_TRUE(inside.Valid);
    EXPECT_NEAR(inside.Height, 2.0f, 0.05f);
    EXPECT_GT(inside.Normal.y, 0.9f);

    LakeSurfaceSample outside{};
    EXPECT_FALSE(feature.SampleSurface(7u, Mathematics::WorldPosition(10.0, 2.0, 0.0), outside));

    // Confirm OceanBuoyancySystem lifts a falling body on standalone ShallowWater.
    Physics::PhysicsWorldSettings settings{};
    settings.numThreads = 1;
    settings.maxBodies = 32;
    settings.maxBodyPairs = 32;
    settings.maxContactConstraints = 32;
    if (PhysicsECS::PhysicsWorldService::IsInitialized())
        PhysicsECS::PhysicsWorldService::Shutdown();
    PhysicsECS::PhysicsWorldService::Initialize(settings, nullptr);

    {
        Physics::PhysicsWorld& physWorld = PhysicsECS::PhysicsWorldService::Get();
        ECS::World world;
        ShallowWaterSnapshot snap{};
        snap.EntityBits = 42u;
        snap.Center = {0.0f, 2.0f, 0.0f};
        snap.ScaledHalfExtents = {4.5f, 4.5f};
        snap.Settings.Shape = Components::ShallowWaterShape::Ellipse;
        snap.Settings.GridResolution = 65u;
        snap.Settings.SwellAmplitude = 0.0f;
        const ShallowWaterSnapshot snaps[] = {snap};
        feature.SyncShallowWaters(services, world.GetWorldId(), snaps, {}, lighting, 0.016f);

        const Mathematics::WorldPosition start{0.0, 1.5, 0.0};
        Physics::SphereShapeDef shape{};
        shape.radius = 0.25f;
        Physics::BodySettings bs{};
        bs.shape = physWorld.CreateShape(shape);
        bs.motionType = Physics::MotionType::Dynamic;
        bs.mass = 1.0f;
        bs.position = start;
        Components::PhysicsBody pb{};
        pb.body = physWorld.CreateBody(bs);
        pb.initialized = true;
        ASSERT_TRUE(pb.body.IsValid());

        const auto ball = world.CreateEntity();
        Components::WorldTransform wt{};
        wt.Position = start;
        wt.Basis = Mathematics::Matrix3x3::Identity();
        world.AddComponentImmediate(ball, wt);
        world.AddComponentImmediate(ball, pb);

        Components::OceanBuoyancy buoy{};
        world.AddComponentImmediate(ball, buoy);

        OceanBuoyancySystem buoyancySystem(&services);
        PhysicsECS::PhysicsStepSystem stepSystem;
        PhysicsECS::PhysicsWritebackSystem writeback;
        const float32 dt = PhysicsECS::PhysicsWorldService::GetSettings().fixedTimeStep;
        for (int i = 0; i < 400; ++i)
        {
            buoyancySystem.Update(world, dt);
            stepSystem.Update(world, dt);
            writeback.Update(world, dt);
        }

        const auto finalPos = physWorld.GetBodyTransform(pb.body).position;
        EXPECT_GT(static_cast<float>(finalPos.Y), 1.8f);
        EXPECT_LT(static_cast<float>(finalPos.Y), 2.6f);
    }

    PhysicsECS::PhysicsWorldService::Shutdown();
}

TEST(ShallowWaterSimulationTests, SystemAutomaticallyDeformsWaterFromMovingMeshBody)
{
    Engine::Renderer::RenderServices services;
    ShallowWaterSystem system(&services);

    ECS::World world;
    const auto pond = world.CreateEntity();
    Components::WorldTransform pondWt{};
    pondWt.Position = Mathematics::WorldPosition(0.0, 0.0, 0.0);
    pondWt.Basis = Mathematics::Matrix3x3::Identity();
    world.AddComponentImmediate(pond, pondWt);

    Components::ShallowWater sw{};
    sw.GridResolution = 65u;
    sw.SwellAmplitude = 0.0f;
    sw.AutoSplashPhysicsBodies = true;
    world.AddComponentImmediate(pond, sw);

    const auto mover = world.CreateEntity();
    Components::WorldTransform moverWt{};
    moverWt.Position = Mathematics::WorldPosition(0.0, 0.5, 0.0);
    moverWt.Basis = Mathematics::Matrix3x3(glm::mat3(0.45f));
    world.AddComponentImmediate(mover, moverWt);
    world.AddComponentImmediate(mover, Components::MeshRenderer{});

    // First frame registers previous position; second frame drops through waterline automatically.
    system.Update(world, 1.0f / 60.0f);
    moverWt.Position = Mathematics::WorldPosition(0.25, 0.02, 0.0);
    *world.GetComponentForWrite<Components::WorldTransform>(mover) = moverWt;
    system.Update(world, 1.0f / 60.0f);

    for (int i = 0; i < 6; ++i)
        system.Update(world, 1.0f / 60.0f);

    auto* feature = services.GetFeature<ShallowWaterRenderFeature>();
    ASSERT_NE(feature, nullptr);
    LakeSurfaceSample sample{};
    ASSERT_TRUE(feature->SampleSurface(world.GetWorldId(), Mathematics::WorldPosition(0.25, 0.0, 0.0), sample));
    EXPECT_GT(std::abs(sample.Height), 1.0e-3f)
        << "Moving MeshRenderer crossing waterline must automatically deform ShallowWater";
}

TEST(ShallowWaterSimulationTests, SampleWaveHeightOnlyMatchesSampleLocalWithAndWithoutCrest)
{
    ShallowWaterSimulation sim;
    ShallowWaterSimDesc desc{};
    desc.Resolution = 97u;
    desc.SwellAmplitude = 1.0f;
    ASSERT_TRUE(sim.Configure(desc));

    EXPECT_NEAR(sim.SampleWaveHeightOnlyLocal(0.25f, -0.35f), sim.SampleLocal(0.25f, -0.35f), 1.0e-6f);

    sim.Impact(0.1f, -0.1f, 1.0f, 0.2f, 0.5f);
    for (int i = 0; i < 6; ++i)
        sim.StepTick();

    for (float x : {-1.0f, 0.0f, 0.1f, 0.45f, 1.2f})
    {
        for (float z : {-0.8f, -0.1f, 0.2f, 0.9f})
            EXPECT_NEAR(sim.SampleWaveHeightOnlyLocal(x, z), sim.SampleLocal(x, z), 1.0e-6f);
    }
}

TEST(ShallowWaterSimulationTests, MirrorViewProjRelProjectsWaterPlanePointsWithNonZeroOrigin)
{
    constexpr double kWaterY = 3.0;
    const Mathematics::WorldPosition eye(1030.0, 6.0, -512.0);
    const Mathematics::WorldPosition target(1030.0, kWaterY, -504.0);
    const glm::vec3 eyeF(static_cast<float>(eye.X), static_cast<float>(eye.Y), static_cast<float>(eye.Z));
    const glm::vec3 targetF(static_cast<float>(target.X), static_cast<float>(target.Y), static_cast<float>(target.Z));
    const glm::mat4 mainView = glm::lookAt(eyeF, targetF, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::mat4 mainProj = glm::perspective(glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 500.0f);

    Rendering::CameraData mainCam{};
    mainCam.view = Mathematics::Matrix4x4(mainView);
    mainCam.proj = Mathematics::Matrix4x4(mainProj);
    mainCam.viewProj = Mathematics::Matrix4x4(mainProj * mainView);
    Engine::Renderer::SetCameraEye(mainCam, eye);
    int32 sector[4]{};
    Engine::Renderer::ComputeRebasedView(mainCam.view, mainCam.proj, mainCam.viewProj, eye,
                                         mainCam.viewRel, mainCam.viewProjRel, sector);
    mainCam.renderOriginSector[0] = sector[0];
    mainCam.renderOriginSector[1] = sector[1];
    mainCam.renderOriginSector[2] = sector[2];
    mainCam.renderOriginSector[3] = sector[3];

    Rendering::CameraData mirrorCam{};
    ASSERT_TRUE(Engine::Renderer::MakeMirrorCaptureCamera(
        mainCam, glm::vec4(0.0f, 1.0f, 0.0f, static_cast<float>(-kWaterY)), 0.0f, true, mirrorCam));

    const auto origin = Engine::Renderer::SectorToWorld(Engine::Renderer::CameraRenderOriginSector(mainCam));
    const glm::dmat4 mView(mirrorCam.view.GetGLM());
    const glm::dmat4 mProj(mirrorCam.proj.GetGLM());
    glm::dmat4 mViewRel = mView;
    mViewRel[3] = mView * glm::dvec4(static_cast<double>(origin.x), static_cast<double>(origin.y),
                                     static_cast<double>(origin.z), 1.0);
    const glm::mat4 mirrorViewProjRel(mProj * mViewRel);

    // Points on the mirror plane must project to the exact same NDC XY in both main and mirror cameras.
    const glm::vec3 pWS(1031.5f, static_cast<float>(kWaterY), -505.0f);
    const glm::vec3 pRel = pWS - glm::vec3(origin.x, origin.y, origin.z);
    const glm::vec4 mainClip = mainCam.viewProjRel.GetGLM() * glm::vec4(pRel, 1.0f);
    const glm::vec4 mirrorClip = mirrorViewProjRel * glm::vec4(pRel, 1.0f);
    const glm::vec2 mainNdc = glm::vec2(mainClip) / mainClip.w;
    const glm::vec2 mirrorNdc = glm::vec2(mirrorClip) / mirrorClip.w;
    EXPECT_NEAR(mirrorNdc.x, mainNdc.x, 1.0e-3f);
    EXPECT_NEAR(mirrorNdc.y, mainNdc.y, 1.0e-3f);
}
