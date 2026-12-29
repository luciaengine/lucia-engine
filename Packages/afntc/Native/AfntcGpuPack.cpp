#include "AfntcGpuPack.h"

#include "AfntcCodec.h"
#include "Rendering/Materials/MaterialDocument.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace GameEngine::Afntc
{
namespace
{

void SetError(std::string* outError, const std::string& msg)
{
    if (outError)
        *outError = msg;
}

std::vector<PackedAfntcTextureMip> ExpandPyramidToRgba8(const std::vector<MipLevel>& levels)
{
    std::vector<PackedAfntcTextureMip> result;
    result.reserve(levels.size());
    for (const MipLevel& lvl : levels)
    {
        PackedAfntcTextureMip out{};
        out.Width = lvl.Width;
        out.Height = lvl.Height;
        const std::size_t pixelCount = static_cast<std::size_t>(lvl.Width) * static_cast<std::size_t>(lvl.Height);
        out.Rgba8.resize(pixelCount * 4u, 0u);
        for (std::size_t p = 0; p < pixelCount; ++p)
        {
            const std::size_t srcBase = p * lvl.Channels;
            const std::size_t dstBase = p * 4u;
            for (std::uint32_t c = 0; c < 4u; ++c)
            {
                if (c < lvl.Channels)
                    out.Rgba8[dstBase + c] = lvl.Data[srcBase + c];
                else
                    out.Rgba8[dstBase + c] = (c == 3u) ? 255u : 0u;
            }
        }
        result.push_back(std::move(out));
    }
    return result;
}

bool AppendLayerRows(PackedAfntcWeightTable& table,
                     const std::vector<float>& weights,
                     const std::vector<float>* bias,
                     std::uint32_t outDim,
                     std::uint32_t inDim,
                     PackedAfntcLayerLayout& outLayout,
                     std::string* outError)
{
    if (inDim + 1u > kAfntcWeightTexWidth)
    {
        SetError(outError, "PackAfntcGpuData: layer input dimension exceeds weight texture width");
        return false;
    }
    if (weights.size() < static_cast<std::size_t>(outDim) * static_cast<std::size_t>(inDim))
    {
        SetError(outError, "PackAfntcGpuData: weight tensor smaller than declared shape");
        return false;
    }
    if (bias && bias->size() < outDim)
    {
        SetError(outError, "PackAfntcGpuData: bias tensor smaller than declared output dimension");
        return false;
    }

    const std::uint32_t outGroups = (outDim + 3u) / 4u;
    const std::uint32_t baseRow = static_cast<std::uint32_t>(table.Rgba16f.size() / (kAfntcWeightTexWidth * 4u));
    table.Rgba16f.resize(static_cast<std::size_t>(baseRow + outGroups) * kAfntcWeightTexWidth * 4u, 0u);

    auto writeTexel = [&](std::uint32_t col, std::uint32_t row, const std::array<float, 4>& vals) {
        const std::size_t off = (static_cast<std::size_t>(row) * kAfntcWeightTexWidth + col) * 4u;
        for (std::size_t i = 0; i < 4u; ++i)
            table.Rgba16f[off + i] = Float32ToFloat16(vals[i]);
    };

    for (std::uint32_t og = 0; og < outGroups; ++og)
    {
        std::array<float, 4> bVals{0.0f, 0.0f, 0.0f, 0.0f};
        for (std::uint32_t r = 0; r < 4u; ++r)
        {
            const std::uint32_t oIdx = og * 4u + r;
            if (bias && oIdx < outDim)
                bVals[r] = (*bias)[oIdx];
        }
        writeTexel(0u, baseRow + og, bVals);

        for (std::uint32_t c = 0; c < inDim; ++c)
        {
            std::array<float, 4> wVals{0.0f, 0.0f, 0.0f, 0.0f};
            for (std::uint32_t r = 0; r < 4u; ++r)
            {
                const std::uint32_t oIdx = og * 4u + r;
                if (oIdx < outDim)
                    wVals[r] = weights[static_cast<std::size_t>(oIdx) * inDim + c];
            }
            writeTexel(1u + c, baseRow + og, wVals);
        }
    }

    outLayout.BaseRow = static_cast<std::int32_t>(baseRow);
    outLayout.InDim = inDim;
    outLayout.OutDim = outDim;
    return true;
}

std::array<float, 4> FetchWeightTexel(const PackedAfntcWeightTable& table, std::uint32_t col, std::uint32_t row)
{
    const std::size_t off = (static_cast<std::size_t>(row) * table.Width + col) * 4u;
    return {
        Float16ToFloat32(table.Rgba16f[off + 0u]),
        Float16ToFloat32(table.Rgba16f[off + 1u]),
        Float16ToFloat32(table.Rgba16f[off + 2u]),
        Float16ToFloat32(table.Rgba16f[off + 3u]),
    };
}

std::vector<float> SamplePackedRgba8Bilinear(const PackedAfntcTextureMip& mip, float u, float v, std::uint32_t channels)
{
    float uu = u - std::floor(u);
    float vv = v - std::floor(v);
    if (uu < 0.0f) uu += 1.0f;
    if (vv < 0.0f) vv += 1.0f;

    const float fx = uu * static_cast<float>(mip.Width) - 0.5f;
    const float fy = vv * static_cast<float>(mip.Height) - 0.5f;
    const std::int64_t ix0 = static_cast<std::int64_t>(std::floor(fx));
    const std::int64_t iy0 = static_cast<std::int64_t>(std::floor(fy));
    const float tx = fx - static_cast<float>(ix0);
    const float ty = fy - static_cast<float>(iy0);

    auto wrap = [](std::int64_t i, std::uint32_t n) -> std::uint32_t {
        const std::int64_t nn = static_cast<std::int64_t>(n);
        std::int64_t r = i % nn;
        if (r < 0) r += nn;
        return static_cast<std::uint32_t>(r);
    };

    const std::uint32_t x0 = wrap(ix0, mip.Width);
    const std::uint32_t y0 = wrap(iy0, mip.Height);
    const std::uint32_t x1 = wrap(ix0 + 1, mip.Width);
    const std::uint32_t y1 = wrap(iy0 + 1, mip.Height);

    std::vector<float> out(channels, 0.0f);
    for (std::uint32_t c = 0; c < channels; ++c)
    {
        const float v00 = static_cast<float>(mip.Rgba8[(static_cast<std::size_t>(y0) * mip.Width + x0) * 4u + c]) / 255.0f;
        const float v10 = static_cast<float>(mip.Rgba8[(static_cast<std::size_t>(y0) * mip.Width + x1) * 4u + c]) / 255.0f;
        const float v01 = static_cast<float>(mip.Rgba8[(static_cast<std::size_t>(y1) * mip.Width + x0) * 4u + c]) / 255.0f;
        const float v11 = static_cast<float>(mip.Rgba8[(static_cast<std::size_t>(y1) * mip.Width + x1) * 4u + c]) / 255.0f;
        const float top = v00 * (1.0f - tx) + v10 * tx;
        const float bot = v01 * (1.0f - tx) + v11 * tx;
        out[c] = top * (1.0f - ty) + bot * ty;
    }
    return out;
}

std::vector<float> SamplePackedPyramid(const std::vector<PackedAfntcTextureMip>& mips,
                                       float u,
                                       float v,
                                       float lod,
                                       std::uint32_t channels,
                                       bool useBlendDelta,
                                       float blendDelta)
{
    const float maxLvl = static_cast<float>(mips.size() - 1u);
    const float lodC = std::clamp(lod, 0.0f, maxLvl);
    const std::size_t l0 = static_cast<std::size_t>(std::floor(lodC));
    const std::size_t l1 = std::min(l0 + 1u, mips.size() - 1u);
    const float frac = lodC - static_cast<float>(l0);
    const float w = useBlendDelta ? std::clamp(frac + blendDelta, 0.0f, 1.0f) : frac;

    std::vector<float> s0 = SamplePackedRgba8Bilinear(mips[l0], u, v, channels);
    if (w == 0.0f || l0 == l1)
        return s0;
    const std::vector<float> s1 = SamplePackedRgba8Bilinear(mips[l1], u, v, channels);
    for (std::size_t i = 0; i < s0.size(); ++i)
        s0[i] = s0[i] * (1.0f - w) + s1[i] * w;
    return s0;
}

std::vector<float> EvalPackedLayer(const PackedAfntcWeightTable& table,
                                   const PackedAfntcLayerLayout& layout,
                                   const std::vector<float>& input,
                                   bool hasBias)
{
    std::vector<float> out(layout.OutDim, 0.0f);
    if (layout.BaseRow < 0)
        return out;
    const std::uint32_t baseRow = static_cast<std::uint32_t>(layout.BaseRow);
    const std::uint32_t outGroups = (layout.OutDim + 3u) / 4u;
    for (std::uint32_t og = 0; og < outGroups; ++og)
    {
        std::array<float, 4> acc = hasBias ? FetchWeightTexel(table, 0u, baseRow + og)
                                           : std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f};
        for (std::uint32_t c = 0; c < layout.InDim; ++c)
        {
            const std::array<float, 4> wv = FetchWeightTexel(table, 1u + c, baseRow + og);
            const float iv = input[c];
            acc[0] += wv[0] * iv;
            acc[1] += wv[1] * iv;
            acc[2] += wv[2] * iv;
            acc[3] += wv[3] * iv;
        }
        for (std::uint32_t r = 0; r < 4u; ++r)
        {
            const std::uint32_t oIdx = og * 4u + r;
            if (oIdx < layout.OutDim)
                out[oIdx] = acc[r];
        }
    }
    return out;
}

} // namespace

