#include <gtest/gtest.h>

#include "GlslShim.h"

#include <cmath>
#include <vector>

namespace GameEngine::GlslShim::ComicOutline
{
#include "ComicOutlineExtracted.h"
} // namespace GameEngine::GlslShim::ComicOutline

namespace
{
using GameEngine::GlslShim::vec3;
using namespace GameEngine::GlslShim::ComicOutline;
} // namespace

TEST(ComicOutlineShaderTests, WorldSpaceNoiseIsInvariantAcrossFloatingOriginSectors)
{
    const vec3 originA(0.0f, 0.0f, 0.0f);
    const vec3 posRelA(12.35f, 4.72f, -18.91f);

    const vec3 sectorDelta(1024.0f, 0.0f, -2048.0f);
    const vec3 originB = originA + sectorDelta;
    const vec3 posRelB = posRelA - sectorDelta;

    // Exact binary-fraction scale so sector division by 1024 is bit-exact in float32.
    const float nA = GE_ComicOctaveNoise3D(posRelA, originA, 2.0f, 0.01f);
    const float nB = GE_ComicOctaveNoise3D(posRelB, originB, 2.0f, 0.01f);
    EXPECT_NEAR(nA, nB, 1e-4f);

    // Distinct world coordinates produce distinct noise values.
    const float nOther = GE_ComicOctaveNoise3D(posRelA + vec3(1.7f, 0.4f, 0.9f), originA, 2.0f, 0.01f);
    EXPECT_GT(std::fabs(nA - nOther), 1e-3f);
}

TEST(ComicOutlineShaderTests, ThinLinesProduceCrispSubPixelCoverageAndWiderStrokesSwellSmoothly)
{
    const float hairline = GE_ComicThinEdgeCoverage(1.0f, 0.4f, 0.0f, 0.0f, 0.5f);
    EXPECT_GT(hairline, 0.25f);
    EXPECT_LT(hairline, 0.5f);

    const float hairlineOutside = GE_ComicThinEdgeCoverage(1.0f, 0.4f, 1.0f, 0.0f, 0.5f);
    EXPECT_FLOAT_EQ(hairlineOutside, 0.0f);

    const float wideCenter = GE_ComicThinEdgeCoverage(1.0f, 3.0f, 0.0f, 0.0f, 0.5f);
    const float wideInner = GE_ComicThinEdgeCoverage(1.0f, 3.0f, 1.0f, 0.0f, 0.5f);
    const float wideOuter = GE_ComicThinEdgeCoverage(1.0f, 3.0f, 1.75f, 0.0f, 0.5f);
    const float wideFar = GE_ComicThinEdgeCoverage(1.0f, 3.0f, 3.0f, 0.0f, 0.5f);
    EXPECT_FLOAT_EQ(wideCenter, 1.0f);
    EXPECT_GT(wideInner, 0.9f);
    EXPECT_GT(wideOuter, 0.05f);
    EXPECT_LT(wideOuter, 0.9f);
    EXPECT_FLOAT_EQ(wideFar, 0.0f);
}

TEST(ComicOutlineShaderTests, VariableStrokeWidthRespondsToSilhouettePressureShadowAndDistance)
{
    const float litCrease = GE_ComicStrokeWidth(0.5f, 3.5f, 0.6f, 0.0f, 0.8f, 0.35f, 1.0f, 0.2f, 1.0f, 1.0f);
    const float shadowSilhouette = GE_ComicStrokeWidth(0.5f, 3.5f, 0.6f, 1.0f, 0.8f, 0.35f, 0.1f, 0.85f, 1.0f, 1.0f);
    const float farSilhouette = GE_ComicStrokeWidth(0.5f, 3.5f, 0.6f, 1.0f, 0.8f, 0.35f, 0.1f, 0.85f, 0.0f, 1.0f);
    const float farNoThinning = GE_ComicStrokeWidth(0.5f, 3.5f, 0.6f, 1.0f, 0.8f, 0.35f, 0.1f, 0.85f, 0.0f, 0.0f);

    EXPECT_GT(shadowSilhouette, litCrease + 1.0f);
    EXPECT_LT(farSilhouette, shadowSilhouette);
    EXPECT_FLOAT_EQ(farNoThinning, shadowSilhouette);
    EXPECT_GE(litCrease, 0.5f);
    EXPECT_LE(shadowSilhouette, 3.5f);
}

