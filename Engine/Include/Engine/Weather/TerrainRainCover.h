#pragma once

#include "AssetCore/GUID.h"
#include "Engine/Weather/RainShelter.h"

#include <span>

namespace GameEngine::Terrain
{
struct HybridTerrainBrick;
}

namespace GameEngine::Engine
{
/// A patch-local roof for an explicitly selected precipitation stack. Gameplay particles
/// sharing the same world stay independent of the scene weather controller.
struct TerrainRainCover
{
    GUID Stack;
    RainShelterField Field;
    uint64 BeforeRevision = 0;
    uint64 AfterRevision = 0;
};

void BuildTerrainRainCover(RainShelterField& field, std::span<const Terrain::HybridTerrainBrick> bricks,
                           const Mathematics::Vector3& origin);
const TerrainRainCover* FindTerrainRainCover(const ECS::World& world);
} // namespace GameEngine::Engine
