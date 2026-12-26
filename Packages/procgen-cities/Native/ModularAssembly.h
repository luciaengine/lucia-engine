#pragma once

#include "ProcgenCitiesTypes.h"

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::ProcgenCities
{

struct IntVec3
{
    int x = 0;
    int y = 0;
    int z = 0;

    bool operator==(const IntVec3& other) const
    {
        return x == other.x && y == other.y && z == other.z;
    }

    bool operator<(const IntVec3& other) const
    {
        if (x != other.x)
            return x < other.x;
        if (y != other.y)
            return y < other.y;
        return z < other.z;
    }
};

enum class CardinalDirection : std::uint8_t
{
    PosX = 0,
    NegX = 1,
    PosZ = 2,
    NegZ = 3,
    PosY = 4,
    NegY = 5
};

enum class SocketTag : std::uint8_t
{
    Core = 0,
    Wall = 1,
    Roof = 2,
    Bridge = 3
};

struct PieceSocket
{
    IntVec3 LocalCell; // Cell inside the piece that hosts the connector marker
    CardinalDirection Outward = CardinalDirection::PosX;
    SocketTag Tag = SocketTag::Core;
};

struct ModularPieceDef
{
    std::string Name;
    float Weight = 1.0f;
    bool IsTerminator = false;
    std::vector<IntVec3> Voxels; // Local occupied cells (includes origin (0,0,0))
    std::vector<PieceSocket> Sockets;
};

struct PlacedModularPiece
{
    std::uint32_t PieceDefIndex = 0;
    std::string Name;
    IntVec3 Origin;
    int RotationStepsY = 0; // 0, 1, 2, 3 quarter-turns around +Y
    int Depth = 0;
    std::vector<IntVec3> WorldVoxels;
};

struct ModularAssemblyResult
{
    std::vector<PlacedModularPiece> Pieces;
    std::vector<IntVec3> OccupiedVoxels;
    bool CollisionFree = true;
    bool WithinBounds = true;
};

// Default architectural voxel piece catalog (hall, corner, tower, terrace, bridge, spire cap).
std::vector<ModularPieceDef> BuildDefaultModularCatalog();

// Recursive weighted-random voxel piece assembly snapping compatible sockets with collision & bounds validation.
ModularAssemblyResult AssembleModularStructure(
    const ModularAssemblyParams& params,
    std::uint32_t seed,
    const std::vector<ModularPieceDef>& catalog = {});

} // namespace GameEngine::ProcgenCities
