#include "Engine/Rendering/Decals/MeshDecalRuntime.h"
#include "TestDeviceHelper.h"

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
using GameEngine::Rendering::IDevice;
using GameEngine::Rendering::MeshGPURegistry;
using Mathematics::Matrix4x4;
using Mathematics::Vector3;

namespace
{
Mesh SkinnedTriangle()
{
    Mesh mesh{};
    mesh.Vertices = {
        Vertex{{-0.25f, -0.25f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        Vertex{{0.25f, -0.25f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        Vertex{{0.0f, 0.25f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    mesh.Indices = {0u, 1u, 2u};
    mesh.Skinned = true;
    mesh.Joints0 = {0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 2u, 0u, 0u, 0u};
    mesh.Weights0 = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f};
    mesh.Joints1 = {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
    mesh.Weights1 = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    return mesh;
}
}

class MeshDecalRuntimeTests : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        m_Device = CreateVulkanDeviceFast();
        ASSERT_NE(m_Device, nullptr);
        m_Registry = std::make_unique<MeshGPURegistry>();
        m_Registry->Initialize(m_Device.get());
    }

    void TearDown() override
    {
        if (m_Registry)
            m_Registry->Shutdown();
        m_Registry.reset();
        m_Device.reset();
    }

    std::unique_ptr<IDevice> m_Device;
    std::unique_ptr<MeshGPURegistry> m_Registry;
};

TEST_F(MeshDecalRuntimeTests, ClipsSkinnedTargetAndReusesHandleForUnchangedSignature)
{
    MeshGPURegistry& registry = *m_Registry;
    MeshDecalRuntime runtime;
    const Mesh source = SkinnedTriangle();
    const Matrix4x4 identity = Matrix4x4::Identity();

    const MeshDecalGeometry first = runtime.Acquire(registry, 7u, 101u, 202u, identity, identity, source, 55u,
                                                    nullptr, 0u, 0u, true);
    ASSERT_TRUE(first.IsValid());
    EXPECT_TRUE(first.Skinned);

    const MeshDecalGeometry second = runtime.Acquire(registry, 7u, 101u, 202u, identity, identity, source, 55u,
                                                     nullptr, 0u, 0u, true);
    ASSERT_TRUE(second.IsValid());
    EXPECT_EQ(second.Handle, first.Handle);
    EXPECT_TRUE(second.Skinned);

    runtime.EndFrame(registry);
    EXPECT_NE(registry.Find(first.Handle), nullptr);
    runtime.EndFrame(registry);
    EXPECT_EQ(registry.Find(first.Handle), nullptr);
}

TEST_F(MeshDecalRuntimeTests, RebuildsWhenTargetTransformChangesAndDropsWhenClipBecomesEmpty)
{
    MeshGPURegistry& registry = *m_Registry;
    MeshDecalRuntime runtime;
    const Mesh source = SkinnedTriangle();
    const Matrix4x4 identity = Matrix4x4::Identity();
    const MeshDecalGeometry first = runtime.Acquire(registry, 7u, 101u, 202u, identity, identity, source, 55u,
                                                    nullptr, 0u, 0u, true);
    ASSERT_TRUE(first.IsValid());

    const Matrix4x4 shifted = Matrix4x4::Translation(Vector3{0.1f, 0.0f, 0.0f});
    const MeshDecalGeometry moved = runtime.Acquire(registry, 7u, 101u, 202u, identity, shifted, source, 55u,
                                                    nullptr, 0u, 0u, true);
    ASSERT_TRUE(moved.IsValid());

    const Matrix4x4 farAway = Matrix4x4::Translation(Vector3{10.0f, 0.0f, 0.0f});
    const MeshDecalGeometry clippedAway = runtime.Acquire(registry, 7u, 101u, 202u, identity, farAway, source, 55u,
                                                          nullptr, 0u, 0u, true);
    EXPECT_FALSE(clippedAway.IsValid());
    EXPECT_FALSE(clippedAway.Skinned);
    EXPECT_EQ(registry.Find(moved.Handle), nullptr);
    runtime.EndFrame(registry);
}

TEST_F(MeshDecalRuntimeTests, AppliesMorphWeightsBeforeClippingAndRebuildsWhenTheyChange)
{
    MeshGPURegistry& registry = *m_Registry;
    MeshDecalRuntime runtime;
    Mesh source{};
    source.Vertices = {
        Vertex{{-0.25f, -0.25f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        Vertex{{0.25f, -0.25f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        Vertex{{0.0f, 0.25f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    source.Indices = {0u, 1u, 2u};
    source.MorphTargets.push_back(MorphTarget{
        "shift", {0u, 1u, 2u},
        {10.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f}, {}, {}});
    const Matrix4x4 identity = Matrix4x4::Identity();
    const float weights[] = {1.0f};

    const MeshDecalGeometry morphed = runtime.Acquire(registry, 7u, 101u, 202u, identity, identity, source, 77u,
                                                      weights, 1u, 3u, false);
    EXPECT_FALSE(morphed.IsValid());
    EXPECT_FALSE(morphed.Skinned);

    const float zeroWeights[] = {0.0f};
    const MeshDecalGeometry unweighed = runtime.Acquire(registry, 7u, 101u, 202u, identity, identity, source, 77u,
                                                        zeroWeights, 1u, 4u, false);
    ASSERT_TRUE(unweighed.IsValid());
    EXPECT_FALSE(unweighed.Skinned);
    EXPECT_NE(registry.Find(unweighed.Handle), nullptr);
    runtime.EndFrame(registry);
}
