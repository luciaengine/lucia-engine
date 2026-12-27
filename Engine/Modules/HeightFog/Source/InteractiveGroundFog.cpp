#include "HeightFog/InteractiveGroundFog.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::HeightFog
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kEpsilon = 1.0e-6f;
constexpr float kMaxDeltaTime = 0.1f;

float ClampFinite(float value, float minValue, float maxValue, float fallback)
{
    if (!std::isfinite(value))
        return fallback;
    return std::clamp(value, minValue, maxValue);
}

Mathematics::Vector3 SanitizeColor(const Mathematics::Vector3& color)
{
    return Mathematics::Vector3(
        std::isfinite(color.x) ? std::max(color.x, 0.0f) : 0.0f,
        std::isfinite(color.y) ? std::max(color.y, 0.0f) : 0.0f,
        std::isfinite(color.z) ? std::max(color.z, 0.0f) : 0.0f);
}

float QuinticFade(float t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

float Hash2D(int ix, int iz)
{
    uint32_t h = static_cast<uint32_t>(ix) * 374761393u + static_cast<uint32_t>(iz) * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= (h >> 16u);
    return static_cast<float>(h & 0x00FFFFFFu) / 16777216.0f;
}

float ValueNoise2D(float x, float z)
{
    const float fx = std::floor(x);
    const float fz = std::floor(z);
    const int ix = static_cast<int>(fx);
    const int iz = static_cast<int>(fz);
    const float tx = QuinticFade(x - fx);
    const float tz = QuinticFade(z - fz);

    const float v00 = Hash2D(ix, iz);
    const float v10 = Hash2D(ix + 1, iz);
    const float v01 = Hash2D(ix, iz + 1);
    const float v11 = Hash2D(ix + 1, iz + 1);

    const float x0 = Math::Lerp(v00, v10, tx);
    const float x1 = Math::Lerp(v01, v11, tx);
    return Math::Lerp(x0, x1, tz);
}

float NoisePotential(float worldX, float worldZ, float timeSeconds, float scale, float speed)
{
    const float s = std::max(scale, 1.0e-4f);
    const float drift = timeSeconds * speed;
    const float n0 = ValueNoise2D(worldX * s + drift, worldZ * s - drift * 0.7f);
    const float n1 = ValueNoise2D(worldX * s * 2.03f - drift * 0.5f + 17.3f, worldZ * s * 2.03f + drift * 0.8f + 9.1f);
    return n0 * 0.7f + n1 * 0.3f;
}

float EvaluateHenyeyGreenstein(float cosTheta, float anisotropy)
{
    const float g = ClampFinite(anisotropy, -0.95f, 0.95f, 0.0f);
    const float mu = ClampFinite(cosTheta, -1.0f, 1.0f, 0.0f);
    const float g2 = g * g;
    const float base = std::max(1.0f + g2 - 2.0f * g * mu, 1.0e-4f);
    return (1.0f - g2) / (4.0f * kPi * std::pow(base, 1.5f));
}

InteractiveGroundFogConfig SanitizeConfig(const InteractiveGroundFogConfig& input)
{
    InteractiveGroundFogConfig cfg = input;
    cfg.gridWidth = std::clamp(cfg.gridWidth, 8u, 512u);
    cfg.gridHeight = std::clamp(cfg.gridHeight, 8u, 512u);
    if (!std::isfinite(cfg.worldMin.x) || !std::isfinite(cfg.worldMax.x) || cfg.worldMax.x <= cfg.worldMin.x + 1.0e-3f)
    {
        cfg.worldMin.x = -32.0f;
        cfg.worldMax.x = 32.0f;
    }
    if (!std::isfinite(cfg.worldMin.y) || !std::isfinite(cfg.worldMax.y) || cfg.worldMax.y <= cfg.worldMin.y + 1.0e-3f)
    {
        cfg.worldMin.y = -32.0f;
        cfg.worldMax.y = 32.0f;
    }
    cfg.baseDensity = ClampFinite(cfg.baseDensity, 0.0f, 10.0f, 0.65f);
    cfg.densityRelaxRate = ClampFinite(cfg.densityRelaxRate, 0.0f, 20.0f, 0.35f);
    cfg.velocityDamping = ClampFinite(cfg.velocityDamping, 0.01f, 1.0f, 0.92f);
    cfg.heightDisplacementDamping = ClampFinite(cfg.heightDisplacementDamping, 0.0f, 20.0f, 1.6f);
    cfg.densityDiffusion = ClampFinite(cfg.densityDiffusion, 0.0f, 1.0f, 0.04f);
    cfg.maxSpeed = ClampFinite(cfg.maxSpeed, 0.1f, 500.0f, 25.0f);
    cfg.maxDensity = ClampFinite(cfg.maxDensity, 0.1f, 50.0f, 4.0f);
    cfg.maxDisplacement = ClampFinite(cfg.maxDisplacement, 0.0f, 100.0f, 6.0f);
    cfg.curlNoiseStrength = ClampFinite(cfg.curlNoiseStrength, 0.0f, 50.0f, 0.75f);
    cfg.curlNoiseScale = ClampFinite(cfg.curlNoiseScale, 1.0e-3f, 10.0f, 0.12f);
    cfg.curlNoiseSpeed = ClampFinite(cfg.curlNoiseSpeed, 0.0f, 20.0f, 0.35f);
    cfg.pressureIterations = std::clamp(cfg.pressureIterations, 1u, 256u);
    cfg.fogLayerThickness = ClampFinite(cfg.fogLayerThickness, 0.1f, 200.0f, 2.5f);
    cfg.fogHeightFalloff = ClampFinite(cfg.fogHeightFalloff, 0.01f, 20.0f, 1.15f);
    cfg.extinction = ClampFinite(cfg.extinction, 0.0f, 20.0f, 0.18f);
    cfg.scatteringAlbedo = ClampFinite(cfg.scatteringAlbedo, 0.0f, 1.0f, 0.9f);
    cfg.fogColor = SanitizeColor(cfg.fogColor);
    cfg.lightColor = SanitizeColor(cfg.lightColor);
    cfg.anisotropy = ClampFinite(cfg.anisotropy, -0.95f, 0.95f, 0.45f);
    cfg.raymarchSteps = std::clamp(cfg.raymarchSteps, 1u, 256u);
    cfg.maxRayDistance = ClampFinite(cfg.maxRayDistance, 0.1f, 5000.0f, 120.0f);
    return cfg;
}

} // namespace

