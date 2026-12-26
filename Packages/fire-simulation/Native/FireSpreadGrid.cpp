#include "FireSpreadGrid.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace GameEngine::FireSimulation
{
namespace
{

constexpr float kDiagonalInvDist = 0.70710678f;
constexpr float kMaxDiffusionWeight = 0.25f;
constexpr float kMinFuelToBurn = 1.0e-4f;
constexpr float kMinInstanceThreshold = 0.01f;
constexpr float kMaxEmberSpreadRadians = 0.65f;

struct NeighborOffset
{
    int Dx;
    int Dy;
    float InvDist;
    float DirX;
    float DirY;
};

// Precomputed 8-neighbor offsets where (DirX, DirY) points from neighbor toward center cell.
constexpr std::array<NeighborOffset, 8> kNeighbors = {{
    {-1,  0, 1.0f,              1.0f,              0.0f},
    { 1,  0, 1.0f,             -1.0f,              0.0f},
    { 0, -1, 1.0f,              0.0f,              1.0f},
    { 0,  1, 1.0f,              0.0f,             -1.0f},
    {-1, -1, kDiagonalInvDist,  kDiagonalInvDist,  kDiagonalInvDist},
    { 1, -1, kDiagonalInvDist, -kDiagonalInvDist,  kDiagonalInvDist},
    {-1,  1, kDiagonalInvDist,  kDiagonalInvDist, -kDiagonalInvDist},
    { 1,  1, kDiagonalInvDist, -kDiagonalInvDist, -kDiagonalInvDist},
}};

float ClampFinite(float value, float minValue, float maxValue)
{
    if (!std::isfinite(value))
        return minValue;
    return std::clamp(value, minValue, maxValue);
}

std::uint32_t MixHash(std::uint32_t value)
{
    value ^= value >> 16u;
    value *= 0x7feb352du;
    value ^= value >> 15u;
    value *= 0x846ca68bu;
    value ^= value >> 16u;
    return value;
}

float HashToUnitFloat(std::uint32_t hashValue)
{
    constexpr float kInv24Bit = 1.0f / 16777216.0f;
    return static_cast<float>(hashValue >> 8u) * kInv24Bit;
}

} // namespace

FireSpreadGrid::FireSpreadGrid(const FireSpreadConfig& config)
{
    Reset(config);
}

void FireSpreadGrid::SanitizeConfig()
{
    m_Config.Width = std::max(m_Config.Width, 1u);
    m_Config.Height = std::max(m_Config.Height, 1u);
    m_Config.CellSize = std::max(ClampFinite(m_Config.CellSize, 0.05f, 100.0f), 0.05f);
    m_Config.FixedStepSeconds = ClampFinite(m_Config.FixedStepSeconds, 1.0f / 240.0f, 0.25f);
    m_Config.WindVelocity.x = ClampFinite(m_Config.WindVelocity.x, -50.0f, 50.0f);
    m_Config.WindVelocity.y = ClampFinite(m_Config.WindVelocity.y, -50.0f, 50.0f);
    m_Config.HeatDiffusionRate = ClampFinite(m_Config.HeatDiffusionRate, 0.0f, 40.0f);
    m_Config.WindHeatBias = ClampFinite(m_Config.WindHeatBias, 0.0f, 40.0f);
    m_Config.HeatCoolingRate = ClampFinite(m_Config.HeatCoolingRate, 0.0f, 20.0f);
    m_Config.IgnitionTemperature = ClampFinite(m_Config.IgnitionTemperature, 0.05f, kMaxHeat);
    m_Config.BurnRate = ClampFinite(m_Config.BurnRate, 0.0f, 10.0f);
    m_Config.BurnHeatRelease = ClampFinite(m_Config.BurnHeatRelease, 0.0f, 20.0f);
    m_Config.MoistureCoolingFactor = ClampFinite(m_Config.MoistureCoolingFactor, 0.0f, 20.0f);
    m_Config.MoistureEvaporationRate = ClampFinite(m_Config.MoistureEvaporationRate, 0.0f, 10.0f);
    m_Config.ExtinguishMoistureThreshold = ClampFinite(m_Config.ExtinguishMoistureThreshold, 0.05f, 1.0f);
    m_Config.SmokeEmissionRate = ClampFinite(m_Config.SmokeEmissionRate, 0.0f, 20.0f);
    m_Config.SmokeDissipationRate = ClampFinite(m_Config.SmokeDissipationRate, 0.0f, 20.0f);
    m_Config.EmberSpawnChance = ClampFinite(m_Config.EmberSpawnChance, 0.0f, 10.0f);
    m_Config.EmberMinDistanceCells = ClampFinite(m_Config.EmberMinDistanceCells, 1.0f, 64.0f);
    m_Config.EmberMaxDistanceCells =
        std::max(m_Config.EmberMinDistanceCells, ClampFinite(m_Config.EmberMaxDistanceCells, 1.0f, 64.0f));
    m_Config.EmberHeatImpulse = ClampFinite(m_Config.EmberHeatImpulse, 0.0f, kMaxHeat);
}

void FireSpreadGrid::Reset(const FireSpreadConfig& config)
{
    m_Config = config;
    SanitizeConfig();

    const std::size_t cellCount =
        static_cast<std::size_t>(m_Config.Width) * static_cast<std::size_t>(m_Config.Height);
    m_Front.assign(cellCount, FireCell{});
    m_Back.assign(cellCount, FireCell{});
    m_LastEmberEvents.clear();
    m_Accumulator = 0.0f;
    m_TickCount = 0u;
    m_TotalEmberHops = 0u;
}

void FireSpreadGrid::SetConfig(const FireSpreadConfig& config)
{
    const std::uint32_t prevWidth = m_Config.Width;
    const std::uint32_t prevHeight = m_Config.Height;
    m_Config = config;
    SanitizeConfig();
    if (m_Config.Width != prevWidth || m_Config.Height != prevHeight)
        Reset(m_Config);
}

void FireSpreadGrid::FillUniform(float fuel, float moisture)
{
    const float clampedFuel = ClampFinite(fuel, 0.0f, 1.0f);
    const float clampedMoisture = ClampFinite(moisture, 0.0f, 1.0f);
    for (FireCell& cell : m_Front)
    {
        cell.Heat = 0.0f;
        cell.Fuel = clampedFuel;
        cell.Moisture = clampedMoisture;
        cell.Smoke = 0.0f;
        cell.BurnIntensity = 0.0f;
        cell.State = FireCellState::Unburnt;
    }
    m_Back = m_Front;
    m_LastEmberEvents.clear();
}

void FireSpreadGrid::FillDefaultFuelBed()
{
    const std::uint32_t width = m_Config.Width;
    const std::uint32_t height = m_Config.Height;
    for (std::uint32_t y = 0u; y < height; ++y)
    {
        for (std::uint32_t x = 0u; x < width; ++x)
        {
            const float h0 = HashToUnitFloat(HashState(m_Config.Seed, 0u, x, y, 0x11u));
            const float h1 = HashToUnitFloat(HashState(m_Config.Seed, 0u, x, y, 0x29u));
            FireCell cell{};
            cell.Fuel = 0.55f + 0.45f * h0;
            cell.Moisture = 0.05f + 0.12f * h1;
            // Carve a damp strip along one corner to demonstrate moisture containment.
            const float nx = static_cast<float>(x) / static_cast<float>(std::max(width, 1u));
            const float ny = static_cast<float>(y) / static_cast<float>(std::max(height, 1u));
            if (nx > 0.72f && ny > 0.25f && ny < 0.75f)
                cell.Moisture = std::max(cell.Moisture, 0.78f);
            m_Front[IndexOf(x, y)] = cell;
        }
    }
    m_Back = m_Front;
    m_LastEmberEvents.clear();
}

void FireSpreadGrid::SetWind(const Mathematics::Vector2& windVelocity)
{
    m_Config.WindVelocity.x = ClampFinite(windVelocity.x, -50.0f, 50.0f);
    m_Config.WindVelocity.y = ClampFinite(windVelocity.y, -50.0f, 50.0f);
}

void FireSpreadGrid::SetFuel(std::uint32_t x, std::uint32_t y, float fuel)
{
    if (!IsValidCell(x, y))
        return;
    m_Front[IndexOf(x, y)].Fuel = ClampFinite(fuel, 0.0f, 1.0f);
}

void FireSpreadGrid::SetMoisture(std::uint32_t x, std::uint32_t y, float moisture)
{
    if (!IsValidCell(x, y))
        return;
    m_Front[IndexOf(x, y)].Moisture = ClampFinite(moisture, 0.0f, 1.0f);
}

void FireSpreadGrid::SetSmoke(std::uint32_t x, std::uint32_t y, float smoke)
{
    if (!IsValidCell(x, y))
        return;
    m_Front[IndexOf(x, y)].Smoke = ClampFinite(smoke, 0.0f, kMaxSmoke);
}

void FireSpreadGrid::SetHeat(std::uint32_t x, std::uint32_t y, float heat)
{
    if (!IsValidCell(x, y))
        return;
    m_Front[IndexOf(x, y)].Heat = ClampFinite(heat, 0.0f, kMaxHeat);
}

void FireSpreadGrid::IgniteCell(std::uint32_t x, std::uint32_t y, float heat)
{
    if (!IsValidCell(x, y))
        return;
    FireCell& cell = m_Front[IndexOf(x, y)];
    cell.Heat = std::max(cell.Heat, ClampFinite(heat, 0.0f, kMaxHeat));
    if (cell.Fuel > kMinFuelToBurn && cell.Moisture < m_Config.ExtinguishMoistureThreshold)
    {
        cell.State = FireCellState::Burning;
        cell.BurnIntensity = std::max(cell.BurnIntensity, 0.5f);
    }
}

void FireSpreadGrid::IgniteRadius(float centerX, float centerY, float radiusCells, float heat)
{
    if (!std::isfinite(centerX) || !std::isfinite(centerY) || !std::isfinite(radiusCells) || radiusCells <= 0.0f)
        return;
    const float rSq = radiusCells * radiusCells;
    const int minX = std::max(0, static_cast<int>(std::floor(centerX - radiusCells)));
    const int maxX = std::min(static_cast<int>(m_Config.Width) - 1, static_cast<int>(std::ceil(centerX + radiusCells)));
    const int minY = std::max(0, static_cast<int>(std::floor(centerY - radiusCells)));
    const int maxY = std::min(static_cast<int>(m_Config.Height) - 1, static_cast<int>(std::ceil(centerY + radiusCells)));
    for (int y = minY; y <= maxY; ++y)
    {
        for (int x = minX; x <= maxX; ++x)
        {
            const float dx = static_cast<float>(x) - centerX;
            const float dy = static_cast<float>(y) - centerY;
            const float distSq = dx * dx + dy * dy;
            if (distSq <= rSq)
            {
                const float falloff = 1.0f - (std::sqrt(distSq) / radiusCells);
                IgniteCell(static_cast<std::uint32_t>(x),
                           static_cast<std::uint32_t>(y),
                           heat * (0.65f + 0.35f * falloff));
            }
        }
    }
}

void FireSpreadGrid::ApplyWaterRadius(float centerX, float centerY, float radiusCells, float moistureAmount)
{
    if (!std::isfinite(centerX) || !std::isfinite(centerY) || !std::isfinite(radiusCells) || radiusCells <= 0.0f)
        return;
    const float amount = ClampFinite(moistureAmount, 0.0f, 1.0f);
    const float rSq = radiusCells * radiusCells;
    const int minX = std::max(0, static_cast<int>(std::floor(centerX - radiusCells)));
    const int maxX = std::min(static_cast<int>(m_Config.Width) - 1, static_cast<int>(std::ceil(centerX + radiusCells)));
    const int minY = std::max(0, static_cast<int>(std::floor(centerY - radiusCells)));
    const int maxY = std::min(static_cast<int>(m_Config.Height) - 1, static_cast<int>(std::ceil(centerY + radiusCells)));
    for (int y = minY; y <= maxY; ++y)
    {
        for (int x = minX; x <= maxX; ++x)
        {
            const float dx = static_cast<float>(x) - centerX;
            const float dy = static_cast<float>(y) - centerY;
            if (dx * dx + dy * dy <= rSq)
            {
                FireCell& cell = m_Front[IndexOf(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y))];
                cell.Moisture = std::clamp(cell.Moisture + amount, 0.0f, 1.0f);
                cell.Heat *= std::max(0.0f, 1.0f - amount * 0.75f);
                if (cell.Moisture >= m_Config.ExtinguishMoistureThreshold && cell.State == FireCellState::Burning)
                {
                    cell.State = FireCellState::Unburnt;
                    cell.BurnIntensity = 0.0f;
                }
            }
        }
    }
}

