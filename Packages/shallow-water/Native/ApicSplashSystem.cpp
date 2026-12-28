#include "ApicSplashSystem.h"

#include "Mathematics/Interpolation.h"
#include "Ocean/ShallowWaterSimulation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace GameEngine::ShallowWater
{
namespace
{

constexpr float kMinMass = 1.0e-10f;
constexpr float kMinVolume = 1.0e-12f;
constexpr float kFourThirdsPi = 4.0f * std::numbers::pi_v<float> / 3.0f;
constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;

constexpr std::array<std::pair<int, int>, 4> kOrthoOffsets{{
    {1, 0},
    {-1, 0},
    {0, 1},
    {0, -1},
}};

struct BsplineWeights
{
    int BaseX = 0;
    int BaseY = 0;
    int BaseZ = 0;
    Mathematics::Vector3 WeightsX{};
    Mathematics::Vector3 WeightsY{};
    Mathematics::Vector3 WeightsZ{};
};

void ComputeAxisWeights(float gridCoord, int nodeCount, int& outBase, Mathematics::Vector3& outWeights)
{
    const int maxBase = std::max(0, nodeCount - 3);
    const int base = std::clamp(static_cast<int>(std::floor(gridCoord - 0.5f)), 0, maxBase);
    const float offset = gridCoord - static_cast<float>(base);
    outBase = base;
    outWeights.x = 0.5f * (1.5f - offset) * (1.5f - offset);
    outWeights.y = 0.75f - (offset - 1.0f) * (offset - 1.0f);
    outWeights.z = 0.5f * (offset - 0.5f) * (offset - 0.5f);
}

Mathematics::Matrix3x3 OuterProduct(const Mathematics::Vector3& left, const Mathematics::Vector3& right)
{
    glm::mat3 result(0.0f);
    result[0] = glm::vec3(left.x * right.x, left.y * right.x, left.z * right.x);
    result[1] = glm::vec3(left.x * right.y, left.y * right.y, left.z * right.y);
    result[2] = glm::vec3(left.x * right.z, left.y * right.z, left.z * right.z);
    return Mathematics::Matrix3x3(result);
}

} // namespace

ApicSplashSystem::ApicSplashSystem(const SplashSystemParameters& params)
{
    Configure(params);
}

void ApicSplashSystem::Configure(const SplashSystemParameters& params)
{
    m_Params = params;
    m_Params.WetnessWidth = std::max(m_Params.WetnessWidth, 2);
    m_Params.WetnessHeight = std::max(m_Params.WetnessHeight, 2);
    m_Params.WetnessCellSize = std::max(m_Params.WetnessCellSize, 1.0e-3f);
    m_Params.FluidDensity = std::max(m_Params.FluidDensity, 1.0f);
    m_Params.AirDrag = std::max(m_Params.AirDrag, 0.0f);
    m_Params.MaxDroplets = std::max<std::size_t>(m_Params.MaxDroplets, 1u);
    m_Params.DefaultCrownDropletCount = std::max(m_Params.DefaultCrownDropletCount, 2u);
    m_Params.SplashVolumeFraction = Math::Clamp01(m_Params.SplashVolumeFraction);
    m_Params.UpwardMomentumTransfer = std::max(m_Params.UpwardMomentumTransfer, 0.0f);
    m_Params.HorizontalMomentumTransfer = std::max(m_Params.HorizontalMomentumTransfer, 0.0f);
    m_Params.MaxDropletAge = std::max(m_Params.MaxDropletAge, 0.1f);
    m_Params.ApicCoherenceBlend = Math::Clamp01(m_Params.ApicCoherenceBlend);
    m_Params.ApicCellSize = std::max(m_Params.ApicCellSize, 1.0e-3f);
    m_Params.ApicGridResolution = std::max(m_Params.ApicGridResolution, 6);
    m_Params.WetnessEvaporationRate = std::max(m_Params.WetnessEvaporationRate, 0.0f);
    m_Params.WetnessMinThreshold = std::max(m_Params.WetnessMinThreshold, 0.0f);
    m_Params.MaxWetness = std::max(m_Params.MaxWetness, 1.0e-5f);
    m_Params.RivuletFlowRate = std::max(m_Params.RivuletFlowRate, 0.0f);
    m_Params.RivuletRetentionThreshold = std::max(m_Params.RivuletRetentionThreshold, 0.0f);
    m_Params.RivuletChannelStrength = std::max(m_Params.RivuletChannelStrength, 0.0f);

    const std::size_t cellCount =
        static_cast<std::size_t>(m_Params.WetnessWidth) * static_cast<std::size_t>(m_Params.WetnessHeight);
    m_TerrainHeight.assign(cellCount, m_Params.WaterLevelY);
    m_Wetness.assign(cellCount, 0.0f);
    m_WetnessScratch.assign(cellCount, 0.0f);
    m_FlowVelocity.assign(cellCount, Mathematics::Vector2{});

    const std::size_t apicRes = static_cast<std::size_t>(m_Params.ApicGridResolution);
    m_ApicGrid.assign(apicRes * apicRes * apicRes, ApicNode{});
    m_Droplets.clear();
    m_TotalEmittedVolume = 0.0f;
    m_TotalReenteredVolume = 0.0f;
    m_TotalDepositedWetVolume = 0.0f;
    m_TotalEvaporatedVolume = 0.0f;
    m_OverflowRunoffVolume = 0.0f;
}

void ApicSplashSystem::Reset()
{
    ClearDroplets();
    ClearWetness();
    m_TotalEmittedVolume = 0.0f;
    m_TotalReenteredVolume = 0.0f;
    m_TotalDepositedWetVolume = 0.0f;
    m_TotalEvaporatedVolume = 0.0f;
    m_OverflowRunoffVolume = 0.0f;
}

void ApicSplashSystem::ClearDroplets()
{
    m_Droplets.clear();
}

void ApicSplashSystem::ClearWetness()
{
    std::fill(m_Wetness.begin(), m_Wetness.end(), 0.0f);
    std::fill(m_WetnessScratch.begin(), m_WetnessScratch.end(), 0.0f);
    std::fill(m_FlowVelocity.begin(), m_FlowVelocity.end(), Mathematics::Vector2{});
}

void ApicSplashSystem::SetTerrainHeight(int cellX, int cellZ, float height)
{
    if (!IsInsideWetnessGrid(cellX, cellZ))
    {
        return;
    }
    m_TerrainHeight[CellIndex(cellX, cellZ)] = height;
}

void ApicSplashSystem::SetTerrainHeightfield(std::span<const float> heights)
{
    const std::size_t copyCount = std::min(heights.size(), m_TerrainHeight.size());
    for (std::size_t cellIndex = 0u; cellIndex < copyCount; ++cellIndex)
    {
        m_TerrainHeight[cellIndex] = heights[cellIndex];
    }
}

float ApicSplashSystem::GetTerrainHeight(int cellX, int cellZ) const
{
    if (!IsInsideWetnessGrid(cellX, cellZ))
    {
        return m_Params.WaterLevelY;
    }
    return m_TerrainHeight[CellIndex(cellX, cellZ)];
}

float ApicSplashSystem::SampleTerrainHeight(float worldX, float worldZ) const
{
    const float invCell = 1.0f / m_Params.WetnessCellSize;
    const float gx = std::clamp((worldX - m_Params.WetnessOriginXZ.x) * invCell - 0.5f,
                                0.0f, static_cast<float>(m_Params.WetnessWidth - 1));
    const float gz = std::clamp((worldZ - m_Params.WetnessOriginXZ.y) * invCell - 0.5f,
                                0.0f, static_cast<float>(m_Params.WetnessHeight - 1));

    const int x0 = std::clamp(static_cast<int>(std::floor(gx)), 0, m_Params.WetnessWidth - 1);
    const int z0 = std::clamp(static_cast<int>(std::floor(gz)), 0, m_Params.WetnessHeight - 1);
    const int x1 = std::min(x0 + 1, m_Params.WetnessWidth - 1);
    const int z1 = std::min(z0 + 1, m_Params.WetnessHeight - 1);

    const float tx = gx - static_cast<float>(x0);
    const float tz = gz - static_cast<float>(z0);

    const float h00 = m_TerrainHeight[CellIndex(x0, z0)];
    const float h10 = m_TerrainHeight[CellIndex(x1, z0)];
    const float h01 = m_TerrainHeight[CellIndex(x0, z1)];
    const float h11 = m_TerrainHeight[CellIndex(x1, z1)];

    return Math::Lerp(Math::Lerp(h00, h10, tx), Math::Lerp(h01, h11, tx), tz);
}

SplashImpactSummary ApicSplashSystem::TriggerImpact(const SplashImpactDesc& impact)
{
    SplashImpactSummary summary{};
    const float radius = std::max(impact.Radius, 1.0e-3f);
    const float impactMass = std::max(impact.Mass, 1.0e-4f);

    float targetVolume = impact.DisplacedVolume;
    if (targetVolume <= 0.0f)
    {
        targetVolume = kFourThirdsPi * radius * radius * radius * m_Params.SplashVolumeFraction;
    }
    targetVolume = std::max(targetVolume, kMinVolume);
    summary.TargetVolume = targetVolume;

    const std::uint32_t requestedCount =
        (impact.DropletCount > 0u) ? impact.DropletCount : m_Params.DefaultCrownDropletCount;
    const std::uint32_t count = std::max(requestedCount, 2u);

    float verticalImpulse = impact.ImpulseMagnitude;
    if (verticalImpulse <= 0.0f)
    {
        const float downwardSpeed = std::max(-impact.Velocity.y, 0.0f);
        verticalImpulse = (downwardSpeed > 0.0f)
                              ? (impactMass * downwardSpeed)
                              : (impactMass * impact.Velocity.Length());
    }

    const Mathematics::Vector3 targetMomentum{
        m_Params.HorizontalMomentumTransfer * impactMass * impact.Velocity.x,
        m_Params.UpwardMomentumTransfer * verticalImpulse,
        m_Params.HorizontalMomentumTransfer * impactMass * impact.Velocity.z};
    summary.TargetMomentum = targetMomentum;

    const float totalMass = m_Params.FluidDensity * targetVolume;
    const float dropletVolume = targetVolume / static_cast<float>(count);
    const float dropletMass = totalMass / static_cast<float>(count);
    const float dropletRadius = std::cbrt((3.0f * dropletVolume) / (4.0f * std::numbers::pi_v<float>));

    const float crownAngle = std::clamp(impact.CrownAngleRad, 0.1f, 1.45f);
    const float upwardSpeed = targetMomentum.y / totalMass;
    const float radialSpeed = upwardSpeed / std::tan(crownAngle);
    const float meanVx = targetMomentum.x / totalMass;
    const float meanVz = targetMomentum.z / totalMass;

    for (std::uint32_t dropletIndex = 0u; dropletIndex < count; ++dropletIndex)
    {
        if (m_Droplets.size() >= m_Params.MaxDroplets)
        {
            m_OverflowRunoffVolume += dropletVolume;
            continue;
        }

        const float theta = impact.PhaseOffsetRad +
                            kTwoPi * (static_cast<float>(dropletIndex) / static_cast<float>(count));
        const float dirX = std::cos(theta);
        const float dirZ = std::sin(theta);

        SplashCrownDroplet droplet{};
        droplet.Position = Mathematics::Vector3{
            impact.Position.x + radius * dirX,
            impact.Position.y + dropletRadius * 0.5f,
            impact.Position.z + radius * dirZ};
        droplet.Velocity = Mathematics::Vector3{
            meanVx + radialSpeed * dirX,
            upwardSpeed,
            meanVz + radialSpeed * dirZ};
        droplet.Mass = dropletMass;
        droplet.Volume = dropletVolume;
        droplet.Radius = dropletRadius;
        droplet.AzimuthRad = theta;

        m_Droplets.push_back(droplet);
        ++summary.DropletsEmitted;
        summary.EjectedVolume += droplet.Volume;
        summary.EjectedMass += droplet.Mass;
        summary.EjectedMomentum = summary.EjectedMomentum + droplet.Velocity * droplet.Mass;
    }

    m_TotalEmittedVolume += summary.EjectedVolume;
    return summary;
}

SplashImpactSummary ApicSplashSystem::TriggerImpactFromShallowWater(
    const Ocean::ShallowWaterImpact& impact,
    const Ocean::ShallowWaterSimulation& shallowWater,
    const Mathematics::Vector3& waterWorldOrigin)
{
    const float surfaceY = waterWorldOrigin.y +
                           shallowWater.SampleWaveHeightOnlyLocal(impact.X, impact.Z);
    SplashImpactDesc desc{};
    desc.Position = Mathematics::Vector3{waterWorldOrigin.x + impact.X, surfaceY, waterWorldOrigin.z + impact.Z};
    desc.Velocity = Mathematics::Vector3{impact.Bow.Vx, -2.5f * impact.Power, impact.Bow.Vz};
    desc.Radius = std::max(impact.Radius, 0.05f);
    desc.Mass = std::max(0.5f * impact.Power, 0.1f);
    desc.PhaseOffsetRad = impact.Phase;
    return TriggerImpact(desc);
}

float ApicSplashSystem::DepositWetness(const Mathematics::Vector3& worldPosition,
                                       float volume,
                                       float radius)
{
    if (volume <= 0.0f)
    {
        return 0.0f;
    }

    const float cellSize = m_Params.WetnessCellSize;
    const float cellArea = cellSize * cellSize;
    const float effectiveRadius = std::max(radius, cellSize * 0.5f);

    const float gx = (worldPosition.x - m_Params.WetnessOriginXZ.x) / cellSize - 0.5f;
    const float gz = (worldPosition.z - m_Params.WetnessOriginXZ.y) / cellSize - 0.5f;
    const float radiusCells = effectiveRadius / cellSize;

    const int minX = std::max(0, static_cast<int>(std::floor(gx - radiusCells)));
    const int maxX = std::min(m_Params.WetnessWidth - 1, static_cast<int>(std::ceil(gx + radiusCells)));
    const int minZ = std::max(0, static_cast<int>(std::floor(gz - radiusCells)));
    const int maxZ = std::min(m_Params.WetnessHeight - 1, static_cast<int>(std::ceil(gz + radiusCells)));

    if (minX > maxX || minZ > maxZ)
    {
        m_OverflowRunoffVolume += volume;
        return 0.0f;
    }

    float weightSum = 0.0f;
    for (int cellZ = minZ; cellZ <= maxZ; ++cellZ)
    {
        const float distZ = static_cast<float>(cellZ) - gz;
        for (int cellX = minX; cellX <= maxX; ++cellX)
        {
            const float distX = static_cast<float>(cellX) - gx;
            const float normDist = std::sqrt(distX * distX + distZ * distZ) / radiusCells;
            if (normDist < 1.0f)
            {
                const float tent = 1.0f - normDist;
                weightSum += tent * tent;
            }
        }
    }

    if (weightSum <= 1.0e-8f)
    {
        const int clampX = std::clamp(static_cast<int>(std::round(gx)), 0, m_Params.WetnessWidth - 1);
        const int clampZ = std::clamp(static_cast<int>(std::round(gz)), 0, m_Params.WetnessHeight - 1);
        const std::size_t cellIdx = CellIndex(clampX, clampZ);
        const float addedDepth = volume / cellArea;
        const float availableDepth = std::max(0.0f, m_Params.MaxWetness - m_Wetness[cellIdx]);
        const float acceptedDepth = std::min(addedDepth, availableDepth);
        m_Wetness[cellIdx] += acceptedDepth;
        const float acceptedVolume = acceptedDepth * cellArea;
        m_TotalDepositedWetVolume += acceptedVolume;
        m_OverflowRunoffVolume += std::max(0.0f, volume - acceptedVolume);
        return acceptedVolume;
    }

    float totalAcceptedVolume = 0.0f;
    for (int cellZ = minZ; cellZ <= maxZ; ++cellZ)
    {
        const float distZ = static_cast<float>(cellZ) - gz;
        for (int cellX = minX; cellX <= maxX; ++cellX)
        {
            const float distX = static_cast<float>(cellX) - gx;
            const float normDist = std::sqrt(distX * distX + distZ * distZ) / radiusCells;
            if (normDist >= 1.0f)
            {
                continue;
            }
            const float tent = 1.0f - normDist;
            const float cellVolume = volume * ((tent * tent) / weightSum);
            const std::size_t cellIdx = CellIndex(cellX, cellZ);
            const float addedDepth = cellVolume / cellArea;
            const float availableDepth = std::max(0.0f, m_Params.MaxWetness - m_Wetness[cellIdx]);
            const float acceptedDepth = std::min(addedDepth, availableDepth);
            m_Wetness[cellIdx] += acceptedDepth;
            totalAcceptedVolume += acceptedDepth * cellArea;
        }
    }

    m_TotalDepositedWetVolume += totalAcceptedVolume;
    m_OverflowRunoffVolume += std::max(0.0f, volume - totalAcceptedVolume);
    return totalAcceptedVolume;
}

void ApicSplashSystem::Step(float dt,
                            Ocean::ShallowWaterSimulation* shallowWater,
                            const Mathematics::Vector3& waterWorldOrigin)
{
    if (dt <= 0.0f)
    {
        return;
    }

    if (m_Params.EnableApicCoherence && m_Params.ApicCoherenceBlend > 0.0f && m_Droplets.size() >= 2u)
    {
        ApplyApicCoherence();
    }

    StepDroplets(dt, shallowWater, waterWorldOrigin);
    AdvectRivulets(dt);
    DecayWetness(dt);
}

void ApicSplashSystem::DecayWetness(float dt)
{
    if (dt <= 0.0f)
    {
        return;
    }

    const float cellArea = m_Params.WetnessCellSize * m_Params.WetnessCellSize;
    const float retention = std::exp(-m_Params.WetnessEvaporationRate * dt);
    const float minThreshold = m_Params.WetnessMinThreshold;

    for (float& wetness : m_Wetness)
    {
        if (wetness <= 0.0f)
        {
            continue;
        }
        const float before = wetness;
        float after = wetness * retention;
        if (after < minThreshold)
        {
            after = 0.0f;
        }
        wetness = after;
        m_TotalEvaporatedVolume += (before - after) * cellArea;
    }
}

void ApicSplashSystem::AdvectRivulets(float dt)
{
    if (dt <= 0.0f)
    {
        return;
    }

    std::copy(m_Wetness.begin(), m_Wetness.end(), m_WetnessScratch.begin());
    std::fill(m_FlowVelocity.begin(), m_FlowVelocity.end(), Mathematics::Vector2{});

    const int width = m_Params.WetnessWidth;
    const int height = m_Params.WetnessHeight;
    const float invCell = 1.0f / m_Params.WetnessCellSize;
    const float gravityMag = std::abs(m_Params.GravityY);
    const float mobility = m_Params.RivuletFlowRate * gravityMag * invCell * dt;
    const float threshold = m_Params.RivuletRetentionThreshold;
    const float channelStrength = m_Params.RivuletChannelStrength;

    for (int cellZ = 0; cellZ < height; ++cellZ)
    {
        for (int cellX = 0; cellX < width; ++cellX)
        {
            const std::size_t srcIdx = CellIndex(cellX, cellZ);
            const float srcWet = m_Wetness[srcIdx];
            if (srcWet <= m_Params.WetnessMinThreshold)
            {
                continue;
            }

            const float srcHead = m_TerrainHeight[srcIdx] + srcWet;
            struct DirectionalFlux
            {
                int OffsetX = 0;
                int OffsetZ = 0;
                float Flux = 0.0f;
            };
            std::array<DirectionalFlux, 4> outgoing{};
            float totalOut = 0.0f;

            for (std::size_t dirIndex = 0u; dirIndex < kOrthoOffsets.size(); ++dirIndex)
            {
                const int offX = kOrthoOffsets[dirIndex].first;
                const int offZ = kOrthoOffsets[dirIndex].second;
                const int nx = cellX + offX;
                const int nz = cellZ + offZ;
                if (!IsInsideWetnessGrid(nx, nz))
                {
                    continue;
                }
                const std::size_t dstIdx = CellIndex(nx, nz);
                const float dstHead = m_TerrainHeight[dstIdx] + m_Wetness[dstIdx];
                const float headDrop = srcHead - dstHead - threshold;
                if (headDrop <= 0.0f)
                {
                    continue;
                }
                const float channelBoost = 1.0f + channelStrength * m_Wetness[dstIdx];
                const float flux = headDrop * mobility * srcWet * channelBoost;
                outgoing[dirIndex] = DirectionalFlux{offX, offZ, flux};
                totalOut += flux;
            }

            if (totalOut <= 0.0f)
            {
                continue;
            }

            const float clampScale = (totalOut > srcWet) ? (srcWet / totalOut) : 1.0f;
            Mathematics::Vector2 avgFlow{};

            for (const DirectionalFlux& entry : outgoing)
            {
                const float flux = entry.Flux * clampScale;
                if (flux <= 0.0f)
                {
                    continue;
                }
                const std::size_t dstIdx = CellIndex(cellX + entry.OffsetX, cellZ + entry.OffsetZ);
                m_WetnessScratch[srcIdx] -= flux;
                m_WetnessScratch[dstIdx] += flux;

                const float speed = (flux / srcWet) * (m_Params.WetnessCellSize / dt);
                avgFlow.x += static_cast<float>(entry.OffsetX) * speed;
                avgFlow.y += static_cast<float>(entry.OffsetZ) * speed;
            }

            m_FlowVelocity[srcIdx] = avgFlow;
        }
    }

    for (float& wetness : m_WetnessScratch)
    {
        wetness = std::max(wetness, 0.0f);
    }
    m_Wetness.swap(m_WetnessScratch);
}

float ApicSplashSystem::GetWetness(int cellX, int cellZ) const
{
    if (!IsInsideWetnessGrid(cellX, cellZ))
    {
        return 0.0f;
    }
    return m_Wetness[CellIndex(cellX, cellZ)];
}

float ApicSplashSystem::SampleWetness(float worldX, float worldZ) const
{
    const float invCell = 1.0f / m_Params.WetnessCellSize;
    const float gx = (worldX - m_Params.WetnessOriginXZ.x) * invCell - 0.5f;
    const float gz = (worldZ - m_Params.WetnessOriginXZ.y) * invCell - 0.5f;
    if (gx < -0.5f || gz < -0.5f ||
        gx > static_cast<float>(m_Params.WetnessWidth) - 0.5f ||
        gz > static_cast<float>(m_Params.WetnessHeight) - 0.5f)
    {
        return 0.0f;
    }

    const float clampedX = std::clamp(gx, 0.0f, static_cast<float>(m_Params.WetnessWidth - 1));
    const float clampedZ = std::clamp(gz, 0.0f, static_cast<float>(m_Params.WetnessHeight - 1));
    const int x0 = static_cast<int>(std::floor(clampedX));
    const int z0 = static_cast<int>(std::floor(clampedZ));
    const int x1 = std::min(x0 + 1, m_Params.WetnessWidth - 1);
    const int z1 = std::min(z0 + 1, m_Params.WetnessHeight - 1);
    const float tx = clampedX - static_cast<float>(x0);
    const float tz = clampedZ - static_cast<float>(z0);

    const float w00 = m_Wetness[CellIndex(x0, z0)];
    const float w10 = m_Wetness[CellIndex(x1, z0)];
    const float w01 = m_Wetness[CellIndex(x0, z1)];
    const float w11 = m_Wetness[CellIndex(x1, z1)];
    return Math::Lerp(Math::Lerp(w00, w10, tx), Math::Lerp(w01, w11, tx), tz);
}

Mathematics::Vector2 ApicSplashSystem::GetFlowVelocity(int cellX, int cellZ) const
{
    if (!IsInsideWetnessGrid(cellX, cellZ))
    {
        return Mathematics::Vector2{};
    }
    return m_FlowVelocity[CellIndex(cellX, cellZ)];
}

Mathematics::Vector2 ApicSplashSystem::SampleFlowVelocity(float worldX, float worldZ) const
{
    const float invCell = 1.0f / m_Params.WetnessCellSize;
    const int cellX = static_cast<int>(std::floor((worldX - m_Params.WetnessOriginXZ.x) * invCell));
    const int cellZ = static_cast<int>(std::floor((worldZ - m_Params.WetnessOriginXZ.y) * invCell));
    return GetFlowVelocity(cellX, cellZ);
}

SplashDiagnostics ApicSplashSystem::ComputeDiagnostics() const
{
    SplashDiagnostics diag{};
    diag.ActiveDropletCount = m_Droplets.size();
    diag.TotalEmittedVolume = m_TotalEmittedVolume;
    diag.TotalReenteredVolume = m_TotalReenteredVolume;
    diag.TotalDepositedWetVolume = m_TotalDepositedWetVolume;
    diag.TotalEvaporatedVolume = m_TotalEvaporatedVolume;
    diag.OverflowRunoffVolume = m_OverflowRunoffVolume;

    for (const SplashCrownDroplet& droplet : m_Droplets)
    {
        diag.TotalAirborneVolume += droplet.Volume;
        diag.TotalAirborneMass += droplet.Mass;
        diag.AirborneMomentum = diag.AirborneMomentum + droplet.Velocity * droplet.Mass;
    }

    const float cellArea = m_Params.WetnessCellSize * m_Params.WetnessCellSize;
    for (float wetness : m_Wetness)
    {
        diag.TotalWetnessVolume += wetness * cellArea;
        diag.MaxWetness = std::max(diag.MaxWetness, wetness);
    }

    return diag;
}

std::size_t ApicSplashSystem::CellIndex(int cellX, int cellZ) const
{
    return static_cast<std::size_t>(cellZ) * static_cast<std::size_t>(m_Params.WetnessWidth) +
           static_cast<std::size_t>(cellX);
}

std::size_t ApicSplashSystem::ApicNodeIndex(int cellX, int cellY, int cellZ) const
{
    const std::size_t gridResolution = static_cast<std::size_t>(m_Params.ApicGridResolution);
    return (static_cast<std::size_t>(cellZ) * gridResolution + static_cast<std::size_t>(cellY)) * gridResolution +
           static_cast<std::size_t>(cellX);
}

bool ApicSplashSystem::IsInsideWetnessGrid(int cellX, int cellZ) const
{
    return cellX >= 0 && cellX < m_Params.WetnessWidth &&
           cellZ >= 0 && cellZ < m_Params.WetnessHeight;
}

bool ApicSplashSystem::IsInsideShallowWaterFootprint(
    float localX,
    float localZ,
    const Ocean::ShallowWaterSimulation& shallowWater) const
{
    if (!shallowWater.IsConfigured())
    {
        return false;
    }
    const Mathematics::Vector2 halfExtents = shallowWater.Desc().HalfExtents;
    if (halfExtents.x <= 0.0f || halfExtents.y <= 0.0f)
    {
        return false;
    }
    const float normX = localX / halfExtents.x;
    const float normZ = localZ / halfExtents.y;
    if (shallowWater.Desc().Shape == Components::ShallowWaterShape::Ellipse)
    {
        return (normX * normX + normZ * normZ) <= 1.0f;
    }
    return std::abs(normX) <= 1.0f && std::abs(normZ) <= 1.0f;
}

void ApicSplashSystem::ApplyApicCoherence()
{
    for (ApicNode& node : m_ApicGrid)
    {
        node.Momentum = Mathematics::Vector3{};
        node.Mass = 0.0f;
    }

    Mathematics::Vector3 weightedPos{};
    float totalMass = 0.0f;
    for (const SplashCrownDroplet& droplet : m_Droplets)
    {
        weightedPos = weightedPos + droplet.Position * droplet.Mass;
        totalMass += droplet.Mass;
    }
    if (totalMass <= kMinMass)
    {
        return;
    }

    const int gridResolution = m_Params.ApicGridResolution;
    const float cellSize = m_Params.ApicCellSize;
    const float invCellSize = 1.0f / cellSize;
    const float invInertia = 4.0f * invCellSize * invCellSize;
    const float halfSpan = 0.5f * static_cast<float>(gridResolution - 1) * cellSize;
    const Mathematics::Vector3 origin = (weightedPos / totalMass) - Mathematics::Vector3(halfSpan, halfSpan, halfSpan);
    const float maxCoord = static_cast<float>(gridResolution) - 2.55f;

    auto isInsideWindow = [&origin, invCellSize, maxCoord](const Mathematics::Vector3& pos) -> bool {
        const Mathematics::Vector3 gridPos = (pos - origin) * invCellSize;
        return gridPos.x >= 0.55f && gridPos.x <= maxCoord &&
               gridPos.y >= 0.55f && gridPos.y <= maxCoord &&
               gridPos.z >= 0.55f && gridPos.z <= maxCoord;
    };

    for (const SplashCrownDroplet& droplet : m_Droplets)
    {
        if (!isInsideWindow(droplet.Position))
        {
            continue;
        }
        const Mathematics::Vector3 gridPos = (droplet.Position - origin) * invCellSize;
        BsplineWeights stencil{};
        ComputeAxisWeights(gridPos.x, gridResolution, stencil.BaseX, stencil.WeightsX);
        ComputeAxisWeights(gridPos.y, gridResolution, stencil.BaseY, stencil.WeightsY);
        ComputeAxisWeights(gridPos.z, gridResolution, stencil.BaseZ, stencil.WeightsZ);

        for (int offsetZ = 0; offsetZ < 3; ++offsetZ)
        {
            const int cellZ = stencil.BaseZ + offsetZ;
            const float weightZ = stencil.WeightsZ[static_cast<std::size_t>(offsetZ)];
            for (int offsetY = 0; offsetY < 3; ++offsetY)
            {
                const int cellY = stencil.BaseY + offsetY;
                const float weightYZ = weightZ * stencil.WeightsY[static_cast<std::size_t>(offsetY)];
                for (int offsetX = 0; offsetX < 3; ++offsetX)
                {
                    const int cellX = stencil.BaseX + offsetX;
                    const float weight = weightYZ * stencil.WeightsX[static_cast<std::size_t>(offsetX)];
                    const Mathematics::Vector3 nodePos{
                        origin.x + static_cast<float>(cellX) * cellSize,
                        origin.y + static_cast<float>(cellY) * cellSize,
                        origin.z + static_cast<float>(cellZ) * cellSize};
                    const Mathematics::Vector3 deltaPos = nodePos - droplet.Position;
                    ApicNode& node = m_ApicGrid[ApicNodeIndex(cellX, cellY, cellZ)];
                    node.Mass += droplet.Mass * weight;
                    node.Momentum = node.Momentum +
                                    (droplet.Velocity + droplet.AffineVelocity.Transform(deltaPos)) *
                                        (droplet.Mass * weight);
                }
            }
        }
    }

    for (ApicNode& node : m_ApicGrid)
    {
        if (node.Mass > kMinMass)
        {
            node.Momentum = node.Momentum / node.Mass;
        }
        else
        {
            node.Momentum = Mathematics::Vector3{};
        }
    }

    const float blend = m_Params.ApicCoherenceBlend;
    for (SplashCrownDroplet& droplet : m_Droplets)
    {
        if (!isInsideWindow(droplet.Position))
        {
            continue;
        }
        const Mathematics::Vector3 gridPos = (droplet.Position - origin) * invCellSize;
        BsplineWeights stencil{};
        ComputeAxisWeights(gridPos.x, gridResolution, stencil.BaseX, stencil.WeightsX);
        ComputeAxisWeights(gridPos.y, gridResolution, stencil.BaseY, stencil.WeightsY);
        ComputeAxisWeights(gridPos.z, gridResolution, stencil.BaseZ, stencil.WeightsZ);

        Mathematics::Vector3 gridVel{};
        glm::mat3 gridAffine(0.0f);

        for (int offsetZ = 0; offsetZ < 3; ++offsetZ)
        {
            const int cellZ = stencil.BaseZ + offsetZ;
            const float weightZ = stencil.WeightsZ[static_cast<std::size_t>(offsetZ)];
            for (int offsetY = 0; offsetY < 3; ++offsetY)
            {
                const int cellY = stencil.BaseY + offsetY;
                const float weightYZ = weightZ * stencil.WeightsY[static_cast<std::size_t>(offsetY)];
                for (int offsetX = 0; offsetX < 3; ++offsetX)
                {
                    const int cellX = stencil.BaseX + offsetX;
                    const float weight = weightYZ * stencil.WeightsX[static_cast<std::size_t>(offsetX)];
                    const Mathematics::Vector3 nodePos{
                        origin.x + static_cast<float>(cellX) * cellSize,
                        origin.y + static_cast<float>(cellY) * cellSize,
                        origin.z + static_cast<float>(cellZ) * cellSize};
                    const Mathematics::Vector3 nodeVel = m_ApicGrid[ApicNodeIndex(cellX, cellY, cellZ)].Momentum;
                    const Mathematics::Vector3 deltaPos = nodePos - droplet.Position;
                    gridVel = gridVel + nodeVel * weight;
                    gridAffine += (invInertia * weight) * OuterProduct(nodeVel, deltaPos).GetGLM();
                }
            }
        }

        droplet.Velocity = droplet.Velocity * (1.0f - blend) + gridVel * blend;
        droplet.AffineVelocity = Mathematics::Matrix3x3(
            (1.0f - blend) * droplet.AffineVelocity.GetGLM() + blend * gridAffine);
    }
}

void ApicSplashSystem::StepDroplets(float dt,
                                    Ocean::ShallowWaterSimulation* shallowWater,
                                    const Mathematics::Vector3& waterWorldOrigin)
{
    const float dragFactor = std::exp(-m_Params.AirDrag * dt);
    const Mathematics::Vector3 gravity{0.0f, m_Params.GravityY, 0.0f};
    std::size_t liveCount = 0u;

    for (std::size_t dropletIndex = 0u; dropletIndex < m_Droplets.size(); ++dropletIndex)
    {
        SplashCrownDroplet droplet = m_Droplets[dropletIndex];
        droplet.Age += dt;

        const Mathematics::Vector3 accel = gravity;
        droplet.Position = droplet.Position + droplet.Velocity * dt + accel * (0.5f * dt * dt);
        droplet.Velocity = (droplet.Velocity + accel * dt) * dragFactor;

        const float localX = droplet.Position.x - waterWorldOrigin.x;
        const float localZ = droplet.Position.z - waterWorldOrigin.z;
        const bool overWater = (shallowWater != nullptr) &&
                               IsInsideShallowWaterFootprint(localX, localZ, *shallowWater);
        const float waterY = overWater
                                 ? (waterWorldOrigin.y + shallowWater->SampleWaveHeightOnlyLocal(localX, localZ))
                                 : m_Params.WaterLevelY;
        const float terrainY = SampleTerrainHeight(droplet.Position.x, droplet.Position.z);

        const bool hitTerrain = (droplet.Position.y <= terrainY) && (!overWater || terrainY >= waterY);
        if (hitTerrain)
        {
            DepositWetness(droplet.Position, droplet.Volume, std::max(droplet.Radius * 2.0f, m_Params.WetnessCellSize));
            continue;
        }

        const bool hitWater = overWater && (droplet.Position.y <= waterY) && (droplet.Velocity.y < 0.0f);
        if (hitWater)
        {
            const float impactSpeed = std::clamp(droplet.Velocity.y, -4.0f, -0.05f);
            const float pushRadius = std::max(0.025f, droplet.Radius * 3.5f);
            const float foamAir = std::clamp(std::abs(impactSpeed) * 0.25f, 0.05f, 0.6f);
            shallowWater->Push(localX, localZ, pushRadius, impactSpeed, foamAir);
            m_TotalReenteredVolume += droplet.Volume;
            continue;
        }

        if (droplet.Age >= m_Params.MaxDropletAge)
        {
            DepositWetness(droplet.Position, droplet.Volume, m_Params.WetnessCellSize);
            continue;
        }

        m_Droplets[liveCount++] = droplet;
    }

    m_Droplets.resize(liveCount);
}

} // namespace GameEngine::ShallowWater
