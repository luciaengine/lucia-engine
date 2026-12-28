#include <gtest/gtest.h>

#include "VolumetricFog/EpipolarLightShafts.h"
#include "VolumetricFog/EpipolarLightShaftsRuntime.h"

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <cmath>
#include <limits>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::VolumetricFog;

namespace
{

bool IsFiniteVec3(const Mathematics::Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

EpipolarLightShaftConfig MakeDefaultConfig(uint32_t slices = 64, uint32_t samples = 64)
{
    EpipolarLightShaftConfig cfg{};
    cfg.sliceCount = slices;
    cfg.maxSamplesPerSlice = samples;
    cfg.maxRayDistance = 120.0f;
    cfg.extinction = 0.03f;
    cfg.scatteringStrength = 1.25f;
    cfg.anisotropy = 0.7f;
    cfg.shadowBias = 0.002f;
    cfg.depthBreakThreshold = 0.05f;
    cfg.bilateralSigmaDepth = 0.03f;
    cfg.lightColor = Mathematics::Vector3(1.0f, 0.9f, 0.75f);
    cfg.lightIntensity = 2.0f;
    cfg.skipTreeMinLevel = 1u;
    cfg.enableMinMaxSkipTree = true;
    return cfg;
}

} // namespace

TEST(EpipolarLightShaftsTests, PerimeterRoundTripCoversAllViewportBorders)
{
    constexpr int kSamples = 128;
    for (int i = 0; i < kSamples; ++i)
    {
        const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(kSamples) * 4.0f;
        const Mathematics::Vector2 p = ViewportPerimeterPoint(t);
        EXPECT_GE(p.x, 0.0f);
        EXPECT_LE(p.x, 1.0f);
        EXPECT_GE(p.y, 0.0f);
        EXPECT_LE(p.y, 1.0f);
        const bool onBorder = (std::abs(p.x) < 1.0e-5f) || (std::abs(p.x - 1.0f) < 1.0e-5f)
            || (std::abs(p.y) < 1.0e-5f) || (std::abs(p.y - 1.0f) < 1.0e-5f);
        EXPECT_TRUE(onBorder);

        const float roundTrip = ViewportPointToPerimeter(p);
        EXPECT_NEAR(roundTrip, t, 1.0e-4f);
    }
}

TEST(EpipolarLightShaftsTests, OnScreenLightBuildsFullSliceFanCoverage)
{
    const EpipolarLightShaftConfig cfg = MakeDefaultConfig(128, 64);
    EpipolarLightProjection proj{};
    proj.lightUv = Mathematics::Vector2(0.38f, 0.62f);
    proj.lightInFront = true;
    proj.lightOnScreen = true;
    proj.behindSign = 1.0f;
    proj.valid = true;

    const std::vector<EpipolarSlice> slices = BuildEpipolarSlices(proj, cfg);
    ASSERT_EQ(slices.size(), 128u);

    for (const EpipolarSlice& slice : slices)
    {
        EXPECT_TRUE(slice.valid);
        EXPECT_NEAR(slice.startUv.x, proj.lightUv.x, 1.0e-5f);
        EXPECT_NEAR(slice.startUv.y, proj.lightUv.y, 1.0e-5f);
        EXPECT_GT(slice.length, 0.0f);
        EXPECT_NEAR(slice.direction.Length(), 1.0f, 1.0e-4f);
        const bool onBorder = (std::abs(slice.endUv.x) < 1.0e-4f) || (std::abs(slice.endUv.x - 1.0f) < 1.0e-4f)
            || (std::abs(slice.endUv.y) < 1.0e-4f) || (std::abs(slice.endUv.y - 1.0f) < 1.0e-4f);
        EXPECT_TRUE(onBorder);
    }

    // Check inverse mapping across an interior grid of viewport pixels.
    for (int y = 0; y < 8; ++y)
    {
        for (int x = 0; x < 8; ++x)
        {
            const Mathematics::Vector2 uv(
                (static_cast<float>(x) + 0.5f) / 8.0f,
                (static_cast<float>(y) + 0.5f) / 8.0f);
            float sliceCoord = 0.0f;
            float sampleCoord = 0.0f;
            EXPECT_TRUE(MapUvToEpipolarSlice(uv, proj, slices, sliceCoord, sampleCoord));
            EXPECT_TRUE(std::isfinite(sliceCoord));
            EXPECT_TRUE(std::isfinite(sampleCoord));
            EXPECT_GE(sampleCoord, 0.0f);
            EXPECT_LE(sampleCoord, 1.0f);
        }
    }
}

TEST(EpipolarLightShaftsTests, OffScreenAndBehindCameraProjectionsStayFiniteAndValid)
{
    const Mathematics::Matrix4x4 view = Mathematics::Matrix4x4::LookAt(
        Mathematics::Vector3(0.0f, 2.0f, 0.0f),
        Mathematics::Vector3(0.0f, 2.0f, 10.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 projMat = Mathematics::Matrix4x4::PerspectiveReverseZ(1.0f, 16.0f / 9.0f, 0.1f, 500.0f);
    const Mathematics::Matrix4x4 vp(projMat.GetGLM() * view.GetGLM());

    const EpipolarLightShaftConfig cfg = MakeDefaultConfig(64, 64);

    // Off-screen front light far to the right.
    const EpipolarLightProjection offRight = ProjectDirectionalLightToScreen(
        Mathematics::Vector3(0.9f, 0.1f, 0.25f), vp);
    EXPECT_TRUE(offRight.valid);
    EXPECT_TRUE(offRight.lightInFront);
    EXPECT_FALSE(offRight.lightOnScreen);
    const auto slicesRight = BuildEpipolarSlices(offRight, cfg);
    uint32_t validRightCount = 0;
    for (const auto& s : slicesRight)
    {
        if (s.valid)
        {
            ++validRightCount;
            EXPECT_GE(s.startUv.x, 0.0f);
            EXPECT_LE(s.startUv.x, 1.0f);
            EXPECT_GE(s.endUv.x, 0.0f);
            EXPECT_LE(s.endUv.x, 1.0f);
        }
    }
    EXPECT_GT(validRightCount, 0u);

    // Behind-camera light flips projection cleanly without NaN/Inf.
    const EpipolarLightProjection behind = ProjectDirectionalLightToScreen(
        Mathematics::Vector3(0.1f, 0.2f, -0.95f), vp);
    EXPECT_TRUE(behind.valid);
    EXPECT_FALSE(behind.lightInFront);
    EXPECT_LT(behind.behindSign, 0.0f);
    EXPECT_TRUE(std::isfinite(behind.lightUv.x));
    EXPECT_TRUE(std::isfinite(behind.lightUv.y));
}

TEST(EpipolarLightShaftsTests, MinMaxSkipTreeMatchesBruteForceExactlyWithSharpShadowEdges)
{
    const EpipolarLightShaftConfig cfg = MakeDefaultConfig(64, 128);
    std::vector<EpipolarSliceSampleInput> samples(128);

    // Construct a slice with wide uniformly lit spans, sharp shadow transitions, and
    // a narrow bright slit inside a shadowed wall (must not be skipped!).
    for (size_t i = 0; i < samples.size(); ++i)
    {
        const float rayDepth = 0.2f + 0.6f * (static_cast<float>(i) / 127.0f);
        float shadowDepth = 0.95f; // lit
        if (i >= 32 && i < 96)
            shadowDepth = 0.1f; // shadowed block
        if (i == 63)
            shadowDepth = 0.99f; // single-sample narrow bright slit
        if (i >= 110 && i <= 112)
            shadowDepth = rayDepth - 0.01f; // thin shadow near far end
        samples[i] = EpipolarSliceSampleInput{rayDepth, shadowDepth};
    }

    const MinMaxShadowTree tree = BuildMinMaxShadowTree(samples);
    ASSERT_GT(tree.levelCount, 1u);
    const float phase = EvaluateHenyeyGreenstein(0.85f, cfg.anisotropy);

    const EpipolarRaymarchResult brute = RaymarchSliceBruteForce(samples, 90.0f, phase, cfg);
    const EpipolarRaymarchResult fast = RaymarchSliceWithSkipTree(samples, tree, 90.0f, phase, cfg);

    EXPECT_TRUE(IsFiniteVec3(brute.inScattering));
    EXPECT_TRUE(IsFiniteVec3(fast.inScattering));
    EXPECT_NEAR(fast.inScattering.x, brute.inScattering.x, 1.0e-4f);
    EXPECT_NEAR(fast.inScattering.y, brute.inScattering.y, 1.0e-4f);
    EXPECT_NEAR(fast.inScattering.z, brute.inScattering.z, 1.0e-4f);
    EXPECT_NEAR(fast.transmittance, brute.transmittance, 1.0e-5f);

    // Verify hierarchical skipping genuinely skips large uniform runs.
    EXPECT_GT(fast.stats.spansSkippedLit, 0u);
    EXPECT_GT(fast.stats.spansSkippedShadowed, 0u);
    EXPECT_GT(fast.stats.samplesSkipped, 40u);
    EXPECT_LT(fast.stats.leafEvaluations, brute.stats.leafEvaluations);
}

TEST(EpipolarLightShaftsTests, UniformSliceSkipsEntireRangeInOneStep)
{
    const EpipolarLightShaftConfig cfg = MakeDefaultConfig(32, 256);
    const float phase = EvaluateHenyeyGreenstein(0.95f, cfg.anisotropy);

    std::vector<EpipolarSliceSampleInput> allLit(256, EpipolarSliceSampleInput{0.3f, 0.9f});
    const MinMaxShadowTree litTree = BuildMinMaxShadowTree(allLit);
    const EpipolarRaymarchResult litFast = RaymarchSliceWithSkipTree(allLit, litTree, 100.0f, phase, cfg);
    const EpipolarRaymarchResult litBrute = RaymarchSliceBruteForce(allLit, 100.0f, phase, cfg);
    EXPECT_EQ(litFast.stats.nodesVisited, 1u);
    EXPECT_EQ(litFast.stats.leafEvaluations, 0u);
    EXPECT_EQ(litFast.stats.spansSkippedLit, 1u);
    EXPECT_NEAR(litFast.inScattering.x, litBrute.inScattering.x, 1.0e-4f);

    std::vector<EpipolarSliceSampleInput> allShadowed(256, EpipolarSliceSampleInput{0.8f, 0.2f});
    const MinMaxShadowTree shadowTree = BuildMinMaxShadowTree(allShadowed);
    const EpipolarRaymarchResult shadowFast = RaymarchSliceWithSkipTree(allShadowed, shadowTree, 100.0f, phase, cfg);
    EXPECT_EQ(shadowFast.stats.nodesVisited, 1u);
    EXPECT_EQ(shadowFast.stats.leafEvaluations, 0u);
    EXPECT_EQ(shadowFast.stats.spansSkippedShadowed, 1u);
    EXPECT_FLOAT_EQ(shadowFast.inScattering.x, 0.0f);
    EXPECT_FLOAT_EQ(shadowFast.inScattering.y, 0.0f);
    EXPECT_FLOAT_EQ(shadowFast.inScattering.z, 0.0f);
}

TEST(EpipolarLightShaftsTests, DepthAwareBilateralUpsamplePreventsEdgeBleed)
{
    const EpipolarLightShaftConfig cfg = MakeDefaultConfig(64, 32);
    EpipolarLightProjection proj{};
    proj.lightUv = Mathematics::Vector2(0.5f, 0.5f);
    proj.lightInFront = true;
    proj.lightOnScreen = true;
    proj.behindSign = 1.0f;
    proj.valid = true;

    const std::vector<EpipolarSlice> slices = BuildEpipolarSlices(proj, cfg);
    const uint32_t samplesPerSlice = 32;
    std::vector<EpipolarSampleResult> epipolarSamples(slices.size() * samplesPerSlice);

    // Split left/right across UV x = 0.5: foreground occluder (depth 5, dark) on left,
    // background sunlit fog (depth 80, bright) on right.
    for (size_t s = 0; s < slices.size(); ++s)
    {
        for (uint32_t t = 0; t < samplesPerSlice; ++t)
        {
            const float f = static_cast<float>(t) / static_cast<float>(samplesPerSlice - 1);
            const Mathematics::Vector2 sampleUv = slices[s].startUv + (slices[s].endUv - slices[s].startUv) * f;
            EpipolarSampleResult res{};
            res.valid = true;
            if (sampleUv.x < 0.5f)
            {
                res.sceneDepth = 5.0f;
                res.inScattering = Mathematics::Vector3(0.05f, 0.05f, 0.05f);
            }
            else
            {
                res.sceneDepth = 80.0f;
                res.inScattering = Mathematics::Vector3(3.0f, 2.5f, 2.0f);
            }
            epipolarSamples[s * samplesPerSlice + t] = res;
        }
    }

    // Query a foreground pixel right next to the depth discontinuity at x = 0.495.
    const Mathematics::Vector3 fg = UpsampleEpipolarPixel(
        Mathematics::Vector2(0.495f, 0.5f), 5.0f, proj, slices, samplesPerSlice, epipolarSamples, cfg);
    EXPECT_TRUE(IsFiniteVec3(fg));
    EXPECT_LT(fg.x, 0.2f);

    // Query a background pixel right next to the depth discontinuity at x = 0.505.
    const Mathematics::Vector3 bg = UpsampleEpipolarPixel(
        Mathematics::Vector2(0.505f, 0.5f), 80.0f, proj, slices, samplesPerSlice, epipolarSamples, cfg);
    EXPECT_TRUE(IsFiniteVec3(bg));
    EXPECT_GT(bg.x, 2.5f);

    // Verify full-screen upsample buffer dimensions and zero NaN/Inf.
    std::vector<float> depthBuffer(16 * 16);
    for (uint32_t y = 0; y < 16; ++y)
    {
        for (uint32_t x = 0; x < 16; ++x)
            depthBuffer[y * 16 + x] = (x < 8) ? 5.0f : 80.0f;
    }
    const EpipolarScreenBuffer screen = UpsampleEpipolarToScreen(
        16, 16, depthBuffer, proj, slices, samplesPerSlice, epipolarSamples, cfg);
    ASSERT_EQ(screen.pixels.size(), 256u);
    for (const auto& px : screen.pixels)
        EXPECT_TRUE(IsFiniteVec3(px));
}

TEST(EpipolarLightShaftsTests, DegenerateInputsNeverProduceNaNOrInf)
{
    EpipolarLightShaftConfig cfg = MakeDefaultConfig(32, 32);
    cfg.anisotropy = 5.0f; // clamped safely
    cfg.extinction = std::numeric_limits<float>::quiet_NaN();
    cfg.lightIntensity = std::numeric_limits<float>::infinity();

    const EpipolarLightShaftConfig safe = SanitizeConfig(cfg);
    EXPECT_TRUE(std::isfinite(safe.extinction));
    EXPECT_TRUE(std::isfinite(safe.lightIntensity));
    EXPECT_LE(safe.anisotropy, 0.95f);

    const float phase = EvaluateHenyeyGreenstein(1.0f, 0.99f);
    EXPECT_TRUE(std::isfinite(phase));
    EXPECT_GT(phase, 0.0f);

    std::vector<EpipolarSliceSampleInput> badSamples = {
        {std::numeric_limits<float>::quiet_NaN(), 0.5f},
        {0.5f, std::numeric_limits<float>::infinity()},
        {0.2f, 0.8f},
    };
    const MinMaxShadowTree tree = BuildMinMaxShadowTree(badSamples);
    const EpipolarRaymarchResult res = RaymarchSliceWithSkipTree(badSamples, tree, 50.0f, phase, safe);
    EXPECT_TRUE(IsFiniteVec3(res.inScattering));
    EXPECT_TRUE(std::isfinite(res.transmittance));
}

TEST(EpipolarLightShaftsTests, RuntimeBuildsFrameParamsAndDispatchGroups)
{
    EpipolarLightShaftsRuntime runtime;
    EXPECT_STREQ(EpipolarLightShaftsRuntime::GetShaderPackageName(), "epipolar_light_shafts");

    EpipolarLightShaftConfig cfg = MakeDefaultConfig(130, 50);
    cfg.screenWidth = 1280u;
    cfg.screenHeight = 720u;
    cfg.lightDirection = Mathematics::Vector3(0.0f, 0.2f, 1.0f);
    cfg.lightIntensity = 3.0f;

    const Mathematics::Matrix4x4 view = Mathematics::Matrix4x4::LookAt(
        Mathematics::Vector3(0.0f, 2.0f, 0.0f),
        Mathematics::Vector3(0.0f, 2.0f, 10.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 projMat = Mathematics::Matrix4x4::PerspectiveReverseZ(1.0f, 16.0f / 9.0f, 0.1f, 500.0f);
    const Mathematics::Matrix4x4 vp(projMat.GetGLM() * view.GetGLM());

    const EpipolarFrameParams frame = runtime.BuildFrameParams(cfg, vp, Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    EXPECT_TRUE(frame.active);
    EXPECT_TRUE(std::isfinite(frame.phaseValue));
    EXPECT_EQ(frame.treeLevelCount, 7u);      // NextPow2(50) = 64 -> levels 64,32,16,8,4,2,1
    EXPECT_EQ(frame.totalPyramidNodes, 127u); // 2 * 64 - 1
    EXPECT_EQ(frame.gpuParams.dims[0], 130u);
    EXPECT_EQ(frame.gpuParams.dims[1], 50u);
    EXPECT_EQ(frame.gpuParams.dims[2], 1280u);
    EXPECT_EQ(frame.gpuParams.dims[3], 720u);
    EXPECT_FLOAT_EQ(frame.gpuParams.lightColorInt.w, 3.0f);
    EXPECT_EQ(frame.gpuParams.dispatch[2], 7u);
    EXPECT_EQ(frame.gpuParams.dispatch[3], 1u);

    const EpipolarDispatchGroups sliceGroups =
        EpipolarLightShaftsRuntime::ComputeDispatchGroups(cfg, EpipolarDispatchStage::BuildSlices);
    EXPECT_EQ(sliceGroups.x, 3u); // ceil(130 / 64)
    EXPECT_EQ(sliceGroups.y, 1u);

    const EpipolarDispatchGroups reduceGroups =
        EpipolarLightShaftsRuntime::ComputeDispatchGroups(cfg, EpipolarDispatchStage::ReducePyramidLevel, 32u);
    EXPECT_EQ(reduceGroups.x, 1u);
    EXPECT_EQ(reduceGroups.y, 130u);

    const EpipolarDispatchGroups upsampleGroups =
        EpipolarLightShaftsRuntime::ComputeDispatchGroups(cfg, EpipolarDispatchStage::BilateralUpsample);
    EXPECT_EQ(upsampleGroups.x, 20u); // 1280 / 64
    EXPECT_EQ(upsampleGroups.y, 720u);
}