TEST(ComicOutlineShaderTests, DistanceOpacityScharrLightnessLayersAndHdrPaperGrainWorkIndependently)
{
    // Distance opacity fade is disabled by default and honors MinOpacity when enabled.
    EXPECT_FLOAT_EQ(GE_ComicDistanceOpacity(500.0f, 45.0f, 180.0f, 0, 0.0f), 1.0f);
    EXPECT_FLOAT_EQ(GE_ComicDistanceOpacity(10.0f, 45.0f, 180.0f, 1, 0.25f), 1.0f);
    EXPECT_NEAR(GE_ComicDistanceOpacity(500.0f, 45.0f, 180.0f, 1, 0.25f), 0.25f, 1.0e-5f);

    // Scharr smoothing monotonically boosts diagonal edge continuity without exceeding 1.0.
    EXPECT_FLOAT_EQ(GE_ComicScharrSmooth(0.2f, 0.8f, 0.0f), 0.2f);
    EXPECT_NEAR(GE_ComicScharrSmooth(0.2f, 0.8f, 0.5f), 0.5f, 1.0e-5f);
    EXPECT_FLOAT_EQ(GE_ComicScharrSmooth(0.2f, 0.8f, 1.0f), 0.8f);

    // Display lightness compresses HDR highlights cleanly instead of clipping hard at 1.0.
    const float hdrMid = GE_ComicDisplayLightness(1.0f, 1.0f, 1);
    const float hdrBright = GE_ComicDisplayLightness(10.0f, 1.0f, 1);
    EXPECT_GT(hdrMid, 0.5f);
    EXPECT_LT(hdrMid, 0.9f);
    EXPECT_GT(hdrBright, hdrMid);
    EXPECT_LT(hdrBright, 1.0f);

    // Layer mask intersection rules.
    EXPECT_TRUE(GE_ComicLayerAllowed(0x1u, 0xFFFFFFFFu));
    EXPECT_TRUE(GE_ComicLayerAllowed(0x4u, 0x6u));
    EXPECT_FALSE(GE_ComicLayerAllowed(0x1u, 0x6u));
    EXPECT_FALSE(GE_ComicLayerAllowed(0x0u, 0xFFFFFFFFu));

    // HDR paper grain does not clamp highlights above 1.0.
    const vec3 hdrRgb(4.0f, 3.0f, 2.0f);
    const vec3 gHdr = GE_ComicPaperGrainHDR(hdrRgb, 12.0f, 34.0f, 0.5f, 1.0f);
    EXPECT_GT(gHdr.x, 3.5f);
    EXPECT_GT(gHdr.y, 2.5f);
    EXPECT_GT(gHdr.z, 1.5f);
}

TEST(ComicOutlineShaderTests, ConfigurableGapsBreakUpStrokesAndRespectSilhouettePriority)
{
    EXPECT_FLOAT_EQ(GE_ComicGapMask(0.0f, 0.2f, 0.65f, 0.65f, 0.0f, 0.7f, 0.0f, 0.0f, 0.0f, 0.0f), 1.0f);
    EXPECT_FLOAT_EQ(GE_ComicGapMask(0.0f, 0.2f, 0.65f, 0.65f, 1.0f, 0.7f, 0.0f, 0.0f, 0.0f, 0.0f), 1.0f);

    float creaseSum = 0.0f;
    float silSum = 0.0f;
    int zeroCount = 0;
    int highCount = 0;
    const vec3 origin(0.0f, 0.0f, 0.0f);
    constexpr int kSamples = 64;
    for (int i = 0; i < kSamples; ++i)
    {
        const vec3 p(static_cast<float>(i) * 0.43f, 0.15f, static_cast<float>(i) * 0.27f);
        const vec3 wp = GE_ComicWarpPosition(p, origin, 2.0f, 0.65f, 0.01f);
        const float dash = GE_ComicOctaveNoise3D(wp, origin, 2.0f, 0.01f);
        const float tooth = GE_ComicOctaveNoise3D(wp + vec3(3.17f, 7.31f, 1.93f), origin, 5.2f, 0.01f);
        const float cluster = GE_ComicOctaveNoise3D(p + vec3(23.7f, 5.3f, 13.9f), origin, 0.46f, 0.01f);
        const float widthN = GE_ComicOctaveNoise3D(wp + vec3(17.9f, 29.3f, 8.7f), origin, 1.02f, 0.01f);
        const float crease = GE_ComicGapMask(0.65f, 0.12f, 0.65f, 0.65f, 0.0f, 0.8f, dash, tooth, cluster, widthN);
        const float sil = GE_ComicGapMask(0.65f, 0.12f, 0.65f, 0.65f, 1.0f, 0.8f, dash, tooth, cluster, widthN);
        creaseSum += crease;
        silSum += sil;
        if (crease <= 0.001f)
            ++zeroCount;
        if (crease >= 0.9f)
            ++highCount;
    }

    EXPECT_GT(zeroCount, 0);
    EXPECT_GT(highCount, 0);
    EXPECT_GT(silSum / static_cast<float>(kSamples), creaseSum / static_cast<float>(kSamples));
}

