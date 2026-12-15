// Procedural material graph evaluator adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "ProceduralMaterial/MaterialGraphEvaluator.h"

#include "JobSystem/ParallelAlgorithms.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GameEngine::ProceduralMaterial
{

MaterialImageBuffer MaterialImageBuffer::CreateValue(uint32 width, uint32 height, float32 fill)
{
    MaterialImageBuffer buf;
    buf.Width = width;
    buf.Height = height;
    buf.Channels = 1u;
    buf.Data.assign(static_cast<size_t>(width) * height, fill);
    return buf;
}

MaterialImageBuffer MaterialImageBuffer::CreateColor(uint32 width, uint32 height,
                                                     std::array<float32, 4> fill)
{
    MaterialImageBuffer buf;
    buf.Width = width;
    buf.Height = height;
    buf.Channels = 4u;
    buf.Data.resize(static_cast<size_t>(width) * height * 4u);
    for (size_t i = 0; i < static_cast<size_t>(width) * height; ++i)
    {
        buf.Data[i * 4u + 0u] = fill[0];
        buf.Data[i * 4u + 1u] = fill[1];
        buf.Data[i * 4u + 2u] = fill[2];
        buf.Data[i * 4u + 3u] = fill[3];
    }
    return buf;
}

float32 MaterialImageBuffer::ValueAt(uint32 x, uint32 y) const
{
    if (Empty())
        return 0.0f;
    const uint32 wx = x % Width;
    const uint32 wy = y % Height;
    const size_t idx = static_cast<size_t>(wy) * Width + wx;
    if (Channels == 1u)
        return Data[idx];
    const size_t c = idx * 4u;
    return 0.2126f * Data[c + 0u] + 0.7152f * Data[c + 1u] + 0.0722f * Data[c + 2u];
}

std::array<float32, 4> MaterialImageBuffer::ColorAt(uint32 x, uint32 y) const
{
    if (Empty())
        return {0.0f, 0.0f, 0.0f, 1.0f};
    const uint32 wx = x % Width;
    const uint32 wy = y % Height;
    const size_t idx = static_cast<size_t>(wy) * Width + wx;
    if (Channels == 1u)
    {
        const float32 v = Data[idx];
        return {v, v, v, 1.0f};
    }
    const size_t c = idx * 4u;
    return {Data[c + 0u], Data[c + 1u], Data[c + 2u], Data[c + 3u]};
}

float32 MaterialImageBuffer::SampleWrappedValue(float32 u, float32 v) const
{
    if (Empty())
        return 0.0f;
    const float32 wu = u - std::floor(u);
    const float32 wv = v - std::floor(v);
    const float32 fx = wu * static_cast<float32>(Width);
    const float32 fy = wv * static_cast<float32>(Height);
    const uint32 x0 = static_cast<uint32>(std::floor(fx)) % Width;
    const uint32 y0 = static_cast<uint32>(std::floor(fy)) % Height;
    const uint32 x1 = (x0 + 1u) % Width;
    const uint32 y1 = (y0 + 1u) % Height;
    const float32 tx = fx - std::floor(fx);
    const float32 ty = fy - std::floor(fy);

    const float32 a = ValueAt(x0, y0);
    const float32 b = ValueAt(x1, y0);
    const float32 c = ValueAt(x0, y1);
    const float32 d = ValueAt(x1, y1);
    const float32 ab = a + (b - a) * tx;
    const float32 cd = c + (d - c) * tx;
    return ab + (cd - ab) * ty;
}

std::array<float32, 4> MaterialImageBuffer::SampleWrappedColor(float32 u, float32 v) const
{
    if (Empty())
        return {0.0f, 0.0f, 0.0f, 1.0f};
    const float32 wu = u - std::floor(u);
    const float32 wv = v - std::floor(v);
    const float32 fx = wu * static_cast<float32>(Width);
    const float32 fy = wv * static_cast<float32>(Height);
    const uint32 x0 = static_cast<uint32>(std::floor(fx)) % Width;
    const uint32 y0 = static_cast<uint32>(std::floor(fy)) % Height;
    const uint32 x1 = (x0 + 1u) % Width;
    const uint32 y1 = (y0 + 1u) % Height;
    const float32 tx = fx - std::floor(fx);
    const float32 ty = fy - std::floor(fy);

    const auto c00 = ColorAt(x0, y0);
    const auto c10 = ColorAt(x1, y0);
    const auto c01 = ColorAt(x0, y1);
    const auto c11 = ColorAt(x1, y1);
    std::array<float32, 4> out{};
    for (int k = 0; k < 4; ++k)
    {
        const float32 ab = c00[k] + (c10[k] - c00[k]) * tx;
        const float32 cd = c01[k] + (c11[k] - c01[k]) * tx;
        out[k] = ab + (cd - ab) * ty;
    }
    return out;
}

namespace
{

constexpr float32 kTwoPi = 2.0f * std::numbers::pi_v<float32>;

uint32 Mix32(uint32 x)
{
    x ^= x >> 16u;
    x *= 0x7FEB352Du;
    x ^= x >> 15u;
    x *= 0x846CA68Bu;
    x ^= x >> 16u;
    return x;
}

uint32 HashCell2D(int32 cx, int32 cy, uint32 seed)
{
    return Mix32(static_cast<uint32>(cx) * 374761393u + static_cast<uint32>(cy) * 668265263u +
                 seed * 1274126177u);
}

float32 HashUnit(uint32 h)
{
    return static_cast<float32>(h >> 8u) / static_cast<float32>(1u << 24u);
}

int32 WrapInt(int32 v, int32 period)
{
    const int32 m = v % period;
    return m < 0 ? m + period : m;
}

float32 Fade(float32 t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

float32 PeriodicPerlin2D(float32 u, float32 v, int32 period, uint32 seed)
{
    const int32 p = std::max(1, period);
    const float32 x = u * static_cast<float32>(p);
    const float32 y = v * static_cast<float32>(p);
    const int32 ix = static_cast<int32>(std::floor(x));
    const int32 iy = static_cast<int32>(std::floor(y));
    const float32 fx = x - std::floor(x);
    const float32 fy = y - std::floor(y);

    auto gradDot = [&](int32 gx, int32 gy, float32 dx, float32 dy) -> float32 {
        const uint32 h = HashCell2D(WrapInt(gx, p), WrapInt(gy, p), seed);
        const float32 angle = HashUnit(h) * kTwoPi;
        return std::cos(angle) * dx + std::sin(angle) * dy;
    };

    const float32 n00 = gradDot(ix, iy, fx, fy);
    const float32 n10 = gradDot(ix + 1, iy, fx - 1.0f, fy);
    const float32 n01 = gradDot(ix, iy + 1, fx, fy - 1.0f);
    const float32 n11 = gradDot(ix + 1, iy + 1, fx - 1.0f, fy - 1.0f);

    const float32 sx = Fade(fx);
    const float32 sy = Fade(fy);
    const float32 nx0 = n00 + (n10 - n00) * sx;
    const float32 nx1 = n01 + (n11 - n01) * sx;
    return std::clamp((nx0 + (nx1 - nx0) * sy) * 0.7071f + 0.5f, 0.0f, 1.0f);
}

float32 GetNumParam(const CompiledGraphNode& node, std::string_view key, float32 fallback = 0.0f)
{
    if (const GraphParamValue* p = node.Params.Find(std::string(key)))
        return p->Kind == GraphParamKind::Int ? static_cast<float32>(p->IntValue) : p->NumberValue;
    return fallback;
}

int32 GetIntParam(const CompiledGraphNode& node, std::string_view key, int32 fallback = 0)
{
    if (const GraphParamValue* p = node.Params.Find(std::string(key)))
        return p->IntValue;
    return fallback;
}

std::string_view GetChoiceParam(const CompiledGraphNode& node, std::string_view key,
                                std::string_view fallback = {})
{
    if (const GraphParamValue* p = node.Params.Find(std::string(key)))
        return p->ChoiceValue;
    return fallback;
}

std::array<float32, 4> GetColorParam(const CompiledGraphNode& node, std::string_view key)
{
    if (const GraphParamValue* p = node.Params.Find(std::string(key)))
        return p->ColorValue;
    return {1.0f, 1.0f, 1.0f, 1.0f};
}

const MaterialImageBuffer* ResolveInput(
    const CompiledGraphNode& node, std::string_view portName,
    const std::vector<FlatMap<std::string, MaterialImageBuffer>>& results)
{
    const auto* binding = node.InputBindings.Find(std::string(portName));
    if (binding == nullptr)
        return nullptr;
    return results[binding->first].Find(binding->second);
}

float32 SmoothStep(float32 edge0, float32 edge1, float32 x)
{
    if (edge1 <= edge0)
        return x < edge0 ? 0.0f : 1.0f;
    const float32 t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

std::array<float32, 3> RgbToHsv(float32 r, float32 g, float32 b)
{
    const float32 maxC = std::max({r, g, b});
    const float32 minC = std::min({r, g, b});
    const float32 delta = maxC - minC;
    float32 h = 0.0f;
    if (delta > 1.0e-6f)
    {
        if (maxC == r)
            h = std::fmod((g - b) / delta, 6.0f);
        else if (maxC == g)
            h = (b - r) / delta + 2.0f;
        else
            h = (r - g) / delta + 4.0f;
        h /= 6.0f;
        if (h < 0.0f)
            h += 1.0f;
    }
    const float32 s = maxC > 1.0e-6f ? (delta / maxC) : 0.0f;
    return {h, s, maxC};
}

std::array<float32, 3> HsvToRgb(float32 h, float32 s, float32 v)
{
    const float32 wh = h - std::floor(h);
    const float32 c = v * s;
    const float32 x = c * (1.0f - std::fabs(std::fmod(wh * 6.0f, 2.0f) - 1.0f));
    const float32 m = v - c;
    const int sector = static_cast<int>(std::floor(wh * 6.0f)) % 6;
    float32 r = 0.0f, g = 0.0f, b = 0.0f;
    switch (sector)
    {
    case 0: r = c; g = x; b = 0; break;
    case 1: r = x; g = c; b = 0; break;
    case 2: r = 0; g = c; b = x; break;
    case 3: r = 0; g = x; b = c; break;
    case 4: r = x; g = 0; b = c; break;
    default: r = c; g = 0; b = x; break;
    }
    return {r + m, g + m, b + m};
}

float32 BlendScalar(float32 a, float32 b, std::string_view mode)
{
    if (mode == "multiply")
        return a * b;
    if (mode == "add")
        return a + b;
    if (mode == "subtract")
        return a - b;
    if (mode == "overlay")
        return a < 0.5f ? (2.0f * a * b) : (1.0f - 2.0f * (1.0f - a) * (1.0f - b));
    if (mode == "screen")
        return 1.0f - (1.0f - a) * (1.0f - b);
    if (mode == "min")
        return std::min(a, b);
    if (mode == "max")
        return std::max(a, b);
    return b; // normal
}

float32 MathScalar(float32 a, float32 b, std::string_view op)
{
    if (op == "add")
        return a + b;
    if (op == "subtract")
        return a - b;
    if (op == "multiply")
        return a * b;
    if (op == "divide")
        return std::fabs(b) > 1.0e-6f ? (a / b) : 0.0f;
    if (op == "min")
        return std::min(a, b);
    if (op == "max")
        return std::max(a, b);
    if (op == "power")
        return std::pow(std::max(0.0f, a), b);
    if (op == "modulo")
        return std::fabs(b) > 1.0e-6f ? std::fmod(a, b) : 0.0f;
    if (op == "abs")
        return std::fabs(a);
    if (op == "sine")
        return 0.5f + 0.5f * std::sin(a * kTwoPi);
    return a;
}

template <typename RowFn>
void RunRows(JobSystem::WorkStealingThreadPool* pool, uint32 size, RowFn&& fn)
{
    JobSystem::ParallelFor(
        pool, static_cast<size_t>(size),
        [&](size_t yBegin, size_t yEnd) {
            for (size_t y = yBegin; y < yEnd; ++y)
                fn(static_cast<uint32>(y));
        },
        4u);
}

} // namespace

bool EvaluateMaterialGraph(const CompiledMaterialGraph& graph, BakedMaterialOutputs& outMaps,
                           const MaterialEvalOptions& options)
{
    const uint32 size = options.SizeOverride != 0u ? options.SizeOverride : graph.Size;
    if (size < 8u || size > 4096u || graph.OutputNodeIndex < 0)
        return false;

    const float32 invSize = 1.0f / static_cast<float32>(size);
    JobSystem::WorkStealingThreadPool* pool = options.ThreadPool;
    std::vector<FlatMap<std::string, MaterialImageBuffer>> nodeOutputs(graph.Nodes.size());

    for (size_t idx = 0; idx < graph.Nodes.size(); ++idx)
    {
        const CompiledGraphNode& node = graph.Nodes[idx];
        const uint32 nodeSeed = graph.Seed ^ (node.Id * 0x9E3779B1u);

        if (node.Type == "output")
        {
            outMaps = BakedMaterialOutputs{};
            outMaps.Size = size;
            if (const auto* b = ResolveInput(node, "baseColor", nodeOutputs))
                outMaps.BaseColor = *b;
            if (const auto* n = ResolveInput(node, "normal", nodeOutputs))
                outMaps.Normal = *n;
            if (const auto* m = ResolveInput(node, "metallic", nodeOutputs))
                outMaps.Metallic = *m;
            if (const auto* r = ResolveInput(node, "roughness", nodeOutputs))
                outMaps.Roughness = *r;
            if (const auto* o = ResolveInput(node, "occlusion", nodeOutputs))
                outMaps.Occlusion = *o;
            if (const auto* h = ResolveInput(node, "height", nodeOutputs))
                outMaps.Height = *h;
            if (const auto* e = ResolveInput(node, "emissive", nodeOutputs))
                outMaps.Emissive = *e;
            continue;
        }

        if (node.Type == "uniform")
        {
            const auto color = GetColorParam(node, "color");
            nodeOutputs[idx].InsertOrAssign("out",
                                            MaterialImageBuffer::CreateColor(size, size, color));
        }
        else if (node.Type == "perlin")
        {
            const int32 cells = GetIntParam(node, "cells", 4);
            auto out = MaterialImageBuffer::CreateValue(size, size);
            RunRows(pool, size, [&](uint32 y) {
                const float32 v = static_cast<float32>(y) * invSize;
                for (uint32 x = 0; x < size; ++x)
                {
                    const float32 u = static_cast<float32>(x) * invSize;
                    out.Data[static_cast<size_t>(y) * size + x] =
                        PeriodicPerlin2D(u, v, cells, nodeSeed);
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "fbm")
        {
            const int32 baseCells = GetIntParam(node, "cells", 4);
            const int32 octaves = GetIntParam(node, "octaves", 4);
            const float32 gain = GetNumParam(node, "gain", 0.5f);
            auto out = MaterialImageBuffer::CreateValue(size, size);
            RunRows(pool, size, [&](uint32 y) {
                const float32 v = static_cast<float32>(y) * invSize;
                for (uint32 x = 0; x < size; ++x)
                {
                    const float32 u = static_cast<float32>(x) * invSize;
                    float32 sum = 0.0f;
                    float32 amp = 1.0f;
                    float32 norm = 0.0f;
                    int32 freq = baseCells;
                    for (int32 o = 0; o < octaves; ++o)
                    {
                        sum += amp * PeriodicPerlin2D(u, v, freq, nodeSeed + static_cast<uint32>(o) * 97u);
                        norm += amp;
                        amp *= gain;
                        freq = std::min(1024, freq * 2);
                    }
                    out.Data[static_cast<size_t>(y) * size + x] = norm > 0.0f ? sum / norm : 0.0f;
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "voronoi")
        {
            const int32 cells = std::max(1, GetIntParam(node, "cells", 6));
            const std::string_view mode = GetChoiceParam(node, "mode", "f1");
            auto out = MaterialImageBuffer::CreateValue(size, size);
            RunRows(pool, size, [&](uint32 y) {
                const float32 py = static_cast<float32>(y) * invSize * static_cast<float32>(cells);
                const int32 cy = static_cast<int32>(std::floor(py));
                for (uint32 x = 0; x < size; ++x)
                {
                    const float32 px = static_cast<float32>(x) * invSize * static_cast<float32>(cells);
                    const int32 cx = static_cast<int32>(std::floor(px));
                    float32 d1 = 1.0e9f;
                    float32 d2 = 1.0e9f;
                    float32 bestRand = 0.0f;
                    for (int32 oy = -1; oy <= 1; ++oy)
                    {
                        for (int32 ox = -1; ox <= 1; ++ox)
                        {
                            const int32 gx = cx + ox;
                            const int32 gy = cy + oy;
                            const uint32 h = HashCell2D(WrapInt(gx, cells), WrapInt(gy, cells), nodeSeed);
                            const float32 fx = static_cast<float32>(gx) + HashUnit(h);
                            const float32 fy = static_cast<float32>(gy) + HashUnit(Mix32(h ^ 0x517CC1B7u));
                            const float32 dx = fx - px;
                            const float32 dy = fy - py;
                            const float32 dist = std::sqrt(dx * dx + dy * dy);
                            if (dist < d1)
                            {
                                d2 = d1;
                                d1 = dist;
                                bestRand = HashUnit(Mix32(h ^ 0xA2B3C4D5u));
                            }
                            else if (dist < d2)
                            {
                                d2 = dist;
                            }
                        }
                    }
                    float32 val = std::clamp(d1, 0.0f, 1.0f);
                    if (mode == "edges")
                        val = std::clamp(d2 - d1, 0.0f, 1.0f);
                    else if (mode == "random")
                        val = bestRand;
                    out.Data[static_cast<size_t>(y) * size + x] = val;
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "white")
        {
            auto out = MaterialImageBuffer::CreateValue(size, size);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                    out.Data[static_cast<size_t>(y) * size + x] =
                        HashUnit(HashCell2D(static_cast<int32>(x), static_cast<int32>(y), nodeSeed));
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "gradient")
        {
            const float32 rad = GetNumParam(node, "angle", 0.0f) * std::numbers::pi_v<float32> / 180.0f;
            const int32 repeats = std::max(1, GetIntParam(node, "repeats", 1));
            const bool sineWave = GetChoiceParam(node, "wave", "triangle") == "sine";
            const float32 dirX = std::cos(rad);
            const float32 dirY = std::sin(rad);
            auto out = MaterialImageBuffer::CreateValue(size, size);
            RunRows(pool, size, [&](uint32 y) {
                const float32 v = static_cast<float32>(y) * invSize;
                for (uint32 x = 0; x < size; ++x)
                {
                    const float32 u = static_cast<float32>(x) * invSize;
                    const float32 p = (u * dirX + v * dirY) * static_cast<float32>(repeats);
                    const float32 f = p - std::floor(p);
                    const float32 val = sineWave ? (0.5f + 0.5f * std::sin(f * kTwoPi))
                                                 : (1.0f - std::fabs(2.0f * f - 1.0f));
                    out.Data[static_cast<size_t>(y) * size + x] = std::clamp(val, 0.0f, 1.0f);
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "radial")
        {
            const float32 cx = GetNumParam(node, "x", 0.5f);
            const float32 cy = GetNumParam(node, "y", 0.5f);
            const float32 radius = std::max(1.0e-4f, GetNumParam(node, "radius", 0.5f));
            auto out = MaterialImageBuffer::CreateValue(size, size);
            RunRows(pool, size, [&](uint32 y) {
                const float32 v = static_cast<float32>(y) * invSize;
                for (uint32 x = 0; x < size; ++x)
                {
                    const float32 u = static_cast<float32>(x) * invSize;
                    float32 dx = std::fabs(u - cx);
                    float32 dy = std::fabs(v - cy);
                    if (dx > 0.5f) dx = 1.0f - dx;
                    if (dy > 0.5f) dy = 1.0f - dy;
                    const float32 d = std::sqrt(dx * dx + dy * dy) / radius;
                    out.Data[static_cast<size_t>(y) * size + x] = std::clamp(1.0f - d, 0.0f, 1.0f);
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "bricks")
        {
            const int32 cols = std::max(1, GetIntParam(node, "columns", 4));
            const int32 rows = std::max(1, GetIntParam(node, "rows", 8));
            const float32 mortar = std::clamp(GetNumParam(node, "mortar", 0.05f), 0.0f, 0.45f);
            const float32 offset = GetNumParam(node, "offset", 0.5f);
            const float32 variation = GetNumParam(node, "variation", 0.25f);
            const float32 mortarValue = GetNumParam(node, "mortarValue", 0.1f);
            auto outVal = MaterialImageBuffer::CreateValue(size, size);
            auto outMask = MaterialImageBuffer::CreateValue(size, size);
            RunRows(pool, size, [&](uint32 y) {
                const float32 py = static_cast<float32>(y) * invSize * static_cast<float32>(rows);
                const int32 row = WrapInt(static_cast<int32>(std::floor(py)), rows);
                const float32 fy = py - std::floor(py);
                const float32 rowShift = (row % 2 != 0) ? offset : 0.0f;
                for (uint32 x = 0; x < size; ++x)
                {
                    const float32 px =
                        static_cast<float32>(x) * invSize * static_cast<float32>(cols) + rowShift;
                    const int32 col = WrapInt(static_cast<int32>(std::floor(px)), cols);
                    const float32 fx = px - std::floor(px);
                    const float32 edgeDist = std::min({fx, 1.0f - fx, fy, 1.0f - fy});
                    const float32 mask = SmoothStep(mortar * 0.5f, mortar * 0.5f + 0.02f, edgeDist);
                    const float32 r = HashUnit(HashCell2D(col, row, nodeSeed));
                    const float32 brickTone = std::clamp(0.75f + (r - 0.5f) * variation, 0.0f, 1.0f);
                    const size_t p = static_cast<size_t>(y) * size + x;
                    outMask.Data[p] = mask;
                    outVal.Data[p] = mortarValue + (brickTone - mortarValue) * mask;
                }
            });
            nodeOutputs[idx].InsertOrAssign("value", std::move(outVal));
            nodeOutputs[idx].InsertOrAssign("mask", std::move(outMask));
        }
        else if (node.Type == "checker")
        {
            const int32 cols = std::max(1, GetIntParam(node, "columns", 4));
            const int32 rows = std::max(1, GetIntParam(node, "rows", 4));
            const float32 softness = GetNumParam(node, "softness", 0.0f);
            auto out = MaterialImageBuffer::CreateValue(size, size);
            RunRows(pool, size, [&](uint32 y) {
                const float32 py = static_cast<float32>(y) * invSize * static_cast<float32>(rows);
                const int32 iy = static_cast<int32>(std::floor(py));
                const float32 fy = py - std::floor(py);
                for (uint32 x = 0; x < size; ++x)
                {
                    const float32 px = static_cast<float32>(x) * invSize * static_cast<float32>(cols);
                    const int32 ix = static_cast<int32>(std::floor(px));
                    const float32 fx = px - std::floor(px);
                    float32 val = ((ix + iy) & 1) == 0 ? 1.0f : 0.0f;
                    if (softness > 0.0f)
                    {
                        const float32 ex = std::min(fx, 1.0f - fx);
                        const float32 ey = std::min(fy, 1.0f - fy);
                        const float32 edge = SmoothStep(0.0f, softness, std::min(ex, ey));
                        val = 0.5f + (val - 0.5f) * edge;
                    }
                    out.Data[static_cast<size_t>(y) * size + x] = val;
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "circle" || node.Type == "polygon")
        {
            const bool isPoly = (node.Type == "polygon");
            const float32 cx = GetNumParam(node, "x", 0.5f);
            const float32 cy = GetNumParam(node, "y", 0.5f);
            const float32 radius = std::max(1.0e-4f, GetNumParam(node, "radius", 0.35f));
            const float32 softness = GetNumParam(node, "softness", 0.02f);
            const int32 sides = std::max(3, GetIntParam(node, "sides", 6));
            const float32 rot = GetNumParam(node, "rotation", 0.0f) * std::numbers::pi_v<float32> / 180.0f;
            auto out = MaterialImageBuffer::CreateValue(size, size);
            RunRows(pool, size, [&](uint32 y) {
                const float32 v = static_cast<float32>(y) * invSize;
                for (uint32 x = 0; x < size; ++x)
                {
                    const float32 u = static_cast<float32>(x) * invSize;
                    float32 dx = u - cx;
                    float32 dy = v - cy;
                    if (dx > 0.5f) dx -= 1.0f;
                    if (dx < -0.5f) dx += 1.0f;
                    if (dy > 0.5f) dy -= 1.0f;
                    if (dy < -0.5f) dy += 1.0f;
                    float32 dist = std::sqrt(dx * dx + dy * dy);
                    if (isPoly)
                    {
                        const float32 a = std::atan2(dy, dx) + rot;
                        const float32 sector = kTwoPi / static_cast<float32>(sides);
                        const float32 local = std::fmod(std::fabs(a), sector) - sector * 0.5f;
                        dist = dist * std::cos(local) / std::cos(sector * 0.5f);
                    }
                    out.Data[static_cast<size_t>(y) * size + x] =
                        1.0f - SmoothStep(radius - softness, radius + softness + 1.0e-5f, dist);
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "levels")
        {
            const MaterialImageBuffer* in = ResolveInput(node, "in", nodeOutputs);
            const float32 inLow = GetNumParam(node, "inLow", 0.0f);
            const float32 inHigh = GetNumParam(node, "inHigh", 1.0f);
            const float32 gamma = std::max(1.0e-3f, GetNumParam(node, "gamma", 1.0f));
            const float32 outLow = GetNumParam(node, "outLow", 0.0f);
            const float32 outHigh = GetNumParam(node, "outHigh", 1.0f);
            const float32 invSpan = std::fabs(inHigh - inLow) > 1.0e-6f ? 1.0f / (inHigh - inLow) : 0.0f;
            auto out = MaterialImageBuffer::CreateColor(size, size);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    auto c = in->ColorAt(x, y);
                    for (int k = 0; k < 3; ++k)
                    {
                        const float32 n = std::clamp((c[k] - inLow) * invSpan, 0.0f, 1.0f);
                        c[k] = outLow + (outHigh - outLow) * std::pow(n, 1.0f / gamma);
                    }
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    for (int k = 0; k < 4; ++k)
                        out.Data[dst + k] = c[k];
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "invert")
        {
            const MaterialImageBuffer* in = ResolveInput(node, "in", nodeOutputs);
            auto out = MaterialImageBuffer::CreateColor(size, size);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    const auto c = in->ColorAt(x, y);
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    out.Data[dst + 0u] = 1.0f - c[0];
                    out.Data[dst + 1u] = 1.0f - c[1];
                    out.Data[dst + 2u] = 1.0f - c[2];
                    out.Data[dst + 3u] = c[3];
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "blur")
        {
            const MaterialImageBuffer* in = ResolveInput(node, "in", nodeOutputs);
            const float32 radiusNorm = GetNumParam(node, "radius", 4.0f) / 1024.0f;
            const int32 rPx = std::max(0, static_cast<int32>(std::lround(radiusNorm * static_cast<float32>(size))));
            auto horiz = MaterialImageBuffer::CreateColor(size, size);
            auto out = MaterialImageBuffer::CreateColor(size, size);
            const float32 invK = 1.0f / static_cast<float32>(2 * rPx + 1);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    std::array<float32, 4> acc{0.0f, 0.0f, 0.0f, 0.0f};
                    for (int32 dx = -rPx; dx <= rPx; ++dx)
                    {
                        const uint32 sx = static_cast<uint32>(WrapInt(static_cast<int32>(x) + dx,
                                                                      static_cast<int32>(size)));
                        const auto c = in->ColorAt(sx, y);
                        for (int k = 0; k < 4; ++k)
                            acc[k] += c[k];
                    }
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    for (int k = 0; k < 4; ++k)
                        horiz.Data[dst + k] = acc[k] * invK;
                }
            });
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    std::array<float32, 4> acc{0.0f, 0.0f, 0.0f, 0.0f};
                    for (int32 dy = -rPx; dy <= rPx; ++dy)
                    {
                        const uint32 sy = static_cast<uint32>(WrapInt(static_cast<int32>(y) + dy,
                                                                      static_cast<int32>(size)));
                        const auto c = horiz.ColorAt(x, sy);
                        for (int k = 0; k < 4; ++k)
                            acc[k] += c[k];
                    }
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    for (int k = 0; k < 4; ++k)
                        out.Data[dst + k] = acc[k] * invK;
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "warp")
        {
            const MaterialImageBuffer* in = ResolveInput(node, "in", nodeOutputs);
            const MaterialImageBuffer* map = ResolveInput(node, "map", nodeOutputs);
            const float32 strength = GetNumParam(node, "strength", 0.05f);
            auto out = MaterialImageBuffer::CreateColor(size, size);
            RunRows(pool, size, [&](uint32 y) {
                const float32 v = static_cast<float32>(y) * invSize;
                for (uint32 x = 0; x < size; ++x)
                {
                    const float32 u = static_cast<float32>(x) * invSize;
                    float32 du = 0.0f;
                    float32 dv = 0.0f;
                    if (map != nullptr)
                    {
                        const auto mc = map->ColorAt(x, y);
                        du = (mc[0] - 0.5f) * strength;
                        dv = (mc[1] - 0.5f) * strength;
                    }
                    const auto c = in->SampleWrappedColor(u + du, v + dv);
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    for (int k = 0; k < 4; ++k)
                        out.Data[dst + k] = c[k];
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "transform")
        {
            const MaterialImageBuffer* in = ResolveInput(node, "in", nodeOutputs);
            const float32 offX = GetNumParam(node, "offsetX", 0.0f);
            const float32 offY = GetNumParam(node, "offsetY", 0.0f);
            const float32 scaleX = GetNumParam(node, "scaleX", 1.0f);
            const float32 scaleY = GetNumParam(node, "scaleY", 1.0f);
            const float32 rot = GetNumParam(node, "rotate", 0.0f) * std::numbers::pi_v<float32> / 180.0f;
            const float32 cr = std::cos(rot);
            const float32 sr = std::sin(rot);
            auto out = MaterialImageBuffer::CreateColor(size, size);
            RunRows(pool, size, [&](uint32 y) {
                const float32 v = static_cast<float32>(y) * invSize - 0.5f;
                for (uint32 x = 0; x < size; ++x)
                {
                    const float32 u = static_cast<float32>(x) * invSize - 0.5f;
                    const float32 ru = u * cr - v * sr;
                    const float32 rv = u * sr + v * cr;
                    const auto c = in->SampleWrappedColor(ru * scaleX + 0.5f + offX,
                                                          rv * scaleY + 0.5f + offY);
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    for (int k = 0; k < 4; ++k)
                        out.Data[dst + k] = c[k];
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "normal_from_height")
        {
            const MaterialImageBuffer* h = ResolveInput(node, "height", nodeOutputs);
            const float32 strength = GetNumParam(node, "strength", 2.0f) *
                                     (static_cast<float32>(size) / 256.0f);
            auto out = MaterialImageBuffer::CreateColor(size, size);
            RunRows(pool, size, [&](uint32 y) {
                const uint32 ym = (y + size - 1u) % size;
                const uint32 yp = (y + 1u) % size;
                for (uint32 x = 0; x < size; ++x)
                {
                    const uint32 xm = (x + size - 1u) % size;
                    const uint32 xp = (x + 1u) % size;
                    const float32 dx = (h->ValueAt(xp, y) - h->ValueAt(xm, y)) * strength;
                    const float32 dy = (h->ValueAt(x, yp) - h->ValueAt(x, ym)) * strength;
                    const float32 nx = -dx;
                    const float32 ny = dy; // OpenGL tangent-space (+Y up)
                    const float32 nz = 1.0f;
                    const float32 invLen = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    out.Data[dst + 0u] = nx * invLen * 0.5f + 0.5f;
                    out.Data[dst + 1u] = ny * invLen * 0.5f + 0.5f;
                    out.Data[dst + 2u] = nz * invLen * 0.5f + 0.5f;
                    out.Data[dst + 3u] = 1.0f;
                }
            });
            nodeOutputs[idx].InsertOrAssign("normal", std::move(out));
        }
        else if (node.Type == "ambient_occlusion")
        {
            const MaterialImageBuffer* h = ResolveInput(node, "height", nodeOutputs);
            const float32 radiusPx = std::max(1.0f, GetNumParam(node, "radius", 8.0f) *
                                                        (static_cast<float32>(size) / 1024.0f));
            const float32 strength = GetNumParam(node, "strength", 1.0f);
            auto out = MaterialImageBuffer::CreateValue(size, size);
            static constexpr uint32 kDirs = 8u;
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    const float32 centerH = h->ValueAt(x, y);
                    float32 occ = 0.0f;
                    for (uint32 d = 0; d < kDirs; ++d)
                    {
                        const float32 ang = static_cast<float32>(d) * (kTwoPi / static_cast<float32>(kDirs));
                        const float32 ca = std::cos(ang);
                        const float32 sa = std::sin(ang);
                        float32 maxHorizon = 0.0f;
                        for (uint32 step = 1u; step <= 4u; ++step)
                        {
                            const float32 dist = radiusPx * (static_cast<float32>(step) / 4.0f);
                            const float32 su = (static_cast<float32>(x) + ca * dist) * invSize;
                            const float32 sv = (static_cast<float32>(y) + sa * dist) * invSize;
                            const float32 dh = h->SampleWrappedValue(su, sv) - centerH;
                            if (dh > 0.0f)
                            {
                                const float32 slope = dh * 8.0f / std::max(0.25f, dist);
                                maxHorizon = std::max(maxHorizon, slope / (1.0f + slope));
                            }
                        }
                        occ += maxHorizon;
                    }
                    const float32 ao = 1.0f - std::clamp((occ / static_cast<float32>(kDirs)) * strength, 0.0f, 1.0f);
                    out.Data[static_cast<size_t>(y) * size + x] = ao;
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "ramp")
        {
            const MaterialImageBuffer* in = ResolveInput(node, "in", nodeOutputs);
            std::vector<GradientStop> stops;
            if (const GraphParamValue* p = node.Params.Find("stops"))
                stops = p->StopsValue;
            if (stops.empty())
                stops = {{0.0f, {0.0f, 0.0f, 0.0f, 1.0f}}, {1.0f, {1.0f, 1.0f, 1.0f, 1.0f}}};
            std::sort(stops.begin(), stops.end(), [](const GradientStop& a, const GradientStop& b) {
                return a.Position < b.Position;
            });
            auto out = MaterialImageBuffer::CreateColor(size, size);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    const float32 v = std::clamp(in->ValueAt(x, y), 0.0f, 1.0f);
                    std::array<float32, 4> c = stops.back().Color;
                    if (v <= stops.front().Position)
                    {
                        c = stops.front().Color;
                    }
                    else
                    {
                        for (size_t s = 0; s + 1u < stops.size(); ++s)
                        {
                            if (v <= stops[s + 1u].Position)
                            {
                                const float32 span = stops[s + 1u].Position - stops[s].Position;
                                const float32 t = span > 1.0e-6f ? (v - stops[s].Position) / span : 0.0f;
                                for (int k = 0; k < 4; ++k)
                                    c[k] = stops[s].Color[k] + (stops[s + 1u].Color[k] - stops[s].Color[k]) * t;
                                break;
                            }
                        }
                    }
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    for (int k = 0; k < 4; ++k)
                        out.Data[dst + k] = c[k];
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "hsv")
        {
            const MaterialImageBuffer* in = ResolveInput(node, "in", nodeOutputs);
            const float32 hueShift = GetNumParam(node, "hue", 0.0f);
            const float32 satMul = GetNumParam(node, "saturation", 1.0f);
            const float32 valMul = GetNumParam(node, "brightness", 1.0f);
            auto out = MaterialImageBuffer::CreateColor(size, size);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    const auto c = in->ColorAt(x, y);
                    const auto hsv = RgbToHsv(c[0], c[1], c[2]);
                    const auto rgb = HsvToRgb(hsv[0] + hueShift, std::clamp(hsv[1] * satMul, 0.0f, 1.0f),
                                              std::max(0.0f, hsv[2] * valMul));
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    out.Data[dst + 0u] = rgb[0];
                    out.Data[dst + 1u] = rgb[1];
                    out.Data[dst + 2u] = rgb[2];
                    out.Data[dst + 3u] = c[3];
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "grayscale")
        {
            const MaterialImageBuffer* in = ResolveInput(node, "in", nodeOutputs);
            auto out = MaterialImageBuffer::CreateValue(size, size);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                    out.Data[static_cast<size_t>(y) * size + x] = in->ValueAt(x, y);
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "split")
        {
            const MaterialImageBuffer* in = ResolveInput(node, "in", nodeOutputs);
            auto r = MaterialImageBuffer::CreateValue(size, size);
            auto g = MaterialImageBuffer::CreateValue(size, size);
            auto b = MaterialImageBuffer::CreateValue(size, size);
            auto a = MaterialImageBuffer::CreateValue(size, size);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    const auto c = in->ColorAt(x, y);
                    const size_t dst = static_cast<size_t>(y) * size + x;
                    r.Data[dst] = c[0];
                    g.Data[dst] = c[1];
                    b.Data[dst] = c[2];
                    a.Data[dst] = c[3];
                }
            });
            nodeOutputs[idx].InsertOrAssign("r", std::move(r));
            nodeOutputs[idx].InsertOrAssign("g", std::move(g));
            nodeOutputs[idx].InsertOrAssign("b", std::move(b));
            nodeOutputs[idx].InsertOrAssign("a", std::move(a));
        }
        else if (node.Type == "combine")
        {
            const MaterialImageBuffer* r = ResolveInput(node, "r", nodeOutputs);
            const MaterialImageBuffer* g = ResolveInput(node, "g", nodeOutputs);
            const MaterialImageBuffer* b = ResolveInput(node, "b", nodeOutputs);
            const MaterialImageBuffer* a = ResolveInput(node, "a", nodeOutputs);
            auto out = MaterialImageBuffer::CreateColor(size, size);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    out.Data[dst + 0u] = r != nullptr ? r->ValueAt(x, y) : 0.0f;
                    out.Data[dst + 1u] = g != nullptr ? g->ValueAt(x, y) : 0.0f;
                    out.Data[dst + 2u] = b != nullptr ? b->ValueAt(x, y) : 0.0f;
                    out.Data[dst + 3u] = a != nullptr ? a->ValueAt(x, y) : 1.0f;
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "blend")
        {
            const MaterialImageBuffer* a = ResolveInput(node, "a", nodeOutputs);
            const MaterialImageBuffer* b = ResolveInput(node, "b", nodeOutputs);
            const MaterialImageBuffer* mask = ResolveInput(node, "mask", nodeOutputs);
            const std::string_view mode = GetChoiceParam(node, "mode", "normal");
            const float32 opacity = GetNumParam(node, "opacity", 1.0f);
            auto out = MaterialImageBuffer::CreateColor(size, size);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    const auto ca = a->ColorAt(x, y);
                    const auto cb = b->ColorAt(x, y);
                    const float32 w = opacity * (mask != nullptr ? std::clamp(mask->ValueAt(x, y), 0.0f, 1.0f) : 1.0f);
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    for (int k = 0; k < 3; ++k)
                    {
                        const float32 blended = BlendScalar(ca[k], cb[k], mode);
                        out.Data[dst + k] = ca[k] + (blended - ca[k]) * w;
                    }
                    out.Data[dst + 3u] = ca[3];
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "math")
        {
            const MaterialImageBuffer* a = ResolveInput(node, "a", nodeOutputs);
            const MaterialImageBuffer* b = ResolveInput(node, "b", nodeOutputs);
            const float32 bScalar = GetNumParam(node, "b", 1.0f);
            const std::string_view op = GetChoiceParam(node, "op", "multiply");
            auto out = MaterialImageBuffer::CreateColor(size, size);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    const auto ca = a->ColorAt(x, y);
                    const auto cb = b != nullptr ? b->ColorAt(x, y)
                                                 : std::array<float32, 4>{bScalar, bScalar, bScalar, 1.0f};
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    for (int k = 0; k < 3; ++k)
                        out.Data[dst + k] = MathScalar(ca[k], cb[k], op);
                    out.Data[dst + 3u] = ca[3];
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "clamp")
        {
            const MaterialImageBuffer* in = ResolveInput(node, "in", nodeOutputs);
            const float32 minV = GetNumParam(node, "min", 0.0f);
            const float32 maxV = GetNumParam(node, "max", 1.0f);
            const float32 lo = std::min(minV, maxV);
            const float32 hi = std::max(minV, maxV);
            auto out = MaterialImageBuffer::CreateColor(size, size);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    const auto c = in->ColorAt(x, y);
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    for (int k = 0; k < 3; ++k)
                        out.Data[dst + k] = std::clamp(c[k], lo, hi);
                    out.Data[dst + 3u] = c[3];
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
        else if (node.Type == "mix")
        {
            const MaterialImageBuffer* a = ResolveInput(node, "a", nodeOutputs);
            const MaterialImageBuffer* b = ResolveInput(node, "b", nodeOutputs);
            const MaterialImageBuffer* tMap = ResolveInput(node, "t", nodeOutputs);
            const float32 factor = GetNumParam(node, "factor", 0.5f);
            auto out = MaterialImageBuffer::CreateColor(size, size);
            RunRows(pool, size, [&](uint32 y) {
                for (uint32 x = 0; x < size; ++x)
                {
                    const auto ca = a->ColorAt(x, y);
                    const auto cb = b->ColorAt(x, y);
                    const float32 t = tMap != nullptr ? std::clamp(tMap->ValueAt(x, y), 0.0f, 1.0f) : factor;
                    const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
                    for (int k = 0; k < 4; ++k)
                        out.Data[dst + k] = ca[k] + (cb[k] - ca[k]) * t;
                }
            });
            nodeOutputs[idx].InsertOrAssign("out", std::move(out));
        }
    }

    return true;
}

} // namespace GameEngine::ProceduralMaterial