void FireSpreadGrid::Advance(float deltaSeconds)
{
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f)
        return;
    const float stepDt = m_Config.FixedStepSeconds;
    m_Accumulator += deltaSeconds;
    std::uint32_t substeps = 0u;
    while (m_Accumulator >= stepDt && substeps < kMaxSubstepsPerAdvance)
    {
        StepFixed();
        m_Accumulator -= stepDt;
        ++substeps;
    }
    if (substeps == kMaxSubstepsPerAdvance)
        m_Accumulator = 0.0f;
}

float FireSpreadGrid::SampleSmokeBilinear(float x, float y) const
{
    const float maxX = static_cast<float>(m_Config.Width - 1u);
    const float maxY = static_cast<float>(m_Config.Height - 1u);
    if (!std::isfinite(x) || !std::isfinite(y))
        return 0.0f;

    const int x0 = static_cast<int>(std::floor(x));
    const int y0 = static_cast<int>(std::floor(y));
    const int x1 = x0 + 1;
    const int y1 = y0 + 1;
    const float fx = x - static_cast<float>(x0);
    const float fy = y - static_cast<float>(y0);

    auto tap = [this](int cx, int cy) -> float {
        if (cx < 0 || cy < 0 ||
            cx >= static_cast<int>(m_Config.Width) ||
            cy >= static_cast<int>(m_Config.Height))
        {
            return 0.0f;
        }
        return m_Front[IndexOf(static_cast<std::uint32_t>(cx), static_cast<std::uint32_t>(cy))].Smoke;
    };

    if (x < -1.0f || y < -1.0f || x > maxX + 1.0f || y > maxY + 1.0f)
        return 0.0f;

    const float s00 = tap(x0, y0);
    const float s10 = tap(x1, y0);
    const float s01 = tap(x0, y1);
    const float s11 = tap(x1, y1);
    const float bottom = s00 + (s10 - s00) * fx;
    const float top = s01 + (s11 - s01) * fx;
    return ClampFinite(bottom + (top - bottom) * fy, 0.0f, kMaxSmoke);
}

