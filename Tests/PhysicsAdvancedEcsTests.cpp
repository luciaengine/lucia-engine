#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Physics/ClothSimulation.h"
#include "Physics/PhysicsTypes.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/ClothSurface.h"
#include "PhysicsECS/Components/DestructibleGeometryCollection.h"
#include "PhysicsECS/Components/KinematicBody.h"
#include "PhysicsECS/Components/MovingPlatform.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsCollider.h"
#include "PhysicsECS/Components/PhysicsConstraint.h"
#include "PhysicsECS/Components/PhysicsRagdoll.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "PhysicsECS/PhysicsAdvancedControls.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "PhysicsECS/Systems/PhysicsAdvancedSyncSystem.h"
#include "PhysicsECS/Systems/PhysicsInitSystem.h"
#include "PhysicsECS/Systems/PhysicsStepSystem.h"
#include "PhysicsECS/Systems/PhysicsWritebackSystem.h"

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::PhysicsECS;

static_assert(ECS::Component<Components::PhysicsConstraint>);
static_assert(ECS::Component<Components::WheeledVehicle>);
static_assert(ECS::Component<Components::ClothSurface>);
static_assert(ECS::Component<Components::DestructibleGeometryCollection>);
static_assert(ECS::Component<Components::PhysicsRagdoll>);

namespace
{

class PhysicsAdvancedEcsTests : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        PhysicsAdvancedSyncSystem::ClearRuntimeState();
        Physics::PhysicsWorldSettings settings{};
        settings.backend = Physics::PhysicsBackend::Jolt;
        settings.numThreads = 1;
        settings.maxBodies = 1024;
        settings.maxBodyPairs = 1024;
        settings.maxContactConstraints = 1024;
        settings.tempAllocatorBytes = 16u * 1024u * 1024u;
        settings.gravity = Physics::Vector3{0.0f, -9.81f, 0.0f};
        PhysicsWorldService::Initialize(settings, nullptr);
    }

    void TearDown() override
    {
        PhysicsAdvancedSyncSystem::ClearRuntimeState();
        PhysicsWorldService::Shutdown();
    }
};

