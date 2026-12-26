#include "Ocean/WaterRippleSimulation.h"
#include "RainDisplacement.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Ocean
{
namespace
{
constexpr float kPiF = 3.14159265358979323846f;
// Strictly below the 2D von Neumann limit (1 / sqrt(2) ~= 0.7071) so explicit stepping stays stable.
constexpr float kMaxCflNumber = 0.45f;
constexpr uint32_t kMaxSubstepsPerFrame = 16u;

bool Finite(float v) { return std::isfinite(v); }
bool Finite2(const Mathematics::Vector2& v) { return Finite(v.x) && Finite(v.y); }
} // namespace

bool WaterRippleSimulation::Configure(const WaterRipplePoolDesc& desc)
{
    if (!Finite2(desc.BoundsMinXZ) || !Finite2(desc.BoundsMaxXZ) || !Finite(desc.WaveSpeed) ||
        !Finite(desc.Damping) || !Finite(desc.MaxAmplitude) || desc.WaveSpeed <= 0.0f ||
        desc.Damping < 0.0f || desc.MaxAmplitude <= 0.0f)
        return false;

    const float minX = std::min(desc.BoundsMinXZ.x, desc.BoundsMaxXZ.x);
    const float maxX = std::max(desc.BoundsMinXZ.x, desc.BoundsMaxXZ.x);
    const float minZ = std::min(desc.BoundsMinXZ.y, desc.BoundsMaxXZ.y);
    const float maxZ = std::max(desc.BoundsMinXZ.y, desc.BoundsMaxXZ.y);
    const float spanX = maxX - minX;
    const float spanZ = maxZ - minZ;
    if (!(spanX > 1e-4f) || !(spanZ > 1e-4f))
        return false;

    m_Desc = desc;
    m_Desc.BoundsMinXZ = {minX, minZ};
    m_Desc.BoundsMaxXZ = {maxX, maxZ};
    m_Width = std::clamp(desc.Width, kMinResolution, kMaxResolution);
    m_Height = std::clamp(desc.Height, kMinResolution, kMaxResolution);
    m_Desc.Width = m_Width;
    m_Desc.Height = m_Height;
    m_CellSizeX = spanX / static_cast<float>(m_Width);
    m_CellSizeZ = spanZ / static_cast<float>(m_Height);

    const size_t count = static_cast<size_t>(m_Width) * m_Height;
    m_WetMask.assign(count, 1u);
    m_Prev.assign(count, 0.0f);
    m_Curr.assign(count, 0.0f);
    m_Next.assign(count, 0.0f);
    m_PeakAmplitude = 0.0f;
    return true;
}

// The large lake rain grid moves in whole cells. Preserve both time levels
// over the overlap so a camera crossing cannot erase a moving wave.
bool WaterRippleSimulation::ScrollRainDomain(const WaterRipplePoolDesc& next)
{
    if (!IsConfigured() || next.Width != m_Width || next.Height != m_Height ||
        next.BoundsMaxXZ - next.BoundsMinXZ != m_Desc.BoundsMaxXZ - m_Desc.BoundsMinXZ)
        return false;
    const auto shift = next.BoundsMinXZ - m_Desc.BoundsMinXZ;
    const float dx = shift.x / m_CellSizeX, dz = shift.y / m_CellSizeZ;
    if (std::abs(dx) >= m_Width || std::abs(dz) >= m_Height ||
        std::abs(dx - std::round(dx)) > 0.001f || std::abs(dz - std::round(dz)) > 0.001f)
        return false;
    const int sx = static_cast<int>(std::round(dx));
    const int sz = static_cast<int>(std::round(dz));
    const int w = static_cast<int>(m_Width), h = static_cast<int>(m_Height);
    for (auto* field : {&m_Prev, &m_Curr})
    {
        std::fill(m_Next.begin(), m_Next.end(), 0.0f);
        for (int z = std::max(0, -sz); z < std::min(h, h - sz); ++z)
            std::copy_n(field->begin() + (z + sz) * w + std::max(0, sx), w - std::abs(sx),
                        m_Next.begin() + z * w + std::max(0, -sx));
        field->swap(m_Next);
    }
    m_Desc = next;
    return true;
}

void WaterRippleSimulation::Clear()
{
    std::fill(m_Prev.begin(), m_Prev.end(), 0.0f);
    std::fill(m_Curr.begin(), m_Curr.end(), 0.0f);
    std::fill(m_Next.begin(), m_Next.end(), 0.0f);
    m_PeakAmplitude = 0.0f;
}

bool WaterRippleSimulation::SetWetMask(std::span<const uint8_t> wetMask)
{
    const size_t expected = static_cast<size_t>(m_Width) * m_Height;
    if (!IsConfigured() || wetMask.size() != expected)
        return false;
    for (size_t i = 0; i < expected; ++i)
    {
        m_WetMask[i] = wetMask[i] ? 1u : 0u;
        if (!m_WetMask[i])
        {
            m_Prev[i] = 0.0f;
            m_Curr[i] = 0.0f;
            m_Next[i] = 0.0f;
        }
    }
    return true;
}

void WaterRippleSimulation::SetWetCell(uint32_t x, uint32_t z, bool wet)
{
    if (x >= m_Width || z >= m_Height)
        return;
    const size_t idx = static_cast<size_t>(z) * m_Width + x;
    m_WetMask[idx] = wet ? 1u : 0u;
    if (!wet)
    {
        m_Prev[idx] = 0.0f;
        m_Curr[idx] = 0.0f;
        m_Next[idx] = 0.0f;
    }
}

bool WaterRippleSimulation::IsWetCell(uint32_t x, uint32_t z) const
{
    if (x >= m_Width || z >= m_Height)
        return false;
    return m_WetMask[static_cast<size_t>(z) * m_Width + x] != 0u;
}

bool WaterRippleSimulation::IsWetWorld(float worldX, float worldZ) const
{
    if (!IsConfigured() || !Finite(worldX) || !Finite(worldZ))
        return false;
    if (worldX < m_Desc.BoundsMinXZ.x || worldX >= m_Desc.BoundsMaxXZ.x ||
        worldZ < m_Desc.BoundsMinXZ.y || worldZ >= m_Desc.BoundsMaxXZ.y)
        return false;
    const uint32_t x = std::min(m_Width - 1u, static_cast<uint32_t>((worldX - m_Desc.BoundsMinXZ.x) / m_CellSizeX));
    const uint32_t z = std::min(m_Height - 1u, static_cast<uint32_t>((worldZ - m_Desc.BoundsMinXZ.y) / m_CellSizeZ));
    return IsWetCell(x, z);
}

bool WaterRippleSimulation::DisplaceDrop(float x, float z, float size, float strength)
{
    if (!IsConfigured() || !IsWetWorld(x, z))
        return false;
    return DisplaceRain((x - m_Desc.BoundsMinXZ.x) / m_CellSizeX - 0.5f,
                        (z - m_Desc.BoundsMinXZ.y) / m_CellSizeZ - 0.5f,
                        m_CellSizeX, m_CellSizeZ, m_Width, m_Height, size, strength,
                        [&](int i, int j) { return IsWetCell(i, j); },
                        [&](int i, float h) {
                            m_Curr[i] = std::clamp(m_Curr[i] + h, -m_Desc.MaxAmplitude, m_Desc.MaxAmplitude);
                            m_Prev[i] = std::clamp(m_Prev[i] + h, -m_Desc.MaxAmplitude, m_Desc.MaxAmplitude);
                            m_PeakAmplitude = std::max(m_PeakAmplitude, std::abs(m_Curr[i]));
                        });
}

bool WaterRippleSimulation::AddSplashWorld(float worldX, float worldZ, float radiusMeters, float strength)
{
    if (!IsConfigured() || !Finite(worldX) || !Finite(worldZ) || !Finite(radiusMeters) || !Finite(strength) ||
        radiusMeters <= 0.0f || std::abs(strength) <= 1e-7f)
        return false;

    const float r = std::max(radiusMeters, std::min(m_CellSizeX, m_CellSizeZ));
    const float invR = 1.0f / r;
    const int x0 = std::max(0, static_cast<int>(std::floor((worldX - r - m_Desc.BoundsMinXZ.x) / m_CellSizeX)));
    const int x1 = std::min(static_cast<int>(m_Width) - 1,
                            static_cast<int>(std::ceil((worldX + r - m_Desc.BoundsMinXZ.x) / m_CellSizeX)));
    const int z0 = std::max(0, static_cast<int>(std::floor((worldZ - r - m_Desc.BoundsMinXZ.y) / m_CellSizeZ)));
    const int z1 = std::min(static_cast<int>(m_Height) - 1,
                            static_cast<int>(std::ceil((worldZ + r - m_Desc.BoundsMinXZ.y) / m_CellSizeZ)));
    if (x0 > x1 || z0 > z1)
        return false;

    bool perturbed = false;
    for (int z = z0; z <= z1; ++z)
    {
        const float wz = m_Desc.BoundsMinXZ.y + (static_cast<float>(z) + 0.5f) * m_CellSizeZ;
        const float dz = wz - worldZ;
        const size_t rowBase = static_cast<size_t>(z) * m_Width;
        for (int x = x0; x <= x1; ++x)
        {
            const size_t idx = rowBase + static_cast<size_t>(x);
            if (!m_WetMask[idx])
                continue;
            const float wx = m_Desc.BoundsMinXZ.x + (static_cast<float>(x) + 0.5f) * m_CellSizeX;
            const float dx = wx - worldX;
            const float dist = std::sqrt(dx * dx + dz * dz);
            if (dist >= r)
                continue;
            // Smooth raised-cosine kernel avoids grid-frequency ringing.
            const float w = 0.5f * (1.0f + std::cos(kPiF * dist * invR));
            const float h = std::clamp(m_Curr[idx] + strength * w, -m_Desc.MaxAmplitude, m_Desc.MaxAmplitude);
            m_Curr[idx] = h;
            m_PeakAmplitude = std::max(m_PeakAmplitude, std::abs(h));
            perturbed = true;
        }
    }
    return perturbed;
}

bool WaterRippleSimulation::AddFootstepTrail(float fromX, float fromZ, float toX, float toZ,
                                             float radiusMeters, float strength)
{
    if (!IsConfigured() || !Finite(fromX) || !Finite(fromZ) || !Finite(toX) || !Finite(toZ) ||
        !Finite(radiusMeters) || radiusMeters <= 0.0f)
        return false;

    const float dx = toX - fromX;
    const float dz = toZ - fromZ;
    const float dist = std::sqrt(dx * dx + dz * dz);
    const float spacing = std::max(radiusMeters * 0.5f, std::min(m_CellSizeX, m_CellSizeZ));
    const uint32_t steps = std::min<uint32_t>(32u, std::max<uint32_t>(1u, static_cast<uint32_t>(std::ceil(dist / spacing))));
    const float perStampStrength = strength / static_cast<float>(steps);
    bool any = false;
    for (uint32_t s = 0; s < steps; ++s)
    {
        const float t = (steps == 1u) ? 1.0f : static_cast<float>(s + 1u) / static_cast<float>(steps);
        any = AddSplashWorld(fromX + dx * t, fromZ + dz * t, radiusMeters, perStampStrength) || any;
    }
    return any;
}

uint32_t WaterRippleSimulation::Step(float deltaSeconds)
{
    if (!IsConfigured() || !Finite(deltaSeconds) || deltaSeconds <= 0.0f || IsQuiescent())
        return 0u;

    // Clamp extreme frame hitches to 0.1s and subdivide so every substep obeys the 2D CFL bound.
    const float clampedDt = std::min(deltaSeconds, 0.1f);
    const float minDx = std::min(m_CellSizeX, m_CellSizeZ);
    const float maxSafeSubDt = (kMaxCflNumber * minDx) / std::max(m_Desc.WaveSpeed, 1e-4f);
    const uint32_t substeps = std::min(
        kMaxSubstepsPerFrame,
        std::max<uint32_t>(1u, static_cast<uint32_t>(std::ceil(clampedDt / std::max(maxSafeSubDt, 1e-5f)))));
    const float subDt = std::min(clampedDt / static_cast<float>(substeps), maxSafeSubDt);

    for (uint32_t s = 0; s < substeps; ++s)
        StepSingleSubstep(subDt);
    return substeps;
}

void WaterRippleSimulation::StepSingleSubstep(float subDt)
{
    const float cDt = m_Desc.WaveSpeed * subDt;
    const float rx = (cDt / m_CellSizeX) * (cDt / m_CellSizeX);
    const float rz = (cDt / m_CellSizeZ) * (cDt / m_CellSizeZ);
    const float damp = std::exp(-m_Desc.Damping * subDt);
    const float maxAmp = m_Desc.MaxAmplitude;

    float peak = 0.0f;
    for (uint32_t z = 0; z < m_Height; ++z)
    {
        const size_t row = static_cast<size_t>(z) * m_Width;
        for (uint32_t x = 0; x < m_Width; ++x)
        {
            const size_t idx = row + x;
            if (!m_WetMask[idx])
            {
                m_Next[idx] = 0.0f;
                continue;
            }
            const float hC = m_Curr[idx];
            // Neumann reflecting boundary at pool perimeter and wet/dry obstacle walls (zero normal derivative).
            const float hL = (x > 0u && m_WetMask[idx - 1u]) ? m_Curr[idx - 1u] : hC;
            const float hR = (x + 1u < m_Width && m_WetMask[idx + 1u]) ? m_Curr[idx + 1u] : hC;
            const float hD = (z > 0u && m_WetMask[idx - m_Width]) ? m_Curr[idx - m_Width] : hC;
            const float hU = (z + 1u < m_Height && m_WetMask[idx + m_Width]) ? m_Curr[idx + m_Width] : hC;

            const float laplacian = rx * (hL + hR - 2.0f * hC) + rz * (hD + hU - 2.0f * hC);
            float hNext = (2.0f * hC - m_Prev[idx] + laplacian) * damp;
            if (!std::isfinite(hNext))
                hNext = 0.0f;
            hNext = std::clamp(hNext, -maxAmp, maxAmp);
            m_Next[idx] = hNext;
            peak = std::max(peak, std::abs(hNext));
        }
    }

    m_Prev.swap(m_Curr);
    m_Curr.swap(m_Next);
    m_PeakAmplitude = peak;
}

float WaterRippleSimulation::CellHeight(uint32_t x, uint32_t z) const
{
    if (x >= m_Width || z >= m_Height)
        return 0.0f;
    const size_t idx = static_cast<size_t>(z) * m_Width + x;
    return m_WetMask[idx] ? m_Curr[idx] : 0.0f;
}

float WaterRippleSimulation::SampleHeightWorld(float worldX, float worldZ) const
{
    if (!IsConfigured() || !Finite(worldX) || !Finite(worldZ))
        return 0.0f;
    if (worldX < m_Desc.BoundsMinXZ.x || worldX > m_Desc.BoundsMaxXZ.x ||
        worldZ < m_Desc.BoundsMinXZ.y || worldZ > m_Desc.BoundsMaxXZ.y)
        return 0.0f;

    const float fx = std::clamp((worldX - m_Desc.BoundsMinXZ.x) / m_CellSizeX - 0.5f, 0.0f,
                                static_cast<float>(m_Width - 1u));
    const float fz = std::clamp((worldZ - m_Desc.BoundsMinXZ.y) / m_CellSizeZ - 0.5f, 0.0f,
                                static_cast<float>(m_Height - 1u));
    const uint32_t x0 = static_cast<uint32_t>(fx);
    const uint32_t z0 = static_cast<uint32_t>(fz);
    const uint32_t x1 = std::min(x0 + 1u, m_Width - 1u);
    const uint32_t z1 = std::min(z0 + 1u, m_Height - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);

    const float h00 = CellHeight(x0, z0);
    const float h10 = CellHeight(x1, z0);
    const float h01 = CellHeight(x0, z1);
    const float h11 = CellHeight(x1, z1);
    const float h0 = Math::Lerp(h00, h10, tx);
    const float h1 = Math::Lerp(h01, h11, tx);
    return Math::Lerp(h0, h1, tz);
}

Mathematics::Vector3 WaterRippleSimulation::SampleNormalWorld(float worldX, float worldZ, float normalStrength) const
{
    if (!IsConfigured() || !Finite(worldX) || !Finite(worldZ) || !Finite(normalStrength))
        return {0.0f, 1.0f, 0.0f};
    const float hL = SampleHeightWorld(worldX - m_CellSizeX, worldZ);
    const float hR = SampleHeightWorld(worldX + m_CellSizeX, worldZ);
    const float hD = SampleHeightWorld(worldX, worldZ - m_CellSizeZ);
    const float hU = SampleHeightWorld(worldX, worldZ + m_CellSizeZ);
    const float dhdx = (hR - hL) / (2.0f * m_CellSizeX);
    const float dhdz = (hU - hD) / (2.0f * m_CellSizeZ);
    const float scale = std::max(0.0f, normalStrength);
    const float nx = -dhdx * scale;
    const float ny = 1.0f;
    const float nz = -dhdz * scale;
    const float invLen = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
    return {nx * invLen, ny * invLen, nz * invLen};
}

void WaterRippleSimulation::BakeNormalHeightRGBA8(std::vector<uint8_t>& outRgba, float normalStrength) const
{
    const size_t count = static_cast<size_t>(m_Width) * m_Height;
    outRgba.resize(count * 4u);
    if (!IsConfigured())
        return;

    const float scale = std::isfinite(normalStrength) ? std::max(0.0f, normalStrength) : 1.0f;
    const float inv2Dx = 1.0f / (2.0f * m_CellSizeX);
    const float inv2Dz = 1.0f / (2.0f * m_CellSizeZ);
    const float invAmp = 1.0f / std::max(m_Desc.MaxAmplitude, 1e-4f);

    for (uint32_t z = 0; z < m_Height; ++z)
    {
        const size_t row = static_cast<size_t>(z) * m_Width;
        for (uint32_t x = 0; x < m_Width; ++x)
        {
            const size_t idx = row + x;
            const size_t outBase = idx * 4u;
            if (!m_WetMask[idx])
            {
                outRgba[outBase + 0] = 128u;
                outRgba[outBase + 1] = 255u;
                outRgba[outBase + 2] = 128u;
                outRgba[outBase + 3] = 128u;
                continue;
            }
            const float hC = m_Curr[idx];
            const float hL = (x > 0u && m_WetMask[idx - 1u]) ? m_Curr[idx - 1u] : hC;
            const float hR = (x + 1u < m_Width && m_WetMask[idx + 1u]) ? m_Curr[idx + 1u] : hC;
            const float hD = (z > 0u && m_WetMask[idx - m_Width]) ? m_Curr[idx - m_Width] : hC;
            const float hU = (z + 1u < m_Height && m_WetMask[idx + m_Width]) ? m_Curr[idx + m_Width] : hC;

            const float nx = -(hR - hL) * inv2Dx * scale;
            const float ny = 1.0f;
            const float nz = -(hU - hD) * inv2Dz * scale;
            const float invLen = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
            const float heightNorm = Math::Clamp01(0.5f + 0.5f * (hC * invAmp));

            outRgba[outBase + 0] = static_cast<uint8_t>(std::lround(Math::Clamp01(nx * invLen * 0.5f + 0.5f) * 255.0f));
            outRgba[outBase + 1] = static_cast<uint8_t>(std::lround(Math::Clamp01(ny * invLen * 0.5f + 0.5f) * 255.0f));
            outRgba[outBase + 2] = static_cast<uint8_t>(std::lround(Math::Clamp01(nz * invLen * 0.5f + 0.5f) * 255.0f));
            outRgba[outBase + 3] = static_cast<uint8_t>(std::lround(heightNorm * 255.0f));
        }
    }
}

} // namespace GameEngine::Ocean
