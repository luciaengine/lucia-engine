#include "AfntcCodec.h"

// Adapted from https://github.com/maxliebscher/afntc (MIT License, Copyright (c) 2026 wrong-nebula).

#include <nlohmann/json.hpp>
#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

namespace GameEngine::Afntc
{
namespace
{

using Json = nlohmann::json;

void SetError(std::string* outError, const std::string& message)
{
    if (outError != nullptr)
    {
        *outError = message;
    }
}

std::uint16_t ReadU16LE(std::span<const std::uint8_t> bytes, std::size_t offset)
{
    return static_cast<std::uint16_t>(bytes[offset]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(bytes[offset + 1]) << 8U);
}

std::uint32_t ReadU32LE(std::span<const std::uint8_t> bytes, std::size_t offset)
{
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8U) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16U) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24U);
}

void WriteU16LE(std::vector<std::uint8_t>& out, std::uint16_t value)
{
    out.push_back(static_cast<std::uint8_t>(value & 0xffU));
    out.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xffU));
}

void WriteU32LE(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    out.push_back(static_cast<std::uint8_t>(value & 0xffU));
    out.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xffU));
    out.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xffU));
    out.push_back(static_cast<std::uint8_t>((value >> 24U) & 0xffU));
}

bool CompressZlib(std::span<const std::uint8_t> input,
                  std::vector<std::uint8_t>& out,
                  std::string* outError)
{
    uLongf destLen = compressBound(static_cast<uLong>(input.size()));
    out.resize(destLen);
    const int rc = compress2(
        reinterpret_cast<Bytef*>(out.data()),
        &destLen,
        reinterpret_cast<const Bytef*>(input.data()),
        static_cast<uLong>(input.size()),
        Z_BEST_COMPRESSION);
    if (rc != Z_OK)
    {
        out.clear();
        SetError(outError, "zlib compression failed");
        return false;
    }
    out.resize(destLen);
    return true;
}

bool DecompressZlib(std::span<const std::uint8_t> input,
                    std::size_t expectedSize,
                    std::vector<std::uint8_t>& out,
                    std::string* outError)
{
    out.clear();
    z_stream stream{};
    stream.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(input.data()));
    stream.avail_in = static_cast<uInt>(input.size());
    if (inflateInit(&stream) != Z_OK)
    {
        SetError(outError, "zlib inflateInit failed");
        return false;
    }

    std::size_t chunkSize = expectedSize > 0 ? expectedSize : std::max<std::size_t>(4096, input.size() * 4);
    std::vector<std::uint8_t> temp(std::min<std::size_t>(chunkSize, 16U * 1024U * 1024U));
    int rc = Z_OK;
    while (rc == Z_OK)
    {
        stream.next_out = reinterpret_cast<Bytef*>(temp.data());
        stream.avail_out = static_cast<uInt>(temp.size());
        rc = inflate(&stream, Z_NO_FLUSH);
        const std::size_t produced = temp.size() - stream.avail_out;
        if (produced > 0)
        {
            out.insert(out.end(), temp.data(), temp.data() + produced);
        }
        if (rc == Z_STREAM_END)
        {
            break;
        }
        if (rc != Z_OK && rc != Z_BUF_ERROR)
        {
            inflateEnd(&stream);
            out.clear();
            SetError(outError, "zlib inflate failed");
            return false;
        }
        if (rc == Z_BUF_ERROR && produced == 0)
        {
            inflateEnd(&stream);
            out.clear();
            SetError(outError, "zlib inflate stalled");
            return false;
        }
    }
    inflateEnd(&stream);
    return true;
}

EntropyMode ParseEntropyMode(std::string_view s)
{
    if (s == "planar_med")
    {
        return EntropyMode::PlanarMed;
    }
    if (s == "planar_avg")
    {
        return EntropyMode::PlanarAvg;
    }
    return EntropyMode::Bitpack;
}

const char* EntropyModeToString(EntropyMode mode)
{
    switch (mode)
    {
    case EntropyMode::PlanarMed: return "planar_med";
    case EntropyMode::PlanarAvg: return "planar_avg";
    case EntropyMode::Bitpack: return "bitpack";
    }
    return "bitpack";
}

MipStorage ParseMipStorage(std::string_view s)
{
    return s == "base_only" ? MipStorage::BaseOnly : MipStorage::All;
}

const char* MipStorageToString(MipStorage mode)
{
    return mode == MipStorage::BaseOnly ? "base_only" : "all";
}

SpanMode ParseSpanMode(std::string_view s)
{
    if (s == "excess_sqrt")
    {
        return SpanMode::ExcessSqrt;
    }
    if (s == "excess_blend")
    {
        return SpanMode::ExcessBlend;
    }
    return SpanMode::Linear;
}

const char* SpanModeToString(SpanMode mode)
{
    switch (mode)
    {
    case SpanMode::ExcessSqrt: return "excess_sqrt";
    case SpanMode::ExcessBlend: return "excess_blend";
    case SpanMode::Linear: return "linear";
    }
    return "linear";
}

LevelBlendMode ParseLevelBlendMode(std::string_view s)
{
    return s == "learned_2lvl" ? LevelBlendMode::Learned2Lvl : LevelBlendMode::Trilinear;
}

const char* LevelBlendModeToString(LevelBlendMode mode)
{
    return mode == LevelBlendMode::Learned2Lvl ? "learned_2lvl" : "trilinear";
}

AggMode ParseAggMode(std::string_view s)
{
    return s == "mean_spread" ? AggMode::MeanSpread : AggMode::Mean;
}

const char* AggModeToString(AggMode mode)
{
    return mode == AggMode::MeanSpread ? "mean_spread" : "mean";
}

CondMode ParseCondMode(std::string_view s)
{
    if (s == "trig4")
    {
        return CondMode::Trig4;
    }
    if (s == "jacobian4")
    {
        return CondMode::Jacobian4;
    }
    if (s == "trig6")
    {
        return CondMode::Trig6;
    }
    return CondMode::Raw3;
}

const char* CondModeToString(CondMode mode)
{
    switch (mode)
    {
    case CondMode::Trig4: return "trig4";
    case CondMode::Jacobian4: return "jacobian4";
    case CondMode::Trig6: return "trig6";
    case CondMode::Raw3: return "raw3";
    }
    return "raw3";
}

Activation ParseActivation(std::string_view s)
{
    if (s == "silu")
    {
        return Activation::Silu;
    }
    if (s == "relu2")
    {
        return Activation::Relu2;
    }
    if (s == "gelu")
    {
        return Activation::Gelu;
    }
    if (s == "sin")
    {
        return Activation::Sin;
    }
    return Activation::Relu;
}

const char* ActivationToString(Activation act)
{
    switch (act)
    {
    case Activation::Silu: return "silu";
    case Activation::Relu2: return "relu2";
    case Activation::Gelu: return "gelu";
    case Activation::Sin: return "sin";
    case Activation::Relu: return "relu";
    }
    return "relu";
}

NormalMode ParseNormalMode(std::string_view s)
{
    return s == "oct" ? NormalMode::Oct : NormalMode::XyDirect;
}

const char* NormalModeToString(NormalMode mode)
{
    return mode == NormalMode::Oct ? "oct" : "xy_direct";
}

WeightDtype ParseWeightDtype(std::string_view s)
{
    return s == "int8" ? WeightDtype::Int8 : WeightDtype::Fp16;
}

const char* WeightDtypeToString(WeightDtype dtype)
{
    return dtype == WeightDtype::Int8 ? "int8" : "fp16";
}