std::uint32_t FireSpreadGrid::HashState(std::uint32_t seed, std::uint64_t tick,
                                        std::uint32_t x, std::uint32_t y, std::uint32_t salt)
{
    std::uint32_t h = seed;
    h = MixHash(h ^ static_cast<std::uint32_t>(tick & 0xffffffffu));
    h = MixHash(h ^ static_cast<std::uint32_t>(tick >> 32u));
    h = MixHash(h ^ (x * 0x9e3779b1u));
    h = MixHash(h ^ (y * 0x85ebca77u));
    h = MixHash(h ^ salt);
    return h;
}

void FireSpreadGrid::StepFixed()
{
    const float dt = m_Config.FixedStepSeconds;
    const std::uint32_t width = m_Config.Width;
    const std::uint32_t height = m_Config.Height;
    const float invCellSize = 1.0f / m_Config.CellSize;

    const float windSpeed = m_Config.WindVelocity.Length();
    const bool hasWind = windSpeed > 1.0e-3f;
    const float windDirX = hasWind ? (m_Config.WindVelocity.x / windSpeed) : 0.0f;
    const float windDirY = hasWind ? (m_Config.WindVelocity.y / windSpeed) : 0.0f;
    const float windAngle = hasWind ? std::atan2(windDirY, windDirX) : 0.0f;

    const float backShiftX = m_Config.WindVelocity.x * invCellSize * dt;
    const float backShiftY = m_Config.WindVelocity.y * invCellSize * dt;
    const float smokeDecay = std::exp(-m_Config.SmokeDissipationRate * dt);
    const float emberProbability = std::clamp(m_Config.EmberSpawnChance * dt, 0.0f, 1.0f);

    m_LastEmberEvents.clear();

    // Pass 1: Read-only m_Front -> m_Back cellular update (heat, moisture, fuel, state, smoke advection).
    for (std::uint32_t y = 0u; y < height; ++y)
    {
        for (std::uint32_t x = 0u; x < width; ++x)
        {
            const std::size_t idx = IndexOf(x, y);
            const FireCell& cur = m_Front[idx];

            // Compute gentle monotone diffusion plus directed radiative and wind-biased convective
            // heat flux from active burning neighbors (avoiding cold-air dilution of the fire core).
            float diffusionWeightSum = 0.0f;
            float neighborHeatSum = 0.0f;
            float incomingFireHeat = 0.0f;
            const float effectiveWindSpeed = std::min(windSpeed, 6.0f);
            for (std::size_t n = 0u; n < kNeighbors.size(); ++n)
            {
                const int nx = static_cast<int>(x) + kNeighbors[n].Dx;
                const int ny = static_cast<int>(y) + kNeighbors[n].Dy;
                if (nx < 0 || ny < 0 || nx >= static_cast<int>(width) || ny >= static_cast<int>(height))
                    continue;
                const FireCell& neighbor =
                    m_Front[IndexOf(static_cast<std::uint32_t>(nx), static_cast<std::uint32_t>(ny))];
                const float diffW = dt * kNeighbors[n].InvDist * (m_Config.HeatDiffusionRate * 0.08f);
                diffusionWeightSum += diffW;
                neighborHeatSum += diffW * neighbor.Heat;

                if (neighbor.State == FireCellState::Burning)
                {
                    const float dotWind =
                        hasWind ? (kNeighbors[n].DirX * windDirX + kNeighbors[n].DirY * windDirY) : 0.0f;
                    const float downwindAlign = std::max(0.0f, dotWind);
                    const float upwindOppose = std::max(0.0f, -dotWind);
                    const float radSuppression = 1.0f - 0.65f * std::min(upwindOppose * windSpeed * 0.25f, 1.0f);
                    const float convGain = m_Config.WindHeatBias * downwindAlign * effectiveWindSpeed * 0.25f;
                    const float sourceHeat = std::max(neighbor.Heat, m_Config.IgnitionTemperature * 1.4f);
                    incomingFireHeat += dt * kNeighbors[n].InvDist * sourceHeat *
                                        (m_Config.HeatDiffusionRate * 0.24f * radSuppression + convGain);
                }
            }
            if (diffusionWeightSum > kMaxDiffusionWeight && diffusionWeightSum > 0.0f)
            {
                const float scale = kMaxDiffusionWeight / diffusionWeightSum;
                neighborHeatSum *= scale;
                diffusionWeightSum = kMaxDiffusionWeight;
            }

            float fuel = cur.Fuel;
            float moisture = cur.Moisture;
            float burnIntensity = cur.BurnIntensity;
            FireCellState state = cur.State;

            // Moisture buffers incoming fire flux through high specific heat and latent heat of vaporization.
            incomingFireHeat *= std::max(0.08f, 1.0f - moisture * 0.90f);
            float heat = cur.Heat * (1.0f - diffusionWeightSum) + neighborHeatSum + incomingFireHeat;

            // Evaporation and moisture-amplified radiative cooling.
            if (heat > 0.05f && moisture > 0.0f)
            {
                const float evapScale = moisture >= m_Config.ExtinguishMoistureThreshold ? 0.25f : 1.0f;
                const float evaporated =
                    std::min(moisture, heat * m_Config.MoistureEvaporationRate * dt * evapScale);
                moisture -= evaporated;
            }
            const float cooling = (m_Config.HeatCoolingRate + moisture * m_Config.MoistureCoolingFactor) * dt;
            heat *= std::exp(-cooling);

            const float effectiveIgnition = m_Config.IgnitionTemperature * (1.0f + 1.5f * moisture);
            float emittedSmoke = 0.0f;

            if (state == FireCellState::Unburnt)
            {
                if (fuel > kMinFuelToBurn &&
                    moisture < m_Config.ExtinguishMoistureThreshold &&
                    heat >= effectiveIgnition)
                {
                    state = FireCellState::Burning;
                }
                else
                {
                    burnIntensity = 0.0f;
                }
            }

            if (state == FireCellState::Burning)
            {
                if (moisture >= m_Config.ExtinguishMoistureThreshold)
                {
                    state = FireCellState::Unburnt;
                    burnIntensity = 0.0f;
                    heat *= 0.25f;
                }
                else if (fuel <= kMinFuelToBurn)
                {
                    state = FireCellState::BurnedOut;
                    fuel = 0.0f;
                    burnIntensity = 0.0f;
                }
                else
                {
                    const float consumed = std::min(fuel, m_Config.BurnRate * dt);
                    fuel -= consumed;
                    heat += m_Config.BurnHeatRelease * consumed;
                    emittedSmoke = m_Config.SmokeEmissionRate * consumed;
                    const float tempFactor =
                        std::clamp(heat / std::max(m_Config.IgnitionTemperature * 2.0f, 0.01f), 0.0f, 1.0f);
                    const float fuelFactor = std::clamp(fuel * 4.0f, 0.0f, 1.0f);
                    burnIntensity = (0.35f + 0.65f * tempFactor) * fuelFactor;
                    if (fuel <= kMinFuelToBurn)
                    {
                        state = FireCellState::BurnedOut;
                        fuel = 0.0f;
                        burnIntensity = 0.0f;
                    }
                }
            }
            else
            {
                burnIntensity = 0.0f;
            }

            const float advectedSmoke =
                SampleSmokeBilinear(static_cast<float>(x) - backShiftX, static_cast<float>(y) - backShiftY);
            const float smoke = ClampFinite((advectedSmoke + emittedSmoke) * smokeDecay, 0.0f, kMaxSmoke);

            FireCell next{};
            next.Heat = ClampFinite(heat, 0.0f, kMaxHeat);
            next.Fuel = ClampFinite(fuel, 0.0f, 1.0f);
            next.Moisture = ClampFinite(moisture, 0.0f, 1.0f);
            next.Smoke = smoke;
            next.BurnIntensity = ClampFinite(burnIntensity, 0.0f, 1.0f);
            next.State = state;
            m_Back[idx] = next;
        }
    }

    // Pass 2: Deterministic hashed ember hops from burning cells in m_Front onto m_Back heat.
    if (emberProbability > 0.0f && m_Config.EmberHeatImpulse > 0.0f)
    {
        for (std::uint32_t y = 0u; y < height; ++y)
        {
            for (std::uint32_t x = 0u; x < width; ++x)
            {
                const FireCell& src = m_Front[IndexOf(x, y)];
                if (src.State != FireCellState::Burning)
                    continue;

                const float roll = HashToUnitFloat(HashState(m_Config.Seed, m_TickCount, x, y, 0x101u));
                if (roll >= emberProbability)
                    continue;

                const float uDist = HashToUnitFloat(HashState(m_Config.Seed, m_TickCount, x, y, 0x202u));
                const float uAngle = HashToUnitFloat(HashState(m_Config.Seed, m_TickCount, x, y, 0x303u));
                const float distance =
                    m_Config.EmberMinDistanceCells +
                    uDist * (m_Config.EmberMaxDistanceCells - m_Config.EmberMinDistanceCells);
                const float angle = hasWind
                                        ? (windAngle + (uAngle - 0.5f) * 2.0f * kMaxEmberSpreadRadians)
                                        : (uAngle * 2.0f * std::numbers::pi_v<float>);

                const int targetX = static_cast<int>(std::lround(static_cast<float>(x) + std::cos(angle) * distance));
                const int targetY = static_cast<int>(std::lround(static_cast<float>(y) + std::sin(angle) * distance));
                if (targetX < 0 || targetY < 0 ||
                    targetX >= static_cast<int>(width) ||
                    targetY >= static_cast<int>(height))
                {
                    continue;
                }
                const auto tx = static_cast<std::uint32_t>(targetX);
                const auto ty = static_cast<std::uint32_t>(targetY);
                if (tx == x && ty == y)
                    continue;

                FireCell& dst = m_Back[IndexOf(tx, ty)];
                dst.Heat = ClampFinite(dst.Heat + m_Config.EmberHeatImpulse, 0.0f, kMaxHeat);
                ++m_TotalEmberHops;

                if (m_LastEmberEvents.size() < m_Config.MaxEmberInstances)
                {
                    EmberHopEvent hop{};
                    hop.SourceX = x;
                    hop.SourceY = y;
                    hop.TargetX = tx;
                    hop.TargetY = ty;
                    hop.StartWorld = CellCenterWorld(x, y);
                    hop.EndWorld = CellCenterWorld(tx, ty);
                    hop.HeatDelivered = m_Config.EmberHeatImpulse;
                    hop.Tick = m_TickCount;
                    m_LastEmberEvents.push_back(hop);
                }
            }
        }
    }

    std::swap(m_Front, m_Back);
    ++m_TickCount;
}