TEST_F(PhysicsAdvancedEcsTests, SyncSystemProvisionsConstraintVehicleClothAndRagdoll)
{
    ECS::World world;
    PhysicsInitSystem initSys;
    PhysicsAdvancedSyncSystem advSync;
    PhysicsStepSystem stepSys;
    PhysicsAdvancedWritebackSystem advWriteback;
    PhysicsWritebackSystem writeback;

    // Ground box
    {
        Components::Transform t{};
        t.Position = Mathematics::WorldPosition{0.0, -1.0, 0.0};
        Components::WorldTransform wt{};
        wt.Position = t.Position;
        Components::PhysicsBody pb{};
        pb.motionType = Physics::MotionType::Static;
        Components::BoxColliderShape box{50.0f, 1.0f, 50.0f};
        world.Create<Components::Transform, Components::WorldTransform, Components::PhysicsBody,
                     Components::PhysicsCollider, Components::BoxColliderShape>(
            t, wt, pb, Components::PhysicsCollider{}, box);
    }

    // Distance-constrained pendulum body
    auto pendulum = world.Create<Components::Transform, Components::WorldTransform, Components::PhysicsBody,
                                 Components::PhysicsCollider, Components::BoxColliderShape,
                                 Components::PhysicsConstraint>(
        [] {
            Components::Transform t{};
            t.Position = Mathematics::WorldPosition{5.0, 4.0, 0.0};
            return t;
        }(),
        [] {
            Components::WorldTransform wt{};
            wt.Position = Mathematics::WorldPosition{5.0, 4.0, 0.0};
            return wt;
        }(),
        [] {
            Components::PhysicsBody pb{};
            pb.motionType = Physics::MotionType::Dynamic;
            pb.mass = 2.0f;
            return pb;
        }(),
        Components::PhysicsCollider{},
        Components::BoxColliderShape{0.25f, 0.25f, 0.25f},
        [] {
            Components::PhysicsConstraint c{};
            c.kind = Components::ConstraintKind::Distance;
            c.targetAnchorY = 2.0f;
            c.minLimit = 1.5f;
            c.maxLimit = 2.0f;
            return c;
        }());

    // Wheeled vehicle entity
    auto vehicle = world.Create<Components::Transform, Components::WorldTransform, Components::PhysicsBody,
                                Components::PhysicsCollider, Components::BoxColliderShape,
                                Components::WheeledVehicle>(
        [] {
            Components::Transform t{};
            t.Position = Mathematics::WorldPosition{0.0, 0.8, 0.0};
            return t;
        }(),
        [] {
            Components::WorldTransform wt{};
            wt.Position = Mathematics::WorldPosition{0.0, 0.8, 0.0};
            return wt;
        }(),
        [] {
            Components::PhysicsBody pb{};
            pb.motionType = Physics::MotionType::Dynamic;
            pb.mass = 1200.0f;
            return pb;
        }(),
        Components::PhysicsCollider{},
        Components::BoxColliderShape{0.9f, 0.3f, 2.0f},
        Components::WheeledVehicle{});

    // Wind-driven ClothSurface
    auto cloth = world.Create<Components::WorldTransform, Components::ClothSurface>(
        [] {
            Components::WorldTransform wt{};
            wt.Position = Mathematics::WorldPosition{-4.0, 3.0, 0.0};
            return wt;
        }(),
        [] {
            Components::ClothSurface cs{};
            cs.cols = 5u;
            cs.rows = 5u;
            cs.pinTopRow = true;
            cs.windZ = 10.0f;
            return cs;
        }());

    // Ragdoll entity
    auto ragdoll = world.Create<Components::WorldTransform, Components::PhysicsRagdoll>(
        [] {
            Components::WorldTransform wt{};
            wt.Position = Mathematics::WorldPosition{-8.0, 4.0, 0.0};
            return wt;
        }(),
        Components::PhysicsRagdoll{});

    // Step simulation frames
    const float32 dt = 1.0f / 60.0f;
    initSys.Update(world, dt);
    advSync.Update(world, dt);
    Script::SetVehicleControls(world, vehicle.GetHandle(), 0.7f, 0.1f, 0.0f);
    Script::SetConstraintEnabled(world, pendulum.GetHandle(), true);
    Script::PinClothVertex(world, cloth.GetHandle(), 0u, true);

    for (int i = 0; i < 20; ++i)
    {
        initSys.Update(world, dt);
        advSync.Update(world, dt);
        PhysicsWorldService::Get().Step(dt);
        advWriteback.Update(world, dt);
        writeback.Update(world, dt);
    }

    const auto* cComp = world.GetComponent<Components::PhysicsConstraint>(pendulum.GetHandle());
    ASSERT_NE(cComp, nullptr);
    EXPECT_TRUE(cComp->initialized);
    EXPECT_TRUE(PhysicsWorldService::Get().IsConstraintValid(cComp->handle));

    const auto* vComp = world.GetComponent<Components::WheeledVehicle>(vehicle.GetHandle());
    ASSERT_NE(vComp, nullptr);
    EXPECT_TRUE(vComp->initialized);
    EXPECT_TRUE(PhysicsWorldService::Get().IsVehicleValid(vComp->handle));
    EXPECT_GE(Script::GetVehicleSpeedMps(world, vehicle.GetHandle()), 0.0f);

    const auto* clComp = world.GetComponent<Components::ClothSurface>(cloth.GetHandle());
    ASSERT_NE(clComp, nullptr);
    EXPECT_TRUE(clComp->initialized);
    EXPECT_EQ(clComp->vertexCount, 25u);
    const Physics::ClothMesh* mesh = PhysicsAdvancedSyncSystem::FindRuntimeClothMesh(clComp->clothRuntimeId);
    ASSERT_NE(mesh, nullptr);
    EXPECT_GT(mesh->GetPositions().back().z, 0.02f);

    const auto* rComp = world.GetComponent<Components::PhysicsRagdoll>(ragdoll.GetHandle());
    ASSERT_NE(rComp, nullptr);
    EXPECT_TRUE(rComp->initialized);
    EXPECT_EQ(rComp->partCount, 3u);
    EXPECT_LT(rComp->rootY, 4.0f);
}