void PackWeightsVec4(AfntcAsset& asset)
{
    asset.WeightVec4Buffer.clear();
    asset.WeightVec4Layout.Clear();
    std::size_t totalVec4s = 0;

    for (const WeightSpec& ws : asset.Header.Weights)
    {
        const std::vector<float>* arrPtr = asset.Weights.Find(ws.Name);
        if (arrPtr == nullptr)
        {
            continue;
        }
        const std::vector<float>& arr = *arrPtr;

        if (ws.Shape.size() == 2)
        {
            const std::uint32_t outDim = ws.Shape[0];
            const std::uint32_t inDim = ws.Shape[1];
            const std::uint32_t inGroups = (inDim + 3U) / 4U;

            if (outDim % 4U == 0)
            {
                const std::uint32_t outGroups = outDim / 4U;
                const std::size_t startVec4 = totalVec4s;
                const std::size_t addVec4s = static_cast<std::size_t>(outGroups) * inGroups * 4U;
                asset.WeightVec4Buffer.resize((startVec4 + addVec4s) * 4U, 0.0f);
                std::size_t dst = startVec4 * 4U;
                for (std::uint32_t og = 0; og < outGroups; ++og)
                {
                    const std::size_t r0 = static_cast<std::size_t>(og * 4U + 0U) * inDim;
                    const std::size_t r1 = static_cast<std::size_t>(og * 4U + 1U) * inDim;
                    const std::size_t r2 = static_cast<std::size_t>(og * 4U + 2U) * inDim;
                    const std::size_t r3 = static_cast<std::size_t>(og * 4U + 3U) * inDim;
                    for (std::uint32_t g = 0; g < inGroups; ++g)
                    {
                        const std::uint32_t cBase = g * 4U;
                        for (std::uint32_t k = 0; k < 4U; ++k)
                        {
                            const std::uint32_t col = cBase + k;
                            if (col < inDim)
                            {
                                asset.WeightVec4Buffer[dst + 0] = arr[r0 + col];
                                asset.WeightVec4Buffer[dst + 1] = arr[r1 + col];
                                asset.WeightVec4Buffer[dst + 2] = arr[r2 + col];
                                asset.WeightVec4Buffer[dst + 3] = arr[r3 + col];
                            }
                            dst += 4U;
                        }
                    }
                }
                asset.WeightVec4Layout.InsertOrAssign(ws.Name, Vec4Layout{startVec4, inGroups, outDim});
                totalVec4s += addVec4s;
            }
            else
            {
                const std::size_t startVec4 = totalVec4s;
                const std::size_t addVec4s = static_cast<std::size_t>(outDim) * inGroups;
                asset.WeightVec4Buffer.resize((startVec4 + addVec4s) * 4U, 0.0f);
                for (std::uint32_t o = 0; o < outDim; ++o)
                {
                    const std::size_t srcRow = static_cast<std::size_t>(o) * inDim;
                    const std::size_t dstRow = (startVec4 + static_cast<std::size_t>(o) * inGroups) * 4U;
                    for (std::uint32_t i = 0; i < inDim; ++i)
                    {
                        asset.WeightVec4Buffer[dstRow + i] = arr[srcRow + i];
                    }
                }
                asset.WeightVec4Layout.InsertOrAssign(ws.Name, Vec4Layout{startVec4, inGroups, outDim});
                totalVec4s += addVec4s;
            }
        }
        else if (!ws.Shape.empty())
        {
            const std::uint32_t outDim = ws.Shape[0];
            const std::uint32_t outGroups = (outDim + 3U) / 4U;
            const std::size_t startVec4 = totalVec4s;
            asset.WeightVec4Buffer.resize((startVec4 + outGroups) * 4U, 0.0f);
            for (std::uint32_t i = 0; i < outDim; ++i)
            {
                asset.WeightVec4Buffer[startVec4 * 4U + i] = arr[i];
            }
            asset.WeightVec4Layout.InsertOrAssign(ws.Name, Vec4Layout{startVec4, 1U, outDim});
            totalVec4s += outGroups;
        }
    }

    if (asset.WeightVec4Buffer.empty())
    {
        asset.WeightVec4Buffer.resize(4, 0.0f);
    }
    asset.WeightVec4Count = std::max<std::size_t>(1, totalVec4s);
}

std::vector<std::uint32_t> ResolveChannelBits(const std::vector<std::uint32_t>& explicitBits,
                                              std::uint32_t channels,
                                              std::uint32_t fallbackBits)
{
    if (explicitBits.size() == channels)
    {
        return explicitBits;
    }
    return std::vector<std::uint32_t>(channels, fallbackBits);
}

std::vector<float> LinearEval(std::span<const float> x,
                              const std::vector<float>& weight,
                              const std::vector<float>* bias,
                              std::uint32_t outDim,
                              std::uint32_t inDim)
{
    std::vector<float> out(outDim, 0.0f);
    for (std::uint32_t o = 0; o < outDim; ++o)
    {
        float acc = bias != nullptr ? (*bias)[o] : 0.0f;
        const std::size_t row = static_cast<std::size_t>(o) * inDim;
        for (std::uint32_t i = 0; i < inDim; ++i)
        {
            acc += x[i] * weight[row + i];
        }
        out[o] = acc;
    }
    return out;
}

std::vector<float> SamplePyramid(const std::vector<MipLevel>& levels,
                                 float u,
                                 float v,
                                 float lod,
                                 bool useBlendDelta,
                                 float blendDelta)
{
    const float maxLvl = static_cast<float>(levels.size() - 1);
    const float lodC = std::clamp(lod, 0.0f, maxLvl);
    const std::size_t l0 = static_cast<std::size_t>(std::floor(lodC));
    const std::size_t l1 = std::min(l0 + 1, levels.size() - 1);
    const float frac = lodC - static_cast<float>(l0);
    const float w = useBlendDelta ? std::clamp(frac + blendDelta, 0.0f, 1.0f) : frac;

    std::vector<float> s0 = SamplePeriodicBilinear(levels[l0], u, v);
    if (w == 0.0f || l0 == l1)
    {
        return s0;
    }
    const std::vector<float> s1 = SamplePeriodicBilinear(levels[l1], u, v);
    for (std::size_t i = 0; i < s0.size(); ++i)
    {
        s0[i] = s0[i] * (1.0f - w) + s1[i] * w;
    }
    return s0;
}

} // namespace

float Float16ToFloat32(std::uint16_t h)
{
    const std::uint32_t s = (h & 0x8000U) >> 15U;
    const std::uint32_t e = (h & 0x7c00U) >> 10U;
    const std::uint32_t f = h & 0x03ffU;
    if (e == 0)
    {
        const float mag = std::ldexp(static_cast<float>(f), -24);
        return s ? -mag : mag;
    }
    if (e == 31)
    {
        if (f != 0)
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return s ? -std::numeric_limits<float>::infinity() : std::numeric_limits<float>::infinity();
    }
    const float mag = std::ldexp(1.0f + static_cast<float>(f) / 1024.0f, static_cast<int>(e) - 15);
    return s ? -mag : mag;
}

std::uint16_t Float32ToFloat16(float value)
{
    std::uint32_t x = 0;
    std::memcpy(&x, &value, sizeof(x));
    const std::uint16_t sign = static_cast<std::uint16_t>((x >> 16U) & 0x8000U);
    const std::uint32_t exp = (x >> 23U) & 0xffU;
    const std::uint32_t mant = x & 0x7fffffU;

    if (exp == 0xffU)
    {
        if (mant != 0)
        {
            return static_cast<std::uint16_t>(sign | 0x7e00U | (mant >> 13U));
        }
        return static_cast<std::uint16_t>(sign | 0x7c00U);
    }

    int halfExp = static_cast<int>(exp) - 127 + 15;
    if (halfExp >= 31)
    {
        return static_cast<std::uint16_t>(sign | 0x7c00U);
    }
    if (halfExp <= 0)
    {
        if (halfExp < -10)
        {
            return sign;
        }
        const std::uint32_t subMant = mant | 0x800000U;
        const std::uint32_t shift = static_cast<std::uint32_t>(14 - halfExp);
        const std::uint32_t roundBit = 1U << (shift - 1U);
        const std::uint32_t sticky = subMant & ((1U << (shift - 1U)) - 1U);
        std::uint32_t out = subMant >> shift;
        if ((subMant & roundBit) != 0 && (sticky != 0 || (out & 1U) != 0))
        {
            ++out;
        }
        return static_cast<std::uint16_t>(sign | out);
    }

    std::uint32_t outMant = mant >> 13U;
    const std::uint32_t rem = mant & 0x1fffU;
    if (rem > 0x1000U || (rem == 0x1000U && (outMant & 1U) != 0))
    {
        ++outMant;
        if (outMant == 0x400U)
        {
            outMant = 0;
            ++halfExp;
            if (halfExp >= 31)
            {
                return static_cast<std::uint16_t>(sign | 0x7c00U);
            }
        }
    }
    return static_cast<std::uint16_t>(sign | (static_cast<std::uint32_t>(halfExp) << 10U) | outMant);
}

bool PackBitsU8(std::span<const std::uint8_t> values,
                std::uint32_t bits,
                std::vector<std::uint8_t>& out,
                std::string* outError)
{
    if (bits < 1 || bits > 8)
    {
        SetError(outError, "PackBitsU8: bits must be in [1, 8]");
        return false;
    }
    if (bits == 8)
    {
        out.assign(values.begin(), values.end());
        return true;
    }
    const std::size_t n = values.size();
    const std::size_t outLen = (n * bits + 7U) / 8U;
    const std::size_t groups = (n + 7U) / 8U;
    const std::uint64_t mask = (1ULL << bits) - 1ULL;
    out.assign(outLen, 0);

    for (std::size_t g = 0; g < groups; ++g)
    {
        std::uint64_t acc = 0;
        const std::size_t baseIn = g * 8U;
        for (std::size_t i = 0; i < 8U; ++i)
        {
            const std::size_t idx = baseIn + i;
            const std::uint64_t v = idx < n ? (static_cast<std::uint64_t>(values[idx]) & mask) : 0ULL;
            acc |= v << (i * bits);
        }
        const std::size_t baseOut = g * bits;
        for (std::uint32_t b = 0; b < bits; ++b)
        {
            const std::size_t oi = baseOut + b;
            if (oi >= outLen)
            {
                break;
            }
            out[oi] = static_cast<std::uint8_t>((acc >> (b * 8U)) & 0xffULL);
        }
    }
    return true;
}

