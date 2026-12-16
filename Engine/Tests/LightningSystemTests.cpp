// Tests for LightningSystem (Poisson storm strikes, Rakov & Uman multi-stroke envelope,
// <= 384 segment branching bolts, 343 m/s speed-of-sound thunder attenuation) plus
// shader package / RenderPipelineNodeRegistry integration for lightning_bolt & RainStreaks.
#include <gtest/gtest.h>

#include "Engine/Rendering/Pipeline/Nodes/EngineNodeTypes.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Weather/LightningSystem.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <cmath>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Engine;
using namespace GameEngine::Rendering;

namespace
{

TEST(LightningSystemTests, DeterministicTriggerProducesValidBranchingBoltAndEnvelope)
{
    LightningSystem sys;
    sys.Seed(42ull);

    const Mathematics::Vector3 cameraPos(100.0f, 10.0f, -50.0f);
    constexpr float kCloudBaseY = 950.0f;
    constexpr float kGroundY = 5.0f;
    sys.TriggerStrike(LightningKind::ToGround, cameraPos, kCloudBaseY, kGroundY);
    sys.Update(0.005f, 0.0f, cameraPos, kCloudBaseY, kGroundY);

    const LightningFlashState& flash = sys.GetFlashState();
    EXPECT_TRUE(flash.Active);
    EXPECT_TRUE(flash.HoldExposure);
    EXPECT_EQ(flash.Kind, LightningKind::ToGround);
    EXPECT_GT(flash.IlluminanceLux, 1.0f);
    EXPECT_GE(flash.DistanceMeters, kNearestStrikeMeters);
    EXPECT_LE(flash.DistanceMeters, kFarthestStrikeMeters);

    const std::vector<LightningSegment>& segs = sys.GetActiveBoltSegments();
    ASSERT_FALSE(segs.empty());
    EXPECT_LE(segs.size(), kMaxLightningSegments);
    EXPECT_NEAR(segs.front().A.y, kCloudBaseY, 1.0e-3f);

    float lowestY = kCloudBaseY;
    for (const LightningSegment& s : segs)
    {
        EXPECT_TRUE(std::isfinite(s.A.x) && std::isfinite(s.A.y) && std::isfinite(s.A.z));
        EXPECT_TRUE(std::isfinite(s.B.x) && std::isfinite(s.B.y) && std::isfinite(s.B.z));
        EXPECT_GT(s.Width, 0.0f);
        EXPECT_GT(s.Brightness, 0.0f);
        lowestY = std::min({lowestY, s.A.y, s.B.y});
    }
    EXPECT_NEAR(lowestY, kGroundY, 1.0f);

    std::vector<LightningSegmentGPU> packed(kMaxLightningSegments);
    const size_t packedCount = LightningSystem::PackSegmentsForGpu(segs, packed.data(), packed.size());
    EXPECT_EQ(packedCount, segs.size());

    // Advance past longest flash lifetime (1.5s) -> flash and exposure hold clear.
    sys.Update(1.6f, 0.0f, cameraPos, kCloudBaseY, kGroundY);
    EXPECT_FALSE(sys.GetFlashState().Active);
    EXPECT_FALSE(sys.GetFlashState().HoldExposure);
    EXPECT_TRUE(sys.GetActiveBoltSegments().empty());
}

TEST(LightningSystemTests, ThunderArrivesAtSpeedOfSoundAndAttenuatesWithDistance)
{
    LightningSystem nearSys;
    nearSys.Seed(101ull);
    LightningSystem farSys;
    farSys.Seed(99999ull);

    const Mathematics::Vector3 cam{};
    // Find a near vs far seed pair deterministically.
    float dNear = 99999.0f;
    float dFar = 0.0f;
    for (uint64 seed = 1ull; seed < 256ull; ++seed)
    {
        LightningSystem probe;
        probe.Seed(seed);
        probe.TriggerStrike(LightningKind::ToGround, cam, 900.0f, 0.0f);
        probe.Update(0.004f, 0.0f, cam, 900.0f, 0.0f);
        const float d = probe.GetFlashState().DistanceMeters;
        if (d < dNear)
        {
            dNear = d;
            nearSys.Seed(seed);
        }
        if (d > dFar)
        {
            dFar = d;
            farSys.Seed(seed);
        }
    }
    ASSERT_LT(dNear, dFar * 0.5f);

    nearSys.TriggerStrike(LightningKind::ToGround, cam, 900.0f, 0.0f);
    farSys.TriggerStrike(LightningKind::ToGround, cam, 900.0f, 0.0f);

    const float expectedNearDelay = dNear / kSpeedOfSoundMps;
    nearSys.Update(expectedNearDelay * 0.5f, 0.0f, cam, 900.0f, 0.0f);
    EXPECT_TRUE(nearSys.ConsumeReadyThunderCues().empty());

    nearSys.Update(expectedNearDelay * 0.6f, 0.0f, cam, 900.0f, 0.0f);
    const std::vector<ThunderCue> nearCues = nearSys.ConsumeReadyThunderCues();
    ASSERT_EQ(nearCues.size(), 1u);
    EXPECT_TRUE(nearSys.ConsumeReadyThunderCues().empty());

    const float expectedFarDelay = dFar / kSpeedOfSoundMps;
    farSys.Update(expectedFarDelay * 0.8f, 0.0f, cam, 900.0f, 0.0f);
    EXPECT_TRUE(farSys.ConsumeReadyThunderCues().empty());

    farSys.Update(expectedFarDelay * 0.3f, 0.0f, cam, 900.0f, 0.0f);
    const std::vector<ThunderCue> farCues = farSys.ConsumeReadyThunderCues();
    ASSERT_EQ(farCues.size(), 1u);

    EXPECT_GT(nearCues[0].PeakAmplitude, farCues[0].PeakAmplitude);
    EXPECT_GT(nearCues[0].LowpassCutoffHz, farCues[0].LowpassCutoffHz);
}

TEST(LightningSystemTests, InCloudStrikeHasNoBoltAndPoissonRateScalesWithStorm)
{
    LightningSystem calm;
    calm.Seed(7ull);
    const Mathematics::Vector3 cam{};
    for (int i = 0; i < 60; ++i)
    {
        calm.Update(1.0f, 0.0f, cam, 900.0f, 0.0f);
        EXPECT_FALSE(calm.GetFlashState().Active);
    }

    LightningSystem cloudStrike;
    cloudStrike.Seed(17ull);
    cloudStrike.TriggerStrike(LightningKind::InCloud, cam, 900.0f, 0.0f);
    cloudStrike.Update(0.005f, 0.0f, cam, 900.0f, 0.0f);
    EXPECT_TRUE(cloudStrike.GetFlashState().Active);
    EXPECT_EQ(cloudStrike.GetFlashState().Kind, LightningKind::InCloud);
    EXPECT_GT(cloudStrike.GetFlashState().IlluminanceLux, 1.0f);
    EXPECT_TRUE(cloudStrike.GetActiveBoltSegments().empty());

    LightningSystem stormy;
    stormy.Seed(1234ull);
    int flashesObserved = 0;
    for (int step = 0; step < 300; ++step)
    {
        stormy.Update(0.25f, 1.0f, cam, 900.0f, 0.0f);
        if (stormy.GetFlashState().Active)
            ++flashesObserved;
    }
    EXPECT_GT(flashesObserved, 0);
}

TEST(LightningSystemTests, LightningBoltAndRainStreaksShaderPackagesAndNodeRegistered)
{
    ShaderPackage boltPkg{};
    std::string err;
    ASSERT_TRUE(LoadShaderPkg("Shaders/lightning_bolt.shaderpkg", ShaderSourceKind::SpirV, boltPkg, &err)) << err;
    EXPECT_FALSE(boltPkg.stageBytes["vs"].empty());
    EXPECT_FALSE(boltPkg.stageBytes["fs"].empty());

    ShaderPackage rainPkg{};
    ASSERT_TRUE(LoadShaderPkg("Shaders/rain_streaks.shaderpkg", ShaderSourceKind::SpirV, rainPkg, &err)) << err;
    EXPECT_FALSE(rainPkg.stageBytes["vs"].empty());
    EXPECT_FALSE(rainPkg.stageBytes["fs"].empty());

    Engine::Renderer::Pipeline::RenderPipelineNodeRegistry registry;
    Engine::Renderer::Pipeline::Nodes::RegisterEngineNodeTypes(registry);
    const auto* info = registry.Find("RainStreaks");
    ASSERT_NE(info, nullptr);
    auto node = info->factory();
    ASSERT_NE(node, nullptr);
    EXPECT_STREQ(node->GetTypeName(), "RainStreaks");
}

} // namespace
