// Provenance: Adapted from dxu/water-shader-lab (docs/waves.js,
// commit bf1067cab3e03102cfd21e085b76300ed6147f71) under the MIT License
// (Copyright (c) 2026 dxu).

#include "Ocean/ShallowWaterSimulation.h"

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
    t = std::clamp(t, 0.0f, 1.0f);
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
    m_Impacts.clear();
    m_Time = 0.0f;
    m_Accumulator = 0.0f;
    m_PeakEnergy = 0.0f;
    m_PeakFoam = 0.0f;
    m_Quiescent = true;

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
    m_Impacts.clear();
    m_Accumulator = 0.0f;
    m_PeakEnergy = 0.0f;
    m_PeakFoam = 0.0f;
    m_Quiescent = true;
    ++m_Revision;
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
            if (air > 0.0f)
                m_Foam[q] = std::min(1.0f, m_Foam[q] + u * air);
            changed = true;
        }
    }

    if (changed)
    {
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

void ShallowWaterSimulation::AdvanceSubstep()
{
    const size_t stride = m_Stride;
    for (size_t z = 1u; z < stride - 1u; ++z)
    {
        const size_t row = z * stride;
        for (size_t i = row + 1u; i < row + stride - 1u; ++i)
        {
            const float h = m_Now[i];
            const float sides = m_Now[i - 1u] + m_Now[i + 1u] + m_Now[i - stride] + m_Now[i + stride];
            const float corners = m_Now[i - stride - 1u] + m_Now[i - stride + 1u] +
                                  m_Now[i + stride - 1u] + m_Now[i + stride + 1u];
            const float laplace = (4.0f * sides + corners - 20.0f * h) / 6.0f;
            const float velocity = h - m_Last[i];
            m_Last[i] = h + m_Retention[i] * (velocity + m_K * laplace);
        }
    }
    m_Now.swap(m_Last);
}

void ShallowWaterSimulation::BreakCrest(const ShallowWaterImpact& a)
{
    const float t = a.Age;
    const float life = std::clamp(t / std::max(a.Period, 1.0e-4f), 0.0f, 1.0f);
    const float rise = std::pow(std::sin(kPi * std::pow(life, 0.73f)), 1.48f);
    const float r0 = a.Radius + a.Speed * t;
    const float ext = r0 + 0.216f;
    const float size = a.Entry ? 0.079f : 0.065f;

    const float cx = a.X / m_SpacingX + m_Half;
    const float cz = a.Z / m_SpacingZ + m_Half;
    const int ix = std::max(1, static_cast<int>(std::floor(cx - ext / m_SpacingX)));
    const int ex = std::min(static_cast<int>(m_Segments) - 1, static_cast<int>(std::ceil(cx + ext / m_SpacingX)));
    const int iz = std::max(1, static_cast<int>(std::floor(cz - ext / m_SpacingZ)));
    const int ez = std::min(static_cast<int>(m_Segments) - 1, static_cast<int>(std::ceil(cz + ext / m_SpacingZ)));
    if (ix > ex || iz > ez)
        return;

    const float shiftRamp = std::min(1.0f, t * 19.0f);
    for (int j = iz; j <= ez; ++j)
    {
        const float dz = (static_cast<float>(j) - cz) * m_SpacingZ;
        const size_t row = static_cast<size_t>(j) * m_Stride;
        for (int i = ix; i <= ex; ++i)
        {
            const float dx = (static_cast<float>(i) - cx) * m_SpacingX;
            const float r = std::hypot(dx, dz);
            if (r > ext)
                continue;

            const float theta = std::atan2(dz, dx);
            const size_t q = row + static_cast<size_t>(i);
            const float b = theta + a.Phase + 0.067f * std::sin(6.0f * theta + a.Phase + life * 3.4f);
            const float low = 0.39f * std::cos(3.0f * b) + 0.24f * std::sin(5.0f * theta + a.Phase);
            const float high = 0.23f * std::cos(9.0f * b + 0.35f + life * 2.0f) +
                               0.16f * std::sin(14.0f * b + 1.21f - life * 2.3f) +
                               0.13f * std::cos(23.0f * b - 0.68f + life * 3.0f);
            const float shift = (low * 0.028f + high * 0.039f) * shiftRamp;
            const float d = r - r0 - shift;
            const float width = (d > 0.0f ? 0.074f : 0.045f) * (0.81f + life * 0.42f);
            const float rim = Bell(d / width);
            const float crest = std::max(0.06f, 0.79f + low + 0.88f * high);
            const float trough = Bell(r / (a.Radius + 0.45f * t));
            const float returnJet = a.Entry ? 0.0f : 0.093f * Bell((t - 0.167f) / 0.046f) * Bell(r / 0.058f);
            const float offset = rise * (size * a.Power * rim * crest - 0.039f * trough * a.Power) + returnJet;
            m_Crest[q] += offset;

            const float turbulent = rim * rise * (0.66f + high * 0.77f + 0.18f * std::cos(36.0f * theta + t * 8.0f));
            m_Foam[q] = std::max(m_Foam[q], std::min(0.86f, turbulent));
        }
    }
}

void ShallowWaterSimulation::UpdateQuiescence()
{
    float peakEnergy = 0.0f;
    float peakFoam = 0.0f;
    const size_t cells = m_Now.size();
    for (size_t i = 0u; i < cells; ++i)
    {
        peakEnergy = std::max(peakEnergy, std::max(std::abs(m_Now[i]), std::abs(m_Now[i] - m_Last[i])));
        peakFoam = std::max(peakFoam, m_Foam[i]);
    }
    m_PeakEnergy = peakEnergy;
    m_PeakFoam = peakFoam;
    m_Quiescent = m_Impacts.empty() && peakEnergy < kQuiescenceEpsilon && peakFoam < kQuiescenceEpsilon;
}

void ShallowWaterSimulation::StepTick(float dt)
{
    if (!IsConfigured())
        return;
    m_Time += dt;
    if (m_Quiescent)
        return;

    AdvanceSubstep();
    AdvanceSubstep();

    for (float& f : m_Foam)
        f *= m_Desc.FoamDecay;
    std::fill(m_Crest.begin(), m_Crest.end(), 0.0f);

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

    UpdateQuiescence();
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
    const float h0 = h00 + (h10 - h00) * dx;
    const float h1 = h01 + (h11 - h01) * dx;
    return wind + h0 + (h1 - h0) * dz;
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

void ShallowWaterSimulation::PackHalfFloatRGBA(std::vector<uint16_t>& outRgba16f) const
{
    if (!IsConfigured())
    {
        outRgba16f.clear();
        return;
    }
    const size_t cells = static_cast<size_t>(m_Stride) * static_cast<size_t>(m_Stride);
    outRgba16f.resize(cells * 4u);

    const float diamX = 2.0f * m_SpacingX;
    const float diamZ = 2.0f * m_SpacingZ;
    const uint16_t zeroHalf = Mathematics::FloatToHalf(0.0f);

    for (uint32_t j = 0u; j < m_Stride; ++j)
    {
        const size_t row = static_cast<size_t>(j) * m_Stride;
        const bool borderZ = (j == 0u || j == m_Segments);
        for (uint32_t i = 0u; i < m_Stride; ++i)
        {
            const size_t q = row + i;
            const size_t out = q * 4u;
            if (borderZ || i == 0u || i == m_Segments)
            {
                outRgba16f[out + 0u] = zeroHalf;
                outRgba16f[out + 1u] = zeroHalf;
                outRgba16f[out + 2u] = zeroHalf;
                outRgba16f[out + 3u] = zeroHalf;
                continue;
            }
            const float h = DisplayHeightAtCell(q);
            const float dx = (DisplayHeightAtCell(q + 1u) - DisplayHeightAtCell(q - 1u)) / diamX;
            const float dz = (DisplayHeightAtCell(q + m_Stride) - DisplayHeightAtCell(q - m_Stride)) / diamZ;
            outRgba16f[out + 0u] = Mathematics::FloatToHalf(h);
            outRgba16f[out + 1u] = Mathematics::FloatToHalf(m_Foam[q]);
            outRgba16f[out + 2u] = Mathematics::FloatToHalf(dx);
            outRgba16f[out + 3u] = Mathematics::FloatToHalf(dz);
        }
    }
}

} // namespace GameEngine::Ocean
