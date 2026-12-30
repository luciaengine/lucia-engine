#include "Audio/AmbienceZone.h"
#include "Audio/LoudnessMeter.h"
#include "Audio/SoundEvent.h"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Audio;
using GameEngine::Mathematics::Vector3;

TEST(AudioProductionPolishTests, TruePeakLimiterHoldsCeiling)
{
    TruePeakLimiterConfig cfg{};
    cfg.CeilingDbTp = -1.0f;
    cfg.LookaheadMs = 5.0f;
    cfg.ReleaseMs = 50.0f;
    TruePeakLimiter limiter(48000u, 1u, cfg);

    std::vector<float32> buf(2048, 0.0f);
    for (size_t i = 0; i < buf.size(); ++i)
        buf[i] = 2.0f * std::sin(static_cast<float32>(i) * 0.2f);

    limiter.ProcessInterleaved(buf, 1u);
    EXPECT_GT(limiter.GetLatencyFrames(), 0u);
    EXPECT_GT(limiter.GetGainReductionDb(), 0.0f);
    const float32 ceiling = static_cast<float32>(std::pow(10.0, -1.0 / 20.0));
    for (size_t i = limiter.GetLatencyFrames(); i < buf.size(); ++i)
        EXPECT_LE(std::fabs(buf[i]), ceiling + 1e-3f);
}

TEST(AudioProductionPolishTests, SoundEventAvoidsImmediateRepeatAndScatters)
{
    SoundEventDef def{};
    def.Name = "Birds";
    def.AvoidImmediateRepeat = true;
    def.Variations = {{"bird_1", 1.0f, 0.0f}, {"bird_2", 1.0f, 0.0f}};
    def.Scatter.Enabled = true;
    def.Scatter.MinIntervalSeconds = 0.5f;
    def.Scatter.MaxIntervalSeconds = 0.5f;
    def.Scatter.MinRadius = 5.0f;
    def.Scatter.MaxRadius = 10.0f;

    SoundEventPlayer player(99);
    const auto a = player.Pick(def);
    const auto b = player.Pick(def);
    EXPECT_NE(a.ClipId, b.ClipId);
    EXPECT_GE(a.PositionOffset.Length(), 4.99f);
    EXPECT_LE(a.PositionOffset.Length(), 10.01f);

    SoundEventTrigger scattered{};
    EXPECT_TRUE(player.UpdateScatter(def, 1.0f, scattered));
    EXPECT_FALSE(scattered.ClipId.empty());
}

TEST(AudioProductionPolishTests, AmbienceZonesPreserveSharedEventsAndRespectPriority)
{
    AmbienceZoneManager mgr;
    AmbienceZone outdoor{};
    outdoor.Id = 1;
    outdoor.Shape = AmbienceZoneShape::Sphere;
    outdoor.Center = Vector3(0, 0, 0);
    outdoor.InnerRadius = 10.0f;
    outdoor.OuterRadius = 20.0f;
    outdoor.Priority = 0;
    outdoor.MixerSnapshot = "Outdoor";
    outdoor.BedEventIds = {"wind", "birds"};

    AmbienceZone cave{};
    cave.Id = 2;
    cave.Shape = AmbienceZoneShape::Sphere;
    cave.Center = Vector3(0, 0, 0);
    cave.InnerRadius = 3.0f;
    cave.OuterRadius = 9.0f;
    cave.Priority = 10;
    cave.MixerSnapshot = "Cave";
    cave.BedEventIds = {"wind", "drips"};

    mgr.AddOrUpdateZone(outdoor);
    mgr.AddOrUpdateZone(cave);

    // Mid-transition at distance 6: cave weight = 0.5, outdoor receives remaining 0.5; "wind" sums to 1.0.
    const auto blend = mgr.Evaluate(Vector3(6, 0, 0));
    EXPECT_EQ(blend.DominantSnapshot, "Cave");
    ASSERT_NE(blend.EventWeights.Find("wind"), nullptr);
    EXPECT_NEAR(*blend.EventWeights.Find("wind"), 1.0f, 0.01f);
    EXPECT_NEAR(*blend.EventWeights.Find("drips"), 0.5f, 0.01f);
    EXPECT_NEAR(*blend.EventWeights.Find("birds"), 0.5f, 0.01f);
}
