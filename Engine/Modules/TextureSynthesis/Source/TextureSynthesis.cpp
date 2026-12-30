// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Multi-scale example-based texture synthesis ported in design from Embark Studios'
// texture-synthesis (MIT) and Arakuma-Studio/JasperEngine.

#include "TextureSynthesis/TextureSynthesis.h"

#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::TextureSynthesis
{
namespace
{

class SplitMix64
{
  public:
    explicit SplitMix64(uint64 seed) : m_State(seed) {}

    uint64 Next()
    {
        const uint64 z = Hashing::SplitMix64(m_State);
        m_State += Hashing::kGoldenRatio64;
        return z;
    }

    int32 RangeInt(int32 maxExclusive)
    {
        if (maxExclusive <= 1)
            return 0;
        return static_cast<int32>(Next() % static_cast<uint64>(maxExclusive));
    }

    float32 NextFloat01()
    {
        return static_cast<float32>((Next() >> 40) * (1.0 / 16777216.0));
    }

  private:
    uint64 m_State = 0;
};

struct Color4
{
    uint8 R = 0;
    uint8 G = 0;
    uint8 B = 0;
    uint8 A = 255;
};

Color4 ReadRgba(const RgbaBuffer& img, int32 x, int32 y)
{
    const size_t idx = (static_cast<size_t>(y) * img.Width + x) * static_cast<size_t>(img.Channels);
    Color4 c{};
    c.R = img.Data[idx];
    c.G = (img.Channels >= 2) ? img.Data[idx + 1] : c.R;
    c.B = (img.Channels >= 3) ? img.Data[idx + 2] : c.R;
    c.A = (img.Channels >= 4) ? img.Data[idx + 3] : 255;
    return c;
}

void WriteRgba(RgbaBuffer& img, int32 x, int32 y, const Color4& c)
{
    const size_t idx = (static_cast<size_t>(y) * img.Width + x) * static_cast<size_t>(img.Channels);
    img.Data[idx] = c.R;
    if (img.Channels >= 2)
        img.Data[idx + 1] = c.G;
    if (img.Channels >= 3)
        img.Data[idx + 2] = c.B;
    if (img.Channels >= 4)
        img.Data[idx + 3] = c.A;
}

RgbaBuffer ResizeBilinear(const RgbaBuffer& src, int32 dstW, int32 dstH)
{
    RgbaBuffer dst = RgbaBuffer::Create(dstW, dstH, src.Channels);
    if (src.Empty() || dstW <= 0 || dstH <= 0)
        return dst;

    for (int32 y = 0; y < dstH; ++y)
    {
        const float32 sy = (dstH > 1) ? (static_cast<float32>(y) * static_cast<float32>(src.Height - 1) / static_cast<float32>(dstH - 1)) : 0.0f;
        const int32 y0 = std::clamp(static_cast<int32>(std::floor(sy)), 0, src.Height - 1);
        const int32 y1 = std::min(y0 + 1, src.Height - 1);
        const float32 ty = sy - static_cast<float32>(y0);

        for (int32 x = 0; x < dstW; ++x)
        {
            const float32 sx = (dstW > 1) ? (static_cast<float32>(x) * static_cast<float32>(src.Width - 1) / static_cast<float32>(dstW - 1)) : 0.0f;
            const int32 x0 = std::clamp(static_cast<int32>(std::floor(sx)), 0, src.Width - 1);
            const int32 x1 = std::min(x0 + 1, src.Width - 1);
            const float32 tx = sx - static_cast<float32>(x0);

            for (int32 c = 0; c < src.Channels; ++c)
            {
                const float32 v00 = static_cast<float32>(src.Data[(static_cast<size_t>(y0) * src.Width + x0) * src.Channels + c]);
                const float32 v10 = static_cast<float32>(src.Data[(static_cast<size_t>(y0) * src.Width + x1) * src.Channels + c]);
                const float32 v01 = static_cast<float32>(src.Data[(static_cast<size_t>(y1) * src.Width + x0) * src.Channels + c]);
                const float32 v11 = static_cast<float32>(src.Data[(static_cast<size_t>(y1) * src.Width + x1) * src.Channels + c]);
                const float32 top = Math::Lerp(v00, v10, tx);
                const float32 bot = Math::Lerp(v01, v11, tx);
                dst.Data[(static_cast<size_t>(y) * dstW + x) * dst.Channels + c] =
                    static_cast<uint8>(std::clamp(std::lround(Math::Lerp(top, bot, ty)), 0L, 255L));
            }
        }
    }
    return dst;
}

std::vector<RgbaBuffer> BuildBlurPyramid(const RgbaBuffer& full, int32 levels)
{
    const int32 clampedLevels = std::max(1, levels);
    std::vector<RgbaBuffer> pyramid;
    pyramid.reserve(static_cast<size_t>(clampedLevels));
    for (int32 i = 0; i < clampedLevels; ++i)
    {
        const int32 shift = clampedLevels - 1 - i;
        if (shift == 0)
        {
            pyramid.push_back(full);
            continue;
        }
        const int32 divisor = 1 << std::min(shift, 10);
        const int32 rw = std::max(2, full.Width / divisor);
        const int32 rh = std::max(2, full.Height / divisor);
        const RgbaBuffer down = ResizeBilinear(full, rw, rh);
        pyramid.push_back(ResizeBilinear(down, full.Width, full.Height));
    }
    return pyramid;
}

int32 WrapOrClamp(int32 v, int32 size, bool wrap)
{
    if (wrap)
    {
        const int32 m = v % size;
        return (m < 0) ? (m + size) : m;
    }
    return std::clamp(v, 0, size - 1);
}

float32 ColorDistSq(const Color4& a, const Color4& b)
{
    const float32 dr = static_cast<float32>(a.R) - static_cast<float32>(b.R);
    const float32 dg = static_cast<float32>(a.G) - static_cast<float32>(b.G);
    const float32 db = static_cast<float32>(a.B) - static_cast<float32>(b.B);
    return dr * dr + dg * dg + db * db;
}

float32 PatchCost(const RgbaBuffer& outImg,
                  const std::vector<uint8>& resolved,
                  const RgbaBuffer& example,
                  const RgbaBuffer* targetGuide,
                  const RgbaBuffer* exampleGuide,
                  int32 ox,
                  int32 oy,
                  int32 ex,
                  int32 ey,
                  int32 radius,
                  bool tiling,
                  float32 guideWeight)
{
    const int32 ow = outImg.Width;
    const int32 oh = outImg.Height;
    const int32 ew = example.Width;
    const int32 eh = example.Height;

    float32 cost = 0.0f;
    int32 samples = 0;

    for (int32 dy = -radius; dy <= radius; ++dy)
    {
        const int32 py = oy + dy;
        if (!tiling && (py < 0 || py >= oh))
            continue;
        const int32 wy = WrapOrClamp(py, oh, tiling);
        const int32 sey = WrapOrClamp(ey + dy, eh, true);

        for (int32 dx = -radius; dx <= radius; ++dx)
        {
            const int32 px = ox + dx;
            if (!tiling && (px < 0 || px >= ow))
                continue;
            const int32 wx = WrapOrClamp(px, ow, tiling);
            const size_t oIdx = static_cast<size_t>(wy) * ow + wx;
            if (!resolved[oIdx])
                continue;

            const int32 sex = WrapOrClamp(ex + dx, ew, true);
            cost += ColorDistSq(ReadRgba(outImg, wx, wy), ReadRgba(example, sex, sey));
            ++samples;
        }
    }

    float32 totalCost = (samples > 0) ? (cost / static_cast<float32>(samples)) : 0.0f;

    if (targetGuide && exampleGuide && !targetGuide->Empty() && !exampleGuide->Empty())
    {
        const Color4 tg = ReadRgba(*targetGuide, ox, oy);
        const Color4 eg = ReadRgba(*exampleGuide, ex, ey);
        const float32 gCost = ColorDistSq(tg, eg);
        totalCost = totalCost * (1.0f - guideWeight) + gCost * guideWeight;
    }

    return totalCost;
}

} // namespace

RgbaBuffer RgbaBuffer::Create(int32 width, int32 height, int32 channels)
{
    RgbaBuffer buf{};
    if (width <= 0 || height <= 0 || channels <= 0)
        return buf;
    buf.Width = width;
    buf.Height = height;
    buf.Channels = channels;
    buf.Data.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * static_cast<size_t>(channels), 0);
    return buf;
}

