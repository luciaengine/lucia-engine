// SPDX-License-Identifier: MIT

#include "Rendering/Temporal/TemporalChangeMasks.h"
#include "Rendering/Temporal/TemporalChangeMaskTracker.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <vector>

namespace
{

using GameEngine::float32;
using GameEngine::uint32;
using GameEngine::ColorLinear;
using GameEngine::Mathematics::Vector2;
using GameEngine::Rendering::ComputeRec709Luminance;
using GameEngine::Rendering::DecodeOrderedPositiveDepth;
using GameEngine::Rendering::EncodeOrderedPositiveDepth;
using GameEngine::Rendering::ShadingChangeConfig;
using GameEngine::Rendering::ShadingChangeDetector;
using GameEngine::Rendering::ShadingChangeResult;
using GameEngine::Rendering::TemporalDisocclusionConfig;
using GameEngine::Rendering::TemporalDisocclusionDetector;
using GameEngine::Rendering::TemporalDisocclusionResult;

TEST(TemporalChangeMasksTests, OrderedPositiveDepthEncodingPreservesComparisonOrder)
{
    const float32 nearD = 0.25f;
    const float32 midD = 2.5f;
    const float32 farD = 120.0f;

    const uint32 nearKey = EncodeOrderedPositiveDepth(nearD);
    const uint32 midKey = EncodeOrderedPositiveDepth(midD);
    const uint32 farKey = EncodeOrderedPositiveDepth(farD);
    const uint32 nanKey = EncodeOrderedPositiveDepth(std::numeric_limits<float32>::quiet_NaN());
    const uint32 negKey = EncodeOrderedPositiveDepth(-1.0f);

    EXPECT_LT(nearKey, midKey);
    EXPECT_LT(midKey, farKey);
    EXPECT_LT(farKey, nanKey);
    EXPECT_EQ(nanKey, negKey);

    EXPECT_FLOAT_EQ(DecodeOrderedPositiveDepth(nearKey), nearD);
    EXPECT_FLOAT_EQ(DecodeOrderedPositiveDepth(midKey), midD);
    EXPECT_FLOAT_EQ(DecodeOrderedPositiveDepth(farKey), farD);
    EXPECT_TRUE(std::isinf(DecodeOrderedPositiveDepth(nanKey)));

    EXPECT_NEAR(ComputeRec709Luminance(ColorLinear(1.0f, 1.0f, 1.0f, 1.0f)), 1.0f, 1e-5f);
    EXPECT_FLOAT_EQ(ComputeRec709Luminance(ColorLinear(std::numeric_limits<float32>::quiet_NaN(), 0.0f, 0.0f, 1.0f)), 0.0f);
}

TEST(TemporalChangeMasksTests, ShadingChangeDetectorFlagsRealChangeAndKeepsStaticLow)
{
    constexpr uint32 kFullW = 32u;
    constexpr uint32 kFullH = 32u;
    const std::vector<float32> prev(kFullW * kFullH, 0.2f);
    std::vector<float32> curr = prev;

    // Brighten the upper-left 16x16 full-res quadrant (8x8 half-res block).
    for (uint32 y = 0u; y < 16u; ++y)
    {
        for (uint32 x = 0u; x < 16u; ++x)
            curr[y * kFullW + x] = 0.8f;
    }

    ShadingChangeDetector detector;
    const ShadingChangeResult res = detector.Evaluate(kFullW, kFullH, curr, prev);

    ASSERT_EQ(res.HalfWidth, 16u);
    ASSERT_EQ(res.HalfHeight, 16u);
    ASSERT_EQ(res.Blocks4x4X, 4u);
    ASSERT_EQ(res.Blocks8x8X, 2u);

    // Changed region triggers strongly; untouched quadrant remains near zero.
    EXPECT_GT(res.Mask[0u], 0.9f);
    EXPECT_FLOAT_EQ(res.Mask[15u * 16u + 15u], 0.0f);
    EXPECT_NEAR(res.ChangedPixelRatio, 0.25f, 0.02f);

    // Full-res upsampling matches both quadrants cleanly.
    EXPECT_GT(ShadingChangeDetector::SampleMaskForFullResPixel(res, 2u, 2u, kFullW, kFullH), 0.9f);
    EXPECT_FLOAT_EQ(ShadingChangeDetector::SampleMaskForFullResPixel(res, 30u, 30u, kFullW, kFullH), 0.0f);
}

TEST(TemporalChangeMasksTests, ShadingChangeDetectorDiscountsRecurringAliasFlicker)
{
    constexpr uint32 kHalfW = 8u;
    constexpr uint32 kHalfH = 8u;
    const std::vector<float32> dark(kHalfW * kHalfH, 0.1f);
    const std::vector<float32> bright(kHalfW * kHalfH, 0.9f);

    ShadingChangeConfig cfg{};
    cfg.FlickerHistoryLength = 6u;
    cfg.FlickerFlipThreshold = 2u;
    cfg.MaxFlickerDiscount = 0.85f;
    ShadingChangeDetector detector(cfg);

    // Frame 0: initial sudden change passes unattenuated.
    const ShadingChangeResult f0 = detector.EvaluateHalfRes(kHalfW, kHalfH, bright, dark);
    EXPECT_GT(f0.Mask[0u], 0.9f);

    // Alternating bright/dark flicker over subsequent frames gets discounted steeply.
    float32 lastScore = f0.Mask[0u];
    for (int frame = 1; frame <= 5; ++frame)
    {
        const bool even = (frame % 2) == 0;
        const ShadingChangeResult fi = detector.EvaluateHalfRes(
            kHalfW, kHalfH,
            even ? bright : dark,
            even ? dark : bright);
        lastScore = fi.Mask[0u];
    }

    EXPECT_LT(lastScore, 0.25f);
    EXPECT_LT(lastScore, f0.Mask[0u] * 0.35f);

    // Resetting history restores full sensitivity to a new real change.
    detector.ResetHistory();
    const ShadingChangeResult afterReset = detector.EvaluateHalfRes(kHalfW, kHalfH, bright, dark);
    EXPECT_GT(afterReset.Mask[0u], 0.9f);
}

TEST(TemporalChangeMasksTests, ShadingChangeDetectorUsesMotionVectorsForStablePanning)
{
    constexpr uint32 kHalfW = 16u;
    constexpr uint32 kHalfH = 8u;
    std::vector<float32> prev(kHalfW * kHalfH, 0.1f);
    std::vector<float32> curr(kHalfW * kHalfH, 0.1f);
    // Vertical bright stripe shifted right by +4 half-res pixels (motion = -4 points back to prev).
    for (uint32 y = 0u; y < kHalfH; ++y)
    {
        for (uint32 x = 4u; x < 8u; ++x)
            prev[y * kHalfW + x] = 0.9f;
        for (uint32 x = 8u; x < 12u; ++x)
            curr[y * kHalfW + x] = 0.9f;
    }

    std::vector<Vector2> motion(kHalfW * kHalfH, Vector2(-4.0f, 0.0f));
    ShadingChangeDetector detector;
    const ShadingChangeResult res = detector.EvaluateHalfRes(kHalfW, kHalfH, curr, prev, motion);

    // Motion-compensated region (x = 8..11) matches its previous frame stripe with zero change.
    EXPECT_FLOAT_EQ(res.Mask[2u * kHalfW + 9u], 0.0f);
}

TEST(TemporalChangeMasksTests, DisocclusionDetectorFindsVacatedBackgroundAndKeepsMovingForegroundValid)
{
    constexpr uint32 kW = 16u;
    constexpr uint32 kH = 16u;
    constexpr float32 kBgDepth = 20.0f;
    constexpr float32 kFgDepth = 2.0f;

    std::vector<float32> prevDepth(kW * kH, kBgDepth);
    std::vector<float32> currDepth(kW * kH, kBgDepth);
    std::vector<Vector2> motion(kW * kH, Vector2(0.0f, 0.0f));

    // Foreground square occupied x=[4, 8), y=[4, 12) last frame, and moved right by +4 to x=[8, 12).
    for (uint32 y = 4u; y < 12u; ++y)
    {
        for (uint32 x = 4u; x < 8u; ++x)
            prevDepth[y * kW + x] = kFgDepth;
        for (uint32 x = 8u; x < 12u; ++x)
        {
            currDepth[y * kW + x] = kFgDepth;
            motion[y * kW + x] = Vector2(-4.0f, 0.0f); // maps back to prev x=[4, 8)
        }
    }

    TemporalDisocclusionConfig cfg{};
    cfg.DilationRadiusPass1 = 1u;
    cfg.DilationRadiusPass2 = 1u;
    cfg.AbsoluteDepthThreshold = 0.05f;
    cfg.RelativeDepthThreshold = 0.05f;
    cfg.CaptureIntermediateBuffers = true;

    TemporalDisocclusionDetector detector(cfg);
    const TemporalDisocclusionResult res = detector.Evaluate(kW, kH, currDepth, prevDepth, motion);

    ASSERT_EQ(res.Width, kW);
    ASSERT_EQ(res.Height, kH);
    ASSERT_EQ(res.DilatedDepth.size(), kW * kH);
    ASSERT_EQ(res.DilatedMotion.size(), kW * kH);
    ASSERT_EQ(res.ScatteredMinDepth.size(), kW * kH);

    // 2-pass dilation expanded foreground depth at least 2 pixels outside x=8 (to x=6).
    EXPECT_FLOAT_EQ(res.DilatedDepth[8u * kW + 6u], kFgDepth);
    EXPECT_FLOAT_EQ(res.DilatedMotion[8u * kW + 6u].x, -4.0f);

    // Vacated background at x=[4, 8) MUST be flagged disoccluded (1.0).
    for (uint32 y = 4u; y < 12u; ++y)
    {
        for (uint32 x = 4u; x < 8u; ++x)
            EXPECT_FLOAT_EQ(res.Mask[y * kW + x], 1.0f);
    }

    // Moving foreground at x=[8, 12) matches prev foreground and min-depth scatter -> valid (0.0).
    for (uint32 y = 4u; y < 12u; ++y)
    {
        for (uint32 x = 8u; x < 12u; ++x)
            EXPECT_FLOAT_EQ(res.Mask[y * kW + x], 0.0f);
    }

    // Distant static background stays valid (0.0).
    EXPECT_FLOAT_EQ(res.Mask[0u], 0.0f);
    EXPECT_GT(res.DisoccludedPixelCount, 0u);
}

TEST(TemporalChangeMasksTests, DisocclusionDetectorFlagsOutOfBoundsAndScatterCollisions)
{
    constexpr uint32 kW = 8u;
    constexpr uint32 kH = 8u;
    const std::vector<float32> prevDepth(kW * kH, 10.0f);
    std::vector<float32> currDepth(kW * kH, 10.0f);
    std::vector<Vector2> motion(kW * kH, Vector2(0.0f, 0.0f));

    // Pixel (0, 0) reprojects outside the screen.
    motion[0u] = Vector2(-2.0f, 0.0f);

    // Closer foreground pixel (5, 4) (depth 2) collides onto previous pixel (4, 4),
    // while background pixel (4, 4) (depth 10) also maps to (4, 4).
    currDepth[4u * kW + 5u] = 2.0f;
    motion[4u * kW + 5u] = Vector2(-1.0f, 0.0f);

    TemporalDisocclusionConfig cfg{};
    cfg.EnableScatterCheck = true;
    cfg.CaptureIntermediateBuffers = true;
    TemporalDisocclusionDetector detector(cfg);
    const TemporalDisocclusionResult res = detector.Evaluate(kW, kH, currDepth, prevDepth, motion);

    // Out-of-bounds reprojection is disoccluded.
    EXPECT_FLOAT_EQ(res.Mask[0u], 1.0f);

    // Backward scatter recorded minimum depth 2.0 at (4, 4).
    EXPECT_FLOAT_EQ(res.ScatteredMinDepth[4u * kW + 4u], 2.0f);

    // Background pixel (4, 4) sees closer scatter (2.0 < 10.0) -> flagged disoccluded.
    EXPECT_FLOAT_EQ(res.Mask[4u * kW + 4u], 1.0f);
}

TEST(TemporalChangeMasksTests, ChangeMaskTrackerDetectsMovementDisocclusionAndRemoval)
{
    using GameEngine::Mathematics::Matrix3x3;
    using GameEngine::Mathematics::WorldPosition;
    using GameEngine::Rendering::HasFlag;
    using GameEngine::Rendering::TemporalChangeMaskTracker;
    using GameEngine::Rendering::TemporalChangeMaskTrackerConfig;
    using GameEngine::Rendering::TemporalInvalidationFlags;
    using GameEngine::Rendering::TemporalMaskSummary;

    TemporalChangeMaskTrackerConfig cfg{};
    cfg.PositionEpsilon = 1.0e-3f;
    cfg.BasisEpsilon = 1.0e-3f;
    cfg.DisocclusionDistance = 0.5f;
    cfg.StaleEntityFrameLimit = 2u;

    TemporalChangeMaskTracker tracker(cfg);

    // Frame 1: two entities appear for the first time.
    tracker.BeginFrame();
    const auto f1A = tracker.UpdateEntity(10u, WorldPosition{ 0.0, 0.0, 0.0 }, Matrix3x3::Identity());
    const auto f1B = tracker.UpdateEntity(20u, WorldPosition{ 5.0, 0.0, 0.0 }, Matrix3x3::Identity());
    EXPECT_TRUE(HasFlag(f1A, TemporalInvalidationFlags::NewEntity));
    EXPECT_TRUE(HasFlag(f1B, TemporalInvalidationFlags::NewEntity));
    EXPECT_EQ(tracker.ComputeMaskSummary().NewEntityCount, 2u);
    EXPECT_FLOAT_EQ(TemporalChangeMaskTracker::EvaluateMaskHint(f1A), 1.0f);

    // Frame 2: entity 10 stays static, entity 20 moves slightly (below disocclusion threshold).
    tracker.BeginFrame();
    const auto f2A = tracker.UpdateEntity(10u, WorldPosition{ 0.0, 0.0, 0.0 }, Matrix3x3::Identity());
    const auto f2B = tracker.UpdateEntity(20u, WorldPosition{ 5.1, 0.0, 0.0 }, Matrix3x3::Identity());
    EXPECT_EQ(f2A, TemporalInvalidationFlags::None);
    EXPECT_FLOAT_EQ(TemporalChangeMaskTracker::EvaluateMaskHint(f2A), 0.0f);
    EXPECT_TRUE(HasFlag(f2B, TemporalInvalidationFlags::TransformChanged));
    EXPECT_FALSE(HasFlag(f2B, TemporalInvalidationFlags::Disoccluded));
    EXPECT_FLOAT_EQ(TemporalChangeMaskTracker::EvaluateMaskHint(f2B), 0.5f);
    EXPECT_EQ(tracker.GetChangedEntities().size(), 1u);

    // Frame 3: entity 10 teleports (disoccluded); entity 20 is omitted (removed on frame 4 BeginFrame).
    tracker.BeginFrame();
    const auto f3A = tracker.UpdateEntity(10u, WorldPosition{ 2.0, 0.0, 0.0 }, Matrix3x3::Identity());
    EXPECT_TRUE(HasFlag(f3A, TemporalInvalidationFlags::TransformChanged));
    EXPECT_TRUE(HasFlag(f3A, TemporalInvalidationFlags::Disoccluded));
    const TemporalMaskSummary s3 = tracker.ComputeMaskSummary();
    EXPECT_TRUE(s3.RequiresHistoryReset);
    EXPECT_EQ(s3.DisoccludedEntityCount, 1u);
    EXPECT_NEAR(s3.MaxPositionDelta, 2.0f, 1.0e-4f);

    // Frame 4: omitted entity 20 is reported as RemovedEntity.
    tracker.BeginFrame();
    const TemporalMaskSummary s4 = tracker.ComputeMaskSummary();
    EXPECT_EQ(s4.RemovedEntityCount, 1u);

    // Non-finite pose triggers Disoccluded without throwing or poisoning tracking.
    const float32 nan = std::numeric_limits<float32>::quiet_NaN();
    const auto nanFlags = tracker.UpdateEntity(10u, WorldPosition{ nan, 0.0, 0.0 }, Matrix3x3::Identity());
    EXPECT_TRUE(HasFlag(nanFlags, TemporalInvalidationFlags::Disoccluded));

    tracker.Reset();
    EXPECT_EQ(tracker.GetTrackedEntityCount(), 0u);
    EXPECT_EQ(tracker.GetFrameIndex(), 0u);
}

} // namespace