InteractiveGroundFogSolver::InteractiveGroundFogSolver(const InteractiveGroundFogConfig& config)
{
    SetConfig(config);
}

void InteractiveGroundFogSolver::SetConfig(const InteractiveGroundFogConfig& config)
{
    m_Config = SanitizeConfig(config);
    m_Width = m_Config.gridWidth;
    m_Height = m_Config.gridHeight;
    m_CellSizeX = (m_Config.worldMax.x - m_Config.worldMin.x) / static_cast<float>(m_Width);
    m_CellSizeZ = (m_Config.worldMax.y - m_Config.worldMin.y) / static_cast<float>(m_Height);
    Reset();
}

void InteractiveGroundFogSolver::Reset()
{
    const size_t count = static_cast<size_t>(m_Width) * static_cast<size_t>(m_Height);
    m_VelocityX.assign(count, 0.0f);
    m_VelocityZ.assign(count, 0.0f);
    m_ScratchX.assign(count, 0.0f);
    m_ScratchZ.assign(count, 0.0f);
    m_Divergence.assign(count, 0.0f);
    m_Pressure.assign(count, 0.0f);
    m_PressureScratch.assign(count, 0.0f);
    m_Density.assign(count, m_Config.baseDensity);
    m_DensityScratch.assign(count, m_Config.baseDensity);
    m_HeightOffset.assign(count, 0.0f);
    m_HeightScratch.assign(count, 0.0f);
    m_TerrainHeight.assign(count, 0.0f);
    m_PendingBursts.clear();
    m_PendingWakes.clear();
    m_Time = 0.0f;
}

bool InteractiveGroundFogSolver::SetTerrainHeights(const std::vector<float>& heights)
{
    if (heights.size() != m_TerrainHeight.size())
        return false;
    for (size_t i = 0; i < heights.size(); ++i)
        m_TerrainHeight[i] = std::isfinite(heights[i]) ? heights[i] : 0.0f;
    return true;
}

void InteractiveGroundFogSolver::SetFlatTerrainHeight(float height)
{
    const float safeHeight = std::isfinite(height) ? height : 0.0f;
    std::fill(m_TerrainHeight.begin(), m_TerrainHeight.end(), safeHeight);
}

