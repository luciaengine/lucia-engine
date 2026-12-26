// SPDX-License-Identifier: MIT
// Clean-room C++20 implementation inspired by the design concept of toroidal
// camera-centered trampled vegetation trail maps (design reference: /trampled-vegetation-trails).
// No external code, shaders, or assets were copied.

#include "TerrainECS/TrampledVegetationTrails.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace GameEngine::TerrainECS
{
namespace
{

constexpr float32 kEpsilon = 1.0e-6f;
constexpr float32 kRecoverySnapThreshold = 1.0e-4f;
constexpr uint32 kMinResolution = 2u;
constexpr float32 kMinTexelSize = 1.0e-4f;

bool IsFiniteScalar(float32 value)
{
    return std::isfinite(value);
}

bool IsFiniteVec(const Mathematics::Vector2& value)
{
    return std::isfinite(value.x) && std::isfinite(value.y);
}

float32 SanitizeNonNegative(float32 value, float32 fallback = 0.0f)
{
    if (!IsFiniteScalar(value))
        return fallback;
    return std::max(0.0f, value);
}

float32 SanitizeClamped(float32 value, float32 minVal, float32 maxVal, float32 fallback = 0.0f)
{
    if (!IsFiniteScalar(value))
        return fallback;
    return std::clamp(value, minVal, maxVal);
}

Mathematics::Vector2 ClampVectorUnitLength(const Mathematics::Vector2& vec)
{
    if (!IsFiniteVec(vec))
        return Mathematics::Vector2(0.0f, 0.0f);
    const float32 lenSq = vec.x * vec.x + vec.y * vec.y;
    if (lenSq <= 1.0f)
        return vec;
    const float32 invLen = 1.0f / std::sqrt(lenSq);
    return Mathematics::Vector2(vec.x * invLen, vec.y * invLen);
}

Mathematics::Vector2 SafeNormalize(const Mathematics::Vector2& vec)
{
    if (!IsFiniteVec(vec))
        return Mathematics::Vector2(0.0f, 0.0f);
    const float32 lenSq = vec.x * vec.x + vec.y * vec.y;
    if (lenSq <= kEpsilon * kEpsilon)
        return Mathematics::Vector2(0.0f, 0.0f);
    const float32 invLen = 1.0f / std::sqrt(lenSq);
    return Mathematics::Vector2(vec.x * invLen, vec.y * invLen);
}

TrampledVegetationTrailsConfig SanitizeConfig(const TrampledVegetationTrailsConfig& raw)
{
    TrampledVegetationTrailsConfig cfg = raw;
    cfg.Resolution = std::max(kMinResolution, cfg.Resolution);
    if (!IsFiniteScalar(cfg.TexelSize) || cfg.TexelSize < kMinTexelSize)
        cfg.TexelSize = 0.25f;
    cfg.StrengthRecoveryRate = SanitizeNonNegative(cfg.StrengthRecoveryRate, 0.25f);
    cfg.LeanRecoveryRate = SanitizeNonNegative(cfg.LeanRecoveryRate, 0.35f);
    cfg.PaleRecoveryRate = SanitizeNonNegative(cfg.PaleRecoveryRate, 0.10f);
    cfg.MaxStrength = SanitizeClamped(cfg.MaxStrength, 0.0f, 1.0f, 1.0f);
    cfg.MaxPaleAmount = SanitizeClamped(cfg.MaxPaleAmount, 0.0f, 1.0f, 1.0f);
    return cfg;
}

bool ComputeSnappedOrigin(const Mathematics::Vector2& focusWorldXZ,
                          uint32 resolution,
                          float32 texelSize,
                          int64& outOriginX,
                          int64& outOriginZ)
{
    if (!IsFiniteVec(focusWorldXZ))
        return false;

    const float64 halfRes = static_cast<float64>(resolution) * 0.5;
    const float64 centerX = static_cast<float64>(focusWorldXZ.x) / static_cast<float64>(texelSize);
    const float64 centerZ = static_cast<float64>(focusWorldXZ.y) / static_cast<float64>(texelSize);

    int64 snappedX = 0;
    int64 snappedZ = 0;
    if (!Math::TryFloorToInteger(centerX - halfRes + 0.5, snappedX) ||
        !Math::TryFloorToInteger(centerZ - halfRes + 0.5, snappedZ))
    {
        return false;
    }

    outOriginX = snappedX;
    outOriginZ = snappedZ;
    return true;
}

} // namespace

void VegetationTrailDirtyRect::ExpandToInclude(int64 globalX, int64 globalZ)
{
    if (IsEmpty())
    {
        MinGlobalX = globalX;
        MinGlobalZ = globalZ;
        MaxGlobalX = globalX + 1;
        MaxGlobalZ = globalZ + 1;
        return;
    }

    MinGlobalX = std::min(MinGlobalX, globalX);
    MinGlobalZ = std::min(MinGlobalZ, globalZ);
    MaxGlobalX = std::max(MaxGlobalX, globalX + 1);
    MaxGlobalZ = std::max(MaxGlobalZ, globalZ + 1);
}

void VegetationTrailDirtyRect::ExpandToInclude(const VegetationTrailDirtyRect& other)
{
    if (other.IsEmpty())
        return;
    if (IsEmpty())
    {
        *this = other;
        return;
    }

    MinGlobalX = std::min(MinGlobalX, other.MinGlobalX);
    MinGlobalZ = std::min(MinGlobalZ, other.MinGlobalZ);
    MaxGlobalX = std::max(MaxGlobalX, other.MaxGlobalX);
    MaxGlobalZ = std::max(MaxGlobalZ, other.MaxGlobalZ);
}

TrampledVegetationTrails::TrampledVegetationTrails(const TrampledVegetationTrailsConfig& config)
    : m_Config(SanitizeConfig(config))
{
    const size_t totalTexels = static_cast<size_t>(m_Config.Resolution) *
                               static_cast<size_t>(m_Config.Resolution);
    m_Texels.resize(totalTexels);
}

uint32 TrampledVegetationTrails::PositiveMod(int64 value, uint32 modulus)
{
    const int64 mod = static_cast<int64>(modulus);
    int64 r = value % mod;
    if (r < 0)
        r += mod;
    return static_cast<uint32>(r);
}

TrampledVegetationTexel TrampledVegetationTrails::SanitizeTexel(const TrampledVegetationTexel& value) const
{
    const Mathematics::Vector2 lean = ClampVectorUnitLength(Mathematics::Vector2(value.LeanX, value.LeanY));
    TrampledVegetationTexel out{};
    out.Strength = SanitizeClamped(value.Strength, 0.0f, m_Config.MaxStrength, 0.0f);
    out.LeanX = lean.x;
    out.LeanY = lean.y;
    out.PaleAmount = SanitizeClamped(value.PaleAmount, 0.0f, m_Config.MaxPaleAmount, 0.0f);
    return out;
}

TrampledVegetationTexel TrampledVegetationTrails::BlendTexel(const TrampledVegetationTexel& existing,
                                                             float32 incomingStrength,
                                                             const Mathematics::Vector2& incomingLean,
                                                             float32 incomingPale) const
{
    const float32 clampedStrength = std::clamp(incomingStrength, 0.0f, m_Config.MaxStrength);
    const float32 clampedPale = std::clamp(incomingPale, 0.0f, m_Config.MaxPaleAmount);
    const Mathematics::Vector2 clampedLean = ClampVectorUnitLength(incomingLean);

    // Strength merges monotonically via soft max so repeated passes intensify without popping.
    const float32 newStrength = std::clamp(std::max(existing.Strength, clampedStrength),
                                           0.0f,
                                           m_Config.MaxStrength);
    const float32 newPale = std::clamp(std::max(existing.PaleAmount, clampedPale),
                                       0.0f,
                                       m_Config.MaxPaleAmount);

    // Weight existing vs incoming lean directions by their respective strengths so light grazing
    // steps smoothly bend foliage while heavy footsteps dominate.
    const float32 existingWeight = std::max(0.0f, existing.Strength);
    const float32 incomingWeight = std::max(0.0f, clampedStrength);
    const float32 totalWeight = existingWeight + incomingWeight;

    Mathematics::Vector2 blendedLean(0.0f, 0.0f);
    if (totalWeight > kEpsilon)
    {
        blendedLean.x = (existing.LeanX * existingWeight + clampedLean.x * incomingWeight) / totalWeight;
        blendedLean.y = (existing.LeanY * existingWeight + clampedLean.y * incomingWeight) / totalWeight;
        // Preserve peak deflection magnitude when blending aligned vectors.
        const float32 existingLen = std::sqrt(existing.LeanX * existing.LeanX + existing.LeanY * existing.LeanY);
        const float32 incomingLen = std::sqrt(clampedLean.x * clampedLean.x + clampedLean.y * clampedLean.y);
        const float32 targetLen = std::min(1.0f, std::max(existingLen, incomingLen));
        const float32 blendedLen = std::sqrt(blendedLean.x * blendedLean.x + blendedLean.y * blendedLean.y);
        if (blendedLen > kEpsilon && targetLen > blendedLen)
        {
            const float32 scale = targetLen / blendedLen;
            // Only preserve full peak deflection when directions agree; opposing steps relax slightly.
            const float32 blendFactor = Math::Clamp01(blendedLen / std::max(kEpsilon, targetLen));
            const float32 finalScale = Math::Lerp(1.0f, scale, blendFactor);
            blendedLean.x *= finalScale;
            blendedLean.y *= finalScale;
        }
        blendedLean = ClampVectorUnitLength(blendedLean);
    }

    return TrampledVegetationTexel{ newStrength, blendedLean.x, blendedLean.y, newPale };
}

VegetationTrailDirtyRect TrampledVegetationTrails::ClampToActiveWindow(const VegetationTrailDirtyRect& rect) const
{
    if (!m_Initialized || rect.IsEmpty())
        return VegetationTrailDirtyRect{};

    const int64 res = static_cast<int64>(m_Config.Resolution);
    const int64 winMaxX = m_OriginTexelX + res;
    const int64 winMaxZ = m_OriginTexelZ + res;

    VegetationTrailDirtyRect clamped{};
    clamped.MinGlobalX = std::max(rect.MinGlobalX, m_OriginTexelX);
    clamped.MinGlobalZ = std::max(rect.MinGlobalZ, m_OriginTexelZ);
    clamped.MaxGlobalX = std::min(rect.MaxGlobalX, winMaxX);
    clamped.MaxGlobalZ = std::min(rect.MaxGlobalZ, winMaxZ);
    return clamped.IsEmpty() ? VegetationTrailDirtyRect{} : clamped;
}

void TrampledVegetationTrails::ClearGlobalRect(const VegetationTrailDirtyRect& rect)
{
    const VegetationTrailDirtyRect clamped = ClampToActiveWindow(rect);
    if (clamped.IsEmpty())
        return;

    const TrampledVegetationTexel zero{};
    for (int64 gz = clamped.MinGlobalZ; gz < clamped.MaxGlobalZ; ++gz)
    {
        const uint32 slotZ = PositiveMod(gz, m_Config.Resolution);
        const size_t rowBase = static_cast<size_t>(slotZ) * static_cast<size_t>(m_Config.Resolution);
        for (int64 gx = clamped.MinGlobalX; gx < clamped.MaxGlobalX; ++gx)
        {
            const uint32 slotX = PositiveMod(gx, m_Config.Resolution);
            m_Texels[rowBase + slotX] = zero;
        }
    }
    RecordDirtyRect(clamped);
}

void TrampledVegetationTrails::RecordDirtyTexel(int64 globalX, int64 globalZ)
{
    if (!IsGlobalTexelInBounds(globalX, globalZ))
        return;
    m_PendingDirtyBounds.ExpandToInclude(globalX, globalZ);
}

void TrampledVegetationTrails::RecordDirtyRect(const VegetationTrailDirtyRect& rect)
{
    const VegetationTrailDirtyRect clamped = ClampToActiveWindow(rect);
    if (clamped.IsEmpty())
        return;
    m_PendingDirtyBounds.ExpandToInclude(clamped);
}

VegetationTrailScrollReport TrampledVegetationTrails::Reset(const Mathematics::Vector2& focusWorldXZ)
{
    VegetationTrailScrollReport report{};
    int64 newOriginX = 0;
    int64 newOriginZ = 0;
    if (!ComputeSnappedOrigin(focusWorldXZ, m_Config.Resolution, m_Config.TexelSize, newOriginX, newOriginZ))
        return report;

    m_OriginTexelX = newOriginX;
    m_OriginTexelZ = newOriginZ;
    m_Initialized = true;

    std::fill(m_Texels.begin(), m_Texels.end(), TrampledVegetationTexel{});

    const int64 res = static_cast<int64>(m_Config.Resolution);
    const VegetationTrailDirtyRect fullRect{ m_OriginTexelX, m_OriginTexelZ, m_OriginTexelX + res, m_OriginTexelZ + res };
    m_PendingDirtyBounds = fullRect;

    report.Initialized = true;
    report.FullReset = true;
    report.ClearedRectCount = 1u;
    report.ClearedRects[0] = fullRect;
    report.ClearedTexelCount = fullRect.TexelCount();
    return report;
}

VegetationTrailScrollReport TrampledVegetationTrails::UpdateFocus(const Mathematics::Vector2& focusWorldXZ)
{
    if (!m_Initialized)
        return Reset(focusWorldXZ);

    VegetationTrailScrollReport report{};
    report.Initialized = true;

    int64 newOriginX = 0;
    int64 newOriginZ = 0;
    if (!ComputeSnappedOrigin(focusWorldXZ, m_Config.Resolution, m_Config.TexelSize, newOriginX, newOriginZ))
        return report;

    const int64 dx = newOriginX - m_OriginTexelX;
    const int64 dz = newOriginZ - m_OriginTexelZ;
    report.DeltaTexelX = dx;
    report.DeltaTexelZ = dz;

    if (dx == 0 && dz == 0)
        return report;

    const int64 res = static_cast<int64>(m_Config.Resolution);
    const int64 resetThreshold = m_Config.TeleportResetThresholdTexels > 0u
        ? static_cast<int64>(m_Config.TeleportResetThresholdTexels)
        : res;

    if (std::abs(dx) >= resetThreshold || std::abs(dz) >= resetThreshold)
        return Reset(focusWorldXZ);

    m_OriginTexelX = newOriginX;
    m_OriginTexelZ = newOriginZ;

    const int64 winMinX = m_OriginTexelX;
    const int64 winMaxX = m_OriginTexelX + res;
    const int64 winMinZ = m_OriginTexelZ;
    const int64 winMaxZ = m_OriginTexelZ + res;

    // Clear newly entered X strip across full window height.
    if (dx != 0)
    {
        const VegetationTrailDirtyRect stripX = (dx > 0)
            ? VegetationTrailDirtyRect{ winMaxX - dx, winMinZ, winMaxX, winMaxZ }
            : VegetationTrailDirtyRect{ winMinX, winMinZ, winMinX - dx, winMaxZ };
        ClearGlobalRect(stripX);
        report.ClearedRects[report.ClearedRectCount++] = stripX;
        report.ClearedTexelCount += stripX.TexelCount();
    }

    // Clear newly entered Z strip excluding overlap already cleared by stripX.
    if (dz != 0)
    {
        int64 zStripMinX = winMinX;
        int64 zStripMaxX = winMaxX;
        if (dx > 0)
            zStripMaxX = winMaxX - dx;
        else if (dx < 0)
            zStripMinX = winMinX - dx;

        if (zStripMaxX > zStripMinX)
        {
            const VegetationTrailDirtyRect stripZ = (dz > 0)
                ? VegetationTrailDirtyRect{ zStripMinX, winMaxZ - dz, zStripMaxX, winMaxZ }
                : VegetationTrailDirtyRect{ zStripMinX, winMinZ, zStripMaxX, winMinZ - dz };
            ClearGlobalRect(stripZ);
            report.ClearedRects[report.ClearedRectCount++] = stripZ;
            report.ClearedTexelCount += stripZ.TexelCount();
        }
    }

    return report;
}

void TrampledVegetationTrails::ClearAll()
{
    if (!m_Initialized)
        return;

    std::fill(m_Texels.begin(), m_Texels.end(), TrampledVegetationTexel{});
    const int64 res = static_cast<int64>(m_Config.Resolution);
    RecordDirtyRect(VegetationTrailDirtyRect{
        m_OriginTexelX, m_OriginTexelZ, m_OriginTexelX + res, m_OriginTexelZ + res
    });
}

VegetationTrailStampResult TrampledVegetationTrails::StampFootstep(const VegetationFootstepStamp& stamp)
{
    VegetationTrailStampResult result{};
    if (!m_Initialized || !IsFiniteVec(stamp.CenterWorldXZ) || !IsFiniteScalar(stamp.Radius) || stamp.Radius <= kEpsilon)
        return result;
    if (!IsFiniteScalar(stamp.Strength) || !IsFiniteScalar(stamp.LeanAmount) || !IsFiniteScalar(stamp.PaleAmount))
        return result;
    if (stamp.Strength <= 0.0f && stamp.LeanAmount <= 0.0f && stamp.PaleAmount <= 0.0f)
        return result;

    const float32 clampedStrengthPeak = Math::Clamp01(stamp.Strength);
    const float32 clampedLeanPeak = Math::Clamp01(stamp.LeanAmount);
    const float32 clampedPalePeak = Math::Clamp01(stamp.PaleAmount);
    const float32 travelBias = Math::Clamp01(IsFiniteScalar(stamp.TravelDirectionBias) ? stamp.TravelDirectionBias : 0.0f);
    const Mathematics::Vector2 travelDir = SafeNormalize(stamp.TravelDirectionXZ);
    const bool hasTravelDir = (travelDir.x != 0.0f || travelDir.y != 0.0f) && travelBias > 0.0f;

    const float64 invTexel = 1.0 / static_cast<float64>(m_Config.TexelSize);
    int64 minX = 0;
    int64 maxX = 0;
    int64 minZ = 0;
    int64 maxZ = 0;
    if (!Math::TryFloorToInteger((static_cast<float64>(stamp.CenterWorldXZ.x) - stamp.Radius) * invTexel, minX) ||
        !Math::TryCeilToInteger((static_cast<float64>(stamp.CenterWorldXZ.x) + stamp.Radius) * invTexel, maxX) ||
        !Math::TryFloorToInteger((static_cast<float64>(stamp.CenterWorldXZ.y) - stamp.Radius) * invTexel, minZ) ||
        !Math::TryCeilToInteger((static_cast<float64>(stamp.CenterWorldXZ.y) + stamp.Radius) * invTexel, maxZ))
    {
        return result;
    }

    const int64 res = static_cast<int64>(m_Config.Resolution);
    minX = std::max(minX, m_OriginTexelX);
    maxX = std::min(maxX, m_OriginTexelX + res - 1);
    minZ = std::max(minZ, m_OriginTexelZ);
    maxZ = std::min(maxZ, m_OriginTexelZ + res - 1);
    if (minX > maxX || minZ > maxZ)
        return result;

    const float32 invRadius = 1.0f / stamp.Radius;
    for (int64 gz = minZ; gz <= maxZ; ++gz)
    {
        const float32 worldZ = static_cast<float32>(gz) * m_Config.TexelSize;
        const float32 dz = worldZ - stamp.CenterWorldXZ.y;
        const uint32 slotZ = PositiveMod(gz, m_Config.Resolution);
        const size_t rowBase = static_cast<size_t>(slotZ) * static_cast<size_t>(m_Config.Resolution);

        for (int64 gx = minX; gx <= maxX; ++gx)
        {
            const float32 worldX = static_cast<float32>(gx) * m_Config.TexelSize;
            const float32 dx = worldX - stamp.CenterWorldXZ.x;
            const float32 distSq = dx * dx + dz * dz;
            if (distSq >= stamp.Radius * stamp.Radius)
                continue;

            const float32 dist = std::sqrt(distSq);
            const float32 falloff = 1.0f - Math::SmoothStep(0.0f, 1.0f, dist * invRadius);
            if (falloff <= kEpsilon)
                continue;

            Mathematics::Vector2 radialDir(0.0f, 0.0f);
            if (dist > kEpsilon)
                radialDir = Mathematics::Vector2(dx / dist, dz / dist);

            Mathematics::Vector2 leanDir = radialDir;
            if (hasTravelDir)
            {
                leanDir.x = Math::Lerp(radialDir.x, travelDir.x, travelBias);
                leanDir.y = Math::Lerp(radialDir.y, travelDir.y, travelBias);
                leanDir = SafeNormalize(leanDir);
            }
            const float32 leanMag = clampedLeanPeak * falloff;
            const Mathematics::Vector2 incomingLean(leanDir.x * leanMag, leanDir.y * leanMag);

            const uint32 slotX = PositiveMod(gx, m_Config.Resolution);
            TrampledVegetationTexel& texel = m_Texels[rowBase + slotX];
            texel = BlendTexel(texel,
                               clampedStrengthPeak * falloff,
                               incomingLean,
                               clampedPalePeak * falloff);

            result.Applied = true;
            ++result.ModifiedTexelCount;
            result.DirtyRect.ExpandToInclude(gx, gz);
        }
    }

    if (result.Applied)
        RecordDirtyRect(result.DirtyRect);
    return result;
}

VegetationTrailStampResult TrampledVegetationTrails::StampBodyParting(const VegetationBodyPartingStamp& stamp)
{
    VegetationTrailStampResult result{};
    if (!m_Initialized || !IsFiniteVec(stamp.StartWorldXZ) || !IsFiniteVec(stamp.EndWorldXZ))
        return result;
    if (!IsFiniteScalar(stamp.Radius) || stamp.Radius <= kEpsilon)
        return result;
    if (!IsFiniteScalar(stamp.Strength) || !IsFiniteScalar(stamp.LeanAmount) || !IsFiniteScalar(stamp.PaleAmount))
        return result;
    if (stamp.Strength <= 0.0f && stamp.LeanAmount <= 0.0f && stamp.PaleAmount <= 0.0f)
        return result;

    const float32 segDx = stamp.EndWorldXZ.x - stamp.StartWorldXZ.x;
    const float32 segDz = stamp.EndWorldXZ.y - stamp.StartWorldXZ.y;
    const float32 segLenSq = segDx * segDx + segDz * segDz;
    const bool hasSegment = segLenSq > kEpsilon * kEpsilon;
    const Mathematics::Vector2 forwardDir = hasSegment
        ? Mathematics::Vector2(segDx / std::sqrt(segLenSq), segDz / std::sqrt(segLenSq))
        : Mathematics::Vector2(0.0f, 0.0f);
    const float32 forwardBias = Math::Clamp01(IsFiniteScalar(stamp.ForwardDragBias) ? stamp.ForwardDragBias : 0.0f);

    const float32 minWorldX = std::min(stamp.StartWorldXZ.x, stamp.EndWorldXZ.x) - stamp.Radius;
    const float32 maxWorldX = std::max(stamp.StartWorldXZ.x, stamp.EndWorldXZ.x) + stamp.Radius;
    const float32 minWorldZ = std::min(stamp.StartWorldXZ.y, stamp.EndWorldXZ.y) - stamp.Radius;
    const float32 maxWorldZ = std::max(stamp.StartWorldXZ.y, stamp.EndWorldXZ.y) + stamp.Radius;

    const float64 invTexel = 1.0 / static_cast<float64>(m_Config.TexelSize);
    int64 minX = 0;
    int64 maxX = 0;
    int64 minZ = 0;
    int64 maxZ = 0;
    if (!Math::TryFloorToInteger(static_cast<float64>(minWorldX) * invTexel, minX) ||
        !Math::TryCeilToInteger(static_cast<float64>(maxWorldX) * invTexel, maxX) ||
        !Math::TryFloorToInteger(static_cast<float64>(minWorldZ) * invTexel, minZ) ||
        !Math::TryCeilToInteger(static_cast<float64>(maxWorldZ) * invTexel, maxZ))
    {
        return result;
    }

    const int64 res = static_cast<int64>(m_Config.Resolution);
    minX = std::max(minX, m_OriginTexelX);
    maxX = std::min(maxX, m_OriginTexelX + res - 1);
    minZ = std::max(minZ, m_OriginTexelZ);
    maxZ = std::min(maxZ, m_OriginTexelZ + res - 1);
    if (minX > maxX || minZ > maxZ)
        return result;

    const float32 clampedStrengthPeak = Math::Clamp01(stamp.Strength);
    const float32 clampedLeanPeak = Math::Clamp01(stamp.LeanAmount);
    const float32 clampedPalePeak = Math::Clamp01(stamp.PaleAmount);
    const float32 invRadius = 1.0f / stamp.Radius;

    for (int64 gz = minZ; gz <= maxZ; ++gz)
    {
        const float32 worldZ = static_cast<float32>(gz) * m_Config.TexelSize;
        const uint32 slotZ = PositiveMod(gz, m_Config.Resolution);
        const size_t rowBase = static_cast<size_t>(slotZ) * static_cast<size_t>(m_Config.Resolution);

        for (int64 gx = minX; gx <= maxX; ++gx)
        {
            const float32 worldX = static_cast<float32>(gx) * m_Config.TexelSize;
            float32 t = 0.0f;
            if (hasSegment)
            {
                t = ((worldX - stamp.StartWorldXZ.x) * segDx + (worldZ - stamp.StartWorldXZ.y) * segDz) / segLenSq;
                t = Math::Clamp01(t);
            }

            const float32 closestX = stamp.StartWorldXZ.x + segDx * t;
            const float32 closestZ = stamp.StartWorldXZ.y + segDz * t;
            const float32 dx = worldX - closestX;
            const float32 dz = worldZ - closestZ;
            const float32 distSq = dx * dx + dz * dz;
            if (distSq >= stamp.Radius * stamp.Radius)
                continue;

            const float32 dist = std::sqrt(distSq);
            const float32 falloff = 1.0f - Math::SmoothStep(0.0f, 1.0f, dist * invRadius);
            if (falloff <= kEpsilon)
                continue;

            Mathematics::Vector2 partDir(0.0f, 0.0f);
            if (dist > kEpsilon)
                partDir = Mathematics::Vector2(dx / dist, dz / dist);

            if (hasSegment && forwardBias > 0.0f)
            {
                partDir.x = Math::Lerp(partDir.x, forwardDir.x, forwardBias);
                partDir.y = Math::Lerp(partDir.y, forwardDir.y, forwardBias);
                partDir = SafeNormalize(partDir);
            }

            const float32 leanMag = clampedLeanPeak * falloff;
            const Mathematics::Vector2 incomingLean(partDir.x * leanMag, partDir.y * leanMag);

            const uint32 slotX = PositiveMod(gx, m_Config.Resolution);
            TrampledVegetationTexel& texel = m_Texels[rowBase + slotX];
            texel = BlendTexel(texel,
                               clampedStrengthPeak * falloff,
                               incomingLean,
                               clampedPalePeak * falloff);

            result.Applied = true;
            ++result.ModifiedTexelCount;
            result.DirtyRect.ExpandToInclude(gx, gz);
        }
    }

    if (result.Applied)
        RecordDirtyRect(result.DirtyRect);
    return result;
}

VegetationTrailDirtyRect TrampledVegetationTrails::StepRecovery(float32 deltaSeconds,
                                                                float32 strengthRateOverride,
                                                                float32 leanRateOverride,
                                                                float32 paleRateOverride)
{
    VegetationTrailDirtyRect dirty{};
    if (!m_Initialized || !IsFiniteScalar(deltaSeconds) || deltaSeconds <= 0.0f)
        return dirty;
    if ((strengthRateOverride >= 0.0f && !IsFiniteScalar(strengthRateOverride)) ||
        (leanRateOverride >= 0.0f && !IsFiniteScalar(leanRateOverride)) ||
        (paleRateOverride >= 0.0f && !IsFiniteScalar(paleRateOverride)))
    {
        return dirty;
    }

    const float32 strengthRate = strengthRateOverride >= 0.0f ? strengthRateOverride : m_Config.StrengthRecoveryRate;
    const float32 leanRate = leanRateOverride >= 0.0f ? leanRateOverride : m_Config.LeanRecoveryRate;
    const float32 paleRate = paleRateOverride >= 0.0f ? paleRateOverride : m_Config.PaleRecoveryRate;

    if (strengthRate <= 0.0f && leanRate <= 0.0f && paleRate <= 0.0f)
        return dirty;

    const float32 strengthFactor = strengthRate > 0.0f ? std::exp(-strengthRate * deltaSeconds) : 1.0f;
    const float32 leanFactor = leanRate > 0.0f ? std::exp(-leanRate * deltaSeconds) : 1.0f;
    const float32 paleFactor = paleRate > 0.0f ? std::exp(-paleRate * deltaSeconds) : 1.0f;

    const int64 res = static_cast<int64>(m_Config.Resolution);
    for (int64 gz = m_OriginTexelZ; gz < m_OriginTexelZ + res; ++gz)
    {
        const uint32 slotZ = PositiveMod(gz, m_Config.Resolution);
        const size_t rowBase = static_cast<size_t>(slotZ) * static_cast<size_t>(m_Config.Resolution);

        for (int64 gx = m_OriginTexelX; gx < m_OriginTexelX + res; ++gx)
        {
            const uint32 slotX = PositiveMod(gx, m_Config.Resolution);
            TrampledVegetationTexel& texel = m_Texels[rowBase + slotX];
            if (texel.Strength == 0.0f && texel.LeanX == 0.0f && texel.LeanY == 0.0f && texel.PaleAmount == 0.0f)
                continue;

            const TrampledVegetationTexel before = texel;
            texel.Strength *= strengthFactor;
            texel.LeanX *= leanFactor;
            texel.LeanY *= leanFactor;
            texel.PaleAmount *= paleFactor;

            if (texel.Strength < kRecoverySnapThreshold)
                texel.Strength = 0.0f;
            if (texel.PaleAmount < kRecoverySnapThreshold)
                texel.PaleAmount = 0.0f;
            if (texel.LeanX * texel.LeanX + texel.LeanY * texel.LeanY < kRecoverySnapThreshold * kRecoverySnapThreshold)
            {
                texel.LeanX = 0.0f;
                texel.LeanY = 0.0f;
            }

            if (texel.Strength != before.Strength ||
                texel.LeanX != before.LeanX ||
                texel.LeanY != before.LeanY ||
                texel.PaleAmount != before.PaleAmount)
            {
                dirty.ExpandToInclude(gx, gz);
            }
        }
    }

    if (!dirty.IsEmpty())
        RecordDirtyRect(dirty);
    return dirty;
}

VegetationTrailSample TrampledVegetationTrails::Sample(const Mathematics::Vector2& worldXZ) const
{
    VegetationTrailSample sample{};
    if (!m_Initialized || !IsFiniteVec(worldXZ))
        return sample;

    const float64 gridX = static_cast<float64>(worldXZ.x) / static_cast<float64>(m_Config.TexelSize);
    const float64 gridZ = static_cast<float64>(worldXZ.y) / static_cast<float64>(m_Config.TexelSize);

    const float64 minBoundX = static_cast<float64>(m_OriginTexelX);
    const float64 maxBoundX = static_cast<float64>(m_OriginTexelX + static_cast<int64>(m_Config.Resolution) - 1);
    const float64 minBoundZ = static_cast<float64>(m_OriginTexelZ);
    const float64 maxBoundZ = static_cast<float64>(m_OriginTexelZ + static_cast<int64>(m_Config.Resolution) - 1);

    if (gridX < minBoundX || gridX > maxBoundX || gridZ < minBoundZ || gridZ > maxBoundZ)
        return sample;

    int64 gx0 = 0;
    int64 gz0 = 0;
    if (!Math::TryFloorToInteger(gridX, gx0) || !Math::TryFloorToInteger(gridZ, gz0))
        return sample;

    const int64 gx1 = std::min(gx0 + 1, m_OriginTexelX + static_cast<int64>(m_Config.Resolution) - 1);
    const int64 gz1 = std::min(gz0 + 1, m_OriginTexelZ + static_cast<int64>(m_Config.Resolution) - 1);

    const float32 fx = Math::Clamp01(static_cast<float32>(gridX - static_cast<float64>(gx0)));
    const float32 fz = Math::Clamp01(static_cast<float32>(gridZ - static_cast<float64>(gz0)));

    const TrampledVegetationTexel t00 = GetTexel(gx0, gz0);
    const TrampledVegetationTexel t10 = GetTexel(gx1, gz0);
    const TrampledVegetationTexel t01 = GetTexel(gx0, gz1);
    const TrampledVegetationTexel t11 = GetTexel(gx1, gz1);

    sample.Strength = Math::Lerp(Math::Lerp(t00.Strength, t10.Strength, fx),
                                 Math::Lerp(t01.Strength, t11.Strength, fx),
                                 fz);
    sample.Lean.x = Math::Lerp(Math::Lerp(t00.LeanX, t10.LeanX, fx),
                               Math::Lerp(t01.LeanX, t11.LeanX, fx),
                               fz);
    sample.Lean.y = Math::Lerp(Math::Lerp(t00.LeanY, t10.LeanY, fx),
                               Math::Lerp(t01.LeanY, t11.LeanY, fx),
                               fz);
    sample.PaleAmount = Math::Lerp(Math::Lerp(t00.PaleAmount, t10.PaleAmount, fx),
                                   Math::Lerp(t01.PaleAmount, t11.PaleAmount, fx),
                                   fz);
    sample.InBounds = true;
    return sample;
}

void TrampledVegetationTrails::SetTexel(int64 globalTexelX,
                                        int64 globalTexelZ,
                                        const TrampledVegetationTexel& value)
{
    if (!IsGlobalTexelInBounds(globalTexelX, globalTexelZ))
        return;

    const uint32 idx = GlobalTexelToSlotIndex(globalTexelX, globalTexelZ);
    m_Texels[idx] = SanitizeTexel(value);
    RecordDirtyTexel(globalTexelX, globalTexelZ);
}

TrampledVegetationTexel TrampledVegetationTrails::GetTexel(int64 globalTexelX, int64 globalTexelZ) const
{
    if (!IsGlobalTexelInBounds(globalTexelX, globalTexelZ))
        return TrampledVegetationTexel{};

    const uint32 idx = GlobalTexelToSlotIndex(globalTexelX, globalTexelZ);
    return m_Texels[idx];
}

Mathematics::Vector2 TrampledVegetationTrails::GlobalTexelToWorldXZ(int64 globalTexelX, int64 globalTexelZ) const
{
    return Mathematics::Vector2(static_cast<float32>(globalTexelX) * m_Config.TexelSize,
                                static_cast<float32>(globalTexelZ) * m_Config.TexelSize);
}

uint32 TrampledVegetationTrails::GlobalTexelToSlotIndex(int64 globalTexelX, int64 globalTexelZ) const
{
    const uint32 slotX = PositiveMod(globalTexelX, m_Config.Resolution);
    const uint32 slotZ = PositiveMod(globalTexelZ, m_Config.Resolution);
    return slotZ * m_Config.Resolution + slotX;
}

bool TrampledVegetationTrails::IsGlobalTexelInBounds(int64 globalTexelX, int64 globalTexelZ) const
{
    if (!m_Initialized)
        return false;
    const int64 res = static_cast<int64>(m_Config.Resolution);
    return globalTexelX >= m_OriginTexelX && globalTexelX < m_OriginTexelX + res &&
           globalTexelZ >= m_OriginTexelZ && globalTexelZ < m_OriginTexelZ + res;
}

bool TrampledVegetationTrails::IsWorldPositionInBounds(const Mathematics::Vector2& worldXZ) const
{
    if (!m_Initialized || !IsFiniteVec(worldXZ))
        return false;
    const float64 gx = static_cast<float64>(worldXZ.x) / static_cast<float64>(m_Config.TexelSize);
    const float64 gz = static_cast<float64>(worldXZ.y) / static_cast<float64>(m_Config.TexelSize);
    const float64 minX = static_cast<float64>(m_OriginTexelX);
    const float64 maxX = static_cast<float64>(m_OriginTexelX + static_cast<int64>(m_Config.Resolution) - 1);
    const float64 minZ = static_cast<float64>(m_OriginTexelZ);
    const float64 maxZ = static_cast<float64>(m_OriginTexelZ + static_cast<int64>(m_Config.Resolution) - 1);
    return gx >= minX && gx <= maxX && gz >= minZ && gz <= maxZ;
}

VegetationTrailDirtyRect TrampledVegetationTrails::ConsumeDirtyRect()
{
    const VegetationTrailDirtyRect copy = m_PendingDirtyBounds;
    m_PendingDirtyBounds = VegetationTrailDirtyRect{};
    return copy;
}

void TrampledVegetationTrails::ClearDirtyRect()
{
    m_PendingDirtyBounds = VegetationTrailDirtyRect{};
}

uint32 TrampledVegetationTrails::GetPendingUploadRects(std::array<VegetationTrailUploadRect, 4>& outRects) const
{
    return SplitDirtyRectToUploadRects(m_PendingDirtyBounds, outRects);
}

uint32 TrampledVegetationTrails::SplitDirtyRectToUploadRects(const VegetationTrailDirtyRect& rect,
                                                             std::array<VegetationTrailUploadRect, 4>& outRects) const
{
    const VegetationTrailDirtyRect clamped = ClampToActiveWindow(rect);
    if (clamped.IsEmpty())
        return 0u;

    const uint32 res = m_Config.Resolution;
    const uint32 width = static_cast<uint32>(clamped.MaxGlobalX - clamped.MinGlobalX);
    const uint32 height = static_cast<uint32>(clamped.MaxGlobalZ - clamped.MinGlobalZ);
    const uint32 startX = PositiveMod(clamped.MinGlobalX, res);
    const uint32 startZ = PositiveMod(clamped.MinGlobalZ, res);

    std::array<std::pair<uint32, uint32>, 2> spansX{};
    uint32 spanXCount = 0u;
    if (startX + width <= res)
    {
        spansX[spanXCount++] = { startX, startX + width };
    }
    else
    {
        spansX[spanXCount++] = { startX, res };
        spansX[spanXCount++] = { 0u, (startX + width) - res };
    }

    std::array<std::pair<uint32, uint32>, 2> spansZ{};
    uint32 spanZCount = 0u;
    if (startZ + height <= res)
    {
        spansZ[spanZCount++] = { startZ, startZ + height };
    }
    else
    {
        spansZ[spanZCount++] = { startZ, res };
        spansZ[spanZCount++] = { 0u, (startZ + height) - res };
    }

    uint32 count = 0u;
    for (uint32 sz = 0u; sz < spanZCount; ++sz)
    {
        for (uint32 sx = 0u; sx < spanXCount; ++sx)
        {
            outRects[count++] = VegetationTrailUploadRect{
                spansX[sx].first,
                spansZ[sz].first,
                spansX[sx].second,
                spansZ[sz].second
            };
        }
    }
    return count;
}

float32 TrampledVegetationTrails::GetWorldExtent() const
{
    return static_cast<float32>(m_Config.Resolution) * m_Config.TexelSize;
}

} // namespace GameEngine::TerrainECS
