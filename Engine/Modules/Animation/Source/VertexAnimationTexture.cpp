#include "Animation/VertexAnimationTexture.h"

#include "Mathematics/Geometry.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/HalfFloat.h"
#include "Mathematics/Octahedral.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>

namespace GameEngine::Animation
{
namespace
{

constexpr float kDefaultNormalY = 1.0f;
constexpr float kMinNormalLengthSq = 1e-12f;

uint32_t NextPowerOfTwo(uint32_t value)
{
    if (value <= 1u)
        return 1u;
    uint32_t result = 1u;
    while (result < value)
    {
        if (result > (std::numeric_limits<uint32_t>::max() >> 1u))
            return result;
        result <<= 1u;
    }
    return result;
}

float SanitizeScalar(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

Mathematics::Vector3 SanitizeNormal(const Mathematics::Vector3& normal)
{
    const Mathematics::Vector3 fallback(0.0f, kDefaultNormalY, 0.0f);
    const Mathematics::Vector3 clean = SanitizeVatVector(normal, fallback);
    const float lenSq = clean.LengthSquared();
    if (!std::isfinite(lenSq) || lenSq < kMinNormalLengthSq)
        return fallback;
    return clean * (1.0f / std::sqrt(lenSq));
}

void SetError(std::string* outError, const std::string& message)
{
    if (outError != nullptr)
        *outError = message;
}

uint32_t FormatBytesPerTexel(VatTextureFormat format)
{
    switch (format)
    {
    case VatTextureFormat::RGBA32F:
        return 16u;
    case VatTextureFormat::RGBA16F:
        return 8u;
    case VatTextureFormat::RGBA8UNorm:
        return 4u;
    }
    return 8u;
}

uint8_t QuantizeUNorm8(float value)
{
    const float clamped = Math::Clamp01(SanitizeScalar(value, 0.0f));
    return static_cast<uint8_t>(std::lround(clamped * 255.0f));
}

float DequantizeUNorm8(uint8_t byte)
{
    return static_cast<float>(byte) * (1.0f / 255.0f);
}

struct Texel4
{
    float R = 0.0f;
    float G = 0.0f;
    float B = 0.0f;
    float A = 0.0f;
};

void WriteTexel(
    std::vector<uint8_t>& buffer,
    uint32_t width,
    uint32_t x,
    uint32_t y,
    VatTextureFormat format,
    const Texel4& value)
{
    const size_t stride = FormatBytesPerTexel(format);
    const size_t offset = (static_cast<size_t>(y) * width + x) * stride;
    uint8_t* dst = buffer.data() + offset;

    switch (format)
    {
    case VatTextureFormat::RGBA32F:
    {
        const float rgba[4] = {value.R, value.G, value.B, value.A};
        std::memcpy(dst, rgba, sizeof(rgba));
        break;
    }
    case VatTextureFormat::RGBA16F:
    {
        const uint16_t rgba[4] = {
            Mathematics::FloatToHalf(value.R),
            Mathematics::FloatToHalf(value.G),
            Mathematics::FloatToHalf(value.B),
            Mathematics::FloatToHalf(value.A),
        };
        std::memcpy(dst, rgba, sizeof(rgba));
        break;
    }
    case VatTextureFormat::RGBA8UNorm:
    {
        const uint8_t rgba[4] = {
            QuantizeUNorm8(value.R),
            QuantizeUNorm8(value.G),
            QuantizeUNorm8(value.B),
            QuantizeUNorm8(value.A),
        };
        std::memcpy(dst, rgba, sizeof(rgba));
        break;
    }
    }
}

Texel4 ReadTexel(
    const std::vector<uint8_t>& buffer,
    uint32_t width,
    uint32_t height,
    uint32_t x,
    uint32_t y,
    VatTextureFormat format)
{
    if (width == 0u || height == 0u || x >= width || y >= height)
        return {};

    const size_t stride = FormatBytesPerTexel(format);
    const size_t offset = (static_cast<size_t>(y) * width + x) * stride;
    if (offset + stride > buffer.size())
        return {};

    const uint8_t* src = buffer.data() + offset;
    switch (format)
    {
    case VatTextureFormat::RGBA32F:
    {
        float rgba[4] = {};
        std::memcpy(rgba, src, sizeof(rgba));
        return {rgba[0], rgba[1], rgba[2], rgba[3]};
    }
    case VatTextureFormat::RGBA16F:
    {
        uint16_t rgba[4] = {};
        std::memcpy(rgba, src, sizeof(rgba));
        return {
            Mathematics::HalfToFloat(rgba[0]),
            Mathematics::HalfToFloat(rgba[1]),
            Mathematics::HalfToFloat(rgba[2]),
            Mathematics::HalfToFloat(rgba[3]),
        };
    }
    case VatTextureFormat::RGBA8UNorm:
    {
        return {
            DequantizeUNorm8(src[0]),
            DequantizeUNorm8(src[1]),
            DequantizeUNorm8(src[2]),
            DequantizeUNorm8(src[3]),
        };
    }
    }
    return {};
}

Mathematics::Vector3 NormalizeToBounds(
    const Mathematics::Vector3& value,
    const Mathematics::Vector3& boundsMin,
    const Mathematics::Vector3& boundsMax)
{
    Mathematics::Vector3 out;
    for (int axis = 0; axis < 3; ++axis)
    {
        const float extent = boundsMax[axis] - boundsMin[axis];
        if (extent <= 0.0f)
            out[axis] = 0.0f;
        else
            out[axis] = Math::Clamp01((value[axis] - boundsMin[axis]) / extent);
    }
    return out;
}

Mathematics::Vector3 DenormalizeFromBounds(
    const Mathematics::Vector3& encoded,
    const Mathematics::Vector3& boundsMin,
    const Mathematics::Vector3& boundsMax)
{
    Mathematics::Vector3 out;
    for (int axis = 0; axis < 3; ++axis)
    {
        const float extent = boundsMax[axis] - boundsMin[axis];
        out[axis] = boundsMin[axis] + encoded[axis] * extent;
    }
    return out;
}

Mathematics::Vector3 DecodeNormalTexel(
    const Texel4& texel,
    VatTextureFormat format,
    bool useOctahedral)
{
    if (useOctahedral)
        return DecodeVatOctahedralNormal(Mathematics::Vector2(texel.R, texel.G));

    Mathematics::Vector3 raw(texel.R, texel.G, texel.B);
    if (format == VatTextureFormat::RGBA8UNorm)
    {
        raw = Mathematics::Vector3(
            raw.x * 2.0f - 1.0f,
            raw.y * 2.0f - 1.0f,
            raw.z * 2.0f - 1.0f);
    }
    return SanitizeNormal(raw);
}

Mathematics::Vector3 DecodePositionTexel(
    const Texel4& texel,
    const VatTextureAtlas& atlas)
{
    const Mathematics::Vector3 raw(texel.R, texel.G, texel.B);
    if (atlas.Format == VatTextureFormat::RGBA8UNorm)
        return DenormalizeFromBounds(raw, atlas.BoundsMin, atlas.BoundsMax);
    return SanitizeVatVector(raw);
}

} // namespace

bool VatTextureAtlas::IsValid() const
{
    if (VertexCount == 0u || TotalFrameCount == 0u || TextureWidth == 0u || TextureHeight == 0u)
        return false;
    if (Clips.empty())
        return false;
    const size_t expectedBytes =
        static_cast<size_t>(TextureWidth) * TextureHeight * BytesPerTexel();
    if (PackingMode == VatPackingMode::PairedTextures)
    {
        return PositionBytes.size() == expectedBytes && NormalBytes.size() == expectedBytes;
    }
    return PackedAtlasBytes.size() == expectedBytes &&
           NormalRowOffset >= TotalFrameCount &&
           (NormalRowOffset + TotalFrameCount) <= TextureHeight;
}

uint32_t VatTextureAtlas::BytesPerTexel() const
{
    return FormatBytesPerTexel(Format);
}

const std::vector<uint8_t>& VatTextureAtlas::PositionBuffer() const
{
    return PackingMode == VatPackingMode::PackedSingleAtlas ? PackedAtlasBytes : PositionBytes;
}

const std::vector<uint8_t>& VatTextureAtlas::NormalBuffer() const
{
    return PackingMode == VatPackingMode::PackedSingleAtlas ? PackedAtlasBytes : NormalBytes;
}

Mathematics::Vector3 SanitizeVatVector(
    const Mathematics::Vector3& value,
    const Mathematics::Vector3& fallback)
{
    return Mathematics::Vector3(
        SanitizeScalar(value.x, fallback.x),
        SanitizeScalar(value.y, fallback.y),
        SanitizeScalar(value.z, fallback.z));
}

Mathematics::Vector2 EncodeVatOctahedralNormal(const Mathematics::Vector3& normal)
{
    const Mathematics::Vector3 unit = SanitizeNormal(normal);
    const Mathematics::Vector2 encoded = Mathematics::OctahedralEncode(unit);
    return Mathematics::Vector2(
        Math::Clamp01(SanitizeScalar(encoded.x, 0.5f)),
        Math::Clamp01(SanitizeScalar(encoded.y, 0.5f)));
}

Mathematics::Vector3 DecodeVatOctahedralNormal(const Mathematics::Vector2& encoded)
{
    const Mathematics::Vector2 clamped(
        Math::Clamp01(SanitizeScalar(encoded.x, 0.5f)),
        Math::Clamp01(SanitizeScalar(encoded.y, 0.5f)));
    return SanitizeNormal(Mathematics::OctahedralDecode(clamped));
}

bool BakeVertexAnimationTexture(
    const std::vector<VatClipInput>& clips,
    const VatBakeOptions& options,
    VatTextureAtlas& outAtlas,
    std::string* outError)
{
    outAtlas = {};
    if (clips.empty())
    {
        SetError(outError, "VAT bake requires at least one clip.");
        return false;
    }

    const uint32_t vertexCount = clips[0].VertexCount;
    if (vertexCount == 0u)
    {
        SetError(outError, "VAT bake clip vertex count must be greater than zero.");
        return false;
    }

    uint64_t totalFrames64 = 0u;
    for (size_t i = 0; i < clips.size(); ++i)
    {
        const VatClipInput& clip = clips[i];
        if (clip.VertexCount != vertexCount)
        {
            SetError(outError, "All VAT clips must share the same vertex count.");
            return false;
        }
        if (clip.FrameCount == 0u)
        {
            SetError(outError, "VAT clip frame count must be greater than zero.");
            return false;
        }
        const size_t expectedCount = static_cast<size_t>(clip.FrameCount) * vertexCount;
        if (clip.Positions.size() != expectedCount)
        {
            SetError(outError, "VAT clip positions size must equal FrameCount * VertexCount.");
            return false;
        }
        if (!clip.Normals.empty() && clip.Normals.size() != expectedCount)
        {
            SetError(outError, "VAT clip normals must be empty or equal FrameCount * VertexCount.");
            return false;
        }
        totalFrames64 += clip.FrameCount;
    }

    if (totalFrames64 == 0u || totalFrames64 > std::numeric_limits<uint32_t>::max())
    {
        SetError(outError, "VAT atlas total frame count is out of range.");
        return false;
    }

    if (!options.BindPosePositions.empty() && options.BindPosePositions.size() != vertexCount)
    {
        SetError(outError, "VAT BindPosePositions size must equal VertexCount.");
        return false;
    }

    const auto totalFrames = static_cast<uint32_t>(totalFrames64);
    const uint32_t normalRowOffset =
        options.PackingMode == VatPackingMode::PackedSingleAtlas ? totalFrames : 0u;
    const uint32_t rawHeight =
        options.PackingMode == VatPackingMode::PackedSingleAtlas ? totalFrames * 2u : totalFrames;

    const uint32_t texWidth = options.PowerOfTwoPadding ? NextPowerOfTwo(vertexCount) : vertexCount;
    const uint32_t texHeight = options.PowerOfTwoPadding ? NextPowerOfTwo(rawHeight) : rawHeight;

    // Resolve sanitized bind pose for delta mode.
    std::vector<Mathematics::Vector3> bindPose;
    if (options.PositionMode == VatPositionMode::Delta)
    {
        bindPose.resize(vertexCount);
        if (!options.BindPosePositions.empty())
        {
            for (uint32_t v = 0; v < vertexCount; ++v)
                bindPose[v] = SanitizeVatVector(options.BindPosePositions[v]);
        }
        else
        {
            for (uint32_t v = 0; v < vertexCount; ++v)
                bindPose[v] = SanitizeVatVector(clips[0].Positions[v]);
        }
    }

    // Pass 1: sanitize all positions/normals and compute exact per-clip and global bounds.
    const float kPosInf = std::numeric_limits<float>::max();
    Mathematics::Vector3 globalMin(kPosInf, kPosInf, kPosInf);
    Mathematics::Vector3 globalMax(-kPosInf, -kPosInf, -kPosInf);

    std::vector<Mathematics::Vector3> bakedPositions;
    std::vector<Mathematics::Vector3> bakedNormals;
    bakedPositions.reserve(static_cast<size_t>(totalFrames) * vertexCount);
    bakedNormals.reserve(static_cast<size_t>(totalFrames) * vertexCount);

    outAtlas.Clips.reserve(clips.size());
    uint32_t cursorFrame = 0u;
    for (const VatClipInput& clip : clips)
    {
        VatClipDescriptor desc;
        desc.Name = clip.Name;
        desc.StartFrame = cursorFrame;
        desc.FrameCount = clip.FrameCount;
        desc.DurationSec = std::max(SanitizeScalar(clip.DurationSec, 0.0f), 0.0f);
        desc.Loop = clip.Loop;

        Mathematics::Vector3 clipMin(kPosInf, kPosInf, kPosInf);
        Mathematics::Vector3 clipMax(-kPosInf, -kPosInf, -kPosInf);

        const size_t sampleCount = static_cast<size_t>(clip.FrameCount) * vertexCount;
        for (size_t s = 0; s < sampleCount; ++s)
        {
            const uint32_t v = static_cast<uint32_t>(s % vertexCount);
            Mathematics::Vector3 pos = SanitizeVatVector(clip.Positions[s]);
            if (options.PositionMode == VatPositionMode::Delta)
                pos = pos - bindPose[v];

            for (int axis = 0; axis < 3; ++axis)
            {
                clipMin[axis] = std::min(clipMin[axis], pos[axis]);
                clipMax[axis] = std::max(clipMax[axis], pos[axis]);
                globalMin[axis] = std::min(globalMin[axis], pos[axis]);
                globalMax[axis] = std::max(globalMax[axis], pos[axis]);
            }

            const Mathematics::Vector3 norm =
                clip.Normals.empty() ? Mathematics::Vector3(0.0f, kDefaultNormalY, 0.0f)
                                     : SanitizeNormal(clip.Normals[s]);

            bakedPositions.push_back(pos);
            bakedNormals.push_back(norm);
        }

        desc.BoundsMin = clipMin;
        desc.BoundsMax = clipMax;
        outAtlas.Clips.push_back(std::move(desc));
        cursorFrame += clip.FrameCount;
    }

    outAtlas.VertexCount = vertexCount;
    outAtlas.TotalFrameCount = totalFrames;
    outAtlas.TextureWidth = texWidth;
    outAtlas.TextureHeight = texHeight;
    outAtlas.NormalRowOffset = normalRowOffset;
    outAtlas.Format = options.Format;
    outAtlas.PositionMode = options.PositionMode;
    outAtlas.PackingMode = options.PackingMode;
    outAtlas.UseOctahedralNormals = options.UseOctahedralNormals;
    outAtlas.BoundsMin = globalMin;
    outAtlas.BoundsMax = globalMax;
    outAtlas.BindPosePositions = std::move(bindPose);

    const size_t bufferBytes =
        static_cast<size_t>(texWidth) * texHeight * FormatBytesPerTexel(options.Format);

    if (options.PackingMode == VatPackingMode::PairedTextures)
    {
        outAtlas.PositionBytes.assign(bufferBytes, 0u);
        outAtlas.NormalBytes.assign(bufferBytes, 0u);
    }
    else
    {
        outAtlas.PackedAtlasBytes.assign(bufferBytes, 0u);
    }

    std::vector<uint8_t>& posTarget =
        options.PackingMode == VatPackingMode::PairedTextures ? outAtlas.PositionBytes
                                                              : outAtlas.PackedAtlasBytes;
    std::vector<uint8_t>& normTarget =
        options.PackingMode == VatPackingMode::PairedTextures ? outAtlas.NormalBytes
                                                              : outAtlas.PackedAtlasBytes;

    // Pass 2: encode texels into the target GPU buffer layout.
    for (uint32_t frame = 0; frame < totalFrames; ++frame)
    {
        for (uint32_t v = 0; v < vertexCount; ++v)
        {
            const size_t idx = static_cast<size_t>(frame) * vertexCount + v;
            const Mathematics::Vector3& pos = bakedPositions[idx];
            const Mathematics::Vector3& norm = bakedNormals[idx];

            Mathematics::Vector3 encodedPos = pos;
            if (options.Format == VatTextureFormat::RGBA8UNorm)
                encodedPos = NormalizeToBounds(pos, globalMin, globalMax);

            WriteTexel(
                posTarget,
                texWidth,
                v,
                frame,
                options.Format,
                {encodedPos.x, encodedPos.y, encodedPos.z, 0.0f});

            Texel4 encodedNorm;
            if (options.UseOctahedralNormals)
            {
                const Mathematics::Vector2 oct = EncodeVatOctahedralNormal(norm);
                encodedNorm = {oct.x, oct.y, 0.0f, 0.0f};
            }
            else if (options.Format == VatTextureFormat::RGBA8UNorm)
            {
                encodedNorm = {norm.x * 0.5f + 0.5f, norm.y * 0.5f + 0.5f, norm.z * 0.5f + 0.5f, 0.0f};
            }
            else
            {
                encodedNorm = {norm.x, norm.y, norm.z, 0.0f};
            }

            WriteTexel(
                normTarget,
                texWidth,
                v,
                frame + normalRowOffset,
                options.Format,
                encodedNorm);
        }
    }

    return true;
}

VatFrameCursor ComputeVatFrameCursor(
    const VatClipDescriptor& clip,
    float timeSeconds,
    const VatInstanceParams& instance)
{
    VatFrameCursor cursor;
    cursor.FrameA = clip.StartFrame;
    cursor.FrameB = clip.StartFrame;
    cursor.Blend = 0.0f;

    if (clip.FrameCount <= 1u)
        return cursor;

    const float duration = SanitizeScalar(clip.DurationSec, 0.0f);
    if (duration <= 0.0f)
        return cursor;

    const float time = SanitizeScalar(timeSeconds, 0.0f);
    const float speed = SanitizeScalar(instance.PlaybackSpeed, 0.0f);
    const float phase = SanitizeScalar(instance.PhaseOffset, 0.0f);
    const float u = (time * speed + phase) / duration;

    if (clip.Loop)
    {
        const float wrapped = u - std::floor(u);
        const float framePos = wrapped * static_cast<float>(clip.FrameCount);
        const float baseFrame = std::floor(framePos);
        const uint32_t idxA = static_cast<uint32_t>(baseFrame) % clip.FrameCount;
        const uint32_t idxB = (idxA + 1u) % clip.FrameCount;
        cursor.FrameA = clip.StartFrame + idxA;
        cursor.FrameB = clip.StartFrame + idxB;
        cursor.Blend = framePos - baseFrame;
    }
    else
    {
        const float clamped = Math::Clamp01(u);
        const float maxIndex = static_cast<float>(clip.FrameCount - 1u);
        const float framePos = clamped * maxIndex;
        const float baseFrame = std::floor(framePos);
        const float blend = framePos - baseFrame;
        const uint32_t idxA = std::min(static_cast<uint32_t>(baseFrame), clip.FrameCount - 1u);
        const uint32_t idxB = (blend > 0.0f) ? std::min(idxA + 1u, clip.FrameCount - 1u) : idxA;
        cursor.FrameA = clip.StartFrame + idxA;
        cursor.FrameB = clip.StartFrame + idxB;
        cursor.Blend = blend;
    }

    return cursor;
}

VatSampleResult SampleVatVertex(
    const VatTextureAtlas& atlas,
    uint32_t vertexIndex,
    float timeSeconds,
    const VatInstanceParams& instance,
    const Mathematics::Vector3& bindPosePosition)
{
    const Mathematics::Vector3 cleanBind = SanitizeVatVector(bindPosePosition);
    VatSampleResult result;
    result.Position = cleanBind;
    result.Normal = Mathematics::Vector3(0.0f, kDefaultNormalY, 0.0f);

    if (!atlas.IsValid() || vertexIndex >= atlas.VertexCount || instance.ClipIndex >= atlas.Clips.size())
        return result;

    const VatClipDescriptor& clip = atlas.Clips[instance.ClipIndex];
    const VatFrameCursor cursor = ComputeVatFrameCursor(clip, timeSeconds, instance);

    const std::vector<uint8_t>& posBuf = atlas.PositionBuffer();
    const std::vector<uint8_t>& normBuf = atlas.NormalBuffer();

    const Texel4 posTexA = ReadTexel(posBuf, atlas.TextureWidth, atlas.TextureHeight, vertexIndex, cursor.FrameA, atlas.Format);
    const Texel4 posTexB = ReadTexel(posBuf, atlas.TextureWidth, atlas.TextureHeight, vertexIndex, cursor.FrameB, atlas.Format);
    const Mathematics::Vector3 posA = DecodePositionTexel(posTexA, atlas);
    const Mathematics::Vector3 posB = DecodePositionTexel(posTexB, atlas);

    Mathematics::Vector3 animPos = Mathematics::Lerp(posA, posB, cursor.Blend);
    if (atlas.PositionMode == VatPositionMode::Delta)
        animPos = cleanBind + animPos;

    const Texel4 normTexA = ReadTexel(
        normBuf, atlas.TextureWidth, atlas.TextureHeight, vertexIndex, cursor.FrameA + atlas.NormalRowOffset, atlas.Format);
    const Texel4 normTexB = ReadTexel(
        normBuf, atlas.TextureWidth, atlas.TextureHeight, vertexIndex, cursor.FrameB + atlas.NormalRowOffset, atlas.Format);
    const Mathematics::Vector3 normA = DecodeNormalTexel(normTexA, atlas.Format, atlas.UseOctahedralNormals);
    const Mathematics::Vector3 normB = DecodeNormalTexel(normTexB, atlas.Format, atlas.UseOctahedralNormals);
    const Mathematics::Vector3 animNorm = SanitizeNormal(Mathematics::Lerp(normA, normB, cursor.Blend));

    const float blendWeight = Math::Clamp01(SanitizeScalar(instance.BlendWeight, 0.0f));
    result.Position = Mathematics::Lerp(cleanBind, animPos, blendWeight);
    result.Normal = animNorm;
    return result;
}

void SampleVatBatch(
    const VatTextureAtlas& atlas,
    const std::vector<VatInstanceParams>& instances,
    float timeSeconds,
    uint32_t vertexIndex,
    std::vector<VatSampleResult>& outResults)
{
    outResults.resize(instances.size());
    Mathematics::Vector3 bindPose(0.0f, 0.0f, 0.0f);
    if (atlas.PositionMode == VatPositionMode::Delta && vertexIndex < atlas.BindPosePositions.size())
        bindPose = atlas.BindPosePositions[vertexIndex];

    for (size_t i = 0; i < instances.size(); ++i)
        outResults[i] = SampleVatVertex(atlas, vertexIndex, timeSeconds, instances[i], bindPose);
}

} // namespace GameEngine::Animation
