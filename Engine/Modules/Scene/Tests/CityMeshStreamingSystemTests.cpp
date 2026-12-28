#include "Scene/CityMeshStreamingSystem.h"

#include "Components/Rendering/Camera.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"

#include <gtest/gtest.h>

#include <vector>

using namespace GameEngine;
using namespace GameEngine::Scene;

TEST(CityMeshStreamingSystemTests, PrioritizesChunksAroundActiveCameraWorldTransform)
{
    ECS::World world;
    CityMeshStreamerConfig config;
    config.ChunkSizeMeters = 64.0f;
    CityMeshStreamingSystem system(config, 1.0);

    std::vector<CityChunkCoord> rebuilt;
    system.SetRebuildCallback([&](const CityChunkRebuildRequest& req) {
        rebuilt.push_back(req.Coord);
        return CityChunkRebuildResult{true, 0.75};
    });

    Components::Transform camTransform = Components::Transform::FromTRS(
        Mathematics::WorldPosition{640.0, 10.0, 0.0},
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3{1.0f, 1.0f, 1.0f});
    world.Create(Components::Camera{}, camTransform);

    // Chunk (0, 0) is far from camera; chunk (10, 0) contains camera at x=640.
    system.MarkDirty({0, 0}, CityChunkDirtyFlags::Buildings);
    system.MarkDirty({10, 0}, CityChunkDirtyFlags::Buildings);

    system.Update(world, 0.016f);

    EXPECT_NEAR(system.GetLastViewState().CameraPosition.x, 640.0f, 1e-3f);
    ASSERT_EQ(rebuilt.size(), 1u);
    EXPECT_EQ(rebuilt[0], (CityChunkCoord{10, 0}));
    EXPECT_EQ(system.GetLastTelemetry().RebuiltThisFrame, 1u);
    EXPECT_EQ(system.GetLastTelemetry().PendingChunks, 1u);
}

TEST(CityMeshStreamingSystemTests, StepsEvenWithoutActiveCamera)
{
    ECS::World world;
    CityMeshStreamingSystem system({}, 2.0);

    uint32 rebuildCount = 0u;
    system.SetRebuildCallback([&](const CityChunkRebuildRequest&) {
        ++rebuildCount;
        return CityChunkRebuildResult{true, 0.5};
    });

    system.MarkDirty({0, 0}, CityChunkDirtyFlags::Terrain);
    system.Update(world, 0.016f);

    EXPECT_EQ(rebuildCount, 1u);
    EXPECT_EQ(system.GetStreamer().GetPendingCount(), 0u);
}