bool UnpackBitsU8(std::span<const std::uint8_t> data,
                  std::size_t count,
                  std::uint32_t bits,
                  std::vector<std::uint8_t>& out,
                  std::string* outError)
{
    if (bits < 1 || bits > 8)
    {
        SetError(outError, "UnpackBitsU8: bits must be in [1, 8]");
        return false;
    }
    if (bits == 8)
    {
        if (data.size() < count)
        {
            SetError(outError, "UnpackBitsU8: truncated 8-bit buffer");
            return false;
        }
        out.assign(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(count));
        return true;
    }
    const std::size_t needed = (count * bits + 7U) / 8U;
    if (data.size() < needed)
    {
        SetError(outError, "UnpackBitsU8: truncated bitpacked buffer");
        return false;
    }
    out.assign(count, 0);
    const std::size_t groups = (count + 7U) / 8U;
    const std::uint64_t mask = (1ULL << bits) - 1ULL;

    for (std::size_t g = 0; g < groups; ++g)
    {
        std::uint64_t acc = 0;
        const std::size_t baseByte = g * bits;
        for (std::uint32_t b = 0; b < bits; ++b)
        {
            const std::size_t idx = baseByte + b;
            const std::uint64_t v = idx < data.size() ? static_cast<std::uint64_t>(data[idx]) : 0ULL;
            acc |= v << (b * 8U);
        }
        const std::size_t baseOut = g * 8U;
        for (std::size_t i = 0; i < 8U; ++i)
        {
            const std::size_t oi = baseOut + i;
            if (oi >= count)
            {
                break;
            }
            out[oi] = static_cast<std::uint8_t>((acc >> (i * bits)) & mask);
        }
    }
    return true;
}

bool EncodePlanarAvgU8(std::span<const std::uint8_t> hwc,
                       std::uint32_t height,
                       std::uint32_t width,
                       std::uint32_t channels,
                       std::uint32_t bits,
                       std::vector<std::uint8_t>& out,
                       std::string* outError)
{
    if (bits < 1 || bits > 8)
    {
        SetError(outError, "EncodePlanarAvgU8: bits must be in [1, 8]");
        return false;
    }
    const std::size_t planeSize = static_cast<std::size_t>(height) * width;
    const std::size_t total = planeSize * channels;
    if (hwc.size() < total)
    {
        SetError(outError, "EncodePlanarAvgU8: input buffer too small");
        return false;
    }
    const std::int32_t mask = (1 << bits) - 1;
    const std::int32_t half = 1 << (bits - 1);
    out.assign(total, 0);

    for (std::uint32_t ch = 0; ch < channels; ++ch)
    {
        const std::size_t chBase = static_cast<std::size_t>(ch) * planeSize;
        for (std::uint32_t y = 0; y < height; ++y)
        {
            const std::size_t rowDst = chBase + static_cast<std::size_t>(y) * width;
            for (std::uint32_t x = 0; x < width; ++x)
            {
                const std::int32_t cur = hwc[(static_cast<std::size_t>(y) * width + x) * channels + ch] & mask;
                std::int32_t pred = 0;
                if (y == 0 && x > 0)
                {
                    pred = hwc[static_cast<std::size_t>(x - 1) * channels + ch] & mask;
                }
                else if (y > 0 && x == 0)
                {
                    pred = hwc[static_cast<std::size_t>(y - 1) * width * channels + ch] & mask;
                }
                else if (y > 0 && x > 0)
                {
                    const std::int32_t left = hwc[(static_cast<std::size_t>(y) * width + (x - 1)) * channels + ch] & mask;
                    const std::int32_t up = hwc[(static_cast<std::size_t>(y - 1) * width + x) * channels + ch] & mask;
                    pred = (left + up) >> 1;
                }
                const std::int32_t d = (cur - pred) & mask;
                const std::int32_t s = d >= half ? d - (mask + 1) : d;
                out[rowDst + x] = static_cast<std::uint8_t>(s >= 0 ? 2 * s : -2 * s - 1);
            }
        }
    }
    return true;
}

bool DecodePlanarAvgU8(std::span<const std::uint8_t> data,
                       std::uint32_t height,
                       std::uint32_t width,
                       std::uint32_t channels,
                       std::uint32_t bits,
                       std::vector<std::uint8_t>& out,
                       std::string* outError)
{
    if (bits < 1 || bits > 8)
    {
        SetError(outError, "DecodePlanarAvgU8: bits must be in [1, 8]");
        return false;
    }
    const std::size_t planeSize = static_cast<std::size_t>(height) * width;
    const std::size_t total = planeSize * channels;
    if (data.size() < total)
    {
        SetError(outError, "DecodePlanarAvgU8: input buffer too small");
        return false;
    }
    const std::int32_t mask = (1 << bits) - 1;
    out.assign(total, 0);
    std::vector<std::int32_t> prevRow(width, 0);
    std::vector<std::int32_t> curRow(width, 0);

    for (std::uint32_t ch = 0; ch < channels; ++ch)
    {
        const std::size_t chBase = static_cast<std::size_t>(ch) * planeSize;
        std::int32_t left = 0;
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const std::int32_t zz = data[chBase + x];
            const std::int32_t s = (zz & 1) == 0 ? (zz >> 1) : -((zz + 1) >> 1);
            left = (left + s) & mask;
            prevRow[x] = left;
            out[static_cast<std::size_t>(x) * channels + ch] = static_cast<std::uint8_t>(left);
        }
        for (std::uint32_t y = 1; y < height; ++y)
        {
            const std::size_t rowSrc = chBase + static_cast<std::size_t>(y) * width;
            const std::size_t rowDst = static_cast<std::size_t>(y) * width * channels + ch;
            const std::int32_t zz0 = data[rowSrc];
            const std::int32_t s0 = (zz0 & 1) == 0 ? (zz0 >> 1) : -((zz0 + 1) >> 1);
            std::int32_t v = (prevRow[0] + s0) & mask;
            curRow[0] = v;
            out[rowDst] = static_cast<std::uint8_t>(v);
            for (std::uint32_t x = 1; x < width; ++x)
            {
                const std::int32_t zz = data[rowSrc + x];
                const std::int32_t s = (zz & 1) == 0 ? (zz >> 1) : -((zz + 1) >> 1);
                v = (((v + prevRow[x]) >> 1) + s) & mask;
                curRow[x] = v;
                out[rowDst + static_cast<std::size_t>(x) * channels] = static_cast<std::uint8_t>(v);
            }
            prevRow.swap(curRow);
        }
    }
    return true;
}

bool EncodePlanarMedU8(std::span<const std::uint8_t> hwc,
                       std::uint32_t height,
                       std::uint32_t width,
                       std::uint32_t channels,
                       std::span<const std::uint32_t> channelBits,
                       std::vector<std::uint8_t>& out,
                       std::string* outError)
{
    if (channelBits.size() != channels)
    {
        SetError(outError, "EncodePlanarMedU8: channelBits size mismatch");
        return false;
    }
    const std::size_t planeSize = static_cast<std::size_t>(height) * width;
    const std::size_t total = planeSize * channels;
    if (hwc.size() < total)
    {
        SetError(outError, "EncodePlanarMedU8: input buffer too small");
        return false;
    }
    out.assign(total, 0);

    for (std::uint32_t ch = 0; ch < channels; ++ch)
    {
        const std::uint32_t bits = channelBits[ch];
        if (bits < 1 || bits > 8)
        {
            SetError(outError, "EncodePlanarMedU8: channel bits must be in [1, 8]");
            return false;
        }
        const std::int32_t mask = (1 << bits) - 1;
        const std::int32_t half = 1 << (bits - 1);
        const std::size_t chBase = static_cast<std::size_t>(ch) * planeSize;
        for (std::uint32_t y = 0; y < height; ++y)
        {
            const std::size_t rowDst = chBase + static_cast<std::size_t>(y) * width;
            for (std::uint32_t x = 0; x < width; ++x)
            {
                const std::int32_t cur = hwc[(static_cast<std::size_t>(y) * width + x) * channels + ch] & mask;
                std::int32_t pred = 0;
                if (y == 0 && x > 0)
                {
                    pred = hwc[static_cast<std::size_t>(x - 1) * channels + ch] & mask;
                }
                else if (y > 0 && x == 0)
                {
                    pred = hwc[static_cast<std::size_t>(y - 1) * width * channels + ch] & mask;
                }
                else if (y > 0 && x > 0)
                {
                    const std::int32_t a = hwc[(static_cast<std::size_t>(y) * width + (x - 1)) * channels + ch] & mask;
                    const std::int32_t up = hwc[(static_cast<std::size_t>(y - 1) * width + x) * channels + ch] & mask;
                    const std::int32_t tl = hwc[(static_cast<std::size_t>(y - 1) * width + (x - 1)) * channels + ch] & mask;
                    const std::int32_t mn = std::min(a, up);
                    const std::int32_t mx = std::max(a, up);
                    pred = tl >= mx ? mn : (tl <= mn ? mx : a + up - tl);
                }
                const std::int32_t d = (cur - pred) & mask;
                const std::int32_t s = d >= half ? d - (mask + 1) : d;
                out[rowDst + x] = static_cast<std::uint8_t>(s >= 0 ? 2 * s : -2 * s - 1);
            }
        }
    }
    return true;
}

