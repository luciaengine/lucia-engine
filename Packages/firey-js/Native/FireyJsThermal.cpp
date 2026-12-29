#include "FireyJsThermal.h"
#include "FireyJsSimulation.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::FireyJs
{
namespace
{

struct ThermalModel
{
    float Heating = 0.5f;
    float PassiveCooling = 0.05f;
    float ActiveCooling = 0.55f;
    float Ignition = 1.1f;
    float CharStart = 1.1f;
    float CharEnd = 1.2f;
    float CharRate = 0.0f;
    float BurnRate = 0.0f;
    float GlowStart = 0.5f;
    float MeltStart = 1.1f;
    float MeltEnd = 1.2f;
    float MeltIn = 1.0f;
    float MeltOut = 1.0f;
    float TemperLow = 0.0f;
    float TemperHigh = 0.0f;
    float TemperRate = 0.0f;
};

constexpr std::array<ThermalModel, static_cast<size_t>(FireyThermalMaterial::Count)> kModels{{
    // Wood
    {0.82f, 0.055f, 0.62f, 0.47f, 0.25f, 0.64f, 0.48f, 0.19f, 0.77f, 1.10f, 1.20f, 1.00f, 1.00f, 0.00f, 0.00f, 0.00f},
    // Wax
    {0.55f, 0.050f, 0.55f, 0.53f, 1.10f, 1.20f, 0.00f, 0.17f, 0.67f, 0.16f, 0.34f, 2.00f, 1.15f, 0.00f, 0.00f, 0.00f},
    // Steel
    {0.43f, 0.035f, 0.55f, 1.10f, 1.10f, 1.20f, 0.00f, 0.00f, 0.54f, 0.77f, 0.94f, 1.25f, 0.82f, 0.12f, 0.51f, 1.25f},
    // Copper
    {0.63f, 0.050f, 0.73f, 1.10f, 1.10f, 1.20f, 0.00f, 0.00f, 0.45f, 0.61f, 0.82f, 1.45f, 0.94f, 0.09f, 0.43f, 1.05f},
    // Basalt
    {0.31f, 0.027f, 0.32f, 1.10f, 1.10f, 1.20f, 0.00f, 0.00f, 0.49f, 0.68f, 0.89f, 0.62f, 0.28f, 0.00f, 0.00f, 0.00f},
}};

constexpr std::array<Mathematics::Vector3, static_cast<size_t>(FireyThermalMaterial::Count)> kBaseColors{{
    {0.31f, 0.105f, 0.031f}, // Wood
    {0.72f, 0.580f, 0.340f}, // Wax
    {0.42f, 0.470f, 0.540f}, // Steel
    {0.61f, 0.220f, 0.074f}, // Copper
    {0.15f, 0.108f, 0.074f}, // Basalt
}};

struct ColorStop
{
    float Pos;
    float R;
    float G;
    float B;
};

constexpr std::array<ColorStop, 6> kSteelTemper{{
    {0.00f, 0.420f, 0.470f, 0.540f},
    {0.18f, 0.920f, 0.480f, 0.160f},
    {0.40f, 0.650f, 0.250f, 0.260f},
    {0.66f, 0.220f, 0.280f, 0.560f},
    {0.86f, 0.100f, 0.150f, 0.270f},
    {1.00f, 0.045f, 0.055f, 0.085f},
}};

constexpr std::array<ColorStop, 5> kCopperTemper{{
    {0.00f, 0.610f, 0.220f, 0.074f},
    {0.22f, 0.540f, 0.170f, 0.080f},
    {0.48f, 0.310f, 0.105f, 0.090f},
    {0.72f, 0.110f, 0.230f, 0.180f},
    {1.00f, 0.035f, 0.065f, 0.075f},
}};

constexpr std::array<ColorStop, 5> kIncandescence{{
    {0.00f, 1.00f, 0.012f, 0.001f},
    {0.31f, 1.00f, 0.045f, 0.002f},
    {0.58f, 1.00f, 0.210f, 0.018f},
    {0.82f, 1.00f, 0.680f, 0.250f},
    {1.00f, 1.00f, 0.960f, 0.820f},
}};

bool IsCombustible(FireyThermalMaterial m) noexcept
{
    return m == FireyThermalMaterial::Wood || m == FireyThermalMaterial::Wax;
}

bool IsTempering(FireyThermalMaterial m) noexcept
{
    return m == FireyThermalMaterial::Steel || m == FireyThermalMaterial::Copper;
}

const ThermalModel& GetModel(FireyThermalMaterial m) noexcept
{
    const auto idx = std::min(static_cast<size_t>(m), kModels.size() - 1u);
    return kModels[idx];
}

float SeedFactor(int32_t seed) noexcept
{
    uint32_t v = static_cast<uint32_t>(seed);
    v = (v ^ (v >> 16u)) * 0x7feb352du;
    v = (v ^ (v >> 15u)) * 0x846ca68bu;
    v = v ^ (v >> 16u);
    return 0.96f + 0.08f * (static_cast<float>(v) / 4294967296.0f);
}

FireyThermalPhase ComputePhase(float liquid, float crust) noexcept
{
    if (crust > 0.12f)
        return liquid > 0.12f ? FireyThermalPhase::Crusting : FireyThermalPhase::Cooled;
    if (liquid >= 0.82f)
        return FireyThermalPhase::Liquid;
    if (liquid > 0.035f)
        return FireyThermalPhase::Softening;
    return FireyThermalPhase::Solid;
}

template <size_t N>
Mathematics::Vector3 SampleStops(const std::array<ColorStop, N>& stops, float value) noexcept
{
    if (value <= stops[0].Pos)
        return {stops[0].R, stops[0].G, stops[0].B};
    for (size_t i = 1; i < N; ++i)
    {
        if (value <= stops[i].Pos)
        {
            const float t = SmoothStep(stops[i - 1].Pos, stops[i].Pos, value);
            return {
                stops[i - 1].R + (stops[i].R - stops[i - 1].R) * t,
                stops[i - 1].G + (stops[i].G - stops[i - 1].G) * t,
                stops[i - 1].B + (stops[i].B - stops[i - 1].B) * t,
            };
        }
    }
    return {stops[N - 1].R, stops[N - 1].G, stops[N - 1].B};
}

Mathematics::Vector3 WriteThermalColor(FireyThermalMaterial material,
                                       float heat,
                                       float temper,
                                       float charAmount,
                                       float crustAmount) noexcept
{
    const auto idx = std::min(static_cast<size_t>(material), kBaseColors.size() - 1u);
    const Mathematics::Vector3 base = kBaseColors[idx];
    const ThermalModel& model = GetModel(material);

    const float clampedHeat = Clamp01(heat);
    const float clampedTemper = IsTempering(material) ? Clamp01(temper) : 0.0f;
    const float clampedChar = (material == FireyThermalMaterial::Wood) ? Clamp01(charAmount) : 0.0f;
    const float clampedCrust = (material == FireyThermalMaterial::Basalt) ? Clamp01(crustAmount) : 0.0f;

    Mathematics::Vector3 surface = base;
    if (IsTempering(material))
    {
        const float temperWeight = SmoothStep(0.0f, 0.12f, clampedTemper);
        const Mathematics::Vector3 oxide = (material == FireyThermalMaterial::Steel)
            ? SampleStops(kSteelTemper, clampedTemper)
            : SampleStops(kCopperTemper, clampedTemper);
        surface.x += (oxide.x - surface.x) * temperWeight;
        surface.y += (oxide.y - surface.y) * temperWeight;
        surface.z += (oxide.z - surface.z) * temperWeight;
    }

    if (clampedChar > 0.0f)
    {
        surface.x += (0.013f - surface.x) * clampedChar;
        surface.y += (0.009f - surface.y) * clampedChar;
        surface.z += (0.007f - surface.z) * clampedChar;
    }

    if (clampedCrust > 0.0f)
    {
        const float rockWeight = clampedCrust * 0.82f;
        surface.x += (0.055f - surface.x) * rockWeight;
        surface.y += (0.039f - surface.y) * rockWeight;
        surface.z += (0.028f - surface.z) * rockWeight;
    }

    const float glow = SmoothStep(model.GlowStart, 0.99f, clampedHeat);
    const float emissionStrength = glow * glow * (0.32f + 5.2f * glow);
    const float crustTransmission = (material == FireyThermalMaterial::Basalt)
        ? (1.0f - 0.92f * clampedCrust)
        : 1.0f;
    const Mathematics::Vector3 inc = SampleStops(kIncandescence, clampedHeat);
    return {
        surface.x + inc.x * emissionStrength * crustTransmission,
        surface.y + inc.y * emissionStrength * crustTransmission,
        surface.z + inc.z * emissionStrength * crustTransmission,
    };
}

} // namespace

FireyThermalBody::FireyThermalBody(FireyThermalMaterial material,
                                   int32_t seed,
                                   float heat,
                                   float fuel,
                                   float charAmount,
                                   float temper,
                                   float crust)
    : m_Variation(SeedFactor(seed))
{
    const ThermalModel& model = GetModel(material);
    const float clampedHeat = Clamp01(heat);
    const float initialFuel = (fuel < 0.0f) ? (IsCombustible(material) ? 1.0f : 0.0f) : Clamp01(fuel);
    const float initialLiquid = model.MeltStart < 1.0f ? SmoothStep(model.MeltStart, model.MeltEnd, clampedHeat) : 0.0f;
    const float initialChar = (material == FireyThermalMaterial::Wood) ? Clamp01(charAmount) : 0.0f;
    const float initialTemper = IsTempering(material) ? Clamp01(temper) : 0.0f;
    const float initialCrust = (material == FireyThermalMaterial::Basalt) ? Clamp01(crust) : 0.0f;

    m_Initial.Material = material;
    m_Initial.Seed = seed;
    m_Initial.Heat = clampedHeat;
    m_Initial.Liquid = initialLiquid;
    m_Initial.Crust = initialCrust;
    m_Initial.Char = initialChar;
    m_Initial.Fuel = initialFuel;
    m_Initial.Glow = SmoothStep(model.GlowStart, 0.99f, clampedHeat);
    m_Initial.Temper = initialTemper;
    m_Initial.Flame = (IsCombustible(material) && clampedHeat > model.Ignition)
        ? SmoothStep(model.Ignition, std::min(0.99f, model.Ignition + 0.18f), clampedHeat) * initialFuel
        : 0.0f;
    m_Initial.Phase = ComputePhase(initialLiquid, initialCrust);
    m_State = m_Initial;
}

const FireyThermalState& FireyThermalBody::Reset()
{
    m_State = m_Initial;
    return m_State;
}

const FireyThermalState& FireyThermalBody::Step(float dtSeconds, float power, float cooling, float oxygen)
{
    if (!std::isfinite(dtSeconds) || dtSeconds <= 0.0f)
        return m_State;

    const ThermalModel& model = GetModel(m_State.Material);
    const float p = Clamp01(power);
    const float c = Clamp01(cooling);
    const float o = Clamp01(oxygen);

    const int32_t pieces = std::min(600, std::max(1, static_cast<int32_t>(std::ceil(dtSeconds * 10.0f))));
    const float dt = dtSeconds / static_cast<float>(pieces);
    const float inputRate = model.Heating * p;
    const float lossRate = model.PassiveCooling + model.ActiveCooling * c;
    const float totalRate = std::max(1e-6f, inputRate + lossRate);
    const float equilibrium = inputRate / totalRate;

    for (int32_t piece = 0; piece < pieces; ++piece)
    {
        const float oldHeat = m_State.Heat;
        const float decay = std::exp(-totalRate * dt);
        const float meanHeat = equilibrium + (oldHeat - equilibrium) * (1.0f - decay) / (totalRate * dt);
        m_State.Heat = Clamp01(equilibrium + (oldHeat - equilibrium) * decay);

        if (model.MeltStart < 1.0f)
        {
            const float oldLiquid = m_State.Liquid;
            const float liquidTarget = SmoothStep(model.MeltStart, model.MeltEnd, meanHeat);
            const float phaseRate = liquidTarget > oldLiquid ? model.MeltIn : model.MeltOut;
            m_State.Liquid = Clamp01(oldLiquid + (liquidTarget - oldLiquid) * (1.0f - std::exp(-phaseRate * dt)));
            if (m_State.Material == FireyThermalMaterial::Basalt)
            {
                const float change = m_State.Liquid - oldLiquid;
                if (change != 0.0f)
                    m_State.Crust = Clamp01(m_State.Crust - change);
            }
        }

        if (m_State.Material == FireyThermalMaterial::Wood)
        {
            const float charActivity = SmoothStep(model.CharStart, model.CharEnd, meanHeat);
            if (charActivity > 0.0f)
            {
                const float rate = model.CharRate * m_Variation * charActivity * (0.72f + 0.28f * o);
                m_State.Char = Clamp01(1.0f - (1.0f - m_State.Char) * std::exp(-rate * dt));
            }
        }

        if (IsCombustible(m_State.Material) && m_State.Fuel > 0.0f)
        {
            const float burnActivity = SmoothStep(model.Ignition, std::min(0.99f, model.Ignition + 0.22f), meanHeat) * o;
            if (burnActivity > 0.0f)
            {
                const float charBoost = (m_State.Material == FireyThermalMaterial::Wood) ? (0.85f + 0.15f * m_State.Char) : 1.0f;
                const float burnRate = model.BurnRate * m_Variation * burnActivity * charBoost;
                m_State.Fuel = Clamp01(m_State.Fuel * std::exp(-burnRate * dt));
            }
        }

        if (IsTempering(m_State.Material) && o > 0.0f)
        {
            const float target = SmoothStep(model.TemperLow, model.TemperHigh, meanHeat);
            const float availability = SmoothStep(model.TemperLow - 0.09f, model.TemperLow + 0.04f, meanHeat) *
                (0.55f + 0.45f * SmoothStep(model.TemperHigh - 0.12f, model.TemperHigh + 0.04f, meanHeat));
            if (target > m_State.Temper && availability > 0.0f)
            {
                const float approach = 1.0f - std::exp(-model.TemperRate * m_Variation * o * availability * dt);
                m_State.Temper = Clamp01(m_State.Temper + (target - m_State.Temper) * approach);
            }
        }

        const float glowTarget = SmoothStep(model.GlowStart, 0.99f, m_State.Heat);
        const float glowRate = glowTarget > m_State.Glow ? 7.0f : 3.5f;
        m_State.Glow = Clamp01(m_State.Glow + (glowTarget - m_State.Glow) * (1.0f - std::exp(-glowRate * dt)));

        if (IsCombustible(m_State.Material))
        {
            const float charBoost = (m_State.Material == FireyThermalMaterial::Wood) ? (0.78f + 0.22f * m_State.Char) : 1.0f;
            const float flameTarget = SmoothStep(model.Ignition, std::min(0.99f, model.Ignition + 0.18f), m_State.Heat) *
                o * std::sqrt(m_State.Fuel) * charBoost;
            const float flameRate = flameTarget > m_State.Flame ? 6.5f : 3.2f;
            m_State.Flame = Clamp01(m_State.Flame + (flameTarget - m_State.Flame) * (1.0f - std::exp(-flameRate * dt)));
        }
        else
        {
            m_State.Flame = 0.0f;
        }
    }

    m_State.Phase = ComputePhase(m_State.Liquid, m_State.Crust);
    return m_State;
}

FireyThermalStrip::FireyThermalStrip(FireyThermalMaterial material,
                                     int32_t cells,
                                     float heat,
                                     float conductivity)
    : m_Material(material)
    , m_Conductivity(std::clamp(std::isfinite(conductivity) ? conductivity : 0.34f, 0.0f, 2.0f))
{
    const int32_t clampedCells = std::clamp(cells, 2, 256);
    m_Values.assign(static_cast<size_t>(clampedCells), Clamp01(heat));
    m_Scratch.assign(static_cast<size_t>(clampedCells), 0.0f);
}

const std::vector<float>& FireyThermalStrip::Step(float dtSeconds, float powerScalar, float coolingScalar)
{
    const std::vector<float> power(m_Values.size(), Clamp01(powerScalar));
    const std::vector<float> cooling(m_Values.size(), Clamp01(coolingScalar));
    return Step(dtSeconds, power, cooling);
}

const std::vector<float>& FireyThermalStrip::Step(float dtSeconds,
                                                  const std::vector<float>& powerPerCell,
                                                  const std::vector<float>& coolingPerCell)
{
    if (!std::isfinite(dtSeconds) || dtSeconds <= 0.0f)
        return m_Values;

    const size_t n = m_Values.size();
    if (powerPerCell.size() != n || coolingPerCell.size() != n)
        return m_Values;

    const ThermalModel& model = GetModel(m_Material);
    const float duration = std::min(300.0f, dtSeconds);
    const int32_t pieces = std::max(1, static_cast<int32_t>(std::ceil(duration * std::max(0.05f, m_Conductivity) * 4.0f)));
    const float dt = duration / static_cast<float>(pieces);

    for (int32_t piece = 0; piece < pieces; ++piece)
    {
        for (size_t i = 0; i < n; ++i)
        {
            const float input = model.Heating * Clamp01(powerPerCell[i]);
            const float loss = model.PassiveCooling + model.ActiveCooling * Clamp01(coolingPerCell[i]);
            const float rate = std::max(1e-6f, input + loss);
            const float decay = std::exp(-rate * dt);
            const float equilibrium = input / rate;
            const float h = equilibrium + (m_Values[i] - equilibrium) * decay;
            const float center = m_Values[i];
            const float left = (i == 0u) ? 0.0f : (m_Values[i - 1u] - center);
            const float right = (i + 1u == n) ? 0.0f : (m_Values[i + 1u] - center);
            m_Scratch[i] = Clamp01(h + m_Conductivity * dt * (left + right));
        }
        m_Values.swap(m_Scratch);
    }

    return m_Values;
}

void FireyThermalStrip::Reset(float nextHeat)
{
    std::fill(m_Values.begin(), m_Values.end(), Clamp01(nextHeat));
}

Mathematics::Vector3 SampleThermalColor(FireyThermalMaterial material, float heat, float temper)
{
    return WriteThermalColor(material, heat, temper, 0.0f, 0.0f);
}

Mathematics::Vector3 SampleThermalStateColor(const FireyThermalState& state)
{
    return WriteThermalColor(state.Material, state.Heat, state.Temper, state.Char, state.Crust);
}

} // namespace GameEngine::FireyJs
