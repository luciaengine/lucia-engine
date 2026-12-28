#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Physics/ClothVbdSolver.h"
#include "Physics/PhysicsTypes.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/CapsuleColliderShape.h"
#include "PhysicsECS/Components/ClothSurface.h"
#include "PhysicsECS/Components/DestructibleGeometryCollection.h"
#include "PhysicsECS/Components/PlaneColliderShape.h"
#include "PhysicsECS/PhysicsScriptApi.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "PhysicsECS/Systems/PhysicsAdvancedSyncSystem.h"

#include <gtest/gtest.h>

#include <cmath>

using namespace GameEngine;
using namespace GameEngine::PhysicsECS;

namespace
{

class PhysicsAdvancedMeshSyncTests : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        PhysicsAdvancedSyncSystem::ClearRuntimeState();
        Physics::PhysicsWorldSettings settings{};
        settings.backend = Physics::PhysicsBackend::Jolt;
        settings.numThreads = 1;
        settings.maxBodies = 512;
        settings.maxBodyPairs = 512;
        settings.maxContactConstraints = 512;
        settings.tempAllocatorBytes = 8u * 1024u * 1024u;
        settings.gravity = Physics::Vector3{0.0f, -9.81f, 0.0f};
        PhysicsWorldService::Initialize(settings, nullptr);
    }

    void TearDown() override
    {
        PhysicsAdvancedSyncSystem::ClearRuntimeState();
        PhysicsWorldService::Shutdown();
    }
};

TEST_F(PhysicsAdvancedMeshSyncTests, VbdClothSimulatesCollidesWithPlaneAndPublishesExternalMesh)
{
    ECS::World world;
    PhysicsAdvancedSyncSystem advSync;

    // Floor plane at y = 1.0 (normal +Y, d = -1.0 -> y - 1.0 = 0).
    world.Create<Components::WorldTransform, Components::PlaneColliderShape>(
        [] {
            Components::WorldTransform wt{};
            wt.Position = Mathematics::WorldPosition{0.0, 0.0, 0.0};
            wt.Version = 1u;
            return wt;
        }(),
        [] {
            Components::PlaneColliderShape plane{};
            plane.normalX = 0.0f;
            plane.normalY = 1.0f;
            plane.normalZ = 0.0f;
            plane.d = -1.0f;
            return plane;
        }());

    // Capsule collider positioned behind the cloth.
    world.Create<Components::WorldTransform, Components::CapsuleColliderShape>(
        [] {
            Components::WorldTransform wt{};
            wt.Position = Mathematics::WorldPosition{0.5, 1.8, 0.4};
            wt.Version = 1u;
            return wt;
        }(),
        [] {
            Components::CapsuleColliderShape cap{};
            cap.radius = 0.25f;
            cap.halfHeight = 0.4f;
            cap.axis = 1u;
            return cap;
        }());

    auto cloth = world.Create<Components::WorldTransform, Components::ClothSurface>(
        [] {
            Components::WorldTransform wt{};
            wt.Position = Mathematics::WorldPosition{0.0, 2.5, 0.0};
            wt.Version = 1u;
            return wt;
        }(),
        [] {
            Components::ClothSurface cs{};
            cs.cols = 6u;
            cs.rows = 6u;
            cs.width = 1.0f;
            cs.height = 1.8f;
            cs.pinTopRow = true;
            cs.windZ = 6.0f;
            return cs;
        }());

    constexpr float32 kDt = 1.0f / 60.0f;
    advSync.Update(world, kDt);

    const auto* clothComp = world.GetComponent<Components::ClothSurface>(cloth.GetHandle());
    ASSERT_NE(clothComp, nullptr);
    ASSERT_TRUE(clothComp->initialized);
    EXPECT_EQ(clothComp->vertexCount, 36u);
    ASSERT_NE(PhysicsAdvancedSyncSystem::FindRuntimeClothVbdSolver(clothComp->clothRuntimeId), nullptr);
    ASSERT_NE(PhysicsAdvancedSyncSystem::FindRuntimeClothMesh(clothComp->clothRuntimeId), nullptr);

    auto& svc = Engine::Renderer::ProceduralMeshInstanceService::Get();
    Engine::Renderer::ExternalProceduralMeshInfo initialInfo{};
    ASSERT_TRUE(svc.ResolveExternalMesh("PhysicsClothSurface", world, cloth.GetHandle(), initialInfo));
    ASSERT_NE(initialInfo.CpuMesh, nullptr);
    EXPECT_EQ(initialInfo.CpuMesh->Vertices.size(), 36u);
    EXPECT_EQ(initialInfo.CpuMesh->Indices.size(), 5u * 5u * 6u);
    const std::uint64_t revBefore = initialInfo.GeometryRevision;
    EXPECT_GT(revBefore, 0u);

    for (int i = 0; i < 20; ++i)
        advSync.Update(world, kDt);

    Engine::Renderer::ExternalProceduralMeshInfo afterInfo{};
    ASSERT_TRUE(svc.ResolveExternalMesh("PhysicsClothSurface", world, cloth.GetHandle(), afterInfo));
    EXPECT_GT(afterInfo.GeometryRevision, revBefore);

    // Every cloth vertex must remain above the floor plane at y = 1.0 (entity origin y = 2.5).
    const auto* solver = PhysicsAdvancedSyncSystem::FindRuntimeClothVbdSolver(clothComp->clothRuntimeId);
    ASSERT_NE(solver, nullptr);
    for (const Physics::Vector3& pos : solver->GetPositions())
    {
        EXPECT_TRUE(std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z));
        EXPECT_GE(pos.y, 0.99f);
    }

    // Wind + capsule/plane collision should deform free bottom vertices significantly off z = 0.
    EXPECT_GT(std::abs(solver->GetPositions().back().z), 0.01f);

    // Also verify the registered global external CPU mesh resolver finds the cloth entity.
    Engine::Renderer::ExternalProceduralMeshInfo globalInfo{};
    EXPECT_TRUE(Engine::Renderer::ResolveExternalCpuMesh(world, cloth.GetHandle(), globalInfo));
    EXPECT_EQ(globalInfo.GeometryRevision, afterInfo.GeometryRevision);
}

