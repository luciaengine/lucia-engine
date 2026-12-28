// SPDX-License-Identifier: MIT

#include "Rendering/Temporal/TemporalChangeMaskTracker.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Rendering
{
namespace
{

bool IsFinitePosition(const Mathematics::WorldPosition& position) noexcept
{
    return std::isfinite(position.X) && std::isfinite(position.Y) && std::isfinite(position.Z);
}

bool IsFiniteBasis(const Mathematics::Matrix3x3& basis) noexcept
{
    const auto& m = basis.GetGLM();
    for (int col = 0; col < 3; ++col)
    {
        for (int row = 0; row < 3; ++row)
        {
            if (!std::isfinite(m[col][row]))
                return false;
        }
    }
    return true;
}

float32 ComputeMaxBasisDelta(const Mathematics::Matrix3x3& a, const Mathematics::Matrix3x3& b) noexcept
{
    const auto& ma = a.GetGLM();
    const auto& mb = b.GetGLM();
    float32 maxDelta = 0.0f;
    for (int col = 0; col < 3; ++col)
    {
        for (int row = 0; row < 3; ++row)
            maxDelta = std::max(maxDelta, std::abs(ma[col][row] - mb[col][row]));
    }
    return maxDelta;
}

TemporalChangeMaskTrackerConfig SanitizeConfig(const TemporalChangeMaskTrackerConfig& raw) noexcept
{
    TemporalChangeMaskTrackerConfig cfg = raw;
    if (!std::isfinite(cfg.PositionEpsilon) || cfg.PositionEpsilon < 0.0f)
        cfg.PositionEpsilon = 1.0e-4f;
    if (!std::isfinite(cfg.BasisEpsilon) || cfg.BasisEpsilon < 0.0f)
        cfg.BasisEpsilon = 1.0e-4f;
    if (!std::isfinite(cfg.DisocclusionDistance) || cfg.DisocclusionDistance < 0.0f)
        cfg.DisocclusionDistance = 0.25f;
    cfg.StaleEntityFrameLimit = std::max(1u, cfg.StaleEntityFrameLimit);
    return cfg;
}

} // namespace

TemporalChangeMaskTracker::TemporalChangeMaskTracker(const TemporalChangeMaskTrackerConfig& config)
    : m_Config(SanitizeConfig(config))
{
}

void TemporalChangeMaskTracker::SetConfig(const TemporalChangeMaskTrackerConfig& config)
{
    m_Config = SanitizeConfig(config);
}

void TemporalChangeMaskTracker::BeginFrame()
{
    m_ChangedEntities.clear();

    if (m_FrameIndex > 0u)
    {
        const uint64 completedFrame = m_FrameIndex;
        for (auto it = m_Entries.begin(); it != m_Entries.end();)
        {
            if (it->second.LastSeenFrame < completedFrame)
            {
                const uint64 missedFrames = completedFrame - it->second.LastSeenFrame;
                if (missedFrames == 1u)
                {
                    m_ChangedEntities.push_back(TemporalEntityChange{
                        .EntityId = it->first,
                        .PositionDelta = 0.0f,
                        .BasisDelta = 0.0f,
                        .Flags = TemporalInvalidationFlags::RemovedEntity,
                    });
                }

                if (missedFrames >= static_cast<uint64>(m_Config.StaleEntityFrameLimit))
                {
                    it = m_Entries.erase(it);
                    continue;
                }
            }
            ++it;
        }
    }

    ++m_FrameIndex;
}

TemporalInvalidationFlags TemporalChangeMaskTracker::UpdateEntity(
    uint64 entityId,
    const Mathematics::WorldPosition& position,
    const Mathematics::Matrix3x3& basis)
{
    if (m_FrameIndex == 0u)
        BeginFrame();

    const bool poseFinite = IsFinitePosition(position) && IsFiniteBasis(basis);
    auto [it, inserted] = m_Entries.emplace(entityId, TrackedEntry{});
    if (inserted)
    {
        if (poseFinite)
        {
            it->second.LastTransform.Position = position;
            it->second.LastTransform.Basis = basis;
        }
        it->second.LastSeenFrame = m_FrameIndex;

        const TemporalInvalidationFlags flags = poseFinite
            ? TemporalInvalidationFlags::NewEntity
            : (TemporalInvalidationFlags::NewEntity | TemporalInvalidationFlags::Disoccluded);
        m_ChangedEntities.push_back(TemporalEntityChange{
            .EntityId = entityId,
            .PositionDelta = 0.0f,
            .BasisDelta = 0.0f,
            .Flags = flags,
        });
        return flags;
    }

    if (!poseFinite)
    {
        it->second.LastSeenFrame = m_FrameIndex;
        const TemporalInvalidationFlags flags =
            TemporalInvalidationFlags::TransformChanged | TemporalInvalidationFlags::Disoccluded;
        m_ChangedEntities.push_back(TemporalEntityChange{
            .EntityId = entityId,
            .PositionDelta = 0.0f,
            .BasisDelta = 0.0f,
            .Flags = flags,
        });
        return flags;
    }

    const Mathematics::Vector3 delta = position - it->second.LastTransform.Position;
    const float32 positionDelta = delta.Length();
    const float32 basisDelta = ComputeMaxBasisDelta(basis, it->second.LastTransform.Basis);

    TemporalInvalidationFlags flags = TemporalInvalidationFlags::None;
    if (positionDelta > m_Config.PositionEpsilon || basisDelta > m_Config.BasisEpsilon)
        flags |= TemporalInvalidationFlags::TransformChanged;
    if (positionDelta >= m_Config.DisocclusionDistance)
        flags |= TemporalInvalidationFlags::Disoccluded;

    it->second.LastTransform.Position = position;
    it->second.LastTransform.Basis = basis;
    it->second.LastSeenFrame = m_FrameIndex;

    if (flags != TemporalInvalidationFlags::None)
    {
        m_ChangedEntities.push_back(TemporalEntityChange{
            .EntityId = entityId,
            .PositionDelta = positionDelta,
            .BasisDelta = basisDelta,
            .Flags = flags,
        });
    }

    return flags;
}

TemporalInvalidationFlags TemporalChangeMaskTracker::UpdateEntity(
    uint64 entityId,
    const TemporalTransformSnapshot& transform)
{
    return UpdateEntity(entityId, transform.Position, transform.Basis);
}

void TemporalChangeMaskTracker::Reset()
{
    m_Entries.clear();
    m_ChangedEntities.clear();
    m_FrameIndex = 0u;
}

TemporalMaskSummary TemporalChangeMaskTracker::ComputeMaskSummary() const
{
    TemporalMaskSummary summary{};
    summary.FrameIndex = m_FrameIndex;
    summary.TrackedEntityCount = static_cast<uint32>(m_Entries.size());
    summary.ChangedEntityCount = static_cast<uint32>(m_ChangedEntities.size());

    for (const TemporalEntityChange& change : m_ChangedEntities)
    {
        if (HasFlag(change.Flags, TemporalInvalidationFlags::NewEntity))
            ++summary.NewEntityCount;
        if (HasFlag(change.Flags, TemporalInvalidationFlags::Disoccluded))
            ++summary.DisoccludedEntityCount;
        if (HasFlag(change.Flags, TemporalInvalidationFlags::RemovedEntity))
            ++summary.RemovedEntityCount;
        summary.MaxPositionDelta = std::max(summary.MaxPositionDelta, change.PositionDelta);
    }

    summary.RequiresHistoryReset = summary.DisoccludedEntityCount > 0u;
    return summary;
}

float32 TemporalChangeMaskTracker::EvaluateMaskHint(TemporalInvalidationFlags flags) noexcept
{
    if (HasFlag(flags, TemporalInvalidationFlags::Disoccluded) ||
        HasFlag(flags, TemporalInvalidationFlags::NewEntity) ||
        HasFlag(flags, TemporalInvalidationFlags::RemovedEntity))
    {
        return 1.0f;
    }
    if (HasFlag(flags, TemporalInvalidationFlags::TransformChanged))
        return 0.5f;
    return 0.0f;
}

} // namespace GameEngine::Rendering
