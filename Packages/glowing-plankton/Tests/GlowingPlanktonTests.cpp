#include "GlowingPlanktonAssets.h"
#include "GlowingPlanktonAudio.h"
#include "GlowingPlanktonComponent.h"
#include "GlowingPlanktonSceneSchema.h"
#include "GlowingPlanktonSim.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numeric>
#include <sstream>
#include <vector>

namespace GameEngine::GlowingPlankton
{
namespace
{

TEST(GlowingPlanktonAssets, LoadsUpstreamBundleAndDecodesTextures)
{
    PlanktonAssetBundle bundle;
    std::string err;
    ASSERT_TRUE(LoadAssetBundle(bundle, &err)) << err;
    EXPECT_TRUE(bundle.Valid());
    EXPECT_EQ(bundle.RockVertices.size(), 24985u);
    EXPECT_EQ(bundle.RockIndices.size(), 110982u);
    EXPECT_EQ(bundle.RockParts.size(), 3u);
    EXPECT_EQ(bundle.Stars.size(), 5200u);
    EXPECT_GT(bundle.Shore.Width, 64u);
    EXPECT_GT(bundle.Milky.Width, 64u);
    EXPECT_GT(bundle.PebDiffuse.Width, 64u);
    EXPECT_GT(bundle.PebNormal.Width, 64u);

    // Out-of-bounds shore sample must return deep water (-0.6).
    EXPECT_FLOAT_EQ(bundle.SampleShore(100.0f, 100.0f), -0.6f);
    // Mid-cove water at (0, -4.6) must be submerged (< 0).
    EXPECT_LT(bundle.SampleShore(0.0f, -4.6f), 0.0f);
}

TEST(GlowingPlanktonSim, SpectrumH0IsDeterministicAndNormalized)
{
    const auto a = BuildInitialSpectrumH0(kSpectrumSize, kSpectrumLength);
    const auto b = BuildInitialSpectrumH0(kSpectrumSize, kSpectrumLength);
    ASSERT_EQ(a.size(), static_cast<std::size_t>(kSpectrumSize) * kSpectrumSize * 4u);
    EXPECT_EQ(a, b);

    double s2 = 0.0;
    for (std::uint32_t m = 0u; m < kSpectrumSize; ++m)
    {
        for (std::uint32_t j = 0u; j < kSpectrumSize; ++j)
        {
            const double nx = (j < kSpectrumSize / 2u) ? static_cast<double>(j) : static_cast<double>(j) - kSpectrumSize;
            const double mz = (m < kSpectrumSize / 2u) ? static_cast<double>(m) : static_cast<double>(m) - kSpectrumSize;
            const double kx = 2.0 * 3.141592653589793 * nx / kSpectrumLength;
            const double kz = 2.0 * 3.141592653589793 * mz / kSpectrumLength;
            const double k2 = kx * kx + kz * kz;
            const std::size_t idx = (static_cast<std::size_t>(m) * kSpectrumSize + j) * 4u;
            const double re = a[idx + 0u];
            const double im = a[idx + 1u];
            s2 += 2.0 * k2 * (re * re + im * im);
        }
    }
    EXPECT_NEAR(std::sqrt(s2), 0.062, 1e-4);
}

TEST(GlowingPlanktonSim, PlopCreatesCratersJetRingDropsAndSecondaryImpacts)
{
    GlowingPlanktonSim sim(42u);
    sim.Plop(0.0f, -4.0f, 1.0f);
    EXPECT_EQ(sim.GetPendingImpactCount(), 3u);
    EXPECT_EQ(sim.GetPendingJetCount(), 1u);
    EXPECT_EQ(sim.GetRingCount(), 1u);
    EXPECT_EQ(sim.GetPendingLaterCount(), 5u);
    EXPECT_GT(sim.GetDropCount(), 0u);

    Components::GlowingPlankton cfg{};
    bool sawJetFire = false;
    std::size_t prevJets = sim.GetPendingJetCount();
    for (int i = 0; i < 60; ++i)
    {
        const PlanktonStepOutput out = sim.Step(1.0f / 60.0f, cfg);
        EXPECT_TRUE(std::isfinite(out.Time));
        if (prevJets > 0u && sim.GetPendingJetCount() == 0u)
            sawJetFire = true;
        prevJets = sim.GetPendingJetCount();
    }
    EXPECT_TRUE(sawJetFire);
}

TEST(GlowingPlanktonSim, FishStayDarkUntilPointerFlee)
{
    GlowingPlanktonSim sim(7u);
    Components::GlowingPlankton cfg{};
    cfg.FishCount = 3;
    cfg.FishFleeRadius = 0.75f;

    // Calm cruise: no fear, zero plankton wake excitation from fish.
    const PlanktonStepOutput calmOut = sim.Step(1.0f / 60.0f, cfg);
    EXPECT_EQ(calmOut.Telemetry.FleeingFishCount, 0u);
    for (std::uint32_t i = 0u; i < calmOut.SegCount; ++i)
    {
        EXPECT_FLOAT_EQ(calmOut.Segs[i].Glow, 0.0f);
    }

    // Place pointer directly on fish 0.
    const auto f0 = sim.GetFishes()[0];
    sim.SetPointer(1u, f0.x, f0.z, 4.0f, false);
    const PlanktonStepOutput fleeOut = sim.Step(1.0f / 60.0f, cfg);
    EXPECT_GE(fleeOut.Telemetry.FleeingFishCount, 1u);

    bool anyFishGlow = false;
    for (std::uint32_t i = 0u; i < fleeOut.SegCount; ++i)
    {
        if (fleeOut.Segs[i].Glow > 0.0f)
            anyFishGlow = true;
    }
    EXPECT_TRUE(anyFishGlow);
}

TEST(GlowingPlanktonSim, WavesSleepAfterCalmAndWakeOnSplash)
{
    GlowingPlanktonSim sim(123u);
    Components::GlowingPlankton cfg{};
    // Fresh sim starts calm (m_Calm = 99 > 9) -> sleeping.
    const PlanktonStepOutput sleepOut = sim.Step(1.0f / 60.0f, cfg);
    EXPECT_TRUE(sleepOut.Telemetry.WaveSleeping);
    EXPECT_TRUE(sleepOut.RippleSubsteps.empty());

    // Splash wakes the wave solver immediately.
    sim.Plop(0.1f, -3.8f, 0.8f);
    const PlanktonStepOutput wakeOut = sim.Step(1.0f / 60.0f, cfg);
    EXPECT_FALSE(wakeOut.Telemetry.WaveSleeping);
    EXPECT_FALSE(wakeOut.RippleSubsteps.empty());
}

TEST(GlowingPlanktonSim, DemoSwirlProducesWakeSegments)
{
    GlowingPlanktonSim sim(99u);
    Components::GlowingPlankton cfg{};
    sim.QueueDemoSwirl();
    bool sawGlow = false;
    for (int i = 0; i < 40; ++i)
    {
        const PlanktonStepOutput out = sim.Step(1.0f / 60.0f, cfg);
        if (out.StirSpeed > 0.05f && out.SegCount > 0u)
            sawGlow = true;
    }
    EXPECT_TRUE(sawGlow);
}

TEST(GlowingPlanktonAudio, SynthesizesBoundedFiniteBuffers)
{
    const auto amb = SynthesizePlanktonAmbience(101u);
    ASSERT_FALSE(amb.Empty());
    EXPECT_EQ(amb.SampleRate, Audio::kProceduralSynthSampleRate);
    double ambEnergy = 0.0;
    for (float s : amb.Samples)
    {
        ASSERT_TRUE(std::isfinite(s));
        ASSERT_GE(s, -1.0f);
        ASSERT_LE(s, 1.0f);
        ambEnergy += static_cast<double>(s) * s;
    }
    EXPECT_GT(ambEnergy, 0.01);

    const auto plop = SynthesizePlanktonPlop(1.0f, 202u);
    ASSERT_FALSE(plop.Empty());
    double plopEnergy = 0.0;
    for (float s : plop.Samples)
    {
        ASSERT_TRUE(std::isfinite(s));
        ASSERT_GE(s, -1.0f);
        ASSERT_LE(s, 1.0f);
        plopEnergy += static_cast<double>(s) * s;
    }
    EXPECT_GT(plopEnergy, 0.01);

    const auto stir = SynthesizePlanktonStirLoop(303u);
    ASSERT_FALSE(stir.Empty());
}

TEST(GlowingPlanktonSchema, RoundTripsAllProperties)
{
    RegisterGlowingPlanktonSceneSchemas();
    auto* schema = Scene::SceneSchemaRegistry::Find("GlowingPlankton");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::GlowingPlankton src{};
    src.Quality = QualityTier::Balanced;
    src.Activity = AmbientActivity::ActiveSwirls;
    src.GlowColorR = 0.05f;
    src.GlowColorG = 0.6f;
    src.GlowColorB = 0.9f;
    src.GlowIntensity = 1.45f;
    src.FlashDuration = 0.25f;
    src.AfterglowDuration = 1.8f;
    src.ReserveRefillSeconds = 5.5f;
    src.FishCount = 2;
    src.Exposure = 2.1f;
    src.EnableAudio = true;
    world.AddComponentImmediate(entity, src);

    const Scene::SceneWriteContext wctx = Scene::SceneWriteContext::WithoutWorld();
    std::vector<std::string> lines;
    schema->Serialize(world, entity, wctx, lines);
    ASSERT_GT(lines.size(), 25u);

    const ECS::EntityHandle dst = world.CreateEntity();
    Scene::SceneReadContext rctx{};
    for (const auto& line : lines)
    {
        const auto dot = line.find('.');
        const auto eq = line.find(" = ");
        ASSERT_NE(dot, std::string::npos);
        ASSERT_NE(eq, std::string::npos);
        const std::string prop = line.substr(dot + 1u, eq - (dot + 1u));
        const std::string val = line.substr(eq + 3u);
        std::string err;
        ASSERT_TRUE(schema->ApplyProperty(world, dst, rctx, prop, val, &err)) << prop << ": " << err;
    }

    const auto* got = world.GetComponent<Components::GlowingPlankton>(dst);
    ASSERT_NE(got, nullptr);
    EXPECT_EQ(got->Quality, QualityTier::Balanced);
    EXPECT_EQ(got->Activity, AmbientActivity::ActiveSwirls);
    EXPECT_NEAR(got->GlowColorR, 0.05f, 1e-4f);
    EXPECT_NEAR(got->GlowColorG, 0.6f, 1e-4f);
    EXPECT_NEAR(got->GlowColorB, 0.9f, 1e-4f);
    EXPECT_NEAR(got->GlowIntensity, 1.45f, 1e-4f);
    EXPECT_NEAR(got->FlashDuration, 0.25f, 1e-4f);
    EXPECT_NEAR(got->AfterglowDuration, 1.8f, 1e-4f);
    EXPECT_NEAR(got->ReserveRefillSeconds, 5.5f, 1e-4f);
    EXPECT_EQ(got->FishCount, 2);
    EXPECT_NEAR(got->Exposure, 2.1f, 1e-4f);
    EXPECT_TRUE(got->EnableAudio);
}

} // namespace
} // namespace GameEngine::GlowingPlankton
