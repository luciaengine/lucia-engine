#include "TreadmarksMeshBuilder.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::Treadmarks
{
namespace
{

std::array<float, 3> BaseColorForKind(SurfaceKind kind) noexcept
{
    switch (kind)
    {
    case SurfaceKind::Asphalt: return {0.19f, 0.20f, 0.22f};
    case SurfaceKind::Snow: return {0.91f, 0.94f, 0.99f};
    case SurfaceKind::Clay: return {0.43f, 0.30f, 0.21f};
    case SurfaceKind::Dust: return {0.78f, 0.69f, 0.55f};
    case SurfaceKind::Leaves: return {0.56f, 0.34f, 0.18f};
    case SurfaceKind::Puddle: return {0.35f, 0.40f, 0.44f};
    }
    return {0.9f, 0.9f, 0.9f};
}

std::array<float, 3> CutColorForKind(SurfaceKind kind) noexcept
{
    switch (kind)
    {
    case SurfaceKind::Asphalt: return {0.06f, 0.06f, 0.07f};
    case SurfaceKind::Snow: return {0.56f, 0.69f, 0.85f};
    case SurfaceKind::Clay: return {0.20f, 0.13f, 0.08f};
    case SurfaceKind::Dust: return {0.52f, 0.42f, 0.30f};
    case SurfaceKind::Leaves: return {0.18f, 0.12f, 0.08f};
    case SurfaceKind::Puddle: return {0.14f, 0.18f, 0.21f};
    }
    return {0.4f, 0.4f, 0.4f};
}

} // namespace

TreadmarksMeshData BuildTreadmarksMesh(const TreadmarksField& field)
{
    TreadmarksMeshData out;
    const auto& cfg = field.GetConfig();
    const std::uint32_t res = cfg.Resolution;
    const float cell = cfg.CellSize;
    const float half = field.GetHalfExtent();
    const auto& h = field.GetHeights();
    const auto& comp = field.GetCompaction();
    const auto& marks = field.GetMarks();

    out.Width = res;
    out.Height = res;
    const std::size_t verts = static_cast<std::size_t>(res) * res;
    out.Positions.resize(verts * 3u);
    out.Normals.resize(verts * 3u);
    out.Uvs.resize(verts * 2u);
    out.AlbedoRgba.resize(verts * 4u);

    const auto base = BaseColorForKind(cfg.Kind);
    const auto cut = CutColorForKind(cfg.Kind);

    for (std::uint32_t z = 0u; z < res; ++z)
    {
        for (std::uint32_t x = 0u; x < res; ++x)
        {
            const std::size_t idx = static_cast<std::size_t>(z) * res + x;
            const float wx = (static_cast<float>(x) + 0.5f) * cell - half;
            const float wz = (static_cast<float>(z) + 0.5f) * cell - half;
            const float wy = h[idx];

            out.Positions[idx * 3u + 0u] = wx;
            out.Positions[idx * 3u + 1u] = wy;
            out.Positions[idx * 3u + 2u] = wz;

            const float hL = h[static_cast<std::size_t>(z) * res + (x > 0u ? x - 1u : x)];
            const float hR = h[static_cast<std::size_t>(z) * res + (x + 1u < res ? x + 1u : x)];
            const float hD = h[static_cast<std::size_t>(z > 0u ? z - 1u : z) * res + x];
            const float hU = h[static_cast<std::size_t>(z + 1u < res ? z + 1u : z) * res + x];
            const float nx = hL - hR;
            const float ny = 2.0f * cell;
            const float nz = hD - hU;
            const float invLen = 1.0f / std::max(1e-6f, std::sqrt(nx * nx + ny * ny + nz * nz));
            out.Normals[idx * 3u + 0u] = nx * invLen;
            out.Normals[idx * 3u + 1u] = ny * invLen;
            out.Normals[idx * 3u + 2u] = nz * invLen;

            out.Uvs[idx * 2u + 0u] = static_cast<float>(x) / static_cast<float>(std::max(1u, res - 1u));
            out.Uvs[idx * 2u + 1u] = static_cast<float>(z) / static_cast<float>(std::max(1u, res - 1u));

            const float t = std::clamp(std::max(comp[idx] * 0.8f, marks[idx]), 0.0f, 1.0f);
            for (int c = 0; c < 3; ++c)
            {
                const float col = base[c] * (1.0f - t) + cut[c] * t;
                out.AlbedoRgba[idx * 4u + static_cast<std::size_t>(c)] =
                    static_cast<std::uint8_t>(std::clamp(col, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
            out.AlbedoRgba[idx * 4u + 3u] = 255u;
        }
    }

    out.Indices.reserve(static_cast<std::size_t>(res - 1u) * (res - 1u) * 6u);
    for (std::uint32_t z = 0u; z + 1u < res; ++z)
    {
        for (std::uint32_t x = 0u; x + 1u < res; ++x)
        {
            const std::uint32_t i0 = z * res + x;
            const std::uint32_t i1 = i0 + 1u;
            const std::uint32_t i2 = i0 + res;
            const std::uint32_t i3 = i2 + 1u;
            out.Indices.push_back(i0);
            out.Indices.push_back(i2);
            out.Indices.push_back(i1);
            out.Indices.push_back(i1);
            out.Indices.push_back(i2);
            out.Indices.push_back(i3);
        }
    }
    return out;
}

} // namespace GameEngine::Treadmarks