RgbaBuffer ApplyCoordinateMap(const RgbaBuffer& source,
                              const std::vector<SourceCoord>& coords,
                              int32 outWidth,
                              int32 outHeight)
{
    if (source.Empty() || coords.size() != static_cast<size_t>(outWidth) * static_cast<size_t>(outHeight))
        return {};

    RgbaBuffer out = RgbaBuffer::Create(outWidth, outHeight, source.Channels);
    for (int32 y = 0; y < outHeight; ++y)
    {
        for (int32 x = 0; x < outWidth; ++x)
        {
            const SourceCoord& sc = coords[static_cast<size_t>(y) * outWidth + x];
            const int32 sx = std::clamp(sc.X, 0, source.Width - 1);
            const int32 sy = std::clamp(sc.Y, 0, source.Height - 1);
            const size_t sIdx = (static_cast<size_t>(sy) * source.Width + sx) * source.Channels;
            const size_t dIdx = (static_cast<size_t>(y) * outWidth + x) * out.Channels;
            for (int32 c = 0; c < source.Channels; ++c)
                out.Data[dIdx + c] = source.Data[sIdx + c];
        }
    }
    return out;
}

SynthesisResult Synthesize(const SynthesisRequest& request)
{
    SynthesisResult result{};
    if (request.Examples.empty() || request.Examples[0].Empty())
    {
        result.Error = "At least one non-empty example image is required.";
        return result;
    }

    const RgbaBuffer& baseEx = request.Examples[0];
    const int32 outW = (request.Params.OutputWidth > 0) ? request.Params.OutputWidth : baseEx.Width;
    const int32 outH = (request.Params.OutputHeight > 0) ? request.Params.OutputHeight : baseEx.Height;
    const size_t outPixels = static_cast<size_t>(outW) * static_cast<size_t>(outH);
    const int32 radius = std::clamp(request.Params.PatchRadius, 1, 5);
    const int32 randomCands = std::clamp(request.Params.RandomCandidates, 4, 64);
    const int32 levels = std::max(1, request.Params.PyramidLevels);
    const bool tiling = (request.Params.Mode == SynthesisMode::MakeTileable) ? true : request.Params.Tiling;

    std::vector<std::vector<RgbaBuffer>> examplePyramids;
    examplePyramids.reserve(request.Examples.size());
    for (const auto& ex : request.Examples)
        examplePyramids.push_back(BuildBlurPyramid(ex, levels));

    std::vector<std::vector<RgbaBuffer>> guidePyramids;
    for (const auto& g : request.ExampleGuides)
        guidePyramids.push_back(BuildBlurPyramid(g, levels));

    std::vector<RgbaBuffer> targetGuidePyramid;
    if (!request.TargetGuide.Empty())
        targetGuidePyramid = BuildBlurPyramid(request.TargetGuide, levels);

    std::vector<uint8> locked(outPixels, 0);
    std::vector<uint8> resolved(outPixels, 0);
    std::vector<SourceCoord> coords(outPixels);
    RgbaBuffer outImg = RgbaBuffer::Create(outW, outH, baseEx.Channels);

    SplitMix64 rng(request.Params.Seed);

    if (request.Params.Mode == SynthesisMode::MakeTileable)
    {
        const float32 borderFrac = std::clamp(request.Params.InpaintBorderFraction, 0.05f, 0.45f);
        const int32 bx = std::max(1, static_cast<int32>(std::round(outW * borderFrac)));
        const int32 by = std::max(1, static_cast<int32>(std::round(outH * borderFrac)));
        for (int32 y = 0; y < outH; ++y)
        {
            for (int32 x = 0; x < outW; ++x)
            {
                const bool inBorder = (x < bx || x >= outW - bx || y < by || y >= outH - by);
                if (!inBorder)
                {
                    const size_t idx = static_cast<size_t>(y) * outW + x;
                    locked[idx] = 1;
                    resolved[idx] = 1;
                    const int32 sx = std::clamp(x, 0, baseEx.Width - 1);
                    const int32 sy = std::clamp(y, 0, baseEx.Height - 1);
                    coords[idx] = SourceCoord{sx, sy, 0};
                    WriteRgba(outImg, x, y, ReadRgba(baseEx, sx, sy));
                }
            }
        }
    }
    else if (request.Params.Mode == SynthesisMode::Inpaint && request.InpaintMask.size() == outPixels)
    {
        for (int32 y = 0; y < outH; ++y)
        {
            for (int32 x = 0; x < outW; ++x)
            {
                const size_t idx = static_cast<size_t>(y) * outW + x;
                if (request.InpaintMask[idx] == 0)
                {
                    locked[idx] = 1;
                    resolved[idx] = 1;
                    const int32 sx = std::clamp(x, 0, baseEx.Width - 1);
                    const int32 sy = std::clamp(y, 0, baseEx.Height - 1);
                    coords[idx] = SourceCoord{sx, sy, 0};
                    WriteRgba(outImg, x, y, ReadRgba(baseEx, sx, sy));
                }
            }
        }
    }

    // Build deterministic shuffled visit order of unlocked pixels.
    std::vector<int32> order;
    order.reserve(outPixels);
    for (size_t i = 0; i < outPixels; ++i)
    {
        if (!locked[i])
            order.push_back(static_cast<int32>(i));
    }
    for (size_t i = order.size(); i > 1; --i)
    {
        const size_t j = static_cast<size_t>(rng.RangeInt(static_cast<int32>(i)));
        std::swap(order[i - 1], order[j]);
    }

    // Coarse-to-fine resolution pass using neighbor-propagated + random candidate search.
    const int32 numStages = levels + std::max(0, request.Params.BacktrackStages);
    for (int32 stage = 0; stage < numStages; ++stage)
    {
        const int32 pyrIdx = std::min(stage, levels - 1);
        const RgbaBuffer* tGuide = (pyrIdx < static_cast<int32>(targetGuidePyramid.size()))
                                       ? &targetGuidePyramid[static_cast<size_t>(pyrIdx)]
                                       : nullptr;

        for (int32 pIdx : order)
        {
            const int32 ox = pIdx % outW;
            const int32 oy = pIdx / outW;

            SourceCoord bestCoord = coords[static_cast<size_t>(pIdx)];
            float32 bestCost = std::numeric_limits<float32>::infinity();

            auto consider = [&](int32 exIdx, int32 exX, int32 exY) {
                const RgbaBuffer& exLevel = examplePyramids[static_cast<size_t>(exIdx)][static_cast<size_t>(pyrIdx)];
                const int32 wx = WrapOrClamp(exX, exLevel.Width, true);
                const int32 wy = WrapOrClamp(exY, exLevel.Height, true);
                const RgbaBuffer* eGuide = (exIdx < static_cast<int32>(guidePyramids.size()) &&
                                            pyrIdx < static_cast<int32>(guidePyramids[static_cast<size_t>(exIdx)].size()))
                                               ? &guidePyramids[static_cast<size_t>(exIdx)][static_cast<size_t>(pyrIdx)]
                                               : nullptr;

                const float32 cost = PatchCost(outImg, resolved, exLevel, tGuide, eGuide,
                                               ox, oy, wx, wy, radius, tiling,
                                               Math::Clamp01(request.Params.GuideWeight));
                if (cost < bestCost)
                {
                    bestCost = cost;
                    bestCoord = SourceCoord{wx, wy, exIdx};
                }
            };

            // Propagate candidates from already-resolved 8-neighbors.
            for (int32 dy = -1; dy <= 1; ++dy)
            {
                for (int32 dx = -1; dx <= 1; ++dx)
                {
                    if (dx == 0 && dy == 0)
                        continue;
                    const int32 nx = ox + dx;
                    const int32 ny = oy + dy;
                    if (!tiling && (nx < 0 || ny < 0 || nx >= outW || ny >= outH))
                        continue;
                    const int32 wnx = WrapOrClamp(nx, outW, tiling);
                    const int32 wny = WrapOrClamp(ny, outH, tiling);
                    const size_t nIdx = static_cast<size_t>(wny) * outW + wnx;
                    if (resolved[nIdx])
                    {
                        const SourceCoord& nc = coords[nIdx];
                        consider(nc.ExampleIndex, nc.X - dx, nc.Y - dy);
                    }
                }
            }

            // Random exploration candidates across all examples.
            for (int32 c = 0; c < randomCands; ++c)
            {
                const int32 exIdx = rng.RangeInt(static_cast<int32>(request.Examples.size()));
                const RgbaBuffer& ex = request.Examples[static_cast<size_t>(exIdx)];
                consider(exIdx, rng.RangeInt(ex.Width), rng.RangeInt(ex.Height));
            }

            coords[static_cast<size_t>(pIdx)] = bestCoord;
            resolved[static_cast<size_t>(pIdx)] = 1;
            const RgbaBuffer& chosen = examplePyramids[static_cast<size_t>(bestCoord.ExampleIndex)][static_cast<size_t>(pyrIdx)];
            WriteRgba(outImg, ox, oy, ReadRgba(chosen, bestCoord.X, bestCoord.Y));
        }
    }

    // Final full-resolution color gather.
    for (int32 y = 0; y < outH; ++y)
    {
        for (int32 x = 0; x < outW; ++x)
        {
            const size_t idx = static_cast<size_t>(y) * outW + x;
            const SourceCoord& sc = coords[idx];
            const RgbaBuffer& ex = request.Examples[static_cast<size_t>(std::clamp(sc.ExampleIndex, 0, static_cast<int32>(request.Examples.size()) - 1))];
            WriteRgba(outImg, x, y, ReadRgba(ex, std::clamp(sc.X, 0, ex.Width - 1), std::clamp(sc.Y, 0, ex.Height - 1)));
        }
    }

    result.Output = std::move(outImg);
    result.Coordinates = std::move(coords);
    result.SynthesizedCompanions.reserve(request.CompanionMaps.size());
    for (const auto& companion : request.CompanionMaps)
        result.SynthesizedCompanions.push_back(ApplyCoordinateMap(companion, result.Coordinates, outW, outH));

    return result;
}