TEST_F(PhysicsAdvancedMeshSyncTests, DestructibleImpulseFracturesAndBumpsMeshRevision)
{
    ECS::World world;
    PhysicsAdvancedSyncSystem advSync;

    auto destructible = world.Create<Components::Transform,
                                     Components::WorldTransform,
                                     Components::DestructibleGeometryCollection>(
        [] {
            Components::Transform t{};
            t.Position = Mathematics::WorldPosition{0.0, 2.0, 0.0};
            return t;
        }(),
        [] {
            Components::WorldTransform wt{};
            wt.Position = Mathematics::WorldPosition{0.0, 2.0, 0.0};
            wt.Version = 1u;
            return wt;
        }(),
        [] {
            Components::DestructibleGeometryCollection dc{};
            dc.boundsX = 1.0f;
            dc.boundsY = 1.0f;
            dc.boundsZ = 1.0f;
            dc.seedCount = 8u;
            dc.randomSeed = 4242u;
            dc.baseDamageThreshold = 40.0f;
            dc.bondStrengthPerArea = 80.0f;
            dc.anchorBottomPieces = false;
            return dc;
        }());

    constexpr float32 kDt = 1.0f / 60.0f;
    advSync.Update(world, kDt);

    const auto* initialComp = world.GetComponent<Components::DestructibleGeometryCollection>(destructible.GetHandle());
    ASSERT_NE(initialComp, nullptr);
    ASSERT_TRUE(initialComp->initialized);
    EXPECT_EQ(initialComp->totalPieceCount, 8u);
    EXPECT_EQ(initialComp->detachedPieceCount, 0u);

    auto& svc = Engine::Renderer::ProceduralMeshInstanceService::Get();
    Engine::Renderer::ExternalProceduralMeshInfo beforeInfo{};
    ASSERT_TRUE(svc.ResolveExternalMesh("DestructibleGeometryCollection", world, destructible.GetHandle(), beforeInfo));
    ASSERT_NE(beforeInfo.CpuMesh, nullptr);
    EXPECT_GT(beforeInfo.CpuMesh->Vertices.size(), 0u);
    EXPECT_GT(beforeInfo.CpuMesh->Indices.size(), 0u);
    const std::uint64_t revBefore = beforeInfo.GeometryRevision;
    EXPECT_GT(revBefore, 0u);

    // Invalid radius / zero impulse must be rejected without crashing.
    EXPECT_FALSE(Script::ApplyDestructibleImpulse(
        world, destructible.GetHandle(), Mathematics::Vector3{0.0f, 2.0f, 0.0f},
        Mathematics::Vector3{0.0f, 0.0f, 0.0f}, 2.0f));
    EXPECT_FALSE(Script::ApplyDestructibleImpulse(
        world, destructible.GetHandle(), Mathematics::Vector3{0.0f, 2.0f, 0.0f},
        Mathematics::Vector3{0.0f, 0.0f, 200.0f}, 0.0f));

    // Apply strong impulse through the script API helper.
    ASSERT_TRUE(Script::ApplyDestructibleImpulse(
        world, destructible.GetHandle(), Mathematics::Vector3{0.0f, 2.0f, 0.0f},
        Mathematics::Vector3{0.0f, 0.0f, 200.0f}, 2.5f));

    const auto* afterComp = world.GetComponent<Components::DestructibleGeometryCollection>(destructible.GetHandle());
    ASSERT_NE(afterComp, nullptr);
    EXPECT_GT(afterComp->detachedPieceCount, 0u);
    EXPECT_LT(afterComp->intactPieceCount, afterComp->totalPieceCount);

    Engine::Renderer::ExternalProceduralMeshInfo afterInfo{};
    ASSERT_TRUE(svc.ResolveExternalMesh("DestructibleGeometryCollection", world, destructible.GetHandle(), afterInfo));
    EXPECT_GT(afterInfo.GeometryRevision, revBefore);

    // Step forward and confirm detached debris updates mesh revision as pieces move.
    const std::uint64_t revAfterImpulse = afterInfo.GeometryRevision;
    for (int i = 0; i < 10; ++i)
    {
        PhysicsWorldService::Get().Step(kDt);
        advSync.Update(world, kDt);
    }

    Engine::Renderer::ExternalProceduralMeshInfo steppedInfo{};
    ASSERT_TRUE(svc.ResolveExternalMesh("DestructibleGeometryCollection", world, destructible.GetHandle(), steppedInfo));
    EXPECT_GT(steppedInfo.GeometryRevision, revAfterImpulse);
}

} // namespace
