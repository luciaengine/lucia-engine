#include "Engine/Rendering/RadianceCascades.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <limits>
#include <string>

namespace GameEngine::Engine::Renderer
{
namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kFourPi = 12.56637061435917295385f;

bool IsFiniteVec3(const Mathematics::Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool IsFiniteVec2(const Mathematics::Vector2& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y);
}

} // namespace

TEST(RadianceCascadesTests, ConfigValidationRejectsInvalidInputs)
{
    RadianceCascadesConfig cfg{};
    std::string error;
    EXPECT_TRUE(ValidateRadianceCascadesConfig(cfg, &error)) << error;

    RadianceCascadesConfig badCount = cfg;
    badCount.CascadeCount = 0u;
    EXPECT_FALSE(ValidateRadianceCascadesConfig(badCount, &error));

    badCount.CascadeCount = kRadianceCascadesMaxLevels + 1u;
    EXPECT_FALSE(ValidateRadianceCascadesConfig(badCount, &error));

    RadianceCascadesConfig badSquare = cfg;
    badSquare.BaseRayCount = 6u;
    EXPECT_FALSE(ValidateRadianceCascadesConfig(badSquare, &error));

    RadianceCascadesConfig badBranch = cfg;
    badBranch.IntervalBranching = 1.0f;
    EXPECT_FALSE(ValidateRadianceCascadesConfig(badBranch, &error));

    RadianceCascadesConfig badOverlap = cfg;
    badOverlap.OverlapFraction = -0.1f;
    EXPECT_FALSE(ValidateRadianceCascadesConfig(badOverlap, &error));

    RadianceCascadesConfig nanSpacing = cfg;
    nanSpacing.BaseProbeSpacing = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(ValidateRadianceCascadesConfig(nanSpacing, &error));

    RadianceCascadesConfig cfg3D = cfg;
    cfg3D.Dimension = RadianceCascadeDimension::Dim3D;
    cfg3D.BaseRayCount = 8u;
    cfg3D.GridDepth = 16u;
    EXPECT_TRUE(ValidateRadianceCascadesConfig(cfg3D, &error)) << error;

    cfg3D.GridDepth = 0u;
    EXPECT_FALSE(ValidateRadianceCascadesConfig(cfg3D, &error));
}

TEST(RadianceCascadesTests, GeometricIntervalScheduleZeroGapsAndExactGrowth)
{
    RadianceCascadesConfig cfg{};
    cfg.Dimension = RadianceCascadeDimension::Dim2D;
    cfg.CascadeCount = 5u;
    cfg.BaseIntervalLength = 1.5f;
    cfg.IntervalBranching = 4.0f;
    cfg.OverlapFraction = 0.0f;

    const auto schedule = BuildCascadeSchedule(cfg);
    ASSERT_EQ(schedule.size(), 5u);
    EXPECT_FLOAT_EQ(schedule[0].TStart, 0.0f);

    for (size_t c = 0u; c < schedule.size(); ++c)
    {
        const float expectedLength = cfg.BaseIntervalLength * std::pow(cfg.IntervalBranching, static_cast<float>(c));
        const float actualLength = schedule[c].TEnd - schedule[c].TStart;
        EXPECT_NEAR(actualLength, expectedLength, 1e-4f);
        EXPECT_FLOAT_EQ(schedule[c].TraceTStart, schedule[c].TStart);
        EXPECT_FLOAT_EQ(schedule[c].TraceTEnd, schedule[c].TEnd);

        if (c > 0u)
        {
            EXPECT_FLOAT_EQ(schedule[c].TStart, schedule[c - 1u].TEnd);
        }
    }

    const float expectedTotal =
        cfg.BaseIntervalLength * (std::pow(cfg.IntervalBranching, static_cast<float>(cfg.CascadeCount)) - 1.0f) /
        (cfg.IntervalBranching - 1.0f);
    EXPECT_NEAR(schedule.back().TEnd, expectedTotal, 1e-3f);

    // Conservative overlap must guarantee TraceTEnd[c] >= TraceTStart[c+1] with zero seam gaps.
    cfg.OverlapFraction = 0.1f;
    const auto overlapped = BuildCascadeSchedule(cfg);
    for (size_t c = 0u; c + 1u < overlapped.size(); ++c)
    {
        EXPECT_GT(overlapped[c].TraceTEnd, overlapped[c].TEnd);
        EXPECT_LT(overlapped[c + 1u].TraceTStart, overlapped[c + 1u].TStart);
        EXPECT_GE(overlapped[c].TraceTEnd, overlapped[c + 1u].TraceTStart);
        EXPECT_FLOAT_EQ(overlapped[c].TEnd, overlapped[c + 1u].TStart);
    }
}

