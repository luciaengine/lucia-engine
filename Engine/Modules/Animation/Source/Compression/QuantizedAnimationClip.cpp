#include "Animation/Compression/QuantizedAnimationClip.h"

#include "Animation/AnimationPose.h"
#include "Animation/QuaternionMath.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::Animation
{
namespace
{
constexpr float kMaxSmallComponent = 0.7071067811865475244f; // 1 / sqrt(2)
constexpr int32_t kQuant15Max = 16383;
constexpr uint16_t kQuant15Mask = 0x7FFFu;
constexpr uint16_t kOmittedIndexBit = 0x8000u;
constexpr float kQuant16Max = 65535.0f;
constexpr float kRangeEpsilon = 1e-8f;
constexpr uint32_t kMaxBakedSamplesPerTrack = 16384u;

struct DenseSample
{
    float Time = 0.0f;
    Mathematics::Vector3 Vec{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion Rot = Mathematics::Quaternion::Identity();
    float Morph = 0.0f;
    AnimInterp SegmentInterp = AnimInterp::Linear;
};

uint16_t QuantizeScalar16(float value, float minVal, float maxVal)
{
    const float span = maxVal - minVal;
    if (span <= kRangeEpsilon || !std::isfinite(span))
        return 0u;
    const float normalized = Math::Clamp01((value - minVal) / span);
    const float rounded = std::round(normalized * kQuant16Max);
    return static_cast<uint16_t>(std::clamp(rounded, 0.0f, kQuant16Max));
}

float DequantizeScalar16(uint16_t quantized, float minVal, float maxVal)
{
    const float span = maxVal - minVal;
    if (span <= kRangeEpsilon)
        return minVal;
    return minVal + (static_cast<float>(quantized) / kQuant16Max) * span;
}

QuantizedVec3 QuantizeVec3(const Mathematics::Vector3& value,
                           const Mathematics::Vector3& minVal,
                           const Mathematics::Vector3& maxVal)
{
    QuantizedVec3 out{};
    out.X = QuantizeScalar16(value.x, minVal.x, maxVal.x);
    out.Y = QuantizeScalar16(value.y, minVal.y, maxVal.y);
    out.Z = QuantizeScalar16(value.z, minVal.z, maxVal.z);
    return out;
}

Mathematics::Vector3 DequantizeVec3(const QuantizedVec3& quantized,
                                    const Mathematics::Vector3& minVal,
                                    const Mathematics::Vector3& maxVal)
{
    return Mathematics::Vector3(
        DequantizeScalar16(quantized.X, minVal.x, maxVal.x),
        DequantizeScalar16(quantized.Y, minVal.y, maxVal.y),
        DequantizeScalar16(quantized.Z, minVal.z, maxVal.z));
}

uint16_t QuantizeTime16(float time, float startTime, float endTime)
{
    return QuantizeScalar16(time, startTime, endTime);
}

float DequantizeTime16(uint16_t quantized, float startTime, float endTime)
{
    return DequantizeScalar16(quantized, startTime, endTime);
}

float ReadTrackTime(const QuantizedAnimationClip& clip, const QuantizedTrack& track, uint32_t localIndex)
{
    if (track.UseFloatTimes)
        return clip.FloatTimes[track.TimeOffset + localIndex];
    return DequantizeTime16(clip.QuantizedTimes[track.TimeOffset + localIndex], track.StartTime, track.EndTime);
}

Mathematics::Vector3 LerpVec3(const Mathematics::Vector3& a, const Mathematics::Vector3& b, float t)
{
    return Mathematics::Vector3(
        Math::Lerp(a.x, b.x, t),
        Math::Lerp(a.y, b.y, t),
        Math::Lerp(a.z, b.z, t));
}

float EvalCubicHermite(float v0, float outTan, float outWt,
                       float v1, float inTan, float inWt,
                       float dt, float alpha)
{
    const float c0 = v0 + outTan * (dt * std::clamp(outWt, 0.05f, 0.49f));
    const float c1 = v1 - inTan * (dt * std::clamp(inWt, 0.05f, 0.49f));
    const float inv = 1.0f - alpha;
    return inv * inv * inv * v0 +
           3.0f * inv * inv * alpha * c0 +
           3.0f * inv * alpha * alpha * c1 +
           alpha * alpha * alpha * v1;
}

DenseSample SampleAuthoringChannel(const AnimChannel& channel, float time)
{
    DenseSample sample{};
    sample.Time = time;
    if (channel.keys.empty())
        return sample;

    auto readSampleAtKey = [&channel](const AnimKeyframe& key) -> DenseSample
    {
        DenseSample s{};
        s.Time = key.time;
        s.SegmentInterp = key.hasSegmentInterpOverride ? key.segmentInterp : channel.interp;
        if (channel.path == AnimPath::Translation)
        {
            s.Vec = Mathematics::Vector3(key.translation[0], key.translation[1], key.translation[2]);
        }
        else if (channel.path == AnimPath::Scale)
        {
            s.Vec = Mathematics::Vector3(key.scale[0], key.scale[1], key.scale[2]);
        }
        else if (channel.path == AnimPath::Rotation)
        {
            s.Rot = Mathematics::Quaternion(key.rotation[3], key.rotation[0], key.rotation[1], key.rotation[2]).Normalized();
        }
        else
        {
            s.Morph = key.translation[0];
        }
        return s;
    };

    const auto& keys = channel.keys;
    if (keys.size() == 1u || time <= keys.front().time)
        return readSampleAtKey(keys.front());
    if (time >= keys.back().time)
        return readSampleAtKey(keys.back());

    auto it = std::lower_bound(keys.begin(), keys.end(), time,
                               [](const AnimKeyframe& key, float t) { return key.time < t; });
    const size_t secondIdx = static_cast<size_t>(std::distance(keys.begin(), it));
    const size_t firstIdx = secondIdx > 0u ? secondIdx - 1u : 0u;
    const AnimKeyframe& k0 = keys[firstIdx];
    const AnimKeyframe& k1 = keys[secondIdx];
    const float dt = k1.time - k0.time;
    const AnimInterp interp = k0.hasSegmentInterpOverride ? k0.segmentInterp : channel.interp;
    if (dt <= 0.0f || interp == AnimInterp::Step)
        return readSampleAtKey(k0);

    const float alpha = Math::Clamp01((time - k0.time) / dt);
    const DenseSample s0 = readSampleAtKey(k0);
    const DenseSample s1 = readSampleAtKey(k1);
    sample.SegmentInterp = interp;

    if (interp == AnimInterp::CubicSpline)
    {
        if (channel.path == AnimPath::Translation)
        {
            for (uint32_t c = 0u; c < 3u; ++c)
                sample.Vec[c] = EvalCubicHermite(k0.translation[c], k0.outTangent[c], k0.outWeight[c],
                                                 k1.translation[c], k1.inTangent[c], k1.inWeight[c], dt, alpha);
        }
        else if (channel.path == AnimPath::Scale)
        {
            for (uint32_t c = 0u; c < 3u; ++c)
                sample.Vec[c] = EvalCubicHermite(k0.scale[c], k0.outTangent[c], k0.outWeight[c],
                                                 k1.scale[c], k1.inTangent[c], k1.inWeight[c], dt, alpha);
        }
        else if (channel.path == AnimPath::Rotation)
        {
            Mathematics::Vector4 comps{};
            for (uint32_t c = 0u; c < 4u; ++c)
                comps[c] = EvalCubicHermite(k0.rotation[c], k0.outTangent[c], k0.outWeight[c],
                                            k1.rotation[c], k1.inTangent[c], k1.inWeight[c], dt, alpha);
            sample.Rot = Mathematics::Quaternion(comps[3], comps[0], comps[1], comps[2]).Normalized();
        }
        else
        {
            sample.Morph = EvalCubicHermite(k0.translation[0], k0.outTangent[0], k0.outWeight[0],
                                            k1.translation[0], k1.inTangent[0], k1.inWeight[0], dt, alpha);
        }
        return sample;
    }

    if (channel.path == AnimPath::Rotation)
        sample.Rot = SlerpShort(s0.Rot, s1.Rot, alpha);
    else if (channel.path == AnimPath::MorphWeight)
        sample.Morph = Math::Lerp(s0.Morph, s1.Morph, alpha);
    else
        sample.Vec = LerpVec3(s0.Vec, s1.Vec, alpha);
    return sample;
}

std::vector<DenseSample> FlattenChannel(const AnimChannel& channel, const QuantizationOptions& options)
{
    std::vector<DenseSample> samples;
    if (channel.keys.empty())
        return samples;

    bool hasCubic = false;
    for (const AnimKeyframe& key : channel.keys)
    {
        const AnimInterp interp = key.hasSegmentInterpOverride ? key.segmentInterp : channel.interp;
        if (interp == AnimInterp::CubicSpline)
        {
            hasCubic = true;
            break;
        }
    }

    if (!hasCubic)
    {
        samples.reserve(channel.keys.size());
        for (const AnimKeyframe& key : channel.keys)
        {
            DenseSample s{};
            s.Time = key.time;
            s.SegmentInterp = key.hasSegmentInterpOverride ? key.segmentInterp : channel.interp;
            if (channel.path == AnimPath::Translation)
                s.Vec = Mathematics::Vector3(key.translation[0], key.translation[1], key.translation[2]);
            else if (channel.path == AnimPath::Scale)
                s.Vec = Mathematics::Vector3(key.scale[0], key.scale[1], key.scale[2]);
            else if (channel.path == AnimPath::Rotation)
                s.Rot = Mathematics::Quaternion(key.rotation[3], key.rotation[0], key.rotation[1], key.rotation[2]).Normalized();
            else
                s.Morph = key.translation[0];
            samples.push_back(s);
        }
        return samples;
    }

    // Bake cubic segments uniformly while retaining original key timestamps so discontinuities stay crisp.
    const float startTime = channel.keys.front().time;
    const float endTime = channel.keys.back().time;
    const float duration = std::max(0.0f, endTime - startTime);
    const float sampleRate = std::clamp(options.CubicBakeSampleRate, 1.0f, 240.0f);
    const uint32_t uniformCount = duration > 0.0f
        ? std::min(kMaxBakedSamplesPerTrack, static_cast<uint32_t>(std::ceil(duration * sampleRate)) + 1u)
        : 1u;

    std::vector<float> times;
    times.reserve(uniformCount + channel.keys.size());
    for (uint32_t i = 0u; i < uniformCount; ++i)
    {
        const float alpha = (uniformCount > 1u) ? static_cast<float>(i) / static_cast<float>(uniformCount - 1u) : 0.0f;
        times.push_back(Math::Lerp(startTime, endTime, alpha));
    }
    for (const AnimKeyframe& key : channel.keys)
        times.push_back(key.time);
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end(),
                            [](float a, float b) { return std::abs(a - b) <= 1e-6f; }),
                times.end());

    samples.reserve(times.size());
    for (float t : times)
    {
        DenseSample s = SampleAuthoringChannel(channel, t);
        if (s.SegmentInterp == AnimInterp::CubicSpline)
            s.SegmentInterp = AnimInterp::Linear;
        samples.push_back(s);
    }
    return samples;
}

float SampleError(const DenseSample& first, const DenseSample& second, const DenseSample& mid, AnimPath path)
{
    const float dt = second.Time - first.Time;
    const float alpha = dt > 1e-7f ? Math::Clamp01((mid.Time - first.Time) / dt) : 0.0f;
    if (first.SegmentInterp == AnimInterp::Step)
    {
        if (path == AnimPath::Rotation)
            return AngleBetweenRadians(first.Rot, mid.Rot);
        if (path == AnimPath::MorphWeight)
            return std::abs(first.Morph - mid.Morph);
        return (first.Vec - mid.Vec).Length();
    }
    if (path == AnimPath::Rotation)
    {
        const Mathematics::Quaternion interp = SlerpShort(first.Rot, second.Rot, alpha);
        return AngleBetweenRadians(interp, mid.Rot);
    }
    if (path == AnimPath::MorphWeight)
        return std::abs(Math::Lerp(first.Morph, second.Morph, alpha) - mid.Morph);
    return (LerpVec3(first.Vec, second.Vec, alpha) - mid.Vec).Length();
}

float ToleranceForPath(AnimPath path, const QuantizationOptions& options)
{
    switch (path)
    {
        case AnimPath::Translation: return std::max(0.0f, options.PositionTolerance);
        case AnimPath::Rotation:    return std::max(0.0f, options.RotationToleranceRadians);
        case AnimPath::Scale:       return std::max(0.0f, options.ScaleTolerance);
        case AnimPath::MorphWeight: return std::max(0.0f, options.MorphTolerance);
    }
    return 0.0f;
}

bool IsTrackConstant(const std::vector<DenseSample>& samples, AnimPath path, float tolerance)
{
    if (samples.size() <= 1u)
        return true;
    const DenseSample& ref = samples.front();
    for (size_t i = 1u; i < samples.size(); ++i)
    {
        const DenseSample& cur = samples[i];
        if (path == AnimPath::Rotation)
        {
            if (AngleBetweenRadians(ref.Rot, cur.Rot) > tolerance)
                return false;
        }
        else if (path == AnimPath::MorphWeight)
        {
            if (std::abs(ref.Morph - cur.Morph) > tolerance)
                return false;
        }
        else if ((ref.Vec - cur.Vec).Length() > tolerance)
        {
            return false;
        }
    }
    return true;
}

bool IsTrackLinear(const std::vector<DenseSample>& samples, AnimPath path, float tolerance)
{
    if (samples.size() <= 2u)
        return true;
    const DenseSample& first = samples.front();
    const DenseSample& last = samples.back();
    if (first.SegmentInterp == AnimInterp::Step)
        return false;
    for (size_t i = 1u; i + 1u < samples.size(); ++i)
    {
        if (samples[i].SegmentInterp == AnimInterp::Step)
            return false;
        if (SampleError(first, last, samples[i], path) > tolerance)
            return false;
    }
    return true;
}

void ReduceKeysRdp(const std::vector<DenseSample>& samples,
                   AnimPath path,
                   float tolerance,
                   std::vector<uint8_t>& keepMask,
                   size_t startIdx,
                   size_t endIdx)
{
    if (endIdx <= startIdx + 1u)
        return;

    float maxErr = -1.0f;
    size_t maxIdx = startIdx;
    for (size_t i = startIdx + 1u; i < endIdx; ++i)
    {
        const float err = SampleError(samples[startIdx], samples[endIdx], samples[i], path);
        if (err > maxErr)
        {
            maxErr = err;
            maxIdx = i;
        }
    }

    if (maxErr > tolerance && maxIdx > startIdx && maxIdx < endIdx)
    {
        keepMask[maxIdx] = 1u;
        ReduceKeysRdp(samples, path, tolerance, keepMask, startIdx, maxIdx);
        ReduceKeysRdp(samples, path, tolerance, keepMask, maxIdx, endIdx);
    }
}

void ComputeVec3Bounds(const std::vector<DenseSample>& samples,
                       Mathematics::Vector3& outMin,
                       Mathematics::Vector3& outMax)
{
    outMin = samples.front().Vec;
    outMax = samples.front().Vec;
    for (size_t i = 1u; i < samples.size(); ++i)
    {
        outMin.x = std::min(outMin.x, samples[i].Vec.x);
        outMin.y = std::min(outMin.y, samples[i].Vec.y);
        outMin.z = std::min(outMin.z, samples[i].Vec.z);
        outMax.x = std::max(outMax.x, samples[i].Vec.x);
        outMax.y = std::max(outMax.y, samples[i].Vec.y);
        outMax.z = std::max(outMax.z, samples[i].Vec.z);
    }
}

void ComputeMorphBounds(const std::vector<DenseSample>& samples,
                        Mathematics::Vector3& outMin,
                        Mathematics::Vector3& outMax)
{
    float minVal = samples.front().Morph;
    float maxVal = samples.front().Morph;
    for (size_t i = 1u; i < samples.size(); ++i)
    {
        minVal = std::min(minVal, samples[i].Morph);
        maxVal = std::max(maxVal, samples[i].Morph);
    }
    outMin = Mathematics::Vector3(minVal, 0.0f, 0.0f);
    outMax = Mathematics::Vector3(maxVal, 0.0f, 0.0f);
}

Mathematics::Vector4 PackOutputValue(AnimPath path,
                                     const Mathematics::Vector3& vec,
                                     const Mathematics::Quaternion& rot,
                                     float morph)
{
    if (path == AnimPath::Rotation)
    {
        const glm::quat& g = rot.GetGLM();
        return Mathematics::Vector4(g.x, g.y, g.z, g.w);
    }
    if (path == AnimPath::MorphWeight)
        return Mathematics::Vector4(morph, 0.0f, 0.0f, 0.0f);
    return Mathematics::Vector4(vec.x, vec.y, vec.z, 0.0f);
}

} // namespace

