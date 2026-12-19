#pragma once

#include "AssetCore/GUID.h"
#include "Engine/Weather/RainShelter.h"

#include <span>
#include <vector>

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
    std::vector<uint64> Owners;
    uint64 BeforeRevision = 0;
    uint64 AfterRevision = 0;
};

/// Spend a bounded part of a pre-edit tick preparing the unchanged scene's shelter.
/// Called on the world thread with the next completed lattice, before publication.
void PreviewTerrainRainCover(ECS::World& world, std::span<const Terrain::HybridTerrainBrick> bricks,
                             const Mathematics::Vector3& origin);
void BuildTerrainRainCover(RainShelterField& field, std::span<const Terrain::HybridTerrainBrick> bricks,
                           const Mathematics::Vector3& origin);
const TerrainRainCover* FindTerrainRainCover(const ECS::World& world);
} // namespace GameEngine::Engine
