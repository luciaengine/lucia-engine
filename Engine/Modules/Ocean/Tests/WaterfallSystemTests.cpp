#include "Ocean/WaterfallSystem.h"

#include <gtest/gtest.h>

#include <cmath>

namespace GameEngine::Ocean
{
namespace
{

using Mathematics::Vector3;

TEST(WaterfallSystem, GeneratesExactBallisticSheetAndPlungeMist)
{
    WaterfallDescriptor desc{};
    desc.CrestStart = Vector3(0.0f, 10.0f, 0.0f);
    desc.CrestEnd = Vector3(6.0f, 10.0f, 0.0f);
    desc.OutflowDirection = Vector3(0.0f, 0.0f, 1.0f);
    desc.FlowSpeedMetersPerSec = 2.5f;
    desc.DropHeightMeters = 8.0f;
    desc.Gravity = 9.81f;
    desc.SegmentsWidth = 8u;
    desc.SegmentsDrop = 10u;

    const WaterfallMeshData mesh = BuildWaterfallGeometry(desc);
    const float32 expectedTime = std::sqrt(16.0f / 9.81f);
    EXPECT_NEAR(mesh.TotalFallTimeSec, expectedTime, 1e-4f);
    EXPECT_EQ(mesh.Vertices.size(), 9u * 11u);
    EXPECT_EQ(mesh.Indices.size(), 8u * 10u * 6u);
    ASSERT_FALSE(mesh.MistEmitters.empty());

    // Last row sits at exact ballistic landing Y and Z.
    const WaterfallVertex& last = mesh.Vertices.back();
    EXPECT_NEAR(last.Position.y, 10.0f - 8.0f, 1e-3f);
    EXPECT_NEAR(last.Position.z, 2.5f * expectedTime, 1e-3f);
    EXPECT_NEAR(mesh.MistEmitters.front().Position.y, 2.0f, 1e-3f);

    // Normals stay unit-length and v UVs increase strictly monotonically down the sheet.
    float32 prevV = -1.0f;
    for (uint32 r = 0u; r <= desc.SegmentsDrop; ++r)
    {
        const WaterfallVertex& v = mesh.Vertices[static_cast<std::size_t>(r) * (desc.SegmentsWidth + 1u)];
        EXPECT_NEAR(v.Normal.Length(), 1.0f, 1e-4f);
        EXPECT_GT(v.Uv.y, prevV);
        prevV = v.Uv.y;
    }

    // Foam peaks at crest lip and plunge pool impact, lower in mid-fall.
    const float32 lipFoam = mesh.Vertices[0].FoamWeight;
    const float32 midFoam = mesh.Vertices[5u * (desc.SegmentsWidth + 1u)].FoamWeight;
    const float32 plungeFoam = mesh.Vertices[10u * (desc.SegmentsWidth + 1u)].FoamWeight;
    EXPECT_GT(lipFoam, midFoam);
    EXPECT_GT(plungeFoam, midFoam);
}

TEST(WaterfallSystem, AnimationPhasesStayWrappedAcrossLongUptime)
{
    WaterfallGpuParams params{};
    for (int i = 0; i < 10000; ++i)
    {
        AdvanceWaterfallAnimation(params, 0.5f, 3.2f);
    }
    EXPECT_GE(params.SheetPhase, 0.0f);
    EXPECT_LT(params.SheetPhase, 1.0f);
    EXPECT_GE(params.FoamPhase, 0.0f);
    EXPECT_LT(params.FoamPhase, 1.0f);
    EXPECT_GE(params.MistPhase, 0.0f);
    EXPECT_LT(params.MistPhase, 1.0f);
}

} // namespace
} // namespace GameEngine::Ocean
