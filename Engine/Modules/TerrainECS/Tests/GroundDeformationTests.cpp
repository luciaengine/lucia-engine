// SPDX-License-Identifier: MIT

#include "TerrainECS/GroundDeformationBuffer.h"
#include "TerrainECS/TerrainDynamicSystems.h"
#include "ECS/WorldTemplateImplementations.inl"

#include "Components/Terrain/Terrain.h"
#include "Components/Transform.h"
#include "ECS/World.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace
{

using GameEngine::float32;
using GameEngine::int64;
using GameEngine::uint32;
using GameEngine::uint64;
using GameEngine::Mathematics::Vector2;
using GameEngine::Mathematics::Vector3;
using GameEngine::TerrainECS::FootprintShape;
using GameEngine::TerrainECS::FootprintStamp;
using GameEngine::TerrainECS::GroundDeformationBuffer;
using GameEngine::TerrainECS::GroundDeformationBufferConfig;
using GameEngine::TerrainECS::GroundDeformationDirtyRect;
using GameEngine::TerrainECS::GroundDeformationSample;
using GameEngine::TerrainECS::GroundDeformationScrollReport;
using GameEngine::TerrainECS::GroundDeformationStampResult;
using GameEngine::TerrainECS::GroundDeformationTexel;
using GameEngine::TerrainECS::GroundDeformationUploadRect;
using GameEngine::TerrainECS::ImpactCraterStamp;
using GameEngine::TerrainECS::SphereDragStamp;
using GameEngine::TerrainECS::WheelTrackStamp;

constexpr float32 kHalfPi = std::numbers::pi_v<float32> * 0.5f;

GroundDeformationBuffer MakeDefaultBuffer(uint32 resolution = 64u, float32 texelSize = 0.25f)
{
    GroundDeformationBufferConfig cfg{};
    cfg.Resolution = resolution;
    cfg.TexelSize = texelSize;
    cfg.MaxDepth = 1.0f;
    cfg.MaxRimHeight = 1.0f;
    cfg.RimVolumeFraction = 0.85f;
    cfg.CompactionResistance = 0.75f;
    GroundDeformationBuffer buffer(cfg);
    buffer.UpdateFocus(Vector2(0.0f, 0.0f));
    buffer.ClearDirtyRect();
    return buffer;
}

TEST(GroundDeformationTests, CraterCreatesDepthRimAndConservesDisplacedVolume)
{
    GroundDeformationBuffer buffer = MakeDefaultBuffer(64u, 0.25f);

    ImpactCraterStamp crater{};
    crater.CenterWorldXZ = Vector2(0.0f, 0.0f);
    crater.Radius = 1.25f;
    crater.Depth = 0.4f;
    crater.RimScale = 1.0f;
    crater.RimWidth = 0.85f;

    const GroundDeformationStampResult res = buffer.StampImpactCrater(crater);
    ASSERT_TRUE(res.Applied);
    EXPECT_GT(res.ModifiedTexelCount, 0u);
    EXPECT_GT(res.DisplacedVolume, 0.0);
    EXPECT_GT(res.RimVolumeAdded, 0.0);

    // Exact volume proportionality: RimVolumeAdded == DisplacedVolume * RimVolumeFraction * RimScale.
    const double expectedRimVolume = res.DisplacedVolume * buffer.GetConfig().RimVolumeFraction;
    EXPECT_NEAR(res.RimVolumeAdded, expectedRimVolume, 1e-4);

    // Center is depressed negatively.
    const GroundDeformationSample center = buffer.Sample(Vector2(0.0f, 0.0f));
    EXPECT_TRUE(center.InBounds);
    EXPECT_NEAR(center.Depth, -crater.Depth, 1e-4f);
    EXPECT_FLOAT_EQ(center.Rim, 0.0f);
    EXPECT_LT(center.Height, -0.35f);

    // Perimeter outside radius has a positive raised rim ridge.
    const GroundDeformationSample rim = buffer.Sample(Vector2(1.5f, 0.0f));
    EXPECT_TRUE(rim.InBounds);
    EXPECT_FLOAT_EQ(rim.Depth, 0.0f);
    EXPECT_GT(rim.Rim, 0.01f);
    EXPECT_GT(rim.Height, 0.01f);

    // Re-stamping the exact same non-additive crater displaces no additional volume and does not inflate rim.
    const GroundDeformationStampResult repeat = buffer.StampImpactCrater(crater);
    EXPECT_DOUBLE_EQ(repeat.DisplacedVolume, 0.0);
    EXPECT_DOUBLE_EQ(repeat.RimVolumeAdded, 0.0);
}

TEST(GroundDeformationTests, OrientedFootprintSupportsCapsuleBoxAndEllipseShapes)
{
    const std::array<FootprintShape, 3> shapes{
        FootprintShape::Capsule,
        FootprintShape::Box,
        FootprintShape::Ellipse
    };

    for (FootprintShape shape : shapes)
    {
        GroundDeformationBuffer buffer = MakeDefaultBuffer(64u, 0.1f);

        // Stamp unrotated (length along +X).
        FootprintStamp stamp{};
        stamp.CenterWorldXZ = Vector2(0.0f, 0.0f);
        stamp.YawRadians = 0.0f;
        stamp.HalfLength = 1.0f;
        stamp.HalfWidth = 0.35f;
        stamp.Depth = 0.2f;
        stamp.EdgeSoftness = 0.15f;
        stamp.CornerRadius = 0.08f;
        stamp.Shape = shape;

        const GroundDeformationStampResult r0 = buffer.StampFootprint(stamp);
        ASSERT_TRUE(r0.Applied);
        EXPECT_LT(buffer.Sample(Vector2(0.6f, 0.0f)).Depth, -0.1f);
        EXPECT_FLOAT_EQ(buffer.Sample(Vector2(0.0f, 0.6f)).Depth, 0.0f);

        // Stamp rotated 90 degrees (length now along +Z).
        buffer.ClearAll();
        stamp.YawRadians = kHalfPi;
        const GroundDeformationStampResult r90 = buffer.StampFootprint(stamp);
        ASSERT_TRUE(r90.Applied);
        EXPECT_LT(buffer.Sample(Vector2(0.0f, 0.6f)).Depth, -0.1f);
        EXPECT_FLOAT_EQ(buffer.Sample(Vector2(0.6f, 0.0f)).Depth, 0.0f);
    }
}

TEST(GroundDeformationTests, WheelTrackStrokeIsContinuousAcrossJointsAndHandlesZeroLength)
{
    GroundDeformationBuffer buffer = MakeDefaultBuffer(80u, 0.25f);

    WheelTrackStamp segA{};
    segA.StartWorldXZ = Vector2(-4.0f, 0.0f);
    segA.EndWorldXZ = Vector2(0.0f, 0.0f);
    segA.HalfWidth = 0.4f;
    segA.Depth = 0.22f;
    segA.RimWidth = 0.6f;

    WheelTrackStamp segB = segA;
    segB.StartWorldXZ = Vector2(0.0f, 0.0f);
    segB.EndWorldXZ = Vector2(4.0f, 0.0f);

    ASSERT_TRUE(buffer.StampWheelTrack(segA).Applied);
    ASSERT_TRUE(buffer.StampWheelTrack(segB).Applied);

    // Every sample along the centerline from -3.5m to +3.5m must be continuously depressed with no rim ridge at joint x=0.
    for (float32 x = -3.5f; x <= 3.5f; x += 0.25f)
    {
        const GroundDeformationSample s = buffer.Sample(Vector2(x, 0.0f));
        EXPECT_NEAR(s.Depth, -0.22f, 1e-3f) << "Gap at x=" << x;
        EXPECT_FLOAT_EQ(s.Rim, 0.0f) << "Unwanted ridge inside wheel track at x=" << x;
    }

    // Both left and right shoulders should carry raised rim ridges.
    EXPECT_GT(buffer.Sample(Vector2(1.0f, 0.65f)).Rim, 0.01f);
    EXPECT_GT(buffer.Sample(Vector2(1.0f, -0.65f)).Rim, 0.01f);

    // Zero-length wheel stamp safely produces a stationary rounded imprint.
    buffer.ClearAll();
    WheelTrackStamp dot = segA;
    dot.StartWorldXZ = Vector2(1.0f, -1.0f);
    dot.EndWorldXZ = Vector2(1.0f, -1.0f);
    const GroundDeformationStampResult dotRes = buffer.StampWheelTrack(dot);
    ASSERT_TRUE(dotRes.Applied);
    EXPECT_NEAR(buffer.Sample(Vector2(1.0f, -1.0f)).Depth, -0.22f, 1e-3f);
}

TEST(GroundDeformationTests, SphereDragFollowsSphericalChordProfile)
{
    GroundDeformationBuffer buffer = MakeDefaultBuffer(64u, 0.2f);

    SphereDragStamp drag{};
    drag.StartWorldXZ = Vector2(-2.0f, 0.0f);
    drag.EndWorldXZ = Vector2(2.0f, 0.0f);
    drag.Radius = 1.0f;
    drag.PenetrationDepth = 0.5f;
    drag.RimScale = 1.0f;

    ASSERT_TRUE(buffer.StampSphereDrag(drag).Applied);

    // Expected contact radius: sqrt(R^2 - (R - d)^2) = sqrt(1 - 0.25) = sqrt(0.75) ~= 0.866m.
    const float32 centerDepth = buffer.Sample(Vector2(0.0f, 0.0f)).Depth;
    EXPECT_NEAR(centerDepth, -0.5f, 1e-4f);

    const float32 probeZ = 0.4f;
    const float32 expectedIndent = std::sqrt(1.0f - probeZ * probeZ) - 0.5f;
    EXPECT_NEAR(buffer.Sample(Vector2(0.0f, probeZ)).Depth, -expectedIndent, 2e-3f);

    // Beyond contact radius, depth is zero (allowing sub-ULP bilinear weight from non-binary 0.2f spacing)
    // and rim is pushed up.
    const GroundDeformationSample outer = buffer.Sample(Vector2(0.0f, 1.0f));
    EXPECT_NEAR(outer.Depth, 0.0f, 1e-6f);
    EXPECT_GT(outer.Rim, 0.0f);
}

TEST(GroundDeformationTests, ToroidalScrollKeepsStationaryTrackAnchoredWithZeroBlur)
{
    GroundDeformationBuffer buffer = MakeDefaultBuffer(32u, 0.5f);

    WheelTrackStamp track{};
    track.StartWorldXZ = Vector2(-1.5f, -1.0f);
    track.EndWorldXZ = Vector2(1.5f, 1.0f);
    track.HalfWidth = 0.6f;
    track.Depth = 0.28f;
    track.RimWidth = 1.0f;
    ASSERT_TRUE(buffer.StampWheelTrack(track).Applied);

    // Capture exact texel values over a patch around the track.
    constexpr int64 kMinCoord = -5;
    constexpr int64 kMaxCoord = 5;
    constexpr int64 kSide = kMaxCoord - kMinCoord + 1;
    std::array<GroundDeformationTexel, static_cast<size_t>(kSide * kSide)> before{};
    for (int64 gz = kMinCoord; gz <= kMaxCoord; ++gz)
    {
        for (int64 gx = kMinCoord; gx <= kMaxCoord; ++gx)
        {
            const size_t idx = static_cast<size_t>((gz - kMinCoord) * kSide + (gx - kMinCoord));
            before[idx] = buffer.GetTexel(gx, gz);
        }
    }

    // Shift focus across multiple steps (including negative coordinates and toroidal wrap seams).
    const std::array<Vector2, 4> shifts{
        Vector2(2.0f, 1.5f),
        Vector2(-2.5f, 2.0f),
        Vector2(-3.0f, -2.5f),
        Vector2(1.5f, -2.0f)
    };
    for (const Vector2& focus : shifts)
    {
        const GroundDeformationScrollReport report = buffer.UpdateFocus(focus);
        EXPECT_TRUE(report.Initialized);
        EXPECT_FALSE(report.FullReset);
    }

    // Sub-texel move relative to the last focus must be an exact no-op.
    const GroundDeformationScrollReport subTexel = buffer.UpdateFocus(Vector2(1.58f, -2.08f));
    EXPECT_TRUE(subTexel.Initialized);
    EXPECT_FALSE(subTexel.FullReset);
    EXPECT_EQ(subTexel.DeltaTexelX, 0);
    EXPECT_EQ(subTexel.DeltaTexelZ, 0);
    EXPECT_EQ(subTexel.ClearedTexelCount, 0u);

    // Every stationary texel must remain bit-exact with zero resampling blur or coordinate drift.
    for (int64 gz = kMinCoord; gz <= kMaxCoord; ++gz)
    {
        for (int64 gx = kMinCoord; gx <= kMaxCoord; ++gx)
        {
            const size_t idx = static_cast<size_t>((gz - kMinCoord) * kSide + (gx - kMinCoord));
            const GroundDeformationTexel after = buffer.GetTexel(gx, gz);
            EXPECT_FLOAT_EQ(after.Depth, before[idx].Depth);
            EXPECT_FLOAT_EQ(after.Rim, before[idx].Rim);
            EXPECT_FLOAT_EQ(after.Compaction, before[idx].Compaction);
            EXPECT_FLOAT_EQ(after.RecoveryRate, before[idx].RecoveryRate);
        }
    }
}

TEST(GroundDeformationTests, EdgeStripClearRemovesStaleWrappedDataAndTeleportResets)
{
    GroundDeformationBufferConfig cfg{};
    cfg.Resolution = 16u;
    cfg.TexelSize = 1.0f;
    cfg.MaxDepth = 1.0f;
    GroundDeformationBuffer buffer(cfg);
    buffer.UpdateFocus(Vector2(0.0f, 0.0f)); // Window [-8, 8) x [-8, 8)

    // Write a marker along the far-left edge that will wrap into the new right edge when shifting +X.
    const GroundDeformationTexel marker{ -0.45f, 0.15f, 0.8f, 0.0f };
    buffer.SetTexel(-8, 0, marker);
    buffer.SetTexel(-7, 0, marker);
    buffer.SetTexel(0, -8, marker);
    buffer.ClearDirtyRect();

    // Shift focus by (+2, +3) texels -> new window [-6, 10) x [-5, 11).
    const GroundDeformationScrollReport scroll = buffer.UpdateFocus(Vector2(2.0f, 3.0f));
    EXPECT_FALSE(scroll.FullReset);
    EXPECT_EQ(scroll.DeltaTexelX, 2);
    EXPECT_EQ(scroll.DeltaTexelZ, 3);
    EXPECT_EQ(scroll.ClearedRectCount, 2u);
    // Exact newly entered border count: 16*16 - (16-2)*(16-3) = 256 - 182 = 74.
    EXPECT_EQ(scroll.ClearedTexelCount, 74u);

    // Newly entered texels that reused the old edge slots MUST be cleanly cleared to zero.
    EXPECT_FLOAT_EQ(buffer.GetTexel(8, 0).Depth, 0.0f);
    EXPECT_FLOAT_EQ(buffer.GetTexel(8, 0).Rim, 0.0f);
    EXPECT_FLOAT_EQ(buffer.GetTexel(9, 0).Depth, 0.0f);
    EXPECT_FLOAT_EQ(buffer.GetTexel(0, 8).Depth, 0.0f);

    // Far teleport (>= Resolution) triggers a full reset and clears everything.
    const GroundDeformationScrollReport teleport = buffer.UpdateFocus(Vector2(100.0f, -100.0f));
    EXPECT_TRUE(teleport.FullReset);
    EXPECT_EQ(teleport.ClearedRectCount, 1u);
    EXPECT_EQ(teleport.ClearedTexelCount, 16u * 16u);
    EXPECT_FALSE(buffer.IsWorldPositionInBounds(Vector2(0.0f, 0.0f)));
    EXPECT_TRUE(buffer.IsWorldPositionInBounds(Vector2(100.0f, -100.0f)));
}

TEST(GroundDeformationTests, RecoveryGraduallyRefillsDepthRimAndRelaxesCompaction)
{
    GroundDeformationBufferConfig cfg{};
    cfg.Resolution = 32u;
    cfg.TexelSize = 0.5f;
    cfg.MaxDepth = 1.0f;
    cfg.MaxRimHeight = 1.0f;
    cfg.DefaultRecoveryRate = 0.0f;
    cfg.CompactionRecoveryScale = 0.5f;

    GroundDeformationBuffer buffer(cfg);
    buffer.UpdateFocus(Vector2(0.0f, 0.0f));

    // Stamp A uses explicit per-texel recovery rate of 0.2 units/sec; Stamp B stays persistent (0).
    ImpactCraterStamp fast{};
    fast.CenterWorldXZ = Vector2(-3.0f, 0.0f);
    fast.Radius = 1.0f;
    fast.Depth = 0.4f;
    fast.Compaction = 0.8f;
    fast.RecoveryRate = 0.2f;
    ASSERT_TRUE(buffer.StampImpactCrater(fast).Applied);

    ImpactCraterStamp slow = fast;
    slow.CenterWorldXZ = Vector2(3.0f, 0.0f);
    slow.RecoveryRate = 0.0f;
    ASSERT_TRUE(buffer.StampImpactCrater(slow).Applied);
    buffer.ClearDirtyRect();

    // Advance 1 second: fast depth goes from -0.4 -> -0.2, compaction from 0.8 -> 0.7; slow unchanged.
    const GroundDeformationDirtyRect dirty1 = buffer.StepRecovery(1.0f);
    EXPECT_FALSE(dirty1.IsEmpty());
    const GroundDeformationSample fastMid = buffer.Sample(Vector2(-3.0f, 0.0f));
    EXPECT_NEAR(fastMid.Depth, -0.2f, 1e-4f);
    EXPECT_NEAR(fastMid.Compaction, 0.7f, 1e-4f);
    EXPECT_NEAR(buffer.Sample(Vector2(3.0f, 0.0f)).Depth, -0.4f, 1e-4f);

    // Advance 10 seconds: fast reaches exact zero (never overshoots positive depth or negative rim).
    buffer.StepRecovery(10.0f);
    const GroundDeformationSample fastDone = buffer.Sample(Vector2(-3.0f, 0.0f));
    EXPECT_FLOAT_EQ(fastDone.Depth, 0.0f);
    EXPECT_FLOAT_EQ(fastDone.Rim, 0.0f);
    EXPECT_FLOAT_EQ(fastDone.Compaction, 0.0f);

    // Explicit rate override refills even persistent stamps cleanly.
    const GroundDeformationDirtyRect overrideDirty = buffer.StepRecovery(5.0f, 0.5f);
    EXPECT_FALSE(overrideDirty.IsEmpty());
    EXPECT_FLOAT_EQ(buffer.Sample(Vector2(3.0f, 0.0f)).Depth, 0.0f);

    // Further recovery step on pristine ground is a zero-dirty-rect no-op.
    EXPECT_TRUE(buffer.StepRecovery(1.0f, 0.5f).IsEmpty());
}

TEST(GroundDeformationTests, CompactionResistsSubsequentShallowPasses)
{
    GroundDeformationBufferConfig cfg{};
    cfg.Resolution = 32u;
    cfg.TexelSize = 0.5f;
    cfg.MaxDepth = 1.0f;
    cfg.CompactionResistance = 0.8f;

    GroundDeformationBuffer buffer(cfg);
    buffer.UpdateFocus(Vector2(0.0f, 0.0f));

    // Pre-compact region on the right (+3, 0) while leaving left (-3, 0) fresh.
    for (int64 gz = -2; gz <= 2; ++gz)
    {
        for (int64 gx = 4; gx <= 8; ++gx)
            buffer.SetTexel(gx, gz, GroundDeformationTexel{ 0.0f, 0.0f, 1.0f, 0.0f });
    }

    FootprintStamp fresh{};
    fresh.CenterWorldXZ = Vector2(-3.0f, 0.0f);
    fresh.HalfLength = 0.6f;
    fresh.HalfWidth = 0.6f;
    fresh.Depth = 0.25f;
    fresh.EdgeSoftness = 0.0f;
    fresh.Shape = FootprintShape::Box;

    FootprintStamp compacted = fresh;
    compacted.CenterWorldXZ = Vector2(3.0f, 0.0f);

    ASSERT_TRUE(buffer.StampFootprint(fresh).Applied);
    ASSERT_TRUE(buffer.StampFootprint(compacted).Applied);

    const float32 freshDepth = buffer.Sample(Vector2(-3.0f, 0.0f)).Depth;
    const float32 compactedDepth = buffer.Sample(Vector2(3.0f, 0.0f)).Depth;

    // Full compaction with resistance 0.8 allows only 20% of the shallow pass penetration.
    EXPECT_NEAR(freshDepth, -0.25f, 1e-4f);
    EXPECT_NEAR(compactedDepth, -0.25f * 0.2f, 1e-4f);

    // Verify additive pass resistance as well.
    fresh.Additive = true;
    compacted.Additive = true;
    buffer.StampFootprint(fresh);
    buffer.StampFootprint(compacted);
    EXPECT_LT(buffer.Sample(Vector2(-3.0f, 0.0f)).Depth, buffer.Sample(Vector2(3.0f, 0.0f)).Depth);
}

TEST(GroundDeformationTests, BilinearHeightAndCentralDifferenceNormalPointInward)
{
    GroundDeformationBuffer buffer = MakeDefaultBuffer(64u, 0.25f);

    // Exact linear ramp along X: bilinear interpolation must reproduce exact slope and normal.
    for (int64 gz = -4; gz <= 4; ++gz)
    {
        for (int64 gx = -4; gx <= 4; ++gx)
        {
            const float32 wx = static_cast<float32>(gx) * 0.25f;
            const float32 height = -0.3f + 0.1f * wx; // slope dh/dx = +0.1
            buffer.SetTexel(gx, gz, GroundDeformationTexel{ height, 0.0f, 0.0f, 0.0f });
        }
    }

    const GroundDeformationSample rampSample = buffer.Sample(Vector2(0.125f, 0.375f));
    EXPECT_TRUE(rampSample.InBounds);
    EXPECT_NEAR(rampSample.Height, -0.3f + 0.1f * 0.125f, 1e-4f);
    EXPECT_NEAR(rampSample.Normal.Length(), 1.0f, 1e-4f);
    EXPECT_LT(rampSample.Normal.x, -0.05f);
    EXPECT_NEAR(rampSample.Normal.z, 0.0f, 1e-4f);
    EXPECT_GT(rampSample.Normal.y, 0.99f);

    // Crater slopes face inward toward the pit center.
    buffer.ClearAll();
    ImpactCraterStamp crater{};
    crater.CenterWorldXZ = Vector2(0.0f, 0.0f);
    crater.Radius = 2.0f;
    crater.Depth = 0.5f;
    ASSERT_TRUE(buffer.StampImpactCrater(crater).Applied);

    EXPECT_GT(buffer.SampleNormal(Vector2(0.0f, 0.0f)).y, 0.99f);
    EXPECT_LT(buffer.SampleNormal(Vector2(1.0f, 0.0f)).x, -0.1f);
    EXPECT_GT(buffer.SampleNormal(Vector2(-1.0f, 0.0f)).x, 0.1f);
    EXPECT_LT(buffer.SampleNormal(Vector2(0.0f, 1.0f)).z, -0.1f);
    EXPECT_GT(buffer.SampleNormal(Vector2(0.0f, -1.0f)).z, 0.1f);
}

TEST(GroundDeformationTests, DirtyRectBoundsAndToroidalUploadSplittingAreExact)
{
    GroundDeformationBufferConfig cfg{};
    cfg.Resolution = 16u;
    cfg.TexelSize = 1.0f;
    GroundDeformationBuffer buffer(cfg);
    buffer.UpdateFocus(Vector2(0.0f, 0.0f)); // Global window [-8, 8) x [-8, 8)
    buffer.ConsumeDirtyRect();
    EXPECT_TRUE(buffer.GetPendingDirtyRect().IsEmpty());

    // Stamp spanning the toroidal wrap seam at global x = -1..+1 (physical slots 15, 0, 1)
    // and global z = -1..+1 (physical slots 15, 0, 1).
    buffer.SetTexel(-1, -1, GroundDeformationTexel{ -0.2f, 0.0f, 0.0f, 0.0f });
    buffer.SetTexel(1, 1, GroundDeformationTexel{ -0.2f, 0.0f, 0.0f, 0.0f });

    const GroundDeformationDirtyRect pending = buffer.GetPendingDirtyRect();
    EXPECT_EQ(pending.MinGlobalX, -1);
    EXPECT_EQ(pending.MinGlobalZ, -1);
    EXPECT_EQ(pending.MaxGlobalX, 2);
    EXPECT_EQ(pending.MaxGlobalZ, 2);
    EXPECT_EQ(pending.TexelCount(), 9u);

    std::array<GroundDeformationUploadRect, 4> uploadRects{};
    const uint32 count = buffer.GetPendingUploadRects(uploadRects);
    EXPECT_EQ(count, 4u);

    uint64 totalUploadTexels = 0u;
    for (uint32 i = 0u; i < count; ++i)
    {
        EXPECT_FALSE(uploadRects[i].IsEmpty());
        EXPECT_LE(uploadRects[i].MaxSlotX, cfg.Resolution);
        EXPECT_LE(uploadRects[i].MaxSlotZ, cfg.Resolution);
        totalUploadTexels += uploadRects[i].TexelCount();
    }
    EXPECT_EQ(totalUploadTexels, pending.TexelCount());

    const GroundDeformationDirtyRect consumed = buffer.ConsumeDirtyRect();
    EXPECT_EQ(consumed.TexelCount(), 9u);
    EXPECT_TRUE(buffer.GetPendingDirtyRect().IsEmpty());
}

TEST(GroundDeformationTests, HandlesUninitializedNaNInfAndDegenerateStampsSafely)
{
    const float32 kNaN = std::numeric_limits<float32>::quiet_NaN();
    const float32 kInf = std::numeric_limits<float32>::infinity();

    // Uninitialized buffer rejects stamps and sampling gracefully.
    GroundDeformationBuffer uninit{};
    EXPECT_FALSE(uninit.IsInitialized());
    EXPECT_FALSE(uninit.StampImpactCrater(ImpactCraterStamp{}).Applied);
    EXPECT_FALSE(uninit.Sample(Vector2(0.0f, 0.0f)).InBounds);
    EXPECT_FLOAT_EQ(uninit.SampleHeightBilinear(Vector2(0.0f, 0.0f)), 0.0f);

    GroundDeformationBuffer buffer = MakeDefaultBuffer(32u, 0.5f);
    EXPECT_FALSE(buffer.UpdateFocus(Vector2(kNaN, 0.0f)).FullReset);
    EXPECT_FALSE(buffer.UpdateFocus(Vector2(0.0f, kInf)).FullReset);

    // Seed one valid texel to ensure invalid operations never corrupt it.
    buffer.SetTexel(0, 0, GroundDeformationTexel{ -0.3f, 0.05f, 0.4f, 0.0f });

    // Degenerate / NaN / Inf stamps must all return Applied == false.
    WheelTrackStamp badWheel{};
    badWheel.StartWorldXZ = Vector2(kNaN, 0.0f);
    EXPECT_FALSE(buffer.StampWheelTrack(badWheel).Applied);
    badWheel.StartWorldXZ = Vector2(0.0f, 0.0f);
    badWheel.HalfWidth = 0.0f;
    EXPECT_FALSE(buffer.StampWheelTrack(badWheel).Applied);
    badWheel.HalfWidth = 0.5f;
    badWheel.Depth = -1.0f;
    EXPECT_FALSE(buffer.StampWheelTrack(badWheel).Applied);

    FootprintStamp badFoot{};
    badFoot.YawRadians = kInf;
    EXPECT_FALSE(buffer.StampFootprint(badFoot).Applied);
    badFoot.YawRadians = 0.0f;
    badFoot.HalfLength = -0.2f;
    EXPECT_FALSE(buffer.StampFootprint(badFoot).Applied);

    SphereDragStamp badSphere{};
    badSphere.Radius = 0.0f;
    EXPECT_FALSE(buffer.StampSphereDrag(badSphere).Applied);
    badSphere.Radius = 1.0f;
    badSphere.PenetrationDepth = kNaN;
    EXPECT_FALSE(buffer.StampSphereDrag(badSphere).Applied);

    ImpactCraterStamp badCrater{};
    badCrater.Radius = -0.5f;
    EXPECT_FALSE(buffer.StampImpactCrater(badCrater).Applied);
    badCrater.Radius = 1.0f;
    badCrater.Depth = kInf;
    EXPECT_FALSE(buffer.StampImpactCrater(badCrater).Applied);

    // Invalid recovery args are no-ops.
    EXPECT_TRUE(buffer.StepRecovery(kNaN, 1.0f).IsEmpty());
    EXPECT_TRUE(buffer.StepRecovery(-1.0f, 1.0f).IsEmpty());
    EXPECT_TRUE(buffer.StepRecovery(1.0f, kInf).IsEmpty());

    // Valid texel remained completely untouched.
    const GroundDeformationTexel valid = buffer.GetTexel(0, 0);
    EXPECT_FLOAT_EQ(valid.Depth, -0.3f);
    EXPECT_FLOAT_EQ(valid.Rim, 0.05f);
    EXPECT_FLOAT_EQ(valid.Compaction, 0.4f);

    // SetTexel sanitizes NaN/Inf fields to safe clamped values.
    buffer.SetTexel(1, 0, GroundDeformationTexel{ kNaN, kInf, -5.0f, kNaN });
    const GroundDeformationTexel sanitized = buffer.GetTexel(1, 0);
    EXPECT_TRUE(std::isfinite(sanitized.Depth));
    EXPECT_TRUE(std::isfinite(sanitized.Rim));
    EXPECT_TRUE(std::isfinite(sanitized.Compaction));
    EXPECT_TRUE(std::isfinite(sanitized.RecoveryRate));
    EXPECT_FLOAT_EQ(sanitized.Depth, 0.0f);
    EXPECT_FLOAT_EQ(sanitized.Rim, 0.0f);
    EXPECT_FLOAT_EQ(sanitized.Compaction, 0.0f);
    EXPECT_FLOAT_EQ(sanitized.RecoveryRate, 0.0f);

    // Sampling with NaN/Inf returns neutral safe values.
    EXPECT_FALSE(buffer.Sample(Vector2(kNaN, 0.0f)).InBounds);
    EXPECT_FLOAT_EQ(buffer.SampleNormal(Vector2(0.0f, kInf)).y, 1.0f);
}

TEST(GroundDeformationBufferTests, AutomaticTrackingRequiresActiveTerrain)
{
    using namespace GameEngine;
    ECS::World world;
    const auto walker = world.CreateEntity();
    world.AddComponentImmediate(walker, Components::WorldTransform{});
    ECS::SystemManager schedule;
    auto& system = *schedule.AddSystem<TerrainECS::GroundDeformationSystem>();
    schedule.SetPerformanceTracking(true);
    const auto& updates = schedule.GetPerformanceData().front().UpdateCount;
    schedule.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(updates, 0u);

    const auto terrain = world.CreateEntity();
    world.AddComponentImmediate(terrain, Components::Terrain{});
    schedule.Update(world, 1.0f / 60.0f);
    world.GetComponentForWrite<Components::WorldTransform>(walker)->Position = {1.0, 0.0, 0.0};
    schedule.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(system.GetLastStampCount(), 1u);

    world.RemoveComponentImmediate<Components::Terrain>(terrain);
    const uint32 before = updates;
    schedule.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(updates, before);
    EXPECT_EQ(system.GetLastStampCount(), 0u);

    world.GetComponentForWrite<Components::WorldTransform>(walker)->Position = {2.0, 0.0, 0.0};
    world.AddComponentImmediate(terrain, Components::Terrain{});
    schedule.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(system.GetLastStampCount(), 0u);

    world.RemoveComponentImmediate<Components::Terrain>(terrain);
    system.SetFocus(Mathematics::Vector2(0.0f, 0.0f));
    const uint32 focused = updates;
    schedule.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(updates, focused + 1u);
}

TEST(GroundDeformationBufferTests, SystemStampsMovingEntitiesAndPublishesDirtySnapshot)
{
    using namespace GameEngine;
    using namespace GameEngine::TerrainECS;
    GroundDeformationSystemConfig cfg{};
    cfg.BufferConfig.Resolution = 32u;
    cfg.BufferConfig.TexelSize = 0.5f;
    cfg.StampRadius = 0.75f;
    cfg.StampDepth = 0.2f;
    cfg.EnableRecovery = false;

    GroundDeformationSystem system(cfg);
    EXPECT_STREQ(system.GetName(), "GroundDeformationSystem");

    ECS::World world;
    const ECS::EntityHandle walker = world.CreateEntity();
    Components::WorldTransform xform{};
    xform.Position = Mathematics::WorldPosition{ -1.0, 0.0, 0.0 };
    xform.Version = 1u;
    world.AddComponentImmediate(walker, xform);

    system.SetFocus(Vector2(0.0f, 0.0f));
    system.ConsumeDirtySnapshot();

    system.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(system.GetLastStampCount(), 0u);

    auto* mutXform = world.GetComponentForWrite<Components::WorldTransform>(walker);
    ASSERT_NE(mutXform, nullptr);
    mutXform->Position = Mathematics::WorldPosition{ 1.0, 0.0, 0.0 };
    mutXform->Version = 2u;

    system.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(system.GetLastStampCount(), 1u);

    const GroundDeformationDirtySnapshot snapshot = system.ConsumeDirtySnapshot();
    EXPECT_GT(snapshot.Generation, 0u);
    EXPECT_FALSE(snapshot.DirtyRect.IsEmpty());
    EXPECT_GT(snapshot.UploadRectCount, 0u);
    EXPECT_LT(system.GetBuffer().Sample(Vector2(0.0f, 0.0f)).Depth, 0.0f);
}

} // namespace
