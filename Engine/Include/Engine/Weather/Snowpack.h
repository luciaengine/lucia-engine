#pragma once

#include "Components/Rendering/PostProcessEffects/SnowEffect.h"
#include "ECS/ECS.h"
#include "Engine/Weather/SnowTrackField.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/FlatMap.h"
#include <array>
#include <vector>

namespace GameEngine::ECS { class World; }

namespace GameEngine::Engine
{
inline constexpr uint32 kMaxSnowTrunkHollows = 16u;
inline constexpr uint32 kSnowTrackResolution = 256u;
inline constexpr float32 kSnowTrackWorldSizeMeters = 12.0f;

// Keep the shared light block within the portable 16 KiB limit.
struct alignas(16) SnowGPU
{
    Mathematics::Vector4 Cover{}; // depth, flake layers, frost, ice
    Mathematics::Vector4 Optics{}; // diameter, glitter, number of prints, volume weight
    std::array<Mathematics::Vector4, 24> Prints{}; // world XYZ, integer heading bin + compression in meters
    std::array<Mathematics::Vector4, 4> Releases{}; // branch XYZ, age in seconds plus one (zero if idle)
    std::array<Mathematics::Vector4, 2> Kicks{}; // print index + 1, age, launch speed, side
};

// std140 mirror of Includes/snow_field.glsl (set 0, binding 86).
struct alignas(16) SnowFieldGPU
{
    Mathematics::Vector4 TrackDomain{}; // centerX, centerZ, worldSizeMeters (0 if unbound), resolution
    Mathematics::Vector4 Meta{};        // bindlessIndex + 1 (0 if unbound), trunk count, powder active, reserved
    std::array<Mathematics::Vector4, kMaxSnowTrunkHollows> Trunks{}; // worldX, worldZ, radiusMeters, weight
};
static_assert(sizeof(SnowFieldGPU) == 32u + kMaxSnowTrunkHollows * 16u);

struct SnowPowderEvent
{
    Mathematics::Vector3 Position{};
    float32 Radius = 0.3f;
    Mathematics::Vector3 Velocity{};
    float32 OutwardSpeed = 0.8f;
    float32 Amount = 0.4f;
};

/// @brief Computes normalized 22-degree ice-crystal halo strength [0, 1]. Returns 0 when snow is inactive.
float32 ComputeIceHaloIntensity(const SnowGPU& snow, float32 sunElevationY);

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
    SnowGPU Extract(ECS::World& world, float32 seconds, ECS::EntityHandle owner,
                    const Mathematics::Vector2& windDirection = {0.93f, 0.37f},
                    float32 windSpeed = 0.0f,
                    SnowTrackField* externalTrackField = nullptr);

    const SnowTrackField* FindTrackField(uint64 worldId) const;
    std::vector<SnowPowderEvent> ConsumePowderEvents(uint64 worldId);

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
        SnowTrackField TrackField{kSnowTrackResolution, kSnowTrackWorldSizeMeters};
        FlatMap<ECS::EntityHandle, Walker> Walkers;
        bool TrackCentered = false;
    };
    FlatMap<uint64, State> m_Worlds;
};
}
