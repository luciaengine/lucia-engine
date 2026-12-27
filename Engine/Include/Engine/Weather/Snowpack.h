#pragma once

#include "Components/Rendering/PostProcessEffects/SnowEffect.h"
#include "ECS/ECS.h"
#include "Mathematics/Vector4.h"
#include "Types/FlatMap.h"
#include <array>

namespace GameEngine::ECS { class World; }

namespace GameEngine::Engine
{
// Keep the shared light block within the portable 16 KiB limit.
struct alignas(16) SnowGPU
{
    Mathematics::Vector4 Cover{}; // depth, flake layers, frost, ice
    Mathematics::Vector4 Optics{}; // diameter, glitter, number of prints, volume weight
    std::array<Mathematics::Vector4, 24> Prints{}; // world XYZ, integer heading bin + compression in meters
    std::array<Mathematics::Vector4, 4> Releases{}; // branch XYZ, age in seconds plus one (zero if idle)
    std::array<Mathematics::Vector4, 2> Kicks{}; // print index + 1, age, launch speed, side
};

class Snowpack
{
public:
    void Advance(const Components::SnowEffect& settings, float32 seconds, float32 weight);
    void Step(const Mathematics::Vector3& foot, float32 heading, float32 compression, float32 speed = 0, float32 side = 1);
    float32 GroundSpeedScale(const Mathematics::Vector3& foot) const;
    const SnowGPU& Data() const { return m_Data; }

private:
    SnowGPU m_Data{};
    float32 m_Start = -1.0f;
    float32 m_Frost = 0.0f;
    float32 m_Ice = 0.0f;
};

class SnowExtraction
{
public:
    SnowGPU Extract(ECS::World& world, float32 seconds, ECS::EntityHandle owner);

private:
    struct Walker
    {
        Mathematics::Vector3 Position{};
        float32 Distance = 0;
        bool Left = false;
        bool Seen = false;
    };
    struct State
    {
        ECS::EntityHandle Volume{};
        Snowpack Pack;
        FlatMap<ECS::EntityHandle, Walker> Walkers;
    };
    FlatMap<uint64, State> m_Worlds;
};
}
