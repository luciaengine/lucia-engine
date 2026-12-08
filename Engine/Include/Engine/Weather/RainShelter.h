#pragma once

#include "Mathematics/Vector4.h"
#include "Types/Types.h"

namespace GameEngine::ECS { class World; }

namespace GameEngine::Engine
{
// World-to-box rows, packed identically for CPU exposure and GPU precipitation.
struct RainShelter
{
    Mathematics::Vector4 Rows[3];
    bool Covers(const Mathematics::Vector3& point) const;
};

inline constexpr uint32 kMaxRainShelters = 64;
struct RainShelterField
{
    RainShelter Boxes[kMaxRainShelters]{};
    uint32 Count = 0;
    bool Covers(const Mathematics::Vector3& point) const;
};
RainShelterField CollectRainShelters(ECS::World& world);
}