bool DecodePlanarMedU8(std::span<const std::uint8_t> data,
                       std::uint32_t height,
                       std::uint32_t width,
                       std::uint32_t channels,
                       std::span<const std::uint32_t> channelBits,
                       std::vector<std::uint8_t>& out,
                       std::string* outError)
{
    if (channelBits.size() != channels)
    {
        SetError(outError, "DecodePlanarMedU8: channelBits size mismatch");
        return false;
    }
    const std::size_t planeSize = static_cast<std::size_t>(height) * width;
    const std::size_t total = planeSize * channels;
    if (data.size() < total)
    {
        SetError(outError, "DecodePlanarMedU8: input buffer too small");
        return false;
    }
    out.assign(total, 0);
    std::vector<std::int32_t> prevRow(width, 0);
    std::vector<std::int32_t> curRow(width, 0);

    for (std::uint32_t ch = 0; ch < channels; ++ch)
    {
        const std::uint32_t bits = channelBits[ch];
        if (bits < 1 || bits > 8)
        {
            SetError(outError, "DecodePlanarMedU8: channel bits must be in [1, 8]");
            return false;
        }
        const std::int32_t mask = (1 << bits) - 1;
        const std::size_t chBase = static_cast<std::size_t>(ch) * planeSize;
        std::int32_t left = 0;
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const std::int32_t zz = data[chBase + x];
            const std::int32_t s = (zz & 1) == 0 ? (zz >> 1) : -((zz + 1) >> 1);
            left = (left + s) & mask;
            prevRow[x] = left;
            out[static_cast<std::size_t>(x) * channels + ch] = static_cast<std::uint8_t>(left);
        }
        for (std::uint32_t y = 1; y < height; ++y)
        {
            const std::size_t rowSrc = chBase + static_cast<std::size_t>(y) * width;
            const std::size_t rowDst = static_cast<std::size_t>(y) * width * channels + ch;
            const std::int32_t zz0 = data[rowSrc];
            const std::int32_t s0 = (zz0 & 1) == 0 ? (zz0 >> 1) : -((zz0 + 1) >> 1);
            std::int32_t v = (prevRow[0] + s0) & mask;
            curRow[0] = v;
            out[rowDst] = static_cast<std::uint8_t>(v);
            for (std::uint32_t x = 1; x < width; ++x)
            {
                const std::int32_t a = v;
                const std::int32_t up = prevRow[x];
                const std::int32_t tl = prevRow[x - 1];
                const std::int32_t mn = std::min(a, up);
                const std::int32_t mx = std::max(a, up);
                const std::int32_t p = tl >= mx ? mn : (tl <= mn ? mx : a + up - tl);
                const std::int32_t zz = data[rowSrc + x];
                const std::int32_t s = (zz & 1) == 0 ? (zz >> 1) : -((zz + 1) >> 1);
                v = (p + s) & mask;
                curRow[x] = v;
                out[rowDst + static_cast<std::size_t>(x) * channels] = static_cast<std::uint8_t>(v);
            }
            prevRow.swap(curRow);
        }
    }
    return true;
}

std::vector<MipLevel> BuildDeterministicBoxMips(
    std::span<const std::uint8_t> qBase,
    std::uint32_t height,
    std::uint32_t width,
    std::uint32_t channels,
    std::span<const std::uint32_t> channelBits,
    bool mipU8Full)
{
    std::vector<double> chLevels(channels, 255.0);
    std::vector<double> chScale(channels, 1.0);
    for (std::uint32_t c = 0; c < channels; ++c)
    {
        const double lv = static_cast<double>((1U << channelBits[c]) - 1U);
        chLevels[c] = lv;
        chScale[c] = 255.0 / lv;
    }

    MipLevel base{};
    base.Width = width;
    base.Height = height;
    base.Channels = channels;
    base.Data.resize(static_cast<std::size_t>(height) * width * channels);

    const std::size_t npix = static_cast<std::size_t>(height) * width;
    for (std::size_t p = 0; p < npix; ++p)
    {
        const std::size_t off = p * channels;
        for (std::uint32_t c = 0; c < channels; ++c)
        {
            base.Data[off + c] = static_cast<std::uint8_t>(
                std::floor(static_cast<double>(qBase[off + c]) * chScale[c] + 0.5));
        }
    }

    std::vector<MipLevel> levels;
    levels.push_back(std::move(base));

    std::uint32_t curH = height;
    std::uint32_t curW = width;
    while (curH > 1 || curW > 1)
    {
        const MipLevel& prev = levels.back();
        const std::uint32_t nh = std::max(1U, curH >> 1U);
        const std::uint32_t nw = std::max(1U, curW >> 1U);

        MipLevel next{};
        next.Width = nw;
        next.Height = nh;
        next.Channels = channels;
        next.Data.resize(static_cast<std::size_t>(nh) * nw * channels);

        for (std::uint32_t y = 0; y < nh; ++y)
        {
            const std::uint32_t y0 = std::min(2U * y, curH - 1U);
            const std::uint32_t y1 = std::min(2U * y + 1U, curH - 1U);
            for (std::uint32_t x = 0; x < nw; ++x)
            {
                const std::uint32_t x0 = std::min(2U * x, curW - 1U);
                const std::uint32_t x1 = std::min(2U * x + 1U, curW - 1U);
                const std::size_t p00 = (static_cast<std::size_t>(y0) * curW + x0) * channels;
                const std::size_t p01 = (static_cast<std::size_t>(y0) * curW + x1) * channels;
                const std::size_t p10 = (static_cast<std::size_t>(y1) * curW + x0) * channels;
                const std::size_t p11 = (static_cast<std::size_t>(y1) * curW + x1) * channels;
                const std::size_t dst = (static_cast<std::size_t>(y) * nw + x) * channels;
                for (std::uint32_t c = 0; c < channels; ++c)
                {
                    const double avg =
                        (static_cast<double>(prev.Data[p00 + c]) +
                         static_cast<double>(prev.Data[p01 + c]) +
                         static_cast<double>(prev.Data[p10 + c]) +
                         static_cast<double>(prev.Data[p11 + c])) /
                        (4.0 * 255.0);
                    const double clamped = std::clamp(avg, 0.0, 1.0);
                    if (mipU8Full)
                    {
                        next.Data[dst + c] = static_cast<std::uint8_t>(std::floor(clamped * 255.0 + 0.5));
                    }
                    else
                    {
                        const double qn = std::floor(clamped * chLevels[c] + 0.5);
                        next.Data[dst + c] = static_cast<std::uint8_t>(std::floor(qn * chScale[c] + 0.5));
                    }
                }
            }
        }
        levels.push_back(std::move(next));
        curH = nh;
        curW = nw;
    }

    return levels;
}

std::pair<std::vector<float>, std::vector<float>> ComputeTapOffsetsAndWeights(
    std::uint32_t tapCount,
    std::string_view scheme)
{
    if (tapCount <= 1)
    {
        return {{0.0f}, {1.0f}};
    }
    if (scheme == "gauss_legendre")
    {
        if (tapCount == 2)
        {
            const float p = 0.5f / std::sqrt(3.0f);
            return {{-p, p}, {0.5f, 0.5f}};
        }
        if (tapCount == 3)
        {
            const float p = 0.5f * std::sqrt(3.0f / 5.0f);
            return {{-p, 0.0f, p}, {5.0f / 18.0f, 8.0f / 18.0f, 5.0f / 18.0f}};
        }
        if (tapCount == 4)
        {
            const double t = 2.0 * std::sqrt(6.0 / 5.0);
            const float p0 = static_cast<float>(0.5 * std::sqrt((3.0 + t) / 7.0));
            const float p1 = static_cast<float>(0.5 * std::sqrt((3.0 - t) / 7.0));
            const double w0 = (18.0 - std::sqrt(30.0)) / 72.0;
            const double w1 = (18.0 + std::sqrt(30.0)) / 72.0;
            return {{-p0, -p1, p1, p0},
                    {static_cast<float>(w0), static_cast<float>(w1),
                     static_cast<float>(w1), static_cast<float>(w0)}};
        }
    }
    if (scheme == "gaussian")
    {
        std::vector<float> offsets(tapCount, 0.0f);
        std::vector<float> weights(tapCount, 0.0f);
        float sum = 0.0f;
        for (std::uint32_t i = 0; i < tapCount; ++i)
        {
            const float p = -0.5f + static_cast<float>(i) / static_cast<float>(tapCount - 1U);
            offsets[i] = p;
            const float w = std::exp(-0.5f * (p / 0.35f) * (p / 0.35f));
            weights[i] = w;
            sum += w;
        }
        for (float& w : weights)
        {
            w /= sum;
        }
        return {std::move(offsets), std::move(weights)};
    }

    const float scale = 1.0f - 1.0f / static_cast<float>(std::max(2U, tapCount));
    std::vector<float> offsets(tapCount, 0.0f);
    std::vector<float> weights(tapCount, 1.0f / static_cast<float>(tapCount));
    for (std::uint32_t i = 0; i < tapCount; ++i)
    {
        offsets[i] = (-0.5f + static_cast<float>(i) / static_cast<float>(tapCount - 1U)) * scale;
    }
    return {std::move(offsets), std::move(weights)};
}

WgslCost ComputeWgslCost(const AfntcHeader& header)
{
    const std::uint32_t tapsPrimary =
        header.LevelBlend == LevelBlendMode::Learned2Lvl ? header.TapCount * 2U : header.TapCount;
    const bool hasAux = header.AuxRes > 0 && header.AuxChannels > 0;
    const std::uint32_t tapsAux =
        hasAux ? (header.AuxTapCount > 0 ? header.AuxTapCount : std::min(2U, header.TapCount)) : 0U;

    const std::uint32_t spreadMul = header.Agg == AggMode::MeanSpread ? 2U : 1U;
    std::uint32_t featDim = header.PyrChannels * spreadMul;
    if (hasAux)
    {
        featDim += header.AuxChannels * spreadMul;
    }
    std::uint32_t condDim = 4U;
    if (header.Cond == CondMode::Raw3)
    {
        condDim = 3U;
    }
    else if (header.Cond == CondMode::Trig6)
    {
        condDim = 6U;
    }

    std::vector<std::uint32_t> dims;
    dims.push_back(featDim + condDim);
    for (std::uint32_t i = 0; i < header.MlpLayers; ++i)
    {
        dims.push_back(header.MlpHidden);
    }
    dims.push_back(8U);

    std::uint32_t macs = 0;
    for (std::size_t i = 0; i + 1 < dims.size(); ++i)
    {
        macs += dims[i] * dims[i + 1];
    }
    if (header.UseFilm)
    {
        const std::uint32_t filmLayers = std::max(1U, header.MlpLayers);
        macs += filmLayers * (condDim * 2U * header.MlpHidden + 2U * header.MlpHidden);
    }
    if (header.DirectSkip)
    {
        macs += featDim * 8U;
    }
    if (header.LevelBlend == LevelBlendMode::Learned2Lvl)
    {
        macs += condDim * 4U + 4U;
    }
    return WgslCost{macs, tapsPrimary + tapsAux};
}