TEST(ComicOutlineShaderTests, GapSpacingAndWidthRandomnessProduceNonUniformGapsAndStayWorldAnchored)
{
    const vec3 originA(0.0f, 0.0f, 0.0f);
    const vec3 posRelA(12.35f, 4.72f, -18.91f);
    const vec3 sectorDelta(1024.0f, 0.0f, -2048.0f);
    const vec3 originB = originA + sectorDelta;
    const vec3 posRelB = posRelA - sectorDelta;
    const vec3 edgeDir(1.0f, 0.0f, 0.0f);

    const vec3 warpedA = GE_ComicWarpPosition(posRelA, originA, 2.0f, 0.75f, 0.01f);
    const vec3 warpedB = GE_ComicWarpPosition(posRelB, originB, 2.0f, 0.75f, 0.01f);
    EXPECT_NEAR((warpedA + originA).x, (warpedB + originB).x, 1e-3f);
    EXPECT_NEAR((warpedA + originA).y, (warpedB + originB).y, 1e-3f);
    EXPECT_NEAR((warpedA + originA).z, (warpedB + originB).z, 1e-3f);

    // Float32 rounding at +/-2048 m sector offsets (~2.4e-4 m) scales gently along the soft transition ramp.
    const float patA = GE_ComicPatternGapMask(posRelA, originA, edgeDir, 2.0f, 0.01f,
                                              0.55f, 0.1f, 0.8f, 0.8f, 0.0f, 0.0f, 2, 237);
    const float patB = GE_ComicPatternGapMask(posRelB, originB, edgeDir, 2.0f, 0.01f,
                                              0.55f, 0.1f, 0.8f, 0.8f, 0.0f, 0.0f, 2, 237);
    EXPECT_NEAR(patA, patB, 5e-3f);

    // Measure ordered ink run lengths in StrokeDotGap (S G D G) with randomness off:
    // stroke runs must be distinctly longer than dot runs.
    auto collectRuns = [&](int patternMode, int customCode, float spacingRand, float widthRand,
                           float startX, float endX, float stepX)
    {
        struct Run { bool isInk; float start; float end; };
        std::vector<Run> runs;
        bool inInk = false;
        float runStart = startX;
        bool first = true;
        for (float x = startX; x <= endX; x += stepX)
        {
            const float m = GE_ComicPatternGapMask(vec3(x, 2.1f, 3.7f), originA, edgeDir, 1.0f, 0.005f,
                                                   0.5f, 0.02f, spacingRand, widthRand, 0.0f, 0.0f,
                                                   patternMode, customCode);
            const bool ink = m > 0.5f;
            if (first)
            {
                inInk = ink;
                runStart = x;
                first = false;
            }
            else if (ink != inInk)
            {
                runs.push_back({inInk, runStart, x});
                inInk = ink;
                runStart = x;
            }
        }
        return runs;
    };

    const auto uniformRuns = collectRuns(2, 237, 0.0f, 0.0f, 0.0f, 12.0f, 0.01f);
    std::vector<float> uniformInkLengths;
    for (size_t i = 1; i + 1 < uniformRuns.size(); ++i)
    {
        if (uniformRuns[i].isInk)
            uniformInkLengths.push_back(uniformRuns[i].end - uniformRuns[i].start);
    }
    ASSERT_GE(uniformInkLengths.size(), 6u);
    float maxInk = 0.0f;
    float minInk = 1e9f;
    for (float len : uniformInkLengths)
    {
        maxInk = std::max(maxInk, len);
        minInk = std::min(minInk, len);
    }
    EXPECT_GT(maxInk, minInk * 2.0f);

    // Random spacing & width in StrokeGap (S G) must yield non-uniform gap widths and spacings.
    const auto randomRuns = collectRuns(1, 13, 0.85f, 0.85f, 0.0f, 24.0f, 0.01f);
    std::vector<float> gapWidths;
    std::vector<float> gapCenters;
    for (size_t i = 1; i + 1 < randomRuns.size(); ++i)
    {
        if (!randomRuns[i].isInk)
        {
            gapWidths.push_back(randomRuns[i].end - randomRuns[i].start);
            gapCenters.push_back(0.5f * (randomRuns[i].start + randomRuns[i].end));
        }
    }
    ASSERT_GE(gapWidths.size(), 8u);
    float minGapW = 1e9f;
    float maxGapW = 0.0f;
    for (float w : gapWidths)
    {
        minGapW = std::min(minGapW, w);
        maxGapW = std::max(maxGapW, w);
    }
    EXPECT_GT(maxGapW, minGapW * 1.4f);

    float minSpacing = 1e9f;
    float maxSpacing = 0.0f;
    for (size_t i = 1; i < gapCenters.size(); ++i)
    {
        const float d = gapCenters[i] - gapCenters[i - 1];
        minSpacing = std::min(minSpacing, d);
        maxSpacing = std::max(maxSpacing, d);
    }
    EXPECT_GT(maxSpacing, minSpacing * 1.35f);

    // Custom sequence G S G D (183u) must match preset GapStrokeDot (3).
    const float presetVal = GE_ComicPatternGapMask(vec3(4.25f, 1.3f, 2.7f), originA, edgeDir, 1.0f, 0.005f,
                                                   0.5f, 0.05f, 0.0f, 0.0f, 0.0f, 0.0f, 3, 237);
    const float customVal = GE_ComicPatternGapMask(vec3(4.25f, 1.3f, 2.7f), originA, edgeDir, 1.0f, 0.005f,
                                                   0.5f, 0.05f, 0.0f, 0.0f, 0.0f, 0.0f, 5, 183);
    EXPECT_FLOAT_EQ(presetVal, customVal);
}

