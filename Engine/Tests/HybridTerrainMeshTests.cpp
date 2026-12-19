#include "Components/Rendering/MeshRenderer.h"
#include "ECS/Entity.h"
#include "ECSModules/Rendering/Systems/TransformHierarchySystem.h"
#include "Engine/HybridTerrainMesh.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "PhysicsECS/Systems/PhysicsInitSystem.h"
#include "PhysicsECS/Systems/PhysicsWorldHooks.h"
#include "Terrain/HybridTerrain.h"
#include "TestDeviceHelper.h"

#include <gtest/gtest.h>

#include <limits>
#include <memory>
#include <vector>

using namespace GameEngine;

namespace
{

class HybridTerrainMeshTest : public testing::Test
{
  protected:
    void SetUp() override
    {
        m_Device = CreateVulkanDeviceFast();
        if (!m_Device)
            GTEST_SKIP() << "No Vulkan device available";
        m_Meshes.Initialize(m_Device.get());

        Physics::PhysicsWorldSettings settings{};
        settings.backend = Physics::PhysicsBackend::Jolt;
        settings.numThreads = 1;
        settings.maxBodies = 64;
        settings.maxBodyPairs = 64;
        settings.maxContactConstraints = 64;
        settings.tempAllocatorBytes = 4u * 1024u * 1024u;
        PhysicsECS::PhysicsWorldService::Initialize(settings, nullptr);
        if (PhysicsECS::PhysicsWorldService::Get().GetActiveBackend() != Physics::PhysicsBackend::Jolt)
            GTEST_SKIP() << "No Jolt physics backend available";
        PhysicsECS::RegisterPhysicsWorldHooks(m_World);
    }

    void TearDown() override
    {
        if (m_Device)
        {
            m_Bridge.Clear(m_World, m_Meshes);
            m_Meshes.Shutdown();
            m_Device->Shutdown();
        }
        if (PhysicsECS::PhysicsWorldService::IsInitialized())
            PhysicsECS::PhysicsWorldService::Shutdown();
    }

    bool Publish(std::span<const Terrain::HybridTerrainBrick> bricks)
    {
        return m_Bridge.Synchronize(m_World, m_Meshes, bricks, {}, {});
    }

    void BuildBodies()
    {
        m_Hierarchy.Update(m_World, 0.0f);
        m_PhysicsInit.Update(m_World, 0.0f);
        m_World.ProcessCommands();
    }

    static bool CastDown(double x, Physics::RayCastResult& hit)
    {
        Physics::RayCastQuery ray{};
        ray.origin = {x, 5.0, 8.25};
        ray.direction = {0.0f, -1.0f, 0.0f};
        ray.maxDistance = 13.0f;
        return PhysicsECS::PhysicsWorldService::Get().RayCast(ray, hit) && hit.HasHit();
    }