bool PackAfntcGpuData(const AfntcAsset& asset,
                      PackedAfntcGpuData& out,
                      std::string* outError)
{
    const AfntcHeader& hdr = asset.Header;
    if (asset.PyramidLevels.empty())
    {
        SetError(outError, "PackAfntcGpuData: asset has no pyramid levels");
        return false;
    }
    if (hdr.MlpLayers > kAfntcMaxMlpLayers)
    {
        SetError(outError, "PackAfntcGpuData: MLP layer count exceeds GPU shader limit (4)");
        return false;
    }
    if (hdr.MlpHidden > kAfntcMaxMlpHidden)
    {
        SetError(outError, "PackAfntcGpuData: MLP hidden width exceeds GPU shader limit (64)");
        return false;
    }
    if (hdr.UseFilm && (hdr.MlpHidden % 4u) != 0u)
    {
        SetError(outError, "PackAfntcGpuData: FiLM requires MlpHidden to be a multiple of 4");
        return false;
    }
    if (hdr.PyrChannels > 4u || hdr.AuxChannels > 4u)
    {
        SetError(outError, "PackAfntcGpuData: pyramid channel count exceeds RGBA8 limit (4)");
        return false;
    }

    PackedAfntcGpuData packed{};
    packed.Pyr0Mips = ExpandPyramidToRgba8(asset.PyramidLevels);
    if (!asset.AuxLevels.empty() && hdr.AuxRes > 0u && hdr.AuxChannels > 0u)
    {
        packed.Pyr1Mips = ExpandPyramidToRgba8(asset.AuxLevels);
        packed.HasAux = true;
    }

    PackedAfntcWeightTable& table = packed.Weights;
    table.Width = kAfntcWeightTexWidth;
    table.Rgba16f.clear();

    for (std::uint32_t layer = 0; layer < hdr.MlpLayers; ++layer)
    {
        const std::string wName = "hidden." + std::to_string(layer) + ".weight";
        const std::string bName = "hidden." + std::to_string(layer) + ".bias";
        const auto* wPtr = asset.Weights.Find(wName);
        const auto* bPtr = asset.Weights.Find(bName);
        const auto* sPtr = asset.WeightShapes.Find(wName);
        if (!wPtr || !bPtr || !sPtr || sPtr->size() != 2u)
        {
            SetError(outError, "PackAfntcGpuData: missing layer weight '" + wName + "'");
            return false;
        }
        if (!AppendLayerRows(table, *wPtr, bPtr, (*sPtr)[0], (*sPtr)[1], table.Hidden[layer], outError))
            return false;

        if (hdr.UseFilm)
        {
            const std::string fwName = "film." + std::to_string(layer) + ".weight";
            const std::string fbName = "film." + std::to_string(layer) + ".bias";
            const auto* fwPtr = asset.Weights.Find(fwName);
            const auto* fbPtr = asset.Weights.Find(fbName);
            const auto* fsPtr = asset.WeightShapes.Find(fwName);
            if (fwPtr && fbPtr && fsPtr && fsPtr->size() == 2u)
            {
                if (!AppendLayerRows(table, *fwPtr, fbPtr, (*fsPtr)[0], (*fsPtr)[1], table.Film[layer], outError))
                    return false;
            }
        }
    }

    const auto* outW = asset.Weights.Find("out.weight");
    const auto* outB = asset.Weights.Find("out.bias");
    const auto* outShape = asset.WeightShapes.Find("out.weight");
    if (!outW || !outB || !outShape || outShape->size() != 2u)
    {
        SetError(outError, "PackAfntcGpuData: missing output layer weights");
        return false;
    }
    if (!AppendLayerRows(table, *outW, outB, (*outShape)[0], (*outShape)[1], table.Out, outError))
        return false;

    if (hdr.DirectSkip)
    {
        const auto* dirW = asset.Weights.Find("direct.weight");
        const auto* dirShape = asset.WeightShapes.Find("direct.weight");
        if (dirW && dirShape && dirShape->size() == 2u)
        {
            if (!AppendLayerRows(table, *dirW, nullptr, (*dirShape)[0], (*dirShape)[1], table.Direct, outError))
                return false;
        }
    }

    if (hdr.LevelBlend == LevelBlendMode::Learned2Lvl)
    {
        const auto* b0w = asset.Weights.Find("blend.0.weight");
        const auto* b0b = asset.Weights.Find("blend.0.bias");
        const auto* b0s = asset.WeightShapes.Find("blend.0.weight");
        const auto* b1w = asset.Weights.Find("blend.1.weight");
        const auto* b1b = asset.Weights.Find("blend.1.bias");
        const auto* b1s = asset.WeightShapes.Find("blend.1.weight");
        if (b0w && b0b && b0s && b0s->size() == 2u && b1w && b1b && b1s && b1s->size() == 2u)
        {
            if (!AppendLayerRows(table, *b0w, b0b, (*b0s)[0], (*b0s)[1], table.Blend0, outError))
                return false;
            if (!AppendLayerRows(table, *b1w, b1b, (*b1s)[0], (*b1s)[1], table.Blend1, outError))
                return false;
        }
    }

    if (table.Rgba16f.empty())
        table.Rgba16f.resize(kAfntcWeightTexWidth * 4u, 0u);
    table.Height = static_cast<std::uint32_t>(table.Rgba16f.size() / (kAfntcWeightTexWidth * 4u));
    out = std::move(packed);
    return true;
}

