#include "Rendering/Particles/ParticleMediaGrid.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine
{
namespace Rendering
{
namespace
{

float32 HenyeyGreensteinPhase(float32 cosTheta, float32 g)
{
    const float32 clampedG = std::clamp(g, -0.95f, 0.95f);
    const float32 g2 = clampedG * clampedG;
    const float32 denom = std::max(1.0f + g2 - 2.0f * clampedG * cosTheta, 1.0e-4f);
    return (1.0f - g2) / (4.0f * std::numbers::pi_v<float32> * denom * std::sqrt(denom));
}

} // namespace

ParticleMediaGrid::ParticleMediaGrid(const ParticleMediaParams& params)
{
    Configure(params);
}

void ParticleMediaGrid::Configure(const ParticleMediaParams& params)
{
    m_Params = params;
    m_Params.ResX = std::clamp(params.ResX, 2u, 128u);
    m_Params.ResY = std::clamp(params.ResY, 2u, 128u);
    m_Params.ResZ = std::clamp(params.ResZ, 2u, 128u);
    const size_t total = static_cast<size_t>(m_Params.ResX) * m_Params.ResY * m_Params.ResZ;
    m_Density.assign(total, 0.0f);
    m_WeightedAlbedo.assign(total, Mathematics::Vector3{0.0f, 0.0f, 0.0f});
}

void ParticleMediaGrid::Clear()
{
    std::fill(m_Density.begin(), m_Density.end(), 0.0f);
    std::fill(m_WeightedAlbedo.begin(), m_WeightedAlbedo.end(), Mathematics::Vector3{0.0f, 0.0f, 0.0f});
}

size_t ParticleMediaGrid::VoxelIndex(uint32 x, uint32 y, uint32 z) const
{
    return (static_cast<size_t>(z) * m_Params.ResY + y) * m_Params.ResX + x;
}

void ParticleMediaGrid::SplatParticle(const Mathematics::Vector3& worldPos,
                                      float32 radiusMeters,
                                      float32 density,
                                      const Mathematics::Vector3& albedo,
                                      float32 temperatureKelvin)
{
    if (radiusMeters <= 1.0e-4f || density <= 0.0f || m_Density.empty())
    {
        return;
    }

    const Mathematics::Vector3 ext = m_Params.BoundsMax - m_Params.BoundsMin;
    if (ext.x <= 1.0e-4f || ext.y <= 1.0e-4f || ext.z <= 1.0e-4f)
    {
        return;
    }

    const float32 dx = ext.x / static_cast<float32>(m_Params.ResX);
    const float32 dy = ext.y / static_cast<float32>(m_Params.ResY);
    const float32 dz = ext.z / static_cast<float32>(m_Params.ResZ);

    auto clampRange = [&](float32 minCoord, float32 maxCoord, float32 bMin, float32 step, uint32 res,
                          uint32& outLo, uint32& outHi) -> bool
    {
        const int32 lo = static_cast<int32>(std::floor((minCoord - bMin) / step));
        const int32 hi = static_cast<int32>(std::floor((maxCoord - bMin) / step));
        if (hi < 0 || lo >= static_cast<int32>(res))
        {
            return false;
        }
        outLo = static_cast<uint32>(std::max(0, lo));
        outHi = static_cast<uint32>(std::min(static_cast<int32>(res) - 1, hi));
        return true;
    };

    uint32 x0 = 0, x1 = 0, y0 = 0, y1 = 0, z0 = 0, z1 = 0;
    if (!clampRange(worldPos.x - radiusMeters, worldPos.x + radiusMeters, m_Params.BoundsMin.x, dx, m_Params.ResX, x0, x1) ||
        !clampRange(worldPos.y - radiusMeters, worldPos.y + radiusMeters, m_Params.BoundsMin.y, dy, m_Params.ResY, y0, y1) ||
        !clampRange(worldPos.z - radiusMeters, worldPos.z + radiusMeters, m_Params.BoundsMin.z, dz, m_Params.ResZ, z0, z1))
    {
        return;
    }

    Mathematics::Vector3 effectiveColor = albedo;
    if (temperatureKelvin >= 800.0f)
    {
        const Mathematics::Vector3 bb = BlackbodyColorKelvin(temperatureKelvin);
        const float32 tempNorm = std::clamp((temperatureKelvin - 800.0f) / 1500.0f, 0.25f, 4.0f);
        effectiveColor = albedo + bb * tempNorm;
    }

    const float32 invRadSq = 1.0f / (radiusMeters * radiusMeters);
    for (uint32 z = z0; z <= z1; ++z)
    {
        const float32 wz = m_Params.BoundsMin.z + (static_cast<float32>(z) + 0.5f) * dz;
        for (uint32 y = y0; y <= y1; ++y)
        {
            const float32 wy = m_Params.BoundsMin.y + (static_cast<float32>(y) + 0.5f) * dy;
            for (uint32 x = x0; x <= x1; ++x)
            {
                const float32 wx = m_Params.BoundsMin.x + (static_cast<float32>(x) + 0.5f) * dx;
                const Mathematics::Vector3 delta{wx - worldPos.x, wy - worldPos.y, wz - worldPos.z};
                const float32 r2 = delta.LengthSquared() * invRadSq;
                if (r2 < 1.0f)
                {
                    const float32 falloff = (1.0f - r2) * (1.0f - r2);
                    const float32 contrib = density * falloff;
                    const size_t idx = VoxelIndex(x, y, z);
                    m_Density[idx] += contrib;
                    m_WeightedAlbedo[idx] = m_WeightedAlbedo[idx] + effectiveColor * contrib;
                }
            }
        }
    }
}

Mathematics::Vector3 ParticleMediaGrid::BlackbodyColorKelvin(float32 kelvin)
{
    // Tanner Helland analytic Planckian fit converted from sRGB to approx linear RGB.
    const float32 t = std::clamp(kelvin, 1000.0f, 12000.0f) * 0.01f;
    float32 r = 255.0f;
    float32 g = 0.0f;
    float32 b = 0.0f;
    if (t <= 66.0f)
    {
        r = 255.0f;
        g = 99.4708025861f * std::log(std::max(t, 1.0f)) - 161.1195681661f;
        b = (t <= 19.0f) ? 0.0f : (138.5177312231f * std::log(std::max(t - 10.0f, 1.0f)) - 305.0447927307f);
    }
    else
    {
        r = 329.698727446f * std::pow(t - 60.0f, -0.1332047592f);
        g = 288.1221695283f * std::pow(t - 60.0f, -0.0755148492f);
        b = 255.0f;
    }
    auto srgbToLin = [](float32 c)
    {
        const float32 s = std::clamp(c / 255.0f, 0.0f, 1.0f);
        return std::pow(s, 2.2f);
    };
    return Mathematics::Vector3{srgbToLin(r), srgbToLin(g), srgbToLin(b)};
}

float32 ParticleMediaGrid::TotalDensity() const
{
    float32 sum = 0.0f;
    for (float32 d : m_Density)
        sum += d;
    return sum;
}

float32 ParticleMediaGrid::SampleDensity(const Mathematics::Vector3& worldPos) const
{
    const Mathematics::Vector3 ext = m_Params.BoundsMax - m_Params.BoundsMin;
    if (ext.x <= 1.0e-4f || ext.y <= 1.0e-4f || ext.z <= 1.0e-4f)
    {
        return 0.0f;
    }
    const float32 fx = (worldPos.x - m_Params.BoundsMin.x) / ext.x * static_cast<float32>(m_Params.ResX) - 0.5f;
    const float32 fy = (worldPos.y - m_Params.BoundsMin.y) / ext.y * static_cast<float32>(m_Params.ResY) - 0.5f;
    const float32 fz = (worldPos.z - m_Params.BoundsMin.z) / ext.z * static_cast<float32>(m_Params.ResZ) - 0.5f;
    if (fx < -0.5f || fx > static_cast<float32>(m_Params.ResX) - 0.5f ||
        fy < -0.5f || fy > static_cast<float32>(m_Params.ResY) - 0.5f ||
        fz < -0.5f || fz > static_cast<float32>(m_Params.ResZ) - 0.5f)
    {
        return 0.0f;
    }

    const uint32 x0 = static_cast<uint32>(std::clamp(static_cast<int32>(std::floor(fx)), 0, static_cast<int32>(m_Params.ResX) - 1));
    const uint32 y0 = static_cast<uint32>(std::clamp(static_cast<int32>(std::floor(fy)), 0, static_cast<int32>(m_Params.ResY) - 1));
    const uint32 z0 = static_cast<uint32>(std::clamp(static_cast<int32>(std::floor(fz)), 0, static_cast<int32>(m_Params.ResZ) - 1));
    const uint32 x1 = std::min(x0 + 1u, m_Params.ResX - 1u);
    const uint32 y1 = std::min(y0 + 1u, m_Params.ResY - 1u);
    const uint32 z1 = std::min(z0 + 1u, m_Params.ResZ - 1u);

    const float32 tx = Math::Clamp01(fx - static_cast<float32>(x0));
    const float32 ty = Math::Clamp01(fy - static_cast<float32>(y0));
    const float32 tz = Math::Clamp01(fz - static_cast<float32>(z0));

    const float32 d00 = Math::Lerp(m_Density[VoxelIndex(x0, y0, z0)], m_Density[VoxelIndex(x1, y0, z0)], tx);
    const float32 d10 = Math::Lerp(m_Density[VoxelIndex(x0, y1, z0)], m_Density[VoxelIndex(x1, y1, z0)], tx);
    const float32 d01 = Math::Lerp(m_Density[VoxelIndex(x0, y0, z1)], m_Density[VoxelIndex(x1, y0, z1)], tx);
    const float32 d11 = Math::Lerp(m_Density[VoxelIndex(x0, y1, z1)], m_Density[VoxelIndex(x1, y1, z1)], tx);
    return Math::Lerp(Math::Lerp(d00, d10, ty), Math::Lerp(d01, d11, ty), tz);
}

Mathematics::Vector3 ParticleMediaGrid::SampleAlbedo(const Mathematics::Vector3& worldPos) const
{
    const Mathematics::Vector3 ext = m_Params.BoundsMax - m_Params.BoundsMin;
    if (ext.x <= 1.0e-4f || ext.y <= 1.0e-4f || ext.z <= 1.0e-4f)
    {
        return Mathematics::Vector3{1.0f, 1.0f, 1.0f};
    }
    const int32 ix = std::clamp(static_cast<int32>((worldPos.x - m_Params.BoundsMin.x) / ext.x * static_cast<float32>(m_Params.ResX)), 0, static_cast<int32>(m_Params.ResX) - 1);
    const int32 iy = std::clamp(static_cast<int32>((worldPos.y - m_Params.BoundsMin.y) / ext.y * static_cast<float32>(m_Params.ResY)), 0, static_cast<int32>(m_Params.ResY) - 1);
    const int32 iz = std::clamp(static_cast<int32>((worldPos.z - m_Params.BoundsMin.z) / ext.z * static_cast<float32>(m_Params.ResZ)), 0, static_cast<int32>(m_Params.ResZ) - 1);
    const size_t idx = VoxelIndex(static_cast<uint32>(ix), static_cast<uint32>(iy), static_cast<uint32>(iz));
    const float32 d = m_Density[idx];
    if (d <= 1.0e-5f)
    {
        return Mathematics::Vector3{1.0f, 1.0f, 1.0f};
    }
    return m_WeightedAlbedo[idx] * (1.0f / d);
}

ParticleMediaRaymarchResult ParticleMediaGrid::RaymarchMedia(const Mathematics::Vector3& rayOrigin,
                                                             const Mathematics::Vector3& rayDir,
                                                             float32 maxDistance,
                                                             const Mathematics::Vector3& dirToLight,
                                                             const Mathematics::Vector3& lightRadiance) const
{
    ParticleMediaRaymarchResult out{};
    const float32 dirLen = rayDir.Length();
    if (dirLen <= 1.0e-6f || maxDistance <= 0.0f)
    {
        return out;
    }

    const Mathematics::Vector3 dir = rayDir * (1.0f / dirLen);
    const Mathematics::Vector3 lightDir = dirToLight.NormalizeOr({0.0f, 1.0f, 0.0f});

    // Intersect ray with media AABB
    float32 tMin = 0.0f;
    float32 tMax = maxDistance;
    for (int axis = 0; axis < 3; ++axis)
    {
        const float32 o = (&rayOrigin.x)[axis];
        const float32 d = (&dir.x)[axis];
        const float32 b0 = (&m_Params.BoundsMin.x)[axis];
        const float32 b1 = (&m_Params.BoundsMax.x)[axis];
        if (std::abs(d) < 1.0e-7f)
        {
            if (o < b0 || o > b1) return out;
        }
        else
        {
            float32 t0 = (b0 - o) / d;
            float32 t1 = (b1 - o) / d;
            if (t0 > t1) std::swap(t0, t1);
            tMin = std::max(tMin, t0);
            tMax = std::min(tMax, t1);
            if (tMax <= tMin) return out;
        }
    }

    const uint32 steps = std::clamp(m_Params.RaymarchSteps, 4u, 256u);
    const float32 dt = (tMax - tMin) / static_cast<float32>(steps);
    const float32 cosTheta = Mathematics::Vector3::Dot(dir, lightDir);
    const float32 phase = HenyeyGreensteinPhase(cosTheta, m_Params.HenyeyGreensteinG);
    const float32 sigmaT = std::max(m_Params.ExtinctionCoeff, 0.0f);
    const float32 sigmaS = sigmaT * Math::Clamp01(m_Params.ScatteringAlbedo);

    float32 T = 1.0f;
    Mathematics::Vector3 L{0.0f, 0.0f, 0.0f};

    for (uint32 s = 0; s < steps; ++s)
    {
        const float32 t = tMin + (static_cast<float32>(s) + 0.5f) * dt;
        const Mathematics::Vector3 pos = rayOrigin + dir * t;
        const float32 density = SampleDensity(pos);
        if (density <= 1.0e-5f)
        {
            continue;
        }

        // Light shadow transmittance along 6 short shadow march steps toward light
        float32 lightOpticalDepth = 0.0f;
        const float32 shadowStepLen = dt * 1.5f;
        for (uint32 ls = 1; ls <= 6u; ++ls)
        {
            const Mathematics::Vector3 lPos = pos + lightDir * (static_cast<float32>(ls) * shadowStepLen);
            lightOpticalDepth += SampleDensity(lPos) * sigmaT * shadowStepLen;
        }
        const float32 lightTransmittance = std::exp(-lightOpticalDepth);

        const Mathematics::Vector3 albedo = SampleAlbedo(pos);
        const Mathematics::Vector3 litAlbedo{
            albedo.x * lightRadiance.x,
            albedo.y * lightRadiance.y,
            albedo.z * lightRadiance.z};
        const Mathematics::Vector3 scatterSample =
            litAlbedo * (phase * sigmaS * density * lightTransmittance);

        const float32 stepTransmittance = std::exp(-density * sigmaT * dt);
        if (sigmaT * density > 1.0e-5f)
        {
            const Mathematics::Vector3 integScatter = scatterSample * ((1.0f - stepTransmittance) / (sigmaT * density));
            L = L + integScatter * T;
        }
        T *= stepTransmittance;
        if (T < 1.0e-3f)
        {
            T = 0.0f;
            break;
        }
    }

    out.InScatteredRadiance = L;
    out.Transmittance = T;
    return out;
}

} // namespace Rendering
} // namespace GameEngine
