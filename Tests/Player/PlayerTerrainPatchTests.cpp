#include "PlayerTerrainPatch.h"

#include "Components/Terrain/Terrain.h"
#include "Components/Terrain/TerrainModifierVolume.h"
#include "Components/Transform.h"
#include "Core/Application.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECSModules/Rendering/Systems/TransformHierarchySystem.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Weather/TerrainRainCover.h"
#include "SplineECS/SplineService.h"
#include "TerrainECS/SurfaceHeightQuery.h"
#include "TerrainECS/TerrainModifierSystem.h"
#include "TerrainECS/TerrainService.h"
#include "TestDeviceHelper.h"
#include "TestTempDir.h"

#include <chrono>
#include <fstream>
#include <thread>
#include <gtest/gtest.h>

namespace GameEngine
{
namespace
{
class PlayerTerrainPatchTest : public testing::Test
{
protected:
    void SetUp() override
    {
        auto& core = EngineCore::GetInstance();
        ScriptsConfig scripts;
        scripts.disableClr = true;
        scripts.enableHotReload = false;
        scripts.enableAutoProjectGeneration = false;
        core.SetScriptsConfig(scripts);
        ApplicationConfig config;
        config.WorkspaceDirectory = Root.Path().string();
        ASSERT_TRUE(core.Initialize(config));
        if (!TerrainECS::TerrainService::TryGet())
            TerrainECS::TerrainService::Initialize();
        if (!SplineECS::SplineService::TryGet())
            SplineECS::SplineService::Initialize();

        Device = CreateVulkanDeviceFast();
        if (!Device)
            GTEST_SKIP() << "No Vulkan device available for terrain publication";
        Meshes.Initialize(Device.get());
        Terrain::TerrainConfig shape;
        shape.HeightmapWidth = shape.HeightmapHeight = 65;
        shape.WorldSizeX = shape.WorldSizeZ = 64;
        shape.HeightScale = 20;
        shape.LODLevels = 4;
        auto& service = TerrainECS::TerrainService::Get();
        const auto handle = service.CreateTerrain(shape);
        auto* data = service.GetTerrainData(handle);
        ASSERT_NE(data, nullptr);
        TerrainECS::FillHeightfieldBaseRegion(data->Heightfield, Components::TerrainBaseSource::Flat, nullptr, 0, 0, 64, 64);
        data->MarkFullDirty();
        Components::Terrain terrain;
        terrain.SizeX = terrain.SizeZ = 64;
        terrain.HeightScale = 20;
        terrain.BaseSource = Components::TerrainBaseSource::Flat;
        terrain.TerrainDataHandle = handle.Index;
        terrain.TerrainDataGeneration = handle.Generation;
        World.CreateHandle(terrain, Components::WorldTransform{});
    }

    void TearDown() override
    {
        if (Device)
        {
            Patch.Clear(World, Meshes);
            Meshes.Shutdown();
            Device->Shutdown();
        }
        World.Clear();
        TerrainECS::TerrainService::Shutdown();
        SplineECS::SplineService::Shutdown();
        EngineCore::GetInstance().Shutdown();
    }

    float Ground(double x)
    {
        const Mathematics::WorldPosition at{x, 0, 0};
        TerrainECS::SurfaceHeightSample sample;
        EXPECT_TRUE(TerrainECS::ResolveSurfaceHeightQuery(World, at).SampleHeight(
            at, TerrainECS::SurfaceHeightPolicy::RequireFinest, sample));
        return sample.Height;
    }

    TestUtils::ScopedTempDir Root{TestUtils::MakeUniqueTempDirectory("PlayerTerrainPatch")};
    ECS::World World;
    std::unique_ptr<Rendering::IDevice> Device;
    Rendering::MeshGPURegistry Meshes;
    PlayerTerrainPatch Patch;
};

TEST_F(PlayerTerrainPatchTest, ScheduledCutKeepsTheOldRoofUntilTheBatchIsDueAndReady)
{
    const auto path = Root.Path() / "scheduled.json";
    std::ofstream(path) << R"({"origin":[-16,0,-16],"excavate":true,"rainStack":"4354d824-e775-4a2d-bcce-8a8aa8c665ca",
        "cells":[32,16,32],"cellSize":1,"edits":[
        {"op":"subtract","start":[16,1,10],"end":[16,-4,16],"radius":2},
        {"frame":3,"op":"subtract","start":[16,1,16],"end":[16,-4,16],"radius":2}]})";
    for (int frame = 0; frame < 3; ++frame)
    {
        ASSERT_TRUE(Patch.Advance(World, Meshes, path));
        ASSERT_FALSE(Patch.Finished());
        const auto* cover = Engine::FindTerrainRainCover(World);
        ASSERT_NE(cover, nullptr);
        EXPECT_FALSE(cover->Owners.empty());
        EXPECT_TRUE(cover->Field.Covers({0, -2, 0}));
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!Patch.Finished() && std::chrono::steady_clock::now() < deadline)
    {
        ASSERT_TRUE(Patch.Advance(World, Meshes, path));
        std::this_thread::yield();
    }
    ASSERT_TRUE(Patch.Finished());
    EXPECT_FALSE(Engine::FindTerrainRainCover(World)->Field.Covers({0, -2, 0}));
}

TEST_F(PlayerTerrainPatchTest, ExcavationReplacesTheNativeFloorOnlyInsideThePatchAndRestoresItOnClear)
{
    const auto path = Root.Path() / "patch.json";
    std::ofstream(path) << R"({"origin":[-16,0,-16],"excavate":true,"rainStack":"4354d824-e775-4a2d-bcce-8a8aa8c665ca","cells":[32,16,32],"cellSize":1,
        "edits":[{"op":"subtract","start":[16,1,10],"end":[16,-4,16],"radius":2}]})";
    TerrainECS::TerrainModifierSystem modifiers;
    World.EnableLifecycleEvents<Components::TerrainModifierVolume>();
    Engine::Renderer::TransformHierarchySystem hierarchy;
    modifiers.Update(World, 0.016f);
    ASSERT_NEAR(Ground(0), 0, 0.001f);
    ASSERT_TRUE(Patch.Advance(World, Meshes, path));
    ASSERT_TRUE(Patch.Finished());
    const auto* cover = Engine::FindTerrainRainCover(World);
    ASSERT_NE(cover, nullptr);
    EXPECT_FALSE(cover->Owners.empty());
    EXPECT_FALSE(cover->Stack.IsNull());
    EXPECT_TRUE(cover->Field.Covers({0, -2, 0}));
    EXPECT_FALSE(cover->Field.Covers({0, 3, 0}));
    EXPECT_FALSE(cover->Field.Covers({0, -0.5f, -6}));
    EXPECT_FALSE(cover->Field.Covers({20, -2, 0}));
    World.SwapLifecycleEvents();
    hierarchy.Update(World, 0.016f);
    modifiers.Update(World, 0.016f);
    EXPECT_LT(Ground(0), -6.0f);
    EXPECT_NEAR(Ground(20), 0, 0.001f);
    Patch.Clear(World, Meshes);
    EXPECT_TRUE(cover->Stack.IsNull());
    EXPECT_TRUE(cover->Owners.empty());
    World.SwapLifecycleEvents();
    modifiers.Update(World, 0.016f);
    EXPECT_NEAR(Ground(0), 0, 0.001f);
}
} // namespace
} // namespace GameEngine