MaterialDocument BuildAfntcMaterialDocument(const AfntcAsset& asset,
                                            const PackedAfntcGpuData& packed,
                                            std::string_view materialName,
                                            std::array<float, 4> uvParams,
                                            float lodBiasShiftOffset)
{
    const AfntcHeader& hdr = asset.Header;
    const PackedAfntcWeightTable& wt = packed.Weights;

    auto pad4 = [](const std::vector<float>& src) -> std::vector<float> {
        std::vector<float> v(4u, 0.0f);
        for (std::size_t i = 0; i < std::min<std::size_t>(src.size(), 4u); ++i)
            v[i] = src[i];
        return v;
    };

    MaterialDocument doc{};
    doc.schemaVersion = 3;
    doc.materialName = std::string(materialName);
    doc.lightingModel = "StandardPBR";
    doc.surfaceShader = "Surfaces/afntc_pbr.glsl";
    doc.alphaMode = MaterialAlphaMode::Opaque;
    doc.doubleSided = false;

    doc.properties["afntcUvParams"] = std::vector<float>{uvParams[0], uvParams[1], uvParams[2], uvParams[3]};
    doc.properties["afntcArch0"] = std::vector<float>{
        static_cast<float>(hdr.BaseRes),
        static_cast<float>(hdr.PyrRes),
        static_cast<float>(hdr.PyrChannels),
        static_cast<float>(hdr.AuxRes),
    };
    doc.properties["afntcArch1"] = std::vector<float>{
        static_cast<float>(hdr.AuxChannels),
        static_cast<float>(hdr.TapCount),
        static_cast<float>(hdr.AuxTapCount),
        static_cast<float>(static_cast<std::uint8_t>(hdr.Span)),
    };
    doc.properties["afntcDims0"] = std::vector<float>{
        static_cast<float>(static_cast<std::uint8_t>(hdr.Cond)),
        static_cast<float>(hdr.MlpLayers),
        static_cast<float>(hdr.MlpHidden),
        static_cast<float>(static_cast<std::uint8_t>(hdr.Act)),
    };
    doc.properties["afntcDims1"] = std::vector<float>{
        hdr.UseFilm ? 1.0f : 0.0f,
        hdr.UseSkip ? 1.0f : 0.0f,
        hdr.DirectSkip ? 1.0f : 0.0f,
        static_cast<float>(static_cast<std::uint8_t>(hdr.Normal)),
    };
    doc.properties["afntcWeightLayout0"] = std::vector<float>{
        static_cast<float>(wt.Hidden[0].BaseRow),
        static_cast<float>(wt.Hidden[1].BaseRow),
        static_cast<float>(wt.Hidden[2].BaseRow),
        static_cast<float>(wt.Hidden[3].BaseRow),
    };
    doc.properties["afntcWeightLayout1"] = std::vector<float>{
        static_cast<float>(wt.Out.BaseRow),
        static_cast<float>(wt.Film[0].BaseRow),
        static_cast<float>(wt.Direct.BaseRow),
        static_cast<float>(wt.Blend0.BaseRow),
    };
    doc.properties["afntcWeightLayout2"] = std::vector<float>{
        static_cast<float>(wt.Film[1].BaseRow),
        static_cast<float>(wt.Film[2].BaseRow),
        static_cast<float>(wt.Film[3].BaseRow),
        static_cast<float>(wt.Height),
    };
    doc.properties["afntcPyrMeta"] = std::vector<float>{
        static_cast<float>(packed.Pyr0Mips.empty() ? 0u : packed.Pyr0Mips.size() - 1u),
        static_cast<float>(packed.Pyr1Mips.empty() ? 0u : packed.Pyr1Mips.size() - 1u),
        hdr.SpanScale,
        hdr.AuxSpanScale > 0.0f ? hdr.AuxSpanScale : hdr.SpanScale,
    };
    doc.properties["afntcExtra0"] = std::vector<float>{
        hdr.LodBiasShift + lodBiasShiftOffset,
        static_cast<float>(static_cast<std::uint8_t>(hdr.Agg)),
        static_cast<float>(static_cast<std::uint8_t>(hdr.LevelBlend)),
        packed.HasAux ? 1.0f : 0.0f,
    };
    doc.properties["afntcTapOffsets"] = pad4(hdr.TapOffsets);
    doc.properties["afntcTapWeights"] = pad4(hdr.TapWeights);
    doc.properties["afntcAuxTapOffsets"] = pad4(hdr.AuxOffsets);
    doc.properties["afntcAuxTapWeights"] = pad4(hdr.AuxWeights);

    doc.textures["albedoMap"] = std::string{};
    doc.textures["normalMap"] = std::string{};
    doc.textures["metallicRoughnessMap"] = std::string{};
    return doc;
}

