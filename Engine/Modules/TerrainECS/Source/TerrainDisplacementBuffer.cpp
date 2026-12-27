// SPDX-License-Identifier: MIT

#include "TerrainECS/TerrainDisplacementBuffer.h"
#include "Mathematics/Geometry.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::TerrainECS
{
namespace
{

constexpr float64 kStepSizeTolerance = 1e-5;

TerrainDisplacementBufferConfig SanitizeConfig(const TerrainDisplacementBufferConfig& input)
{
    TerrainDisplacementBufferConfig cfg = input;
    cfg.RingResolution = std::max(cfg.RingResolution, 2u);
    cfg.RingCount = std::max(cfg.RingCount, 1u);
    cfg.FinestTexelSize = (cfg.FinestTexelSize > 0.0f) ? cfg.FinestTexelSize : 0.25f;
    cfg.RingScaleFactor = (cfg.RingScaleFactor > 1.0f) ? cfg.RingScaleFactor : 2.0f;
    return cfg;
}

} // namespace

TerrainDisplacementBuffer::TerrainDisplacementBuffer(const TerrainDisplacementBufferConfig& config)
    : m_Config(SanitizeConfig(config))
{
    const size_t texelsPerRing =
        static_cast<size_t>(m_Config.RingResolution) * static_cast<size_t>(m_Config.RingResolution);

    m_Rings.resize(m_Config.RingCount);
    m_Atlas.assign(texelsPerRing * static_cast<size_t>(m_Config.RingCount),
                   Mathematics::Vector3(0.0f, 0.0f, 0.0f));

    float32 texelSize = m_Config.FinestTexelSize;
    for (uint32 i = 0u; i < m_Config.RingCount; ++i)
    {
        m_Rings[i].TexelSize = texelSize;
        m_Rings[i].AtlasOffset = static_cast<size_t>(i) * texelsPerRing;
        texelSize *= m_Config.RingScaleFactor;
    }
}

Mathematics::Vector3 TerrainDisplacementBuffer::MakeNormalDisplacement(
    const Mathematics::Vector3& surfaceNormal,
    float32 scalarDisplacement)
{
    return surfaceNormal.NormalizeOrZero() * scalarDisplacement;
}

uint32 TerrainDisplacementBuffer::PositiveMod(int64 value, uint32 modulus)
{
    const int64 m = static_cast<int64>(modulus);
    int64 remainder = value % m;
    if (remainder < 0)
        remainder += m;
    return static_cast<uint32>(remainder);
}

void TerrainDisplacementBuffer::ClearRing(uint32 ringIndex)
{
    const RingState& ring = m_Rings[ringIndex];
    const size_t texelsPerRing =
        static_cast<size_t>(m_Config.RingResolution) * static_cast<size_t>(m_Config.RingResolution);
    std::fill_n(m_Atlas.begin() + static_cast<std::ptrdiff_t>(ring.AtlasOffset),
                texelsPerRing,
                Mathematics::Vector3(0.0f, 0.0f, 0.0f));
}

TerrainDisplacementRingUpdate TerrainDisplacementBuffer::RecenterRing(
    uint32 ringIndex,
    const Mathematics::Vector2& targetWorldXZ)
{
    TerrainDisplacementRingUpdate update{};
    update.RingIndex = ringIndex;

    RingState& ring = m_Rings[ringIndex];
    const int64 res = static_cast<int64>(m_Config.RingResolution);
    const int64 halfRes = res / 2;
    const float64 texelSize = static_cast<float64>(ring.TexelSize);

    const int64 centerTexelX =
        static_cast<int64>(std::floor(static_cast<float64>(targetWorldXZ.x) / texelSize + 0.5));
    const int64 centerTexelZ =
        static_cast<int64>(std::floor(static_cast<float64>(targetWorldXZ.y) / texelSize + 0.5));

    const int64 newOriginX = centerTexelX - halfRes;
    const int64 newOriginZ = centerTexelZ - halfRes;

    const int64 threshold = (m_Config.TeleportResetThresholdTexels > 0u)
                                ? std::min(static_cast<int64>(m_Config.TeleportResetThresholdTexels), res)
                                : res;

    if (!ring.Initialized)
    {
        ring.OriginTexelX = newOriginX;
        ring.OriginTexelZ = newOriginZ;
        ring.Initialized = true;
        ClearRing(ringIndex);

        update.FullReset = true;
        update.DirtyRectCount = 1u;
        update.DirtyRects[0] = TerrainDisplacementDirtyRect{
            ringIndex, newOriginX, newOriginZ, newOriginX + res, newOriginZ + res
        };
        update.DirtyTexelCount = update.DirtyRects[0].TexelCount();
        return update;
    }

    const int64 dx = newOriginX - ring.OriginTexelX;
    const int64 dz = newOriginZ - ring.OriginTexelZ;
    update.DeltaTexelX = dx;
    update.DeltaTexelZ = dz;

    if (dx == 0 && dz == 0)
        return update;

    const int64 oldOriginX = ring.OriginTexelX;
    const int64 oldOriginZ = ring.OriginTexelZ;
    ring.OriginTexelX = newOriginX;
    ring.OriginTexelZ = newOriginZ;

    if (std::abs(dx) >= threshold || std::abs(dz) >= threshold)
    {
        ClearRing(ringIndex);
        update.FullReset = true;
        update.DirtyRectCount = 1u;
        update.DirtyRects[0] = TerrainDisplacementDirtyRect{
            ringIndex, newOriginX, newOriginZ, newOriginX + res, newOriginZ + res
        };
        update.DirtyTexelCount = update.DirtyRects[0].TexelCount();
        return update;
    }

    // Horizontal strip covers the full new Z extent when shifting along X.
    if (dx != 0)
    {
        const int64 minX = (dx > 0) ? (oldOriginX + res) : newOriginX;
        const int64 maxX = (dx > 0) ? (newOriginX + res) : oldOriginX;
        TerrainDisplacementDirtyRect strip{
            ringIndex, minX, newOriginZ, maxX, newOriginZ + res
        };
        if (!strip.IsEmpty())
        {
            update.DirtyRects[update.DirtyRectCount++] = strip;
            update.DirtyTexelCount += strip.TexelCount();
        }
    }

    // Vertical strip excludes the X corner already covered by the horizontal strip so no texel bakes twice.
    if (dz != 0)
    {
        const int64 overlapMinX = std::max(oldOriginX, newOriginX);
        const int64 overlapMaxX = std::min(oldOriginX + res, newOriginX + res);
        const int64 minZ = (dz > 0) ? (oldOriginZ + res) : newOriginZ;
        const int64 maxZ = (dz > 0) ? (newOriginZ + res) : oldOriginZ;
        TerrainDisplacementDirtyRect strip{
            ringIndex, overlapMinX, minZ, overlapMaxX, maxZ
        };
        if (!strip.IsEmpty())
        {
            update.DirtyRects[update.DirtyRectCount++] = strip;
            update.DirtyTexelCount += strip.TexelCount();
        }
    }

    return update;
}

void TerrainDisplacementBuffer::BakeDirtyRect(const TerrainDisplacementDirtyRect& rect,
                                              const TerrainDisplacementBakeFn& bakeFn)
{
    if (rect.IsEmpty() || !bakeFn || rect.RingIndex >= m_Rings.size())
        return;

    const RingState& ring = m_Rings[rect.RingIndex];
    for (int64 gz = rect.MinGlobalZ; gz < rect.MaxGlobalZ; ++gz)
    {
        for (int64 gx = rect.MinGlobalX; gx < rect.MaxGlobalX; ++gx)
        {
            const Mathematics::Vector2 worldXZ = GlobalTexelToWorldXZ(rect.RingIndex, gx, gz);
            const Mathematics::Vector3 displacement = bakeFn(rect.RingIndex, worldXZ, ring.TexelSize);
            SetTexel(rect.RingIndex, gx, gz, displacement);
        }
    }
}

TerrainDisplacementUpdateReport TerrainDisplacementBuffer::Recenter(
    const Mathematics::Vector2& targetWorldXZ)
{
    TerrainDisplacementUpdateReport report{};
    report.Rings.reserve(m_Rings.size());

    for (uint32 i = 0u; i < static_cast<uint32>(m_Rings.size()); ++i)
    {
        TerrainDisplacementRingUpdate ringUpdate = RecenterRing(i, targetWorldXZ);
        report.TotalDirtyTexels += ringUpdate.DirtyTexelCount;
        if (ringUpdate.FullReset)
            ++report.FullResetRingCount;
        else if (ringUpdate.DirtyTexelCount > 0u)
            ++report.ShiftedRingCount;
        report.Rings.push_back(ringUpdate);
    }

    return report;
}

TerrainDisplacementUpdateReport TerrainDisplacementBuffer::Update(
    const Mathematics::Vector2& targetWorldXZ,
    const TerrainDisplacementBakeFn& bakeFn)
{
    TerrainDisplacementUpdateReport report = Recenter(targetWorldXZ);
    if (!bakeFn)
        return report;

    for (const TerrainDisplacementRingUpdate& ringUpdate : report.Rings)
    {
        for (uint32 r = 0u; r < ringUpdate.DirtyRectCount; ++r)
            BakeDirtyRect(ringUpdate.DirtyRects[r], bakeFn);
    }

    return report;
}

TerrainDisplacementUpdateReport TerrainDisplacementBuffer::Reset(
    const Mathematics::Vector2& targetWorldXZ,
    const TerrainDisplacementBakeFn& bakeFn)
{
    InvalidateAll();
    return Update(targetWorldXZ, bakeFn);
}

void TerrainDisplacementBuffer::InvalidateAll()
{
    for (RingState& ring : m_Rings)
        ring.Initialized = false;
}

bool TerrainDisplacementBuffer::IsInsideRingBounds(uint32 ringIndex,
                                                   const Mathematics::Vector2& worldXZ) const
{
    if (ringIndex >= m_Rings.size())
        return false;

    const RingState& ring = m_Rings[ringIndex];
    if (!ring.Initialized)
        return false;

    const float64 texelSize = static_cast<float64>(ring.TexelSize);
    const float64 fx = (static_cast<float64>(worldXZ.x) / texelSize) - static_cast<float64>(ring.OriginTexelX);
    const float64 fz = (static_cast<float64>(worldXZ.y) / texelSize) - static_cast<float64>(ring.OriginTexelZ);
    const float64 maxCoord = static_cast<float64>(m_Config.RingResolution - 1u);

    return fx >= 0.0 && fx <= maxCoord && fz >= 0.0 && fz <= maxCoord;
}

uint32 TerrainDisplacementBuffer::SelectRing(const Mathematics::Vector2& worldXZ,
                                             float32 vertexStepSize) const
{
    const float64 targetStep = static_cast<float64>(vertexStepSize);

    // First pass: finest covering ring whose texel spacing is at least as coarse as vertexStepSize.
    for (uint32 i = 0u; i < static_cast<uint32>(m_Rings.size()); ++i)
    {
        if (!IsInsideRingBounds(i, worldXZ))
            continue;
        if (targetStep <= 0.0 || static_cast<float64>(m_Rings[i].TexelSize) + kStepSizeTolerance >= targetStep)
            return i;
    }

    // Fallback: if vertexStepSize exceeds every covering ring's texel size, choose the coarsest covering ring.
    for (uint32 i = static_cast<uint32>(m_Rings.size()); i > 0u; --i)
    {
        const uint32 ringIndex = i - 1u;
        if (IsInsideRingBounds(ringIndex, worldXZ))
            return ringIndex;
    }

    return kInvalidRing;
}

TerrainDisplacementSample TerrainDisplacementBuffer::Sample(const Mathematics::Vector2& worldXZ,
                                                            float32 vertexStepSize) const
{
    TerrainDisplacementSample sample{};
    const uint32 ringIndex = SelectRing(worldXZ, vertexStepSize);
    if (ringIndex == kInvalidRing)
        return sample;

    sample.RingIndex = ringIndex;
    sample.Displacement = SampleRingBilinear(ringIndex, worldXZ);
    sample.Found = true;
    return sample;
}

Mathematics::Vector3 TerrainDisplacementBuffer::SampleRingBilinear(
    uint32 ringIndex,
    const Mathematics::Vector2& worldXZ) const
{
    if (ringIndex >= m_Rings.size() || !m_Rings[ringIndex].Initialized)
        return Mathematics::Vector3(0.0f, 0.0f, 0.0f);

    const RingState& ring = m_Rings[ringIndex];
    const float64 texelSize = static_cast<float64>(ring.TexelSize);
    const float64 maxCoord = static_cast<float64>(m_Config.RingResolution - 1u);

    const float64 fx = (static_cast<float64>(worldXZ.x) / texelSize) - static_cast<float64>(ring.OriginTexelX);
    const float64 fz = (static_cast<float64>(worldXZ.y) / texelSize) - static_cast<float64>(ring.OriginTexelZ);

    const float64 clampedX = std::clamp(fx, 0.0, maxCoord);
    const float64 clampedZ = std::clamp(fz, 0.0, maxCoord);

    const int64 x0 = static_cast<int64>(std::floor(clampedX));
    const int64 z0 = static_cast<int64>(std::floor(clampedZ));
    const int64 maxIndex = static_cast<int64>(m_Config.RingResolution - 1u);
    const int64 x1 = std::min(x0 + 1, maxIndex);
    const int64 z1 = std::min(z0 + 1, maxIndex);

    const float32 tx = static_cast<float32>(clampedX - static_cast<float64>(x0));
    const float32 tz = static_cast<float32>(clampedZ - static_cast<float64>(z0));

    const Mathematics::Vector3 d00 = GetTexel(ringIndex, ring.OriginTexelX + x0, ring.OriginTexelZ + z0);
    const Mathematics::Vector3 d10 = GetTexel(ringIndex, ring.OriginTexelX + x1, ring.OriginTexelZ + z0);
    const Mathematics::Vector3 d01 = GetTexel(ringIndex, ring.OriginTexelX + x0, ring.OriginTexelZ + z1);
    const Mathematics::Vector3 d11 = GetTexel(ringIndex, ring.OriginTexelX + x1, ring.OriginTexelZ + z1);

    const Mathematics::Vector3 row0 = Mathematics::Lerp(d00, d10, tx);
    const Mathematics::Vector3 row1 = Mathematics::Lerp(d01, d11, tx);
    return Mathematics::Lerp(row0, row1, tz);
}

uint32 TerrainDisplacementBuffer::GlobalTexelToSlotIndex(uint32 ringIndex,
                                                         int64 globalTexelX,
                                                         int64 globalTexelZ) const
{
    (void)ringIndex;
    const uint32 slotX = PositiveMod(globalTexelX, m_Config.RingResolution);
    const uint32 slotZ = PositiveMod(globalTexelZ, m_Config.RingResolution);
    return slotZ * m_Config.RingResolution + slotX;
}

void TerrainDisplacementBuffer::SetTexel(uint32 ringIndex,
                                         int64 globalTexelX,
                                         int64 globalTexelZ,
                                         const Mathematics::Vector3& displacement)
{
    if (ringIndex >= m_Rings.size())
        return;

    const size_t slot = m_Rings[ringIndex].AtlasOffset +
                        static_cast<size_t>(GlobalTexelToSlotIndex(ringIndex, globalTexelX, globalTexelZ));
    m_Atlas[slot] = displacement;
}

Mathematics::Vector3 TerrainDisplacementBuffer::GetTexel(uint32 ringIndex,
                                                         int64 globalTexelX,
                                                         int64 globalTexelZ) const
{
    if (ringIndex >= m_Rings.size())
        return Mathematics::Vector3(0.0f, 0.0f, 0.0f);

    const size_t slot = m_Rings[ringIndex].AtlasOffset +
                        static_cast<size_t>(GlobalTexelToSlotIndex(ringIndex, globalTexelX, globalTexelZ));
    return m_Atlas[slot];
}

Mathematics::Vector2 TerrainDisplacementBuffer::GlobalTexelToWorldXZ(uint32 ringIndex,
                                                                     int64 globalTexelX,
                                                                     int64 globalTexelZ) const
{
    if (ringIndex >= m_Rings.size())
        return Mathematics::Vector2(0.0f, 0.0f);

    const float64 texelSize = static_cast<float64>(m_Rings[ringIndex].TexelSize);
    return Mathematics::Vector2(
        static_cast<float32>(static_cast<float64>(globalTexelX) * texelSize),
        static_cast<float32>(static_cast<float64>(globalTexelZ) * texelSize));
}

float32 TerrainDisplacementBuffer::GetRingTexelSize(uint32 ringIndex) const
{
    return (ringIndex < m_Rings.size()) ? m_Rings[ringIndex].TexelSize : 0.0f;
}

float32 TerrainDisplacementBuffer::GetRingWorldExtent(uint32 ringIndex) const
{
    if (ringIndex >= m_Rings.size())
        return 0.0f;
    return m_Rings[ringIndex].TexelSize * static_cast<float32>(m_Config.RingResolution);
}

int64 TerrainDisplacementBuffer::GetRingOriginTexelX(uint32 ringIndex) const
{
    return (ringIndex < m_Rings.size()) ? m_Rings[ringIndex].OriginTexelX : 0;
}

int64 TerrainDisplacementBuffer::GetRingOriginTexelZ(uint32 ringIndex) const
{
    return (ringIndex < m_Rings.size()) ? m_Rings[ringIndex].OriginTexelZ : 0;
}

bool TerrainDisplacementBuffer::IsRingInitialized(uint32 ringIndex) const
{
    return (ringIndex < m_Rings.size()) ? m_Rings[ringIndex].Initialized : false;
}

std::span<const Mathematics::Vector3> TerrainDisplacementBuffer::GetRingAtlasSlice(uint32 ringIndex) const
{
    if (ringIndex >= m_Rings.size())
        return {};
    const size_t texelsPerRing =
        static_cast<size_t>(m_Config.RingResolution) * static_cast<size_t>(m_Config.RingResolution);
    return std::span<const Mathematics::Vector3>(m_Atlas.data() + m_Rings[ringIndex].AtlasOffset, texelsPerRing);
}

} // namespace GameEngine::TerrainECS