TEST(RadianceCascadesTests, ProbeSpacingDoublesAndAngularResolutionScales2DAnd3D)
{
    RadianceCascadesConfig cfg2D{};
    cfg2D.Dimension = RadianceCascadeDimension::Dim2D;
    cfg2D.CascadeCount = 4u;
    cfg2D.GridWidth = 64u;
    cfg2D.GridHeight = 64u;
    cfg2D.BaseRayCount = 4u;
    cfg2D.BaseProbeSpacing = 2.0f;
    cfg2D.BaseIntervalLength = 3.0f;
    cfg2D.IntervalBranching = 4.0f;

    const auto sched2D = BuildCascadeSchedule(cfg2D);
    ASSERT_EQ(sched2D.size(), 4u);
    for (uint32_t c = 0u; c < 4u; ++c)
    {
        EXPECT_FLOAT_EQ(sched2D[c].ProbeSpacing, 2.0f * static_cast<float>(1u << c));
        EXPECT_EQ(sched2D[c].RayCount, 4u * (1u << (2u * c)));
        EXPECT_NEAR(sched2D[c].SolidAngle * static_cast<float>(sched2D[c].RayCount), kTwoPi, 1e-5f);
    }

    // Penumbra scaling invariance for b=4 in 2D: (TStart[c] + L0/(b-1)) * dTheta[c] is constant.
    const float shift = cfg2D.BaseIntervalLength / (cfg2D.IntervalBranching - 1.0f);
    const float refArc = (sched2D[0].TStart + shift) * sched2D[0].AngularStepRadians;
    for (uint32_t c = 1u; c < 4u; ++c)
    {
        const float arc = (sched2D[c].TStart + shift) * sched2D[c].AngularStepRadians;
        EXPECT_NEAR(arc, refArc, 1e-5f);
    }

    RadianceCascadesConfig cfg3D{};
    cfg3D.Dimension = RadianceCascadeDimension::Dim3D;
    cfg3D.CascadeCount = 3u;
    cfg3D.GridWidth = 16u;
    cfg3D.GridHeight = 16u;
    cfg3D.GridDepth = 16u;
    cfg3D.BaseRayCount = 8u;
    cfg3D.BaseProbeSpacing = 0.5f;
    cfg3D.BaseIntervalLength = 1.0f;
    cfg3D.IntervalBranching = 4.0f;

    const auto sched3D = BuildCascadeSchedule(cfg3D);
    ASSERT_EQ(sched3D.size(), 3u);
    for (uint32_t c = 0u; c < 3u; ++c)
    {
        EXPECT_FLOAT_EQ(sched3D[c].ProbeSpacing, 0.5f * static_cast<float>(1u << c));
        EXPECT_EQ(sched3D[c].RayCount, 8u * (1u << (3u * c)));
        EXPECT_NEAR(sched3D[c].SolidAngle * static_cast<float>(sched3D[c].RayCount), kFourPi, 1e-4f);
    }
}