TEST(ComicOutlineShaderTests, InkBlendSupportsAlphaAndMultiplyModes)
{
    const vec3 scene(0.8f, 0.6f, 0.4f);
    const vec3 ink(0.2f, 0.1f, 0.3f);

    const vec3 alphaOut = GE_ComicInkBlend(scene, ink, 0.5f, 0);
    EXPECT_NEAR(alphaOut.x, 0.5f, 1e-5f);
    EXPECT_NEAR(alphaOut.y, 0.35f, 1e-5f);
    EXPECT_NEAR(alphaOut.z, 0.35f, 1e-5f);

    const vec3 mulOut = GE_ComicInkBlend(scene, ink, 1.0f, 1);
    EXPECT_NEAR(mulOut.x, 0.16f, 1e-5f);
    EXPECT_NEAR(mulOut.y, 0.06f, 1e-5f);
    EXPECT_NEAR(mulOut.z, 0.12f, 1e-5f);
}

TEST(ComicOutlineShaderTests, TriplanarHatchingAndPencilToothStayWorldAnchoredAndFeatherAcrossShadows)
{
    const vec3 originA(0.0f, 0.0f, 0.0f);
    const vec3 sectorDelta(1024.0f, 0.0f, -2048.0f);
    const vec3 originB = originA + sectorDelta;
    const vec3 posRelA(6.4f, 2.3f, -5.1f);
    const vec3 posRelB = posRelA - sectorDelta;
    const vec3 normal(0.0f, 0.0f, 1.0f);

    // Bright sunlit region stays free of hatching.
    EXPECT_FLOAT_EQ(GE_ComicTriplanarHatch(posRelA, originA, normal, 0.005f, 0.92f,
                                           10.0f, 0.64f, 0.28f, 36.0f, 0.62f, 0.35f, 0.0f), 0.0f);

    // Average density must grow monotonically from lit -> midtone shadow -> deep core shadow.
    float midSum = 0.0f;
    float deepSum = 0.0f;
    for (int i = 0; i < 64; ++i)
    {
        const vec3 p(static_cast<float>(i) * 0.073f, static_cast<float>(i) * 0.041f, 0.0f);
        midSum += GE_ComicTriplanarHatch(p, originA, normal, 0.005f, 0.45f,
                                         10.0f, 0.64f, 0.28f, 36.0f, 0.55f, 0.30f, 0.0f);
        deepSum += GE_ComicTriplanarHatch(p, originA, normal, 0.005f, 0.08f,
                                          10.0f, 0.64f, 0.28f, 36.0f, 0.55f, 0.30f, 0.0f);
    }
    EXPECT_GT(midSum, 0.5f);
    EXPECT_GT(deepSum, midSum * 1.4f);

    // Floating-origin invariance across sector rebase (allowing small float32 rounding at +/-2048 m).
    const float hA = GE_ComicTriplanarHatch(posRelA, originA, normal, 0.005f, 0.25f,
                                            8.0f, 0.64f, 0.28f, 36.0f, 0.55f, 0.30f, 0.0f);
    const float hB = GE_ComicTriplanarHatch(posRelB, originB, normal, 0.005f, 0.25f,
                                            8.0f, 0.64f, 0.28f, 36.0f, 0.55f, 0.30f, 0.0f);
    EXPECT_NEAR(hA, hB, 5e-2f);

    // Pencil tooth and paper grain are strict identity when disabled and active when enabled.
    EXPECT_FLOAT_EQ(GE_ComicPencilTooth(posRelA, originA, 1.5f, 0.005f, 0.0f, 0.8f, 1.0f), 1.0f);
    float toothMin = 1.0f;
    for (int i = 0; i < 32; ++i)
    {
        const vec3 p(static_cast<float>(i) * 0.19f, 1.2f, 0.5f);
        toothMin = std::min(toothMin, GE_ComicPencilTooth(p, originA, 1.5f, 0.005f, 0.85f, 0.9f, 0.0f));
    }
    EXPECT_LT(toothMin, 0.7f);

    const vec3 baseRgb(0.5f, 0.6f, 0.7f);
    const vec3 grainOff = GE_ComicPaperGrain(baseRgb, 123.0f, 456.0f, 0.0f);
    EXPECT_FLOAT_EQ(grainOff.x, baseRgb.x);
    EXPECT_FLOAT_EQ(grainOff.y, baseRgb.y);
    EXPECT_FLOAT_EQ(grainOff.z, baseRgb.z);
    float maxPaperDelta = 0.0f;
    for (int i = 0; i < 32; ++i)
    {
        const vec3 g = GE_ComicPaperGrain(baseRgb, static_cast<float>(i) * 7.3f, static_cast<float>(i) * 5.1f, 0.6f);
        maxPaperDelta = std::max(maxPaperDelta, std::fabs(g.x - baseRgb.x));
    }
    EXPECT_GT(maxPaperDelta, 1e-3f);
}