void InteractiveGroundFogSolver::EnqueueRadialBurst(const GroundFogRadialBurst& burst)
{
    m_PendingBursts.push_back(burst);
}

void InteractiveGroundFogSolver::EnqueueDragWake(const GroundFogDragWake& wake)
{
    m_PendingWakes.push_back(wake);
}

void InteractiveGroundFogSolver::ApplyRadialBurstImmediate(const GroundFogRadialBurst& burst)
{
    ApplyBurstInternal(burst);
    ClampFields();
}

void InteractiveGroundFogSolver::ApplyDragWakeImmediate(const GroundFogDragWake& wake)
{
    ApplyWakeInternal(wake);
    ClampFields();
}

void InteractiveGroundFogSolver::SetVelocityForTest(uint32_t x, uint32_t z, float vx, float vz)
{
    if (x >= m_Width || z >= m_Height)
        return;
    const size_t idx = Index(x, z);
    m_VelocityX[idx] = std::isfinite(vx) ? vx : 0.0f;
    m_VelocityZ[idx] = std::isfinite(vz) ? vz : 0.0f;
}

Mathematics::Vector2 InteractiveGroundFogSolver::CellToWorld(uint32_t x, uint32_t z) const
{
    return Mathematics::Vector2(
        m_Config.worldMin.x + (static_cast<float>(x) + 0.5f) * m_CellSizeX,
        m_Config.worldMin.y + (static_cast<float>(z) + 0.5f) * m_CellSizeZ);
}

Mathematics::Vector2 InteractiveGroundFogSolver::WorldToGridContinuous(float worldX, float worldZ) const
{
    const float gx = (worldX - m_Config.worldMin.x) / m_CellSizeX - 0.5f;
    const float gz = (worldZ - m_Config.worldMin.y) / m_CellSizeZ - 0.5f;
    return Mathematics::Vector2(gx, gz);
}

float InteractiveGroundFogSolver::SampleBilinear(const std::vector<float>& field, float gridX, float gridZ) const
{
    const float maxX = static_cast<float>(m_Width - 1u);
    const float maxZ = static_cast<float>(m_Height - 1u);
    const float cx = std::clamp(gridX, 0.0f, maxX);
    const float cz = std::clamp(gridZ, 0.0f, maxZ);

    const uint32_t x0 = static_cast<uint32_t>(std::floor(cx));
    const uint32_t z0 = static_cast<uint32_t>(std::floor(cz));
    const uint32_t x1 = std::min(x0 + 1u, m_Width - 1u);
    const uint32_t z1 = std::min(z0 + 1u, m_Height - 1u);
    const float fx = cx - static_cast<float>(x0);
    const float fz = cz - static_cast<float>(z0);

    const float v00 = field[Index(x0, z0)];
    const float v10 = field[Index(x1, z0)];
    const float v01 = field[Index(x0, z1)];
    const float v11 = field[Index(x1, z1)];

    const float a = Math::Lerp(v00, v10, fx);
    const float b = Math::Lerp(v01, v11, fx);
    return Math::Lerp(a, b, fz);
}

Mathematics::Vector2 InteractiveGroundFogSolver::SampleCurlNoiseVelocity(
    float worldX,
    float worldZ,
    float timeSeconds) const
{
    const float eps = 0.25f;
    const float pZp = NoisePotential(worldX, worldZ + eps, timeSeconds, m_Config.curlNoiseScale, m_Config.curlNoiseSpeed);
    const float pZm = NoisePotential(worldX, worldZ - eps, timeSeconds, m_Config.curlNoiseScale, m_Config.curlNoiseSpeed);
    const float pXp = NoisePotential(worldX + eps, worldZ, timeSeconds, m_Config.curlNoiseScale, m_Config.curlNoiseSpeed);
    const float pXm = NoisePotential(worldX - eps, worldZ, timeSeconds, m_Config.curlNoiseScale, m_Config.curlNoiseSpeed);

    // Divergence-free curl of scalar stream function psi: (dpsi/dz, -dpsi/dx).
    const float invTwoEps = 0.5f / eps;
    const float vx = (pZp - pZm) * invTwoEps * m_Config.curlNoiseStrength;
    const float vz = -(pXp - pXm) * invTwoEps * m_Config.curlNoiseStrength;
    return Mathematics::Vector2(vx, vz);
}