namespace
{
void VerifyDestructibleEcsLifecycle(Physics::PhysicsBackend backend)
{
    ECS::World world;
    PhysicsInitSystem initSys;
    PhysicsAdvancedSyncSystem advSync;
    PhysicsAdvancedWritebackSystem advWriteback;

    // Ground box
    {
        Components::Transform t{};
        t.Position = Mathematics::WorldPosition{0.0, -1.0, 0.0};
        Components::WorldTransform wt{};
        wt.Position = t.Position;
        Components::PhysicsBody pb{};
        pb.motionType = Physics::MotionType::Static;
        Components::BoxColliderShape box{50.0f, 1.0f, 50.0f};
        world.Create<Components::Transform, Components::WorldTransform, Components::PhysicsBody,
                     Components::PhysicsCollider, Components::BoxColliderShape>(
            t, wt, pb, Components::PhysicsCollider{}, box);
    }

    auto destructible = world.Create<Components::Transform, Components::WorldTransform,
                                     Components::DestructibleGeometryCollection>(
        [] {
            Components::Transform t{};
            t.Position = Mathematics::WorldPosition{0.0, 5.0, 0.0};
            return t;
        }(),
        [] {
            Components::WorldTransform wt{};
            wt.Position = Mathematics::WorldPosition{0.0, 5.0, 0.0};
            return wt;
        }(),
        [] {
            Components::DestructibleGeometryCollection dc{};
            dc.boundsX = 1.0f;
            dc.boundsY = 1.0f;
            dc.boundsZ = 1.0f;
            dc.seedCount = 6u;
            dc.randomSeed = 31415u;
            dc.baseDamageThreshold = 40.0f;
            dc.bondStrengthPerArea = 80.0f;
            dc.triggerBlast = true;
            dc.blastRadius = 2.5f;
            dc.blastStrain = 250.0f;
            dc.blastImpulse = 120.0f;
            return dc;
        }());

    const float32 dt = 1.0f / 60.0f;
    initSys.Update(world, dt);
    advSync.Update(world, dt);

    const auto* initialComp = world.GetComponent<Components::DestructibleGeometryCollection>(destructible.GetHandle());
    ASSERT_NE(initialComp, nullptr);
    EXPECT_TRUE(initialComp->initialized);
    EXPECT_FALSE(initialComp->triggerBlast);
    EXPECT_EQ(initialComp->totalPieceCount, 6u);
    EXPECT_GT(initialComp->detachedPieceCount, 0u);
    EXPECT_EQ(PhysicsWorldService::Get().GetActiveBackend(), backend);

    std::vector<Physics::Transform> beforeTransforms;
    ASSERT_TRUE(PhysicsAdvancedSyncSystem::CopyDestructibleShardTransforms(initialComp->runtimeId, beforeTransforms));
    ASSERT_EQ(beforeTransforms.size(), 6u);

    for (int i = 0; i < 30; ++i)
    {
        advSync.Update(world, dt);
        PhysicsWorldService::Get().Step(dt);
        advWriteback.Update(world, dt);
    }

    const auto* afterComp = world.GetComponent<Components::DestructibleGeometryCollection>(destructible.GetHandle());
    ASSERT_NE(afterComp, nullptr);
    std::vector<Physics::Transform> afterTransforms;
    ASSERT_TRUE(PhysicsAdvancedSyncSystem::CopyDestructibleShardTransforms(afterComp->runtimeId, afterTransforms));
    ASSERT_EQ(afterTransforms.size(), 6u);

    uint32 fallenCount = 0u;
    for (std::size_t i = 0; i < afterTransforms.size(); ++i)
    {
        if (afterTransforms[i].position.Y < beforeTransforms[i].position.Y - 0.5)
            ++fallenCount;
    }
    EXPECT_EQ(fallenCount, afterComp->detachedPieceCount);
}
} // namespace

TEST_F(PhysicsAdvancedEcsTests, DestructibleGeometryCollectionProvisionsBlastsAndWritesBackOnJolt)
{
    VerifyDestructibleEcsLifecycle(Physics::PhysicsBackend::Jolt);
}

TEST(PhysicsAdvancedEcsBox3DTests, DestructibleGeometryCollectionProvisionsBlastsAndWritesBackOnBox3D)
{
    ASSERT_TRUE(Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Box3D));
    PhysicsAdvancedSyncSystem::ClearRuntimeState();
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Box3D;
    settings.numThreads = 1;
    settings.maxBodies = 512;
    settings.maxBodyPairs = 512;
    settings.maxContactConstraints = 512;
    settings.gravity = Physics::Vector3{0.0f, -9.81f, 0.0f};
    PhysicsWorldService::Initialize(settings, nullptr);

    VerifyDestructibleEcsLifecycle(Physics::PhysicsBackend::Box3D);

    PhysicsWorldService::Shutdown();
}