TEST(ComicOutlineShaderTests, GrazingAngleDepthScaleSuppressesShallowAnglesOnly)
{
    EXPECT_FLOAT_EQ(GE_ComicGrazingDepthScale(1.0f), 1.0f);
    EXPECT_GT(GE_ComicGrazingDepthScale(0.05f), 3.5f);
    EXPECT_LT(GE_ComicGrazingDepthScale(0.9f), 1.05f);
}

TEST(ComicOutlineShaderTests, ObjectIdEdgeIsSingleSidedForegroundAndHandlesContactSeams)
{
    EXPECT_FLOAT_EQ(GE_ComicObjectIdEdge(5u, 5u, 10.0f, 10.0f, 1.0f), 0.0f);
    EXPECT_FLOAT_EQ(GE_ComicObjectIdEdge(5u, 2u, 10.0f, 15.0f, 0.8f), 0.8f);
    EXPECT_FLOAT_EQ(GE_ComicObjectIdEdge(2u, 5u, 15.0f, 10.0f, 0.8f), 0.0f);
    EXPECT_FLOAT_EQ(GE_ComicObjectIdEdge(5u, 0u, 10.0f, 10.0f, 1.0f), 1.0f);
    EXPECT_FLOAT_EQ(GE_ComicObjectIdEdge(0u, 5u, 10.0f, 10.0f, 1.0f), 0.0f);

    const float sideA = GE_ComicObjectIdEdge(5u, 3u, 10.0f, 10.0f, 1.0f);
    const float sideB = GE_ComicObjectIdEdge(3u, 5u, 10.0f, 10.0f, 1.0f);
    EXPECT_FLOAT_EQ(sideA, 1.0f);
    EXPECT_FLOAT_EQ(sideB, 0.0f);
    EXPECT_FLOAT_EQ(GE_ComicObjectIdEdge(5u, 0u, 10.0f, 15.0f, 0.0f), 0.0f);
}

TEST(ComicOutlineShaderTests, CreaseEdgePreservesConcaveValleysAndAttenuatesGentleConvexity)
{
    const float convex = GE_ComicCreaseEdge(0.28f, -0.15f, 1.0f);
    const float neutral = GE_ComicCreaseEdge(0.28f, 0.0f, 1.0f);
    const float concave = GE_ComicCreaseEdge(0.28f, 0.15f, 1.0f);
    EXPECT_LT(convex, neutral);
    EXPECT_GT(concave, neutral);
}