void InteractiveGroundFogSolver::ApplyCurlAmbientDrift(float deltaTime)
{
    const float blend = 1.0f - std::exp(-deltaTime * 1.25f);
    for (uint32_t z = 0; z < m_Height; ++z)
    {
        for (uint32_t x = 0; x < m_Width; ++x)
        {
            const Mathematics::Vector2 wp = CellToWorld(x, z);
            const Mathematics::Vector2 curl = SampleCurlNoiseVelocity(wp.x, wp.y, m_Time);
            const float targetX = m_Config.ambientWind.x + curl.x;
            const float targetZ = m_Config.ambientWind.y + curl.y;
            const size_t idx = Index(x, z);
            m_VelocityX[idx] += (targetX - m_VelocityX[idx]) * blend;
            m_VelocityZ[idx] += (targetZ - m_VelocityZ[idx]) * blend;
        }
    }
}

void InteractiveGroundFogSolver::ApplyBurstInternal(const GroundFogRadialBurst& burst)
{
    const float radius = std::max(burst.radius, 0.1f);
    const float radiusSq = radius * radius;
    const float clearing = ClampFinite(burst.densityClearing, 0.0f, 1.0f, 0.0f);
    const float velStrength = std::isfinite(burst.velocityStrength) ? burst.velocityStrength : 0.0f;
    const float lift = std::isfinite(burst.verticalLift) ? burst.verticalLift : 0.0f;

    for (uint32_t z = 0; z < m_Height; ++z)
    {
        for (uint32_t x = 0; x < m_Width; ++x)
        {
            const Mathematics::Vector2 wp = CellToWorld(x, z);
            const float dx = wp.x - burst.worldPosition.x;
            const float dz = wp.y - burst.worldPosition.y;
            const float distSq = dx * dx + dz * dz;
            if (distSq >= radiusSq)
                continue;

            const float normDistSq = distSq / radiusSq;
            const float normDist = std::sqrt(normDistSq);
            const float falloff = 1.0f - normDistSq;
            const float kernel = falloff * falloff;
            const size_t idx = Index(x, z);

            if (normDist > 1.0e-4f)
            {
                const float invDist = 1.0f / std::sqrt(distSq);
                const float impulse = velStrength * kernel * (0.35f + 0.65f * normDist);
                m_VelocityX[idx] += dx * invDist * impulse;
                m_VelocityZ[idx] += dz * invDist * impulse;
            }

            m_Density[idx] *= (1.0f - clearing * kernel);
            // Rim puff peaks slightly outward from the burst core.
            const float rimKernel = 4.0f * normDist * (1.0f - normDist) * falloff;
            m_HeightOffset[idx] += lift * rimKernel;
        }
    }
}

void InteractiveGroundFogSolver::ApplyWakeInternal(const GroundFogDragWake& wake)
{
    const float radius = std::max(wake.radius, 0.1f);
    const float radiusSq = radius * radius;
    const float speed = wake.velocity.Length();
    if (!std::isfinite(speed) || speed <= kEpsilon)
        return;

    const float dirX = wake.velocity.x / speed;
    const float dirZ = wake.velocity.y / speed;
    const float rightX = -dirZ;
    const float rightZ = dirX;
    const float strength = std::isfinite(wake.strength) ? wake.strength : 0.0f;
    const float clearing = ClampFinite(wake.densityClearing, 0.0f, 1.0f, 0.0f);
    const float lift = std::isfinite(wake.verticalLift) ? wake.verticalLift : 0.0f;

    for (uint32_t z = 0; z < m_Height; ++z)
    {
        for (uint32_t x = 0; x < m_Width; ++x)
        {
            const Mathematics::Vector2 wp = CellToWorld(x, z);
            const float dx = wp.x - wake.worldPosition.x;
            const float dz = wp.y - wake.worldPosition.y;
            const float distSq = dx * dx + dz * dz;
            if (distSq >= radiusSq)
                continue;

            const float normDistSq = distSq / radiusSq;
            const float falloff = 1.0f - normDistSq;
            const float kernel = falloff * falloff;
            const float lateral = (dx * rightX + dz * rightZ) / radius;
            const size_t idx = Index(x, z);

            // Drag forward along wake plus symmetric bow-wave parting to each side.
            const float dragImpulse = speed * strength * kernel;
            const float sideParting = lateral * speed * strength * kernel * 0.75f;
            m_VelocityX[idx] += dirX * dragImpulse + rightX * sideParting;
            m_VelocityZ[idx] += dirZ * dragImpulse + rightZ * sideParting;

            m_Density[idx] *= (1.0f - clearing * kernel);
            m_HeightOffset[idx] += lift * kernel * std::abs(lateral) * 1.6f;
        }
    }
}

