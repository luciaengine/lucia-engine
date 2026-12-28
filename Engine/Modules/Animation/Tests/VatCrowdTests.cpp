#include <gtest/gtest.h>

#include "Animation/VatCrowdComponent.h"
#include "Animation/VatCrowdSystem.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Animation/VertexAnimationTexture.h"
#include "ECS/World.h"
#include "Mathematics/HalfFloat.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using GameEngine::Animation::BakeVertexAnimationTexture;
using GameEngine::Animation::ComputeVatFrameCursor;
using GameEngine::Animation::DecodeVatOctahedralNormal;
using GameEngine::Animation::EncodeVatOctahedralNormal;
using GameEngine::Animation::SampleVatBatch;
using GameEngine::Animation::SampleVatVertex;
using GameEngine::Animation::VatBakeOptions;
using GameEngine::Animation::VatClipInput;
using GameEngine::Animation::VatFrameCursor;
using GameEngine::Animation::VatInstanceParams;
using GameEngine::Animation::VatPackingMode;
using GameEngine::Animation::VatPositionMode;
using GameEngine::Animation::VatSampleResult;
using GameEngine::Animation::VatTextureAtlas;
using GameEngine::Animation::VatTextureFormat;
using GameEngine::Mathematics::Vector2;
using GameEngine::Mathematics::Vector3;

namespace
{

constexpr double kRadToDeg = 57.295779513082320876;

double AngularErrorDegrees(const Vector3& a, const Vector3& b)
{
    const double ax = a.x;
    const double ay = a.y;
    const double az = a.z;
    const double bx = b.x;
    const double by = b.y;
    const double bz = b.z;
    const double aLen = std::sqrt(ax * ax + ay * ay + az * az);
    const double bLen = std::sqrt(bx * bx + by * by + bz * bz);
    if (aLen == 0.0 || bLen == 0.0)
        return 0.0;
    const double ux = ax / aLen;
    const double uy = ay / aLen;
    const double uz = az / aLen;
    const double vx = bx / bLen;
    const double vy = by / bLen;
    const double vz = bz / bLen;
    const double dx = ux - vx;
    const double dy = uy - vy;
    const double dz = uz - vz;
    const double sx = ux + vx;
    const double sy = uy + vy;
    const double sz = uz + vz;
    const double diffLen = std::sqrt(dx * dx + dy * dy + dz * dz);
    const double sumLen = std::sqrt(sx * sx + sy * sy + sz * sz);
    return 2.0 * std::atan2(diffLen, sumLen) * kRadToDeg;
}

VatClipInput MakeWaveClip(
    const std::string& name,
    uint32_t vertexCount,
    uint32_t frameCount,
    float durationSec,
    bool loop,
    float zOffset)
{
    VatClipInput clip;
    clip.Name = name;
    clip.VertexCount = vertexCount;
    clip.FrameCount = frameCount;
    clip.DurationSec = durationSec;
    clip.Loop = loop;
    clip.Positions.resize(static_cast<size_t>(vertexCount) * frameCount);
    clip.Normals.resize(static_cast<size_t>(vertexCount) * frameCount);

    for (uint32_t f = 0; f < frameCount; ++f)
    {
        const float phase = (static_cast<float>(f) / static_cast<float>(frameCount)) * 6.2831853f;
        for (uint32_t v = 0; v < vertexCount; ++v)
        {
            const float x = static_cast<float>(v) * 0.5f - 1.5f;
            const float y = std::sin(phase + static_cast<float>(v) * 0.7f) * 1.25f;
            const float z = zOffset + std::cos(phase * 0.5f - static_cast<float>(v) * 0.3f) * 0.8f;
            const size_t idx = static_cast<size_t>(f) * vertexCount + v;
            clip.Positions[idx] = Vector3(x, y, z);

            const Vector3 rawNormal(
                std::cos(phase + static_cast<float>(v)),
                1.0f + 0.3f * std::sin(phase),
                std::sin(phase * 0.7f + static_cast<float>(v) * 0.5f));
            clip.Normals[idx] = rawNormal.Normalize();
        }
    }
    return clip;
}

} // namespace

