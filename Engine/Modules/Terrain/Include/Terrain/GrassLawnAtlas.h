#pragma once

// Procedural sheared-height lawn impostor atlas (16 azimuths x 12 cot(elevation) slopes) for
// mid-range grass rendering in the CBT terrain shader.
// Adapted from SamG-Coder/SmartImposter (MIT License; see THIRD_PARTY_NOTICES.md).

#include "Types/Types.h"

#include <vector>

namespace GameEngine::Terrain
{

inline constexpr uint32 kGrassLawnAzimuthCount = 16u;
inline constexpr uint32 kGrassLawnSlopeCount = 12u;
inline constexpr uint32 kGrassLawnTileSize = 64u;
inline constexpr uint32 kGrassLawnMinTileSize = 4u;
// Elevation range ~79 deg (steep) down to ~2.4 deg (grazing), spaced geometrically in cot(elevation).
inline constexpr float32 kGrassLawnMinCot = 0.19438f;
inline constexpr float32 kGrassLawnMaxCot = 23.8593f;
inline constexpr float32 kGrassLawnTileWorldMeters = 1.5f;
// Normalized blade slab height relative to kGrassLawnTileWorldMeters during atlas projection.
inline constexpr float32 kGrassLawnSlabAspect = 0.30f;

/// Geometric cot(elevation) for slope ring `slopeIndex` in [0, kGrassLawnSlopeCount - 1].
float32 GrassLawnSlopeCot(uint32 slopeIndex);

/// Inverse mapping from cot(elevation) to continuous slope coordinate in [0, kGrassLawnSlopeCount - 1].
float32 GrassLawnCotToSlopeCoord(float32 cotElevation);

/// Number of per-tile mip levels down to kGrassLawnMinTileSize (4x4 per view tile).
uint32 GrassLawnMipCount(uint32 tileSize);

/// Two RGBA8_UNORM mip pyramids representing 16x12 sheared views of a periodic grass patch:
/// - Map0: R = blade height fraction t, G = sky/canopy AO, B = per-blade variation hash, A = coverage
/// - Map1: R = tangent normal X [0,1], G = tangent normal Z [0,1], B = sheared hit height h, A = tip weight
struct GrassLawnAtlasData
{
    uint32 TileSize = kGrassLawnTileSize;
    uint32 AzimuthCount = kGrassLawnAzimuthCount;
    uint32 SlopeCount = kGrassLawnSlopeCount;
    uint32 MipCount = 0u;
    std::vector<std::vector<uint8>> Map0Mips;
    std::vector<std::vector<uint8>> Map1Mips;

    uint32 LevelWidth(uint32 level) const { return (AzimuthCount * TileSize) >> level; }
    uint32 LevelHeight(uint32 level) const { return (SlopeCount * TileSize) >> level; }
    bool IsValid() const;
};

/// Bakes a periodic sheared-height lawn impostor atlas with coverage-weighted per-tile mipmaps.
GrassLawnAtlasData BakeGrassLawnAtlas(uint32 tileSize = kGrassLawnTileSize);

} // namespace GameEngine::Terrain