TEST(RadianceCascadesTests, AngularDirectionNestingAndUnitLength)
{
    // 2D: each parent direction bisects its 4 child directions symmetrically.
    const uint32_t parentCount2D = 4u;
    const uint32_t childCount2D = 16u;
    for (uint32_t p = 0u; p < parentCount2D; ++p)
    {
        const Mathematics::Vector2 parentDir = ComputeProbeDirection2D(p, parentCount2D);
        ASSERT_TRUE(IsFiniteVec2(parentDir));
        EXPECT_NEAR(parentDir.Length(), 1.0f, 1e-5f);

        Mathematics::Vector2 childSum(0.0f, 0.0f);
        for (uint32_t k = 0u; k < 4u; ++k)
        {
            const Mathematics::Vector2 childDir = ComputeProbeDirection2D(p * 4u + k, childCount2D);
            ASSERT_TRUE(IsFiniteVec2(childDir));
            EXPECT_NEAR(childDir.Length(), 1.0f, 1e-5f);
            childSum = childSum + childDir;
        }
        const Mathematics::Vector2 childMeanDir = childSum.Normalize();
        EXPECT_NEAR(Mathematics::Vector2::Dot(parentDir, childMeanDir), 1.0f, 1e-5f);
    }

    // 3D: every parent cell decomposes into 8 equal-solid-angle child directions.
    const uint32_t parentCount3D = 8u;
    const uint32_t childCount3D = 64u;
    for (uint32_t p = 0u; p < parentCount3D; ++p)
    {
        const Mathematics::Vector3 parentDir = ComputeProbeDirection3D(p, parentCount3D, parentCount3D);
        ASSERT_TRUE(IsFiniteVec3(parentDir));
        EXPECT_NEAR(parentDir.Length(), 1.0f, 1e-5f);

        float cosThetaSum = 0.0f;
        for (uint32_t k = 0u; k < 8u; ++k)
        {
            const Mathematics::Vector3 childDir = ComputeProbeDirection3D(p * 8u + k, childCount3D, parentCount3D);
            ASSERT_TRUE(IsFiniteVec3(childDir));
            EXPECT_NEAR(childDir.Length(), 1.0f, 1e-5f);
            cosThetaSum += childDir.y;
            EXPECT_GT(Mathematics::Vector3::Dot(parentDir, childDir), 0.2f);
        }
        EXPECT_NEAR(cosThetaSum / 8.0f, parentDir.y, 1e-5f);
    }
}

TEST(RadianceCascadesTests, ConstantAtlasDimensionsPackAllCascades)
{
    uint32_t atlasW = 0u;
    uint32_t atlasH = 0u;
    ASSERT_TRUE(ComputeCascadeAtlasDimensions2D(1280u, 720u, 4u, 2.0f, atlasW, atlasH));
    EXPECT_GT(atlasW, 0u);
    EXPECT_GT(atlasH, 0u);

    for (uint32_t c = 0u; c < 4u; ++c)
    {
        const uint32_t raySide = 2u << c;
        EXPECT_EQ(atlasW % raySide, 0u);
        EXPECT_EQ(atlasH % raySide, 0u);
        const uint32_t probesX = atlasW / raySide;
        const uint32_t probesY = atlasH / raySide;
        EXPECT_EQ(probesX * raySide, atlasW);
        EXPECT_EQ(probesY * raySide, atlasH);
    }

    EXPECT_FALSE(ComputeCascadeAtlasDimensions2D(0u, 720u, 4u, 2.0f, atlasW, atlasH));
    EXPECT_EQ(atlasW, 0u);
    EXPECT_EQ(atlasH, 0u);
}

TEST(RadianceCascadesTests, BilinearAndTrilinearWeightsSumToOneAndClampEdges)
{
    const auto bw = ComputeBilinearWeights2D(Mathematics::Vector2(2.25f, 3.75f), 8u, 8u);
    float sum2D = 0.0f;
    for (float w : bw.Weights)
    {
        EXPECT_GE(w, 0.0f);
        sum2D += w;
    }
    EXPECT_NEAR(sum2D, 1.0f, 1e-6f);
    EXPECT_NEAR(bw.Weights[0], 0.75f * 0.25f, 1e-6f);
    EXPECT_NEAR(bw.Weights[1], 0.25f * 0.25f, 1e-6f);
    EXPECT_NEAR(bw.Weights[2], 0.75f * 0.75f, 1e-6f);
    EXPECT_NEAR(bw.Weights[3], 0.25f * 0.75f, 1e-6f);

    const auto clamped2D = ComputeBilinearWeights2D(Mathematics::Vector2(-5.0f, 99.0f), 4u, 4u);
    for (size_t i = 0u; i < 4u; ++i)
    {
        EXPECT_LT(clamped2D.ProbeX[i], 4u);
        EXPECT_LT(clamped2D.ProbeY[i], 4u);
    }
    const auto nan2D = ComputeBilinearWeights2D(
        Mathematics::Vector2(std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()), 4u, 4u);
    float nanSum2D = 0.0f;
    for (float w : nan2D.Weights)
    {
        EXPECT_TRUE(std::isfinite(w));
        nanSum2D += w;
    }
    EXPECT_NEAR(nanSum2D, 1.0f, 1e-6f);

    const auto tw = ComputeTrilinearWeights3D(Mathematics::Vector3(1.2f, 2.5f, 0.8f), 4u, 4u, 4u);
    float sum3D = 0.0f;
    for (float w : tw.Weights)
    {
        EXPECT_GE(w, 0.0f);
        sum3D += w;
    }
    EXPECT_NEAR(sum3D, 1.0f, 1e-6f);
}