bool EvaluatePackedAfntcGpuData(const AfntcAsset& asset,
                                const PackedAfntcGpuData& packed,
                                float u,
                                float v,
                                float minorLod,
                                float aspect,
                                float theta,
                                DecodedPbr& outPbr,
                                std::string* outError)
{
    const AfntcHeader& hdr = asset.Header;
    const PackedAfntcWeightTable& wt = packed.Weights;
    if (packed.Pyr0Mips.empty())
    {
        SetError(outError, "EvaluatePackedAfntcGpuData: empty primary pyramid");
        return false;
    }

    const float aspC = std::clamp(aspect, 1.0f, 16.0f);
    const std::vector<float> cond = EncodeFootprint(minorLod, aspC, theta, hdr.Cond);

    bool useBlendDelta = false;
    float blendDelta = 0.0f;
    if (hdr.LevelBlend == LevelBlendMode::Learned2Lvl && wt.Blend0.BaseRow >= 0 && wt.Blend1.BaseRow >= 0)
    {
        std::vector<float> bh = EvalPackedLayer(wt, wt.Blend0, cond, true);
        for (float& val : bh)
            val = std::max(val, 0.0f);
        const std::vector<float> bo = EvalPackedLayer(wt, wt.Blend1, bh, true);
        blendDelta = std::tanh(bo[0]) * 0.35f;
        useBlendDelta = true;
    }

    float aspEff = aspC;
    if (hdr.Span == SpanMode::ExcessSqrt)
        aspEff = std::sqrt(std::max(aspC * aspC - 1.0f, 0.0f));
    else if (hdr.Span == SpanMode::ExcessBlend)
        aspEff = std::sqrt(std::max(aspC * aspC - 0.75f, 0.0f));

    auto sampleAniso = [&](const std::vector<PackedAfntcTextureMip>& mips,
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
            std::vector<float> s = SamplePackedPyramid(
                mips, u + dx * off, v + dy * off, lodPyr, channels, applyBlend && useBlendDelta, blendDelta);
            for (float& val : s)
                val = val * 2.0f - 1.0f;
            taps.push_back(std::move(s));
        }

        std::vector<float> mean(channels, 0.0f);
        for (std::uint32_t c = 0; c < channels; ++c)
            for (std::size_t k = 0; k < offsets.size(); ++k)
                mean[c] += taps[k][c] * weights[k];

        if (hdr.Agg == AggMode::MeanSpread)
        {
            std::vector<float> out;
            out.reserve(channels * 2u);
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
        packed.Pyr0Mips, hdr.PyrChannels, hdr.PyrRes, hdr.TapOffsets, hdr.TapWeights,
        hdr.LevelBlend == LevelBlendMode::Learned2Lvl, hdr.SpanScale);

    if (packed.HasAux)
    {
        const float auxSpan = hdr.AuxSpanScale > 0.0f ? hdr.AuxSpanScale : hdr.SpanScale;
        const std::vector<float> auxFeats = sampleAniso(
            packed.Pyr1Mips, hdr.AuxChannels, hdr.AuxRes, hdr.AuxOffsets, hdr.AuxWeights, false, auxSpan);
        allFeats.insert(allFeats.end(), auxFeats.begin(), auxFeats.end());
    }

    std::vector<float> h;
    h.reserve(allFeats.size() + cond.size());
    h.insert(h.end(), allFeats.begin(), allFeats.end());
    h.insert(h.end(), cond.begin(), cond.end());

    for (std::uint32_t layer = 0; layer < hdr.MlpLayers; ++layer)
    {
        std::vector<float> prev = h;
        h = EvalPackedLayer(wt, wt.Hidden[layer], h, true);
        if (hdr.UseFilm && wt.Film[layer].BaseRow >= 0)
        {
            const std::vector<float> gb = EvalPackedLayer(wt, wt.Film[layer], cond, true);
            const std::uint32_t outDim = wt.Hidden[layer].OutDim;
            for (std::uint32_t i = 0; i < outDim; ++i)
                h[i] = h[i] * gb[i] + gb[outDim + i];
        }
        for (float& val : h)
            val = ApplyActivation(val, hdr.Act);
        if (hdr.UseSkip && layer > 0 && prev.size() == h.size())
            for (std::size_t i = 0; i < h.size(); ++i)
                h[i] += prev[i];
    }

    std::vector<float> raw = EvalPackedLayer(wt, wt.Out, h, true);
    if (hdr.DirectSkip && wt.Direct.BaseRow >= 0)
    {
        const std::vector<float> direct = EvalPackedLayer(wt, wt.Direct, allFeats, false);
        for (std::size_t i = 0; i < std::min<std::size_t>(raw.size(), direct.size()); ++i)
            raw[i] += direct[i];
    }

    outPbr.Albedo = {Sigmoid(raw[0]), Sigmoid(raw[1]), Sigmoid(raw[2])};
    outPbr.Roughness = Sigmoid(raw[3]);
    outPbr.Metallic = Sigmoid(raw[4]);
    outPbr.AoHeight = Sigmoid(raw[7]);
    if (hdr.Normal == NormalMode::Oct)
        outPbr.NormalEnc = DecodeOctToNxNyEnc(std::tanh(raw[5]), std::tanh(raw[6]));
    else
        outPbr.NormalEnc = {Sigmoid(raw[5]), Sigmoid(raw[6])};
    const float nxU = std::clamp(outPbr.NormalEnc[0] * 2.0f - 1.0f, -1.0f, 1.0f);
    const float nyU = std::clamp(outPbr.NormalEnc[1] * 2.0f - 1.0f, -1.0f, 1.0f);
    const float nzU = std::sqrt(std::max(1.0f - nxU * nxU - nyU * nyU, 1e-4f));
    outPbr.NormalRgb = {outPbr.NormalEnc[0], outPbr.NormalEnc[1], nzU * 0.5f + 0.5f};
    return true;
}

} // namespace GameEngine::Afntc
