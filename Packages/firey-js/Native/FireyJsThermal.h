#pragma once

#include "FireyJsTypes.h"

#include <cstdint>
#include <vector>

namespace GameEngine::FireyJs
{

struct FireyThermalState
{
    FireyThermalMaterial Material = FireyThermalMaterial::Wood;
    int32_t Seed = 1;
    float Heat = 0.0f;
    float Liquid = 0.0f;
    float Crust = 0.0f;
    float Char = 0.0f;
    float Fuel = 1.0f;
    float Glow = 0.0f;
    float Temper = 0.0f;
    float Flame = 0.0f;
    FireyThermalPhase Phase = FireyThermalPhase::Solid;
};

class FireyThermalBody
{
public:
    explicit FireyThermalBody(FireyThermalMaterial material = FireyThermalMaterial::Wood,
                              int32_t seed = 1,
                              float heat = 0.0f,
                              float fuel = -1.0f,
                              float charAmount = 0.0f,
                              float temper = 0.0f,
                              float crust = 0.0f);

    const FireyThermalState& State() const noexcept { return m_State; }
    const FireyThermalState& Reset();
    const FireyThermalState& Step(float dtSeconds, float power = 0.0f, float cooling = 0.0f, float oxygen = 1.0f);

private:
    FireyThermalState m_Initial{};
    FireyThermalState m_State{};
    float m_Variation = 1.0f;
};

class FireyThermalStrip
{
public:
    explicit FireyThermalStrip(FireyThermalMaterial material = FireyThermalMaterial::Steel,
                               int32_t cells = 24,
                               float heat = 0.0f,
                               float conductivity = 0.34f);

    FireyThermalMaterial Material() const noexcept { return m_Material; }
    int32_t CellCount() const noexcept { return static_cast<int32_t>(m_Values.size()); }
    const std::vector<float>& Heat() const noexcept { return m_Values; }

    const std::vector<float>& Step(float dtSeconds, float powerScalar = 0.0f, float coolingScalar = 0.0f);
    const std::vector<float>& Step(float dtSeconds,
                                   const std::vector<float>& powerPerCell,
                                   const std::vector<float>& coolingPerCell);
    void Reset(float nextHeat);

private:
    FireyThermalMaterial m_Material = FireyThermalMaterial::Steel;
    float m_Conductivity = 0.34f;
    std::vector<float> m_Values;
    std::vector<float> m_Scratch;
};

Mathematics::Vector3 SampleThermalColor(FireyThermalMaterial material, float heat, float temper = 0.0f);
Mathematics::Vector3 SampleThermalStateColor(const FireyThermalState& state);

} // namespace GameEngine::FireyJs
