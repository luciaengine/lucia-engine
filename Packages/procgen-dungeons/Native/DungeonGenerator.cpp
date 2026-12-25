#include "DungeonGenerator.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <numeric>
#include <queue>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine::ProcgenDungeons
{
namespace
{

constexpr int kDirX[4] = {0, 1, 0, -1};
constexpr int kDirY[4] = {1, 0, -1, 0};

struct DisjointSet
{
    std::vector<int> Parent;
    std::vector<int> Rank;

    explicit DisjointSet(int count)
        : Parent(static_cast<std::size_t>(count)),
          Rank(static_cast<std::size_t>(count), 0)
    {
        std::iota(Parent.begin(), Parent.end(), 0);
    }

    int Find(int x)
    {
        int root = x;
        while (Parent[static_cast<std::size_t>(root)] != root)
            root = Parent[static_cast<std::size_t>(root)];
        while (Parent[static_cast<std::size_t>(x)] != root)
        {
            const int next = Parent[static_cast<std::size_t>(x)];
            Parent[static_cast<std::size_t>(x)] = root;
            x = next;
        }
        return root;
    }

    bool Unite(int a, int b)
    {
        a = Find(a);
        b = Find(b);
        if (a == b)
            return false;
        if (Rank[static_cast<std::size_t>(a)] < Rank[static_cast<std::size_t>(b)])
            std::swap(a, b);
        Parent[static_cast<std::size_t>(b)] = a;
        if (Rank[static_cast<std::size_t>(a)] == Rank[static_cast<std::size_t>(b)])
            ++Rank[static_cast<std::size_t>(a)];
        return true;
    }
};

struct DoublePoint
{
    double X = 0.0;
    double Y = 0.0;
};

struct Triangle
{
    int A = 0;
    int B = 0;
    int C = 0;
};

bool PointInCircumcircle(const std::vector<DoublePoint>& pts, const Triangle& tri, const DoublePoint& p)
{
    const DoublePoint& a = pts[static_cast<std::size_t>(tri.A)];
    const DoublePoint& b = pts[static_cast<std::size_t>(tri.B)];
    const DoublePoint& c = pts[static_cast<std::size_t>(tri.C)];

    const double ax = a.X - p.X;
    const double ay = a.Y - p.Y;
    const double bx = b.X - p.X;
    const double by = b.Y - p.Y;
    const double cx = c.X - p.X;
    const double cy = c.Y - p.Y;

    const double det =
        (ax * ax + ay * ay) * (bx * cy - cx * by) -
        (bx * bx + by * by) * (ax * cy - cx * ay) +
        (cx * cx + cy * cy) * (ax * by - bx * ay);

    const double orient = (b.X - a.X) * (c.Y - a.Y) - (b.Y - a.Y) * (c.X - a.X);
    if (std::abs(orient) < 1e-9)
        return false;
    return (orient > 0.0) ? (det > 1e-9) : (det < -1e-9);
}

std::vector<std::pair<int, int>> ComputeDelaunayEdges(const std::vector<DungeonRoom>& rooms)
{
    std::vector<std::pair<int, int>> uniqueEdges;
    const int n = static_cast<int>(rooms.size());
    if (n <= 1)
        return uniqueEdges;
    if (n == 2)
    {
        uniqueEdges.push_back({0, 1});
        return uniqueEdges;
    }

    std::vector<DoublePoint> pts;
    pts.reserve(static_cast<std::size_t>(n + 3));
    double minX = 1e9;
    double minY = 1e9;
    double maxX = -1e9;
    double maxY = -1e9;
    for (const DungeonRoom& room : rooms)
    {
        const IntPoint c = room.Center();
        const double x = static_cast<double>(c.X);
        const double y = static_cast<double>(c.Y);
        minX = std::min(minX, x);
        minY = std::min(minY, y);
        maxX = std::max(maxX, x);
        maxY = std::max(maxY, y);
        pts.push_back({x, y});
    }

    const double span = std::max({maxX - minX, maxY - minY, 10.0});
    const double midX = (minX + maxX) * 0.5;
    const double midY = (minY + maxY) * 0.5;

    const int s0 = n;
    const int s1 = n + 1;
    const int s2 = n + 2;
    pts.push_back({midX - 20.0 * span, midY - 10.0 * span});
    pts.push_back({midX + 20.0 * span, midY - 10.0 * span});
    pts.push_back({midX, midY + 20.0 * span});

    std::vector<Triangle> triangles;
    triangles.push_back({s0, s1, s2});

    for (int i = 0; i < n; ++i)
    {
        const DoublePoint p = pts[static_cast<std::size_t>(i)];
        std::vector<std::pair<int, int>> polygonEdges;
        std::vector<Triangle> kept;
        kept.reserve(triangles.size());

        for (const Triangle& tri : triangles)
        {
            if (PointInCircumcircle(pts, tri, p))
            {
                const int verts[3] = {tri.A, tri.B, tri.C};
                for (int e = 0; e < 3; ++e)
                {
                    int u = verts[e];
                    int v = verts[(e + 1) % 3];
                    if (u > v)
                        std::swap(u, v);
                    polygonEdges.push_back({u, v});
                }
            }
            else
            {
                kept.push_back(tri);
            }
        }

        // Keep only boundary edges that appear exactly once among removed triangles.
        std::sort(polygonEdges.begin(), polygonEdges.end());
        std::vector<std::pair<int, int>> boundary;
        for (std::size_t e = 0; e < polygonEdges.size();)
        {
            std::size_t j = e + 1;
            while (j < polygonEdges.size() && polygonEdges[j] == polygonEdges[e])
                ++j;
            if (j - e == 1)
                boundary.push_back(polygonEdges[e]);
            e = j;
        }

        triangles = std::move(kept);
        for (const auto& [u, v] : boundary)
            triangles.push_back({u, v, i});
    }

    std::set<std::pair<int, int>> edgeSet;
    for (const Triangle& tri : triangles)
    {
        const int verts[3] = {tri.A, tri.B, tri.C};
        for (int e = 0; e < 3; ++e)
        {
            int u = verts[e];
            int v = verts[(e + 1) % 3];
            if (u >= n || v >= n)
                continue;
            if (u > v)
                std::swap(u, v);
            edgeSet.insert({u, v});
        }
    }

    // Fallback in case all centers are strictly collinear.
    if (edgeSet.empty())
    {
        for (int i = 0; i + 1 < n; ++i)
            edgeSet.insert({i, i + 1});
    }

    uniqueEdges.assign(edgeSet.begin(), edgeSet.end());
    return uniqueEdges;
}

double RoomDistanceSq(const DungeonRoom& a, const DungeonRoom& b)
{
    const IntPoint ca = a.Center();
    const IntPoint cb = b.Center();
    const double dx = static_cast<double>(ca.X - cb.X);
    const double dy = static_cast<double>(ca.Y - cb.Y);
    return dx * dx + dy * dy;
}

std::vector<DungeonEdge> BuildMstPlusLoops(const std::vector<DungeonRoom>& rooms,
                                           float loopEdgeRatio,
                                           DeterministicRng& rng)
{
    const int n = static_cast<int>(rooms.size());
    std::vector<DungeonEdge> result;
    if (n <= 1)
        return result;

    struct WeightedEdge
    {
        int A = 0;
        int B = 0;
        double DistSq = 0.0;
    };

    std::vector<WeightedEdge> candidates;
    for (const auto& [u, v] : ComputeDelaunayEdges(rooms))
        candidates.push_back({u, v, RoomDistanceSq(rooms[static_cast<std::size_t>(u)], rooms[static_cast<std::size_t>(v)])});

    std::sort(candidates.begin(), candidates.end(), [](const WeightedEdge& lhs, const WeightedEdge& rhs) {
        if (lhs.DistSq != rhs.DistSq)
            return lhs.DistSq < rhs.DistSq;
        if (lhs.A != rhs.A)
            return lhs.A < rhs.A;
        return lhs.B < rhs.B;
    });

    DisjointSet dsu(n);
    std::vector<WeightedEdge> nonTreeEdges;
    for (const WeightedEdge& edge : candidates)
    {
        if (dsu.Unite(edge.A, edge.B))
            result.push_back({edge.A, edge.B, false});
        else
            nonTreeEdges.push_back(edge);
    }

    // Guarantee full room-graph connectivity even if Delaunay omitted a collinear bridge.
    for (int i = 1; i < n; ++i)
    {
        if (dsu.Unite(0, i))
            result.push_back({0, i, false});
    }

    const float ratio = std::clamp(loopEdgeRatio, 0.0f, 1.0f);
    for (const WeightedEdge& edge : nonTreeEdges)
    {
        if (rng.NextUnitFloat() < ratio)
            result.push_back({edge.A, edge.B, true});
    }

    return result;
}

void CarveRoomRect(Grid2D<DungeonCell>& grid, const IntRect& rect)
{
    for (int y = rect.MinY; y < rect.MaxY; ++y)
    {
        for (int x = rect.MinX; x < rect.MaxX; ++x)
        {
            if (grid.InBounds(x, y))
                grid.At(x, y) = DungeonCell::Floor;
        }
    }
}

void CarveAStarCorridor(Grid2D<DungeonCell>& grid,
                        const Grid2D<int>& roomOwner,
                        IntPoint start,
                        IntPoint goal)
{
    const int width = grid.GetWidth();
    const int height = grid.GetHeight();
    if (!grid.InBounds(start.X, start.Y) || !grid.InBounds(goal.X, goal.Y))
        return;

    const std::size_t cellCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    constexpr int kInf = std::numeric_limits<int>::max() / 4;
    std::vector<int> gScore(cellCount, kInf);
    std::vector<int> cameFrom(cellCount, -1);

    struct OpenNode
    {
        int F = 0;
        int Index = 0;
        bool operator>(const OpenNode& other) const { return F > other.F; }
    };

    const auto heuristic = [&goal](int x, int y) {
        return (std::abs(goal.X - x) + std::abs(goal.Y - y)) * 2;
    };

    std::priority_queue<OpenNode, std::vector<OpenNode>, std::greater<OpenNode>> open;
    const int startIdx = static_cast<int>(grid.IndexOf(start.X, start.Y));
    const int goalIdx = static_cast<int>(grid.IndexOf(goal.X, goal.Y));
    const int startRoom = roomOwner.InBounds(start.X, start.Y) ? roomOwner.At(start.X, start.Y) : -1;
    const int goalRoom = roomOwner.InBounds(goal.X, goal.Y) ? roomOwner.At(goal.X, goal.Y) : -1;

    gScore[static_cast<std::size_t>(startIdx)] = 0;
    open.push({heuristic(start.X, start.Y), startIdx});

    while (!open.empty())
    {
        const OpenNode current = open.top();
        open.pop();

        if (current.Index == goalIdx)
            break;

        const int cx = current.Index % width;
        const int cy = current.Index / width;
        const int curG = gScore[static_cast<std::size_t>(current.Index)];

        for (int d = 0; d < 4; ++d)
        {
            const int nx = cx + kDirX[d];
            const int ny = cy + kDirY[d];
            if (nx <= 0 || nx >= width - 1 || ny <= 0 || ny >= height - 1)
            {
                if (nx != goal.X || ny != goal.Y)
                    continue;
            }
            if (!grid.InBounds(nx, ny))
                continue;

            int stepCost = 4; // Wall tile
            const DungeonCell cell = grid.At(nx, ny);
            if (cell == DungeonCell::Corridor)
                stepCost = 1; // Encourage clean corridor reuse
            else if (cell == DungeonCell::Floor)
            {
                const int owner = roomOwner.At(nx, ny);
                stepCost = (owner == startRoom || owner == goalRoom || owner == -1) ? 2 : 7;
            }

            const int nextIdx = static_cast<int>(grid.IndexOf(nx, ny));
            const int tentativeG = curG + stepCost;
            if (tentativeG < gScore[static_cast<std::size_t>(nextIdx)])
            {
                gScore[static_cast<std::size_t>(nextIdx)] = tentativeG;
                cameFrom[static_cast<std::size_t>(nextIdx)] = current.Index;
                open.push({tentativeG + heuristic(nx, ny), nextIdx});
            }
        }
    }

    if (cameFrom[static_cast<std::size_t>(goalIdx)] == -1 && startIdx != goalIdx)
    {
        // Deterministic L-tunnel fallback.
        int x = start.X;
        int y = start.Y;
        while (x != goal.X)
        {
            if (grid.At(x, y) == DungeonCell::Wall)
                grid.At(x, y) = DungeonCell::Corridor;
            x += (goal.X > x) ? 1 : -1;
        }
        while (y != goal.Y)
        {
            if (grid.At(x, y) == DungeonCell::Wall)
                grid.At(x, y) = DungeonCell::Corridor;
            y += (goal.Y > y) ? 1 : -1;
        }
        return;
    }

    int cursor = goalIdx;
    while (cursor != -1)
    {
        const int x = cursor % width;
        const int y = cursor / width;
        if (grid.At(x, y) == DungeonCell::Wall)
            grid.At(x, y) = DungeonCell::Corridor;
        if (cursor == startIdx)
            break;
        cursor = cameFrom[static_cast<std::size_t>(cursor)];
    }
}

void CarveBspRooms(const DungeonConfig& config, DeterministicRng& rng, DungeonResult& out)
{
    struct BspNode
    {
        IntRect Region;
        int Left = -1;
        int Right = -1;
    };

    std::vector<BspNode> nodes;
    nodes.push_back({{1, 1, config.Width - 1, config.Height - 1}, -1, -1});

    const int minLeafSpan = config.MinRoomSize + 3;
    std::vector<int> leaves;

    // Iterative BFS split up to TargetRoomCount leaves.
    std::deque<int> work;
    work.push_back(0);
    while (!work.empty() && static_cast<int>(leaves.size() + work.size()) < config.TargetRoomCount)
    {
        const int idx = work.front();
        work.pop_front();
        const IntRect reg = nodes[static_cast<std::size_t>(idx)].Region;

        const bool canSplitX = reg.Width() >= minLeafSpan * 2;
        const bool canSplitY = reg.Height() >= minLeafSpan * 2;
        if (!canSplitX && !canSplitY)
        {
            leaves.push_back(idx);
            continue;
        }

        bool splitX = false;
        if (canSplitX && canSplitY)
        {
            if (reg.Width() > reg.Height() + 2)
                splitX = true;
            else if (reg.Height() > reg.Width() + 2)
                splitX = false;
            else
                splitX = rng.NextInt(0, 1) == 0;
        }
        else
        {
            splitX = canSplitX;
        }

        IntRect first = reg;
        IntRect second = reg;
        if (splitX)
        {
            const int split = rng.NextInt(reg.MinX + minLeafSpan, reg.MaxX - minLeafSpan);
            first.MaxX = split;
            second.MinX = split;
        }
        else
        {
            const int split = rng.NextInt(reg.MinY + minLeafSpan, reg.MaxY - minLeafSpan);
            first.MaxY = split;
            second.MinY = split;
        }

        const int leftIdx = static_cast<int>(nodes.size());
        nodes.push_back({first, -1, -1});
        const int rightIdx = static_cast<int>(nodes.size());
        nodes.push_back({second, -1, -1});
        nodes[static_cast<std::size_t>(idx)].Left = leftIdx;
        nodes[static_cast<std::size_t>(idx)].Right = rightIdx;
        work.push_back(leftIdx);
        work.push_back(rightIdx);
    }

    while (!work.empty())
    {
        leaves.push_back(work.front());
        work.pop_front();
    }

    for (const int leafIdx : leaves)
    {
        const IntRect reg = nodes[static_cast<std::size_t>(leafIdx)].Region;
        const int maxW = std::min(config.MaxRoomSize, std::max(1, reg.Width() - 2));
        const int maxH = std::min(config.MaxRoomSize, std::max(1, reg.Height() - 2));
        const int minW = std::min(config.MinRoomSize, maxW);
        const int minH = std::min(config.MinRoomSize, maxH);
        const int roomW = rng.NextInt(minW, maxW);
        const int roomH = rng.NextInt(minH, maxH);

        const int rx = rng.NextInt(reg.MinX + 1, std::max(reg.MinX + 1, reg.MaxX - 1 - roomW));
        const int ry = rng.NextInt(reg.MinY + 1, std::max(reg.MinY + 1, reg.MaxY - 1 - roomH));

        DungeonRoom room;
        room.Id = static_cast<int>(out.Rooms.size());
        room.Bounds = {rx, ry, rx + roomW, ry + roomH};
        out.Rooms.push_back(room);
    }

    Grid2D<int> roomOwner(config.Width, config.Height, -1);
    for (const DungeonRoom& room : out.Rooms)
    {
        CarveRoomRect(out.Grid, room.Bounds);
        for (int y = room.Bounds.MinY; y < room.Bounds.MaxY; ++y)
        {
            for (int x = room.Bounds.MinX; x < room.Bounds.MaxX; ++x)
            {
                if (roomOwner.InBounds(x, y))
                    roomOwner.At(x, y) = room.Id;
            }
        }
    }

    out.Edges = BuildMstPlusLoops(out.Rooms, config.LoopEdgeRatio, rng);
    for (const DungeonEdge& edge : out.Edges)
    {
        CarveAStarCorridor(out.Grid,
                           roomOwner,
                           out.Rooms[static_cast<std::size_t>(edge.RoomA)].Center(),
                           out.Rooms[static_cast<std::size_t>(edge.RoomB)].Center());
    }
}

void CarvePoissonRooms(const DungeonConfig& config, DeterministicRng& rng, DungeonResult& out)
{
    const int maxAttempts = std::max(64, config.TargetRoomCount * 40);
    const int pad = std::max(1, config.RoomPadding);

    for (int attempt = 0; attempt < maxAttempts && static_cast<int>(out.Rooms.size()) < config.TargetRoomCount; ++attempt)
    {
        const int maxW = std::min(config.MaxRoomSize, std::max(1, config.Width - 4));
        const int maxH = std::min(config.MaxRoomSize, std::max(1, config.Height - 4));
        const int minW = std::min(config.MinRoomSize, maxW);
        const int minH = std::min(config.MinRoomSize, maxH);
        const int rw = rng.NextInt(minW, maxW);
        const int rh = rng.NextInt(minH, maxH);
        const int x = rng.NextInt(2, std::max(2, config.Width - 2 - rw));
        const int y = rng.NextInt(2, std::max(2, config.Height - 2 - rh));

        const IntRect candidate{x, y, x + rw, y + rh};
        const IntRect padded{x - pad, y - pad, x + rw + pad, y + rh + pad};

        bool overlaps = false;
        for (const DungeonRoom& existing : out.Rooms)
        {
            if (padded.Intersects(existing.Bounds))
            {
                overlaps = true;
                break;
            }
        }
        if (overlaps)
            continue;

        DungeonRoom room;
        room.Id = static_cast<int>(out.Rooms.size());
        room.Bounds = candidate;
        out.Rooms.push_back(room);
    }

    // Guarantee at least one valid room even on tight maps.
    if (out.Rooms.empty())
    {
        const int rw = std::clamp(config.MinRoomSize, 3, std::max(3, config.Width - 2));
        const int rh = std::clamp(config.MinRoomSize, 3, std::max(3, config.Height - 2));
        const int rx = std::max(1, (config.Width - rw) / 2);
        const int ry = std::max(1, (config.Height - rh) / 2);
        out.Rooms.push_back({0, {rx, ry, rx + rw, ry + rh}});
    }

    Grid2D<int> roomOwner(config.Width, config.Height, -1);
    for (const DungeonRoom& room : out.Rooms)
    {
        CarveRoomRect(out.Grid, room.Bounds);
        for (int y = room.Bounds.MinY; y < room.Bounds.MaxY; ++y)
        {
            for (int x = room.Bounds.MinX; x < room.Bounds.MaxX; ++x)
            {
                if (roomOwner.InBounds(x, y))
                    roomOwner.At(x, y) = room.Id;
            }
        }
    }

    out.Edges = BuildMstPlusLoops(out.Rooms, config.LoopEdgeRatio, rng);
    for (const DungeonEdge& edge : out.Edges)
    {
        CarveAStarCorridor(out.Grid,
                           roomOwner,
                           out.Rooms[static_cast<std::size_t>(edge.RoomA)].Center(),
                           out.Rooms[static_cast<std::size_t>(edge.RoomB)].Center());
    }
}

void CarveCellularCavern(const DungeonConfig& config, DeterministicRng& rng, DungeonResult& out)
{
    const int width = config.Width;
    const int height = config.Height;

    for (int y = 1; y < height - 1; ++y)
    {
        for (int x = 1; x < width - 1; ++x)
        {
            const bool wall = rng.NextUnitFloat() < config.CavernFillProbability;
            out.Grid.At(x, y) = wall ? DungeonCell::Wall : DungeonCell::Floor;
        }
    }

    Grid2D<DungeonCell> scratch(width, height, DungeonCell::Wall);
    for (int iter = 0; iter < config.CavernIterations; ++iter)
    {
        for (int y = 1; y < height - 1; ++y)
        {
            for (int x = 1; x < width - 1; ++x)
            {
                int wallNeighbors = 0;
                for (int dy = -1; dy <= 1; ++dy)
                {
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        if (dx == 0 && dy == 0)
                            continue;
                        if (out.Grid.At(x + dx, y + dy) == DungeonCell::Wall)
                            ++wallNeighbors;
                    }
                }
                const bool isWall = (out.Grid.At(x, y) == DungeonCell::Wall);
                const bool nextWall = isWall ? (wallNeighbors >= 4) : (wallNeighbors >= 5);
                scratch.At(x, y) = nextWall ? DungeonCell::Wall : DungeonCell::Floor;
            }
        }
        out.Grid = scratch;
    }

    // Ensure at least one open chamber exists if noise filled the whole grid.
    int floorCount = 0;
    for (const DungeonCell cell : out.Grid.Data())
    {
        if (IsWalkableDungeonCell(cell))
            ++floorCount;
    }
    if (floorCount == 0)
    {
        const IntPoint center{width / 2, height / 2};
        CarveRoomRect(out.Grid, {center.X - 2, center.Y - 2, center.X + 3, center.Y + 3});
    }

    // Identify connected walkable regions via flood fill.
    Grid2D<int> labels(width, height, -1);
    std::vector<std::vector<IntPoint>> components;
    std::deque<IntPoint> queue;

    for (int y = 1; y < height - 1; ++y)
    {
        for (int x = 1; x < width - 1; ++x)
        {
            if (!IsWalkableDungeonCell(out.Grid.At(x, y)) || labels.At(x, y) != -1)
                continue;
            const int compId = static_cast<int>(components.size());
            components.emplace_back();
            labels.At(x, y) = compId;
            queue.push_back({x, y});
            while (!queue.empty())
            {
                const IntPoint cur = queue.front();
                queue.pop_front();
                components.back().push_back(cur);
                for (int d = 0; d < 4; ++d)
                {
                    const int nx = cur.X + kDirX[d];
                    const int ny = cur.Y + kDirY[d];
                    if (out.Grid.InBounds(nx, ny) &&
                        IsWalkableDungeonCell(out.Grid.At(nx, ny)) &&
                        labels.At(nx, ny) == -1)
                    {
                        labels.At(nx, ny) = compId;
                        queue.push_back({nx, ny});
                    }
                }
            }
        }
    }

    // Sort regions by size descending and connect every smaller region to the primary region.
    std::sort(components.begin(), components.end(),
              [](const std::vector<IntPoint>& a, const std::vector<IntPoint>& b) {
                  return a.size() > b.size();
              });

    for (std::size_t i = 0; i < components.size(); ++i)
    {
        int minX = width;
        int minY = height;
        int maxX = 0;
        int maxY = 0;
        for (const IntPoint& p : components[i])
        {
            minX = std::min(minX, p.X);
            minY = std::min(minY, p.Y);
            maxX = std::max(maxX, p.X + 1);
            maxY = std::max(maxY, p.Y + 1);
        }
        out.Rooms.push_back({static_cast<int>(i), {minX, minY, maxX, maxY}});
    }

    Grid2D<int> emptyOwner(width, height, -1);
    const IntPoint primaryAnchor = components[0][0];
    for (std::size_t i = 1; i < components.size(); ++i)
    {
        // Find closest cell in component[i] to primaryAnchor for short natural tunnels.
        IntPoint bestFrom = components[i][0];
        int bestDist = std::numeric_limits<int>::max();
        for (const IntPoint& p : components[i])
        {
            const int d = std::abs(p.X - primaryAnchor.X) + std::abs(p.Y - primaryAnchor.Y);
            if (d < bestDist)
            {
                bestDist = d;
                bestFrom = p;
            }
        }
        CarveAStarCorridor(out.Grid, emptyOwner, bestFrom, primaryAnchor);
        out.Edges.push_back({0, static_cast<int>(i), false});
    }

    out.StartPoint = primaryAnchor;
    out.StartRoomId = 0;
}

void PlaceDoors(DungeonResult& dungeon)
{
    const int width = dungeon.Grid.GetWidth();
    const int height = dungeon.Grid.GetHeight();

    for (int y = 1; y < height - 1; ++y)
    {
        for (int x = 1; x < width - 1; ++x)
        {
            if (dungeon.Grid.At(x, y) != DungeonCell::Corridor)
                continue;

            const bool touchesFloorN = dungeon.Grid.At(x, y + 1) == DungeonCell::Floor;
            const bool touchesFloorS = dungeon.Grid.At(x, y - 1) == DungeonCell::Floor;
            const bool touchesFloorE = dungeon.Grid.At(x + 1, y) == DungeonCell::Floor;
            const bool touchesFloorW = dungeon.Grid.At(x - 1, y) == DungeonCell::Floor;
            const int floorSides = static_cast<int>(touchesFloorN) +
                                   static_cast<int>(touchesFloorS) +
                                   static_cast<int>(touchesFloorE) +
                                   static_cast<int>(touchesFloorW);
            if (floorSides == 0)
                continue;

            const bool wallsEW = dungeon.Grid.At(x - 1, y) == DungeonCell::Wall &&
                                 dungeon.Grid.At(x + 1, y) == DungeonCell::Wall;
            const bool wallsNS = dungeon.Grid.At(x, y - 1) == DungeonCell::Wall &&
                                 dungeon.Grid.At(x, y + 1) == DungeonCell::Wall;
            if (wallsEW || wallsNS)
                dungeon.Grid.At(x, y) = DungeonCell::Door;
        }
    }
}

IntPoint FindFarthestWalkableCell(const Grid2D<DungeonCell>& grid, IntPoint start)
{
    if (!grid.InBounds(start.X, start.Y) || !IsWalkableDungeonCell(grid.At(start.X, start.Y)))
        return start;

    Grid2D<int> dist(grid.GetWidth(), grid.GetHeight(), -1);
    std::deque<IntPoint> queue;
    dist.At(start.X, start.Y) = 0;
    queue.push_back(start);

    IntPoint farthest = start;
    int maxDist = 0;

    while (!queue.empty())
    {
        const IntPoint cur = queue.front();
        queue.pop_front();
        const int curDist = dist.At(cur.X, cur.Y);
        if (curDist > maxDist)
        {
            maxDist = curDist;
            farthest = cur;
        }

        for (int d = 0; d < 4; ++d)
        {
            const int nx = cur.X + kDirX[d];
            const int ny = cur.Y + kDirY[d];
            if (grid.InBounds(nx, ny) &&
                IsWalkableDungeonCell(grid.At(nx, ny)) &&
                dist.At(nx, ny) == -1)
            {
                dist.At(nx, ny) = curDist + 1;
                queue.push_back({nx, ny});
            }
        }
    }
    return farthest;
}

void RepairDisconnectedPockets(DungeonResult& dungeon)
{
    Grid2D<int> emptyOwner(dungeon.Grid.GetWidth(), dungeon.Grid.GetHeight(), -1);
    for (int safety = 0; safety < 64; ++safety)
    {
        Grid2D<std::uint8_t> visited(dungeon.Grid.GetWidth(), dungeon.Grid.GetHeight(), 0u);
        std::deque<IntPoint> queue;
        if (dungeon.Grid.InBounds(dungeon.StartPoint.X, dungeon.StartPoint.Y) &&
            IsWalkableDungeonCell(dungeon.Grid.At(dungeon.StartPoint.X, dungeon.StartPoint.Y)))
        {
            visited.At(dungeon.StartPoint.X, dungeon.StartPoint.Y) = 1u;
            queue.push_back(dungeon.StartPoint);
        }
        while (!queue.empty())
        {
            const IntPoint cur = queue.front();
            queue.pop_front();
            for (int d = 0; d < 4; ++d)
            {
                const int nx = cur.X + kDirX[d];
                const int ny = cur.Y + kDirY[d];
                if (dungeon.Grid.InBounds(nx, ny) &&
                    IsWalkableDungeonCell(dungeon.Grid.At(nx, ny)) &&
                    !visited.At(nx, ny))
                {
                    visited.At(nx, ny) = 1u;
                    queue.push_back({nx, ny});
                }
            }
        }

        bool foundUnreachable = false;
        IntPoint target;
        for (int y = 0; y < dungeon.Grid.GetHeight() && !foundUnreachable; ++y)
        {
            for (int x = 0; x < dungeon.Grid.GetWidth(); ++x)
            {
                if (IsWalkableDungeonCell(dungeon.Grid.At(x, y)) && !visited.At(x, y))
                {
                    target = {x, y};
                    foundUnreachable = true;
                    break;
                }
            }
        }
        if (!foundUnreachable)
            return;

        CarveAStarCorridor(dungeon.Grid, emptyOwner, target, dungeon.StartPoint);
    }
}

} // namespace