size_t QuantizedAnimationClip::GetPayloadBytes() const
{
    return Vec3Keys.size() * sizeof(QuantizedVec3) +
           RotationKeys.size() * sizeof(PackedQuaternion48) +
           MorphKeys.size() * sizeof(uint16_t) +
           QuantizedTimes.size() * sizeof(uint16_t) +
           FloatTimes.size() * sizeof(float);
}

size_t QuantizedAnimationClip::GetMemoryUsage() const
{
    size_t bytes = sizeof(*this) +
                   Tracks.capacity() * sizeof(QuantizedTrack) +
                   Vec3Keys.capacity() * sizeof(QuantizedVec3) +
                   RotationKeys.capacity() * sizeof(PackedQuaternion48) +
                   MorphKeys.capacity() * sizeof(uint16_t) +
                   QuantizedTimes.capacity() * sizeof(uint16_t) +
                   FloatTimes.capacity() * sizeof(float);
    for (const QuantizedTrack& track : Tracks)
        bytes += track.TargetName.capacity();
    return bytes;
}

PackedQuaternion48 PackQuaternion48(const Mathematics::Quaternion& rotation)
{
    const glm::quat g = rotation.Normalized().GetGLM();
    Mathematics::Vector4 comps(g.x, g.y, g.z, g.w);

    uint32_t largestIdx = 0u;
    float largestAbs = std::abs(comps[0]);
    for (uint32_t i = 1u; i < 4u; ++i)
    {
        const float absVal = std::abs(comps[i]);
        if (absVal > largestAbs)
        {
            largestAbs = absVal;
            largestIdx = i;
        }
    }

    if (comps[largestIdx] < 0.0f)
    {
        for (uint32_t i = 0u; i < 4u; ++i)
            comps[i] = -comps[i];
    }

    PackedQuaternion48 packed{};
    uint32_t outSlot = 0u;
    for (uint32_t i = 0u; i < 4u; ++i)
    {
        if (i == largestIdx)
            continue;
        const float scaled = (comps[i] / kMaxSmallComponent) * static_cast<float>(kQuant15Max);
        const int32_t clamped = std::clamp(static_cast<int32_t>(std::lround(scaled)), -kQuant15Max, kQuant15Max);
        const uint16_t biased = static_cast<uint16_t>(clamped + kQuant15Max);
        packed.Words[outSlot++] = biased & kQuant15Mask;
    }

    packed.Words[0] |= static_cast<uint16_t>((largestIdx & 1u) ? kOmittedIndexBit : 0u);
    packed.Words[1] |= static_cast<uint16_t>(((largestIdx >> 1u) & 1u) ? kOmittedIndexBit : 0u);
    return packed;
}