void InteractiveGroundFogSolver::AdvectVelocities(float deltaTime)
{
    for (uint32_t z = 0; z < m_Height; ++z)
    {
        for (uint32_t x = 0; x < m_Width; ++x)
        {
            const size_t idx = Index(x, z);
            const Mathematics::Vector2 wp = CellToWorld(x, z);
            const float backX = wp.x - m_VelocityX[idx] * deltaTime;
            const float backZ = wp.y - m_VelocityZ[idx] * deltaTime;
            const Mathematics::Vector2 gc = WorldToGridContinuous(backX, backZ);
            m_ScratchX[idx] = SampleBilinear(m_VelocityX, gc.x, gc.y);
            m_ScratchZ[idx] = SampleBilinear(m_VelocityZ, gc.x, gc.y);
        }
    }
    m_VelocityX.swap(m_ScratchX);
    m_VelocityZ.swap(m_ScratchZ);
}

void InteractiveGroundFogSolver::EnforceBoundaryConditions()
{
    // Zero normal velocity along outer domain walls so fluid stays contained.
    for (uint32_t x = 0; x < m_Width; ++x)
    {
        m_VelocityZ[Index(x, 0u)] = 0.0f;
        m_VelocityZ[Index(x, m_Height - 1u)] = 0.0f;
    }
    for (uint32_t z = 0; z < m_Height; ++z)
    {
        m_VelocityX[Index(0u, z)] = 0.0f;
        m_VelocityX[Index(m_Width - 1u, z)] = 0.0f;
    }
}

void InteractiveGroundFogSolver::ComputeDivergenceField()
{
    const float invTwoDx = 0.5f / m_CellSizeX;
    const float invTwoDz = 0.5f / m_CellSizeZ;

    for (uint32_t z = 0; z < m_Height; ++z)
    {
        const uint32_t zm = (z > 0u) ? (z - 1u) : 0u;
        const uint32_t zp = (z + 1u < m_Height) ? (z + 1u) : (m_Height - 1u);
        for (uint32_t x = 0; x < m_Width; ++x)
        {
            const uint32_t xm = (x > 0u) ? (x - 1u) : 0u;
            const uint32_t xp = (x + 1u < m_Width) ? (x + 1u) : (m_Width - 1u);
            const float dudx = (m_VelocityX[Index(xp, z)] - m_VelocityX[Index(xm, z)]) * invTwoDx;
            const float dvdz = (m_VelocityZ[Index(x, zp)] - m_VelocityZ[Index(x, zm)]) * invTwoDz;
            m_Divergence[Index(x, z)] = dudx + dvdz;
        }
    }
}