Footprint ComputeAnisotropicFootprint(std::array<float, 2> duvDx,
                                      std::array<float, 2> duvDy,
                                      float baseRes)
{
    const float jxx = duvDx[0] * baseRes;
    const float jxy = duvDx[1] * baseRes;
    const float jyx = duvDy[0] * baseRes;
    const float jyy = duvDy[1] * baseRes;

    const float a = jxx * jxx + jyx * jyx;
    const float c = jxy * jxy + jyy * jyy;
    const float b = jxx * jxy + jyx * jyy;

    const float trace = a + c;
    const float diff = a - c;
    const float disc = std::sqrt(diff * diff + 4.0f * b * b + 1e-10f);

    const float eigMax = std::max(0.5f * (trace + disc), 1e-6f);
    const float eigMin = std::max(0.5f * (trace - disc), 1e-6f);

    Footprint fp{};
    fp.MinorLod = std::clamp(0.5f * std::log2(eigMin), 0.0f, 6.0f);
    fp.Aspect = std::clamp(std::sqrt(eigMax / eigMin), 1.0f, 16.0f);
    fp.Theta = 0.5f * std::atan2(2.0f * b, diff);
    return fp;
}

std::vector<float> EncodeFootprint(float minorLod, float aspect, float theta, CondMode mode)
{
    const float lodN = std::clamp(minorLod, 0.0f, 6.0f) * 0.25f;
    const float aspC = std::clamp(aspect, 1.0f, 16.0f);
    const float logA = std::log2(aspC) * 0.25f;

    if (mode == CondMode::Raw3)
    {
        constexpr float kPi = std::numbers::pi_v<float>;
        const float thWrap = std::fmod(std::fmod(theta, kPi) + kPi, kPi);
        return {lodN, logA, thWrap / kPi};
    }
    if (mode == CondMode::Trig4)
    {
        return {lodN, logA, std::cos(2.0f * theta), std::sin(2.0f * theta)};
    }
    if (mode == CondMode::Trig6)
    {
        const float excess = std::sqrt(std::max(aspC * aspC - 1.0f, 0.0f)) / 12.0f;
        return {lodN, logA, std::cos(2.0f * theta), std::sin(2.0f * theta), lodN * logA, excess};
    }
    const float ecc = (aspC - 1.0f) / (aspC + 1.0f);
    const float c2 = std::cos(2.0f * theta);
    const float s2 = std::sin(2.0f * theta);
    return {lodN, 0.5f * (1.0f + ecc * c2), 0.5f * ecc * s2, 0.5f * (1.0f - ecc * c2)};
}

float Sigmoid(float x)
{
    if (x >= 0.0f)
    {
        const float e = std::exp(-x);
        return 1.0f / (1.0f + e);
    }
    const float e = std::exp(x);
    return e / (1.0f + e);
}

float ApplyActivation(float x, Activation activation)
{
    switch (activation)
    {
    case Activation::Relu: return x > 0.0f ? x : 0.0f;
    case Activation::Silu: return x * Sigmoid(x);
    case Activation::Relu2:
    {
        const float r = x > 0.0f ? x : 0.0f;
        return r * r;
    }
    case Activation::Gelu: return x * Sigmoid(1.702f * x);
    case Activation::Sin: return std::sin(x);
    }
    return x > 0.0f ? x : 0.0f;
}

std::array<float, 2> DecodeOctToNxNyEnc(float u, float v)
{
    const float nzRaw = 1.0f - std::abs(u) - std::abs(v);
    const float t = std::max(-nzRaw, 0.0f);
    const float nx = u + (u >= 0.0f ? -t : t);
    const float ny = v + (v >= 0.0f ? -t : t);
    const float nz = std::max(nzRaw, 0.05f);
    const float invLen = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz + 1e-8f);
    return {
        std::clamp(nx * invLen * 0.5f + 0.5f, 0.0f, 1.0f),
        std::clamp(ny * invLen * 0.5f + 0.5f, 0.0f, 1.0f)};
}

std::vector<float> SamplePeriodicBilinear(const MipLevel& level, float u, float v)
{
    const int w = static_cast<int>(level.Width);
    const int h = static_cast<int>(level.Height);
    const std::uint32_t c = level.Channels;
    const float uw = u - std::floor(u);
    const float vw = v - std::floor(v);
    const float fx = uw * static_cast<float>(w) - 0.5f;
    const float fy = vw * static_cast<float>(h) - 0.5f;
    const int ix = static_cast<int>(std::floor(fx));
    const int iy = static_cast<int>(std::floor(fy));
    const int x0 = ((ix % w) + w) % w;
    const int y0 = ((iy % h) + h) % h;
    const int x1 = (x0 + 1) % w;
    const int y1 = (y0 + 1) % h;
    const float tx = fx - std::floor(fx);
    const float ty = fy - std::floor(fy);

    const std::size_t p00 = (static_cast<std::size_t>(y0) * level.Width + static_cast<std::size_t>(x0)) * c;
    const std::size_t p10 = (static_cast<std::size_t>(y0) * level.Width + static_cast<std::size_t>(x1)) * c;
    const std::size_t p01 = (static_cast<std::size_t>(y1) * level.Width + static_cast<std::size_t>(x0)) * c;
    const std::size_t p11 = (static_cast<std::size_t>(y1) * level.Width + static_cast<std::size_t>(x1)) * c;

    std::vector<float> out(c, 0.0f);
    for (std::uint32_t ch = 0; ch < c; ++ch)
    {
        const float v00 = static_cast<float>(level.Data[p00 + ch]) / 255.0f;
        const float v10 = static_cast<float>(level.Data[p10 + ch]) / 255.0f;
        const float v01 = static_cast<float>(level.Data[p01 + ch]) / 255.0f;
        const float v11 = static_cast<float>(level.Data[p11 + ch]) / 255.0f;
        const float top = v00 * (1.0f - tx) + v10 * tx;
        const float bot = v01 * (1.0f - tx) + v11 * tx;
        out[ch] = top * (1.0f - ty) + bot * ty;
    }
    return out;
}