Mathematics::Quaternion UnpackQuaternion48(const PackedQuaternion48& packed)
{
    const uint32_t largestIdx =
        ((packed.Words[0] & kOmittedIndexBit) ? 1u : 0u) |
        ((packed.Words[1] & kOmittedIndexBit) ? 2u : 0u);

    Mathematics::Vector3 small{};
    float sumSq = 0.0f;
    for (uint32_t i = 0u; i < 3u; ++i)
    {
        const int32_t raw = static_cast<int32_t>(packed.Words[i] & kQuant15Mask) - kQuant15Max;
        const float value = (static_cast<float>(raw) / static_cast<float>(kQuant15Max)) * kMaxSmallComponent;
        small[i] = value;
        sumSq += value * value;
    }

    const float omitted = std::sqrt(std::max(0.0f, 1.0f - sumSq));
    Mathematics::Vector4 comps{};
    uint32_t inSlot = 0u;
    for (uint32_t i = 0u; i < 4u; ++i)
        comps[i] = (i == largestIdx) ? omitted : small[inSlot++];

    return Mathematics::Quaternion(comps[3], comps[0], comps[1], comps[2]).Normalized();
}

QuantizedAnimationClip CompressClip(std::span<const AnimChannel> channels,
                                    const QuantizationOptions& options)
{
    QuantizedAnimationClip result;
    result.Tracks.reserve(channels.size());

    for (const AnimChannel& channel : channels)
    {
        if (channel.keys.empty())
            continue;

        std::vector<DenseSample> samples = FlattenChannel(channel, options);
        if (samples.empty())
            continue;

        QuantizedTrack track{};
        track.BoneIndex = channel.boneIndex;
        track.TargetNameId = channel.targetNameId;
        track.TargetName = channel.targetName;
        track.Path = channel.path;
        track.Interpolation = channel.interp == AnimInterp::CubicSpline ? AnimInterp::Linear : channel.interp;
        track.PreInfinity = channel.preInfinity;
        track.PostInfinity = channel.postInfinity;
        track.StartTime = samples.front().Time;
        track.EndTime = samples.back().Time;
        result.Duration = std::max(result.Duration, track.EndTime);

        const float tolerance = ToleranceForPath(channel.path, options);
        if (channel.path == AnimPath::MorphWeight)
            ComputeMorphBounds(samples, track.RangeMin, track.RangeMax);
        else if (channel.path != AnimPath::Rotation)
            ComputeVec3Bounds(samples, track.RangeMin, track.RangeMax);

        if (options.EnableConstantFolding && IsTrackConstant(samples, channel.path, tolerance))
        {
            track.Encoding = QuantizedTrackEncoding::Constant;
            track.KeyCount = 1u;
            if (channel.path == AnimPath::Rotation)
            {
                track.EndpointQuat[0] = PackQuaternion48(samples.front().Rot);
            }
            else if (channel.path == AnimPath::MorphWeight)
            {
                track.EndpointMorph[0] = QuantizeScalar16(samples.front().Morph, track.RangeMin.x, track.RangeMax.x);
            }
            else
            {
                track.EndpointVec[0] = QuantizeVec3(samples.front().Vec, track.RangeMin, track.RangeMax);
            }
            result.Tracks.push_back(std::move(track));
            continue;
        }

        if (options.EnableLinearFolding &&
            track.Interpolation == AnimInterp::Linear &&
            IsTrackLinear(samples, channel.path, tolerance))
        {
            track.Encoding = QuantizedTrackEncoding::Linear;
            track.KeyCount = 2u;
            if (channel.path == AnimPath::Rotation)
            {
                track.EndpointQuat[0] = PackQuaternion48(samples.front().Rot);
                track.EndpointQuat[1] = PackQuaternion48(samples.back().Rot);
            }
            else if (channel.path == AnimPath::MorphWeight)
            {
                track.EndpointMorph[0] = QuantizeScalar16(samples.front().Morph, track.RangeMin.x, track.RangeMax.x);
                track.EndpointMorph[1] = QuantizeScalar16(samples.back().Morph, track.RangeMin.x, track.RangeMax.x);
            }
            else
            {
                track.EndpointVec[0] = QuantizeVec3(samples.front().Vec, track.RangeMin, track.RangeMax);
                track.EndpointVec[1] = QuantizeVec3(samples.back().Vec, track.RangeMin, track.RangeMax);
            }
            result.Tracks.push_back(std::move(track));
            continue;
        }

        std::vector<uint8_t> keepMask(samples.size(), 0u);
        keepMask.front() = 1u;
        keepMask.back() = 1u;
        if (track.Interpolation == AnimInterp::Step)
        {
            for (size_t i = 1u; i + 1u < samples.size(); ++i)
                keepMask[i] = 1u;
        }
        else
        {
            // Keep explicit per-key step boundaries intact during reduction.
            size_t runStart = 0u;
            for (size_t i = 0u; i + 1u < samples.size(); ++i)
            {
                if (samples[i].SegmentInterp == AnimInterp::Step)
                {
                    keepMask[i] = 1u;
                    keepMask[i + 1u] = 1u;
                    ReduceKeysRdp(samples, channel.path, tolerance, keepMask, runStart, i);
                    runStart = i + 1u;
                }
            }
            ReduceKeysRdp(samples, channel.path, tolerance, keepMask, runStart, samples.size() - 1u);
        }

        std::vector<DenseSample> reduced;
        reduced.reserve(samples.size());
        for (size_t i = 0u; i < samples.size(); ++i)
        {
            if (keepMask[i] != 0u)
                reduced.push_back(samples[i]);
        }

        if (channel.path == AnimPath::MorphWeight)
            ComputeMorphBounds(reduced, track.RangeMin, track.RangeMax);
        else if (channel.path != AnimPath::Rotation)
            ComputeVec3Bounds(reduced, track.RangeMin, track.RangeMax);

        track.Encoding = QuantizedTrackEncoding::Keyframed;
        track.KeyCount = static_cast<uint32_t>(reduced.size());
        const float timeSpan = std::max(0.0f, track.EndTime - track.StartTime);
        const float maxTimeQuantError = 0.5f * timeSpan / kQuant16Max;
        track.UseFloatTimes = (options.TimeTolerance > 0.0f && maxTimeQuantError > options.TimeTolerance);

        if (track.UseFloatTimes)
        {
            track.TimeOffset = static_cast<uint32_t>(result.FloatTimes.size());
            result.FloatTimes.reserve(result.FloatTimes.size() + reduced.size());
            for (const DenseSample& s : reduced)
                result.FloatTimes.push_back(s.Time);
        }
        else
        {
            track.TimeOffset = static_cast<uint32_t>(result.QuantizedTimes.size());
            result.QuantizedTimes.reserve(result.QuantizedTimes.size() + reduced.size());
            for (const DenseSample& s : reduced)
                result.QuantizedTimes.push_back(QuantizeTime16(s.Time, track.StartTime, track.EndTime));
        }

        if (channel.path == AnimPath::Rotation)
        {
            track.DataOffset = static_cast<uint32_t>(result.RotationKeys.size());
            result.RotationKeys.reserve(result.RotationKeys.size() + reduced.size());
            for (const DenseSample& s : reduced)
                result.RotationKeys.push_back(PackQuaternion48(s.Rot));
        }
        else if (channel.path == AnimPath::MorphWeight)
        {
            track.DataOffset = static_cast<uint32_t>(result.MorphKeys.size());
            result.MorphKeys.reserve(result.MorphKeys.size() + reduced.size());
            for (const DenseSample& s : reduced)
                result.MorphKeys.push_back(QuantizeScalar16(s.Morph, track.RangeMin.x, track.RangeMax.x));
        }
        else
        {
            track.DataOffset = static_cast<uint32_t>(result.Vec3Keys.size());
            result.Vec3Keys.reserve(result.Vec3Keys.size() + reduced.size());
            for (const DenseSample& s : reduced)
                result.Vec3Keys.push_back(QuantizeVec3(s.Vec, track.RangeMin, track.RangeMax));
        }

        result.Tracks.push_back(std::move(track));
    }

    return result;
}