void DungeonConfig::Sanitize()
{
    Width = std::clamp(Width, 16, 160);
    Height = std::clamp(Height, 16, 160);
    MinRoomSize = std::clamp(MinRoomSize, 3, 24);
    MaxRoomSize = std::clamp(MaxRoomSize, MinRoomSize, 32);
    TargetRoomCount = std::clamp(TargetRoomCount, 2, 48);
    RoomPadding = std::clamp(RoomPadding, 1, 8);
    LoopEdgeRatio = std::clamp(LoopEdgeRatio, 0.0f, 1.0f);
    CavernFillProbability = std::clamp(CavernFillProbability, 0.2f, 0.75f);
    CavernIterations = std::clamp(CavernIterations, 1, 10);
}

DungeonResult GenerateDungeon(const DungeonConfig& rawConfig)
{
    DungeonConfig config = rawConfig;
    config.Sanitize();

    DungeonResult result;
    result.Grid = Grid2D<DungeonCell>(config.Width, config.Height, DungeonCell::Wall);
    DeterministicRng rng(config.Seed);

    switch (config.Mode)
    {
    case DungeonMode::BspRooms:
        CarveBspRooms(config, rng, result);
        break;
    case DungeonMode::PoissonRooms:
        CarvePoissonRooms(config, rng, result);
        break;
    case DungeonMode::CellularCavern:
        CarveCellularCavern(config, rng, result);
        break;
    }

    if (config.Mode != DungeonMode::CellularCavern && !result.Rooms.empty())
    {
        result.StartRoomId = 0;
        result.StartPoint = result.Rooms[0].Center();
    }

    if (config.MarkDoors && config.Mode != DungeonMode::CellularCavern)
        PlaceDoors(result);

    RepairDisconnectedPockets(result);

    result.EndPoint = FindFarthestWalkableCell(result.Grid, result.StartPoint);
    result.EndRoomId = -1;
    for (const DungeonRoom& room : result.Rooms)
    {
        if (room.Bounds.Contains(result.EndPoint.X, result.EndPoint.Y))
        {
            result.EndRoomId = room.Id;
            break;
        }
    }

    if (result.Grid.InBounds(result.StartPoint.X, result.StartPoint.Y))
        result.Grid.At(result.StartPoint.X, result.StartPoint.Y) = DungeonCell::Start;
    if (result.Grid.InBounds(result.EndPoint.X, result.EndPoint.Y) &&
        !(result.EndPoint == result.StartPoint))
    {
        result.Grid.At(result.EndPoint.X, result.EndPoint.Y) = DungeonCell::End;
    }

    result.Reachability = VerifyDungeonReachability(result);
    return result;
}