TEST(VatCrowdTests, Float32PairedBakeAndSampleRoundTripIsLossless)
{
    const VatClipInput clip = MakeWaveClip("idle", 8u, 6u, 1.2f, true, 0.0f);
    VatBakeOptions options;
    options.Format = VatTextureFormat::RGBA32F;
    options.PositionMode = VatPositionMode::Absolute;
    options.PackingMode = VatPackingMode::PairedTextures;
    options.UseOctahedralNormals = true;
    options.PowerOfTwoPadding = false;

    VatTextureAtlas atlas;
    std::string error;
    ASSERT_TRUE(BakeVertexAnimationTexture({clip}, options, atlas, &error)) << error;
    EXPECT_TRUE(atlas.IsValid());
    EXPECT_EQ(atlas.TextureWidth, 8u);
    EXPECT_EQ(atlas.TextureHeight, 6u);
    EXPECT_EQ(atlas.NormalRowOffset, 0u);
    EXPECT_EQ(atlas.BytesPerTexel(), 16u);

    const float frameStep = clip.DurationSec / static_cast<float>(clip.FrameCount);
    for (uint32_t f = 0; f < clip.FrameCount; ++f)
    {
        for (uint32_t v = 0; v < clip.VertexCount; ++v)
        {
            const size_t idx = static_cast<size_t>(f) * clip.VertexCount + v;
            const VatInstanceParams inst{0u, 0.0f, 1.0f, 1.0f};
            const VatSampleResult sampled = SampleVatVertex(atlas, v, static_cast<float>(f) * frameStep, inst);
            EXPECT_NEAR(sampled.Position.x, clip.Positions[idx].x, 1e-5f);
            EXPECT_NEAR(sampled.Position.y, clip.Positions[idx].y, 1e-5f);
            EXPECT_NEAR(sampled.Position.z, clip.Positions[idx].z, 1e-5f);
            EXPECT_LT(AngularErrorDegrees(sampled.Normal, clip.Normals[idx]), 0.01f);
        }
    }
}

TEST(VatCrowdTests, Rgba8QuantizedRoundTripStaysWithinOneStepOfExtent)
{
    const VatClipInput clip = MakeWaveClip("walk", 12u, 10u, 2.0f, true, 1.0f);
    VatBakeOptions options;
    options.Format = VatTextureFormat::RGBA8UNorm;
    options.PositionMode = VatPositionMode::Absolute;
    options.PackingMode = VatPackingMode::PairedTextures;
    options.UseOctahedralNormals = true;
    options.PowerOfTwoPadding = true;

    VatTextureAtlas atlas;
    std::string error;
    ASSERT_TRUE(BakeVertexAnimationTexture({clip}, options, atlas, &error)) << error;
    EXPECT_EQ(atlas.TextureWidth, 16u);
    EXPECT_EQ(atlas.TextureHeight, 16u);

    const Vector3 extent = atlas.BoundsMax - atlas.BoundsMin;
    const float maxErrX = extent.x / 255.0f + 1e-5f;
    const float maxErrY = extent.y / 255.0f + 1e-5f;
    const float maxErrZ = extent.z / 255.0f + 1e-5f;

    const float frameStep = clip.DurationSec / static_cast<float>(clip.FrameCount);
    for (uint32_t f = 0; f < clip.FrameCount; ++f)
    {
        for (uint32_t v = 0; v < clip.VertexCount; ++v)
        {
            const size_t idx = static_cast<size_t>(f) * clip.VertexCount + v;
            const VatInstanceParams inst{0u, 0.0f, 1.0f, 1.0f};
            const VatSampleResult sampled = SampleVatVertex(atlas, v, static_cast<float>(f) * frameStep, inst);
            EXPECT_LE(std::abs(sampled.Position.x - clip.Positions[idx].x), maxErrX);
            EXPECT_LE(std::abs(sampled.Position.y - clip.Positions[idx].y), maxErrY);
            EXPECT_LE(std::abs(sampled.Position.z - clip.Positions[idx].z), maxErrZ);
            EXPECT_LT(AngularErrorDegrees(sampled.Normal, clip.Normals[idx]), 1.0);
        }
    }
}