void InteractiveGroundFogSolver::ProjectIncompressible(uint32_t iterations)
{
    EnforceBoundaryConditions();
    ComputeDivergenceField();

    const uint32_t iterCount = std::max(iterations, 1u);
    const float invDx2 = 1.0f / (m_CellSizeX * m_CellSizeX);
    const float invDz2 = 1.0f / (m_CellSizeZ * m_CellSizeZ);
    const float invDiag = 1.0f / (2.0f * (invDx2 + invDz2));

    std::fill(m_Pressure.begin(), m_Pressure.end(), 0.0f);

    for (uint32_t iter = 0; iter < iterCount; ++iter)
    {
        for (uint32_t z = 0; z < m_Height; ++z)
        {
            const uint32_t zm = (z > 0u) ? (z - 1u) : 0u;
            const uint32_t zp = (z + 1u < m_Height) ? (z + 1u) : (m_Height - 1u);
            for (uint32_t x = 0; x < m_Width; ++x)
            {
                const uint32_t xm = (x > 0u) ? (x - 1u) : 0u;
                const uint32_t xp = (x + 1u < m_Width) ? (x + 1u) : (m_Width - 1u);
                const float pSumX = (m_Pressure[Index(xm, z)] + m_Pressure[Index(xp, z)]) * invDx2;
                const float pSumZ = (m_Pressure[Index(x, zm)] + m_Pressure[Index(x, zp)]) * invDz2;
                m_PressureScratch[Index(x, z)] = (pSumX + pSumZ - m_Divergence[Index(x, z)]) * invDiag;
            }
        }
        m_Pressure.swap(m_PressureScratch);
    }

    // Subtract pressure gradient to yield a divergence-free velocity field.
    const float invTwoDx = 0.5f / m_CellSizeX;
    const float invTwoDz = 0.5f / m_CellSizeZ;
    for (uint32_t z = 0; z < m_Height; ++z)
    {
        const uint32_t zm = (z > 0u) ? (z - 1u) : 0u;
        const uint32_t zp = (z + 1u < m_Height) ? (z + 1u) : (m_Height - 1u);
        for (uint32_t x = 0; x < m_Width; ++x)
        {
            const uint32_t xm = (x > 0u) ? (x - 1u) : 0u;
            const uint32_t xp = (x + 1u < m_Width) ? (x + 1u) : (m_Width - 1u);
            const size_t idx = Index(x, z);
            if (x > 0u && x + 1u < m_Width)
                m_VelocityX[idx] -= (m_Pressure[Index(xp, z)] - m_Pressure[Index(xm, z)]) * invTwoDx;
            if (z > 0u && z + 1u < m_Height)
                m_VelocityZ[idx] -= (m_Pressure[Index(x, zp)] - m_Pressure[Index(x, zm)]) * invTwoDz;
        }
    }

    EnforceBoundaryConditions();
    ComputeDivergenceField();
}

void InteractiveGroundFogSolver::AdvectScalars(float deltaTime)
{
    const float relaxAlpha = 1.0f - std::exp(-m_Config.densityRelaxRate * deltaTime);
    const float heightDecay = std::exp(-m_Config.heightDisplacementDamping * deltaTime);
    const float diffusion = std::clamp(m_Config.densityDiffusion * deltaTime, 0.0f, 0.2f);

    for (uint32_t z = 0; z < m_Height; ++z)
    {
        for (uint32_t x = 0; x < m_Width; ++x)
        {
            const size_t idx = Index(x, z);
            const Mathematics::Vector2 wp = CellToWorld(x, z);
            const float backX = wp.x - m_VelocityX[idx] * deltaTime;
            const float backZ = wp.y - m_VelocityZ[idx] * deltaTime;
            const Mathematics::Vector2 gc = WorldToGridContinuous(backX, backZ);

            m_DensityScratch[idx] = SampleBilinear(m_Density, gc.x, gc.y);
            m_HeightScratch[idx] = SampleBilinear(m_HeightOffset, gc.x, gc.y) * heightDecay;
        }
    }

    for (uint32_t z = 0; z < m_Height; ++z)
    {
        const uint32_t zm = (z > 0u) ? (z - 1u) : 0u;
        const uint32_t zp = (z + 1u < m_Height) ? (z + 1u) : (m_Height - 1u);
        for (uint32_t x = 0; x < m_Width; ++x)
        {
            const uint32_t xm = (x > 0u) ? (x - 1u) : 0u;
            const uint32_t xp = (x + 1u < m_Width) ? (x + 1u) : (m_Width - 1u);
            const size_t idx = Index(x, z);
            const float center = m_DensityScratch[idx];
            const float avg = 0.25f * (
                m_DensityScratch[Index(xm, z)] + m_DensityScratch[Index(xp, z)]
                + m_DensityScratch[Index(x, zm)] + m_DensityScratch[Index(x, zp)]);
            const float diffused = Math::Lerp(center, avg, diffusion);
            m_Density[idx] = diffused + (m_Config.baseDensity - diffused) * relaxAlpha;
            m_HeightOffset[idx] = m_HeightScratch[idx];
        }
    }
}

void InteractiveGroundFogSolver::ClampFields()
{
    const float maxSpeedSq = m_Config.maxSpeed * m_Config.maxSpeed;
    for (size_t i = 0; i < m_VelocityX.size(); ++i)
    {
        float vx = std::isfinite(m_VelocityX[i]) ? m_VelocityX[i] : 0.0f;
        float vz = std::isfinite(m_VelocityZ[i]) ? m_VelocityZ[i] : 0.0f;
        const float speedSq = vx * vx + vz * vz;
        if (speedSq > maxSpeedSq)
        {
            const float scale = m_Config.maxSpeed / std::sqrt(speedSq);
            vx *= scale;
            vz *= scale;
        }
        m_VelocityX[i] = vx;
        m_VelocityZ[i] = vz;
        m_Density[i] = ClampFinite(m_Density[i], 0.0f, m_Config.maxDensity, m_Config.baseDensity);
        m_HeightOffset[i] = ClampFinite(m_HeightOffset[i], -m_Config.maxDisplacement, m_Config.maxDisplacement, 0.0f);
    }
}