TEST(RadianceCascadesTests, MergeIntervalEnergyConservationAndAssociativity)
{
    const RadianceIntervalSample miss{{0.0f, 0.0f, 0.0f}, 1.0f};
    const RadianceIntervalSample sky{{0.4f, 0.6f, 0.9f}, 0.0f};

    const RadianceIntervalSample mergedSky = MergeRadianceInterval(miss, MergeRadianceInterval(miss, sky));
    EXPECT_NEAR(mergedSky.Radiance.x, sky.Radiance.x, 1e-6f);
    EXPECT_NEAR(mergedSky.Radiance.y, sky.Radiance.y, 1e-6f);
    EXPECT_NEAR(mergedSky.Radiance.z, sky.Radiance.z, 1e-6f);
    EXPECT_FLOAT_EQ(mergedSky.Transmittance, 0.0f);

    // Associativity: Merge(Merge(A, B), C) == Merge(A, Merge(B, C)).
    const RadianceIntervalSample a{{0.2f, 0.1f, 0.0f}, 0.5f};
    const RadianceIntervalSample b{{0.1f, 0.3f, 0.2f}, 0.4f};
    const RadianceIntervalSample c{{0.5f, 0.4f, 0.8f}, 0.0f};
    const RadianceIntervalSample left = MergeRadianceInterval(MergeRadianceInterval(a, b), c);
    const RadianceIntervalSample right = MergeRadianceInterval(a, MergeRadianceInterval(b, c));
    EXPECT_NEAR(left.Radiance.x, right.Radiance.x, 1e-5f);
    EXPECT_NEAR(left.Radiance.y, right.Radiance.y, 1e-5f);
    EXPECT_NEAR(left.Radiance.z, right.Radiance.z, 1e-5f);
    EXPECT_NEAR(left.Transmittance, right.Transmittance, 1e-5f);
}

TEST(RadianceCascadesTests, MergeIntervalOcclusionPropagationAndNaNSanitization)
{
    const RadianceIntervalSample opaqueWall{{0.05f, 0.05f, 0.05f}, 0.0f};
    const RadianceIntervalSample brightSky{{10.0f, 10.0f, 10.0f}, 0.0f};
    const RadianceIntervalSample occluded = MergeRadianceInterval(opaqueWall, brightSky);
    EXPECT_FLOAT_EQ(occluded.Radiance.x, 0.05f);
    EXPECT_FLOAT_EQ(occluded.Radiance.y, 0.05f);
    EXPECT_FLOAT_EQ(occluded.Radiance.z, 0.05f);
    EXPECT_FLOAT_EQ(occluded.Transmittance, 0.0f);

    uint32_t sanitized = 0u;
    const RadianceIntervalSample corrupt{
        {std::numeric_limits<float>::quiet_NaN(), -3.0f, std::numeric_limits<float>::infinity()},
        std::numeric_limits<float>::quiet_NaN()};
    const RadianceIntervalSample clean = SanitizeRadianceInterval(corrupt, 8.0f, &sanitized);
    EXPECT_EQ(sanitized, 3u);
    EXPECT_TRUE(IsFiniteVec3(clean.Radiance));
    EXPECT_FLOAT_EQ(clean.Radiance.x, 0.0f);
    EXPECT_FLOAT_EQ(clean.Radiance.y, 0.0f);
    EXPECT_FLOAT_EQ(clean.Radiance.z, 0.0f);
    EXPECT_FLOAT_EQ(clean.Transmittance, 1.0f);

    const RadianceIntervalSample mergedClean = MergeRadianceInterval(corrupt, brightSky, 8.0f, &sanitized);
    EXPECT_TRUE(IsFiniteVec3(mergedClean.Radiance));
    EXPECT_FLOAT_EQ(mergedClean.Radiance.x, 8.0f);
    EXPECT_FLOAT_EQ(mergedClean.Radiance.y, 8.0f);
    EXPECT_FLOAT_EQ(mergedClean.Radiance.z, 8.0f);
    EXPECT_FLOAT_EQ(mergedClean.Transmittance, 0.0f);
}

