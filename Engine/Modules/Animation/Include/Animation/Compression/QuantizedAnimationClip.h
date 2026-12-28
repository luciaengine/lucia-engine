#pragma once

#include "Animation/AnimationClip.h"
#include "Animation/Compression/AnimationClipData.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Animation
{

struct AnimationPose;

/// 48-bit smallest-three quaternion packing.
/// Each word carries a 15-bit biased quantized component in bits [0..14] and
/// words 0 and 1 carry the 2-bit omitted largest-component index in bit 15.
struct PackedQuaternion48
{
    uint16_t Words[3] = {0u, 0u, 0u};
};
static_assert(sizeof(PackedQuaternion48) == 6u, "PackedQuaternion48 must remain exactly 48 bits");

/// Per-track 16-bit quantized 3-component value mapped linearly into [RangeMin, RangeMax].
struct QuantizedVec3
{
    uint16_t X = 0u;
    uint16_t Y = 0u;
    uint16_t Z = 0u;
};
static_assert(sizeof(QuantizedVec3) == 6u, "QuantizedVec3 must remain exactly 48 bits");

enum class QuantizedTrackEncoding : uint8_t
{
    Constant,
    Linear,
    Keyframed,
};

struct QuantizationOptions
{
    float PositionTolerance = 0.001f;
    float RotationToleranceRadians = 0.002f;
    float ScaleTolerance = 0.001f;
    float MorphTolerance = 0.001f;
    float TimeTolerance = 0.0005f;
    float CubicBakeSampleRate = 30.0f;
    bool EnableConstantFolding = true;
    bool EnableLinearFolding = true;
};

struct QuantizedTrack
{
    uint32_t BoneIndex = 0u;
    StringId TargetNameId = 0u;
    std::string TargetName;
    AnimPath Path = AnimPath::Translation;
    AnimInterp Interpolation = AnimInterp::Linear;
    AnimExtrapolation PreInfinity = AnimExtrapolation::Constant;
    AnimExtrapolation PostInfinity = AnimExtrapolation::Constant;
    QuantizedTrackEncoding Encoding = QuantizedTrackEncoding::Constant;

    float StartTime = 0.0f;
    float EndTime = 0.0f;
    uint32_t KeyCount = 0u;
    uint32_t DataOffset = 0u;
    uint32_t TimeOffset = 0u;
    bool UseFloatTimes = false;

    // Range metadata for quantized Translation, Scale, and MorphWeight tracks.
    Mathematics::Vector3 RangeMin{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 RangeMax{0.0f, 0.0f, 0.0f};

    // Exact endpoint payload used by Constant (index 0) and Linear (indices 0, 1) encodings.
    QuantizedVec3 EndpointVec[2]{};
    PackedQuaternion48 EndpointQuat[2]{};
    uint16_t EndpointMorph[2]{};
};

struct QuantizedCompressionReport
{
    size_t SourceBytes = 0u;
    size_t CompressedBytes = 0u;
    float CompressionRatio = 1.0f;
    float MaxTranslationError = 0.0f;
    float MaxRotationErrorRadians = 0.0f;
    float MaxScaleError = 0.0f;
    float MaxMorphError = 0.0f;
    uint32_t ConstantTrackCount = 0u;
    uint32_t LinearTrackCount = 0u;
    uint32_t KeyframedTrackCount = 0u;
};

struct QuantizedAnimationClip
{
    float Duration = 0.0f;
    std::vector<QuantizedTrack> Tracks;
    std::vector<QuantizedVec3> Vec3Keys;
    std::vector<PackedQuaternion48> RotationKeys;
    std::vector<uint16_t> MorphKeys;
    std::vector<uint16_t> QuantizedTimes;
    std::vector<float> FloatTimes;

    size_t GetPayloadBytes() const;
    size_t GetMemoryUsage() const;
};

/// Pack a unit quaternion into 48 bits using the smallest-three representation.
PackedQuaternion48 PackQuaternion48(const Mathematics::Quaternion& rotation);

/// Unpack a 48-bit smallest-three quaternion into a normalized unit quaternion.
Mathematics::Quaternion UnpackQuaternion48(const PackedQuaternion48& packed);

/// Compress authoring animation channels with constant/linear track folding,
/// RDP key reduction, 48-bit smallest-three rotation packing, and 16-bit
/// per-track min/max quantized translation/scale/morph streams.
QuantizedAnimationClip CompressClip(std::span<const AnimChannel> channels,
                                    const QuantizationOptions& options = {});

/// Compress an immutable AnimationClipData snapshot using the same pipeline.
QuantizedAnimationClip CompressClip(const AnimationClipData& source,
                                    const QuantizationOptions& options = {});

/// Sample a single track from a quantized clip.
/// Output format matches AnimationClipData::Sample:
///   Translation: (x, y, z, 0)
///   Rotation:    (x, y, z, w)
///   Scale:       (x, y, z, 0)
///   MorphWeight: (w, 0, 0, 0)
bool SampleQuantizedClip(const QuantizedAnimationClip& clip,
                         size_t trackIndex,
                         float time,
                         Mathematics::Vector4& outValue);

/// Sample all bone TRS tracks of a quantized clip into outPose (preserving
/// untouched bones already stored in outPose).
bool SampleQuantizedClipPose(const QuantizedAnimationClip& clip,
                             float time,
                             AnimationPose& outPose);

/// Evaluate round-trip compression fidelity against original authoring channels.
QuantizedCompressionReport VerifyQuantizedClipFidelity(std::span<const AnimChannel> sourceChannels,
                                                       const QuantizedAnimationClip& compressed,
                                                       uint32_t samplesPerTrack = 64u);

} // namespace GameEngine::Animation
