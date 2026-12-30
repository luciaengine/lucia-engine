#include "Engine/Weather/SnowPowderSim.h"

// Adapted from dxu/wobble-fx (snow/docs/powder/{flow,cloud,grid}.mjs, MIT License,
// Copyright (c) 2026 dxu). See THIRD_PARTY_NOTICES.md.

#include "Mathematics/Geometry.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine
{
namespace
{

using Mathematics::Vector3;

constexpr float32 kDustWeight = 0.9f;
constexpr float32 kDustFallSpeed = 0.16f;
constexpr float32 kAirDrag = 0.35f;
constexpr float32 kDustThinRate = 0.38f;
constexpr float32 kExtinctionPerMeter = 9.0f;
constexpr float32 kIdleTimeoutSeconds = 7.0f;
constexpr size_t kMaxImpulsesPerStep = 12u;

uint8 ToUnorm8(float32 v)
{
    return static_cast<uint8>(std::lround(Math::Clamp01(v) * 255.0f));
}

float32 InwardFade(float32 gx, float32 gy, float32 gz, float32 cellSize)
{
    const float32 dx = std::min(gx, static_cast<float32>(SnowPowderSim::kWidth) - gx) * cellSize;
    const float32 dz = std::min(gz, static_cast<float32>(SnowPowderSim::kDepth) - gz) * cellSize;
    const float32 dyTop = (static_cast<float32>(SnowPowderSim::kHeight) - gy) * cellSize;
    return Math::SmoothStep(0.0f, 0.4f, std::min(dx, dz)) * Math::SmoothStep(0.0f, 0.4f, dyTop);
}

} // namespace

SnowPowderSim::SnowPowderSim(float32 cellSizeMeters)
    : m_CellSize(cellSizeMeters > 0.05f ? cellSizeMeters : kDefaultCellSize)
{
    const Vector3 size = GetSize();
    m_Corner = {-0.5f * size.x, -0.5f, -0.5f * size.z};
}

void SnowPowderSim::Clear()
{
    m_PendingImpulses.clear();
    if (!m_Velocity.empty())
        m_Velocity.assign(kCellCount, Vector3{});
    if (!m_Density.empty())
        m_Density.assign(kCellCount, 0.0f);
    if (!m_PackedRgba8.empty())
        m_PackedRgba8.assign(kCellCount * 4u, 0u);
    m_QuietSeconds = 100.0f;
    m_AgeSeconds = 0.0f;
    if (m_Busy)
    {
        m_Busy = false;
        ++m_Revision;
    }
}

void SnowPowderSim::Push(const Vector3& worldPosition, float32 radiusMeters,
                         const Vector3& velocity, float32 outwardSpeed, float32 amount)
{
    if (radiusMeters <= 0.01f || amount <= 0.001f)
        return;
    m_PendingImpulses.push_back({worldPosition, std::max(radiusMeters, 0.15f), velocity, outwardSpeed, amount});
    m_QuietSeconds = 0.0f;
    m_Busy = true;
}

void SnowPowderSim::CenterAround(const Vector3& focusWorld, float32 groundY)
{
    const Vector3 size = GetSize();
    if (!m_Busy)
    {
        m_Corner.x = std::round((focusWorld.x - 0.5f * size.x) / m_CellSize) * m_CellSize;
        m_Corner.y = std::round((groundY - 0.5f) / m_CellSize) * m_CellSize;
        m_Corner.z = std::round((focusWorld.z - 0.5f * size.z) / m_CellSize) * m_CellSize;
        return;
    }

    const float32 maxDriftXZ = 0.5f * size.x - 1.1f;
    const float32 maxDriftY = 0.6f;
    const float32 offX = focusWorld.x - (m_Corner.x + 0.5f * size.x);
    const float32 offY = groundY - (m_Corner.y + 0.5f);
    const float32 offZ = focusWorld.z - (m_Corner.z + 0.5f * size.z);
    const int32 shiftX = std::abs(offX) > maxDriftXZ
                             ? static_cast<int32>(std::round((offX - (offX >= 0.0f ? maxDriftXZ : -maxDriftXZ)) / m_CellSize))
                             : 0;
    const int32 shiftY = std::abs(offY) > maxDriftY
                             ? static_cast<int32>(std::round((offY - (offY >= 0.0f ? maxDriftY : -maxDriftY)) / m_CellSize))
                             : 0;
    const int32 shiftZ = std::abs(offZ) > maxDriftXZ
                             ? static_cast<int32>(std::round((offZ - (offZ >= 0.0f ? maxDriftXZ : -maxDriftXZ)) / m_CellSize))
                             : 0;
    if (shiftX == 0 && shiftY == 0 && shiftZ == 0)
        return;

    EnsureAllocated();
    m_ScratchVelocity.assign(kCellCount, Vector3{});
    m_ScratchDensity.assign(kCellCount, 0.0f);
    for (uint32 z = 0u; z < kDepth; ++z)
    {
        const int32 srcZ = static_cast<int32>(z) + shiftZ;
        if (srcZ < 0 || srcZ >= static_cast<int32>(kDepth))
            continue;
        for (uint32 y = 0u; y < kHeight; ++y)
        {
            const int32 srcY = static_cast<int32>(y) + shiftY;
            if (srcY < 0 || srcY >= static_cast<int32>(kHeight))
                continue;
            for (uint32 x = 0u; x < kWidth; ++x)
            {
                const int32 srcX = static_cast<int32>(x) + shiftX;
                if (srcX < 0 || srcX >= static_cast<int32>(kWidth))
                    continue;
                const size_t dstIdx = CellIndex(x, y, z);
                const size_t srcIdx = CellIndex(static_cast<uint32>(srcX), static_cast<uint32>(srcY),
                                                static_cast<uint32>(srcZ));
                m_ScratchVelocity[dstIdx] = m_Velocity[srcIdx];
                m_ScratchDensity[dstIdx] = m_Density[srcIdx];
            }
        }
    }
    m_Velocity.swap(m_ScratchVelocity);
    m_Density.swap(m_ScratchDensity);
    m_Corner.x += static_cast<float32>(shiftX) * m_CellSize;
    m_Corner.y += static_cast<float32>(shiftY) * m_CellSize;
    m_Corner.z += static_cast<float32>(shiftZ) * m_CellSize;
    ++m_Revision;
}

void SnowPowderSim::Step(float32 deltaSeconds, const Vector3& windVelocity,
                         const Vector3& toSunDirection, float32 groundY, bool allowWindPickup)
{
    const float32 dt = std::clamp(deltaSeconds, 0.0f, 0.05f);
    const float32 windSpeed = std::hypot(windVelocity.x, windVelocity.z);
    const bool windy = allowWindPickup && windSpeed > 2.2f;
    if (!m_PendingImpulses.empty() || windy)
    {
        m_QuietSeconds = 0.0f;
        m_Busy = true;
    }
    if (!m_Busy || dt <= 0.0f)
        return;

    EnsureAllocated();
    m_QuietSeconds += dt;
    m_AgeSeconds += dt;

    if (m_PendingImpulses.size() > kMaxImpulsesPerStep)
    {
        std::partial_sort(m_PendingImpulses.begin(), m_PendingImpulses.begin() + kMaxImpulsesPerStep,
                          m_PendingImpulses.end(),
                          [](const Impulse& a, const Impulse& b) { return a.Amount > b.Amount; });
        m_PendingImpulses.resize(kMaxImpulsesPerStep);
    }

    const float32 windRelax = 1.0f - std::exp(-dt * (0.4f + 0.25f * windSpeed));
    const float32 dragFactor = std::exp(-dt * kAirDrag);
    const float32 thinFactor = std::exp(-dt * kDustThinRate * (1.0f + 0.35f * windSpeed));
    const float32 invCell = 1.0f / m_CellSize;

    // Step 1: semi-Lagrangian velocity advection with heavy-dust drag, breeze relaxation, and impulses.
    for (uint32 z = 0u; z < kDepth; ++z)
    {
        for (uint32 y = 0u; y < kHeight; ++y)
        {
            for (uint32 x = 0u; x < kWidth; ++x)
            {
                const size_t idx = CellIndex(x, y, z);
                const float32 gx = static_cast<float32>(x) + 0.5f;
                const float32 gy = static_cast<float32>(y) + 0.5f;
                const float32 gz = static_cast<float32>(z) + 0.5f;
                const Vector3 curVel = m_Velocity[idx];
                Vector3 v = SampleVelocityClamped(gx - curVel.x * dt * invCell,
                                                  gy - curVel.y * dt * invCell,
                                                  gz - curVel.z * dt * invCell);
                const float32 density = m_Density[idx];
                v.y -= dt * kDustWeight * std::min(2.0f, density);
                v.x += (windVelocity.x * 0.8f - v.x) * windRelax;
                v.z += (windVelocity.z * 0.8f - v.z) * windRelax;

                // Lightweight local swirl kick to preserve rolling billow silhouettes.
                const uint32 xp = std::min(x + 1u, kWidth - 1u);
                const uint32 xm = x > 0u ? x - 1u : 0u;
                const uint32 zp = std::min(z + 1u, kDepth - 1u);
                const uint32 zm = z > 0u ? z - 1u : 0u;
                const float32 dDx = m_Density[CellIndex(xp, y, z)] - m_Density[CellIndex(xm, y, z)];
                const float32 dDz = m_Density[CellIndex(x, y, zp)] - m_Density[CellIndex(x, y, zm)];
                v.x += dDz * 0.65f * dt;
                v.z -= dDx * 0.65f * dt;

                const Vector3 worldPos{m_Corner.x + gx * m_CellSize,
                                       m_Corner.y + gy * m_CellSize,
                                       m_Corner.z + gz * m_CellSize};
                for (const Impulse& imp : m_PendingImpulses)
                {
                    const Vector3 away = worldPos - imp.Position;
                    const float32 dist = away.Length();
                    const float32 r = dist / imp.Radius;
                    if (r < 1.6f)
                    {
                        const float32 blend = std::exp(-r * r * 2.2f) * 0.92f;
                        const Vector3 dir = dist > 1e-4f ? away * (1.0f / dist) : Vector3{0.0f, 1.0f, 0.0f};
                        const Vector3 target = imp.Velocity + dir * imp.OutwardSpeed;
                        v = Mathematics::Lerp(v, target, blend);
                    }
                }
                const float32 fade = Math::Lerp(0.90f, 1.0f, InwardFade(gx, gy, gz, m_CellSize));
                v = v * (dragFactor * fade);
                if (worldPos.y <= groundY)
                    v = {};
                m_ScratchVelocity[idx] = v;
            }
        }
    }
    m_Velocity.swap(m_ScratchVelocity);

    // Step 2: semi-Lagrangian dust advection with settling, impulse emission, wind entrainment, and decay.
    float32 peakDensity = 0.0f;
    for (uint32 z = 0u; z < kDepth; ++z)
    {
        for (uint32 y = 0u; y < kHeight; ++y)
        {
            for (uint32 x = 0u; x < kWidth; ++x)
            {
                const size_t idx = CellIndex(x, y, z);
                const float32 gx = static_cast<float32>(x) + 0.5f;
                const float32 gy = static_cast<float32>(y) + 0.5f;
                const float32 gz = static_cast<float32>(z) + 0.5f;
                const Vector3 v = m_Velocity[idx];
                float32 here = SampleDensityClamped(gx - v.x * dt * invCell,
                                                      gy - (v.y - kDustFallSpeed) * dt * invCell,
                                                      gz - v.z * dt * invCell);
                const Vector3 worldPos{m_Corner.x + gx * m_CellSize,
                                       m_Corner.y + gy * m_CellSize,
                                       m_Corner.z + gz * m_CellSize};
                for (const Impulse& imp : m_PendingImpulses)
                {
                    const float32 r = (worldPos - imp.Position).Length() / imp.Radius;
                    if (r < 2.2f)
                        here += imp.Amount * std::exp(-r * r * 2.6f);
                }
                if (windy)
                {
                    const float32 above = worldPos.y - groundY;
                    const float32 low = 1.0f - Math::SmoothStep(0.0f, 0.25f + 0.03f * windSpeed, above);
                    if (above >= 0.0f && low > 0.0f)
                    {
                        const float32 phase = worldPos.x * 0.45f + worldPos.z * 0.72f - m_AgeSeconds * windSpeed * 0.35f;
                        const float32 ribbon = Math::SmoothStep(-0.15f, 0.85f, std::sin(phase) * std::cos(phase * 0.63f + 1.1f));
                        here += dt * low * ribbon * Math::SmoothStep(2.2f, 8.0f, windSpeed) * 0.85f * std::max(0.0f, 0.45f - here);
                    }
                }
                here = std::max(0.0f, here * thinFactor - dt * 0.012f);
                const float32 solidMask = worldPos.y <= groundY ? 0.0f : 1.0f;
                const float32 edgeMask = Math::Lerp(0.92f, 1.0f, InwardFade(gx, gy, gz, m_CellSize));
                here = std::min(kMaxDensity, here) * solidMask * edgeMask;
                m_ScratchDensity[idx] = here;
                peakDensity = std::max(peakDensity, here);
            }
        }
    }
    m_Density.swap(m_ScratchDensity);
    m_PendingImpulses.clear();

    if (peakDensity < 0.002f && (m_QuietSeconds >= kIdleTimeoutSeconds || !windy))
    {
        Clear();
        return;
    }

    // Step 3: precompute per-cell sun and sky transmittance into packed RGBA8 for cheap volumetric raymarching.
    const float32 sunLen = toSunDirection.Length();
    const Vector3 sunDir = sunLen > 1e-4f ? toSunDirection * (1.0f / sunLen) : Vector3{0.0f, 1.0f, 0.0f};
    const Vector3 upDir{0.0f, 1.0f, 0.0f};
    for (uint32 z = 0u; z < kDepth; ++z)
    {
        for (uint32 y = 0u; y < kHeight; ++y)
        {
            for (uint32 x = 0u; x < kWidth; ++x)
            {
                const size_t idx = CellIndex(x, y, z);
                const float32 density = m_Density[idx];
                const Vector3 cell{static_cast<float32>(x) + 0.5f,
                                   static_cast<float32>(y) + 0.5f,
                                   static_cast<float32>(z) + 0.5f};
                float32 sunTrans = 1.0f;
                float32 skyTrans = 1.0f;
                if (density > 0.002f)
                {
                    sunTrans = std::exp(-TraceOpticalDepth(cell, sunDir, 4.0f, 12u, 1.15f) * kExtinctionPerMeter * 1.05f);
                    skyTrans = std::exp(-TraceOpticalDepth(cell, upDir, 2.0f, 6u, 1.15f) * kExtinctionPerMeter * 0.16f);
                }
                const size_t base = idx * 4u;
                m_PackedRgba8[base + 0u] = ToUnorm8(density / kMaxDensity);
                m_PackedRgba8[base + 1u] = ToUnorm8(sunTrans);
                m_PackedRgba8[base + 2u] = ToUnorm8(skyTrans);
                m_PackedRgba8[base + 3u] = 255u;
            }
        }
    }
    ++m_Revision;
}

float32 SnowPowderSim::SampleDensity(float32 worldX, float32 worldY, float32 worldZ) const
{
    if (!m_Busy || m_Density.empty())
        return 0.0f;
    const float32 gx = (worldX - m_Corner.x) / m_CellSize;
    const float32 gy = (worldY - m_Corner.y) / m_CellSize;
    const float32 gz = (worldZ - m_Corner.z) / m_CellSize;
    if (gx < 0.0f || gy < 0.0f || gz < 0.0f ||
        gx >= static_cast<float32>(kWidth) ||
        gy >= static_cast<float32>(kHeight) ||
        gz >= static_cast<float32>(kDepth))
    {
        return 0.0f;
    }
    return SampleDensityClamped(gx, gy, gz);
}

void SnowPowderSim::EnsureAllocated()
{
    if (m_Density.size() == kCellCount)
        return;
    m_Velocity.assign(kCellCount, Vector3{});
    m_ScratchVelocity.assign(kCellCount, Vector3{});
    m_Density.assign(kCellCount, 0.0f);
    m_ScratchDensity.assign(kCellCount, 0.0f);
    m_PackedRgba8.assign(kCellCount * 4u, 0u);
}

Vector3 SnowPowderSim::SampleVelocityClamped(float32 gx, float32 gy, float32 gz) const
{
    const float32 cx = std::clamp(gx - 0.5f, 0.0f, static_cast<float32>(kWidth - 1u));
    const float32 cy = std::clamp(gy - 0.5f, 0.0f, static_cast<float32>(kHeight - 1u));
    const float32 cz = std::clamp(gz - 0.5f, 0.0f, static_cast<float32>(kDepth - 1u));
    const uint32 x0 = static_cast<uint32>(std::floor(cx));
    const uint32 y0 = static_cast<uint32>(std::floor(cy));
    const uint32 z0 = static_cast<uint32>(std::floor(cz));
    const uint32 x1 = std::min(x0 + 1u, kWidth - 1u);
    const uint32 y1 = std::min(y0 + 1u, kHeight - 1u);
    const uint32 z1 = std::min(z0 + 1u, kDepth - 1u);
    const float32 tx = cx - static_cast<float32>(x0);
    const float32 ty = cy - static_cast<float32>(y0);
    const float32 tz = cz - static_cast<float32>(z0);

    auto lerpV = [](const Vector3& a, const Vector3& b, float32 t) { return a + (b - a) * t; };
    const Vector3 v000 = m_Velocity[CellIndex(x0, y0, z0)];
    const Vector3 v100 = m_Velocity[CellIndex(x1, y0, z0)];
    const Vector3 v010 = m_Velocity[CellIndex(x0, y1, z0)];
    const Vector3 v110 = m_Velocity[CellIndex(x1, y1, z0)];
    const Vector3 v001 = m_Velocity[CellIndex(x0, y0, z1)];
    const Vector3 v101 = m_Velocity[CellIndex(x1, y0, z1)];
    const Vector3 v011 = m_Velocity[CellIndex(x0, y1, z1)];
    const Vector3 v111 = m_Velocity[CellIndex(x1, y1, z1)];

    const Vector3 c00 = lerpV(v000, v100, tx);
    const Vector3 c10 = lerpV(v010, v110, tx);
    const Vector3 c01 = lerpV(v001, v101, tx);
    const Vector3 c11 = lerpV(v011, v111, tx);
    return lerpV(lerpV(c00, c10, ty), lerpV(c01, c11, ty), tz);
}

float32 SnowPowderSim::SampleDensityClamped(float32 gx, float32 gy, float32 gz) const
{
    const float32 cx = std::clamp(gx - 0.5f, 0.0f, static_cast<float32>(kWidth - 1u));
    const float32 cy = std::clamp(gy - 0.5f, 0.0f, static_cast<float32>(kHeight - 1u));
    const float32 cz = std::clamp(gz - 0.5f, 0.0f, static_cast<float32>(kDepth - 1u));
    const uint32 x0 = static_cast<uint32>(std::floor(cx));
    const uint32 y0 = static_cast<uint32>(std::floor(cy));
    const uint32 z0 = static_cast<uint32>(std::floor(cz));
    const uint32 x1 = std::min(x0 + 1u, kWidth - 1u);
    const uint32 y1 = std::min(y0 + 1u, kHeight - 1u);
    const uint32 z1 = std::min(z0 + 1u, kDepth - 1u);
    const float32 tx = cx - static_cast<float32>(x0);
    const float32 ty = cy - static_cast<float32>(y0);
    const float32 tz = cz - static_cast<float32>(z0);

    const float32 c00 = Math::Lerp(m_Density[CellIndex(x0, y0, z0)], m_Density[CellIndex(x1, y0, z0)], tx);
    const float32 c10 = Math::Lerp(m_Density[CellIndex(x0, y1, z0)], m_Density[CellIndex(x1, y1, z0)], tx);
    const float32 c01 = Math::Lerp(m_Density[CellIndex(x0, y0, z1)], m_Density[CellIndex(x1, y0, z1)], tx);
    const float32 c11 = Math::Lerp(m_Density[CellIndex(x0, y1, z1)], m_Density[CellIndex(x1, y1, z1)], tx);
    return Math::Lerp(Math::Lerp(c00, c10, ty), Math::Lerp(c01, c11, ty), tz);
}

float32 SnowPowderSim::TraceOpticalDepth(const Vector3& startCell, const Vector3& dir,
                                         float32 maxMeters, uint32 maxSteps, float32 strideGrowth) const
{
    float32 sum = 0.0f;
    float32 stride = m_CellSize * 1.15f;
    float32 t = stride * 0.7f;
    const float32 invCell = 1.0f / m_CellSize;
    for (uint32 i = 0u; i < maxSteps && t < maxMeters; ++i)
    {
        const Vector3 p = startCell + dir * (t * invCell);
        if (p.x <= 0.0f || p.y <= 0.0f || p.z <= 0.0f ||
            p.x >= static_cast<float32>(kWidth) ||
            p.y >= static_cast<float32>(kHeight) ||
            p.z >= static_cast<float32>(kDepth))
        {
            break;
        }
        sum += SampleDensityClamped(p.x, p.y, p.z) * stride;
        t += stride;
        stride *= strideGrowth;
    }
    return sum;
}

} // namespace GameEngine::Engine