DungeonReachabilityStats VerifyDungeonReachability(const DungeonResult& dungeon)
{
    DungeonReachabilityStats stats;
    const int width = dungeon.Grid.GetWidth();
    const int height = dungeon.Grid.GetHeight();
    if (width <= 0 || height <= 0)
        return stats;

    for (const DungeonCell cell : dungeon.Grid.Data())
    {
        if (IsWalkableDungeonCell(cell))
            ++stats.TotalWalkable;
    }

    if (!dungeon.Grid.InBounds(dungeon.StartPoint.X, dungeon.StartPoint.Y) ||
        !IsWalkableDungeonCell(dungeon.Grid.At(dungeon.StartPoint.X, dungeon.StartPoint.Y)))
    {
        return stats;
    }

    Grid2D<std::uint8_t> visited(width, height, 0u);
    std::deque<IntPoint> queue;
    visited.At(dungeon.StartPoint.X, dungeon.StartPoint.Y) = 1u;
    queue.push_back(dungeon.StartPoint);

    while (!queue.empty())
    {
        const IntPoint cur = queue.front();
        queue.pop_front();
        ++stats.ReachableWalkable;

        for (int d = 0; d < 4; ++d)
        {
            const int nx = cur.X + kDirX[d];
            const int ny = cur.Y + kDirY[d];
            if (dungeon.Grid.InBounds(nx, ny) &&
                IsWalkableDungeonCell(dungeon.Grid.At(nx, ny)) &&
                !visited.At(nx, ny))
            {
                visited.At(nx, ny) = 1u;
                queue.push_back({nx, ny});
            }
        }
    }

    stats.FullyReachable = (stats.TotalWalkable > 0 && stats.ReachableWalkable == stats.TotalWalkable);
    if (dungeon.Grid.InBounds(dungeon.EndPoint.X, dungeon.EndPoint.Y))
        stats.EndReachable = visited.At(dungeon.EndPoint.X, dungeon.EndPoint.Y) != 0u;
    return stats;
}

std::string FormatDungeonAscii(const DungeonResult& dungeon)
{
    std::string text;
    const int w = dungeon.Grid.GetWidth();
    const int h = dungeon.Grid.GetHeight();
    if (w <= 0 || h <= 0)
        return text;

    // Downsample if larger than 40x20 so the editor preview stays compact.
    const int stepX = std::max(1, (w + 39) / 40);
    const int stepY = std::max(1, (h + 19) / 20);
    for (int y = h - 1; y >= 0; y -= stepY)
    {
        for (int x = 0; x < w; x += stepX)
        {
            const DungeonCell cell = dungeon.Grid.At(x, y);
            switch (cell)
            {
            case DungeonCell::Wall:
                text.push_back('#');
                break;
            case DungeonCell::Floor:
                text.push_back('.');
                break;
            case DungeonCell::Corridor:
                text.push_back(',');
                break;
            case DungeonCell::Door:
                text.push_back('+');
                break;
            case DungeonCell::Start:
                text.push_back('S');
                break;
            case DungeonCell::End:
                text.push_back('E');
                break;
            }
        }
        text.push_back('\n');
    }
    return text;
}

} // namespace GameEngine::ProcgenDungeons