TEST(VatCrowdTests, PackedSingleAtlasHalf16DeltaModeMatchesBindPosePlusDelta)
{
    VatClipInput clip = MakeWaveClip("run", 5u, 4u, 1.0f, true, 0.0f);
    std::vector<Vector3> bindPose(clip.VertexCount);
    for (uint32_t v = 0; v < clip.VertexCount; ++v)
        bindPose[v] = Vector3(static_cast<float>(v) * 2.0f, -1.0f, 3.0f);

    VatBakeOptions options;
    options.Format = VatTextureFormat::RGBA16F;
    options.PositionMode = VatPositionMode::Delta;
    options.PackingMode = VatPackingMode::PackedSingleAtlas;
    options.UseOctahedralNormals = true;
    options.BindPosePositions = bindPose;

    VatTextureAtlas atlas;
    std::string error;
    ASSERT_TRUE(BakeVertexAnimationTexture({clip}, options, atlas, &error)) << error;
    EXPECT_TRUE(atlas.IsValid());
    EXPECT_EQ(atlas.TextureWidth, 5u);
    EXPECT_EQ(atlas.TextureHeight, 8u);
    EXPECT_EQ(atlas.NormalRowOffset, 4u);
    EXPECT_TRUE(atlas.PositionBytes.empty());
    EXPECT_TRUE(atlas.NormalBytes.empty());
    EXPECT_FALSE(atlas.PackedAtlasBytes.empty());

    const VatInstanceParams inst{0u, 0.0f, 1.0f, 1.0f};
    const VatSampleResult sampled = SampleVatVertex(atlas, 3u, 0.5f, inst, bindPose[3]);
    const size_t idx = static_cast<size_t>(2u) * clip.VertexCount + 3u;
    EXPECT_NEAR(sampled.Position.x, clip.Positions[idx].x, 0.02f);
    EXPECT_NEAR(sampled.Position.y, clip.Positions[idx].y, 0.02f);
    EXPECT_NEAR(sampled.Position.z, clip.Positions[idx].z, 0.02f);
    EXPECT_LT(AngularErrorDegrees(sampled.Normal, clip.Normals[idx]), 0.15f);

    // BlendWeight = 0 returns exact bind pose.
    const VatInstanceParams zeroWeight{0u, 0.0f, 1.0f, 0.0f};
    const VatSampleResult rest = SampleVatVertex(atlas, 3u, 0.5f, zeroWeight, bindPose[3]);
    EXPECT_FLOAT_EQ(rest.Position.x, bindPose[3].x);
    EXPECT_FLOAT_EQ(rest.Position.y, bindPose[3].y);
    EXPECT_FLOAT_EQ(rest.Position.z, bindPose[3].z);
}

TEST(VatCrowdTests, OctahedralEncodingPrecisionBoundsForFloatHalfAndUnorm8)
{
    constexpr uint32_t kSamples = 2000u;
    constexpr float kGoldenAngle = 2.399963229728653f;
    double maxErrorDegF = 0.0;
    double maxErrorDeg16 = 0.0;
    double maxErrorDeg8 = 0.0;

    for (uint32_t i = 0; i < kSamples; ++i)
    {
        const float y = 1.0f - (static_cast<float>(i) + 0.5f) * (2.0f / static_cast<float>(kSamples));
        const float radius = std::sqrt(std::max(0.0f, 1.0f - y * y));
        const float theta = kGoldenAngle * static_cast<float>(i);
        const Vector3 n(std::cos(theta) * radius, y, std::sin(theta) * radius);

        const Vector2 enc = EncodeVatOctahedralNormal(n);
        const Vector3 decFloat = DecodeVatOctahedralNormal(enc);
        maxErrorDegF = std::max(maxErrorDegF, AngularErrorDegrees(n, decFloat));

        const Vector2 enc16(
            GameEngine::Mathematics::HalfToFloat(GameEngine::Mathematics::FloatToHalf(enc.x)),
            GameEngine::Mathematics::HalfToFloat(GameEngine::Mathematics::FloatToHalf(enc.y)));
        const Vector3 dec16 = DecodeVatOctahedralNormal(enc16);
        maxErrorDeg16 = std::max(maxErrorDeg16, AngularErrorDegrees(n, dec16));

        const Vector2 enc8(
            std::round(enc.x * 255.0f) / 255.0f,
            std::round(enc.y * 255.0f) / 255.0f);
        const Vector3 dec8 = DecodeVatOctahedralNormal(enc8);
        maxErrorDeg8 = std::max(maxErrorDeg8, AngularErrorDegrees(n, dec8));
    }

    EXPECT_LT(maxErrorDegF, 0.001);
    EXPECT_LT(maxErrorDeg16, 0.5);
    // Analytical worst-case 8-bit octahedral step at |x|=|y|=|z| is 3*sqrt(2)/255 rad (~0.953 deg).
    EXPECT_LT(maxErrorDeg8, 1.0);
}