void FireSpreadGrid::ExtractRenderInstances(std::vector<FireInstance>& outFlames,
                                            std::vector<FireInstance>& outSmoke,
                                            std::vector<EmberHopEvent>& outEmbers) const
{
    outFlames.clear();
    outSmoke.clear();
    outEmbers.clear();

    const std::uint32_t width = m_Config.Width;
    const std::uint32_t height = m_Config.Height;
    for (std::uint32_t y = 0u; y < height; ++y)
    {
        for (std::uint32_t x = 0u; x < width; ++x)
        {
            const FireCell& cell = m_Front[IndexOf(x, y)];
            const Mathematics::Vector3 worldPos = CellCenterWorld(x, y);
            const float phase = HashToUnitFloat(HashState(m_Config.Seed, 0u, x, y, 0x555u));

            if (cell.State == FireCellState::Burning && cell.BurnIntensity > kMinInstanceThreshold)
            {
                FireInstance inst{};
                inst.Position = worldPos;
                inst.Scale = m_Config.CellSize * (0.75f + 0.85f * cell.BurnIntensity);
                inst.Intensity = cell.BurnIntensity;
                inst.Temperature = 900.0f + 2200.0f * std::clamp(cell.Heat / kMaxHeat, 0.0f, 1.0f);
                inst.Phase = phase;
                outFlames.push_back(inst);
            }

            if (cell.Smoke > kMinInstanceThreshold)
            {
                FireInstance smoke{};
                smoke.Position = Mathematics::Vector3(worldPos.x,
                                                      worldPos.y + m_Config.CellSize * (0.8f + cell.Smoke * 1.4f),
                                                      worldPos.z);
                smoke.Scale = m_Config.CellSize * (1.0f + 0.9f * cell.Smoke);
                smoke.Intensity = std::clamp(cell.Smoke / kMaxSmoke, 0.0f, 1.0f);
                smoke.Temperature = 420.0f + 450.0f * std::clamp(cell.Heat / kMaxHeat, 0.0f, 1.0f);
                smoke.Phase = phase;
                outSmoke.push_back(smoke);
            }
        }
    }

    auto sortDescending = [](const FireInstance& a, const FireInstance& b) {
        if (a.Intensity != b.Intensity)
            return a.Intensity > b.Intensity;
        return a.Phase < b.Phase;
    };

    if (outFlames.size() > m_Config.MaxFlameInstances)
    {
        std::sort(outFlames.begin(), outFlames.end(), sortDescending);
        outFlames.resize(m_Config.MaxFlameInstances);
    }
    if (outSmoke.size() > m_Config.MaxSmokeInstances)
    {
        std::sort(outSmoke.begin(), outSmoke.end(), sortDescending);
        outSmoke.resize(m_Config.MaxSmokeInstances);
    }

    const std::size_t emberCount =
        std::min<std::size_t>(m_LastEmberEvents.size(), m_Config.MaxEmberInstances);
    outEmbers.assign(m_LastEmberEvents.begin(),
                     m_LastEmberEvents.begin() + static_cast<std::ptrdiff_t>(emberCount));
}

