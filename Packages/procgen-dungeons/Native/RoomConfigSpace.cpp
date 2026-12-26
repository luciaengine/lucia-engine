#include "RoomConfigSpace.h"

#include <algorithm>
#include <cstdlib>
#include <utility>
#include <vector>

namespace GameEngine::ProcgenDungeons
{
namespace
{

struct ClosedInterval
{
    int Min = 0;
    int Max = 0;
};

std::vector<ClosedInterval> SubtractIntervals(ClosedInterval candidate,
                                              std::vector<ClosedInterval> forbidden)
{
    std::vector<ClosedInterval> result;
    if (candidate.Min > candidate.Max)
        return result;

    if (forbidden.empty())
    {
        result.push_back(candidate);
        return result;
    }

    std::sort(forbidden.begin(), forbidden.end(), [](const ClosedInterval& a, const ClosedInterval& b) {
        if (a.Min != b.Min)
            return a.Min < b.Min;
        return a.Max < b.Max;
    });

    int cursor = candidate.Min;
    for (const ClosedInterval& block : forbidden)
    {
        if (block.Max < cursor)
            continue;
        if (block.Min > candidate.Max)
            break;
        if (block.Min > cursor)
            result.push_back({cursor, std::min(candidate.Max, block.Min - 1)});
        if (block.Max >= candidate.Max)
            return result;
        cursor = block.Max + 1;
    }

    if (cursor <= candidate.Max)
        result.push_back({cursor, candidate.Max});
    return result;
}

} // namespace

int ConfigSpaceSegment::OffsetCount() const
{
    return std::abs(End.X - Start.X) + std::abs(End.Y - Start.Y) + 1;
}

bool ConfigSpaceSegment::ContainsOffset(const IntPoint& offset) const
{
    if (IsHorizontal)
        return offset.Y == Start.Y && offset.X >= Start.X && offset.X <= End.X;
    return offset.X == Start.X && offset.Y >= Start.Y && offset.Y <= End.Y;
}

bool AreRoomFootprintsOverlapping(const RoomFootprint& fixedRoom,
                                  const RoomFootprint& movingRoom,
                                  const IntPoint& offset)
{
    for (const IntRect& fixedRect : fixedRoom.Rectangles)
    {
        for (const IntRect& movingRect : movingRoom.Rectangles)
        {
            if (fixedRect.Intersects(movingRect.Translated(offset)))
                return true;
        }
    }
    return false;
}

bool AreDoorsAlignedAtOffset(const RoomDoor& fixedDoor,
                             const RoomDoor& movingDoor,
                             const IntPoint& offset)
{
    if (fixedDoor.SocketType != movingDoor.SocketType)
        return false;
    if (OppositeDirection(fixedDoor.Side) != movingDoor.Side)
        return false;

    const int requiredOverlap = std::max({1, fixedDoor.MinOverlap, movingDoor.MinOverlap});
    if (fixedDoor.Side == CardinalDirection::East || fixedDoor.Side == CardinalDirection::West)
    {
        if (movingDoor.LineCoord + offset.X != fixedDoor.LineCoord)
            return false;
        const int overlapStart = std::max(fixedDoor.Start, movingDoor.Start + offset.Y);
        const int overlapEnd = std::min(fixedDoor.End, movingDoor.End + offset.Y);
        return (overlapEnd - overlapStart) >= requiredOverlap;
    }

    if (movingDoor.LineCoord + offset.Y != fixedDoor.LineCoord)
        return false;
    const int overlapStart = std::max(fixedDoor.Start, movingDoor.Start + offset.X);
    const int overlapEnd = std::min(fixedDoor.End, movingDoor.End + offset.X);
    return (overlapEnd - overlapStart) >= requiredOverlap;
}

std::vector<ConfigSpaceSegment> ComputeRoomConfigurationSpace(const RoomFootprint& fixedRoom,
                                                              const RoomFootprint& movingRoom)
{
    std::vector<ConfigSpaceSegment> segments;
    if (fixedRoom.Rectangles.empty() || movingRoom.Rectangles.empty())
        return segments;

    for (std::size_t fi = 0; fi < fixedRoom.Doors.size(); ++fi)
    {
        const RoomDoor& fixedDoor = fixedRoom.Doors[fi];
        if (fixedDoor.End <= fixedDoor.Start)
            continue;

        for (std::size_t mi = 0; mi < movingRoom.Doors.size(); ++mi)
        {
            const RoomDoor& movingDoor = movingRoom.Doors[mi];
            if (movingDoor.End <= movingDoor.Start)
                continue;
            if (fixedDoor.SocketType != movingDoor.SocketType)
                continue;
            if (OppositeDirection(fixedDoor.Side) != movingDoor.Side)
                continue;

            const int req = std::max({1, fixedDoor.MinOverlap, movingDoor.MinOverlap});
            const int slideMin = fixedDoor.Start - movingDoor.End + req;
            const int slideMax = fixedDoor.End - movingDoor.Start - req;
            if (slideMin > slideMax)
                continue;

            const bool slideVertical =
                (fixedDoor.Side == CardinalDirection::East || fixedDoor.Side == CardinalDirection::West);
            const int fixedAxisOffset = fixedDoor.LineCoord - movingDoor.LineCoord;

            std::vector<ClosedInterval> forbidden;
            for (const IntRect& fixedRect : fixedRoom.Rectangles)
            {
                for (const IntRect& movingRect : movingRoom.Rectangles)
                {
                    if (slideVertical)
                    {
                        const int mx0 = movingRect.MinX + fixedAxisOffset;
                        const int mx1 = movingRect.MaxX + fixedAxisOffset;
                        if (mx0 >= fixedRect.MaxX || mx1 <= fixedRect.MinX)
                            continue;
                        const int forbMin = (fixedRect.MinY - movingRect.MaxY) + 1;
                        const int forbMax = (fixedRect.MaxY - movingRect.MinY) - 1;
                        if (forbMin <= forbMax)
                            forbidden.push_back({forbMin, forbMax});
                    }
                    else
                    {
                        const int my0 = movingRect.MinY + fixedAxisOffset;
                        const int my1 = movingRect.MaxY + fixedAxisOffset;
                        if (my0 >= fixedRect.MaxY || my1 <= fixedRect.MinY)
                            continue;
                        const int forbMin = (fixedRect.MinX - movingRect.MaxX) + 1;
                        const int forbMax = (fixedRect.MaxX - movingRect.MinX) - 1;
                        if (forbMin <= forbMax)
                            forbidden.push_back({forbMin, forbMax});
                    }
                }
            }

            const std::vector<ClosedInterval> allowed =
                SubtractIntervals({slideMin, slideMax}, std::move(forbidden));

            for (const ClosedInterval& iv : allowed)
            {
                ConfigSpaceSegment seg;
                seg.FixedDoorIndex = static_cast<int>(fi);
                seg.MovingDoorIndex = static_cast<int>(mi);
                if (slideVertical)
                {
                    seg.IsHorizontal = false;
                    seg.Start = {fixedAxisOffset, iv.Min};
                    seg.End = {fixedAxisOffset, iv.Max};
                }
                else
                {
                    seg.IsHorizontal = true;
                    seg.Start = {iv.Min, fixedAxisOffset};
                    seg.End = {iv.Max, fixedAxisOffset};
                }
                segments.push_back(seg);
            }
        }
    }

    return segments;
}

RoomFootprint MakeRectangularRoom(int width, int height)
{
    RoomFootprint room;
    if (width > 0 && height > 0)
        room.Rectangles.push_back({0, 0, width, height});
    return room;
}

} // namespace GameEngine::ProcgenDungeons