TEST(ComicOutlineShaderTests, ChromaEdgeDetectsMaterialBoundariesAndIgnoresCastShadows)
{
    const vec3 litGrass(0.32f, 0.56f, 0.18f);
    const vec3 shadowedGrass(litGrass.x * 0.35f, litGrass.y * 0.35f, litGrass.z * 0.35f);
    EXPECT_LT(GE_ComicChromaEdge(litGrass, shadowedGrass, 0.75f), 0.05f);

    const vec3 pinkPatch(0.75f, 0.38f, 0.56f);
    const vec3 whiteSnow(0.85f, 0.88f, 0.90f);
    const vec3 blueIce(0.22f, 0.36f, 0.72f);
    const vec3 warmSand(0.78f, 0.68f, 0.42f);
    EXPECT_GT(GE_ComicChromaEdge(litGrass, pinkPatch, 1.0f), 0.7f);
    EXPECT_GT(GE_ComicChromaEdge(whiteSnow, blueIce, 1.0f), 0.7f);
    EXPECT_GT(GE_ComicChromaEdge(litGrass, warmSand, 1.0f), 0.7f);
}

TEST(ComicOutlineShaderTests, ResolveInkColorTintsFromSurfaceAndShiftsTowardDistanceColor)
{
    const vec3 baseInk(0.015f, 0.018f, 0.024f);
    const vec3 distColor(0.35f, 0.43f, 0.47f);
    const vec3 snow(0.85f, 0.88f, 0.95f);
    const vec3 grass(0.25f, 0.68f, 0.18f);
    const vec3 cliff(0.72f, 0.52f, 0.36f);

    const vec3 untouched = GE_ComicResolveInkColor(baseInk, grass, 0.0f, distColor, 0.0f, 1.0f);
    EXPECT_FLOAT_EQ(untouched.x, baseInk.x);
    EXPECT_FLOAT_EQ(untouched.y, baseInk.y);
    EXPECT_FLOAT_EQ(untouched.z, baseInk.z);

    const vec3 snowInk = GE_ComicResolveInkColor(baseInk, snow, 1.0f, distColor, 0.0f, 1.0f);
    const vec3 grassInk = GE_ComicResolveInkColor(baseInk, grass, 1.0f, distColor, 0.0f, 1.0f);
    const vec3 cliffInk = GE_ComicResolveInkColor(baseInk, cliff, 1.0f, distColor, 0.0f, 1.0f);
    EXPECT_GT(snowInk.z, snowInk.x);
    EXPECT_GT(grassInk.y, grassInk.x);
    EXPECT_GT(cliffInk.x, cliffInk.z);

    const vec3 farInk = GE_ComicResolveInkColor(baseInk, grass, 1.0f, distColor, 1.0f, 0.0f);
    EXPECT_FLOAT_EQ(farInk.x, distColor.x);
    EXPECT_FLOAT_EQ(farInk.y, distColor.y);
    EXPECT_FLOAT_EQ(farInk.z, distColor.z);
}

TEST(ComicOutlineShaderTests, HatchSlopeMaskSuppressesFlatGroundWhilePreservingCliffsAndUndersides)
{
    EXPECT_FLOAT_EQ(GE_ComicHatchSlopeMask(0.95f, 0.0f), 1.0f);
    EXPECT_FLOAT_EQ(GE_ComicHatchSlopeMask(0.1f, 0.0f), 1.0f);
    EXPECT_FLOAT_EQ(GE_ComicHatchSlopeMask(-0.5f, 0.0f), 1.0f);

    EXPECT_FLOAT_EQ(GE_ComicHatchSlopeMask(0.95f, 0.75f), 0.0f);
    EXPECT_FLOAT_EQ(GE_ComicHatchSlopeMask(0.1f, 0.75f), 1.0f);
    EXPECT_FLOAT_EQ(GE_ComicHatchSlopeMask(-0.5f, 0.75f), 1.0f);
}

TEST(ComicOutlineShaderTests, CrispOnePixelLineHasZeroNeighborHalo)
{
    EXPECT_FLOAT_EQ(GE_ComicThinEdgeCoverage(1.0f, 1.0f, 0.0f, 0.0f, 0.5f), 1.0f);
    EXPECT_FLOAT_EQ(GE_ComicThinEdgeCoverage(1.0f, 1.0f, 1.0f, 0.0f, 0.5f), 0.0f);
}
