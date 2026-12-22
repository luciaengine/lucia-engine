#include "Animation/LimbCapsuleFitter.h"
#include "Animation/Skeleton/SkeletonData.h"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Animation;
using GameEngine::Mathematics::Matrix4x4;
using GameEngine::Mathematics::Vector3;

namespace
{
void AppendBoxMesh(
    const Vector3& center,
    const Vector3& halfExtents,
    uint32 boneIndex,
    std::vector<Vector3>& positions,
    std::vector<SkinnedVertexInfluence>& influences,
    std::vector<uint32>& indices)
{
    const uint32 base = static_cast<uint32>(positions.size());
    const float signs[8][3] = {
        {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1},
        {-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}
    };
    for (int i = 0; i < 8; ++i)
    {
        positions.emplace_back(
            center.x + signs[i][0] * halfExtents.x,
            center.y + signs[i][1] * halfExtents.y,
            center.z + signs[i][2] * halfExtents.z);
        SkinnedVertexInfluence inf{};
        inf.BoneIndices[0] = boneIndex;
        inf.Weights[0] = 1.0f;
        influences.push_back(inf);
    }
    const uint32 tris[36] = {
        0, 1, 2, 0, 2, 3,
        4, 6, 5, 4, 7, 6,
        0, 4, 5, 0, 5, 1,
        2, 6, 7, 2, 7, 3,
        0, 3, 7, 0, 7, 4,
        1, 5, 6, 1, 6, 2
    };
    for (uint32 idx : tris)
        indices.push_back(base + idx);
}

SkeletonData MakeThreeBoneChain()
{
    SkeletonData skel;
    skel.BoneCount = 3;
    skel.Parent = {-1, 0, 1};
    skel.BindPose.resize(3u * 16u, 0.0f);
    for (uint32 i = 0; i < 3; ++i)
    {
        Matrix4x4 m = Matrix4x4::Translation(Vector3(0.0f, static_cast<float>(i) * 0.6f, 0.0f));
        std::memcpy(skel.BindPose.data() + static_cast<size_t>(i) * 16u, m.Data(), sizeof(float) * 16u);
    }
    return skel;
}
} // namespace

TEST(LimbCapsuleFitter, FitsAndMergesDownToRequestedCapsuleBudget)
{
    const SkeletonData skel = MakeThreeBoneChain();
    std::vector<Vector3> positions;
    std::vector<SkinnedVertexInfluence> influences;
    std::vector<uint32> indices;

    AppendBoxMesh(Vector3(0.0f, 0.0f, 0.0f), Vector3(0.15f, 0.25f, 0.15f), 0, positions, influences, indices);
    AppendBoxMesh(Vector3(0.0f, 0.6f, 0.0f), Vector3(0.18f, 0.30f, 0.18f), 1, positions, influences, indices);
    AppendBoxMesh(Vector3(0.0f, 1.2f, 0.0f), Vector3(0.12f, 0.20f, 0.12f), 2, positions, influences, indices);

    std::vector<FittedLimbCapsule> three;
    std::string error;
    ASSERT_TRUE(FitLimbCapsules(skel, positions, influences, indices, 3, three, &error)) << error;
    EXPECT_EQ(three.size(), 3u);
    for (const FittedLimbCapsule& limb : three)
    {
        EXPECT_GT(limb.Radius, 0.05f);
        EXPECT_LT(limb.Radius, 0.35f);
        EXPECT_LT(limb.BoneIndex, skel.BoneCount);
    }

    std::vector<FittedLimbCapsule> two;
    ASSERT_TRUE(FitLimbCapsules(skel, positions, influences, indices, 2, two, &error)) << error;
    EXPECT_EQ(two.size(), 2u);
}

TEST(LimbCapsuleFitter, RejectsInvalidArguments)
{
    const SkeletonData skel = MakeThreeBoneChain();
    std::vector<Vector3> positions;
    std::vector<SkinnedVertexInfluence> influences;
    std::vector<uint32> indices;
    AppendBoxMesh(Vector3(0.0f, 0.0f, 0.0f), Vector3(0.1f, 0.1f, 0.1f), 0, positions, influences, indices);

    std::vector<FittedLimbCapsule> out;
    std::string error;
    EXPECT_FALSE(FitLimbCapsules(skel, positions, influences, indices, 0, out, &error));
    EXPECT_FALSE(FitLimbCapsules(skel, positions, influences, indices, kMaxLimbCapsules + 1u, out, &error));
    EXPECT_FALSE(error.empty());

    std::vector<uint32> badIndices = {0, 1};
    EXPECT_FALSE(FitLimbCapsules(skel, positions, influences, badIndices, 2, out, &error));
}

TEST(LimbCapsuleFitter, AppendsPosedWorldCapsulesWithModelTransformAndScale)
{
    FittedLimbCapsule local{};
    local.BoneIndex = 0;
    local.EndA = Vector3(0.0f, 0.0f, 0.0f);
    local.EndB = Vector3(0.0f, 1.0f, 0.0f);
    local.Radius = 0.2f;

    std::vector<Matrix4x4> boneWorlds = {Matrix4x4::Translation(Vector3(0.0f, 0.5f, 0.0f))};
    Matrix4x4 model = Matrix4x4::Translation(Vector3(3.0f, 0.0f, -2.0f));

    std::vector<WorldLimbCapsule> out;
    ASSERT_TRUE(AppendPosedLimbCapsules(std::span(&local, 1), boneWorlds, model, 7u, out));
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].BodyId, 7u);
    EXPECT_NEAR(out[0].EndA.x, 3.0f, 1e-4f);
    EXPECT_NEAR(out[0].EndA.y, 0.5f, 1e-4f);
    EXPECT_NEAR(out[0].EndB.y, 1.5f, 1e-4f);
    EXPECT_NEAR(out[0].Radius, 0.2f, 1e-4f);

    // Rejects out-of-range bone index without appending.
    local.BoneIndex = 5;
    EXPECT_FALSE(AppendPosedLimbCapsules(std::span(&local, 1), boneWorlds, model, 7u, out));
    EXPECT_EQ(out.size(), 1u);
}