bool SerializeAfntc(const EncodeInput& input,
                    std::vector<std::uint8_t>& outBytes,
                    AfntcHeader* outWrittenHeader,
                    std::string* outError)
{
    AfntcHeader hdr = input.Header;
    const std::uint32_t auxBitsFallback = hdr.AuxQuantBits > 0 ? hdr.AuxQuantBits : hdr.QuantBits;
    const std::vector<std::uint32_t> pyrBits =
        ResolveChannelBits(hdr.PyrChannelBits, hdr.PyrChannels, hdr.QuantBits);
    const std::vector<std::uint32_t> auxBits =
        hdr.AuxChannels > 0 ? ResolveChannelBits(hdr.AuxChannelBits, hdr.AuxChannels, auxBitsFallback)
                            : std::vector<std::uint32_t>{};

    hdr.PyrChannelBits = pyrBits;
    hdr.AuxChannelBits = auxBits;
    hdr.PyrLevels.clear();
    hdr.AuxLevels.clear();
    hdr.Weights.clear();

    std::vector<std::uint8_t> rawPayload;

    auto encodePyramid = [&](const std::vector<MipLevel>& levels,
                             const std::vector<std::uint32_t>& chBits,
                             std::vector<LevelMeta>& outMetas) -> bool {
        const std::size_t count =
            hdr.Storage == MipStorage::BaseOnly ? std::min<std::size_t>(1, levels.size()) : levels.size();
        for (std::size_t i = 0; i < count; ++i)
        {
            const MipLevel& lv = levels[i];
            std::vector<std::uint8_t> packed;
            bool ok = false;
            if (hdr.Entropy == EntropyMode::PlanarMed)
            {
                ok = EncodePlanarMedU8(lv.Data, lv.Height, lv.Width, lv.Channels, chBits, packed, outError);
            }
            else if (hdr.Entropy == EntropyMode::PlanarAvg)
            {
                ok = EncodePlanarAvgU8(lv.Data, lv.Height, lv.Width, lv.Channels, chBits[0], packed, outError);
            }
            else
            {
                ok = PackBitsU8(lv.Data, chBits[0], packed, outError);
            }
            if (!ok)
            {
                return false;
            }
            outMetas.push_back(LevelMeta{lv.Height, lv.Width, lv.Channels, static_cast<std::uint32_t>(packed.size())});
            rawPayload.insert(rawPayload.end(), packed.begin(), packed.end());
        }
        return true;
    };

    if (!encodePyramid(input.PyramidQuantLevels, pyrBits, hdr.PyrLevels))
    {
        return false;
    }
    if (!input.AuxQuantLevels.empty() && hdr.AuxChannels > 0)
    {
        if (!encodePyramid(input.AuxQuantLevels, auxBits, hdr.AuxLevels))
        {
            return false;
        }
    }

    std::vector<std::string> names = input.WeightOrder;
    if (names.empty())
    {
        input.Weights.ForEach([&](const std::string& key, const std::vector<float>&) {
            names.push_back(key);
        });
    }

    for (const std::string& name : names)
    {
        const std::vector<float>* wPtr = input.Weights.Find(name);
        const std::vector<std::uint32_t>* sPtr = input.WeightShapes.Find(name);
        if (wPtr == nullptr || sPtr == nullptr)
        {
            SetError(outError, "SerializeAfntc: missing weight or shape for '" + name + "'");
            return false;
        }
        const std::vector<float>& arr = *wPtr;
        const bool isWeightMatrix = name.size() >= 7 && name.compare(name.size() - 7, 7, ".weight") == 0;
        if (hdr.WeightQuant == WeightDtype::Int8 && isWeightMatrix)
        {
            float maxAbs = 0.0f;
            for (float v : arr)
            {
                maxAbs = std::max(maxAbs, std::abs(v));
            }
            const float scale = std::max(maxAbs / 127.0f, 1e-8f);
            for (float v : arr)
            {
                const int q = std::clamp(static_cast<int>(std::lround(v / scale)), -127, 127);
                rawPayload.push_back(static_cast<std::uint8_t>(static_cast<std::int8_t>(q)));
            }
            hdr.Weights.push_back(WeightSpec{name, *sPtr, WeightDtype::Int8, scale, static_cast<std::uint32_t>(arr.size())});
        }
        else
        {
            for (float v : arr)
            {
                WriteU16LE(rawPayload, Float32ToFloat16(v));
            }
            hdr.Weights.push_back(WeightSpec{name, *sPtr, WeightDtype::Fp16, 1.0f, static_cast<std::uint32_t>(arr.size() * 2U)});
        }
    }

    std::vector<std::uint8_t> finalPayload;
    hdr.Compression = CompressionMode::Raw;
    if (input.Compress)
    {
        std::vector<std::uint8_t> compressed;
        if (CompressZlib(rawPayload, compressed, outError) && compressed.size() < rawPayload.size())
        {
            finalPayload = std::move(compressed);
            hdr.Compression = CompressionMode::Zlib;
        }
        else
        {
            finalPayload = rawPayload;
        }
    }
    else
    {
        finalPayload = rawPayload;
    }

    const WgslCost cost = ComputeWgslCost(hdr);
    hdr.WgslMacsPerPixel = cost.Macs;
    hdr.WgslTapsPerPixel = cost.Taps;
    hdr.RawPayloadBytes = static_cast<std::uint32_t>(rawPayload.size());
    hdr.CompressedPayloadBytes = static_cast<std::uint32_t>(finalPayload.size());

    Json j;
    j["format"] = "AFNTC";
    j["version"] = kAfntcVersion;
    j["material_id"] = hdr.MaterialId;
    j["gen_id"] = hdr.GenId;
    j["base_res"] = hdr.BaseRes;
    j["pyr_res"] = hdr.PyrRes;
    j["pyr_channels"] = hdr.PyrChannels;
    j["aux_res"] = hdr.AuxRes;
    j["aux_channels"] = hdr.AuxChannels;
    j["learnable_mips"] = hdr.LearnableMips;
    j["mip_mode"] = hdr.MipMode;
    j["quant_bits"] = hdr.QuantBits;
    j["aux_quant_bits"] = hdr.AuxQuantBits;
    j["pyr_channel_bits"] = hdr.PyrChannelBits;
    j["aux_channel_bits"] = hdr.AuxChannelBits;
    j["mip_u8_full"] = hdr.MipU8Full;
    j["entropy_mode"] = EntropyModeToString(hdr.Entropy);
    j["mip_storage"] = MipStorageToString(hdr.Storage);
    j["pyr_num_mips"] = hdr.PyrNumMips;
    j["aux_num_mips"] = hdr.AuxNumMips;
    j["tap_count"] = hdr.TapCount;
    j["aux_tap_count"] = hdr.AuxTapCount;
    j["tap_scheme"] = hdr.TapScheme;
    j["tap_offsets"] = hdr.TapOffsets;
    j["tap_weights"] = hdr.TapWeights;
    j["aux_offsets"] = hdr.AuxOffsets;
    j["aux_weights"] = hdr.AuxWeights;
    j["span_scale"] = hdr.SpanScale;
    j["aux_span_scale"] = hdr.AuxSpanScale;
    j["span_mode"] = SpanModeToString(hdr.Span);
    j["lod_bias_shift"] = hdr.LodBiasShift;
    j["level_blend"] = LevelBlendModeToString(hdr.LevelBlend);
    j["agg_mode"] = AggModeToString(hdr.Agg);
    j["cond_mode"] = CondModeToString(hdr.Cond);
    j["mlp_hidden"] = hdr.MlpHidden;
    j["mlp_layers"] = hdr.MlpLayers;
    j["activation"] = ActivationToString(hdr.Act);
    j["use_skip"] = hdr.UseSkip;
    j["use_film"] = hdr.UseFilm;
    j["direct_skip"] = hdr.DirectSkip;
    j["normal_mode"] = NormalModeToString(hdr.Normal);
    j["weight_quant"] = WeightDtypeToString(hdr.WeightQuant);
    j["wgsl_macs_per_pixel"] = hdr.WgslMacsPerPixel;
    j["wgsl_taps_per_pixel"] = hdr.WgslTapsPerPixel;

    j["pyr_levels"] = Json::array();
    for (const LevelMeta& lm : hdr.PyrLevels)
    {
        j["pyr_levels"].push_back({{"h", lm.Height}, {"w", lm.Width}, {"c", lm.Channels}, {"nbytes", lm.NumBytes}});
    }
    j["aux_levels"] = Json::array();
    for (const LevelMeta& lm : hdr.AuxLevels)
    {
        j["aux_levels"].push_back({{"h", lm.Height}, {"w", lm.Width}, {"c", lm.Channels}, {"nbytes", lm.NumBytes}});
    }
    j["weights"] = Json::array();
    for (const WeightSpec& ws : hdr.Weights)
    {
        j["weights"].push_back({
            {"name", ws.Name},
            {"shape", ws.Shape},
            {"dtype", WeightDtypeToString(ws.Dtype)},
            {"scale", ws.Scale},
            {"nbytes", ws.NumBytes}});
    }
    j["compression"] = hdr.Compression == CompressionMode::Zlib ? "zlib" : "raw";
    j["raw_payload_bytes"] = hdr.RawPayloadBytes;
    j["compressed_payload_bytes"] = hdr.CompressedPayloadBytes;

    const std::string headerStr = j.dump();
    outBytes.clear();
    outBytes.reserve(10U + headerStr.size() + finalPayload.size());
    outBytes.insert(outBytes.end(), kAfntcMagic, kAfntcMagic + 4);
    WriteU16LE(outBytes, kAfntcVersion);
    WriteU32LE(outBytes, static_cast<std::uint32_t>(headerStr.size()));
    outBytes.insert(outBytes.end(), headerStr.begin(), headerStr.end());
    outBytes.insert(outBytes.end(), finalPayload.begin(), finalPayload.end());

    if (outWrittenHeader != nullptr)
    {
        *outWrittenHeader = hdr;
    }
    return true;
}