    std::unique_ptr<Rendering::IDevice> m_Device;
    Rendering::MeshGPURegistry m_Meshes;
    ECS::World m_World;
    Engine::HybridTerrainMesh m_Bridge;
    Engine::Renderer::TransformHierarchySystem m_Hierarchy;
    PhysicsECS::PhysicsInitSystem m_PhysicsInit;
};

TEST_F(HybridTerrainMeshTest, RejectsStaleOrReplayedWorkerResultsBeforeChangingTheWorld)
{
    Terrain::HybridTerrain terrain;
    ASSERT_TRUE(terrain.Initialize({32, 16, 16, 1.0f, -8.0f}, std::vector<float32>(33u * 17u, 0.0f)));
    terrain.RebuildDirtyBricks();
    auto stale = Engine::HybridTerrainMesh::Prepare(terrain.GetBricks(), 0);
    ASSERT_TRUE(stale);
    ASSERT_TRUE(terrain.AppendEdit({Terrain::HybridTerrainOperation::Subtract, {5, 0, 8}, {6, -3, 8}, 2}));
    ASSERT_GT(terrain.RebuildDirtyBricks(), 0u);
    const auto bricks = terrain.GetBricks();
    EXPECT_FALSE(m_Bridge.Synchronize(m_World, m_Meshes, bricks, {}, {}, stale.get()));
    EXPECT_EQ(m_World.GetEntityCount(), 0u);
    auto ready = Engine::HybridTerrainMesh::Prepare(bricks, 0);
    ASSERT_TRUE(ready);
    EXPECT_FALSE(m_Bridge.Synchronize(m_World, m_Meshes, bricks, {}, {1, 0, 0}, ready.get()));
    ASSERT_TRUE(m_Bridge.Synchronize(m_World, m_Meshes, bricks, {}, {}, ready.get()));
    EXPECT_FALSE(m_Bridge.Synchronize(m_World, m_Meshes, bricks, {}, {}, ready.get()));
    EXPECT_EQ(m_World.GetEntityCount(), 2u);
}

TEST_F(HybridTerrainMeshTest, TunnelPublicationReplacesEditedCollisionAndPreservesNeighbor)
{
    Terrain::HybridTerrain terrain;
    const Terrain::HybridTerrainConfig config{32, 16, 16, 1.0f, -8.0f};
    const std::vector<float32> heights(33u * 17u, 0.0f);
    ASSERT_TRUE(terrain.Initialize(config, heights));
    terrain.RebuildDirtyBricks();
    ASSERT_TRUE(Publish(terrain.GetBricks()));
    BuildBodies();

    Physics::RayCastResult entranceBefore{};
    Physics::RayCastResult neighborBefore{};
    ASSERT_TRUE(CastDown(5.25, entranceBefore));
    ASSERT_TRUE(CastDown(24.25, neighborBefore));
    EXPECT_NEAR(entranceBefore.hitPoint.Y, 0.0, 0.01);
    EXPECT_NEAR(neighborBefore.hitPoint.Y, 0.0, 0.01);

    const ECS::EntityHandle original = ECS::EntityHandle::FromBits(entranceBefore.userData);
    const auto* renderer = m_World.GetComponent<Components::MeshRenderer>(original);
    ASSERT_NE(renderer, nullptr);
    const Rendering::MeshGPUKey originalMesh{renderer->modelAssetGuid.ToGuid(), 0};
    ASSERT_NE(m_Meshes.FindByKey(originalMesh), nullptr);

    ASSERT_TRUE(terrain.AppendEdit({Terrain::HybridTerrainOperation::Subtract, {5.0f, 0.0f, 8.0f},
                                    {10.0f, -4.0f, 8.0f}, 2.0f}));
    ASSERT_GT(terrain.RebuildDirtyBricks(), 0u);

    // Stage a valid replacement before rejecting the neighbor's invalid collider.
    const auto editedBricks = terrain.GetBricks();
    std::vector<Terrain::HybridTerrainBrick> rejected(editedBricks.begin(), editedBricks.end());
    ASSERT_EQ(rejected.size(), 2u);
    ASSERT_EQ(rejected.front().X, 0u);
    ASSERT_EQ(rejected.back().X, 1u);
    ASSERT_FALSE(rejected.back().Indices.empty());
    ++rejected.back().Revision;
    rejected.back().Indices.front() = std::numeric_limits<uint32>::max();

    EXPECT_FALSE(Publish(rejected));
    BuildBodies();
    Physics::RayCastResult entranceAfterFailure{};
    ASSERT_TRUE(CastDown(5.25, entranceAfterFailure));
    EXPECT_EQ(entranceAfterFailure.body, entranceBefore.body);
    EXPECT_TRUE(m_World.IsValid(original));
    EXPECT_EQ(m_World.GetEntityCount(), 2u);
    EXPECT_NE(m_Meshes.FindByKey(originalMesh), nullptr);

    JobSystem::WorkStealingThreadPool workers(1);
    SharedPtr<Engine::HybridTerrainMesh::Prepared> prepared;
    auto task = workers.Submit([&] { prepared = Engine::HybridTerrainMesh::Prepare(editedBricks, 0); });
    task.Wait();
    ASSERT_TRUE(task.IsCompleted());
    ASSERT_TRUE(prepared);
    EXPECT_TRUE(m_World.IsValid(original));
    ASSERT_TRUE(CastDown(5.25, entranceAfterFailure));
    EXPECT_EQ(entranceAfterFailure.body, entranceBefore.body);
    ASSERT_TRUE(m_Bridge.Synchronize(m_World, m_Meshes, editedBricks, {}, {}, prepared.get()));
    BuildBodies();
    Physics::RayCastResult entranceAfter{};
    Physics::RayCastResult neighborAfter{};
    ASSERT_TRUE(CastDown(5.25, entranceAfter));
    ASSERT_TRUE(CastDown(24.25, neighborAfter));
    EXPECT_LT(entranceAfter.hitPoint.Y, -1.0);
    EXPECT_NE(entranceAfter.userData, entranceBefore.userData);
    EXPECT_EQ(neighborAfter.body, neighborBefore.body);
    EXPECT_EQ(neighborAfter.userData, neighborBefore.userData);
    EXPECT_FALSE(m_World.IsValid(original));
    EXPECT_EQ(m_Meshes.FindByKey(originalMesh), nullptr);

    m_Bridge.Clear(m_World, m_Meshes);
    EXPECT_EQ(m_World.GetEntityCount(), 0u);
    Physics::RayCastResult hitAfterClear{};
    EXPECT_FALSE(CastDown(5.25, hitAfterClear));
    EXPECT_FALSE(CastDown(24.25, hitAfterClear));
}

} // namespace
