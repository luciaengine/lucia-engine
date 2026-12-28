#include "Ocean/OceanCutoutSpray.h"

#include <cmath>
#include <limits>
#include <vector>

#include <gtest/gtest.h>

namespace GameEngine::Ocean
{
namespace
{

TEST(OceanCutoutSprayTests, SubThresholdAndInvalidCrestsEmitNothing)
{
    OceanCutoutSpraySettings settings{};
    settings.SteepnessThreshold = 0.5f;
    settings.MinWindSpeedMetersPerSecond = 4.0f;
    settings.SpawnProbability = 1.0f;
    settings.CardsPerCrest = 4u;

    const float32 nanValue = std::numeric_limits<float32>::quiet_NaN();
    const std::vector<OceanSprayCrestSample> crests = {
        OceanSprayCrestSample{Mathematics::WorldPosition{0.0, 1.0, 0.0},
                              Mathematics::Vector3(0.0f, 1.0f, 0.0f),
                              Mathematics::Vector3{},
                              0.49f,
                              10.0f},
        OceanSprayCrestSample{Mathematics::WorldPosition{2.0, 1.0, 0.0},
                              Mathematics::Vector3(0.0f, 1.0f, 0.0f),
                              Mathematics::Vector3{},
                              0.9f,
                              3.99f},
        OceanSprayCrestSample{Mathematics::WorldPosition{4.0, 1.0, 0.0},
                              Mathematics::Vector3(0.0f, 1.0f, 0.0f),
                              Mathematics::Vector3{},
                              nanValue,
                              12.0f},
    };

    OceanCutoutSprayEmitter emitter(settings, 42u);
    EXPECT_EQ(emitter.EmitFromCrests(crests, Mathematics::Vector2(1.0f, 0.0f)), 0u);
    EXPECT_EQ(emitter.GetInstanceCount(), 0u);
}

TEST(OceanCutoutSprayTests, SteepCrestsSpawnDeterministicallyAndRespectMaxInstances)
{
    OceanCutoutSpraySettings settings{};
    settings.SteepnessThreshold = 0.4f;
    settings.MinWindSpeedMetersPerSecond = 2.0f;
    settings.SpawnProbability = 1.0f;
    settings.CardsPerCrest = 4u;
    settings.MaxInstances = 6u;

    const std::vector<OceanSprayCrestSample> crests = {
        OceanSprayCrestSample{Mathematics::WorldPosition{0.0, 1.5, 0.0},
                              Mathematics::Vector3(0.2f, 0.98f, 0.0f),
                              Mathematics::Vector3(1.0f, 0.5f, 0.0f),
                              1.4f,
                              12.0f},
        OceanSprayCrestSample{Mathematics::WorldPosition{5.0, 2.0, 3.0},
                              Mathematics::Vector3(0.0f, 1.0f, 0.1f),
                              Mathematics::Vector3(0.5f, 0.25f, 0.0f),
                              1.6f,
                              14.0f},
    };

    OceanCutoutSprayEmitter firstEmitter(settings, 9001u);
    OceanCutoutSprayEmitter secondEmitter(settings, 9001u);

    const uint32 firstCount = firstEmitter.EmitFromCrests(crests, Mathematics::Vector2(1.0f, 0.0f));
    const uint32 secondCount = secondEmitter.EmitFromCrests(crests, Mathematics::Vector2(1.0f, 0.0f));
    EXPECT_GT(firstCount, 0u);
    EXPECT_LE(firstCount, settings.MaxInstances);
    EXPECT_EQ(firstCount, secondCount);

    const auto firstInstances = firstEmitter.GetInstances();
    const auto secondInstances = secondEmitter.GetInstances();
    for (uint32 index = 0u; index < firstCount; ++index)
    {
        EXPECT_EQ(firstInstances[index].Seed, secondInstances[index].Seed);
        EXPECT_EQ(firstInstances[index].Kind, secondInstances[index].Kind);
        EXPECT_DOUBLE_EQ(firstInstances[index].Position.X, secondInstances[index].Position.X);
        EXPECT_DOUBLE_EQ(firstInstances[index].Position.Y, secondInstances[index].Position.Y);
        EXPECT_DOUBLE_EQ(firstInstances[index].Position.Z, secondInstances[index].Position.Z);
        EXPECT_FLOAT_EQ(firstInstances[index].Velocity.x, secondInstances[index].Velocity.x);
        EXPECT_FLOAT_EQ(firstInstances[index].Velocity.y, secondInstances[index].Velocity.y);
        EXPECT_FLOAT_EQ(firstInstances[index].Velocity.z, secondInstances[index].Velocity.z);
    }

    EXPECT_EQ(firstEmitter.EmitFromCrests(crests, Mathematics::Vector2(1.0f, 0.0f)),
              settings.MaxInstances - firstCount);
    EXPECT_LE(firstEmitter.GetInstanceCount(), settings.MaxInstances);
}

TEST(OceanCutoutSprayTests, StepAppliesBallisticDriftSpinFadeAndExpiry)
{
    OceanCutoutSpraySettings settings{};
    settings.SteepnessThreshold = 0.2f;
    settings.MinWindSpeedMetersPerSecond = 1.0f;
    settings.SpawnProbability = 1.0f;
    settings.CardsPerCrest = 4u;
    settings.MaxInstances = 16u;
    settings.LifetimeSeconds = 1.0f;
    settings.LifetimeJitter = 0.0f;
    settings.FadeInFraction = 0.1f;
    settings.FadeOutStartFraction = 0.6f;
    settings.AlphaCutoutThreshold = 0.35f;
    settings.GravityMetersPerSecondSquared = 9.81f;
    settings.WindDriftFactor = 0.8f;
    settings.AirDragPerSecond = 0.5f;

    const std::vector<OceanSprayCrestSample> crests = {
        OceanSprayCrestSample{Mathematics::WorldPosition{0.0, 1.0, 0.0},
                              Mathematics::Vector3(0.0f, 1.0f, 0.0f),
                              Mathematics::Vector3{},
                              1.2f,
                              10.0f},
    };

    OceanCutoutSprayEmitter emitter(settings, 77u);
    ASSERT_GT(emitter.EmitFromCrests(crests, Mathematics::Vector2(1.0f, 0.0f)), 0u);

    const OceanSprayCardInstance initial = emitter.GetInstances()[0];
    EXPECT_FLOAT_EQ(initial.Opacity, 0.0f);
    EXPECT_FLOAT_EQ(initial.AlphaCutout, 1.0f);

    emitter.Step(0.35f, Mathematics::Vector2(1.0f, 0.0f), 10.0f);
    ASSERT_GT(emitter.GetInstanceCount(), 0u);

    const OceanSprayCardInstance midLife = emitter.GetInstances()[0];
    EXPECT_GT(midLife.NormalizedAge, 0.1f);
    EXPECT_LT(midLife.NormalizedAge, 0.6f);
    EXPECT_FLOAT_EQ(midLife.Opacity, 1.0f);
    EXPECT_FLOAT_EQ(midLife.AlphaCutout, settings.AlphaCutoutThreshold);
    EXPECT_GT(midLife.Position.X, initial.Position.X);
    EXPECT_LT(midLife.Velocity.y, initial.Velocity.y);
    EXPECT_GT(midLife.WidthMeters, initial.WidthMeters);
    if (midLife.Kind == OceanSprayCardKind::Ribbon)
        EXPECT_GT(midLife.HeightMeters, midLife.WidthMeters);

    emitter.Step(0.5f, Mathematics::Vector2(1.0f, 0.0f), 10.0f);
    ASSERT_GT(emitter.GetInstanceCount(), 0u);
    const OceanSprayCardInstance fading = emitter.GetInstances()[0];
    EXPECT_GT(fading.Opacity, 0.0f);
    EXPECT_LT(fading.Opacity, 1.0f);
    EXPECT_GT(fading.AlphaCutout, settings.AlphaCutoutThreshold);
    EXPECT_LT(fading.AlphaCutout, 1.0f);

    emitter.Step(0.25f, Mathematics::Vector2(1.0f, 0.0f), 10.0f);
    EXPECT_EQ(emitter.GetInstanceCount(), 0u);
}

TEST(OceanCutoutSprayTests, FadeEnvelopeAndCutoutThresholdMatchEndpoints)
{
    EXPECT_FLOAT_EQ(OceanCutoutSprayEmitter::ComputeFadeEnvelope(0.0f, 0.15f, 0.6f), 0.0f);
    EXPECT_FLOAT_EQ(OceanCutoutSprayEmitter::ComputeFadeEnvelope(0.35f, 0.15f, 0.6f), 1.0f);
    EXPECT_FLOAT_EQ(OceanCutoutSprayEmitter::ComputeFadeEnvelope(1.0f, 0.15f, 0.6f), 0.0f);
    EXPECT_FLOAT_EQ(OceanCutoutSprayEmitter::ComputeFadeEnvelope(-0.2f, 0.15f, 0.6f), 0.0f);
    EXPECT_FLOAT_EQ(OceanCutoutSprayEmitter::ComputeFadeEnvelope(1.2f, 0.15f, 0.6f), 0.0f);

    EXPECT_FLOAT_EQ(OceanCutoutSprayEmitter::ComputeAlphaCutout(0.0f, 0.35f), 1.0f);
    EXPECT_FLOAT_EQ(OceanCutoutSprayEmitter::ComputeAlphaCutout(1.0f, 0.35f), 0.35f);
    EXPECT_NEAR(OceanCutoutSprayEmitter::ComputeAlphaCutout(0.5f, 0.35f), 0.675f, 1.0e-5f);
}

} // namespace
} // namespace GameEngine::Ocean