TEST(VatCrowdTests, MultiClipAtlasIndexingLoopWraparoundAndClamping)
{
    const VatClipInput clipA = MakeWaveClip("idle", 4u, 4u, 1.0f, true, 0.0f);
    const VatClipInput clipB = MakeWaveClip("die", 4u, 5u, 2.0f, false, 10.0f);

    VatBakeOptions options;
    options.Format = VatTextureFormat::RGBA32F;
    options.PackingMode = VatPackingMode::PairedTextures;

    VatTextureAtlas atlas;
    std::string error;
    ASSERT_TRUE(BakeVertexAnimationTexture({clipA, clipB}, options, atlas, &error)) << error;
    ASSERT_EQ(atlas.Clips.size(), 2u);
    EXPECT_EQ(atlas.Clips[0].StartFrame, 0u);
    EXPECT_EQ(atlas.Clips[0].FrameCount, 4u);
    EXPECT_EQ(atlas.Clips[1].StartFrame, 4u);
    EXPECT_EQ(atlas.Clips[1].FrameCount, 5u);

    // Loop wraparound: negative time and > duration both wrap cleanly.
    const VatFrameCursor loopPos = ComputeVatFrameCursor(atlas.Clips[0], 1.75f, {0u, 0.0f, 1.0f, 1.0f});
    EXPECT_EQ(loopPos.FrameA, 3u);
    EXPECT_EQ(loopPos.FrameB, 0u);
    EXPECT_NEAR(loopPos.Blend, 0.0f, 1e-5f);

    const VatFrameCursor loopNeg = ComputeVatFrameCursor(atlas.Clips[0], -0.25f, {0u, 0.0f, 1.0f, 1.0f});
    EXPECT_EQ(loopNeg.FrameA, 3u);
    EXPECT_EQ(loopNeg.FrameB, 0u);
    EXPECT_NEAR(loopNeg.Blend, 0.0f, 1e-5f);

    // Clamped non-looping clip clamps cleanly at frame 0 and last frame.
    const VatFrameCursor clampLow = ComputeVatFrameCursor(atlas.Clips[1], -5.0f, {1u, 0.0f, 1.0f, 1.0f});
    EXPECT_EQ(clampLow.FrameA, 4u);
    EXPECT_EQ(clampLow.FrameB, 4u);
    EXPECT_FLOAT_EQ(clampLow.Blend, 0.0f);

    const VatFrameCursor clampHigh = ComputeVatFrameCursor(atlas.Clips[1], 10.0f, {1u, 0.0f, 1.0f, 1.0f});
    EXPECT_EQ(clampHigh.FrameA, 8u);
    EXPECT_EQ(clampHigh.FrameB, 8u);
    EXPECT_FLOAT_EQ(clampHigh.Blend, 0.0f);
}

TEST(VatCrowdTests, FrameInterpolationIsLinearBetweenAdjacentFrames)
{
    VatClipInput clip;
    clip.Name = "linear";
    clip.VertexCount = 1u;
    clip.FrameCount = 2u;
    clip.DurationSec = 1.0f;
    clip.Loop = false;
    clip.Positions = {Vector3(0.0f, 0.0f, 0.0f), Vector3(10.0f, -4.0f, 6.0f)};
    clip.Normals = {Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f)};

    VatBakeOptions options;
    options.Format = VatTextureFormat::RGBA32F;
    options.UseOctahedralNormals = false;

    VatTextureAtlas atlas;
    ASSERT_TRUE(BakeVertexAnimationTexture({clip}, options, atlas));

    const VatInstanceParams inst{0u, 0.0f, 1.0f, 1.0f};
    const VatSampleResult q25 = SampleVatVertex(atlas, 0u, 0.25f, inst);
    EXPECT_NEAR(q25.Position.x, 2.5f, 1e-5f);
    EXPECT_NEAR(q25.Position.y, -1.0f, 1e-5f);
    EXPECT_NEAR(q25.Position.z, 1.5f, 1e-5f);

    const VatSampleResult mid = SampleVatVertex(atlas, 0u, 0.5f, inst);
    EXPECT_NEAR(mid.Position.x, 5.0f, 1e-5f);
    EXPECT_NEAR(mid.Position.y, -2.0f, 1e-5f);
    EXPECT_NEAR(mid.Position.z, 3.0f, 1e-5f);
    EXPECT_NEAR(mid.Normal.x, 0.70710678f, 1e-4f);
    EXPECT_NEAR(mid.Normal.y, 0.70710678f, 1e-4f);
}

