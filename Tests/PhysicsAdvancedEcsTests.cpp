#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Physics/ClothSimulation.h"
#include "Physics/PhysicsTypes.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/ClothSurface.h"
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

} // namespace