FireSpreadStats FireSpreadGrid::ComputeStats() const
{
    FireSpreadStats stats{};
    stats.TotalEmberHops = m_TotalEmberHops;
    stats.TickCount = m_TickCount;
    for (const FireCell& cell : m_Front)
    {
        if (cell.State == FireCellState::Burning)
            ++stats.BurningCellCount;
        else if (cell.State == FireCellState::BurnedOut)
            ++stats.BurnedOutCellCount;
        stats.TotalFuel += cell.Fuel;
        stats.TotalHeat += cell.Heat;
        stats.TotalSmoke += cell.Smoke;
    }
    return stats;
}

FireCell FireSpreadGrid::GetCell(std::uint32_t x, std::uint32_t y) const
{
    if (!IsValidCell(x, y))
        return FireCell{};
    return m_Front[IndexOf(x, y)];
}

Mathematics::Vector3 FireSpreadGrid::CellCenterWorld(std::uint32_t x, std::uint32_t y) const
{
    const float wx = m_Config.Origin.x + (static_cast<float>(x) + 0.5f) * m_Config.CellSize;
    const float wz = m_Config.Origin.z + (static_cast<float>(y) + 0.5f) * m_Config.CellSize;
    return Mathematics::Vector3(wx, m_Config.Origin.y, wz);
}

bool FireSpreadGrid::IsValidCell(std::uint32_t x, std::uint32_t y) const
{
    return x < m_Config.Width && y < m_Config.Height;
}

std::size_t FireSpreadGrid::IndexOf(std::uint32_t x, std::uint32_t y) const
{
    return static_cast<std::size_t>(y) * static_cast<std::size_t>(m_Config.Width) +
           static_cast<std::size_t>(x);
}

} // namespace GameEngine::FireSimulation