QuantizedAnimationClip CompressClip(const AnimationClipData& source,
                                    const QuantizationOptions& options)
{
    std::vector<AnimChannel> channels;
    if (!source.DecodeChannels(channels))
        return {};
    return CompressClip(channels, options);
}

bool SampleQuantizedClip(const QuantizedAnimationClip& clip,
                         size_t trackIndex,
                         float time,
                         Mathematics::Vector4& outValue)
{
    if (trackIndex >= clip.Tracks.size())
        return false;

    const QuantizedTrack& track = clip.Tracks[trackIndex];
    if (track.KeyCount == 0u)
        return false;

    if (track.Encoding == QuantizedTrackEncoding::Constant)
    {
        if (track.Path == AnimPath::Rotation)
            outValue = PackOutputValue(track.Path, {}, UnpackQuaternion48(track.EndpointQuat[0]), 0.0f);
        else if (track.Path == AnimPath::MorphWeight)
            outValue = PackOutputValue(track.Path, {}, Mathematics::Quaternion::Identity(),
                                       DequantizeScalar16(track.EndpointMorph[0], track.RangeMin.x, track.RangeMax.x));
        else
            outValue = PackOutputValue(track.Path,
                                       DequantizeVec3(track.EndpointVec[0], track.RangeMin, track.RangeMax),
                                       Mathematics::Quaternion::Identity(), 0.0f);
        return true;
    }

    if (track.Encoding == QuantizedTrackEncoding::Linear)
    {
        const float span = track.EndTime - track.StartTime;
        const float alpha = span > 1e-7f ? Math::Clamp01((time - track.StartTime) / span) : 0.0f;
        if (track.Path == AnimPath::Rotation)
        {
            const Mathematics::Quaternion q0 = UnpackQuaternion48(track.EndpointQuat[0]);
            const Mathematics::Quaternion q1 = UnpackQuaternion48(track.EndpointQuat[1]);
            outValue = PackOutputValue(track.Path, {}, SlerpShort(q0, q1, alpha), 0.0f);
        }
        else if (track.Path == AnimPath::MorphWeight)
        {
            const float m0 = DequantizeScalar16(track.EndpointMorph[0], track.RangeMin.x, track.RangeMax.x);
            const float m1 = DequantizeScalar16(track.EndpointMorph[1], track.RangeMin.x, track.RangeMax.x);
            outValue = PackOutputValue(track.Path, {}, Mathematics::Quaternion::Identity(), Math::Lerp(m0, m1, alpha));
        }
        else
        {
            const Mathematics::Vector3 v0 = DequantizeVec3(track.EndpointVec[0], track.RangeMin, track.RangeMax);
            const Mathematics::Vector3 v1 = DequantizeVec3(track.EndpointVec[1], track.RangeMin, track.RangeMax);
            outValue = PackOutputValue(track.Path, LerpVec3(v0, v1, alpha), Mathematics::Quaternion::Identity(), 0.0f);
        }
        return true;
    }

    // Binary search for the bracketing key pair in the keyframed stream.
    uint32_t lower = 0u;
    uint32_t upper = track.KeyCount;
    while (lower < upper)
    {
        const uint32_t mid = lower + (upper - lower) / 2u;
        if (ReadTrackTime(clip, track, mid) < time)
            lower = mid + 1u;
        else
            upper = mid;
    }

    const uint32_t firstIdx = (lower == 0u) ? 0u : (lower - 1u);
    const uint32_t secondIdx = std::min(lower, track.KeyCount - 1u);
    const float t0 = ReadTrackTime(clip, track, firstIdx);
    const float t1 = ReadTrackTime(clip, track, secondIdx);
    const float span = t1 - t0;
    const float alpha = (span > 1e-7f && track.Interpolation != AnimInterp::Step)
        ? Math::Clamp01((time - t0) / span)
        : 0.0f;

    if (track.Path == AnimPath::Rotation)
    {
        const Mathematics::Quaternion q0 = UnpackQuaternion48(clip.RotationKeys[track.DataOffset + firstIdx]);
        const Mathematics::Quaternion q1 = UnpackQuaternion48(clip.RotationKeys[track.DataOffset + secondIdx]);
        outValue = PackOutputValue(track.Path, {},
                                   track.Interpolation == AnimInterp::Step ? q0 : SlerpShort(q0, q1, alpha), 0.0f);
    }
    else if (track.Path == AnimPath::MorphWeight)
    {
        const float m0 = DequantizeScalar16(clip.MorphKeys[track.DataOffset + firstIdx], track.RangeMin.x, track.RangeMax.x);
        const float m1 = DequantizeScalar16(clip.MorphKeys[track.DataOffset + secondIdx], track.RangeMin.x, track.RangeMax.x);
        outValue = PackOutputValue(track.Path, {}, Mathematics::Quaternion::Identity(),
                                   track.Interpolation == AnimInterp::Step ? m0 : Math::Lerp(m0, m1, alpha));
    }
    else
    {
        const Mathematics::Vector3 v0 = DequantizeVec3(clip.Vec3Keys[track.DataOffset + firstIdx], track.RangeMin, track.RangeMax);
        const Mathematics::Vector3 v1 = DequantizeVec3(clip.Vec3Keys[track.DataOffset + secondIdx], track.RangeMin, track.RangeMax);
        outValue = PackOutputValue(track.Path,
                                   track.Interpolation == AnimInterp::Step ? v0 : LerpVec3(v0, v1, alpha),
                                   Mathematics::Quaternion::Identity(), 0.0f);
    }
    return true;
}