void InteractiveGroundFogSolver::Step(float deltaTime)
{
    if (!std::isfinite(deltaTime) || deltaTime <= 0.0f)
        return;

    const float dt = std::min(deltaTime, kMaxDeltaTime);
    m_Time += dt;

    ApplyCurlAmbientDrift(dt);

    for (const GroundFogRadialBurst& burst : m_PendingBursts)
        ApplyBurstInternal(burst);
    m_PendingBursts.clear();

    for (const GroundFogDragWake& wake : m_PendingWakes)
        ApplyWakeInternal(wake);
    m_PendingWakes.clear();

    // Frame-rate-independent velocity damping.
    const float drag = -std::log(std::clamp(m_Config.velocityDamping, 0.001f, 1.0f));
    const float dampFactor = std::exp(-drag * dt);
    for (size_t i = 0; i < m_VelocityX.size(); ++i)
    {
        m_VelocityX[i] *= dampFactor;
        m_VelocityZ[i] *= dampFactor;
    }

    ClampFields();
    AdvectVelocities(dt);
    ProjectIncompressible(m_Config.pressureIterations);
    AdvectScalars(dt);
    ClampFields();
}

GroundFogCellSample InteractiveGroundFogSolver::SampleState(float worldX, float worldZ) const
{
    GroundFogCellSample sample{};
    if (!std::isfinite(worldX) || !std::isfinite(worldZ))
        return sample;

    const Mathematics::Vector2 gc = WorldToGridContinuous(worldX, worldZ);
    sample.velocity = Mathematics::Vector2(
        SampleBilinear(m_VelocityX, gc.x, gc.y),
        SampleBilinear(m_VelocityZ, gc.x, gc.y));
    sample.density = SampleBilinear(m_Density, gc.x, gc.y);
    sample.heightOffset = SampleBilinear(m_HeightOffset, gc.x, gc.y);
    sample.terrainHeight = SampleBilinear(m_TerrainHeight, gc.x, gc.y);
    return sample;
}

float InteractiveGroundFogSolver::SampleDensityAtWorldPos(const Mathematics::Vector3& worldPosition) const
{
    if (!std::isfinite(worldPosition.x) || !std::isfinite(worldPosition.y) || !std::isfinite(worldPosition.z))
        return 0.0f;

    if (worldPosition.x < m_Config.worldMin.x || worldPosition.x > m_Config.worldMax.x
        || worldPosition.z < m_Config.worldMin.y || worldPosition.z > m_Config.worldMax.y)
    {
        return 0.0f;
    }

    const GroundFogCellSample cell = SampleState(worldPosition.x, worldPosition.z);
    if (cell.density <= 1.0e-5f)
        return 0.0f;

    const float fogSurfaceY = cell.terrainHeight + m_Config.fogBaseHeight + cell.heightOffset;
    const float relHeight = worldPosition.y - fogSurfaceY;
    if (relHeight < -0.5f)
        return 0.0f;

    // Soft entry below ground level prevents hard clipping; exponential decay above terrain hugs contours.
    const float entryMask = (relHeight < 0.0f) ? (1.0f + relHeight * 2.0f) : 1.0f;
    const float effectiveThickness = std::max(m_Config.fogLayerThickness + std::max(cell.heightOffset, 0.0f) * 0.5f, 0.1f);
    const float heightFactor = std::exp(-std::max(relHeight, 0.0f) * m_Config.fogHeightFalloff / effectiveThickness);
    return std::max(cell.density * entryMask * heightFactor, 0.0f);
}

