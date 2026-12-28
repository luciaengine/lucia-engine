#include "Engine/Weather/SnowTrackField.h"

// Adapted from dxu/wobble-fx (snow/docs/noise.mjs, snow/docs/snow/tracks.mjs, and
// snow/docs/powder/billows.mjs, MIT License, Copyright (c) 2026 dxu).
// PCG3D integer hash adapted from markjarzynski/PCG3D (MIT License, Copyright 2020
// Mark Jarzynski & Marc Olano). See THIRD_PARTY_NOTICES.md.

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace GameEngine::Engine
{
namespace
{

using Mathematics::Vector2;
using Mathematics::Vector3;

constexpr float32 kTwoPi = 2.0f * std::numbers::pi_v<float32>;
constexpr float32 kInv24Bit = 1.0f / 16777216.0f;

// Matches Engine/Modules/Rendering/Shaders/Includes/integer_hash.glsl (PCG RXS-M-XS).
uint32 HashU32(uint32 key)
{
    uint32 state = key * 747796405u + 2891336453u;
    uint32 word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

uint32 CellSeed2D(int32 cx, int32 cy)
{
    return HashU32(static_cast<uint32>(cx) + HashU32(static_cast<uint32>(cy) + 0x9E3779B9u));
}

float32 NextRand(uint32& seed)
{
    seed = HashU32(seed + 0x9E3779B9u);
    return static_cast<float32>(seed >> 8u) * kInv24Bit;
}

float32 SnowWave(const Vector2& p)
{
    const int32 cellX = static_cast<int32>(std::floor(p.x));
    const int32 cellY = static_cast<int32>(std::floor(p.y));
    const float32 fx = p.x - static_cast<float32>(cellX);
    const float32 fy = p.y - static_cast<float32>(cellY);
    const float32 bx = Math::SmootherStep(0.0f, 1.0f, fx);
    const float32 by = Math::SmootherStep(0.0f, 1.0f, fy);

    auto cornerDot = [fx, fy, cellX, cellY](int32 ox, int32 oy) -> float32
    {
        uint32 seed = CellSeed2D(cellX + ox, cellY + oy);
        const float32 angle = kTwoPi * NextRand(seed);
        return std::cos(angle) * (fx - static_cast<float32>(ox))
             + std::sin(angle) * (fy - static_cast<float32>(oy));
    };

    const float32 c00 = cornerDot(0, 0);
    const float32 c10 = cornerDot(1, 0);
    const float32 c01 = cornerDot(0, 1);
    const float32 c11 = cornerDot(1, 1);
    return 1.5f * Math::Lerp(Math::Lerp(c00, c10, bx), Math::Lerp(c01, c11, bx), by);
}

float32 SnowLayered(Vector2 p, int32 octaves)
{
    float32 sum = 0.0f;
    float32 share = 0.5f;
    for (int32 i = 0; i < octaves; ++i)
    {
        sum += share * SnowWave(p);
        const float32 nextX = 1.62f * p.x - 1.18f * p.y + 17.3f;
        const float32 nextY = 1.18f * p.x + 1.62f * p.y + 17.3f;
        p = {nextX, nextY};
        share *= 0.5f;
    }
    return sum;
}

float32 WallCohesion(const Vector2& p)
{
    return Math::Lerp(0.8f, 1.35f, Math::SmoothStep(-0.4f, 0.4f, SnowLayered({p.x * 3.5f + 9.0f, p.y * 3.5f + 9.0f}, 4)));
}

Vector3 Pcg3DRandom(int32 cx, int32 cy, int32 cz, int32 period)
{
    auto wrap = [period](int32 v) -> uint32
    {
        const int32 modValue = v % period;
        return static_cast<uint32>(modValue < 0 ? modValue + period : modValue);
    };

    uint32 vx = wrap(cx) + static_cast<uint32>(period) * 131u;
    uint32 vy = wrap(cy) + 17u;
    uint32 vz = wrap(cz) + 59u;
    vx = vx * 1664525u + 1013904223u;
    vy = vy * 1664525u + 1013904223u;
    vz = vz * 1664525u + 1013904223u;
    vx += vy * vz;
    vy += vz * vx;
    vz += vx * vy;
    vx ^= vx >> 16u;
    vy ^= vy >> 16u;
    vz ^= vz >> 16u;
    vx += vy * vz;
    vy += vz * vx;
    vz += vx * vy;

    return {
        static_cast<float32>(vx >> 8u) * kInv24Bit,
        static_cast<float32>(vy >> 8u) * kInv24Bit,
        static_cast<float32>(vz >> 8u) * kInv24Bit,
    };
}

float32 WorleyBalls3D(const Vector3& p, int32 period)
{
    const float32 fPeriod = static_cast<float32>(period);
    const float32 px = p.x * fPeriod;
    const float32 py = p.y * fPeriod;
    const float32 pz = p.z * fPeriod;
    const int32 cellX = static_cast<int32>(std::floor(px));
    const int32 cellY = static_cast<int32>(std::floor(py));
    const int32 cellZ = static_cast<int32>(std::floor(pz));
    const float32 insideX = px - static_cast<float32>(cellX);
    const float32 insideY = py - static_cast<float32>(cellY);
    const float32 insideZ = pz - static_cast<float32>(cellZ);

    float32 nearestSq = 9.0f;
    for (int32 ox = -1; ox <= 1; ++ox)
    {
        for (int32 oy = -1; oy <= 1; ++oy)
        {
            for (int32 oz = -1; oz <= 1; ++oz)
            {
                const Vector3 jitter = Pcg3DRandom(cellX + ox, cellY + oy, cellZ + oz, period);
                const float32 dx = static_cast<float32>(ox) + jitter.x - insideX;
                const float32 dy = static_cast<float32>(oy) + jitter.y - insideY;
                const float32 dz = static_cast<float32>(oz) + jitter.z - insideZ;
                nearestSq = std::min(nearestSq, dx * dx + dy * dy + dz * dz);
            }
        }
    }
    return 1.0f - Math::Clamp01(std::sqrt(nearestSq));
}

constexpr std::array<std::pair<int32, int32>, 8> kSlumpNeighbors = {{
    {1, 0}, {-1, 0}, {0, 1}, {0, -1},
    {1, 1}, {-1, -1}, {1, -1}, {-1, 1},
}};

} // namespace

SnowTrackField::SnowTrackField(uint32 resolution, float32 worldSizeMeters, const Vector2& center)
    : m_Resolution(resolution > 0u ? resolution : 1u)
    , m_WorldSize(worldSizeMeters > 0.0f ? worldSizeMeters : 1.0f)
    , m_CellSize(m_WorldSize / static_cast<float32>(m_Resolution))
    , m_Center(center)
    , m_Cells(static_cast<size_t>(m_Resolution) * static_cast<size_t>(m_Resolution))
{
}

void SnowTrackField::Clear()
{
    const bool hadChange = m_HasMarked || m_DirtyRect.Valid;
    m_Cells.assign(m_Cells.size(), SnowTrackCell{});
    m_HasMarked = false;
    m_ActiveRect = {};
    if (hadChange)
    {
        ++m_Revision;
        ExpandDirtyRect(0u, 0u, m_Resolution - 1u, m_Resolution - 1u);
    }
}

bool SnowTrackField::RecenterSnapped(const Vector2& worldCenter)
{
    const int32 shiftX = static_cast<int32>(std::round((worldCenter.x - m_Center.x) / m_CellSize));
    const int32 shiftZ = static_cast<int32>(std::round((worldCenter.y - m_Center.y) / m_CellSize));
    if (shiftX == 0 && shiftZ == 0)
        return false;

    m_Center.x += static_cast<float32>(shiftX) * m_CellSize;
    m_Center.y += static_cast<float32>(shiftZ) * m_CellSize;
    if (!m_HasMarked)
        return true;

    EnsureScratch();
    m_Scratch.assign(m_Cells.size(), SnowTrackCell{});
    bool anyMarked = false;
    m_ActiveRect = {};
    for (uint32 z = 0u; z < m_Resolution; ++z)
    {
        const int32 srcZ = static_cast<int32>(z) + shiftZ;
        if (srcZ < 0 || srcZ >= static_cast<int32>(m_Resolution))
            continue;
        for (uint32 x = 0u; x < m_Resolution; ++x)
        {
            const int32 srcX = static_cast<int32>(x) + shiftX;
            if (srcX < 0 || srcX >= static_cast<int32>(m_Resolution))
                continue;
            const SnowTrackCell& cell = m_Cells[CellIndex(static_cast<uint32>(srcX), static_cast<uint32>(srcZ))];
            m_Scratch[CellIndex(x, z)] = cell;
            if (std::abs(cell.HeightDelta) > 1e-5f || cell.Compaction > 1e-4f || cell.LooseRim > 1e-4f)
            {
                anyMarked = true;
                ExpandActiveRect(x, z, x, z);
            }
        }
    }
    m_Cells.swap(m_Scratch);
    m_HasMarked = anyMarked;
    ++m_Revision;
    ExpandDirtyRect(0u, 0u, m_Resolution - 1u, m_Resolution - 1u);
    return true;
}

SnowTrackDirtyRect SnowTrackField::ConsumeDirtyRect()
{
    const SnowTrackDirtyRect out = m_DirtyRect;
    m_DirtyRect = {};
    return out;
}

void SnowTrackField::ExpandDirtyRect(uint32 minX, uint32 minZ, uint32 maxX, uint32 maxZ)
{
    if (!m_DirtyRect.Valid)
    {
        m_DirtyRect = {minX, minZ, maxX, maxZ, true};
        return;
    }
    m_DirtyRect.MinX = std::min(m_DirtyRect.MinX, minX);
    m_DirtyRect.MinZ = std::min(m_DirtyRect.MinZ, minZ);
    m_DirtyRect.MaxX = std::max(m_DirtyRect.MaxX, maxX);
    m_DirtyRect.MaxZ = std::max(m_DirtyRect.MaxZ, maxZ);
}

void SnowTrackField::ExpandActiveRect(uint32 minX, uint32 minZ, uint32 maxX, uint32 maxZ)
{
    if (!m_ActiveRect.Valid)
    {
        m_ActiveRect = {minX, minZ, maxX, maxZ, true};
        return;
    }
    m_ActiveRect.MinX = std::min(m_ActiveRect.MinX, minX);
    m_ActiveRect.MinZ = std::min(m_ActiveRect.MinZ, minZ);
    m_ActiveRect.MaxX = std::max(m_ActiveRect.MaxX, maxX);
    m_ActiveRect.MaxZ = std::max(m_ActiveRect.MaxZ, maxZ);
}

float32 SnowTrackField::BootSoleSdf(const Vector2& q)
{
    const float32 toeX = q.x - 0.006f * (1.0f - q.y * 6.0f);
    const float32 toeY = std::max(0.0f, std::abs(q.y - 0.062f) - 0.045f);
    const float32 toe = std::hypot(toeX, toeY) - 0.048f;

    const float32 heelY = std::max(0.0f, std::abs(q.y + 0.098f) - 0.018f);
    const float32 heel = std::hypot(q.x, heelY) - 0.036f;

    const float32 arch = std::max(std::abs(q.x) - 0.027f, std::abs(q.y + 0.03f) - 0.06f);
    return std::min(std::min(toe, heel), arch);
}

void SnowTrackField::PressBoot(const Vector3& worldFoot, float32 soleElevation, float32 headingRadians,
                               bool leftFoot, float32 baseSnowHeight)
{
    constexpr float32 kStampRadius = 0.36f;
    const float32 halfSize = 0.5f * m_WorldSize;
    const int32 minX = std::max(0, static_cast<int32>(std::floor((worldFoot.x - kStampRadius - (m_Center.x - halfSize)) / m_CellSize)));
    const int32 maxX = std::min(static_cast<int32>(m_Resolution) - 1,
                                static_cast<int32>(std::ceil((worldFoot.x + kStampRadius - (m_Center.x - halfSize)) / m_CellSize)));
    const int32 minZ = std::max(0, static_cast<int32>(std::floor((worldFoot.z - kStampRadius - (m_Center.y - halfSize)) / m_CellSize)));
    const int32 maxZ = std::min(static_cast<int32>(m_Resolution) - 1,
                                static_cast<int32>(std::ceil((worldFoot.z + kStampRadius - (m_Center.y - halfSize)) / m_CellSize)));

    const float32 cosA = std::cos(headingRadians);
    const float32 sinA = std::sin(headingRadians);
    bool modified = false;
    uint32 dirtyMinX = m_Resolution;
    uint32 dirtyMinZ = m_Resolution;
    uint32 dirtyMaxX = 0u;
    uint32 dirtyMaxZ = 0u;

    for (int32 z = minZ; z <= maxZ; ++z)
    {
        for (int32 x = minX; x <= maxX; ++x)
        {
            const Vector2 p = CellToWorld(static_cast<uint32>(x), static_cast<uint32>(z));
            const float32 dx = p.x - worldFoot.x;
            const float32 dz = p.y - worldFoot.z;
            Vector2 q{cosA * dx - sinA * dz, sinA * dx + cosA * dz};
            if (leftFoot)
                q.x = -q.x;

            const float32 edge = BootSoleSdf(q)
                               + 0.006f * SnowWave({p.x * 13.0f, p.y * 13.0f})
                               + 0.0012f * SnowWave({p.x * 41.0f, p.y * 41.0f});
            if (edge >= 0.13f)
                continue;

            SnowTrackCell& cell = m_Cells[CellIndex(static_cast<uint32>(x), static_cast<uint32>(z))];
            float32 height = baseSnowHeight + cell.HeightDelta;
            if (edge < 0.0f)
            {
                const float32 tread = 0.006f
                                    * Math::SmoothStep(0.0f, 0.5f, std::sin(q.y * 260.0f + 2.2f * std::abs(q.x) * 60.0f))
                                    * Math::SmoothStep(0.0f, -0.010f, edge);
                const float32 floorHeight = soleElevation + tread + 0.05f * q.y;
                if (height > floorHeight)
                {
                    cell.Compaction = std::max(cell.Compaction, Math::SmoothStep(0.0f, 0.05f, height - floorHeight));
                    height = Math::Lerp(height, floorHeight, Math::SmoothStep(0.0f, -0.016f, edge));
                    cell.HeightDelta = height - baseSnowHeight;
                    m_HasMarked = true;
                    modified = true;
                    dirtyMinX = std::min(dirtyMinX, static_cast<uint32>(x));
                    dirtyMinZ = std::min(dirtyMinZ, static_cast<uint32>(z));
                    dirtyMaxX = std::max(dirtyMaxX, static_cast<uint32>(x));
                    dirtyMaxZ = std::max(dirtyMaxZ, static_cast<uint32>(z));
                }
            }
            else
            {
                const float32 ahead = Math::SmoothStep(0.0f, 0.16f, q.y);
                const float32 rough = 0.30f
                                    + 1.15f * Math::SmoothStep(-0.5f, 0.6f, SnowLayered({p.x * 3.6f, p.y * 3.6f}, 3))
                                    + 0.30f * SnowLayered({p.x * 11.0f, p.y * 11.0f}, 3);
                const float32 roughPos = std::max(0.0f, rough);
                const float32 outward = edge / (0.026f + 0.022f * ahead);
                float32 ragged = 0.25f
                               + 0.55f * std::min(1.7f, roughPos * roughPos)
                               + 0.7f * std::max(0.0f, SnowLayered({p.x * 34.0f, p.y * 34.0f}, 2));
                ragged *= Math::SmoothStep(0.13f, 0.035f, edge + 0.03f * SnowLayered({p.x * 9.0f, p.y * 9.0f}, 2));
                height += (0.007f + 0.009f * ahead) * outward * std::exp(1.0f - outward) * ragged;
                cell.LooseRim = Math::Clamp01(cell.LooseRim + 0.60f * std::exp(-outward * 0.7f) * ragged);
                cell.HeightDelta = height - baseSnowHeight;
                m_HasMarked = true;
                modified = true;
                dirtyMinX = std::min(dirtyMinX, static_cast<uint32>(x));
                dirtyMinZ = std::min(dirtyMinZ, static_cast<uint32>(z));
                dirtyMaxX = std::max(dirtyMaxX, static_cast<uint32>(x));
                dirtyMaxZ = std::max(dirtyMaxZ, static_cast<uint32>(z));
            }
        }
    }
    if (modified)
    {
        ++m_Revision;
        ExpandDirtyRect(dirtyMinX, dirtyMinZ, dirtyMaxX, dirtyMaxZ);
        ExpandActiveRect(dirtyMinX, dirtyMinZ, dirtyMaxX, dirtyMaxZ);
    }
}

void SnowTrackField::PressSphere(const Vector3& fromWorld, const Vector3& toWorld,
                                 float32 radiusMeters, float32 baseSnowHeight)
{
    if (radiusMeters <= 0.0f)
        return;

    const float32 room = radiusMeters * 4.4f + 0.03f;
    const float32 halfSize = 0.5f * m_WorldSize;
    const float32 boxMinX = std::min(fromWorld.x, toWorld.x) - room;
    const float32 boxMaxX = std::max(fromWorld.x, toWorld.x) + room;
    const float32 boxMinZ = std::min(fromWorld.z, toWorld.z) - room;
    const float32 boxMaxZ = std::max(fromWorld.z, toWorld.z) + room;

    const int32 minX = std::max(0, static_cast<int32>(std::floor((boxMinX - (m_Center.x - halfSize)) / m_CellSize)));
    const int32 maxX = std::min(static_cast<int32>(m_Resolution) - 1,
                                static_cast<int32>(std::ceil((boxMaxX - (m_Center.x - halfSize)) / m_CellSize)));
    const int32 minZ = std::max(0, static_cast<int32>(std::floor((boxMinZ - (m_Center.y - halfSize)) / m_CellSize)));
    const int32 maxZ = std::min(static_cast<int32>(m_Resolution) - 1,
                                static_cast<int32>(std::ceil((boxMaxZ - (m_Center.y - halfSize)) / m_CellSize)));

    const Vector2 way{toWorld.x - fromWorld.x, toWorld.z - fromWorld.z};
    const float32 wayLenSq = way.x * way.x + way.y * way.y;
    const float32 moved = std::sqrt(wayLenSq);
    const float32 dropped = std::max(0.0f, fromWorld.y - toWorld.y);
    const float32 deep = std::max(0.0f, baseSnowHeight - (toWorld.y - radiusMeters));
    const float32 rimTerm = std::max(0.0f, radiusMeters - deep);
    const float32 mouth = std::sqrt(std::max(1e-6f, radiusMeters * radiusMeters - rimTerm * rimTerm));

    bool modified = false;
    uint32 dirtyMinX = m_Resolution;
    uint32 dirtyMinZ = m_Resolution;
    uint32 dirtyMaxX = 0u;
    uint32 dirtyMaxZ = 0u;
    for (int32 z = minZ; z <= maxZ; ++z)
    {
        for (int32 x = minX; x <= maxX; ++x)
        {
            const Vector2 p = CellToWorld(static_cast<uint32>(x), static_cast<uint32>(z));
            const float32 along = Math::Clamp01(
                ((p.x - fromWorld.x) * way.x + (p.y - fromWorld.z) * way.y) / std::max(wayLenSq, 1e-9f));
            const float32 midX = Math::Lerp(fromWorld.x, toWorld.x, along);
            const float32 midY = Math::Lerp(fromWorld.y, toWorld.y, along);
            const float32 midZ = Math::Lerp(fromWorld.z, toWorld.z, along);

            float32 d = std::hypot(p.x - midX, p.y - midZ);
            d += 0.06f * SnowLayered({p.x * 3.1f, p.y * 3.1f}, 3) * Math::SmoothStep(0.45f, 0.95f, d / radiusMeters);

            SnowTrackCell& cell = m_Cells[CellIndex(static_cast<uint32>(x), static_cast<uint32>(z))];
            float32 height = baseSnowHeight + cell.HeightDelta;
            bool touched = false;
            if (d < radiusMeters)
            {
                const float32 under = midY - std::sqrt(std::max(0.0f, radiusMeters * radiusMeters - d * d));
                if (height > under)
                {
                    cell.Compaction = std::max(cell.Compaction, 0.35f * Math::SmoothStep(0.0f, 0.06f, height - under));
                    cell.LooseRim *= 0.82f;
                    height = under;
                    touched = true;
                }
            }

            const float32 outward = (d - mouth * 0.96f) / (0.012f + mouth * 0.54f);
            if (outward > 0.0f && outward < 6.0f && deep > 0.002f)
            {
                const float32 rough = 0.30f
                                    + 1.15f * Math::SmoothStep(-0.5f, 0.6f, SnowLayered({p.x * 3.6f, p.y * 3.6f}, 3))
                                    + 0.30f * SnowLayered({p.x * 11.0f, p.y * 11.0f}, 3);
                const float32 pile = outward * std::exp(1.0f - outward) * std::max(0.0f, rough);
                const float32 share = deep * moved / (2.0f * mouth) * 0.17f + dropped * 0.26f;
                height += pile * share;
                cell.LooseRim = Math::Clamp01(cell.LooseRim + pile * share * 40.0f);
                touched = true;
            }
            if (touched)
            {
                cell.HeightDelta = height - baseSnowHeight;
                m_HasMarked = true;
                modified = true;
                dirtyMinX = std::min(dirtyMinX, static_cast<uint32>(x));
                dirtyMinZ = std::min(dirtyMinZ, static_cast<uint32>(z));
                dirtyMaxX = std::max(dirtyMaxX, static_cast<uint32>(x));
                dirtyMaxZ = std::max(dirtyMaxZ, static_cast<uint32>(z));
            }
        }
    }
    if (modified)
    {
        ++m_Revision;
        ExpandDirtyRect(dirtyMinX, dirtyMinZ, dirtyMaxX, dirtyMaxZ);
        ExpandActiveRect(dirtyMinX, dirtyMinZ, dirtyMaxX, dirtyMaxZ);
    }
}

void SnowTrackField::StepSlump(uint32 iterations, float32 baseSnowHeight)
{
    if (!m_HasMarked || !m_ActiveRect.Valid || iterations == 0u)
        return;

    EnsureScratch();
    m_Scratch = m_Cells;
    const int32 last = static_cast<int32>(m_Resolution) - 1;
    const uint32 spanMinX = m_ActiveRect.MinX > 2u ? m_ActiveRect.MinX - 2u : 0u;
    const uint32 spanMinZ = m_ActiveRect.MinZ > 2u ? m_ActiveRect.MinZ - 2u : 0u;
    const uint32 spanMaxX = std::min(m_Resolution - 1u, m_ActiveRect.MaxX + 2u);
    const uint32 spanMaxZ = std::min(m_Resolution - 1u, m_ActiveRect.MaxZ + 2u);
    bool modified = false;
    uint32 dirtyMinX = m_Resolution;
    uint32 dirtyMinZ = m_Resolution;
    uint32 dirtyMaxX = 0u;
    uint32 dirtyMaxZ = 0u;
    for (uint32 iter = 0u; iter < iterations; ++iter)
    {
        for (uint32 z = spanMinZ; z <= spanMaxZ; ++z)
        {
            for (uint32 x = spanMinX; x <= spanMaxX; ++x)
            {
                const Vector2 p = CellToWorld(x, z);
                const SnowTrackCell& here = m_Cells[CellIndex(x, z)];
                const float32 hereHeight = baseSnowHeight + here.HeightDelta;
                float32 gained = 0.0f;
                for (const auto& [ox, oz] : kSlumpNeighbors)
                {
                    const uint32 nx = static_cast<uint32>(std::clamp(static_cast<int32>(x) + ox, 0, last));
                    const uint32 nz = static_cast<uint32>(std::clamp(static_cast<int32>(z) + oz, 0, last));
                    const SnowTrackCell& there = m_Cells[CellIndex(nx, nz)];
                    const float32 stepLen = (ox != 0 && oz != 0) ? 1.41421356f : 1.0f;
                    const float32 gap = m_CellSize * stepLen;
                    const float32 drop = (baseSnowHeight + there.HeightDelta) - hereHeight;
                    const float32 firm = std::max(here.Compaction, there.Compaction);
                    const float32 loose = Math::SmoothStep(0.15f, 0.7f, std::max(here.LooseRim, there.LooseRim)) * (1.0f - firm);
                    const Vector2 mid{p.x + static_cast<float32>(ox) * m_CellSize * 0.5f,
                                      p.y + static_cast<float32>(oz) * m_CellSize * 0.5f};
                    const float32 limit = Math::Lerp(WallCohesion(mid) + 2.2f * firm * firm, 0.72f, loose) * gap;
                    const float32 slides = std::max(0.0f, std::abs(drop) - limit) * 0.12f;
                    gained += (drop >= 0.0f ? 1.0f : -1.0f) * slides;
                }
                SnowTrackCell updated = here;
                if (std::abs(gained) > 1e-6f)
                {
                    updated.HeightDelta += gained;
                    updated.LooseRim = Math::Clamp01(updated.LooseRim + std::abs(gained) * 90.0f);
                    modified = true;
                    dirtyMinX = std::min(dirtyMinX, x);
                    dirtyMinZ = std::min(dirtyMinZ, z);
                    dirtyMaxX = std::max(dirtyMaxX, x);
                    dirtyMaxZ = std::max(dirtyMaxZ, z);
                }
                m_Scratch[CellIndex(x, z)] = updated;
            }
        }
        m_Cells.swap(m_Scratch);
        if (iter + 1u < iterations)
        {
            for (uint32 z = spanMinZ; z <= spanMaxZ; ++z)
                std::copy(m_Cells.begin() + CellIndex(spanMinX, z),
                          m_Cells.begin() + CellIndex(spanMaxX, z) + 1,
                          m_Scratch.begin() + CellIndex(spanMinX, z));
        }
    }
    if (modified)
    {
        ++m_Revision;
        ExpandDirtyRect(dirtyMinX, dirtyMinZ, dirtyMaxX, dirtyMaxZ);
        ExpandActiveRect(dirtyMinX, dirtyMinZ, dirtyMaxX, dirtyMaxZ);
    }
}

void SnowTrackField::StepBury(float32 amount, const Vector2& windDirection)
{
    if (!m_HasMarked || !m_ActiveRect.Valid || amount <= 0.0f)
        return;

    EnsureScratch();
    m_Scratch = m_Cells;
    const float32 windLen = std::hypot(windDirection.x, windDirection.y);
    const Vector2 wind = windLen > 1e-6f ? Vector2{windDirection.x / windLen, windDirection.y / windLen} : Vector2{0.93f, 0.37f};
    const float32 smoothBlend = std::min(0.6f, amount * 2.4f);
    const uint32 spanMinX = m_ActiveRect.MinX > 4u ? m_ActiveRect.MinX - 4u : 0u;
    const uint32 spanMinZ = m_ActiveRect.MinZ > 4u ? m_ActiveRect.MinZ - 4u : 0u;
    const uint32 spanMaxX = std::min(m_Resolution - 1u, m_ActiveRect.MaxX + 4u);
    const uint32 spanMaxZ = std::min(m_Resolution - 1u, m_ActiveRect.MaxZ + 4u);
    bool modified = false;
    bool anyRemaining = false;
    uint32 nextActiveMinX = m_Resolution;
    uint32 nextActiveMinZ = m_Resolution;
    uint32 nextActiveMaxX = 0u;
    uint32 nextActiveMaxZ = 0u;
    uint32 dirtyMinX = m_Resolution;
    uint32 dirtyMinZ = m_Resolution;
    uint32 dirtyMaxX = 0u;
    uint32 dirtyMaxZ = 0u;

    for (uint32 z = spanMinZ; z <= spanMaxZ; ++z)
    {
        for (uint32 x = spanMinX; x <= spanMaxX; ++x)
        {
            const Vector2 p = CellToWorld(x, z);
            const SnowTrackCell& here = m_Cells[CellIndex(x, z)];
            float32 aroundHeight = 0.0f;
            for (int32 i = 0; i < 8; ++i)
            {
                const float32 angle = static_cast<float32>(i) * (std::numbers::pi_v<float32> * 0.25f);
                const float32 sampleX = p.x + std::cos(angle) * m_CellSize * 3.0f;
                const float32 sampleZ = p.y + std::sin(angle) * m_CellSize * 3.0f;
                aroundHeight += SampleWorld(sampleX, sampleZ).HeightDelta;
            }
            aroundHeight *= 0.125f;

            float32 shelter = 0.0f;
            for (int32 i = 1; i <= 5; ++i)
            {
                const float32 fetch = static_cast<float32>(i) * 0.035f;
                const SnowTrackCell upwind = SampleWorld(p.x - wind.x * fetch, p.y - wind.y * fetch);
                shelter = std::max(shelter, upwind.HeightDelta - here.HeightDelta);
            }

            const float32 fill = amount
                               * (0.35f + 5.0f * Math::SmoothStep(0.0f, 0.09f, shelter))
                               * (1.0f + 0.6f * SnowWave({p.x * 5.0f, p.y * 5.0f}));
            SnowTrackCell updated = here;
            updated.HeightDelta = Math::Lerp(updated.HeightDelta, aroundHeight, smoothBlend);
            if (updated.HeightDelta < 0.0f)
                updated.HeightDelta += std::min(-updated.HeightDelta, fill * 0.085f);
            else
                updated.HeightDelta -= std::min(updated.HeightDelta, amount * updated.HeightDelta * 0.55f);
            updated.Compaction = std::max(0.0f, updated.Compaction - amount * 1.4f);
            updated.LooseRim = std::max(0.0f, updated.LooseRim - amount * 1.5f);
            if (std::abs(updated.HeightDelta) < 1e-4f && updated.Compaction < 1e-3f && updated.LooseRim < 1e-3f)
                updated = {};
            else
            {
                anyRemaining = true;
                nextActiveMinX = std::min(nextActiveMinX, x);
                nextActiveMinZ = std::min(nextActiveMinZ, z);
                nextActiveMaxX = std::max(nextActiveMaxX, x);
                nextActiveMaxZ = std::max(nextActiveMaxZ, z);
            }
            if (std::abs(updated.HeightDelta - here.HeightDelta) > 1e-6f ||
                std::abs(updated.Compaction - here.Compaction) > 1e-5f ||
                std::abs(updated.LooseRim - here.LooseRim) > 1e-5f)
            {
                modified = true;
                dirtyMinX = std::min(dirtyMinX, x);
                dirtyMinZ = std::min(dirtyMinZ, z);
                dirtyMaxX = std::max(dirtyMaxX, x);
                dirtyMaxZ = std::max(dirtyMaxZ, z);
            }
            m_Scratch[CellIndex(x, z)] = updated;
        }
    }
    m_Cells.swap(m_Scratch);
    m_HasMarked = anyRemaining;
    m_ActiveRect = anyRemaining
                       ? SnowTrackDirtyRect{nextActiveMinX, nextActiveMinZ, nextActiveMaxX, nextActiveMaxZ, true}
                       : SnowTrackDirtyRect{};
    if (modified)
    {
        ++m_Revision;
        ExpandDirtyRect(dirtyMinX, dirtyMinZ, dirtyMaxX, dirtyMaxZ);
    }
}

const SnowTrackCell& SnowTrackField::SampleCell(uint32 x, uint32 z) const
{
    const uint32 cx = x < m_Resolution ? x : m_Resolution - 1u;
    const uint32 cz = z < m_Resolution ? z : m_Resolution - 1u;
    return m_Cells[CellIndex(cx, cz)];
}

SnowTrackCell SnowTrackField::SampleWorld(float32 worldX, float32 worldZ) const
{
    const float32 halfSize = 0.5f * m_WorldSize;
    const float32 gx = (worldX - (m_Center.x - halfSize)) / m_CellSize - 0.5f;
    const float32 gz = (worldZ - (m_Center.y - halfSize)) / m_CellSize - 0.5f;
    const float32 clampedX = std::clamp(gx, 0.0f, static_cast<float32>(m_Resolution - 1u));
    const float32 clampedZ = std::clamp(gz, 0.0f, static_cast<float32>(m_Resolution - 1u));

    const uint32 x0 = static_cast<uint32>(std::floor(clampedX));
    const uint32 z0 = static_cast<uint32>(std::floor(clampedZ));
    const uint32 x1 = std::min(x0 + 1u, m_Resolution - 1u);
    const uint32 z1 = std::min(z0 + 1u, m_Resolution - 1u);
    const float32 tx = clampedX - static_cast<float32>(x0);
    const float32 tz = clampedZ - static_cast<float32>(z0);

    const SnowTrackCell& c00 = m_Cells[CellIndex(x0, z0)];
    const SnowTrackCell& c10 = m_Cells[CellIndex(x1, z0)];
    const SnowTrackCell& c01 = m_Cells[CellIndex(x0, z1)];
    const SnowTrackCell& c11 = m_Cells[CellIndex(x1, z1)];

    return {
        Math::Lerp(Math::Lerp(c00.HeightDelta, c10.HeightDelta, tx), Math::Lerp(c01.HeightDelta, c11.HeightDelta, tx), tz),
        Math::Lerp(Math::Lerp(c00.Compaction, c10.Compaction, tx), Math::Lerp(c01.Compaction, c11.Compaction, tx), tz),
        Math::Lerp(Math::Lerp(c00.LooseRim, c10.LooseRim, tx), Math::Lerp(c01.LooseRim, c11.LooseRim, tx), tz),
    };
}

Vector2 SnowTrackField::CellToWorld(uint32 x, uint32 z) const
{
    const float32 halfSize = 0.5f * m_WorldSize;
    return {
        m_Center.x - halfSize + (static_cast<float32>(x) + 0.5f) * m_CellSize,
        m_Center.y - halfSize + (static_cast<float32>(z) + 0.5f) * m_CellSize,
    };
}

void SnowTrackField::EnsureScratch()
{
    if (m_Scratch.size() != m_Cells.size())
        m_Scratch.resize(m_Cells.size());
}

void GeneratePowderBillowSlice(uint32 volumeSize, uint32 sliceIndex, std::span<Vector2> outSlice)
{
    if (volumeSize == 0u || outSlice.size() < static_cast<size_t>(volumeSize) * static_cast<size_t>(volumeSize))
        return;

    const float32 invSize = 1.0f / static_cast<float32>(volumeSize);
    const float32 zCoord = (static_cast<float32>(sliceIndex % volumeSize) + 0.5f) * invSize;
    for (uint32 y = 0u; y < volumeSize; ++y)
    {
        const float32 yCoord = (static_cast<float32>(y) + 0.5f) * invSize;
        for (uint32 x = 0u; x < volumeSize; ++x)
        {
            const Vector3 p{(static_cast<float32>(x) + 0.5f) * invSize, yCoord, zCoord};
            const float32 b4 = WorleyBalls3D(p, 4);
            const float32 b8 = WorleyBalls3D(p, 8);
            const float32 b16 = WorleyBalls3D(p, 16);
            const float32 b32 = WorleyBalls3D(p, 32);
            outSlice[static_cast<size_t>(y) * static_cast<size_t>(volumeSize) + static_cast<size_t>(x)] = {
                b4 * 0.55f + b8 * 0.28f + b16 * 0.17f,
                b8 * 0.50f + b16 * 0.30f + b32 * 0.20f,
            };
        }
    }
}

} // namespace GameEngine::Engine