TEST(PhysicsWritebackParallelTests, WritesBackDynamicBodiesInParallelBatchesAndSkipsStaticOrKinematic)
{
    PhysicsAdvancedSyncSystem::ClearRuntimeState();
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    settings.maxBodies = 2048;
    settings.maxBodyPairs = 2048;
    settings.maxContactConstraints = 2048;
    settings.tempAllocatorBytes = 16u * 1024u * 1024u;
    settings.gravity = Physics::Vector3{0.0f, -9.81f, 0.0f};
    PhysicsWorldService::Initialize(settings, nullptr);

    JobSystem::WorkStealingThreadPool pool(4);
    ECS::World world(&pool);
    world.EnableComponentDirtyFeed(ECS::GetComponentTypeId<GameEngine::Components::WorldTransform>());

    constexpr size_t kDynamicCount = 1024;
    std::vector<ECS::Entity> dynamicEntities;
    dynamicEntities.reserve(kDynamicCount);

    for (size_t i = 0; i < kDynamicCount; ++i)
    {
        GameEngine::Components::Transform t = GameEngine::Components::Transform::FromTRS(
            Mathematics::WorldPosition{static_cast<double>(i % 32) * 3.0, 20.0, static_cast<double>(i / 32) * 3.0},
            Mathematics::Quaternion::Identity(),
            Mathematics::Vector3{1.0f, 1.0f, 1.0f});
        GameEngine::Components::WorldTransform wt{};
        wt.Position = t.Position;
        wt.Basis = t.Basis;
        wt.Version = 1u;
        GameEngine::Components::PhysicsBody body{};
        body.motionType = Physics::MotionType::Dynamic;
        body.mass = 1.0f;
        body.allowSleep = false;
        GameEngine::Components::PhysicsCollider collider{};
        GameEngine::Components::BoxColliderShape box{0.5f, 0.5f, 0.5f};
        dynamicEntities.push_back(world.Create(t, wt, body, collider, box));
    }

    // One stationary kinematic body (must not be written back) and one MovingPlatform (must be written back).
    GameEngine::Components::Transform kinT = GameEngine::Components::Transform::FromTRS(
        Mathematics::WorldPosition{-50.0, 10.0, -50.0},
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3{1.0f, 1.0f, 1.0f});
    GameEngine::Components::WorldTransform kinWt{};
    kinWt.Position = kinT.Position;
    kinWt.Basis = kinT.Basis;
    kinWt.Version = 1u;
    GameEngine::Components::PhysicsBody kinBody{};
    kinBody.motionType = Physics::MotionType::Kinematic;
    GameEngine::Components::PhysicsCollider kinCol{};
    GameEngine::Components::BoxColliderShape kinBox{1.0f, 0.5f, 1.0f};
    ECS::Entity kinematicOnly = world.Create(kinT, kinWt, kinBody, kinCol, kinBox);

    GameEngine::Components::Transform platT = GameEngine::Components::Transform::FromTRS(
        Mathematics::WorldPosition{-50.0, 20.0, -50.0},
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3{2.0f, 0.5f, 2.0f});
    GameEngine::Components::WorldTransform platWtInit{};
    platWtInit.Position = platT.Position;
    platWtInit.Basis = platT.Basis;
    platWtInit.Version = 1u;
    GameEngine::Components::MovingPlatform platTag{};
    ECS::Entity movingPlatform =
        world.Create(platT, platWtInit, kinBody, kinCol, kinBox, platTag);

    PhysicsInitSystem initSys;
    PhysicsStepSystem stepSys;
    PhysicsWritebackSystem writeback;

    initSys.Update(world, 0.0f);
    // Initial writeback populates records and marks initial poses.
    writeback.Update(world, 0.0f);

    // Move the platform body in physics directly and step dynamic bodies under gravity.
    auto* pw = PhysicsWorldService::TryGet();
    ASSERT_NE(pw, nullptr);
    const auto* platBody = movingPlatform.Get<GameEngine::Components::PhysicsBody>();
    ASSERT_NE(platBody, nullptr);
    ASSERT_TRUE(platBody->initialized);
    Physics::Transform movedPlatPose = pw->GetBodyTransform(platBody->body);
    movedPlatPose.position.X += 4.0;
    pw->SetBodyTransform(platBody->body, movedPlatPose, Physics::ActivationMode::Activate);

    // Drain any prior dirty-feed entries.
    world.SwapComponentDirtyFeed();
    world.SwapComponentDirtyFeed();
    const uint64 versionBefore = world.GetGlobalSystemVersion();
    const uint32 kinVersionBefore = kinematicOnly.Get<GameEngine::Components::WorldTransform>()->Version;

    // Advance past one fixed step so dynamic bodies fall and alpha > 0 (nonzero interpolation blend).
    world.GetSimulationClock().Advance(0.025);
    stepSys.Update(world, 0.025f);
    writeback.Update(world, 0.0f);

    EXPECT_GT(writeback.GetLastParallelChunkCount(), 1u);
    EXPECT_GE(PhysicsWorldService::GetLastBodiesComposed(), static_cast<uint32>(kDynamicCount + 1u));

    std::vector<ECS::EntityHandle> dirty;
    world.GetComponentDirtyFeed().Snapshot(dirty);
    EXPECT_EQ(dirty.size(), kDynamicCount + 1u);
    EXPECT_EQ(kinematicOnly.Get<GameEngine::Components::WorldTransform>()->Version, kinVersionBefore);

    // Verify dynamic bodies moved and their chunks were stamped.
    const float32 alpha = world.GetSimulationClock().GetAlpha();
    for (size_t i = 0; i < kDynamicCount; ++i)
    {
        const auto* b = dynamicEntities[i].Get<GameEngine::Components::PhysicsBody>();
        const auto* t = dynamicEntities[i].Get<GameEngine::Components::Transform>();
        const auto* wt = dynamicEntities[i].Get<GameEngine::Components::WorldTransform>();
        ASSERT_NE(b, nullptr);
        ASSERT_NE(t, nullptr);
        ASSERT_NE(wt, nullptr);
        const Physics::Transform current = pw->GetBodyTransform(b->body);
        const double expectedY =
            (b->hasPrevPhysicsTransform && alpha < 1.0f)
                ? Mathematics::WorldPosition::Lerp(b->prevPhysicsTransform.position, current.position, alpha).Y
                : current.position.Y;
        EXPECT_DOUBLE_EQ(t->Position.Y, expectedY);
        EXPECT_DOUBLE_EQ(wt->Position.Y, expectedY);
        EXPECT_LT(wt->Position.Y, 20.0);
        EXPECT_GT(wt->Version, 1u);
    }

    const auto* platWt = movingPlatform.Get<GameEngine::Components::WorldTransform>();
    ASSERT_NE(platWt, nullptr);
    EXPECT_DOUBLE_EQ(platWt->Position.X, movedPlatPose.position.X);

    ECS::ChangeGate tGate{versionBefore};
    ECS::ChangeGate wtGate{versionBefore};
    auto changedT = world.Query<ECS::Read<GameEngine::Components::Transform>>();
    changedT.Changed<GameEngine::Components::Transform>(tGate);
    size_t changedTCount = 0;
    changedT.Each([&](ECS::EntityHandle, const GameEngine::Components::Transform&) { ++changedTCount; });
    EXPECT_GE(changedTCount, kDynamicCount + 1u);

    auto changedWt = world.Query<ECS::Read<GameEngine::Components::WorldTransform>>();
    changedWt.Changed<GameEngine::Components::WorldTransform>(wtGate);
    size_t changedWtCount = 0;
    changedWt.Each([&](ECS::EntityHandle, const GameEngine::Components::WorldTransform&) { ++changedWtCount; });
    EXPECT_GE(changedWtCount, kDynamicCount + 1u);

    // Repeating writeback without stepping composes the moving platform at most 0 times;
    // stationary dynamic bodies (no blend movement) compose zero.
    writeback.Update(world, 0.0f);
    if (alpha >= 1.0f)
        EXPECT_EQ(PhysicsWorldService::GetLastBodiesComposed(), 0u);

    PhysicsAdvancedSyncSystem::ClearRuntimeState();
    PhysicsWorldService::Shutdown();
}

} // namespace