TEST(VatCrowdTests, SanitizesNonFiniteInputsAndRejectsInvalidClips)
{
    const float kNaN = std::numeric_limits<float>::quiet_NaN();
    const float kInf = std::numeric_limits<float>::infinity();

    VatTextureAtlas emptyAtlas;
    std::string error;
    EXPECT_FALSE(BakeVertexAnimationTexture({}, {}, emptyAtlas, &error));
    EXPECT_FALSE(error.empty());

    VatClipInput badClip;
    badClip.Name = "bad";
    badClip.VertexCount = 2u;
    badClip.FrameCount = 2u;
    badClip.Positions = {Vector3(0.0f, 0.0f, 0.0f)}; // wrong size
    EXPECT_FALSE(BakeVertexAnimationTexture({badClip}, {}, emptyAtlas, &error));

    VatClipInput dirty;
    dirty.Name = "dirty";
    dirty.VertexCount = 2u;
    dirty.FrameCount = 2u;
    dirty.DurationSec = kNaN;
    dirty.Positions = {
        Vector3(kNaN, 1.0f, kInf),
        Vector3(-kInf, 2.0f, 3.0f),
        Vector3(0.0f, 0.0f, 0.0f),
        Vector3(1.0f, 2.0f, 3.0f),
    };
    dirty.Normals = {
        Vector3(0.0f, 0.0f, 0.0f),
        Vector3(kNaN, kInf, 0.0f),
        Vector3(0.0f, 1.0f, 0.0f),
        Vector3(0.0f, -1.0f, 0.0f),
    };

    VatBakeOptions options;
    options.Format = VatTextureFormat::RGBA32F;
    VatTextureAtlas atlas;
    ASSERT_TRUE(BakeVertexAnimationTexture({dirty}, options, atlas, &error)) << error;
    EXPECT_TRUE(std::isfinite(atlas.BoundsMin.x));
    EXPECT_TRUE(std::isfinite(atlas.BoundsMax.x));

    const VatSampleResult s = SampleVatVertex(atlas, 0u, kNaN, {0u, kInf, kNaN, kNaN});
    EXPECT_TRUE(std::isfinite(s.Position.x));
    EXPECT_TRUE(std::isfinite(s.Position.y));
    EXPECT_TRUE(std::isfinite(s.Position.z));
    EXPECT_TRUE(std::isfinite(s.Normal.x));
    EXPECT_TRUE(std::isfinite(s.Normal.y));
    EXPECT_TRUE(std::isfinite(s.Normal.z));
    EXPECT_NEAR(s.Normal.Length(), 1.0f, 1e-4f);
}

TEST(VatCrowdTests, TenThousandInstanceBatchEvaluationIsFiniteAndDeterministic)
{
    const VatClipInput clipA = MakeWaveClip("idle", 16u, 8u, 1.0f, true, 0.0f);
    const VatClipInput clipB = MakeWaveClip("march", 16u, 12u, 1.5f, true, 2.5f);

    VatBakeOptions options;
    options.Format = VatTextureFormat::RGBA16F;
    options.PackingMode = VatPackingMode::PackedSingleAtlas;
    options.UseOctahedralNormals = true;

    VatTextureAtlas atlas;
    ASSERT_TRUE(BakeVertexAnimationTexture({clipA, clipB}, options, atlas));

    constexpr size_t kInstanceCount = 10000u;
    std::vector<VatInstanceParams> instances(kInstanceCount);
    for (size_t i = 0; i < kInstanceCount; ++i)
    {
        instances[i].ClipIndex = static_cast<uint32_t>(i & 1u);
        instances[i].PhaseOffset = static_cast<float>(i % 100u) * 0.017f;
        instances[i].PlaybackSpeed = 0.75f + static_cast<float>(i % 7u) * 0.1f;
        instances[i].BlendWeight = 1.0f;
    }

    std::vector<VatSampleResult> run1;
    std::vector<VatSampleResult> run2;
    SampleVatBatch(atlas, instances, 1.234f, 5u, run1);
    SampleVatBatch(atlas, instances, 1.234f, 5u, run2);

    ASSERT_EQ(run1.size(), kInstanceCount);
    ASSERT_EQ(run2.size(), kInstanceCount);
    for (size_t i = 0; i < kInstanceCount; ++i)
    {
        EXPECT_TRUE(std::isfinite(run1[i].Position.x));
        EXPECT_TRUE(std::isfinite(run1[i].Position.y));
        EXPECT_TRUE(std::isfinite(run1[i].Position.z));
        EXPECT_NEAR(run1[i].Normal.Length(), 1.0f, 1e-3f);
        EXPECT_FLOAT_EQ(run1[i].Position.x, run2[i].Position.x);
        EXPECT_FLOAT_EQ(run1[i].Position.y, run2[i].Position.y);
        EXPECT_FLOAT_EQ(run1[i].Position.z, run2[i].Position.z);
        EXPECT_FLOAT_EQ(run1[i].Normal.x, run2[i].Normal.x);
        EXPECT_FLOAT_EQ(run1[i].Normal.y, run2[i].Normal.y);
        EXPECT_FLOAT_EQ(run1[i].Normal.z, run2[i].Normal.z);
    }
}