TEST(RadianceCascadesTests, UniformSkyFieldExactEnergyConservation2D)
{
    RadianceCascadesConfig cfg{};
    cfg.Dimension = RadianceCascadeDimension::Dim2D;
    cfg.CascadeCount = 4u;
    cfg.GridWidth = 16u;
    cfg.GridHeight = 16u;
    cfg.BaseRayCount = 4u;
    cfg.BaseProbeSpacing = 1.0f;
    cfg.BaseIntervalLength = 1.0f;
    cfg.IntervalBranching = 4.0f;
    cfg.OverlapFraction = 0.0f;

    AnalyticScene2D scene{};
    scene.SkyRadiance = Mathematics::Vector3(0.35f, 0.55f, 0.85f);

    RadianceCascadesDiagnostics diag{};
    const RadianceCascadeGrid2D solved = SolveRadianceCascades2D(cfg, scene, &diag);
    EXPECT_EQ(diag.CascadeCount, 4u);
    EXPECT_EQ(diag.NonFiniteSanitized, 0u);
    EXPECT_GT(diag.TotalSamples, 0u);

    const Mathematics::Vector3 center = SampleRadianceField2D(solved, Mathematics::Vector2(8.0f, 8.0f));
    const Mathematics::Vector3 corner = SampleRadianceField2D(solved, Mathematics::Vector2(0.5f, 0.5f));
    EXPECT_NEAR(center.x, scene.SkyRadiance.x, 1e-4f);
    EXPECT_NEAR(center.y, scene.SkyRadiance.y, 1e-4f);
    EXPECT_NEAR(center.z, scene.SkyRadiance.z, 1e-4f);
    EXPECT_NEAR(corner.x, scene.SkyRadiance.x, 1e-4f);
    EXPECT_NEAR(corner.y, scene.SkyRadiance.y, 1e-4f);
    EXPECT_NEAR(corner.z, scene.SkyRadiance.z, 1e-4f);
}

TEST(RadianceCascadesTests, EmissiveOccluderAndShadowOcclusionPropagation)
{
    RadianceCascadesConfig cfg{};
    cfg.Dimension = RadianceCascadeDimension::Dim2D;
    cfg.CascadeCount = 4u;
    cfg.GridWidth = 32u;
    cfg.GridHeight = 32u;
    cfg.BaseRayCount = 4u;
    cfg.BaseProbeSpacing = 1.0f;
    cfg.BaseIntervalLength = 1.0f;
    cfg.IntervalBranching = 4.0f;
    cfg.OverlapFraction = 0.05f;

    AnalyticScene2D scene{};
    scene.SkyRadiance = Mathematics::Vector3(0.2f, 0.25f, 0.35f);
    // Bright emitter on the right; opaque dark blocker between emitter and left side.
    scene.Occluders.push_back({Mathematics::Vector2(24.0f, 16.0f), 3.0f, Mathematics::Vector3(6.0f, 3.0f, 1.0f), 1.0f});
    scene.Occluders.push_back({Mathematics::Vector2(16.0f, 16.0f), 3.0f, Mathematics::Vector3(0.0f, 0.0f, 0.0f), 1.0f});

    RadianceCascadesDiagnostics diag{};
    const RadianceCascadeGrid2D solved = SolveRadianceCascades2D(cfg, scene, &diag);
    EXPECT_EQ(diag.NonFiniteSanitized, 0u);
    EXPECT_LE(diag.MaxRadiance, cfg.RadianceClamp + 1e-5f);

    const Mathematics::Vector3 nearEmitter = SampleRadianceField2D(solved, Mathematics::Vector2(20.5f, 16.0f));
    const Mathematics::Vector3 behindBlocker = SampleRadianceField2D(solved, Mathematics::Vector2(12.5f, 16.0f));
    EXPECT_TRUE(IsFiniteVec3(nearEmitter));
    EXPECT_TRUE(IsFiniteVec3(behindBlocker));
    EXPECT_GT(nearEmitter.x, behindBlocker.x * 2.0f);
    EXPECT_LT(behindBlocker.x, scene.SkyRadiance.x);
}