GroundFogRayResult InteractiveGroundFogSolver::EvaluateRaymarch(
    const Mathematics::Vector3& rayOrigin,
    const Mathematics::Vector3& rayDirection,
    float sceneDepthDistance,
    uint32_t stepCountOverride) const
{
    GroundFogRayResult result{};
    if (!std::isfinite(sceneDepthDistance) || sceneDepthDistance <= 0.0f)
        return result;

    const Mathematics::Vector3 dir = rayDirection.NormalizeOrZero();
    if (dir.LengthSquared() <= kEpsilon)
        return result;

    const float maxDist = std::min(sceneDepthDistance, m_Config.maxRayDistance);
    const uint32_t steps = (stepCountOverride > 0u)
        ? std::clamp(stepCountOverride, 1u, 256u)
        : m_Config.raymarchSteps;
    const float stepLen = maxDist / static_cast<float>(steps);

    const Mathematics::Vector3 lightDir = m_Config.lightDirection.NormalizeOrZero();
    const float cosTheta = Mathematics::Vector3::Dot(dir, lightDir);
    const float phase = EvaluateHenyeyGreenstein(cosTheta, m_Config.anisotropy);
    const Mathematics::Vector3 scatterColor =
        m_Config.fogColor * m_Config.scatteringAlbedo + m_Config.lightColor * (phase * m_Config.scatteringAlbedo);

    float transmittance = 1.0f;
    float opticalDepth = 0.0f;
    Mathematics::Vector3 inScattering(0.0f, 0.0f, 0.0f);

    for (uint32_t i = 0; i < steps; ++i)
    {
        const float dist = (static_cast<float>(i) + 0.5f) * stepLen;
        const Mathematics::Vector3 samplePos = rayOrigin + dir * dist;
        const float density = SampleDensityAtWorldPos(samplePos);
        if (density <= 1.0e-5f)
            continue;

        const float stepSigmaT = density * m_Config.extinction;
        const float stepTau = stepSigmaT * stepLen;
        const float stepTrans = std::exp(-stepTau);
        opticalDepth += stepTau;

        const float scatterIntegral = (stepSigmaT > 1.0e-5f) ? (1.0f - stepTrans) : stepTau;
        inScattering = inScattering + scatterColor * (transmittance * scatterIntegral);
        transmittance *= stepTrans;

        if (transmittance < 1.0e-4f)
        {
            transmittance = 0.0f;
            break;
        }
    }

    result.inScattering = SanitizeColor(inScattering);
    result.transmittance = Math::Clamp01(transmittance);
    result.opticalDepth = std::isfinite(opticalDepth) ? std::max(opticalDepth, 0.0f) : 0.0f;
    return result;
}

GroundFogDivergenceStats InteractiveGroundFogSolver::ComputeDivergenceStats() const
{
    GroundFogDivergenceStats stats{};
    if (m_Divergence.empty())
        return stats;

    double sumSq = 0.0;
    double sumSigned = 0.0;
    float maxAbs = 0.0f;

    // Exclude outermost border walls where Dirichlet boundary clamps normal speed.
    uint32_t sampleCount = 0u;
    for (uint32_t z = 1u; z + 1u < m_Height; ++z)
    {
        for (uint32_t x = 1u; x + 1u < m_Width; ++x)
        {
            const float d = m_Divergence[Index(x, z)];
            const float absD = std::abs(d);
            maxAbs = std::max(maxAbs, absD);
            sumSq += static_cast<double>(d) * static_cast<double>(d);
            sumSigned += static_cast<double>(d);
            ++sampleCount;
        }
    }

    if (sampleCount > 0u)
    {
        const double inv = 1.0 / static_cast<double>(sampleCount);
        stats.maxAbsDivergence = maxAbs;
        stats.rmsDivergence = static_cast<float>(std::sqrt(sumSq * inv));
        stats.meanDivergence = static_cast<float>(sumSigned * inv);
    }
    return stats;
}

float InteractiveGroundFogSolver::ComputeTotalDensityMass() const
{
    double mass = 0.0;
    const double cellArea = static_cast<double>(m_CellSizeX) * static_cast<double>(m_CellSizeZ);
    for (float d : m_Density)
        mass += static_cast<double>(d) * cellArea;
    return static_cast<float>(mass);
}

float InteractiveGroundFogSolver::ComputeKineticEnergy() const
{
    double energy = 0.0;
    for (size_t i = 0; i < m_VelocityX.size(); ++i)
    {
        const double vx = m_VelocityX[i];
        const double vz = m_VelocityZ[i];
        energy += 0.5 * (vx * vx + vz * vz);
    }
    return static_cast<float>(energy);
}

} // namespace GameEngine::HeightFog
