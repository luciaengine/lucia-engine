#include <gtest/gtest.h>

#include "Animation/AnimationPose.h"
#include "Animation/Compression/AnimationClipData.h"
#include "Animation/Compression/QuantizedAnimationClip.h"
#include "Animation/QuaternionMath.h"
#include "Mathematics/Angle.h"

#include <cmath>
#include <vector>

using namespace GameEngine::Animation;
using GameEngine::Mathematics::Quaternion;
using GameEngine::Mathematics::ToRadians;
using GameEngine::Mathematics::Vector3;
using GameEngine::Mathematics::Vector4;

namespace
{
AnimKeyframe MakeKey(float time, const Vector3& t, const Quaternion& r, const Vector3& s)
{
    AnimKeyframe key{};
    key.time = time;
    key.translation[0] = t.x;
    key.translation[1] = t.y;
    key.translation[2] = t.z;
    const glm::quat& g = r.GetGLM();
    key.rotation[0] = g.x;
    key.rotation[1] = g.y;
    key.rotation[2] = g.z;
    key.rotation[3] = g.w;
    key.scale[0] = s.x;
    key.scale[1] = s.y;
    key.scale[2] = s.z;
    return key;
}
} // namespace

TEST(QuantizedAnimationClipTests, SmallestThree48BitRoundTripsAllOmittedQuadrants)
{
    const std::vector<Quaternion> rotations = {
        Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), ToRadians(140.0f)), // largest X
        Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), ToRadians(150.0f)), // largest Y
        Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), ToRadians(160.0f)), // largest Z
        Quaternion::FromAxisAngle(Vector3(1.0f, 1.0f, 0.0f).Normalize(), ToRadians(25.0f)), // largest W
        Quaternion(-0.9238795f, 0.0f, -0.3826834f, 0.0f), // negative hemisphere
    };

    for (const Quaternion& q : rotations)
    {
        const PackedQuaternion48 packed = PackQuaternion48(q);
        static_assert(sizeof(packed) == 6u);
        const Quaternion unpacked = UnpackQuaternion48(packed);
        EXPECT_LT(AngleBetweenRadians(q, unpacked), 0.0005f);
    }
}

TEST(QuantizedAnimationClipTests, FoldsConstantAndLinearTracksWithBoundedError)
{
    AnimChannel constantPos{};
    constantPos.boneIndex = 0u;
    constantPos.path = AnimPath::Translation;
    constantPos.interp = AnimInterp::Linear;

    AnimChannel linearScale{};
    linearScale.boneIndex = 0u;
    linearScale.path = AnimPath::Scale;
    linearScale.interp = AnimInterp::Linear;

    AnimChannel curvedRot{};
    curvedRot.boneIndex = 1u;
    curvedRot.path = AnimPath::Rotation;
    curvedRot.interp = AnimInterp::Linear;

    AnimChannel linearMorph{};
    linearMorph.boneIndex = 0u;
    linearMorph.path = AnimPath::MorphWeight;
    linearMorph.interp = AnimInterp::Linear;

    constexpr uint32_t kKeyCount = 120u;
    for (uint32_t i = 0u; i < kKeyCount; ++i)
    {
        const float alpha = static_cast<float>(i) / static_cast<float>(kKeyCount - 1u);
        const float t = alpha * 4.0f;
        const float angle = std::sin(alpha * 6.2831853f) * 0.9f;
        const float morphVal = alpha;
        AnimKeyframe morphKey = MakeKey(t, Vector3(morphVal, 0.0f, 0.0f), Quaternion::Identity(), Vector3(1.0f, 1.0f, 1.0f));

        constantPos.keys.push_back(MakeKey(t, Vector3(1.5f, -2.25f, 0.75f), Quaternion::Identity(), Vector3(1.0f, 1.0f, 1.0f)));
        linearScale.keys.push_back(MakeKey(t, Vector3(0.0f, 0.0f, 0.0f), Quaternion::Identity(),
                                           Vector3(1.0f + alpha, 1.0f + 0.5f * alpha, 1.0f)));
        curvedRot.keys.push_back(MakeKey(t, Vector3(0.0f, 0.0f, 0.0f),
                                         Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), angle),
                                         Vector3(1.0f, 1.0f, 1.0f)));
        linearMorph.keys.push_back(morphKey);
    }

    const std::vector<AnimChannel> channels = {constantPos, linearScale, curvedRot, linearMorph};
    QuantizationOptions options{};
    options.PositionTolerance = 0.001f;
    options.ScaleTolerance = 0.001f;
    options.RotationToleranceRadians = 0.005f;
    options.MorphTolerance = 0.001f;

    const QuantizedAnimationClip compressed = CompressClip(channels, options);
    ASSERT_EQ(compressed.Tracks.size(), 4u);
    EXPECT_EQ(compressed.Tracks[0].Encoding, QuantizedTrackEncoding::Constant);
    EXPECT_EQ(compressed.Tracks[1].Encoding, QuantizedTrackEncoding::Linear);
    EXPECT_EQ(compressed.Tracks[2].Encoding, QuantizedTrackEncoding::Keyframed);
    EXPECT_EQ(compressed.Tracks[3].Encoding, QuantizedTrackEncoding::Linear);

    const QuantizedCompressionReport report = VerifyQuantizedClipFidelity(channels, compressed, 128u);
    EXPECT_GT(report.CompressionRatio, 4.0f);
    EXPECT_LE(report.MaxTranslationError, 0.002f);
    EXPECT_LE(report.MaxScaleError, 0.002f);
    EXPECT_LE(report.MaxRotationErrorRadians, 0.008f);
    EXPECT_LE(report.MaxMorphError, 0.002f);
    EXPECT_EQ(report.ConstantTrackCount, 1u);
    EXPECT_EQ(report.LinearTrackCount, 2u);
    EXPECT_EQ(report.KeyframedTrackCount, 1u);

    AnimationPose pose;
    pose.Resize(2u);
    EXPECT_TRUE(SampleQuantizedClipPose(compressed, 2.0f, pose));
    EXPECT_NEAR(pose.Positions[0].x, 1.5f, 0.002f);
    EXPECT_NEAR(pose.Scales[0].x, 1.5f, 0.002f);
}

TEST(QuantizedAnimationClipTests, CompressesFromAnimationClipDataSnapshot)
{
    AnimChannel channel{};
    channel.boneIndex = 0u;
    channel.path = AnimPath::Translation;
    channel.interp = AnimInterp::Linear;
    for (uint32_t i = 0u; i < 64u; ++i)
    {
        const float t = static_cast<float>(i) / 30.0f;
        channel.keys.push_back(MakeKey(t, Vector3(std::sin(t), std::cos(t), 0.25f * t),
                                       Quaternion::Identity(), Vector3(1.0f, 1.0f, 1.0f)));
    }

    const auto clipData = AnimationClipData::Build(std::span(&channel, 1u));
    ASSERT_TRUE(clipData);

    const QuantizedAnimationClip compressed = CompressClip(*clipData);
    ASSERT_EQ(compressed.Tracks.size(), 1u);

    Vector4 expected;
    Vector4 actual;
    ASSERT_TRUE(clipData->Sample(clipData->Tracks()[0], 1.0f, expected));
    ASSERT_TRUE(SampleQuantizedClip(compressed, 0u, 1.0f, actual));
    EXPECT_NEAR(actual.x, expected.x, 0.005f);
    EXPECT_NEAR(actual.y, expected.y, 0.005f);
    EXPECT_NEAR(actual.z, expected.z, 0.005f);
}