TEST(VatCrowdSystemTests, ComponentIsTriviallyCopyableAndPacksCustom0)
{
    using GameEngine::Animation::PackVatCustom0;
    using GameEngine::Components::VatCrowd;
    using GameEngine::Mathematics::Vector4;

    static_assert(std::is_trivially_copyable_v<VatCrowd>);
    static_assert(std::is_standard_layout_v<VatCrowd>);

    VatCrowd crowd{};
    crowd.clipIndex = 3u;
    crowd.speed = 1.5f;
    crowd.timeOffset = 0.25f;
    crowd.frameCount = 30u;
    crowd.fps = 30.0f;
    crowd.looping = true;
    crowd.playing = true;

    const Vector4 packed = PackVatCustom0(crowd, 0.9f);
    EXPECT_NEAR(packed.x, 0.15f, 1e-5f); // wrapped (0.9 + 0.25) mod 1.0
    EXPECT_FLOAT_EQ(packed.y, 1.5f);
    EXPECT_FLOAT_EQ(packed.z, 1.0f);
    EXPECT_FLOAT_EQ(packed.w, 3.0f);

    crowd.playing = false;
    const Vector4 paused = PackVatCustom0(crowd, 0.2f);
    EXPECT_FLOAT_EQ(paused.y, 0.0f);
}

TEST(VatCrowdSystemTests, SystemTicksLoopingClampingAndPausedEntities)
{
    using GameEngine::Animation::VatCrowdSystem;
    using GameEngine::Components::VatCrowd;
    using GameEngine::Mathematics::Vector4;

    GameEngine::ECS::World world;
    VatCrowdSystem system;
    EXPECT_STREQ(system.GetName(), "VatCrowdSystem");

    const auto loopingEntity = world.CreateEntity();
    const auto clampedEntity = world.CreateEntity();
    const auto pausedEntity = world.CreateEntity();

    world.AddComponentImmediate(loopingEntity, VatCrowd{ 0u, 1.0f, 0.0f, 30u, 30.0f, true, true });
    world.AddComponentImmediate(clampedEntity, VatCrowd{ 1u, 2.0f, 0.0f, 30u, 30.0f, false, true });
    world.AddComponentImmediate(pausedEntity, VatCrowd{ 2u, 1.0f, 0.4f, 30u, 30.0f, true, false });

    // First frame registers entities at t = 0.
    system.Update(world, 0.25f);
    EXPECT_EQ(system.GetTrackedEntityCount(), 3u);
    EXPECT_FLOAT_EQ(system.GetEntityTime(loopingEntity), 0.0f);

    // Second frame advances active entities.
    system.Update(world, 0.6f);
    EXPECT_NEAR(system.GetEntityTime(loopingEntity), 0.6f, 1e-5f);
    EXPECT_NEAR(system.GetEntityTime(clampedEntity), 1.0f, 1e-5f); // 0.6 * 2.0 clamped to 1.0s
    EXPECT_FLOAT_EQ(system.GetEntityTime(pausedEntity), 0.0f);

    // Third frame wraps looping entity.
    system.Update(world, 0.6f);
    EXPECT_NEAR(system.GetEntityTime(loopingEntity), 0.2f, 1e-5f);

    Vector4 custom0{};
    ASSERT_TRUE(system.TryGetPackedCustom0(pausedEntity, custom0));
    EXPECT_NEAR(custom0.x, 0.4f, 1e-5f);
    EXPECT_FLOAT_EQ(custom0.y, 0.0f);
    EXPECT_FLOAT_EQ(custom0.w, 2.0f);

    world.DestroyEntityImmediate(pausedEntity);
    system.Update(world, 0.0f);
    EXPECT_EQ(system.GetTrackedEntityCount(), 2u);
    EXPECT_FALSE(system.TryGetPackedCustom0(pausedEntity, custom0));
}
