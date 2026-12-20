#pragma once

#include "ECS/ECS.h"
#include "Mathematics/Vector4.h"
#include "Types/Types.h"
#include <array>

namespace GameEngine::ECS { class World; }

namespace GameEngine::Engine
{
inline constexpr uint32 kRainMapSize = 56;
inline constexpr uint32 kRainMapCells = kRainMapSize * kRainMapSize;

// A top-down render of the enabled meshes. Two 16-bit heights share a word
// to keep the forward light block within the portable uniform buffer limit.
struct RainShelterGPU
{
    Mathematics::Vector4 Footprint{}; // min XZ, max XZ
    Mathematics::Vector4 Elevation{}; // minimum height, height per integer step
    std::array<float32, kRainMapSize> Columns{}, Rows{}; // lower edges of nonuniform cells
    std::array<uint32, kRainMapCells / 2> Heights{};
};

static_assert(sizeof(RainShelterGPU) == 32 + 2 * kRainMapSize * sizeof(float32) + 2 * kRainMapCells);

struct RainShelterField
{
    RainShelterGPU Map;
    // Tracking the runner-up lets a surface reject its own geometry without
    // discarding a roof sharing the same map cell.
    std::array<uint64, kRainMapCells> Owners{};
    std::array<float32, kRainMapCells> Below{};
    uint64 ScanCount = 0;
    uint64 RangeBuildCount = 0;
    bool IntersectDrop(const Mathematics::Vector3& from, const Mathematics::Vector3& to, float radius, Mathematics::Vector3& hit) const;
    bool Covers(const Mathematics::Vector3& point, uint64 ignoreEntity = 0) const;
};

const RainShelterField& CollectRainShelters(ECS::World& world);
}
