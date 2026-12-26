#pragma once

#include "Grid2D.h"

#include <cstdint>
#include <vector>

namespace GameEngine::ProcgenDungeons
{

// Axis-aligned door opening on a room's outer boundary.
// Uses half-open cell interval [Start, End) along the wall axis:
// - East/West doors lie on x = LineCoord and span y in [Start, End).
// - North/South doors lie on y = LineCoord and span x in [Start, End).
struct RoomDoor
{
    CardinalDirection Side = CardinalDirection::East;
    int LineCoord = 0;
    int Start = 0;
    int End = 1;
    int SocketType = 0;
    int MinOverlap = 1;
};

struct RoomFootprint
{
    std::vector<IntRect> Rectangles;
    std::vector<RoomDoor> Doors;
};

// Closed integer line segment [Start, End] of valid translation offsets (dx, dy)
// for a moving room relative to a fixed room so compatible doors coincide without
// any footprint rectangle overlap.
struct ConfigSpaceSegment
{
    IntPoint Start;
    IntPoint End;
    int FixedDoorIndex = -1;
    int MovingDoorIndex = -1;
    bool IsHorizontal = false;

    int OffsetCount() const;
    bool ContainsOffset(const IntPoint& offset) const;
};

// Computes all exact integer offset segments where a door of `movingRoom`
// coincides with a compatible opposite-facing door of `fixedRoom` without overlap.
std::vector<ConfigSpaceSegment> ComputeRoomConfigurationSpace(const RoomFootprint& fixedRoom,
                                                              const RoomFootprint& movingRoom);

// Returns true if any rectangle in `fixedRoom` strictly overlaps any rectangle
// in `movingRoom` translated by `offset`. Touching along a boundary edge is allowed.
bool AreRoomFootprintsOverlapping(const RoomFootprint& fixedRoom,
                                  const RoomFootprint& movingRoom,
                                  const IntPoint& offset);

// Returns true if the two specified doors coincide and overlap by at least the required width.
bool AreDoorsAlignedAtOffset(const RoomDoor& fixedDoor,
                             const RoomDoor& movingDoor,
                             const IntPoint& offset);

// Builds a rectangular room footprint helper with [0, width) x [0, height).
RoomFootprint MakeRectangularRoom(int width, int height);

} // namespace GameEngine::ProcgenDungeons
