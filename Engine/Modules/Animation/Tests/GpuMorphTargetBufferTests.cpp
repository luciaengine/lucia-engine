#include <gtest/gtest.h>

#include "Animation/GpuMorphTargetBuffer.h"

#include <bit>
#include <limits>
#include <vector>

using namespace GameEngine::Animation;
using GameEngine::Mathematics::Vector3;

TEST(GpuMorphTargetBufferTests, PacksSparseCsrDeltasAndFiltersZeros)
{
    std::vector<GpuMorphTargetInput> targets(2u);
    targets[0].Name = "Smile";
    targets[0].Deltas = {
        {2u, Vector3(0.1f, 0.2f, 0.0f), Vector3(0.0f, 0.5f, 0.0f), Vector3(0.25f, 0.0f, 0.0f)},
        {1u, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f)}, // filtered
    };
    targets[1].Name = "Blink";
    targets[1].Deltas = {
        {2u, Vector3(0.0f, -0.4f, 0.1f), Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f)},
        {0u, Vector3(0.0f, 0.3f, 0.0f), Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f)},
    };

    GpuMorphTargetBuffer buffer;
    ASSERT_TRUE(buffer.Build(4u, targets));
    EXPECT_EQ(buffer.GetVertexCount(), 4u);
    EXPECT_EQ(buffer.GetTargetCount(), 2u);
    EXPECT_EQ(buffer.GetDeltaCount(), 3u);

    const auto ranges = buffer.GetVertexRanges();
    ASSERT_EQ(ranges.size(), 4u);
    EXPECT_EQ(ranges[0].Count, 1u);
    EXPECT_EQ(ranges[1].Count, 0u);
    EXPECT_EQ(ranges[2].Count, 2u);
    EXPECT_EQ(ranges[3].Count, 0u);

    const auto deltas = buffer.GetDeltas();
    EXPECT_EQ(std::bit_cast<uint32_t>(deltas[ranges[2].Offset].PosAndTarget[3]), 0u);
    EXPECT_EQ(std::bit_cast<uint32_t>(deltas[ranges[2].Offset + 1u].PosAndTarget[3]), 1u);

    const GpuMorphInstanceHeader header = buffer.MakeInstanceHeader(10u, 20u, 30u, 40u);
    EXPECT_EQ(header.VertexOffset, 10u);
    EXPECT_EQ(header.VertexCount, 4u);
    EXPECT_EQ(header.RangeOffset, 20u);
    EXPECT_EQ(header.DeltaOffset, 30u);
    EXPECT_EQ(header.WeightOffset, 40u);
    EXPECT_EQ(header.TargetCount, 2u);

    std::vector<Vector3> positions(4u, Vector3(0.0f, 0.0f, 0.0f));
    std::vector<Vector3> normals(4u, Vector3(0.0f, 0.0f, 1.0f));
    const float weights[2] = {1.0f, 0.5f};
    buffer.ApplyCpuFallback(weights, positions, normals);

    EXPECT_NEAR(positions[0].y, 0.15f, 1e-5f);
    EXPECT_NEAR(positions[1].Length(), 0.0f, 1e-5f);
    EXPECT_NEAR(positions[2].x, 0.1f, 1e-5f);
    EXPECT_NEAR(positions[2].y, 0.0f, 1e-5f);
    EXPECT_NEAR(positions[2].z, 0.05f, 1e-5f);
    EXPECT_NEAR(normals[2].Length(), 1.0f, 1e-5f);
}

TEST(GpuMorphTargetBufferTests, RejectsOutOfBoundsAndNonFiniteDeltas)
{
    GpuMorphTargetBuffer buffer;
    GpuMorphTargetInput valid{};
    valid.Name = "Base";
    valid.Deltas = {{0u, Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f)}};
    ASSERT_TRUE(buffer.Build(2u, std::span(&valid, 1u)));

    GpuMorphTargetInput badIndex{};
    badIndex.Name = "BadIndex";
    badIndex.Deltas = {{5u, Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f)}};
    EXPECT_FALSE(buffer.Build(2u, std::span(&badIndex, 1u)));
    EXPECT_EQ(buffer.GetDeltaCount(), 1u);

    GpuMorphTargetInput badNan{};
    badNan.Name = "BadNaN";
    badNan.Deltas = {{0u, Vector3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f),
                      Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f)}};
    EXPECT_FALSE(buffer.Build(2u, std::span(&badNan, 1u)));
    EXPECT_EQ(buffer.GetDeltaCount(), 1u);
}