TEST(RadianceCascadesTests, MultiCascadeMergeMatchesBruteForceReference2D)
{
    RadianceCascadesConfig cfg{};
    cfg.Dimension = RadianceCascadeDimension::Dim2D;
    cfg.CascadeCount = 4u;
    cfg.GridWidth = 32u;
    cfg.GridHeight = 32u;
    cfg.BaseRayCount = 4u;
    cfg.BaseProbeSpacing = 1.0f;
    cfg.BaseIntervalLength = 1.0f;
    cfg.IntervalBranching = 4.0f;
    cfg.OverlapFraction = 0.02f;

    AnalyticScene2D scene{};
    scene.SkyRadiance = Mathematics::Vector3(0.4f, 0.5f, 0.7f);
    scene.Occluders.push_back({Mathematics::Vector2(16.0f, 16.0f), 2.5f, Mathematics::Vector3(0.0f, 0.0f, 0.0f), 1.0f});
    scene.Occluders.push_back({Mathematics::Vector2(24.0f, 8.0f), 2.0f, Mathematics::Vector3(3.0f, 1.5f, 0.5f), 1.0f});

    RadianceCascadesDiagnostics diag{};
    const RadianceCascadeGrid2D solved = SolveRadianceCascades2D(cfg, scene, &diag);
    ASSERT_EQ(diag.NonFiniteSanitized, 0u);

    const std::array<Mathematics::Vector2, 3> probePoints = {
        Mathematics::Vector2(6.5f, 6.5f),
        Mathematics::Vector2(12.5f, 16.5f),
        Mathematics::Vector2(20.5f, 10.5f),
    };

    for (const auto& pt : probePoints)
    {
        const Mathematics::Vector3 rcValue = SampleRadianceField2D(solved, pt);
        const Mathematics::Vector3 refValue = IntegrateBruteForce2D(scene, pt, 512u, diag.TotalCoveredDistance);
        EXPECT_TRUE(IsFiniteVec3(rcValue));
        EXPECT_TRUE(IsFiniteVec3(refValue));
        EXPECT_NEAR(rcValue.x, refValue.x, 0.25f);
        EXPECT_NEAR(rcValue.y, refValue.y, 0.25f);
        EXPECT_NEAR(rcValue.z, refValue.z, 0.25f);
    }
}

TEST(RadianceCascadesTests, BilinearFixEliminatesThinWallLeakAndStaysFinite)
{
    RadianceCascadesConfig naiveCfg{};
    naiveCfg.Dimension = RadianceCascadeDimension::Dim2D;
    naiveCfg.CascadeCount = 3u;
    naiveCfg.GridWidth = 16u;
    naiveCfg.GridHeight = 16u;
    naiveCfg.BaseRayCount = 4u;
    naiveCfg.BaseProbeSpacing = 1.0f;
    naiveCfg.BaseIntervalLength = 1.0f;
    naiveCfg.IntervalBranching = 4.0f;
    naiveCfg.UseBilinearFix = false;

    RadianceCascadesConfig fixCfg = naiveCfg;
    fixCfg.UseBilinearFix = true;

    AnalyticScene2D scene{};
    scene.SkyRadiance = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    // Opaque vertical wall of circles separating the emitter (right) from the dark probe (left).
    for (int y = 0; y <= 16; ++y)
    {
        scene.Occluders.push_back(
            {Mathematics::Vector2(8.0f, static_cast<float>(y)), 0.7f, Mathematics::Vector3(0.0f, 0.0f, 0.0f), 1.0f});
    }
    scene.Occluders.push_back({Mathematics::Vector2(11.0f, 8.0f), 1.5f, Mathematics::Vector3(8.0f, 8.0f, 8.0f), 1.0f});

    RadianceCascadesDiagnostics naiveDiag{};
    RadianceCascadesDiagnostics fixDiag{};
    const RadianceCascadeGrid2D naiveGrid = SolveRadianceCascades2D(naiveCfg, scene, &naiveDiag);
    const RadianceCascadeGrid2D fixGrid = SolveRadianceCascades2D(fixCfg, scene, &fixDiag);
    EXPECT_EQ(naiveDiag.NonFiniteSanitized, 0u);
    EXPECT_EQ(fixDiag.NonFiniteSanitized, 0u);

    const Mathematics::Vector3 naiveShadow = SampleRadianceField2D(naiveGrid, Mathematics::Vector2(6.5f, 8.0f));
    const Mathematics::Vector3 fixShadow = SampleRadianceField2D(fixGrid, Mathematics::Vector2(6.5f, 8.0f));
    EXPECT_TRUE(IsFiniteVec3(naiveShadow));
    EXPECT_TRUE(IsFiniteVec3(fixShadow));
    EXPECT_LE(fixShadow.x, naiveShadow.x + 1e-4f);
}