bool ParseAfntc(std::span<const std::uint8_t> bytes, AfntcAsset& outAsset, std::string* outError)
{
    if (bytes.size() < 10U)
    {
        SetError(outError, "ParseAfntc: buffer too small");
        return false;
    }
    if (std::memcmp(bytes.data(), kAfntcMagic, 4) != 0)
    {
        SetError(outError, "ParseAfntc: invalid magic header");
        return false;
    }
    const std::uint16_t version = ReadU16LE(bytes, 4);
    if (version != kAfntcVersion)
    {
        SetError(outError, "ParseAfntc: unsupported format version");
        return false;
    }
    const std::uint32_t headerLen = ReadU32LE(bytes, 6);
    if (10U + static_cast<std::size_t>(headerLen) > bytes.size())
    {
        SetError(outError, "ParseAfntc: header length exceeds buffer size");
        return false;
    }

    const std::string_view headerJson(reinterpret_cast<const char*>(bytes.data() + 10U), headerLen);
    const Json j = Json::parse(headerJson.begin(), headerJson.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object())
    {
        SetError(outError, "ParseAfntc: malformed JSON header");
        return false;
    }

    AfntcAsset asset{};
    AfntcHeader& hdr = asset.Header;
    hdr.MaterialId = j.value("material_id", "");
    hdr.GenId = j.value("gen_id", "");
    hdr.BaseRes = j.value("base_res", 1024U);
    hdr.PyrRes = j.value("pyr_res", 512U);
    hdr.PyrChannels = j.value("pyr_channels", 4U);
    hdr.AuxRes = j.value("aux_res", 0U);
    hdr.AuxChannels = j.value("aux_channels", 0U);
    hdr.LearnableMips = j.value("learnable_mips", false);
    hdr.MipMode = j.value("mip_mode", "box");
    hdr.QuantBits = j.value("quant_bits", 8U);
    hdr.AuxQuantBits = j.value("aux_quant_bits", hdr.QuantBits);
    if (j.contains("pyr_channel_bits") && j["pyr_channel_bits"].is_array())
    {
        hdr.PyrChannelBits = j["pyr_channel_bits"].get<std::vector<std::uint32_t>>();
    }
    if (j.contains("aux_channel_bits") && j["aux_channel_bits"].is_array())
    {
        hdr.AuxChannelBits = j["aux_channel_bits"].get<std::vector<std::uint32_t>>();
    }
    hdr.MipU8Full = j.value("mip_u8_full", false);
    hdr.Entropy = ParseEntropyMode(j.value("entropy_mode", "bitpack"));
    hdr.Storage = ParseMipStorage(j.value("mip_storage", "all"));
    hdr.PyrNumMips = j.value("pyr_num_mips", 0U);
    hdr.AuxNumMips = j.value("aux_num_mips", 0U);
    hdr.TapCount = j.value("tap_count", 2U);
    hdr.AuxTapCount = j.value("aux_tap_count", 0U);
    hdr.TapScheme = j.value("tap_scheme", "uniform");
    if (j.contains("tap_offsets") && j["tap_offsets"].is_array())
    {
        hdr.TapOffsets = j["tap_offsets"].get<std::vector<float>>();
    }
    if (j.contains("tap_weights") && j["tap_weights"].is_array())
    {
        hdr.TapWeights = j["tap_weights"].get<std::vector<float>>();
    }
    if (j.contains("aux_offsets") && j["aux_offsets"].is_array())
    {
        hdr.AuxOffsets = j["aux_offsets"].get<std::vector<float>>();
    }
    if (j.contains("aux_weights") && j["aux_weights"].is_array())
    {
        hdr.AuxWeights = j["aux_weights"].get<std::vector<float>>();
    }
    hdr.SpanScale = j.value("span_scale", 0.85f);
    hdr.AuxSpanScale = j.value("aux_span_scale", 0.0f);
    hdr.Span = ParseSpanMode(j.value("span_mode", "linear"));
    hdr.LodBiasShift = j.value("lod_bias_shift", 0.0f);
    hdr.LevelBlend = ParseLevelBlendMode(j.value("level_blend", "trilinear"));
    hdr.Agg = ParseAggMode(j.value("agg_mode", "mean"));
    hdr.Cond = ParseCondMode(j.value("cond_mode", "raw3"));
    hdr.MlpHidden = j.value("mlp_hidden", 32U);
    hdr.MlpLayers = j.value("mlp_layers", 3U);
    hdr.Act = ParseActivation(j.value("activation", "relu"));
    hdr.UseSkip = j.value("use_skip", false);
    hdr.UseFilm = j.value("use_film", false);
    hdr.DirectSkip = j.value("direct_skip", false);
    hdr.Normal = ParseNormalMode(j.value("normal_mode", "xy_direct"));
    hdr.WeightQuant = ParseWeightDtype(j.value("weight_quant", "fp16"));
    hdr.WgslMacsPerPixel = j.value("wgsl_macs_per_pixel", 0U);
    hdr.WgslTapsPerPixel = j.value("wgsl_taps_per_pixel", 0U);
    hdr.Compression = j.value("compression", "raw") == "zlib" ? CompressionMode::Zlib : CompressionMode::Raw;
    hdr.RawPayloadBytes = j.value("raw_payload_bytes", 0U);
    hdr.CompressedPayloadBytes = j.value("compressed_payload_bytes", 0U);

    auto readLevelMetas = [&](const char* key, std::vector<LevelMeta>& outMetas) {
        if (!j.contains(key) || !j[key].is_array())
        {
            return;
        }
        for (const auto& item : j[key])
        {
            outMetas.push_back(LevelMeta{
                item.value("h", 0U),
                item.value("w", 0U),
                item.value("c", 0U),
                item.value("nbytes", 0U)});
        }
    };
    readLevelMetas("pyr_levels", hdr.PyrLevels);
    readLevelMetas("aux_levels", hdr.AuxLevels);

    if (j.contains("weights") && j["weights"].is_array())
    {
        for (const auto& item : j["weights"])
        {
            WeightSpec ws{};
            ws.Name = item.value("name", "");
            if (item.contains("shape") && item["shape"].is_array())
            {
                ws.Shape = item["shape"].get<std::vector<std::uint32_t>>();
            }
            ws.Dtype = ParseWeightDtype(item.value("dtype", "fp16"));
            ws.Scale = item.value("scale", 1.0f);
            ws.NumBytes = item.value("nbytes", 0U);
            hdr.Weights.push_back(std::move(ws));
        }
    }

    const std::span<const std::uint8_t> rawSlice = bytes.subspan(10U + static_cast<std::size_t>(headerLen));
    std::vector<std::uint8_t> decompressed;
    std::span<const std::uint8_t> payload = rawSlice;
    if (hdr.Compression == CompressionMode::Zlib)
    {
        if (!DecompressZlib(rawSlice, hdr.RawPayloadBytes, decompressed, outError))
        {
            return false;
        }
        payload = decompressed;
    }

    std::size_t cursor = 0;
    auto decodePyramid = [&](const std::vector<LevelMeta>& metas,
                             const std::vector<std::uint32_t>& explicitBits,
                             std::uint32_t fallbackBits,
                             std::vector<MipLevel>& outLevels) -> bool {
        if (metas.empty())
        {
            return true;
        }
        const std::uint32_t c = metas[0].Channels;
        const std::vector<std::uint32_t> effBits = ResolveChannelBits(explicitBits, c, fallbackBits);
        for (const LevelMeta& lm : metas)
        {
            if (cursor + lm.NumBytes > payload.size())
            {
                SetError(outError, "ParseAfntc: truncated pyramid payload");
                return false;
            }
            const std::span<const std::uint8_t> chunk = payload.subspan(cursor, lm.NumBytes);
            cursor += lm.NumBytes;
            const std::size_t cnt = static_cast<std::size_t>(lm.Height) * lm.Width * lm.Channels;
            std::vector<std::uint8_t> q;
            bool ok = false;
            if (hdr.Entropy == EntropyMode::PlanarMed)
            {
                ok = DecodePlanarMedU8(chunk, lm.Height, lm.Width, lm.Channels, effBits, q, outError);
            }
            else if (hdr.Entropy == EntropyMode::PlanarAvg)
            {
                ok = DecodePlanarAvgU8(chunk, lm.Height, lm.Width, lm.Channels, effBits[0], q, outError);
            }
            else
            {
                ok = UnpackBitsU8(chunk, cnt, effBits[0], q, outError);
            }
            if (!ok)
            {
                return false;
            }

            if (hdr.Storage == MipStorage::BaseOnly)
            {
                std::vector<MipLevel> rebuilt =
                    BuildDeterministicBoxMips(q, lm.Height, lm.Width, lm.Channels, effBits, hdr.MipU8Full);
                for (MipLevel& lvl : rebuilt)
                {
                    outLevels.push_back(std::move(lvl));
                }
            }
            else
            {
                MipLevel lvl{};
                lvl.Width = lm.Width;
                lvl.Height = lm.Height;
                lvl.Channels = lm.Channels;
                lvl.Data.resize(cnt);
                const std::size_t npix = static_cast<std::size_t>(lm.Height) * lm.Width;
                for (std::size_t p = 0; p < npix; ++p)
                {
                    const std::size_t off = p * lm.Channels;
                    for (std::uint32_t ch = 0; ch < lm.Channels; ++ch)
                    {
                        const double scale = 255.0 / static_cast<double>((1U << effBits[ch]) - 1U);
                        lvl.Data[off + ch] = static_cast<std::uint8_t>(
                            std::floor(static_cast<double>(q[off + ch]) * scale + 0.5));
                    }
                }
                outLevels.push_back(std::move(lvl));
            }
        }
        return true;
    };

    if (!decodePyramid(hdr.PyrLevels, hdr.PyrChannelBits, hdr.QuantBits, asset.PyramidLevels))
    {
        return false;
    }
    if (!decodePyramid(hdr.AuxLevels, hdr.AuxChannelBits, hdr.AuxQuantBits, asset.AuxLevels))
    {
        return false;
    }

    for (const WeightSpec& ws : hdr.Weights)
    {
        if (cursor + ws.NumBytes > payload.size())
        {
            SetError(outError, "ParseAfntc: truncated weight payload for '" + ws.Name + "'");
            return false;
        }
        std::size_t numel = 1;
        for (std::uint32_t dim : ws.Shape)
        {
            numel *= dim;
        }
        std::vector<float> arr(numel, 0.0f);
        const std::span<const std::uint8_t> chunk = payload.subspan(cursor, ws.NumBytes);
        cursor += ws.NumBytes;

        if (ws.Dtype == WeightDtype::Int8)
        {
            if (chunk.size() < numel)
            {
                SetError(outError, "ParseAfntc: int8 weight size mismatch for '" + ws.Name + "'");
                return false;
            }
            for (std::size_t i = 0; i < numel; ++i)
            {
                arr[i] = static_cast<float>(static_cast<std::int8_t>(chunk[i])) * ws.Scale;
            }
        }
        else
        {
            if (chunk.size() < numel * 2U)
            {
                SetError(outError, "ParseAfntc: fp16 weight size mismatch for '" + ws.Name + "'");
                return false;
            }
            for (std::size_t i = 0; i < numel; ++i)
            {
                arr[i] = Float16ToFloat32(ReadU16LE(chunk, i * 2U));
            }
        }
        asset.Weights.InsertOrAssign(ws.Name, std::move(arr));
        asset.WeightShapes.InsertOrAssign(ws.Name, ws.Shape);
    }

    asset.EncodedBytes = bytes.size();
    PackWeightsVec4(asset);
    outAsset = std::move(asset);
    return true;
}

