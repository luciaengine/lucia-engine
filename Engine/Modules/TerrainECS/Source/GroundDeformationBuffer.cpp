// SPDX-License-Identifier: MIT
// Clean-room implementation inspired by https://blueprintbin.com/ground-deformation (MIT).

#include "TerrainECS/GroundDeformationBuffer.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::TerrainECS
{
namespace
{

constexpr float32 kPi = std::numbers::pi_v<float32>;
constexpr float32 kTwoPi = 2.0f * kPi;
constexpr float32 kEpsilon = 1e-6f;

bool IsFinite(float32 value)
{
    return std::isfinite(value);
}

bool IsFinite(const Mathematics::Vector2& value)
{
    return std::isfinite(value.x) && std::isfinite(value.y);
}

float32 SanitizeNonNegative(float32 value, float32 fallback = 0.0f)
{
    if (!IsFinite(value))
        return fallback;
    return std::max(0.0f, value);
}

float32 SanitizeClamped(float32 value, float32 minVal, float32 maxVal, float32 fallback)
{
    if (!IsFinite(value))
        return fallback;
    return std::clamp(value, minVal, maxVal);
}

float32 SmoothStep01(float32 t)
{
    const float32 c = std::clamp(t, 0.0f, 1.0f);
    return c * c * (3.0f - 2.0f * c);
}

float32 ComputeRimProfileWeight(float32 signedDistance, float32 rimWidth)
{
    if (signedDistance <= 0.0f || signedDistance >= rimWidth || rimWidth <= kEpsilon)
        return 0.0f;

    const float32 t = signedDistance / rimWidth;
    const float32 lobe = std::sin(t * kPi);
    // Raised-sine lobe biased slightly inward so displaced material builds a crisp ridge along the wall.
    return lobe * lobe * (1.0f - 0.35f * t);
}

struct SegmentProjection
{
    float32 Distance = 0.0f;
    float32 Along = 0.0f;
};

SegmentProjection ProjectPointToSegment(const Mathematics::Vector2& point,
                                        const Mathematics::Vector2& start,
                                        const Mathematics::Vector2& end)
{
    const Mathematics::Vector2 seg = end - start;
    const float32 segLen = seg.Length();
    if (segLen <= kEpsilon)
    {
        return SegmentProjection{
            (point - start).Length(),
            0.0f
        };
    }

    const Mathematics::Vector2 dir = seg / segLen;
    const float32 along = std::clamp(Mathematics::Vector2::Dot(point - start, dir), 0.0f, segLen);
    const Mathematics::Vector2 closest = start + dir * along;
    return SegmentProjection{
        (point - closest).Length(),
        along
    };
}

float32 EvaluateRoundedBoxSdf(float32 localX,
                              float32 localZ,
                              float32 halfLength,
                              float32 halfWidth,
                              float32 cornerRadius)
{
    const float32 maxCorner = std::min(halfLength, halfWidth);
    const float32 r = std::clamp(cornerRadius, 0.0f, maxCorner);
    const float32 qx = std::abs(localX) - (halfLength - r);
    const float32 qz = std::abs(localZ) - (halfWidth - r);
    const float32 outX = std::max(qx, 0.0f);
    const float32 outZ = std::max(qz, 0.0f);
    const float32 outside = std::sqrt(outX * outX + outZ * outZ);
    const float32 inside = std::min(std::max(qx, qz), 0.0f);
    return outside + inside - r;
}

float32 EvaluateEllipseSdf(float32 localX,
                           float32 localZ,
                           float32 halfLength,
                           float32 halfWidth)
{
    const float32 ax = std::abs(localX);
    const float32 az = std::abs(localZ);
    const float32 nx = ax / halfLength;
    const float32 nz = az / halfWidth;
    const float32 k0 = std::sqrt(nx * nx + nz * nz);
    if (k0 <= kEpsilon)
        return -std::min(halfLength, halfWidth);

    const float32 gx = nx / halfLength;
    const float32 gz = nz / halfWidth;
    const float32 k1 = std::sqrt(gx * gx + gz * gz);
    if (k1 <= kEpsilon)
        return -std::min(halfLength, halfWidth);

    return k0 * (k0 - 1.0f) / k1;
}

float32 EvaluateCapsuleSdf(float32 localX,
                           float32 localZ,
                           float32 halfLength,
                           float32 halfWidth)
{
    const float32 radius = std::min(halfLength, halfWidth);
    const float32 segHalf = std::max(0.0f, std::max(halfLength, halfWidth) - radius);
    if (halfLength >= halfWidth)
    {
        const float32 clampedX = std::clamp(localX, -segHalf, segHalf);
        const float32 dx = localX - clampedX;
        return std::sqrt(dx * dx + localZ * localZ) - radius;
    }

    const float32 clampedZ = std::clamp(localZ, -segHalf, segHalf);
    const float32 dz = localZ - clampedZ;
    return std::sqrt(localX * localX + dz * dz) - radius;
}

GroundDeformationBufferConfig SanitizeConfig(const GroundDeformationBufferConfig& input)
{
    GroundDeformationBufferConfig cfg = input;
    cfg.Resolution = std::max(cfg.Resolution, 2u);
    cfg.TexelSize = (IsFinite(cfg.TexelSize) && cfg.TexelSize > 0.0f) ? cfg.TexelSize : 0.25f;
    cfg.MaxDepth = (IsFinite(cfg.MaxDepth) && cfg.MaxDepth > 0.0f) ? cfg.MaxDepth : 0.75f;
    cfg.MaxRimHeight = (IsFinite(cfg.MaxRimHeight) && cfg.MaxRimHeight >= 0.0f) ? cfg.MaxRimHeight : 0.5f;
    cfg.RimVolumeFraction = SanitizeClamped(cfg.RimVolumeFraction, 0.0f, 1.0f, 0.85f);
    cfg.CompactionResistance = SanitizeClamped(cfg.CompactionResistance, 0.0f, 1.0f, 0.75f);
    cfg.DefaultRecoveryRate = SanitizeNonNegative(cfg.DefaultRecoveryRate, 0.0f);
    cfg.CompactionRecoveryScale = SanitizeNonNegative(cfg.CompactionRecoveryScale, 0.25f);
    return cfg;
}

} // namespace

void GroundDeformationDirtyRect::ExpandToInclude(int64 globalX, int64 globalZ)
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

void GroundDeformationDirtyRect::ExpandToInclude(const GroundDeformationDirtyRect& other)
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

GroundDeformationBuffer::GroundDeformationBuffer(const GroundDeformationBufferConfig& config)
    : m_Config(SanitizeConfig(config))
{
    const size_t totalTexels =
        static_cast<size_t>(m_Config.Resolution) * static_cast<size_t>(m_Config.Resolution);
    m_Texels.assign(totalTexels, GroundDeformationTexel{});
}

uint32 GroundDeformationBuffer::PositiveMod(int64 value, uint32 modulus)
{
    const int64 m = static_cast<int64>(modulus);
    int64 remainder = value % m;
    if (remainder < 0)
        remainder += m;
    return static_cast<uint32>(remainder);
}

GroundDeformationTexel GroundDeformationBuffer::SanitizeTexel(const GroundDeformationTexel& value) const
{
    GroundDeformationTexel out{};
    out.Depth = IsFinite(value.Depth) ? std::clamp(value.Depth, -m_Config.MaxDepth, 0.0f) : 0.0f;
    out.Rim = IsFinite(value.Rim) ? std::clamp(value.Rim, 0.0f, m_Config.MaxRimHeight) : 0.0f;
    out.Compaction = IsFinite(value.Compaction) ? std::clamp(value.Compaction, 0.0f, 1.0f) : 0.0f;
    out.RecoveryRate = SanitizeNonNegative(value.RecoveryRate, 0.0f);
    return out;
}

GroundDeformationDirtyRect GroundDeformationBuffer::ClampToActiveWindow(
    const GroundDeformationDirtyRect& rect) const
{
    if (!m_Initialized || rect.IsEmpty())
        return GroundDeformationDirtyRect{};

    const int64 res = static_cast<int64>(m_Config.Resolution);
    GroundDeformationDirtyRect clamped{};
    clamped.MinGlobalX = std::max(rect.MinGlobalX, m_OriginTexelX);
    clamped.MinGlobalZ = std::max(rect.MinGlobalZ, m_OriginTexelZ);
    clamped.MaxGlobalX = std::min(rect.MaxGlobalX, m_OriginTexelX + res);
    clamped.MaxGlobalZ = std::min(rect.MaxGlobalZ, m_OriginTexelZ + res);
    return clamped.IsEmpty() ? GroundDeformationDirtyRect{} : clamped;
}

void GroundDeformationBuffer::ClearGlobalRect(const GroundDeformationDirtyRect& rect)
{
    if (rect.IsEmpty())
        return;

    const GroundDeformationTexel empty{};
    for (int64 gz = rect.MinGlobalZ; gz < rect.MaxGlobalZ; ++gz)
    {
        for (int64 gx = rect.MinGlobalX; gx < rect.MaxGlobalX; ++gx)
        {
            const uint32 slot = GlobalTexelToSlotIndex(gx, gz);
            m_Texels[slot] = empty;
        }
    }
}

void GroundDeformationBuffer::RecordDirtyTexel(int64 globalX, int64 globalZ)
{
    m_PendingDirtyBounds.ExpandToInclude(globalX, globalZ);
}

void GroundDeformationBuffer::RecordDirtyRect(const GroundDeformationDirtyRect& rect)
{
    m_PendingDirtyBounds.ExpandToInclude(ClampToActiveWindow(rect));
}

GroundDeformationScrollReport GroundDeformationBuffer::UpdateFocus(
    const Mathematics::Vector2& focusWorldXZ)
{
    GroundDeformationScrollReport report{};
    if (!IsFinite(focusWorldXZ))
        return report;

    const int64 res = static_cast<int64>(m_Config.Resolution);
    const int64 halfRes = res / 2;
    const float64 texelSize = static_cast<float64>(m_Config.TexelSize);

    const int64 centerTexelX =
        static_cast<int64>(std::floor(static_cast<float64>(focusWorldXZ.x) / texelSize + 0.5));
    const int64 centerTexelZ =
        static_cast<int64>(std::floor(static_cast<float64>(focusWorldXZ.y) / texelSize + 0.5));

    const int64 newOriginX = centerTexelX - halfRes;
    const int64 newOriginZ = centerTexelZ - halfRes;

    const int64 threshold = (m_Config.TeleportResetThresholdTexels > 0u)
                                ? std::min(static_cast<int64>(m_Config.TeleportResetThresholdTexels), res)
                                : res;

    if (!m_Initialized)
    {
        m_OriginTexelX = newOriginX;
        m_OriginTexelZ = newOriginZ;
        m_Initialized = true;
        std::fill(m_Texels.begin(), m_Texels.end(), GroundDeformationTexel{});

        const GroundDeformationDirtyRect fullRect{
            newOriginX, newOriginZ, newOriginX + res, newOriginZ + res
        };
        m_PendingDirtyBounds = fullRect;

        report.Initialized = true;
        report.FullReset = true;
        report.ClearedRectCount = 1u;
        report.ClearedRects[0] = fullRect;
        report.ClearedTexelCount = fullRect.TexelCount();
        return report;
    }

    report.Initialized = true;
    const int64 dx = newOriginX - m_OriginTexelX;
    const int64 dz = newOriginZ - m_OriginTexelZ;
    report.DeltaTexelX = dx;
    report.DeltaTexelZ = dz;

    if (dx == 0 && dz == 0)
        return report;

    const int64 oldOriginX = m_OriginTexelX;
    const int64 oldOriginZ = m_OriginTexelZ;
    m_OriginTexelX = newOriginX;
    m_OriginTexelZ = newOriginZ;

    if (std::abs(dx) >= threshold || std::abs(dz) >= threshold)
    {
        std::fill(m_Texels.begin(), m_Texels.end(), GroundDeformationTexel{});
        const GroundDeformationDirtyRect fullRect{
            newOriginX, newOriginZ, newOriginX + res, newOriginZ + res
        };
        m_PendingDirtyBounds = fullRect;

        report.FullReset = true;
        report.ClearedRectCount = 1u;
        report.ClearedRects[0] = fullRect;
        report.ClearedTexelCount = fullRect.TexelCount();
        return report;
    }

    // Restrict any previously dirty region to texels still inside the active window.
    m_PendingDirtyBounds = ClampToActiveWindow(m_PendingDirtyBounds);

    // Clear the newly entered X edge strip spanning the full new Z extent.
    if (dx != 0)
    {
        const int64 minX = (dx > 0) ? (oldOriginX + res) : newOriginX;
        const int64 maxX = (dx > 0) ? (newOriginX + res) : oldOriginX;
        const GroundDeformationDirtyRect strip{ minX, newOriginZ, maxX, newOriginZ + res };
        if (!strip.IsEmpty())
        {
            ClearGlobalRect(strip);
            RecordDirtyRect(strip);
            report.ClearedRects[report.ClearedRectCount++] = strip;
            report.ClearedTexelCount += strip.TexelCount();
        }
    }

    // Clear the newly entered Z edge strip excluding the X corner already cleared above.
    if (dz != 0)
    {
        const int64 overlapMinX = std::max(oldOriginX, newOriginX);
        const int64 overlapMaxX = std::min(oldOriginX + res, newOriginX + res);
        const int64 minZ = (dz > 0) ? (oldOriginZ + res) : newOriginZ;
        const int64 maxZ = (dz > 0) ? (newOriginZ + res) : oldOriginZ;
        const GroundDeformationDirtyRect strip{ overlapMinX, minZ, overlapMaxX, maxZ };
        if (!strip.IsEmpty())
        {
            ClearGlobalRect(strip);
            RecordDirtyRect(strip);
            report.ClearedRects[report.ClearedRectCount++] = strip;
            report.ClearedTexelCount += strip.TexelCount();
        }
    }

    return report;
}

GroundDeformationScrollReport GroundDeformationBuffer::Reset(const Mathematics::Vector2& focusWorldXZ)
{
    if (!IsFinite(focusWorldXZ))
        return GroundDeformationScrollReport{};

    m_Initialized = false;
    m_PendingDirtyBounds = GroundDeformationDirtyRect{};
    return UpdateFocus(focusWorldXZ);
}

void GroundDeformationBuffer::ClearAll()
{
    std::fill(m_Texels.begin(), m_Texels.end(), GroundDeformationTexel{});
    if (m_Initialized)
    {
        const int64 res = static_cast<int64>(m_Config.Resolution);
        m_PendingDirtyBounds = GroundDeformationDirtyRect{
            m_OriginTexelX, m_OriginTexelZ, m_OriginTexelX + res, m_OriginTexelZ + res
        };
    }
    else
    {
        m_PendingDirtyBounds = GroundDeformationDirtyRect{};
    }
}

template<typename EvaluatorFn>
GroundDeformationStampResult GroundDeformationBuffer::ApplyStamp(
    float64 worldMinX,
    float64 worldMinZ,
    float64 worldMaxX,
    float64 worldMaxZ,
    float32 rimWidth,
    float32 rimScale,
    float32 compaction,
    float32 recoveryRate,
    bool additive,
    EvaluatorFn&& evaluator)
{
    GroundDeformationStampResult result{};
    if (!m_Initialized)
        return result;

    if (!std::isfinite(worldMinX) || !std::isfinite(worldMinZ) ||
        !std::isfinite(worldMaxX) || !std::isfinite(worldMaxZ))
    {
        return result;
    }

    const int64 res = static_cast<int64>(m_Config.Resolution);
    const float64 texelSize = static_cast<float64>(m_Config.TexelSize);
    const float64 texelArea = texelSize * texelSize;

    const int64 minGx = std::max(
        m_OriginTexelX,
        static_cast<int64>(std::floor(worldMinX / texelSize)));
    const int64 minGz = std::max(
        m_OriginTexelZ,
        static_cast<int64>(std::floor(worldMinZ / texelSize)));
    const int64 maxGx = std::min(
        m_OriginTexelX + res,
        static_cast<int64>(std::ceil(worldMaxX / texelSize)) + 1);
    const int64 maxGz = std::min(
        m_OriginTexelZ + res,
        static_cast<int64>(std::ceil(worldMaxZ / texelSize)) + 1);

    if (maxGx <= minGx || maxGz <= minGz)
        return result;

    const float32 safeRimWidth = SanitizeNonNegative(rimWidth, 0.0f);
    const float32 safeRimScale = SanitizeNonNegative(rimScale, 0.0f);
    const float32 safeCompaction = SanitizeClamped(compaction, 0.0f, 1.0f, 0.0f);
    const bool hasExplicitRecovery = IsFinite(recoveryRate) && recoveryRate >= 0.0f;

    m_RimScratch.clear();

    float64 displacedDepthSum = 0.0;
    float64 rimWeightSum = 0.0;

    // Pass 1: apply compaction-resisted depression and gather perimeter rim weights.
    for (int64 gz = minGz; gz < maxGz; ++gz)
    {
        const float32 wz = static_cast<float32>(static_cast<float64>(gz) * texelSize);
        for (int64 gx = minGx; gx < maxGx; ++gx)
        {
            const float32 wx = static_cast<float32>(static_cast<float64>(gx) * texelSize);
            const StampEvaluation eval = evaluator(Mathematics::Vector2(wx, wz));

            if (eval.DesiredDepth > 0.0f && IsFinite(eval.DesiredDepth))
            {
                GroundDeformationTexel& texel = m_Texels[GlobalTexelToSlotIndex(gx, gz)];
                const float32 existingDepthMag = -texel.Depth;
                const float32 resistance =
                    1.0f - std::clamp(texel.Compaction, 0.0f, 1.0f) * m_Config.CompactionResistance;

                float32 newDepthMag = existingDepthMag;
                if (additive)
                {
                    newDepthMag = std::clamp(
                        existingDepthMag + eval.DesiredDepth * resistance,
                        0.0f,
                        m_Config.MaxDepth);
                }
                else
                {
                    const float32 extra = std::max(0.0f, eval.DesiredDepth - existingDepthMag);
                    newDepthMag = std::clamp(
                        existingDepthMag + extra * resistance,
                        0.0f,
                        m_Config.MaxDepth);
                }

                const float32 actualDisplaced = newDepthMag - existingDepthMag;
                // Driving or stepping directly over an existing ridge crushes it back into displaced volume.
                const float32 crushedRim = std::min(texel.Rim, eval.DesiredDepth);
                const bool texelChanged = (actualDisplaced > 0.0f) || (crushedRim > 0.0f);

                texel.Depth = -newDepthMag;
                texel.Rim = std::max(0.0f, texel.Rim - crushedRim);
                displacedDepthSum += static_cast<float64>(actualDisplaced + crushedRim);

                const float32 nextCompaction =
                    std::clamp(std::max(texel.Compaction, safeCompaction * eval.ImprintWeight), 0.0f, 1.0f);
                const bool compactionChanged = (nextCompaction != texel.Compaction);
                texel.Compaction = nextCompaction;

                bool recoveryChanged = false;
                if (hasExplicitRecovery && texel.RecoveryRate != recoveryRate)
                {
                    texel.RecoveryRate = recoveryRate;
                    recoveryChanged = true;
                }

                if (texelChanged || compactionChanged || recoveryChanged)
                {
                    ++result.ModifiedTexelCount;
                    result.DirtyRect.ExpandToInclude(gx, gz);
                    RecordDirtyTexel(gx, gz);
                }
            }
            else if (safeRimWidth > kEpsilon && safeRimScale > 0.0f &&
                     eval.SignedDistance > 0.0f && eval.SignedDistance < safeRimWidth)
            {
                // Do not pile displaced rim material back onto already-carved groove or crater floors.
                const GroundDeformationTexel& existing = m_Texels[GlobalTexelToSlotIndex(gx, gz)];
                if (existing.Depth >= -1e-4f)
                {
                    const float32 weight =
                        ComputeRimProfileWeight(eval.SignedDistance, safeRimWidth) *
                        std::max(0.0f, eval.RimModulation);
                    if (weight > kEpsilon && IsFinite(weight))
                    {
                        m_RimScratch.push_back(RimSample{ gx, gz, weight });
                        rimWeightSum += static_cast<float64>(weight);
                    }
                }
            }
        }
    }

    // Pass 2: conserve displaced volume proportionally onto the perimeter rim ridge.
    float64 addedRimSum = 0.0;
    const float64 targetRimDepthSum =
        displacedDepthSum * static_cast<float64>(m_Config.RimVolumeFraction) *
        static_cast<float64>(safeRimScale);

    if (targetRimDepthSum > 0.0 && rimWeightSum > 1e-8)
    {
        const float64 scale = targetRimDepthSum / rimWeightSum;
        for (const RimSample& sample : m_RimScratch)
        {
            GroundDeformationTexel& texel = m_Texels[GlobalTexelToSlotIndex(sample.GlobalX, sample.GlobalZ)];
            const float32 addHeight = static_cast<float32>(static_cast<float64>(sample.Weight) * scale);
            if (addHeight <= 0.0f || !IsFinite(addHeight))
                continue;

            const float32 prevRim = texel.Rim;
            const float32 newRim = std::min(prevRim + addHeight, m_Config.MaxRimHeight);
            const float32 deltaRim = newRim - prevRim;
            if (deltaRim <= 0.0f)
                continue;

            texel.Rim = newRim;
            addedRimSum += static_cast<float64>(deltaRim);

            if (hasExplicitRecovery)
                texel.RecoveryRate = recoveryRate;

            ++result.ModifiedTexelCount;
            result.DirtyRect.ExpandToInclude(sample.GlobalX, sample.GlobalZ);
            RecordDirtyTexel(sample.GlobalX, sample.GlobalZ);
        }
    }

    result.DisplacedVolume = displacedDepthSum * texelArea;
    result.RimVolumeAdded = addedRimSum * texelArea;
    result.Applied = (result.ModifiedTexelCount > 0u) || (displacedDepthSum > 0.0);
    return result;
}

GroundDeformationStampResult GroundDeformationBuffer::StampWheelTrack(const WheelTrackStamp& stamp)
{
    if (!IsFinite(stamp.StartWorldXZ) || !IsFinite(stamp.EndWorldXZ) ||
        !IsFinite(stamp.HalfWidth) || !IsFinite(stamp.Depth))
    {
        return GroundDeformationStampResult{};
    }

    if (stamp.HalfWidth <= kEpsilon || stamp.Depth <= kEpsilon)
        return GroundDeformationStampResult{};

    const float32 rimWidth = (IsFinite(stamp.RimWidth) && stamp.RimWidth > 0.0f)
                                 ? stamp.RimWidth
                                 : std::max(m_Config.TexelSize * 1.5f, stamp.HalfWidth * 0.85f);
    const float32 reach = stamp.HalfWidth + rimWidth;
    const float32 treadAmp = SanitizeClamped(stamp.TreadAmplitude, 0.0f, 0.5f, 0.0f);
    const float32 treadFreq = SanitizeNonNegative(stamp.TreadFrequency, 0.0f);

    const float64 minX = static_cast<float64>(std::min(stamp.StartWorldXZ.x, stamp.EndWorldXZ.x)) - reach;
    const float64 minZ = static_cast<float64>(std::min(stamp.StartWorldXZ.y, stamp.EndWorldXZ.y)) - reach;
    const float64 maxX = static_cast<float64>(std::max(stamp.StartWorldXZ.x, stamp.EndWorldXZ.x)) + reach;
    const float64 maxZ = static_cast<float64>(std::max(stamp.StartWorldXZ.y, stamp.EndWorldXZ.y)) + reach;

    return ApplyStamp(
        minX, minZ, maxX, maxZ,
        rimWidth, stamp.RimScale, stamp.Compaction, stamp.RecoveryRate, stamp.Additive,
        [&](const Mathematics::Vector2& worldXZ) -> StampEvaluation
        {
            const SegmentProjection proj =
                ProjectPointToSegment(worldXZ, stamp.StartWorldXZ, stamp.EndWorldXZ);
            const float32 sd = proj.Distance - stamp.HalfWidth;
            StampEvaluation eval{};
            eval.SignedDistance = sd;
            if (sd < 0.0f)
            {
                const float32 u = std::clamp(proj.Distance / stamp.HalfWidth, 0.0f, 1.0f);
                // Flat central tread with smooth tire-shoulder taper.
                const float32 crossProfile = SmoothStep01((1.0f - u) / 0.35f);
                float32 treadMod = 1.0f;
                if (treadAmp > 0.0f && treadFreq > 0.0f)
                    treadMod = 1.0f - treadAmp * 0.5f * (1.0f + std::sin(proj.Along * treadFreq * kTwoPi));
                eval.DesiredDepth = stamp.Depth * crossProfile * treadMod;
                eval.ImprintWeight = crossProfile;
            }
            return eval;
        });
}

GroundDeformationStampResult GroundDeformationBuffer::StampFootprint(const FootprintStamp& stamp)
{
    if (!IsFinite(stamp.CenterWorldXZ) || !IsFinite(stamp.YawRadians) ||
        !IsFinite(stamp.HalfWidth) || !IsFinite(stamp.HalfLength) || !IsFinite(stamp.Depth))
    {
        return GroundDeformationStampResult{};
    }

    if (stamp.HalfWidth <= kEpsilon || stamp.HalfLength <= kEpsilon || stamp.Depth <= kEpsilon)
        return GroundDeformationStampResult{};

    const float32 minHalf = std::min(stamp.HalfWidth, stamp.HalfLength);
    const float32 rimWidth = (IsFinite(stamp.RimWidth) && stamp.RimWidth > 0.0f)
                                 ? stamp.RimWidth
                                 : std::max(m_Config.TexelSize * 1.5f, minHalf * 0.9f);
    const float32 edgeSoftness = SanitizeClamped(stamp.EdgeSoftness, 0.0f, 1.0f, 0.25f);
    const float32 softBand = std::max(kEpsilon, minHalf * edgeSoftness);
    const float32 cornerRadius = SanitizeNonNegative(stamp.CornerRadius, 0.0f);

    const float32 cosYaw = std::cos(stamp.YawRadians);
    const float32 sinYaw = std::sin(stamp.YawRadians);
    const float32 boundHalfX =
        std::abs(cosYaw) * stamp.HalfLength + std::abs(sinYaw) * stamp.HalfWidth + rimWidth;
    const float32 boundHalfZ =
        std::abs(sinYaw) * stamp.HalfLength + std::abs(cosYaw) * stamp.HalfWidth + rimWidth;

    const float64 minX = static_cast<float64>(stamp.CenterWorldXZ.x) - boundHalfX;
    const float64 minZ = static_cast<float64>(stamp.CenterWorldXZ.y) - boundHalfZ;
    const float64 maxX = static_cast<float64>(stamp.CenterWorldXZ.x) + boundHalfX;
    const float64 maxZ = static_cast<float64>(stamp.CenterWorldXZ.y) + boundHalfZ;

    return ApplyStamp(
        minX, minZ, maxX, maxZ,
        rimWidth, stamp.RimScale, stamp.Compaction, stamp.RecoveryRate, stamp.Additive,
        [&](const Mathematics::Vector2& worldXZ) -> StampEvaluation
        {
            const Mathematics::Vector2 rel = worldXZ - stamp.CenterWorldXZ;
            // Transform into footprint local frame: forward = (cosYaw, sinYaw), right = (-sinYaw, cosYaw).
            const float32 localX = rel.x * cosYaw + rel.y * sinYaw;
            const float32 localZ = -rel.x * sinYaw + rel.y * cosYaw;

            float32 sd = 1.0f;
            switch (stamp.Shape)
            {
            case FootprintShape::Capsule:
                sd = EvaluateCapsuleSdf(localX, localZ, stamp.HalfLength, stamp.HalfWidth);
                break;
            case FootprintShape::Box:
                sd = EvaluateRoundedBoxSdf(localX, localZ, stamp.HalfLength, stamp.HalfWidth, cornerRadius);
                break;
            case FootprintShape::Ellipse:
                sd = EvaluateEllipseSdf(localX, localZ, stamp.HalfLength, stamp.HalfWidth);
                break;
            }

            StampEvaluation eval{};
            eval.SignedDistance = sd;
            if (sd < 0.0f)
            {
                const float32 profile = (edgeSoftness > 0.0f)
                                            ? SmoothStep01(-sd / softBand)
                                            : 1.0f;
                eval.DesiredDepth = stamp.Depth * profile;
                eval.ImprintWeight = profile;
            }
            return eval;
        });
}

GroundDeformationStampResult GroundDeformationBuffer::StampSphereDrag(const SphereDragStamp& stamp)
{
    if (!IsFinite(stamp.StartWorldXZ) || !IsFinite(stamp.EndWorldXZ) ||
        !IsFinite(stamp.Radius) || !IsFinite(stamp.PenetrationDepth))
    {
        return GroundDeformationStampResult{};
    }

    if (stamp.Radius <= kEpsilon || stamp.PenetrationDepth <= kEpsilon)
        return GroundDeformationStampResult{};

    const float32 penetration = std::min(stamp.PenetrationDepth, stamp.Radius);
    const float32 r = stamp.Radius;
    const float32 sphereOffset = r - penetration;
    const float32 contactRadius =
        std::sqrt(std::max(0.0f, r * r - sphereOffset * sphereOffset));
    if (contactRadius <= kEpsilon)
        return GroundDeformationStampResult{};

    const float32 rimWidth = (IsFinite(stamp.RimWidth) && stamp.RimWidth > 0.0f)
                                 ? stamp.RimWidth
                                 : std::max(m_Config.TexelSize * 1.5f, contactRadius * 0.75f);
    const float32 reach = contactRadius + rimWidth;

    const float64 minX = static_cast<float64>(std::min(stamp.StartWorldXZ.x, stamp.EndWorldXZ.x)) - reach;
    const float64 minZ = static_cast<float64>(std::min(stamp.StartWorldXZ.y, stamp.EndWorldXZ.y)) - reach;
    const float64 maxX = static_cast<float64>(std::max(stamp.StartWorldXZ.x, stamp.EndWorldXZ.x)) + reach;
    const float64 maxZ = static_cast<float64>(std::max(stamp.StartWorldXZ.y, stamp.EndWorldXZ.y)) + reach;

    return ApplyStamp(
        minX, minZ, maxX, maxZ,
        rimWidth, stamp.RimScale, stamp.Compaction, stamp.RecoveryRate, stamp.Additive,
        [&](const Mathematics::Vector2& worldXZ) -> StampEvaluation
        {
            const SegmentProjection proj =
                ProjectPointToSegment(worldXZ, stamp.StartWorldXZ, stamp.EndWorldXZ);
            const float32 sd = proj.Distance - contactRadius;
            StampEvaluation eval{};
            eval.SignedDistance = sd;
            if (sd < 0.0f)
            {
                const float32 chordY =
                    std::sqrt(std::max(0.0f, r * r - proj.Distance * proj.Distance));
                const float32 indent = std::max(0.0f, chordY - sphereOffset);
                eval.DesiredDepth = indent;
                eval.ImprintWeight = std::clamp(indent / penetration, 0.0f, 1.0f);
            }
            return eval;
        });
}

GroundDeformationStampResult GroundDeformationBuffer::StampImpactCrater(const ImpactCraterStamp& stamp)
{
    if (!IsFinite(stamp.CenterWorldXZ) || !IsFinite(stamp.Radius) || !IsFinite(stamp.Depth))
        return GroundDeformationStampResult{};

    if (stamp.Radius <= kEpsilon || stamp.Depth <= kEpsilon)
        return GroundDeformationStampResult{};

    const float32 rimWidth = (IsFinite(stamp.RimWidth) && stamp.RimWidth > 0.0f)
                                 ? stamp.RimWidth
                                 : std::max(m_Config.TexelSize * 1.5f, stamp.Radius * 0.55f);
    const float32 ejectaRoughness = SanitizeClamped(stamp.EjectaRoughness, 0.0f, 0.5f, 0.0f);
    const float32 reach = stamp.Radius + rimWidth;

    const float64 minX = static_cast<float64>(stamp.CenterWorldXZ.x) - reach;
    const float64 minZ = static_cast<float64>(stamp.CenterWorldXZ.y) - reach;
    const float64 maxX = static_cast<float64>(stamp.CenterWorldXZ.x) + reach;
    const float64 maxZ = static_cast<float64>(stamp.CenterWorldXZ.y) + reach;

    return ApplyStamp(
        minX, minZ, maxX, maxZ,
        rimWidth, stamp.RimScale, stamp.Compaction, stamp.RecoveryRate, stamp.Additive,
        [&](const Mathematics::Vector2& worldXZ) -> StampEvaluation
        {
            const Mathematics::Vector2 rel = worldXZ - stamp.CenterWorldXZ;
            const float32 dist = rel.Length();
            const float32 sd = dist - stamp.Radius;
            StampEvaluation eval{};
            eval.SignedDistance = sd;
            if (sd < 0.0f)
            {
                const float32 normDist = std::clamp(dist / stamp.Radius, 0.0f, 1.0f);
                const float32 bowl = 1.0f - normDist * normDist;
                eval.DesiredDepth = stamp.Depth * bowl;
                eval.ImprintWeight = bowl;
            }
            else if (ejectaRoughness > 0.0f)
            {
                const float32 angle = std::atan2(rel.y, rel.x);
                const float32 wave = 0.6f * std::sin(angle * 5.0f) + 0.4f * std::cos(angle * 11.0f + 0.7f);
                eval.RimModulation = std::max(0.25f, 1.0f + ejectaRoughness * wave);
            }
            return eval;
        });
}

GroundDeformationDirtyRect GroundDeformationBuffer::StepRecovery(float32 deltaSeconds,
                                                                 float32 rateOverride)
{
    GroundDeformationDirtyRect stepDirty{};
    if (!m_Initialized || !IsFinite(deltaSeconds) || deltaSeconds <= 0.0f)
        return stepDirty;

    const bool useOverride = IsFinite(rateOverride) && rateOverride >= 0.0f;
    const int64 res = static_cast<int64>(m_Config.Resolution);

    for (int64 gz = m_OriginTexelZ; gz < m_OriginTexelZ + res; ++gz)
    {
        for (int64 gx = m_OriginTexelX; gx < m_OriginTexelX + res; ++gx)
        {
            GroundDeformationTexel& texel = m_Texels[GlobalTexelToSlotIndex(gx, gz)];
            if (texel.Depth == 0.0f && texel.Rim == 0.0f && texel.Compaction == 0.0f)
                continue;

            const float32 rate = useOverride
                                     ? rateOverride
                                     : ((texel.RecoveryRate > 0.0f) ? texel.RecoveryRate
                                                                    : m_Config.DefaultRecoveryRate);
            if (rate <= 0.0f)
                continue;

            const float32 heightStep = rate * deltaSeconds;
            const float32 compactionStep = heightStep * m_Config.CompactionRecoveryScale;

            const float32 nextDepth = std::min(0.0f, texel.Depth + heightStep);
            const float32 nextRim = std::max(0.0f, texel.Rim - heightStep);
            const float32 nextCompaction = std::max(0.0f, texel.Compaction - compactionStep);

            if (nextDepth == texel.Depth && nextRim == texel.Rim && nextCompaction == texel.Compaction)
                continue;

            texel.Depth = nextDepth;
            texel.Rim = nextRim;
            texel.Compaction = nextCompaction;

            if (texel.Depth == 0.0f && texel.Rim == 0.0f && texel.Compaction == 0.0f)
                texel.RecoveryRate = 0.0f;

            stepDirty.ExpandToInclude(gx, gz);
            RecordDirtyTexel(gx, gz);
        }
    }

    return stepDirty;
}

float32 GroundDeformationBuffer::SampleTotalHeightClamped(float64 worldX, float64 worldZ) const
{
    const float64 texelSize = static_cast<float64>(m_Config.TexelSize);
    const float64 maxCoord = static_cast<float64>(m_Config.Resolution - 1u);

    const float64 fx = std::clamp((worldX / texelSize) - static_cast<float64>(m_OriginTexelX), 0.0, maxCoord);
    const float64 fz = std::clamp((worldZ / texelSize) - static_cast<float64>(m_OriginTexelZ), 0.0, maxCoord);

    const int64 x0 = static_cast<int64>(std::floor(fx));
    const int64 z0 = static_cast<int64>(std::floor(fz));
    const int64 maxIndex = static_cast<int64>(m_Config.Resolution - 1u);
    const int64 x1 = std::min(x0 + 1, maxIndex);
    const int64 z1 = std::min(z0 + 1, maxIndex);

    const float32 tx = static_cast<float32>(fx - static_cast<float64>(x0));
    const float32 tz = static_cast<float32>(fz - static_cast<float64>(z0));

    const float32 h00 = m_Texels[GlobalTexelToSlotIndex(m_OriginTexelX + x0, m_OriginTexelZ + z0)].TotalHeight();
    const float32 h10 = m_Texels[GlobalTexelToSlotIndex(m_OriginTexelX + x1, m_OriginTexelZ + z0)].TotalHeight();
    const float32 h01 = m_Texels[GlobalTexelToSlotIndex(m_OriginTexelX + x0, m_OriginTexelZ + z1)].TotalHeight();
    const float32 h11 = m_Texels[GlobalTexelToSlotIndex(m_OriginTexelX + x1, m_OriginTexelZ + z1)].TotalHeight();

    const float32 row0 = h00 + (h10 - h00) * tx;
    const float32 row1 = h01 + (h11 - h01) * tx;
    return row0 + (row1 - row0) * tz;
}

GroundDeformationSample GroundDeformationBuffer::Sample(const Mathematics::Vector2& worldXZ,
                                                        float32 normalStrength) const
{
    GroundDeformationSample sample{};
    if (!m_Initialized || !IsFinite(worldXZ) || !IsWorldPositionInBounds(worldXZ))
        return sample;

    const float64 texelSize = static_cast<float64>(m_Config.TexelSize);
    const float64 maxCoord = static_cast<float64>(m_Config.Resolution - 1u);

    const float64 fx = std::clamp(
        (static_cast<float64>(worldXZ.x) / texelSize) - static_cast<float64>(m_OriginTexelX),
        0.0, maxCoord);
    const float64 fz = std::clamp(
        (static_cast<float64>(worldXZ.y) / texelSize) - static_cast<float64>(m_OriginTexelZ),
        0.0, maxCoord);

    const int64 x0 = static_cast<int64>(std::floor(fx));
    const int64 z0 = static_cast<int64>(std::floor(fz));
    const int64 maxIndex = static_cast<int64>(m_Config.Resolution - 1u);
    const int64 x1 = std::min(x0 + 1, maxIndex);
    const int64 z1 = std::min(z0 + 1, maxIndex);

    const float32 tx = static_cast<float32>(fx - static_cast<float64>(x0));
    const float32 tz = static_cast<float32>(fz - static_cast<float64>(z0));

    const GroundDeformationTexel& t00 = m_Texels[GlobalTexelToSlotIndex(m_OriginTexelX + x0, m_OriginTexelZ + z0)];
    const GroundDeformationTexel& t10 = m_Texels[GlobalTexelToSlotIndex(m_OriginTexelX + x1, m_OriginTexelZ + z0)];
    const GroundDeformationTexel& t01 = m_Texels[GlobalTexelToSlotIndex(m_OriginTexelX + x0, m_OriginTexelZ + z1)];
    const GroundDeformationTexel& t11 = m_Texels[GlobalTexelToSlotIndex(m_OriginTexelX + x1, m_OriginTexelZ + z1)];

    const auto bilerp = [tx, tz](float32 v00, float32 v10, float32 v01, float32 v11) -> float32
    {
        const float32 row0 = v00 + (v10 - v00) * tx;
        const float32 row1 = v01 + (v11 - v01) * tx;
        return row0 + (row1 - row0) * tz;
    };

    sample.Depth = bilerp(t00.Depth, t10.Depth, t01.Depth, t11.Depth);
    sample.Rim = bilerp(t00.Rim, t10.Rim, t01.Rim, t11.Rim);
    sample.Height = sample.Depth + sample.Rim;
    sample.Compaction = bilerp(t00.Compaction, t10.Compaction, t01.Compaction, t11.Compaction);
    sample.Normal = SampleNormal(worldXZ, normalStrength);
    sample.InBounds = true;
    return sample;
}

float32 GroundDeformationBuffer::SampleHeightBilinear(const Mathematics::Vector2& worldXZ) const
{
    if (!m_Initialized || !IsFinite(worldXZ) || !IsWorldPositionInBounds(worldXZ))
        return 0.0f;

    return SampleTotalHeightClamped(static_cast<float64>(worldXZ.x), static_cast<float64>(worldXZ.y));
}

Mathematics::Vector3 GroundDeformationBuffer::SampleNormal(const Mathematics::Vector2& worldXZ,
                                                           float32 normalStrength) const
{
    const Mathematics::Vector3 up(0.0f, 1.0f, 0.0f);
    if (!m_Initialized || !IsFinite(worldXZ) || !IsFinite(normalStrength) ||
        normalStrength <= 0.0f || !IsWorldPositionInBounds(worldXZ))
    {
        return up;
    }

    const float64 texelSize = static_cast<float64>(m_Config.TexelSize);
    const float64 minWorldX = static_cast<float64>(m_OriginTexelX) * texelSize;
    const float64 minWorldZ = static_cast<float64>(m_OriginTexelZ) * texelSize;
    const float64 maxWorldX = static_cast<float64>(m_OriginTexelX + static_cast<int64>(m_Config.Resolution - 1u)) * texelSize;
    const float64 maxWorldZ = static_cast<float64>(m_OriginTexelZ + static_cast<int64>(m_Config.Resolution - 1u)) * texelSize;

    const float64 wx = static_cast<float64>(worldXZ.x);
    const float64 wz = static_cast<float64>(worldXZ.y);

    const float64 xL = std::max(minWorldX, wx - texelSize);
    const float64 xR = std::min(maxWorldX, wx + texelSize);
    const float64 zD = std::max(minWorldZ, wz - texelSize);
    const float64 zU = std::min(maxWorldZ, wz + texelSize);

    const float64 spanX = xR - xL;
    const float64 spanZ = zU - zD;

    const float32 dHdx = (spanX > 1e-8)
                             ? static_cast<float32>((SampleTotalHeightClamped(xR, wz) - SampleTotalHeightClamped(xL, wz)) / spanX) * normalStrength
                             : 0.0f;
    const float32 dHdz = (spanZ > 1e-8)
                             ? static_cast<float32>((SampleTotalHeightClamped(wx, zU) - SampleTotalHeightClamped(wx, zD)) / spanZ) * normalStrength
                             : 0.0f;

    return Mathematics::Vector3(-dHdx, 1.0f, -dHdz).NormalizeOr(up);
}

void GroundDeformationBuffer::SetTexel(int64 globalTexelX,
                                       int64 globalTexelZ,
                                       const GroundDeformationTexel& value)
{
    if (!m_Initialized)
        return;

    m_Texels[GlobalTexelToSlotIndex(globalTexelX, globalTexelZ)] = SanitizeTexel(value);
    if (IsGlobalTexelInBounds(globalTexelX, globalTexelZ))
        RecordDirtyTexel(globalTexelX, globalTexelZ);
}

GroundDeformationTexel GroundDeformationBuffer::GetTexel(int64 globalTexelX, int64 globalTexelZ) const
{
    if (!m_Initialized)
        return GroundDeformationTexel{};

    return m_Texels[GlobalTexelToSlotIndex(globalTexelX, globalTexelZ)];
}

Mathematics::Vector2 GroundDeformationBuffer::GlobalTexelToWorldXZ(int64 globalTexelX,
                                                                   int64 globalTexelZ) const
{
    const float64 texelSize = static_cast<float64>(m_Config.TexelSize);
    return Mathematics::Vector2(
        static_cast<float32>(static_cast<float64>(globalTexelX) * texelSize),
        static_cast<float32>(static_cast<float64>(globalTexelZ) * texelSize));
}

uint32 GroundDeformationBuffer::GlobalTexelToSlotIndex(int64 globalTexelX, int64 globalTexelZ) const
{
    const uint32 slotX = PositiveMod(globalTexelX, m_Config.Resolution);
    const uint32 slotZ = PositiveMod(globalTexelZ, m_Config.Resolution);
    return slotZ * m_Config.Resolution + slotX;
}

bool GroundDeformationBuffer::IsGlobalTexelInBounds(int64 globalTexelX, int64 globalTexelZ) const
{
    if (!m_Initialized)
        return false;

    const int64 res = static_cast<int64>(m_Config.Resolution);
    return globalTexelX >= m_OriginTexelX && globalTexelX < m_OriginTexelX + res &&
           globalTexelZ >= m_OriginTexelZ && globalTexelZ < m_OriginTexelZ + res;
}

bool GroundDeformationBuffer::IsWorldPositionInBounds(const Mathematics::Vector2& worldXZ) const
{
    if (!m_Initialized || !IsFinite(worldXZ))
        return false;

    const float64 texelSize = static_cast<float64>(m_Config.TexelSize);
    const float64 fx = (static_cast<float64>(worldXZ.x) / texelSize) - static_cast<float64>(m_OriginTexelX);
    const float64 fz = (static_cast<float64>(worldXZ.y) / texelSize) - static_cast<float64>(m_OriginTexelZ);
    const float64 maxCoord = static_cast<float64>(m_Config.Resolution - 1u);

    return fx >= 0.0 && fx <= maxCoord && fz >= 0.0 && fz <= maxCoord;
}

GroundDeformationDirtyRect GroundDeformationBuffer::ConsumeDirtyRect()
{
    const GroundDeformationDirtyRect rect = m_PendingDirtyBounds;
    m_PendingDirtyBounds = GroundDeformationDirtyRect{};
    return rect;
}

void GroundDeformationBuffer::ClearDirtyRect()
{
    m_PendingDirtyBounds = GroundDeformationDirtyRect{};
}

uint32 GroundDeformationBuffer::GetPendingUploadRects(
    std::array<GroundDeformationUploadRect, 4>& outRects) const
{
    return SplitDirtyRectToUploadRects(m_PendingDirtyBounds, outRects);
}

uint32 GroundDeformationBuffer::SplitDirtyRectToUploadRects(
    const GroundDeformationDirtyRect& rect,
    std::array<GroundDeformationUploadRect, 4>& outRects) const
{
    outRects = {};
    const GroundDeformationDirtyRect clamped = ClampToActiveWindow(rect);
    if (clamped.IsEmpty())
        return 0u;

    const uint32 res = m_Config.Resolution;
    const uint32 width = static_cast<uint32>(clamped.MaxGlobalX - clamped.MinGlobalX);
    const uint32 height = static_cast<uint32>(clamped.MaxGlobalZ - clamped.MinGlobalZ);

    const uint32 startX = PositiveMod(clamped.MinGlobalX, res);
    const uint32 startZ = PositiveMod(clamped.MinGlobalZ, res);

    struct Span
    {
        uint32 Min = 0u;
        uint32 Max = 0u;
    };

    std::array<Span, 2> xSpans{};
    uint32 xCount = 0u;
    if (startX + width <= res)
    {
        xSpans[xCount++] = Span{ startX, startX + width };
    }
    else
    {
        xSpans[xCount++] = Span{ startX, res };
        xSpans[xCount++] = Span{ 0u, startX + width - res };
    }

    std::array<Span, 2> zSpans{};
    uint32 zCount = 0u;
    if (startZ + height <= res)
    {
        zSpans[zCount++] = Span{ startZ, startZ + height };
    }
    else
    {
        zSpans[zCount++] = Span{ startZ, res };
        zSpans[zCount++] = Span{ 0u, startZ + height - res };
    }

    uint32 rectCount = 0u;
    for (uint32 zi = 0u; zi < zCount; ++zi)
    {
        for (uint32 xi = 0u; xi < xCount; ++xi)
        {
            outRects[rectCount++] = GroundDeformationUploadRect{
                xSpans[xi].Min,
                zSpans[zi].Min,
                xSpans[xi].Max,
                zSpans[zi].Max
            };
        }
    }

    return rectCount;
}

float32 GroundDeformationBuffer::GetWorldExtent() const
{
    return m_Config.TexelSize * static_cast<float32>(m_Config.Resolution);
}

} // namespace GameEngine::TerrainECS
