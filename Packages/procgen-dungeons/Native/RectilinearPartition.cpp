#include "RectilinearPartition.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace GameEngine::ProcgenDungeons
{
namespace
{

struct HorizontalSegment
{
    int Y = 0;
    int X0 = 0;
    int X1 = 0;
};

struct VerticalSegment
{
    int X = 0;
    int Y0 = 0;
    int Y1 = 0;
};

std::int64_t SignedPolygonArea2(const std::vector<IntPoint>& pts)
{
    std::int64_t area2 = 0;
    const std::size_t n = pts.size();
    for (std::size_t i = 0; i < n; ++i)
    {
        const IntPoint& a = pts[i];
        const IntPoint& b = pts[(i + 1) % n];
        area2 += static_cast<std::int64_t>(a.X) * static_cast<std::int64_t>(b.Y) -
                 static_cast<std::int64_t>(b.X) * static_cast<std::int64_t>(a.Y);
    }
    return area2;
}

bool NormalizePolygon(const std::vector<IntPoint>& input, std::vector<IntPoint>& out)
{
    out.clear();
    for (const IntPoint& p : input)
    {
        if (out.empty() || !(out.back() == p))
            out.push_back(p);
    }
    while (out.size() >= 2 && out.front() == out.back())
        out.pop_back();

    bool removed = true;
    while (removed && out.size() >= 3)
    {
        removed = false;
        std::vector<IntPoint> next;
        next.reserve(out.size());
        const std::size_t n = out.size();
        for (std::size_t i = 0; i < n; ++i)
        {
            const IntPoint& prev = out[(i + n - 1) % n];
            const IntPoint& curr = out[i];
            const IntPoint& succ = out[(i + 1) % n];
            const bool collinearX = (prev.X == curr.X && curr.X == succ.X);
            const bool collinearY = (prev.Y == curr.Y && curr.Y == succ.Y);
            if (collinearX || collinearY)
            {
                removed = true;
                continue;
            }
            next.push_back(curr);
        }
        out = std::move(next);
    }

    if (out.size() < 4)
        return false;

    const std::size_t n = out.size();
    for (std::size_t i = 0; i < n; ++i)
    {
        const IntPoint& a = out[i];
        const IntPoint& b = out[(i + 1) % n];
        if (a.X != b.X && a.Y != b.Y)
            return false;
    }

    const std::int64_t area2 = SignedPolygonArea2(out);
    if (area2 == 0)
        return false;
    if (area2 < 0)
        std::reverse(out.begin(), out.end());
    return true;
}

int CoordIndex(const std::vector<int>& coords, int value)
{
    const auto it = std::lower_bound(coords.begin(), coords.end(), value);
    return static_cast<int>(it - coords.begin());
}

bool TryAugmentKuhn(int hIdx,
                    const std::vector<std::vector<int>>& adj,
                    std::vector<int>& matchV,
                    std::vector<std::uint8_t>& visitedV)
{
    for (const int vIdx : adj[static_cast<std::size_t>(hIdx)])
    {
        if (visitedV[static_cast<std::size_t>(vIdx)])
            continue;
        visitedV[static_cast<std::size_t>(vIdx)] = 1u;
        if (matchV[static_cast<std::size_t>(vIdx)] == -1 ||
            TryAugmentKuhn(matchV[static_cast<std::size_t>(vIdx)], adj, matchV, visitedV))
        {
            matchV[static_cast<std::size_t>(vIdx)] = hIdx;
            return true;
        }
    }
    return false;
}

bool CellInside(const Grid2D<std::uint8_t>& inside, int ix, int iy)
{
    return inside.InBounds(ix, iy) && inside.At(ix, iy) != 0u;
}

bool IsEdgeBlocked(const Grid2D<std::uint8_t>& blocked, int x, int y)
{
    return !blocked.InBounds(x, y) || blocked.At(x, y) != 0u;
}

bool HasThreeCellReflexComponent(const Grid2D<std::uint8_t>& inside,
                                 const Grid2D<std::uint8_t>& blockedVert,
                                 const Grid2D<std::uint8_t>& blockedHoriz,
                                 int vx,
                                 int vy)
{
    // Incident elementary cells around grid vertex (vx, vy):
    //   0 = NE (vx, vy), 1 = NW (vx-1, vy), 2 = SW (vx-1, vy-1), 3 = SE (vx, vy-1)
    const bool present[4] = {
        CellInside(inside, vx, vy),
        CellInside(inside, vx - 1, vy),
        CellInside(inside, vx - 1, vy - 1),
        CellInside(inside, vx, vy - 1)
    };
    // Edges between adjacent quadrants:
    //   0-1 (North edge at (vx, vy))
    //   1-2 (West edge at (vx-1, vy))
    //   2-3 (South edge at (vx, vy-1))
    //   3-0 (East edge at (vx, vy))
    const bool openEdge[4] = {
        !IsEdgeBlocked(blockedVert, vx, vy),
        !IsEdgeBlocked(blockedHoriz, vx - 1, vy),
        !IsEdgeBlocked(blockedVert, vx, vy - 1),
        !IsEdgeBlocked(blockedHoriz, vx, vy)
    };

    bool visited[4] = {false, false, false, false};
    for (int start = 0; start < 4; ++start)
    {
        if (!present[start] || visited[start])
            continue;
        int count = 0;
        int stack[4] = {};
        int top = 0;
        stack[top++] = start;
        visited[start] = true;
        while (top > 0)
        {
            const int q = stack[--top];
            ++count;
            const int nextCW = (q + 1) % 4;
            if (present[nextCW] && !visited[nextCW] && openEdge[q])
            {
                visited[nextCW] = true;
                stack[top++] = nextCW;
            }
            const int prevCCW = (q + 3) % 4;
            if (present[prevCCW] && !visited[prevCCW] && openEdge[prevCCW])
            {
                visited[prevCCW] = true;
                stack[top++] = prevCCW;
            }
        }
        if (count >= 3)
            return true;
    }
    return false;
}

void CastSingleInteriorCut(const Grid2D<std::uint8_t>& inside,
                           Grid2D<std::uint8_t>& blockedVert,
                           Grid2D<std::uint8_t>& blockedHoriz,
                           int vx,
                           int vy)
{
    const int cellW = inside.GetWidth();
    const int cellH = inside.GetHeight();

    // Try shooting East (+X): splits (vx, vy-1) from (vx, vy) along horizontal line vy.
    if (CellInside(inside, vx, vy) && CellInside(inside, vx, vy - 1) &&
        !IsEdgeBlocked(blockedHoriz, vx, vy))
    {
        for (int ix = vx; ix < cellW; ++ix)
        {
            if (!CellInside(inside, ix, vy) || !CellInside(inside, ix, vy - 1))
                break;
            blockedHoriz.At(ix, vy) = 1u;
            const int nextVx = ix + 1;
            if (IsEdgeBlocked(blockedVert, nextVx, vy) ||
                IsEdgeBlocked(blockedVert, nextVx, vy - 1))
            {
                break;
            }
        }
        return;
    }

    // Try shooting West (-X): splits (vx-1, vy-1) from (vx-1, vy) along horizontal line vy.
    if (CellInside(inside, vx - 1, vy) && CellInside(inside, vx - 1, vy - 1) &&
        !IsEdgeBlocked(blockedHoriz, vx - 1, vy))
    {
        for (int ix = vx - 1; ix >= 0; --ix)
        {
            if (!CellInside(inside, ix, vy) || !CellInside(inside, ix, vy - 1))
                break;
            blockedHoriz.At(ix, vy) = 1u;
            if (IsEdgeBlocked(blockedVert, ix, vy) ||
                IsEdgeBlocked(blockedVert, ix, vy - 1))
            {
                break;
            }
        }
        return;
    }

    // Try shooting North (+Y): splits (vx-1, vy) from (vx, vy) along vertical line vx.
    if (CellInside(inside, vx, vy) && CellInside(inside, vx - 1, vy) &&
        !IsEdgeBlocked(blockedVert, vx, vy))
    {
        for (int iy = vy; iy < cellH; ++iy)
        {
            if (!CellInside(inside, vx, iy) || !CellInside(inside, vx - 1, iy))
                break;
            blockedVert.At(vx, iy) = 1u;
            const int nextVy = iy + 1;
            if (IsEdgeBlocked(blockedHoriz, vx, nextVy) ||
                IsEdgeBlocked(blockedHoriz, vx - 1, nextVy))
            {
                break;
            }
        }
        return;
    }

    // Try shooting South (-Y): splits (vx-1, vy-1) from (vx, vy-1) along vertical line vx.
    if (CellInside(inside, vx, vy - 1) && CellInside(inside, vx - 1, vy - 1) &&
        !IsEdgeBlocked(blockedVert, vx, vy - 1))
    {
        for (int iy = vy - 1; iy >= 0; --iy)
        {
            if (!CellInside(inside, vx, iy) || !CellInside(inside, vx - 1, iy))
                break;
            blockedVert.At(vx, iy) = 1u;
            if (IsEdgeBlocked(blockedHoriz, vx, iy) ||
                IsEdgeBlocked(blockedHoriz, vx - 1, iy))
            {
                break;
            }
        }
        return;
    }
}

} // namespace

RectilinearPartitionResult PartitionRectilinearPolygon(const std::vector<IntPoint>& vertices)
{
    RectilinearPartitionResult result;
    std::vector<IntPoint> poly;
    if (!NormalizePolygon(vertices, poly))
        return result;

    result.PolygonArea = SignedPolygonArea2(poly) / 2;

    std::vector<int> xs;
    std::vector<int> ys;
    xs.reserve(poly.size());
    ys.reserve(poly.size());
    for (const IntPoint& p : poly)
    {
        xs.push_back(p.X);
        ys.push_back(p.Y);
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());

    const int nx = static_cast<int>(xs.size());
    const int ny = static_cast<int>(ys.size());
    const int cellW = nx - 1;
    const int cellH = ny - 1;
    if (cellW <= 0 || cellH <= 0)
        return result;

    std::vector<HorizontalSegment> hBounds;
    std::vector<VerticalSegment> vBounds;
    const std::size_t n = poly.size();
    for (std::size_t i = 0; i < n; ++i)
    {
        const IntPoint& a = poly[i];
        const IntPoint& b = poly[(i + 1) % n];
        if (a.Y == b.Y)
            hBounds.push_back({a.Y, std::min(a.X, b.X), std::max(a.X, b.X)});
        else
            vBounds.push_back({a.X, std::min(a.Y, b.Y), std::max(a.Y, b.Y)});
    }

    // Exact integer even-odd test for every compressed elementary cell.
    Grid2D<std::uint8_t> inside(cellW, cellH, 0u);
    for (int iy = 0; iy < cellH; ++iy)
    {
        const std::int64_t yMid2 = static_cast<std::int64_t>(ys[static_cast<std::size_t>(iy)]) +
                                   static_cast<std::int64_t>(ys[static_cast<std::size_t>(iy + 1)]);
        for (int ix = 0; ix < cellW; ++ix)
        {
            const std::int64_t xMid2 = static_cast<std::int64_t>(xs[static_cast<std::size_t>(ix)]) +
                                       static_cast<std::int64_t>(xs[static_cast<std::size_t>(ix + 1)]);
            int crossings = 0;
            for (const VerticalSegment& seg : vBounds)
            {
                const std::int64_t sx2 = static_cast<std::int64_t>(seg.X) * 2;
                const std::int64_t sy02 = static_cast<std::int64_t>(seg.Y0) * 2;
                const std::int64_t sy12 = static_cast<std::int64_t>(seg.Y1) * 2;
                if (sx2 > xMid2 && yMid2 > sy02 && yMid2 < sy12)
                    ++crossings;
            }
            inside.At(ix, iy) = ((crossings % 2) == 1) ? 1u : 0u;
        }
    }

    // Initialize blocked grid edges along polygon boundaries.
    // blockedVert(vx, iy) separates cell (vx-1, iy) and (vx, iy).
    // blockedHoriz(ix, vy) separates cell (ix, vy-1) and (ix, vy).
    Grid2D<std::uint8_t> blockedVert(nx, cellH, 0u);
    Grid2D<std::uint8_t> blockedHoriz(cellW, ny, 0u);
    for (const VerticalSegment& seg : vBounds)
    {
        const int vx = CoordIndex(xs, seg.X);
        const int iy0 = CoordIndex(ys, seg.Y0);
        const int iy1 = CoordIndex(ys, seg.Y1);
        for (int iy = iy0; iy < iy1; ++iy)
            blockedVert.At(vx, iy) = 1u;
    }
    for (const HorizontalSegment& seg : hBounds)
    {
        const int vy = CoordIndex(ys, seg.Y);
        const int ix0 = CoordIndex(xs, seg.X0);
        const int ix1 = CoordIndex(xs, seg.X1);
        for (int ix = ix0; ix < ix1; ++ix)
            blockedHoriz.At(ix, vy) = 1u;
    }

    // Identify concave (reflex) vertices in CCW winding.
    std::vector<IntPoint> concave;
    for (std::size_t i = 0; i < n; ++i)
    {
        const IntPoint& prev = poly[(i + n - 1) % n];
        const IntPoint& curr = poly[i];
        const IntPoint& succ = poly[(i + 1) % n];
        const std::int64_t dx1 = curr.X - prev.X;
        const std::int64_t dy1 = curr.Y - prev.Y;
        const std::int64_t dx2 = succ.X - curr.X;
        const std::int64_t dy2 = succ.Y - curr.Y;
        const std::int64_t cross = dx1 * dy2 - dy1 * dx2;
        if (cross < 0)
            concave.push_back(curr);
    }
    result.ConcaveVertexCount = static_cast<int>(concave.size());

    // Build all strictly interior horizontal and vertical good chords connecting two concave vertices.
    std::vector<HorizontalSegment> hChords;
    std::vector<VerticalSegment> vChords;

    for (std::size_t i = 0; i < concave.size(); ++i)
    {
        for (std::size_t j = i + 1; j < concave.size(); ++j)
        {
            const IntPoint& a = concave[i];
            const IntPoint& b = concave[j];

            if (a.Y == b.Y)
            {
                const int x0 = std::min(a.X, b.X);
                const int x1 = std::max(a.X, b.X);
                const int vy = CoordIndex(ys, a.Y);
                const int ix0 = CoordIndex(xs, x0);
                const int ix1 = CoordIndex(xs, x1);

                bool strictlyInterior = true;
                for (int ix = ix0; ix < ix1; ++ix)
                {
                    if (!CellInside(inside, ix, vy) || !CellInside(inside, ix, vy - 1) ||
                        blockedHoriz.At(ix, vy))
                    {
                        strictlyInterior = false;
                        break;
                    }
                }
                if (!strictlyInterior)
                    continue;

                // Ensure no third concave vertex lies strictly between a and b.
                bool hasIntermediate = false;
                for (std::size_t k = 0; k < concave.size(); ++k)
                {
                    if (k == i || k == j)
                        continue;
                    if (concave[k].Y == a.Y && concave[k].X > x0 && concave[k].X < x1)
                    {
                        hasIntermediate = true;
                        break;
                    }
                }
                if (!hasIntermediate)
                    hChords.push_back({a.Y, x0, x1});
            }
            else if (a.X == b.X)
            {
                const int y0 = std::min(a.Y, b.Y);
                const int y1 = std::max(a.Y, b.Y);
                const int vx = CoordIndex(xs, a.X);
                const int iy0 = CoordIndex(ys, y0);
                const int iy1 = CoordIndex(ys, y1);

                bool strictlyInterior = true;
                for (int iy = iy0; iy < iy1; ++iy)
                {
                    if (!CellInside(inside, vx, iy) || !CellInside(inside, vx - 1, iy) ||
                        blockedVert.At(vx, iy))
                    {
                        strictlyInterior = false;
                        break;
                    }
                }
                if (!strictlyInterior)
                    continue;

                bool hasIntermediate = false;
                for (std::size_t k = 0; k < concave.size(); ++k)
                {
                    if (k == i || k == j)
                        continue;
                    if (concave[k].X == a.X && concave[k].Y > y0 && concave[k].Y < y1)
                    {
                        hasIntermediate = true;
                        break;
                    }
                }
                if (!hasIntermediate)
                    vChords.push_back({a.X, y0, y1});
            }
        }
    }

    const int hCount = static_cast<int>(hChords.size());
    const int vCount = static_cast<int>(vChords.size());
    result.GoodChordCount = hCount + vCount;

    // Bipartite conflict graph: horizontal chord h intersects vertical chord v (including endpoints).
    std::vector<std::vector<int>> adj(static_cast<std::size_t>(hCount));
    for (int hi = 0; hi < hCount; ++hi)
    {
        const HorizontalSegment& h = hChords[static_cast<std::size_t>(hi)];
        for (int vi = 0; vi < vCount; ++vi)
        {
            const VerticalSegment& v = vChords[static_cast<std::size_t>(vi)];
            if (v.X >= h.X0 && v.X <= h.X1 && h.Y >= v.Y0 && h.Y <= v.Y1)
                adj[static_cast<std::size_t>(hi)].push_back(vi);
        }
    }

    // Maximum matching via Kuhn's algorithm.
    std::vector<int> matchV(static_cast<std::size_t>(vCount), -1);
    std::vector<std::uint8_t> visitedV(static_cast<std::size_t>(vCount), 0u);
    for (int hi = 0; hi < hCount; ++hi)
    {
        std::fill(visitedV.begin(), visitedV.end(), 0u);
        TryAugmentKuhn(hi, adj, matchV, visitedV);
    }

    // Konig's theorem: derive minimum vertex cover and complement maximum independent set.
    std::vector<int> matchH(static_cast<std::size_t>(hCount), -1);
    for (int vi = 0; vi < vCount; ++vi)
    {
        if (matchV[static_cast<std::size_t>(vi)] != -1)
            matchH[static_cast<std::size_t>(matchV[static_cast<std::size_t>(vi)])] = vi;
    }

    std::vector<std::uint8_t> altH(static_cast<std::size_t>(hCount), 0u);
    std::vector<std::uint8_t> altV(static_cast<std::size_t>(vCount), 0u);
    std::deque<int> queue;
    for (int hi = 0; hi < hCount; ++hi)
    {
        if (matchH[static_cast<std::size_t>(hi)] == -1)
        {
            altH[static_cast<std::size_t>(hi)] = 1u;
            queue.push_back(hi);
        }
    }
    while (!queue.empty())
    {
        const int hi = queue.front();
        queue.pop_front();
        for (const int vi : adj[static_cast<std::size_t>(hi)])
        {
            if (matchH[static_cast<std::size_t>(hi)] == vi)
                continue;
            if (!altV[static_cast<std::size_t>(vi)])
            {
                altV[static_cast<std::size_t>(vi)] = 1u;
                const int pairedH = matchV[static_cast<std::size_t>(vi)];
                if (pairedH != -1 && !altH[static_cast<std::size_t>(pairedH)])
                {
                    altH[static_cast<std::size_t>(pairedH)] = 1u;
                    queue.push_back(pairedH);
                }
            }
        }
    }

    // Maximum independent set I = (H in altH) U (V not in altV).
    int misCount = 0;
    for (int hi = 0; hi < hCount; ++hi)
    {
        if (!altH[static_cast<std::size_t>(hi)])
            continue;
        ++misCount;
        const HorizontalSegment& h = hChords[static_cast<std::size_t>(hi)];
        const int vy = CoordIndex(ys, h.Y);
        const int ix0 = CoordIndex(xs, h.X0);
        const int ix1 = CoordIndex(xs, h.X1);
        for (int ix = ix0; ix < ix1; ++ix)
            blockedHoriz.At(ix, vy) = 1u;
    }
    for (int vi = 0; vi < vCount; ++vi)
    {
        if (altV[static_cast<std::size_t>(vi)])
            continue;
        ++misCount;
        const VerticalSegment& v = vChords[static_cast<std::size_t>(vi)];
        const int vx = CoordIndex(xs, v.X);
        const int iy0 = CoordIndex(ys, v.Y0);
        const int iy1 = CoordIndex(ys, v.Y1);
        for (int iy = iy0; iy < iy1; ++iy)
            blockedVert.At(vx, iy) = 1u;
    }

    result.MaxIndependentSetSize = misCount;
    result.TheoreticalMinimumCount = result.ConcaveVertexCount - result.MaxIndependentSetSize + 1;

    // Resolve every remaining reflex vertex by casting a single interior cut ray
    // stopping at the polygon boundary or an existing cut segment.
    for (const IntPoint& p : concave)
    {
        const int vx = CoordIndex(xs, p.X);
        const int vy = CoordIndex(ys, p.Y);
        if (HasThreeCellReflexComponent(inside, blockedVert, blockedHoriz, vx, vy))
            CastSingleInteriorCut(inside, blockedVert, blockedHoriz, vx, vy);
    }

    // Flood-fill connected components of inside cells across unblocked edges.
    Grid2D<std::uint8_t> visitedCell(cellW, cellH, 0u);
    std::deque<IntPoint> cellQueue;
    std::int64_t totalArea = 0;

    for (int iy = 0; iy < cellH; ++iy)
    {
        for (int ix = 0; ix < cellW; ++ix)
        {
            if (!CellInside(inside, ix, iy) || visitedCell.At(ix, iy))
                continue;

            int minIx = ix;
            int maxIx = ix + 1;
            int minIy = iy;
            int maxIy = iy + 1;
            int compCells = 0;

            visitedCell.At(ix, iy) = 1u;
            cellQueue.push_back({ix, iy});

            while (!cellQueue.empty())
            {
                const IntPoint cur = cellQueue.front();
                cellQueue.pop_front();
                ++compCells;
                minIx = std::min(minIx, cur.X);
                maxIx = std::max(maxIx, cur.X + 1);
                minIy = std::min(minIy, cur.Y);
                maxIy = std::max(maxIy, cur.Y + 1);

                // East
                if (cur.X + 1 < cellW && CellInside(inside, cur.X + 1, cur.Y) &&
                    !blockedVert.At(cur.X + 1, cur.Y) && !visitedCell.At(cur.X + 1, cur.Y))
                {
                    visitedCell.At(cur.X + 1, cur.Y) = 1u;
                    cellQueue.push_back({cur.X + 1, cur.Y});
                }
                // West
                if (cur.X - 1 >= 0 && CellInside(inside, cur.X - 1, cur.Y) &&
                    !blockedVert.At(cur.X, cur.Y) && !visitedCell.At(cur.X - 1, cur.Y))
                {
                    visitedCell.At(cur.X - 1, cur.Y) = 1u;
                    cellQueue.push_back({cur.X - 1, cur.Y});
                }
                // North
                if (cur.Y + 1 < cellH && CellInside(inside, cur.X, cur.Y + 1) &&
                    !blockedHoriz.At(cur.X, cur.Y + 1) && !visitedCell.At(cur.X, cur.Y + 1))
                {
                    visitedCell.At(cur.X, cur.Y + 1) = 1u;
                    cellQueue.push_back({cur.X, cur.Y + 1});
                }
                // South
                if (cur.Y - 1 >= 0 && CellInside(inside, cur.X, cur.Y - 1) &&
                    !blockedHoriz.At(cur.X, cur.Y) && !visitedCell.At(cur.X, cur.Y - 1))
                {
                    visitedCell.At(cur.X, cur.Y - 1) = 1u;
                    cellQueue.push_back({cur.X, cur.Y - 1});
                }
            }

            const int expectedCells = (maxIx - minIx) * (maxIy - minIy);
            if (compCells != expectedCells)
                return result; // Component was not strictly rectangular.

            const IntRect rect{
                xs[static_cast<std::size_t>(minIx)],
                ys[static_cast<std::size_t>(minIy)],
                xs[static_cast<std::size_t>(maxIx)],
                ys[static_cast<std::size_t>(maxIy)]
            };
            totalArea += rect.Area();
            result.Rectangles.push_back(rect);
        }
    }

    result.PartitionedArea = totalArea;
    result.Valid = ValidateRectilinearPartition(result);
    return result;
}

bool ValidateRectilinearPartition(const RectilinearPartitionResult& result)
{
    if (result.PolygonArea <= 0 || result.Rectangles.empty())
        return false;

    std::int64_t areaSum = 0;
    for (std::size_t i = 0; i < result.Rectangles.size(); ++i)
    {
        const IntRect& a = result.Rectangles[i];
        if (!a.IsValid())
            return false;
        areaSum += a.Area();
        for (std::size_t j = i + 1; j < result.Rectangles.size(); ++j)
        {
            if (a.Intersects(result.Rectangles[j]))
                return false;
        }
    }

    return areaSum == result.PolygonArea && result.PartitionedArea == result.PolygonArea;
}

std::vector<IntPoint> BuildSampleRectilinearPolygon()
{
    // Stepped U-shaped room footprint (CCW):
    // 12x8 outer box minus central notch [4, 8] x [4, 8] and corner step [10, 12] x [6, 8].
    return {
        {0, 0},
        {12, 0},
        {12, 6},
        {10, 6},
        {10, 8},
        {8, 8},
        {8, 4},
        {4, 4},
        {4, 8},
        {0, 8}
    };
}

} // namespace GameEngine::ProcgenDungeons