TEST(RadianceCascadesTests, GpuStructLayoutsAndPushConstants)
{
    EXPECT_EQ(sizeof(RadianceCascadesParamsGPU), 224u);
    EXPECT_EQ(sizeof(RadianceCascadesPushConstantsGPU), 48u);

    RadianceCascadesConfig cfg{};
    cfg.CascadeCount = 4u;
    cfg.BaseProbeSpacing = 2.0f;
    cfg.BaseIntervalLength = 3.0f;
    cfg.IntervalBranching = 4.0f;

    const auto gpuParams = BuildRadianceCascadesGpuParams(
        cfg, 1280u, 720u, glm::mat4(1.0f), glm::mat4(1.0f), Mathematics::Vector3(1.0f, 2.0f, 3.0f), true, 7u);
    EXPECT_EQ(gpuParams.ScreenAndCascades.x, 1280u);
    EXPECT_EQ(gpuParams.ScreenAndCascades.y, 720u);
    EXPECT_EQ(gpuParams.ScreenAndCascades.z, 4u);
    EXPECT_FLOAT_EQ(gpuParams.TraceFlags.z, 1.0f);
    EXPECT_FLOAT_EQ(gpuParams.ColorParams.z, 7.0f);

    const auto schedule = BuildCascadeSchedule(cfg);
    const auto mergePc = BuildCascadePushConstants(schedule[0], &schedule[1], 4u, 1280u);
    EXPECT_EQ(mergePc.CascadeIndex, 0u);
    EXPECT_EQ(mergePc.UpperRaysPerProbe, schedule[1].RayCount);
    EXPECT_EQ(mergePc.AtlasWidth, 1280u);

    const auto resolvePc = BuildCascadePushConstants(schedule[0], nullptr, 4u, 1280u);
    EXPECT_EQ(resolvePc.UpperRaysPerProbe, 0u);
}

TEST(RadianceCascadesTests, Analytic3DIntervalOcclusionAndSkyMiss)
{
    AnalyticScene3D scene{};
    scene.SkyRadiance = Mathematics::Vector3(0.5f, 0.7f, 1.0f);
    scene.Occluders.push_back(
        {Mathematics::Vector3(0.0f, 0.0f, -5.0f), 1.0f, Mathematics::Vector3(0.0f, 0.0f, 0.0f), 1.0f});
    scene.Occluders.push_back(
        {Mathematics::Vector3(5.0f, 0.0f, 0.0f), 1.0f, Mathematics::Vector3(2.0f, 0.0f, 0.0f), 0.5f});

    const RadianceIntervalSample blocked = TraceAnalyticInterval3D(
        scene, Mathematics::Vector3(0.0f, 0.0f, 0.0f), Mathematics::Vector3(0.0f, 0.0f, -1.0f), 0.01f, 20.0f, true);
    EXPECT_FLOAT_EQ(blocked.Radiance.x, 0.0f);
    EXPECT_FLOAT_EQ(blocked.Transmittance, 0.0f);

    const RadianceIntervalSample translucent = TraceAnalyticInterval3D(
        scene, Mathematics::Vector3(0.0f, 0.0f, 0.0f), Mathematics::Vector3(1.0f, 0.0f, 0.0f), 0.01f, 20.0f, true);
    EXPECT_NEAR(translucent.Radiance.x, 1.0f + 0.5f * 0.5f, 1e-4f);
    EXPECT_NEAR(translucent.Radiance.y, 0.5f * 0.7f, 1e-4f);
    EXPECT_NEAR(translucent.Radiance.z, 0.5f * 1.0f, 1e-4f);
    EXPECT_FLOAT_EQ(translucent.Transmittance, 0.0f);

    const RadianceIntervalSample openMiss = TraceAnalyticInterval3D(
        scene, Mathematics::Vector3(0.0f, 0.0f, 0.0f), Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.01f, 20.0f, false);
    EXPECT_FLOAT_EQ(openMiss.Radiance.x, 0.0f);
    EXPECT_FLOAT_EQ(openMiss.Transmittance, 1.0f);
}

} // namespace GameEngine::Engine::Renderer
