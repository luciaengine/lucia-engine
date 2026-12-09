#pragma once

#include "Types/Types.h"

namespace GameEngine::Pathfinding::HexGrid
{

// 6 neighbor offsets for odd-r offset hex grid
void GetNeighborOffsets(uint32 row, int32* outDx, int32* outDz, uint32& outCount);

// Hex distance between two offset coordinates (convert to cube coords internally)
float32 Distance(uint32 ax, uint32 az, uint32 bx, uint32 bz);

// An offset from the grid's origin to the offset hex coordinate that holds it.
void LocalToHex(float32 localX, float32 localZ, float32 cellSize, int32& outCol, int32& outRow);

// An offset hex coordinate to its center, as an offset from the grid's origin.
void HexToLocal(uint32 col, uint32 row, float32 cellSize, float32& outX, float32& outZ);

} // namespace GameEngine::Pathfinding::HexGrid
