#include "Rendering/Decals/RuntimeDecalSystem.h"

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using GameEngine::Mathematics::Vector3;

TEST(RuntimeDecalTests, ClipsTriangleToBoxAndBatchesByMaterial)
{
    RuntimeDecalSystem sys(4);
    DecalTriangle floor1{Vector3(-5, 0, -5), Vector3(5, 0, -5), Vector3(5, 0, 5), Vector3(0, 1, 0)};
    DecalTriangle floor2{Vector3(-5, 0, -5), Vector3(5, 0, 5), Vector3(-5, 0, 5), Vector3(0, 1, 0)};

    DecalProjectionDesc desc{};
    desc.MaterialId = 7;
    desc.Center = Vector3(0, 0, 0);
    // Point decal +Z downward onto the +Y floor.
    desc.Rotation = GameEngine::Mathematics::Quaternion::FromAxisAngle(Vector3(1, 0, 0), 3.14159265f * 0.5f);
    desc.HalfExtents = Vector3(1.0f, 1.0f, 1.0f);
    desc.LifetimeSeconds = 10.0f;
    desc.FadeOutSeconds = 2.0f;

    const uint64 id = sys.SpawnDecal(desc, {floor1, floor2});
    ASSERT_NE(id, 0u);
    EXPECT_EQ(sys.ActiveDecalCount(), 1u);

    auto batches = sys.BuildBatches();
    ASSERT_EQ(batches.size(), 1u);
    EXPECT_EQ(batches[0].MaterialId, 7u);
    EXPECT_GE(batches[0].Indices.size(), 6u);

    sys.Update(9.0f);
    batches = sys.BuildBatches();
    EXPECT_NEAR(batches[0].Vertices[0].Alpha, 0.5f, 0.05f);

    sys.Update(2.0f);
    EXPECT_EQ(sys.ActiveDecalCount(), 0u);
}

TEST(RuntimeDecalTests, RecyclesOldestWhenPoolFull)
{
    RuntimeDecalSystem sys(2);
    DecalTriangle floor{Vector3(-5, 0, -5), Vector3(5, 0, -5), Vector3(5, 0, 5), Vector3(0, 1, 0)};
    DecalProjectionDesc desc{};
    desc.Rotation = GameEngine::Mathematics::Quaternion::FromAxisAngle(Vector3(1, 0, 0), 3.14159265f * 0.5f);
    desc.HalfExtents = Vector3(1, 1, 1);

    const uint64 id1 = sys.SpawnDecal(desc, {floor});
    const uint64 id2 = sys.SpawnDecal(desc, {floor});
    const uint64 id3 = sys.SpawnDecal(desc, {floor});
    EXPECT_EQ(sys.ActiveDecalCount(), 2u);
    EXPECT_FALSE(sys.RemoveDecal(id1));
    EXPECT_TRUE(sys.RemoveDecal(id2));
    EXPECT_TRUE(sys.RemoveDecal(id3));
}
