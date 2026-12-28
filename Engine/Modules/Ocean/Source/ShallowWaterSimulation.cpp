// Provenance: Adapted from dxu/water-shader-lab (docs/waves.js,
// commit bf1067cab3e03102cfd21e085b76300ed6147f71) under the MIT License
// (Copyright (c) 2026 dxu).

#include "Ocean/ShallowWaterSimulation.h"
#include "RainDisplacement.h"

#include "JobSystem/ParallelAlgorithms.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/HalfFloat.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Ocean
{
namespace
{
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kQuiescenceEpsilon = 1.0e-5f;

float Fade01(float t)
{
    t = Math::Clamp01(t);
    return t * t * (3.0f - 2.0f * t);
}

float Bell(float x)
{
    return std::exp(-x * x);
}

} // namespace

float ShallowWaterSimulation::LimitedHeight(float h)
{
    return h / (1.0f + std::abs(h) * 2.8f);
}

bool ShallowWaterSimulation::Configure(const ShallowWaterSimDesc& desc)
{
    m_Desc = desc;
    m_Desc.HalfExtents.x = std::max(0.5f, std::abs(desc.HalfExtents.x));
    m_Desc.HalfExtents.y = std::max(0.5f, std::abs(desc.HalfExtents.y));
    m_Desc.Resolution = std::clamp(desc.Resolution, kShallowWaterMinResolution, kShallowWaterMaxResolution);
    m_Desc.WaveSpeed = std::clamp(desc.WaveSpeed, 0.2f, 4.0f);
    m_Desc.SwellAmplitude = std::clamp(desc.SwellAmplitude, 0.0f, 3.0f);
    m_Desc.FoamDecay = std::clamp(desc.FoamDecay, 0.8f, 0.995f);

    m_Stride = m_Desc.Resolution;
    m_Segments = m_Stride - 1u;
    m_Half = 0.5f * static_cast<float>(m_Segments);
    m_SpacingX = (2.0f * m_Desc.HalfExtents.x) / static_cast<float>(m_Segments);
    m_SpacingZ = (2.0f * m_Desc.HalfExtents.y) / static_cast<float>(m_Segments);

    const float minSpacing = std::max(1.0e-4f, std::min(m_SpacingX, m_SpacingZ));
    const float ratio = (m_Desc.WaveSpeed * kSubstepSeconds) / minSpacing;
    m_K = std::min(ratio * ratio, kMaxK);

    const size_t cells = static_cast<size_t>(m_Stride) * static_cast<size_t>(m_Stride);
    m_Now.assign(cells, 0.0f);
    m_Last.assign(cells, 0.0f);
    m_Crest.assign(cells, 0.0f);
    m_Foam.assign(cells, 0.0f);
    m_Retention.assign(cells, 0.0f);
    m_TickKicks.assign(cells, 0.0f);
    m_TickDropDeltas.assign(cells, 0.0f);
    m_TickDirty.Reset();
    m_PendingGpuTicks.clear();
    m_GpuStateResetNeeded = true;
    m_Impacts.clear();
    m_Time = 0.0f;
    m_Accumulator = 0.0f;
    m_PeakEnergy = 0.0f;
    m_PeakFoam = 0.0f;
    m_Quiescent = true;
    m_HasCrest = false;

    for (uint32_t j = 0u; j < m_Stride; ++j)
    {
        for (uint32_t i = 0u; i < m_Stride; ++i)
        {
            const uint32_t edge = std::min({i, j, m_Segments - i, m_Segments - j});
            float damp = 0.9925f * Fade01(static_cast<float>(edge) / 15.0f);
            if (m_Desc.Shape == Components::ShallowWaterShape::Ellipse)
            {
                const float nx = (static_cast<float>(i) - m_Half) / m_Half;
                const float nz = (static_cast<float>(j) - m_Half) / m_Half;
                const float r = std::hypot(nx, nz);
                damp *= Fade01((1.05f - r) / 0.14f);
            }
            m_Retention[static_cast<size_t>(j) * m_Stride + i] = damp;
        }
    }

    ++m_Revision;
    return true;
}

void ShallowWaterSimulation::Clear()
{
    if (!IsConfigured())
        return;
    std::fill(m_Now.begin(), m_Now.end(), 0.0f);
    std::fill(m_Last.begin(), m_Last.end(), 0.0f);
    std::fill(m_Crest.begin(), m_Crest.end(), 0.0f);
    std::fill(m_Foam.begin(), m_Foam.end(), 0.0f);
    std::fill(m_TickKicks.begin(), m_TickKicks.end(), 0.0f);
    std::fill(m_TickDropDeltas.begin(), m_TickDropDeltas.end(), 0.0f);
    m_TickDirty.Reset();
    m_PendingGpuTicks.clear();
    m_GpuStateResetNeeded = true;
    m_Impacts.clear();
    m_Accumulator = 0.0f;
    m_PeakEnergy = 0.0f;
    m_PeakFoam = 0.0f;
    m_Quiescent = true;
    m_HasCrest = false;
    ++m_Revision;
}

bool ShallowWaterSimulation::DisplaceDrop(float x, float z, float size, float strength)
{
    if (!IsConfigured())
        return false;
    const bool changed = DisplaceRain(x / m_SpacingX + m_Half, z / m_SpacingZ + m_Half,
        m_SpacingX, m_SpacingZ, m_Stride, m_Stride, size, strength,
        [&](int i, int j) { return i > 0 && j > 0 && i < int(m_Segments) && j < int(m_Segments); },
        [&](int i, float h) {
            const size_t q = static_cast<size_t>(i);
            m_Now[q] += h;
            m_Last[q] += h;
            m_TickDropDeltas[q] += h;
            const uint32_t cx = static_cast<uint32_t>(q % m_Stride);
            const uint32_t cz = static_cast<uint32_t>(q / m_Stride);
            m_TickDirty.Include(cx, cz, cx + 1u, cz + 1u);
        });
    if (changed)
    {
        m_Quiescent = false;
        ++m_Revision;
    }
    return changed;
}

void ShallowWaterSimulation::Push(float localX, float localZ, float radius, float speed, float air)
{
    if (!IsConfigured())
        return;
    const float cx = localX / m_SpacingX + m_Half;
    const float cz = localZ / m_SpacingZ + m_Half;
    const float avgSpacing = 0.5f * (m_SpacingX + m_SpacingZ);
    const float width = std::max(1.75f, radius / avgSpacing);
    const float invWidthSq = 1.0f / (width * width);

    const int minX = std::max(1, static_cast<int>(std::ceil(cx - width)));
    const int maxX = std::min(static_cast<int>(m_Segments) - 1, static_cast<int>(std::floor(cx + width)));
    const int minZ = std::max(1, static_cast<int>(std::ceil(cz - width)));
    const int maxZ = std::min(static_cast<int>(m_Segments) - 1, static_cast<int>(std::floor(cz + width)));
    if (minX > maxX || minZ > maxZ)
        return;

    bool changed = false;
    for (int j = minZ; j <= maxZ; ++j)
    {
        const float dz = static_cast<float>(j) - cz;
        const size_t row = static_cast<size_t>(j) * m_Stride;
        for (int i = minX; i <= maxX; ++i)
        {
            const float dx = static_cast<float>(i) - cx;
            const float u = 1.0f - (dx * dx + dz * dz) * invWidthSq;
            if (u <= 0.0f)
                continue;
            const size_t q = row + static_cast<size_t>(i);
            const float kick = u * u * kSubstepSeconds * speed;
            m_Last[q] -= kick;
            m_TickKicks[q] -= kick;
            if (air > 0.0f)
                m_Foam[q] = std::min(1.0f, m_Foam[q] + u * air);
            changed = true;
        }
    }

    if (changed)
    {
        m_TickDirty.Include(static_cast<uint32_t>(minX), static_cast<uint32_t>(minZ),
                            static_cast<uint32_t>(maxX + 1), static_cast<uint32_t>(maxZ + 1));
        m_Quiescent = false;
        ++m_Revision;
    }
}

ShallowWaterImpact ShallowWaterSimulation::Impact(float localX, float localZ, float power,
                                                  float entryRadius, float phase)
{
    ShallowWaterImpact a{};
    a.Id = m_NextImpactId++;
    a.X = localX;
    a.Z = localZ;
    a.Power = std::clamp(power, 0.16f, 1.25f);
    a.Phase = phase;
    a.Entry = entryRadius > 0.0f;
    a.Age = 0.0f;
    a.Radius = a.Entry ? 0.164f : 0.059f * a.Power;
    a.Speed = a.Entry ? 1.18f : 1.07f;
    a.Period = a.Entry ? 0.287f : 0.24f * std::sqrt(a.Power);
    a.Rebounded = false;

    if (m_Impacts.size() >= kShallowWaterMaxImpacts)
        m_Impacts.erase(m_Impacts.begin());
    m_Impacts.push_back(a);

    Push(localX, localZ, a.Entry ? 0.311f : 0.196f * a.Power, a.Entry ? -1.6f : -1.95f * a.Power, 0.32f);

    const int count = a.Entry ? 23 : 14;
    for (int i = 0; i < count; ++i)
    {
        const float theta = static_cast<float>(i) * (kTwoPi / static_cast<float>(count));
        const float dir = theta + phase;
        const float d = (a.Entry ? 0.245f : 0.127f * a.Power) + 0.013f * std::sin(5.0f * dir);
        const float ringPower = (a.Entry ? 0.59f : 0.775f * a.Power) *
                                (1.0f + 0.21f * std::cos(3.0f * dir) + 0.19f * std::sin(7.0f * dir));
        Push(localX + std::cos(theta) * d, localZ + std::sin(theta) * d,
             a.Entry ? 0.109f : 0.083f * a.Power, ringPower, 0.13f);
    }

    m_Quiescent = false;
    ++m_Revision;
    return a;
}

void ShallowWaterSimulation::MoveBody(float localX, float localZ, float radius,
                                      float vx, float vz, float vy, bool entering)
{
    if (radius < 0.015f)
        return;
    const float v = std::hypot(vx, vz);
    const float heading = std::atan2(vz, vx);
    const float pressure = entering ? 0.0f : std::clamp(-vy * 0.045f, -0.075f, 0.075f);
    if (v < 0.005f && std::abs(pressure) < 0.001f)
        return;

    const float w = std::min(v, 2.52f);
    const float dragScale = 0.154f - 0.044f * std::min(1.0f, w / 1.5f);
    for (int i = 0; i < 20; ++i)
    {
        const float theta = static_cast<float>(i) * (kPi / 10.0f);
        const float c = std::cos(theta);
        const float dx = std::cos(heading + theta);
        const float dz = std::sin(heading + theta);
        const float force = pressure + dragScale * w * c;
        Push(localX + radius * dx, localZ + radius * dz, 0.091f, force,
             0.031f * std::max(0.0f, w - 0.56f) * std::abs(c));
    }
}

void ShallowWaterSimulation::AdvanceSubstep(JobSystem::WorkStealingThreadPool* pool)
{
    const size_t stride = m_Stride;
    const float* now = m_Now.data();
    float* last = m_Last.data();
    const float* ret = m_Retention.data();
    const float k = m_K;
    constexpr float kInvSix = 1.0f / 6.0f;
    // Each row reads the same immutable field and only writes its own previous heights.
    // Join before exchanging fields so the next substep sees every neighboring row.
    JobSystem::ParallelFor(pool, stride - 2u, [=](size_t rowIndex)
    {
        const size_t row = (rowIndex + 1u) * stride;
        const size_t end = row + stride - 1u;
        for (size_t i = row + 1u; i < end; ++i)
        {
            const float h = now[i];
            const float sides = now[i - 1u] + now[i + 1u] + now[i - stride] + now[i + stride];
            const float corners = now[i - stride - 1u] + now[i - stride + 1u] +
                                  now[i + stride - 1u] + now[i + stride + 1u];
            const float laplace = (4.0f * sides + corners - 20.0f * h) * kInvSix;
            const float velocity = h - last[i];
            last[i] = h + ret[i] * (velocity + k * laplace);
        }
    }, {.Helpers = 7});
    m_Now.swap(m_Last);
}

void ShallowWaterSimulation::BreakCrest(const ShallowWaterImpact& a)
{
    const float t = a.Age;
    const float life = Math::Clamp01(t / std::max(a.Period, 1.0e-4f));
    const float rise = std::pow(std::sin(kPi * std::pow(life, 0.73f)), 1.48f);
    const float r0 = a.Radius + a.Speed * t;
    const float ext = r0 + 0.216f;
    const float extSq = ext * ext;
    const float size = a.Entry ? 0.079f : 0.065f;

    const float invSpacingX = 1.0f / m_SpacingX;
    const float invSpacingZ = 1.0f / m_SpacingZ;
    const float cx = a.X * invSpacingX + m_Half;
    const float cz = a.Z * invSpacingZ + m_Half;
    const int ix = std::max(1, static_cast<int>(std::floor(cx - ext * invSpacingX)));
    const int ex = std::min(static_cast<int>(m_Segments) - 1, static_cast<int>(std::ceil(cx + ext * invSpacingX)));
    const int iz = std::max(1, static_cast<int>(std::floor(cz - ext * invSpacingZ)));
    const int ez = std::min(static_cast<int>(m_Segments) - 1, static_cast<int>(std::ceil(cz + ext * invSpacingZ)));
    if (ix > ex || iz > ez)
        return;

    const float shiftRamp = std::min(1.0f, t * 19.0f);
    const float widthScale = 0.81f + life * 0.42f;
    const float invWidthPos = 1.0f / (0.074f * widthScale);
    const float invWidthNeg = 1.0f / (0.045f * widthScale);
    const float troughRadius = a.Radius + 0.45f * t;
    const float invTroughRad = 1.0f / std::max(troughRadius, 1.0e-4f);
    const float troughCutoff = troughRadius * 2.6f;
    const float rimCutoff = 0.25f * widthScale + 0.07f;
    const float returnJetBase = a.Entry ? 0.0f : 0.093f * Bell((t - 0.167f) / 0.046f);
    const bool hasReturnJet = returnJetBase > 1.0e-4f;
    constexpr float kInvReturnRad = 1.0f / 0.058f;
    const float riseSizePower = rise * size * a.Power;
    const float riseTroughPower = rise * 0.039f * a.Power;
    const float phaseHigh1 = 0.35f + life * 2.0f;
    const float phaseHigh2 = 1.21f - life * 2.3f;
    const float phaseHigh3 = -0.68f + life * 3.0f;
    const float phaseWarp = a.Phase + life * 3.4f;
    const float phaseFoam = t * 8.0f;

    float* crestData = m_Crest.data();
    float* foamData = m_Foam.data();
    bool wroteCrest = false;

    for (int j = iz; j <= ez; ++j)
    {
        const float dz = (static_cast<float>(j) - cz) * m_SpacingZ;
        const float dzSq = dz * dz;
        const size_t row = static_cast<size_t>(j) * m_Stride;
        for (int i = ix; i <= ex; ++i)
        {
            const float dx = (static_cast<float>(i) - cx) * m_SpacingX;
            const float distSq = dx * dx + dzSq;
            if (distSq > extSq)
                continue;
            const float r = std::sqrt(distSq);
            const bool nearRim = std::abs(r - r0) <= rimCutoff;
            const bool nearTrough = r <= troughCutoff;
            const bool nearJet = hasReturnJet && r <= 0.16f;
            if (!nearRim && !nearTrough && !nearJet)
                continue;

            const size_t q = row + static_cast<size_t>(i);
            const float trough = nearTrough ? Bell(r * invTroughRad) : 0.0f;
            const float returnJet = nearJet ? returnJetBase * Bell(r * kInvReturnRad) : 0.0f;

            if (!nearRim)
            {
                crestData[q] += returnJet - riseTroughPower * trough;
                wroteCrest = true;
                continue;
            }

            const float theta = std::atan2(dz, dx);
            const float b = theta + a.Phase + 0.067f * std::sin(6.0f * theta + phaseWarp);
            const float low = 0.39f * std::cos(3.0f * b) + 0.24f * std::sin(5.0f * theta + a.Phase);
            const float high = 0.23f * std::cos(9.0f * b + phaseHigh1) +
                               0.16f * std::sin(14.0f * b + phaseHigh2) +
                               0.13f * std::cos(23.0f * b + phaseHigh3);
            const float shift = (low * 0.028f + high * 0.039f) * shiftRamp;
            const float d = r - r0 - shift;
            const float rim = Bell(d * (d > 0.0f ? invWidthPos : invWidthNeg));
            const float crest = std::max(0.06f, 0.79f + low + 0.88f * high);
            crestData[q] += riseSizePower * rim * crest - riseTroughPower * trough + returnJet;
            wroteCrest = true;

            const float turbulent = rim * rise * (0.66f + high * 0.77f + 0.18f * std::cos(36.0f * theta + phaseFoam));
            foamData[q] = std::max(foamData[q], std::min(0.86f, turbulent));
        }
    }
    if (wroteCrest)
        m_HasCrest = true;
}

void ShallowWaterSimulation::UpdateQuiescence(JobSystem::WorkStealingThreadPool* pool)
{
    struct Peaks { float Energy; float Foam; };
    std::array<Peaks, kShallowWaterMaxResolution> rows;
    const float* now = m_Now.data();
    const float* last = m_Last.data();
    const float* foam = m_Foam.data();
    const size_t stride = m_Stride;
    JobSystem::ParallelFor(pool, stride, [=, &rows](size_t row)
    {
        Peaks peak{};
        const size_t end = (row + 1u) * stride;
        for (size_t i = row * stride; i < end; ++i)
        {
            peak.Energy = std::max(peak.Energy, std::max(std::abs(now[i]), std::abs(now[i] - last[i])));
            peak.Foam = std::max(peak.Foam, foam[i]);
        }
        rows[row] = peak;
    }, {.Helpers = 7});
    m_PeakEnergy = 0.0f;
    m_PeakFoam = 0.0f;
    for (size_t row = 0; row < stride; ++row)
    {
        m_PeakEnergy = std::max(m_PeakEnergy, rows[row].Energy);
        m_PeakFoam = std::max(m_PeakFoam, rows[row].Foam);
    }
    m_Quiescent = m_Impacts.empty() && m_PeakEnergy < kQuiescenceEpsilon && m_PeakFoam < kQuiescenceEpsilon;
}

void ShallowWaterSimulation::StepTick(float dt, JobSystem::WorkStealingThreadPool* pool)
{
    if (!IsConfigured())
        return;
    m_Time += dt;
    if (m_Stride < 129u)
        pool = nullptr;
    if (m_Quiescent)
        return;

    // Snapshot dirty impulse buffers before running the two substeps so the GPU solver
    // receives identical forces in the exact same tick order.
    constexpr size_t kMaxPendingGpuTicks = 4u;
    ShallowWaterGpuTickInput gpuTick{};
    gpuTick.Dirty = m_TickDirty;
    if (!m_TickDirty.Empty())
    {
        const uint32_t w = m_TickDirty.MaxX - m_TickDirty.MinX;
        const uint32_t h = m_TickDirty.MaxZ - m_TickDirty.MinZ;
        gpuTick.Kicks.resize(static_cast<size_t>(w) * h, 0.0f);
        gpuTick.DropDeltas.resize(static_cast<size_t>(w) * h, 0.0f);
        for (uint32_t z = 0u; z < h; ++z)
        {
            const size_t srcRow = static_cast<size_t>(m_TickDirty.MinZ + z) * m_Stride + m_TickDirty.MinX;
            const size_t dstRow = static_cast<size_t>(z) * w;
            for (uint32_t x = 0u; x < w; ++x)
            {
                gpuTick.Kicks[dstRow + x] = m_TickKicks[srcRow + x];
                gpuTick.DropDeltas[dstRow + x] = m_TickDropDeltas[srcRow + x];
                m_TickKicks[srcRow + x] = 0.0f;
                m_TickDropDeltas[srcRow + x] = 0.0f;
            }
        }
        m_TickDirty.Reset();
    }
    if (m_PendingGpuTicks.size() >= kMaxPendingGpuTicks)
        m_PendingGpuTicks.erase(m_PendingGpuTicks.begin());
    m_PendingGpuTicks.push_back(std::move(gpuTick));

    AdvanceSubstep(pool);
    AdvanceSubstep(pool);

    for (float& f : m_Foam)
        f *= m_Desc.FoamDecay;
    if (m_HasCrest)
    {
        std::fill(m_Crest.begin(), m_Crest.end(), 0.0f);
        m_HasCrest = false;
    }

    size_t alive = 0u;
    for (size_t i = 0u; i < m_Impacts.size(); ++i)
    {
        ShallowWaterImpact a = m_Impacts[i];
        a.Age += dt;
        const float u = a.Age / std::max(a.Period, 1.0e-4f);
        if (!a.Rebounded && u >= 0.49f)
        {
            a.Rebounded = true;
            Push(a.X, a.Z, a.Entry ? 0.21f : 0.146f * a.Power, a.Entry ? 1.62f : 1.95f * a.Power, 0.24f);
        }
        if (u >= 1.0f)
        {
            Push(a.X, a.Z, a.Entry ? 0.21f : 0.146f * a.Power, a.Entry ? -1.62f : -1.95f * a.Power, 0.075f);
            continue;
        }
        BreakCrest(a);
        m_Impacts[alive++] = a;
    }
    m_Impacts.resize(alive);

    UpdateQuiescence(pool);
    ++m_Revision;
}

uint32_t ShallowWaterSimulation::Step(float deltaSeconds)
{
    if (!IsConfigured() || deltaSeconds <= 0.0f)
        return 0u;
    const float clamped = std::min(deltaSeconds, kMaxFrameDelta);
    m_Accumulator += clamped;
    uint32_t ticks = 0u;
    while (m_Accumulator >= kTickSeconds)
    {
        StepTick(kTickSeconds);
        m_Accumulator -= kTickSeconds;
        ++ticks;
    }
    return ticks;
}

bool ShallowWaterSimulation::IsImpactExpired(uint64_t id) const
{
    for (const auto& a : m_Impacts)
    {
        if (a.Id == id)
            return false;
    }
    return true;
}

float ShallowWaterSimulation::DisplayHeightAtCell(size_t index) const
{
    return LimitedHeight(m_Now[index]) + m_Crest[index];
}

float ShallowWaterSimulation::SampleLocal(float localX, float localZ) const
{
    if (!IsConfigured())
        return 0.0f;
    const float maxCoord = static_cast<float>(m_Segments) - 0.001f;
    const float u = std::clamp(localX / m_SpacingX + m_Half, 0.0f, maxCoord);
    const float v = std::clamp(localZ / m_SpacingZ + m_Half, 0.0f, maxCoord);
    const uint32_t i = static_cast<uint32_t>(std::floor(u));
    const uint32_t j = static_cast<uint32_t>(std::floor(v));
    const size_t q = static_cast<size_t>(j) * m_Stride + i;
    const float dx = u - static_cast<float>(i);
    const float dz = v - static_cast<float>(j);

    float wind = 0.0f;
    if (m_Desc.SwellAmplitude > 0.0f)
    {
        for (const auto& s : kShallowWaterSwells)
            wind += s.w * std::sin(localX * s.x + localZ * s.y + m_Time * s.z);
        wind *= m_Desc.SwellAmplitude;
    }

    const float h00 = DisplayHeightAtCell(q);
    const float h10 = DisplayHeightAtCell(q + 1u);
    const float h01 = DisplayHeightAtCell(q + m_Stride);
    const float h11 = DisplayHeightAtCell(q + m_Stride + 1u);
    const float h0 = Math::Lerp(h00, h10, dx);
    const float h1 = Math::Lerp(h01, h11, dx);
    return wind + Math::Lerp(h0, h1, dz);
}

float ShallowWaterSimulation::SampleWaveHeightOnlyLocal(float localX, float localZ) const
{
    if (!IsConfigured())
        return 0.0f;
    const float maxCoord = static_cast<float>(m_Segments) - 0.001f;
    const float u = std::clamp(localX / m_SpacingX + m_Half, 0.0f, maxCoord);
    const float v = std::clamp(localZ / m_SpacingZ + m_Half, 0.0f, maxCoord);
    const uint32_t i = static_cast<uint32_t>(std::floor(u));
    const uint32_t j = static_cast<uint32_t>(std::floor(v));
    const size_t q = static_cast<size_t>(j) * m_Stride + i;
    const float dx = u - static_cast<float>(i);
    const float dz = v - static_cast<float>(j);

    float wind = 0.0f;
    if (m_Desc.SwellAmplitude > 1.0e-4f)
    {
        for (const auto& s : kShallowWaterSwells)
            wind += s.w * std::sin(localX * s.x + localZ * s.y + m_Time * s.z);
        wind *= m_Desc.SwellAmplitude;
    }

    const float* now = m_Now.data();
    if (m_HasCrest)
    {
        const float* crest = m_Crest.data();
        const float h00 = LimitedHeight(now[q]) + crest[q];
        const float h10 = LimitedHeight(now[q + 1u]) + crest[q + 1u];
        const float h01 = LimitedHeight(now[q + m_Stride]) + crest[q + m_Stride];
        const float h11 = LimitedHeight(now[q + m_Stride + 1u]) + crest[q + m_Stride + 1u];
        const float h0 = Math::Lerp(h00, h10, dx);
        const float h1 = Math::Lerp(h01, h11, dx);
        return wind + Math::Lerp(h0, h1, dz);
    }
    const float h00 = LimitedHeight(now[q]);
    const float h10 = LimitedHeight(now[q + 1u]);
    const float h01 = LimitedHeight(now[q + m_Stride]);
    const float h11 = LimitedHeight(now[q + m_Stride + 1u]);
    const float h0 = Math::Lerp(h00, h10, dx);
    const float h1 = Math::Lerp(h01, h11, dx);
    return wind + Math::Lerp(h0, h1, dz);
}

void ShallowWaterSimulation::SampleHeightAndSlopeLocal(float localX, float localZ,
                                                       float& outHeight, float& outDx, float& outDz) const
{
    outHeight = SampleLocal(localX, localZ);
    const float epsX = std::max(0.02f, m_SpacingX);
    const float epsZ = std::max(0.02f, m_SpacingZ);
    outDx = (SampleLocal(localX + epsX, localZ) - SampleLocal(localX - epsX, localZ)) / (2.0f * epsX);
    outDz = (SampleLocal(localX, localZ + epsZ) - SampleLocal(localX, localZ - epsZ)) / (2.0f * epsZ);
}

void ShallowWaterSimulation::PackHalfFloatRGBA(std::vector<uint16_t>& outRgba16f,
                                                JobSystem::WorkStealingThreadPool* pool) const
{
    if (!IsConfigured())
    {
        outRgba16f.clear();
        return;
    }
    const size_t cells = static_cast<size_t>(m_Stride) * static_cast<size_t>(m_Stride);
    outRgba16f.resize(cells * 4u);

    const float invDiamX = 1.0f / (2.0f * m_SpacingX);
    const float invDiamZ = 1.0f / (2.0f * m_SpacingZ);
    const uint16_t zeroHalf = Mathematics::FloatToHalf(0.0f);
    const float* now = m_Now.data();
    const float* crest = m_HasCrest ? m_Crest.data() : nullptr;
    const float* foam = m_Foam.data();
    uint16_t* dst = outRgba16f.data();
    const auto cellH = [now, crest](size_t idx) {
        return LimitedHeight(now[idx]) + (crest ? crest[idx] : 0.0f);
    };

    JobSystem::ParallelFor(m_Stride < 129u ? nullptr : pool, m_Stride, [=, this](size_t j)
    {
        const size_t row = static_cast<size_t>(j) * m_Stride;
        const bool borderZ = (j == 0u || j == m_Segments);
        for (uint32_t i = 0u; i < m_Stride; ++i)
        {
            const size_t q = row + i;
            const size_t out = q * 4u;
            if (borderZ || i == 0u || i == m_Segments)
            {
                dst[out + 0u] = zeroHalf;
                dst[out + 1u] = zeroHalf;
                dst[out + 2u] = zeroHalf;
                dst[out + 3u] = zeroHalf;
                continue;
            }
            const float h = cellH(q);
            const float dx = (cellH(q + 1u) - cellH(q - 1u)) * invDiamX;
            const float dz = (cellH(q + m_Stride) - cellH(q - m_Stride)) * invDiamZ;
            dst[out + 0u] = Mathematics::FloatToHalf(h);
            dst[out + 1u] = Mathematics::FloatToHalf(foam[q]);
            dst[out + 2u] = Mathematics::FloatToHalf(dx);
            dst[out + 3u] = Mathematics::FloatToHalf(dz);
        }
    }, {.Helpers = 7});
}

std::vector<ShallowWaterGpuTickInput> ShallowWaterSimulation::ConsumePendingGpuTicks()
{
    std::vector<ShallowWaterGpuTickInput> out;
    out.swap(m_PendingGpuTicks);
    return out;
}

bool ShallowWaterSimulation::ConsumeGpuStateReset()
{
    const bool needed = m_GpuStateResetNeeded;
    m_GpuStateResetNeeded = false;
    return needed;
}

ShallowWaterWaveLightSetup ComputeShallowWaterWaveLightSetup(const Mathematics::Vector3& sunDirToLightWS,
                                                             float cosYaw, float sinYaw,
                                                             float referenceDepth)
{
    const float sx = sunDirToLightWS.x;
    const float sy = std::max(sunDirToLightWS.y, 0.08f);
    const float sz = sunDirToLightWS.z;
    const float lx = cosYaw * sx + sinYaw * sz;
    const float lz = -sinYaw * sx + cosYaw * sz;
    const float len = std::max(1.0e-5f, std::sqrt(lx * lx + sy * sy + lz * lz));

    ShallowWaterWaveLightSetup setup{};
    setup.SunRayLocal = {-lx / len, -sy / len, -lz / len};
    setup.Depth = std::max(0.05f, referenceDepth);

    constexpr float kWaterEta = 1.0f / 1.333f;
    const float lenXZ = std::hypot(setup.SunRayLocal.x, setup.SunRayLocal.z);
    const float across = std::min(lenXZ * kWaterEta, 0.98f);
    if (lenXZ > 1.0e-5f)
    {
        const float slantLen = across / std::sqrt(std::max(1.0e-4f, 1.0f - across * across));
        setup.SlantLocal = {(setup.SunRayLocal.x / lenXZ) * slantLen,
                            (setup.SunRayLocal.z / lenXZ) * slantLen};
    }
    return setup;
}

void EvaluateWaveLightReferenceCPU(uint32_t side, float spacingX, float spacingZ,
                                   std::span<const float> rgbaField,
                                   const ShallowWaterWaveLightSetup& setup,
                                   std::vector<float>& outLight)
{
    if (side == 0u || rgbaField.size() < static_cast<size_t>(side) * side * 4u)
    {
        outLight.clear();
        return;
    }
    const size_t cells = static_cast<size_t>(side) * side;
    std::vector<Mathematics::Vector4> behind(cells, {0.0f, 0.0f, 0.0f, 0.0f});
    std::vector<Mathematics::Vector3> ahead(cells, {0.0f, 0.0f, 0.0f});
    outLight.assign(cells, 1.0f);

    constexpr float kEta = 1.0f / 1.333f;
    const float safeSx = std::max(spacingX, 1.0e-4f);
    const float safeSz = std::max(spacingZ, 1.0e-4f);
    const int last = static_cast<int>(side) - 1;

    auto aside = [&](int cx, int cz, float& outMx, float& outMz)
    {
        cx = std::clamp(cx, 0, last);
        cz = std::clamp(cz, 0, last);
        const size_t idx = (static_cast<size_t>(cz) * side + static_cast<size_t>(cx)) * 4u;
        const float h = rgbaField[idx + 0u];
        const float dhx = rgbaField[idx + 2u];
        const float dhz = rgbaField[idx + 3u];
        const float nLen = std::max(1.0e-5f, std::sqrt(dhx * dhx + 1.0f + dhz * dhz));
        const float nx = -dhx / nLen;
        const float ny = 1.0f / nLen;
        const float nz = -dhz / nLen;

        const float ix = setup.SunRayLocal.x;
        const float iy = setup.SunRayLocal.y;
        const float iz = setup.SunRayLocal.z;
        const float cosI = -(nx * ix + ny * iy + nz * iz);
        const float disc = 1.0f - kEta * kEta * (1.0f - cosI * cosI);
        if (disc <= 0.0f)
        {
            outMx = 0.0f;
            outMz = 0.0f;
            return;
        }
        const float scaleN = kEta * cosI - std::sqrt(disc);
        const float rx = kEta * ix + scaleN * nx;
        const float ry = kEta * iy + scaleN * ny;
        const float rz = kEta * iz + scaleN * nz;
        const float invNegY = 1.0f / std::max(0.05f, -ry);
        const float depthAtCell = std::max(0.0f, setup.Depth + h);
        outMx = (rx * invNegY - setup.SlantLocal.x) * depthAtCell / safeSx;
        outMz = (rz * invNegY - setup.SlantLocal.y) * depthAtCell / safeSz;
    };

    for (uint32_t z = 0u; z < side; ++z)
    {
        for (uint32_t x = 0u; x < side; ++x)
        {
            Mathematics::Vector4 b{0.0f, 0.0f, 0.0f, 0.0f};
            Mathematics::Vector3 a{0.0f, 0.0f, 0.0f};
            for (int i = -3; i <= 3; ++i)
            {
                float mx = 0.0f;
                float mz = 0.0f;
                aside(static_cast<int>(x) + i, static_cast<int>(z), mx, mz);
                const float overlap = std::max(0.0f, 1.0f - std::abs(static_cast<float>(i) + mx));
                b.x += overlap * std::max(0.0f, 1.0f - std::abs(-3.0f - mz));
                b.y += overlap * std::max(0.0f, 1.0f - std::abs(-2.0f - mz));
                b.z += overlap * std::max(0.0f, 1.0f - std::abs(-1.0f - mz));
                b.w += overlap * std::max(0.0f, 1.0f - std::abs(0.0f - mz));
                a.x += overlap * std::max(0.0f, 1.0f - std::abs(1.0f - mz));
                a.y += overlap * std::max(0.0f, 1.0f - std::abs(2.0f - mz));
                a.z += overlap * std::max(0.0f, 1.0f - std::abs(3.0f - mz));
            }
            const size_t q = static_cast<size_t>(z) * side + x;
            behind[q] = b;
            ahead[q] = a;
        }
    }

    for (uint32_t z = 0u; z < side; ++z)
    {
        for (uint32_t x = 0u; x < side; ++x)
        {
            auto bAt = [&](int dz) -> const Mathematics::Vector4& {
                const int cz = std::clamp(static_cast<int>(z) + dz, 0, last);
                return behind[static_cast<size_t>(cz) * side + x];
            };
            auto aAt = [&](int dz) -> const Mathematics::Vector3& {
                const int cz = std::clamp(static_cast<int>(z) + dz, 0, last);
                return ahead[static_cast<size_t>(cz) * side + x];
            };
            outLight[static_cast<size_t>(z) * side + x] =
                bAt(3).x + bAt(2).y + bAt(1).z + bAt(0).w +
                aAt(-1).x + aAt(-2).y + aAt(-3).z;
        }
    }
}

} // namespace GameEngine::Ocean