bool SampleQuantizedClipPose(const QuantizedAnimationClip& clip,
                             float time,
                             AnimationPose& outPose)
{
    bool sampledAny = false;
    Mathematics::Vector4 value;
    for (size_t i = 0u; i < clip.Tracks.size(); ++i)
    {
        const QuantizedTrack& track = clip.Tracks[i];
        if (track.Path == AnimPath::MorphWeight || track.BoneIndex >= outPose.BoneCount)
            continue;
        if (!SampleQuantizedClip(clip, i, time, value))
            continue;
        if (track.Path == AnimPath::Translation)
            outPose.Positions[track.BoneIndex] = Mathematics::Vector3(value.x, value.y, value.z);
        else if (track.Path == AnimPath::Scale)
            outPose.Scales[track.BoneIndex] = Mathematics::Vector3(value.x, value.y, value.z);
        else if (track.Path == AnimPath::Rotation)
            outPose.Rotations[track.BoneIndex] = Mathematics::Quaternion(value.w, value.x, value.y, value.z).Normalized();
        sampledAny = true;
    }
    return sampledAny;
}

QuantizedCompressionReport VerifyQuantizedClipFidelity(std::span<const AnimChannel> sourceChannels,
                                                       const QuantizedAnimationClip& compressed,
                                                       uint32_t samplesPerTrack)
{
    QuantizedCompressionReport report{};
    const uint32_t probeCount = std::max(2u, samplesPerTrack);

    size_t trackIdx = 0u;
    for (const AnimChannel& channel : sourceChannels)
    {
        if (channel.keys.empty())
            continue;

        // Match dense uncompressed playback key footprint (time + flags + active components).
        const size_t componentWords = channel.path == AnimPath::Rotation ? 4u :
                                      channel.path == AnimPath::MorphWeight ? 1u : 3u;
        report.SourceBytes += channel.keys.size() * (2u + componentWords) * sizeof(uint32_t);

        if (trackIdx >= compressed.Tracks.size())
            break;

        const QuantizedTrack& qTrack = compressed.Tracks[trackIdx];
        if (qTrack.Encoding == QuantizedTrackEncoding::Constant)
            ++report.ConstantTrackCount;
        else if (qTrack.Encoding == QuantizedTrackEncoding::Linear)
            ++report.LinearTrackCount;
        else
            ++report.KeyframedTrackCount;

        const float startTime = channel.keys.front().time;
        const float endTime = channel.keys.back().time;
        for (uint32_t s = 0u; s < probeCount; ++s)
        {
            const float alpha = static_cast<float>(s) / static_cast<float>(probeCount - 1u);
            const float t = Math::Lerp(startTime, endTime, alpha);
            const DenseSample expected = SampleAuthoringChannel(channel, t);
            Mathematics::Vector4 actual;
            if (!SampleQuantizedClip(compressed, trackIdx, t, actual))
                continue;

            if (channel.path == AnimPath::Translation)
            {
                const float err = (expected.Vec - Mathematics::Vector3(actual.x, actual.y, actual.z)).Length();
                report.MaxTranslationError = std::max(report.MaxTranslationError, err);
            }
            else if (channel.path == AnimPath::Scale)
            {
                const float err = (expected.Vec - Mathematics::Vector3(actual.x, actual.y, actual.z)).Length();
                report.MaxScaleError = std::max(report.MaxScaleError, err);
            }
            else if (channel.path == AnimPath::Rotation)
            {
                const Mathematics::Quaternion qActual =
                    Mathematics::Quaternion(actual.w, actual.x, actual.y, actual.z).Normalized();
                report.MaxRotationErrorRadians = std::max(report.MaxRotationErrorRadians,
                                                          AngleBetweenRadians(expected.Rot, qActual));
            }
            else
            {
                report.MaxMorphError = std::max(report.MaxMorphError, std::abs(expected.Morph - actual.x));
            }
        }
        ++trackIdx;
    }

    report.CompressedBytes = compressed.GetPayloadBytes();
    report.CompressionRatio = report.CompressedBytes > 0u
        ? static_cast<float>(report.SourceBytes) / static_cast<float>(report.CompressedBytes)
        : 0.0f;
    return report;
}

} // namespace GameEngine::Animation
