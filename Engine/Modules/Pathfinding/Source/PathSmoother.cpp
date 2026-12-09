#include "PathSmoother.h"

namespace GameEngine::Pathfinding
{

uint32 PathSmoother::Smooth(const GridMap::ReadView& grid, std::vector<Mathematics::WorldPosition>& points,
                            float32 agentRadius)
{
    if (points.size() <= 2)
        return static_cast<uint32>(points.size());

    std::vector<Mathematics::WorldPosition> smoothed;
    smoothed.reserve(points.size());
    smoothed.push_back(points.front());

    uint32 anchor = 0;
    uint32 current = 1;

    while (current < static_cast<uint32>(points.size()))
    {
        uint32 farthestVisible = current;

        for (uint32 test = current + 1; test < static_cast<uint32>(points.size()); ++test)
        {
            const Mathematics::Vector3 from = grid.GetSettings().ToLocal(points[anchor]);
            const Mathematics::Vector3 to = grid.GetSettings().ToLocal(points[test]);
            if (grid.IsSegmentClear(from, to, agentRadius))
                farthestVisible = test;
            else
                break;
        }

        smoothed.push_back(points[farthestVisible]);
        anchor = farthestVisible;
        current = farthestVisible + 1;
    }

    // Ensure the last point is always included
    if (smoothed.back() != points.back())
    {
        smoothed.push_back(points.back());
    }

    points = std::move(smoothed);
    return static_cast<uint32>(points.size());
}

} // namespace GameEngine::Pathfinding