bool EvaluateAfntc(const AfntcAsset& asset,
                   float u,
                   float v,
                   float minorLod,
                   float aspect,
                   float theta,
                   DecodedPbr& outPbr,
                   std::string* outError)
{
    const AfntcHeader& hdr = asset.Header;
    if (asset.PyramidLevels.empty())
    {
        SetError(outError, "EvaluateAfntc: asset has no pyramid levels");
        return false;
    }

    const float aspC = std::clamp(aspect, 1.0f, 16.0f);
    const std::vector<float> cond = EncodeFootprint(minorLod, aspC, theta, hdr.Cond);
    const std::uint32_t condDim = static_cast<std::uint32_t>(cond.size());

    bool useBlendDelta = false;
    float blendDelta = 0.0f;
    if (hdr.LevelBlend == LevelBlendMode::Learned2Lvl)
    {
        const auto* b0w = asset.Weights.Find("blend.0.weight");
        const auto* b0b = asset.Weights.Find("blend.0.bias");
        const auto* b1w = asset.Weights.Find("blend.1.weight");
        const auto* b1b = asset.Weights.Find("blend.1.bias");
        if (b0w && b0b && b1w && b1b)
        {
            std::vector<float> bh = LinearEval(cond, *b0w, b0b, 4U, condDim);
            for (float& val : bh)
            {
                val = std::max(val, 0.0f);
            }
            const std::vector<float> bo = LinearEval(bh, *b1w, b1b, 1U, 4U);
            blendDelta = std::tanh(bo[0]) * 0.35f;
            useBlendDelta = true;
        }
    }

    float aspEff = aspC;
    if (hdr.Span == SpanMode::ExcessSqrt)
    {
        aspEff = std::sqrt(std::max(aspC * aspC - 1.0f, 0.0f));
    }
    else if (hdr.Span == SpanMode::ExcessBlend)
    {
        aspEff = std::sqrt(std::max(aspC * aspC - 0.75f, 0.0f));
    }

    auto sampleAniso = [&](const std::vector<MipLevel>& levels,
                           std::uint32_t channels,
                           std::uint32_t pyrRes,
                           const std::vector<float>& offsets,
                           const std::vector<float>& weights,
                           bool applyBlend,
                           float spanScale) -> std::vector<float> {
        const float lodBias = std::log2(static_cast<float>(hdr.BaseRes) / static_cast<float>(pyrRes));
        const float span = std::pow(2.0f, minorLod) * aspEff * (spanScale / static_cast<float>(hdr.BaseRes));
        const float dx = std::cos(theta) * span;
        const float dy = std::sin(theta) * span;
        const float lodPyr = minorLod - lodBias + hdr.LodBiasShift;

        std::vector<std::vector<float>> taps;
        taps.reserve(offsets.size());
        for (float off : offsets)
        {
            std::vector<float> s = SamplePyramid(
                levels, u + dx * off, v + dy * off, lodPyr, applyBlend && useBlendDelta, blendDelta);
            for (float& val : s)
            {
                val = val * 2.0f - 1.0f;
            }
            taps.push_back(std::move(s));
        }

        std::vector<float> mean(channels, 0.0f);
        for (std::uint32_t c = 0; c < channels; ++c)
        {
            for (std::size_t k = 0; k < offsets.size(); ++k)
            {
                mean[c] += taps[k][c] * weights[k];
            }
        }
        if (hdr.Agg == AggMode::MeanSpread)
        {
            std::vector<float> out;
            out.reserve(channels * 2U);
            out.insert(out.end(), mean.begin(), mean.end());
            for (std::uint32_t c = 0; c < channels; ++c)
            {
                float varAcc = 1e-4f;
                for (std::size_t k = 0; k < offsets.size(); ++k)
                {
                    const float d = taps[k][c] - mean[c];
                    varAcc += d * d * weights[k];
                }
                out.push_back(std::sqrt(varAcc));
            }
            return out;
        }
        return mean;
    };

    std::vector<float> allFeats = sampleAniso(
        asset.PyramidLevels,
        hdr.PyrChannels,
        hdr.PyrRes,
        hdr.TapOffsets,
        hdr.TapWeights,
        hdr.LevelBlend == LevelBlendMode::Learned2Lvl,
        hdr.SpanScale);

    if (!asset.AuxLevels.empty() && hdr.AuxRes > 0 && hdr.AuxChannels > 0)
    {
        const float auxSpan = hdr.AuxSpanScale > 0.0f ? hdr.AuxSpanScale : hdr.SpanScale;
        const std::vector<float> auxFeats = sampleAniso(
            asset.AuxLevels,
            hdr.AuxChannels,
            hdr.AuxRes,
            hdr.AuxOffsets,
            hdr.AuxWeights,
            false,
            auxSpan);
        allFeats.insert(allFeats.end(), auxFeats.begin(), auxFeats.end());
    }

    std::vector<float> h;
    h.reserve(allFeats.size() + cond.size());
    h.insert(h.end(), allFeats.begin(), allFeats.end());
    h.insert(h.end(), cond.begin(), cond.end());

    for (std::uint32_t layer = 0; layer < hdr.MlpLayers; ++layer)
    {
        const std::string wName = "hidden." + std::to_string(layer) + ".weight";
        const std::string bName = "hidden." + std::to_string(layer) + ".bias";
        const auto* wPtr = asset.Weights.Find(wName);
        const auto* bPtr = asset.Weights.Find(bName);
        const auto* sPtr = asset.WeightShapes.Find(wName);
        if (!wPtr || !bPtr || !sPtr || sPtr->size() != 2)
        {
            SetError(outError, "EvaluateAfntc: missing layer weight '" + wName + "'");
            return false;
        }
        std::vector<float> prev = h;
        const std::uint32_t outDim = (*sPtr)[0];
        const std::uint32_t inDim = (*sPtr)[1];
        h = LinearEval(h, *wPtr, bPtr, outDim, inDim);

        if (hdr.UseFilm)
        {
            const std::string fwName = "film." + std::to_string(layer) + ".weight";
            const std::string fbName = "film." + std::to_string(layer) + ".bias";
            const auto* fwPtr = asset.Weights.Find(fwName);
            const auto* fbPtr = asset.Weights.Find(fbName);
            if (fwPtr && fbPtr)
            {
                const std::vector<float> gb = LinearEval(cond, *fwPtr, fbPtr, 2U * outDim, condDim);
                for (std::uint32_t i = 0; i < outDim; ++i)
                {
                    h[i] = h[i] * gb[i] + gb[outDim + i];
                }
            }
        }

        for (float& val : h)
        {
            val = ApplyActivation(val, hdr.Act);
        }
        if (hdr.UseSkip && layer > 0 && prev.size() == h.size())
        {
            for (std::size_t i = 0; i < h.size(); ++i)
            {
                h[i] += prev[i];
            }
        }
    }

    const auto* outW = asset.Weights.Find("out.weight");
    const auto* outB = asset.Weights.Find("out.bias");
    const auto* outShape = asset.WeightShapes.Find("out.weight");
    if (!outW || !outB || !outShape || outShape->size() != 2)
    {
        SetError(outError, "EvaluateAfntc: missing output layer weights");
        return false;
    }
    std::vector<float> raw = LinearEval(h, *outW, outB, 8U, (*outShape)[1]);

    if (hdr.DirectSkip)
    {
        const auto* dirW = asset.Weights.Find("direct.weight");
        const auto* dirShape = asset.WeightShapes.Find("direct.weight");
        if (dirW && dirShape && dirShape->size() == 2)
        {
            const std::vector<float> direct = LinearEval(allFeats, *dirW, nullptr, 8U, (*dirShape)[1]);
            for (std::size_t i = 0; i < 8U; ++i)
            {
                raw[i] += direct[i];
            }
        }
    }

    outPbr.Albedo = {Sigmoid(raw[0]), Sigmoid(raw[1]), Sigmoid(raw[2])};
    outPbr.Roughness = Sigmoid(raw[3]);
    outPbr.Metallic = Sigmoid(raw[4]);
    outPbr.AoHeight = Sigmoid(raw[7]);

    if (hdr.Normal == NormalMode::Oct)
    {
        outPbr.NormalEnc = DecodeOctToNxNyEnc(std::tanh(raw[5]), std::tanh(raw[6]));
    }
    else
    {
        outPbr.NormalEnc = {Sigmoid(raw[5]), Sigmoid(raw[6])};
    }

    const float nxU = std::clamp(outPbr.NormalEnc[0] * 2.0f - 1.0f, -1.0f, 1.0f);
    const float nyU = std::clamp(outPbr.NormalEnc[1] * 2.0f - 1.0f, -1.0f, 1.0f);
    const float nzU = std::sqrt(std::max(1.0f - nxU * nxU - nyU * nyU, 1e-4f));
    outPbr.NormalRgb = {outPbr.NormalEnc[0], outPbr.NormalEnc[1], nzU * 0.5f + 0.5f};
    return true;
}

} // namespace GameEngine::Afntc
