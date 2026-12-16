#include "Physics/GranularSimulation.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace GameEngine::Physics
{
namespace
{
uint64 PackCellCoord(int32 x, int32 y, int32 z)
{
    constexpr int64_t kBias = 1LL << 20;
    const uint64 ux = static_cast<uint64>(static_cast<int64_t>(x) + kBias) & 0x1FFFFFULL;
    const uint64 uy = static_cast<uint64>(static_cast<int64_t>(y) + kBias) & 0x1FFFFFULL;
    const uint64 uz = static_cast<uint64>(static_cast<int64_t>(z) + kBias) & 0x1FFFFFULL;
    return (ux << 42u) | (uy << 21u) | uz;
}
} // namespace

void GranularSystem::Initialize(const GranularSettings& settings)
{
    m_Settings = settings;
    m_Settings.grainRadius = std::max(m_Settings.grainRadius, 1.0e-3f);
    m_Settings.friction = Math::Clamp01(m_Settings.friction);
    m_Settings.restitution = Math::Clamp01(m_Settings.restitution);
    m_Settings.damping = Math::Clamp01(m_Settings.damping);
    m_Settings.substeps = std::max(m_Settings.substeps, 1u);
    Clear();
}

void GranularSystem::Clear()
{
    m_Positions.clear();
    m_PrevPositions.clear();
    m_Velocities.clear();
    m_EmitAccumulator = 0.0f;
    m_EmitCounter = 0;
}

bool GranularSystem::AddGrain(const Vector3& position, const Vector3& velocity)
{
    if (m_Positions.size() >= m_Settings.maxGrains)
        return false;
    m_Positions.push_back(position);
    m_PrevPositions.push_back(position);
    m_Velocities.push_back(velocity);
    return true;
}

uint32 GranularSystem::EmitFromChute(const GranularChuteEmitter& emitter, float32 deltaTime)
{
    if (!(deltaTime > 0.0f) || !(emitter.emitRatePerSecond > 0.0f))
        return 0u;

    m_EmitAccumulator += emitter.emitRatePerSecond * deltaTime;
    const uint32 toEmit = static_cast<uint32>(m_EmitAccumulator);
    m_EmitAccumulator -= static_cast<float32>(toEmit);

    const Vector3 dir = emitter.direction.NormalizeOr(Vector3{0.0f, -1.0f, 0.0f});
    const Vector3 ref = std::abs(dir.y) < 0.99f ? Vector3{0.0f, 1.0f, 0.0f} : Vector3{1.0f, 0.0f, 0.0f};
    const Vector3 t0 = Vector3::Cross(ref, dir).NormalizeOr(Vector3{1.0f, 0.0f, 0.0f});
    const Vector3 t1 = Vector3::Cross(dir, t0).NormalizeOr(Vector3{0.0f, 0.0f, 1.0f});

    uint32 spawned = 0;
    for (uint32 i = 0; i < toEmit; ++i)
    {
        // Golden-angle spiral inside nozzle disc for deterministic even dispersion.
        const uint32 idx = m_EmitCounter++;
        const float32 angle = static_cast<float32>(idx) * 2.39996323f;
        const float32 radialFrac = std::sqrt(static_cast<float32>((idx % 17u) + 1u) / 18.0f);
        const float32 r = emitter.nozzleRadius * radialFrac;
        const Vector3 offset = t0 * (std::cos(angle) * r) + t1 * (std::sin(angle) * r);
        if (!AddGrain(emitter.origin + offset, dir * emitter.speed))
            break;
        ++spawned;
    }
    return spawned;
}

void GranularSystem::Step(float32 deltaTime,
                          const Vector3& gravity,
                          std::span<const GranularPlaneCollider> planes,
                          std::span<const GranularBoxCollider> boxes)
{
    if (!(deltaTime > 0.0f) || m_Positions.empty())
        return;

    const float32 sdt = deltaTime / static_cast<float32>(m_Settings.substeps);
    const float32 damp = std::max(0.0f, 1.0f - m_Settings.damping);

    for (uint32 step = 0; step < m_Settings.substeps; ++step)
    {
        for (size_t i = 0; i < m_Positions.size(); ++i)
        {
            m_PrevPositions[i] = m_Positions[i];
            m_Velocities[i] = (m_Velocities[i] + gravity * sdt) * damp;
            m_Positions[i] = m_Positions[i] + m_Velocities[i] * sdt;
        }

        ResolveGrainCollisions(sdt);
        ResolvePlaneColliders(planes);
        ResolveBoxColliders(boxes);

        const float32 invSdt = 1.0f / std::max(sdt, 1.0e-6f);
        for (size_t i = 0; i < m_Positions.size(); ++i)
            m_Velocities[i] = (m_Positions[i] - m_PrevPositions[i]) * invSdt;
    }
}

void GranularSystem::ResolveGrainCollisions(float32 /*substepDt*/)
{
    const float32 diameter = 2.0f * m_Settings.grainRadius;
    const float32 diameterSq = diameter * diameter;
    const float32 invCell = 1.0f / diameter;

    struct CellEntry
    {
        uint64 key;
        uint32 index;
    };
    std::vector<CellEntry> grid;
    grid.reserve(m_Positions.size());
    for (uint32 i = 0; i < m_Positions.size(); ++i)
    {
        const Vector3& p = m_Positions[i];
        grid.push_back({PackCellCoord(static_cast<int32>(std::floor(p.x * invCell)),
                                      static_cast<int32>(std::floor(p.y * invCell)),
                                      static_cast<int32>(std::floor(p.z * invCell))),
                        i});
    }
    std::sort(grid.begin(), grid.end(), [](const CellEntry& a, const CellEntry& b)
    {
        return (a.key != b.key) ? (a.key < b.key) : (a.index < b.index);
    });

    for (uint32 i = 0; i < m_Positions.size(); ++i)
    {
        const Vector3& pi = m_Positions[i];
        const int32 cx = static_cast<int32>(std::floor(pi.x * invCell));
        const int32 cy = static_cast<int32>(std::floor(pi.y * invCell));
        const int32 cz = static_cast<int32>(std::floor(pi.z * invCell));

        for (int32 dz = -1; dz <= 1; ++dz)
        {
            for (int32 dy = -1; dy <= 1; ++dy)
            {
                for (int32 dx = -1; dx <= 1; ++dx)
                {
                    const uint64 key = PackCellCoord(cx + dx, cy + dy, cz + dz);
                    auto it = std::lower_bound(grid.begin(), grid.end(), key,
                                               [](const CellEntry& entry, uint64 k) { return entry.key < k; });
                    for (; it != grid.end() && it->key == key; ++it)
                    {
                        const uint32 j = it->index;
                        if (j <= i)
                            continue;
                        const Vector3 delta = m_Positions[j] - m_Positions[i];
                        const float32 distSq = delta.LengthSquared();
                        if (distSq >= diameterSq)
                            continue;

                        const float32 dist = std::sqrt(distSq);
                        const Vector3 n = dist > 1.0e-6f ? (delta * (1.0f / dist)) : Vector3{0.0f, 1.0f, 0.0f};
                        const float32 pen = diameter - dist;

                        // Symmetric position projection.
                        m_Positions[i] = m_Positions[i] - n * (0.5f * pen);
                        m_Positions[j] = m_Positions[j] + n * (0.5f * pen);

                        // Tangential friction damping via previous-position shift.
                        const Vector3 relDisp = (m_Positions[j] - m_PrevPositions[j]) - (m_Positions[i] - m_PrevPositions[i]);
                        const Vector3 tang = relDisp - n * Vector3::Dot(relDisp, n);
                        const float32 tangLen = tang.Length();
                        if (tangLen > 1.0e-6f)
                        {
                            const float32 maxSlip = std::min(tangLen, pen * m_Settings.friction);
                            const Vector3 fric = tang * (0.5f * maxSlip / tangLen);
                            m_Positions[i] = m_Positions[i] + fric;
                            m_Positions[j] = m_Positions[j] - fric;
                        }
                    }
                }
            }
        }
    }
}

void GranularSystem::ResolvePlaneColliders(std::span<const GranularPlaneCollider> planes)
{
    const float32 r = m_Settings.grainRadius;
    for (const GranularPlaneCollider& pl : planes)
    {
        const Vector3 n = pl.normal.NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
        for (size_t i = 0; i < m_Positions.size(); ++i)
        {
            const float32 signedDist = Vector3::Dot(m_Positions[i], n) - pl.distance;
            if (signedDist < r)
            {
                const float32 pen = r - signedDist;
                m_Positions[i] = m_Positions[i] + n * pen;

                const Vector3 disp = m_Positions[i] - m_PrevPositions[i];
                const Vector3 tang = disp - n * Vector3::Dot(disp, n);
                const float32 tangLen = tang.Length();
                if (tangLen > 1.0e-6f)
                {
                    const float32 frictionCorr = std::min(tangLen, pen * m_Settings.friction);
                    m_Positions[i] = m_Positions[i] - tang * (frictionCorr / tangLen);
                }
            }
        }
    }
}

void GranularSystem::ResolveBoxColliders(std::span<const GranularBoxCollider> boxes)
{
    const float32 r = m_Settings.grainRadius;
    for (const GranularBoxCollider& b : boxes)
    {
        for (size_t i = 0; i < m_Positions.size(); ++i)
        {
            const Vector3 rel = m_Positions[i] - b.center;
            const Vector3 clamped{
                std::clamp(rel.x, -b.halfExtents.x, b.halfExtents.x),
                std::clamp(rel.y, -b.halfExtents.y, b.halfExtents.y),
                std::clamp(rel.z, -b.halfExtents.z, b.halfExtents.z)};
            const Vector3 diff = rel - clamped;
            const float32 distSq = diff.LengthSquared();
            if (distSq < r * r)
            {
                Vector3 n{0.0f, 1.0f, 0.0f};
                float32 pen = r;
                if (distSq > 1.0e-8f)
                {
                    const float32 dist = std::sqrt(distSq);
                    n = diff * (1.0f / dist);
                    pen = r - dist;
                }
                else
                {
                    // Inside box: push out along nearest face.
                    const float32 dx = b.halfExtents.x - std::abs(rel.x);
                    const float32 dy = b.halfExtents.y - std::abs(rel.y);
                    const float32 dz = b.halfExtents.z - std::abs(rel.z);
                    if (dx <= dy && dx <= dz)
                    {
                        n = Vector3{rel.x >= 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f};
                        pen = dx + r;
                    }
                    else if (dy <= dz)
                    {
                        n = Vector3{0.0f, rel.y >= 0.0f ? 1.0f : -1.0f, 0.0f};
                        pen = dy + r;
                    }
                    else
                    {
                        n = Vector3{0.0f, 0.0f, rel.z >= 0.0f ? 1.0f : -1.0f};
                        pen = dz + r;
                    }
                }
                m_Positions[i] = m_Positions[i] + n * pen;
            }
        }
    }
}

} // namespace GameEngine::Physics