std::string SynthesisRecipe::ToJsonString() const
{
    nlohmann::json doc;
    doc["version"] = kFormatVersion;
    doc["examplePath"] = ExamplePath;
    doc["mode"] = static_cast<uint8>(Params.Mode);
    doc["outputWidth"] = Params.OutputWidth;
    doc["outputHeight"] = Params.OutputHeight;
    doc["pyramidLevels"] = Params.PyramidLevels;
    doc["nearestNeighbors"] = Params.NearestNeighbors;
    doc["randomCandidates"] = Params.RandomCandidates;
    doc["backtrackStages"] = Params.BacktrackStages;
    doc["patchRadius"] = Params.PatchRadius;
    doc["guideWeight"] = Params.GuideWeight;
    doc["tiling"] = Params.Tiling;
    doc["seed"] = Params.Seed;
    return doc.dump(2);
}

bool SynthesisRecipe::FromJsonString(std::string_view jsonText, SynthesisRecipe& outRecipe, std::string* outError)
{
    nlohmann::json doc;
    try
    {
        doc = nlohmann::json::parse(jsonText.begin(), jsonText.end());
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = e.what();
        return false;
    }

    if (!doc.is_object())
    {
        if (outError)
            *outError = "Synthesis recipe root must be a JSON object.";
        return false;
    }

    SynthesisRecipe r{};
    r.ExamplePath = doc.value("examplePath", std::string{});
    r.Params.Mode = static_cast<SynthesisMode>(doc.value("mode", uint8{0}));
    r.Params.OutputWidth = doc.value("outputWidth", 0);
    r.Params.OutputHeight = doc.value("outputHeight", 0);
    r.Params.PyramidLevels = doc.value("pyramidLevels", 4);
    r.Params.NearestNeighbors = doc.value("nearestNeighbors", 16);
    r.Params.RandomCandidates = doc.value("randomCandidates", 16);
    r.Params.BacktrackStages = doc.value("backtrackStages", 1);
    r.Params.PatchRadius = doc.value("patchRadius", 2);
    r.Params.GuideWeight = doc.value("guideWeight", 0.8f);
    r.Params.Tiling = doc.value("tiling", true);
    r.Params.Seed = doc.value("seed", static_cast<uint64>(Hashing::kGoldenRatio64));
    outRecipe = std::move(r);
    return true;
}

} // namespace GameEngine::TextureSynthesis
