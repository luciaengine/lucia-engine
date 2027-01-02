#pragma once

#include "Graph/GraphModel.h"
#include "Graph/GraphNode/GraphNodeMetrics.h"
#include "Mathematics/Rect.h"
#include "Mathematics/Vector2.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <unordered_set>
#include <vector>

namespace GameEngine::GraphNodeOverlap {

inline float SnapCoordinate(float value)
{
    return std::round(value / GraphNodeMetrics::kGridSizeGraph) * GraphNodeMetrics::kGridSizeGraph;
}

inline Mathematics::Vector2 SnapPosition(Mathematics::Vector2 p)
{
    return Mathematics::Vector2(SnapCoordinate(p.x), SnapCoordinate(p.y));
}

/** True when `node` at `position` comes within `margin` of another node's rect.
    Margin 0 asks the plain question — do these two rects actually intersect —
    and that is what decides whether an authored position needs correcting at
    all. A positive margin is for choosing where to PUT a node that has to move,
    so it lands with air around it. Answering the first question with the second
    margin is what turns a tidy column into a scattered graph: rows laid out one
    grid apart read as colliding, and every load shuffles them. */
template <typename WidthFn, typename HeightFn>
bool WouldOverlapAny(const Graph::Model& model, const Graph::Node& node,
                     Mathematics::Vector2 position,
                     const std::unordered_set<std::string>& ignoreNodeIds, WidthFn getWidth,
                     HeightFn getHeight, float margin = 0.f)
{
    const Mathematics::Rect candidate =
        Mathematics::Rect{position.x, position.y, getWidth(node), getHeight(node)}.Inflated(margin);
    for (const Graph::Node& other : model.Nodes)
    {
        if (other.Id == node.Id || ignoreNodeIds.count(other.Id) != 0)
            continue;
        const Mathematics::Rect otherRect{other.PositionX, other.PositionY, getWidth(other),
                                          getHeight(other)};
        if (candidate.Overlaps(otherRect))
            return true;
    }
    return false;
}

template <typename WidthFn, typename HeightFn>
void FindNearestNonOverlappingPosition(const Graph::Model& model, const Graph::Node& node,
                                       Mathematics::Vector2 desired,
                                       const std::unordered_set<std::string>& ignoreNodeIds,
                                       Mathematics::Vector2& out, WidthFn getWidth,
                                       HeightFn getHeight, bool requireMargin = false)
{
    const Mathematics::Vector2 base = SnapPosition(desired);
    out = base;
    const float placementMargin = GraphNodeMetrics::kGridSizeGraph;
    /* Leave an authored position alone unless it truly intersects something.
       Newly created nodes pass requireMargin so they keep a clean grid gap. */
    if (!WouldOverlapAny(model, node, base, ignoreNodeIds, getWidth, getHeight,
                         requireMargin ? placementMargin : 0.f))
        return;

    constexpr int kMaxRings = 96;
    for (int ring = 1; ring <= kMaxRings; ++ring)
    {
        bool found = false;
        Mathematics::Vector2 best = base;
        float bestDistSq = std::numeric_limits<float>::max();

        auto consider = [&](int gx, int gy) {
            const Mathematics::Vector2 p(
                base.x + static_cast<float>(gx) * GraphNodeMetrics::kGridSizeGraph,
                base.y + static_cast<float>(gy) * GraphNodeMetrics::kGridSizeGraph);
            /* Where it LANDS keeps its air. */
            if (WouldOverlapAny(model, node, p, ignoreNodeIds, getWidth, getHeight,
                                placementMargin))
                return;
            const Mathematics::Vector2 d = p - base;
            const float distSq = Mathematics::Vector2::Dot(d, d);
            if (distSq < bestDistSq)
            {
                bestDistSq = distSq;
                best = p;
                found = true;
            }
        };

        for (int dx = -ring; dx <= ring; ++dx)
        {
            consider(dx, -ring);
            consider(dx, ring);
        }
        for (int dy = -ring + 1; dy <= ring - 1; ++dy)
        {
            consider(-ring, dy);
            consider(ring, dy);
        }

        if (found)
        {
            out = best;
            return;
        }
    }
}

namespace Detail {

struct SpatialRectIndex
{
    std::vector<Mathematics::Rect> Rects;
    std::vector<size_t> Order;
    std::vector<float> PrefixMaxRight;
    std::vector<uint8_t> IsMoved;
    std::vector<size_t> MovedList;
    std::vector<uint8_t> Blocked;
    std::vector<Mathematics::Rect> Nearby;

    static constexpr size_t kRebuildThreshold = 256;
    static constexpr int kMaxRings = 96;
    static constexpr int kGridSide = kMaxRings * 2 + 1;

    explicit SpatialRectIndex(size_t count)
    {
        Rects.reserve(count);
        Order.reserve(count);
        PrefixMaxRight.reserve(count);
        IsMoved.assign(count, 0u);
        Blocked.resize(static_cast<size_t>(kGridSide) * static_cast<size_t>(kGridSide), 0u);
    }

    void Rebuild()
    {
        const size_t n = Rects.size();
        Order.resize(n);
        for (size_t i = 0; i < n; ++i)
            Order[i] = i;
        std::sort(Order.begin(), Order.end(), [this](size_t a, size_t b) {
            return Rects[a].X < Rects[b].X;
        });
        PrefixMaxRight.resize(n);
        float maxRight = -std::numeric_limits<float>::infinity();
        for (size_t pos = 0; pos < n; ++pos)
        {
            const float right = Rects[Order[pos]].Right();
            if (right > maxRight)
                maxRight = right;
            PrefixMaxRight[pos] = maxRight;
        }
        std::fill(IsMoved.begin(), IsMoved.end(), 0u);
        MovedList.clear();
    }

    void MarkMoved(size_t index, float x, float y)
    {
        if (Rects[index].X == x && Rects[index].Y == y)
            return;
        Rects[index].X = x;
        Rects[index].Y = y;
        if (!IsMoved[index])
        {
            IsMoved[index] = 1u;
            MovedList.push_back(index);
            if (MovedList.size() >= kRebuildThreshold)
                Rebuild();
        }
    }

    template <typename Fn>
    void ForEachCandidate(const Mathematics::Rect& query, size_t skipIndex, Fn&& fn) const
    {
        const float queryRight = query.Right();
        const float queryX = query.X;
        const auto endIt = std::lower_bound(
            Order.begin(), Order.end(), queryRight,
            [this](size_t idx, float rhs) { return Rects[idx].X < rhs; });
        size_t pos = static_cast<size_t>(endIt - Order.begin());
        while (pos > 0)
        {
            --pos;
            if (PrefixMaxRight[pos] <= queryX)
                break;
            const size_t idx = Order[pos];
            if (idx == skipIndex || IsMoved[idx])
                continue;
            fn(Rects[idx]);
        }
        for (size_t idx : MovedList)
        {
            if (idx != skipIndex)
                fn(Rects[idx]);
        }
    }

    bool OverlapsAny(const Mathematics::Rect& candidate, size_t skipIndex) const
    {
        bool hit = false;
        ForEachCandidate(candidate, skipIndex, [&](const Mathematics::Rect& r) {
            if (!hit && candidate.Overlaps(r))
                hit = true;
        });
        return hit;
    }

    void FindNearest(size_t index, Mathematics::Vector2 desired,
                     Mathematics::Vector2& out, bool requireMargin = false,
                     bool snapToGrid = true)
    {
        const Mathematics::Vector2 base = snapToGrid ? SnapPosition(desired) : desired;
        out = base;
        const float w = Rects[index].Width;
        const float h = Rects[index].Height;
        const float placementMargin = GraphNodeMetrics::kGridSizeGraph;
        const float initialMargin = requireMargin ? placementMargin : 0.f;
        if (!OverlapsAny(Mathematics::Rect{base.x, base.y, w, h}.Inflated(initialMargin), index))
            return;

        const float g = GraphNodeMetrics::kGridSizeGraph;
        const float reach = static_cast<float>(kMaxRings) * g;
        const Mathematics::Rect searchBox =
            Mathematics::Rect{base.x - reach, base.y - reach, w + 2.f * reach, h + 2.f * reach}
                .Inflated(placementMargin);
        Nearby.clear();
        ForEachCandidate(searchBox, index, [&](const Mathematics::Rect& r) {
            if (searchBox.Overlaps(r))
                Nearby.push_back(r);
        });

        std::fill(Blocked.begin(), Blocked.end(), 0u);
        const double invG = 1.0 / static_cast<double>(g);
        const double bx = base.x;
        const double by = base.y;
        const double m = placementMargin;
        const double dw = w;
        const double dh = h;
        for (const Mathematics::Rect& r : Nearby)
        {
            const int gxLo = std::max(-kMaxRings,
                static_cast<int>(std::floor((static_cast<double>(r.X) - bx - dw - m) * invG + 1e-2)) + 1);
            const int gxHi = std::min(kMaxRings,
                static_cast<int>(std::ceil((static_cast<double>(r.Right()) - bx + m) * invG - 1e-2)) - 1);
            const int gyLo = std::max(-kMaxRings,
                static_cast<int>(std::floor((static_cast<double>(r.Y) - by - dh - m) * invG + 1e-2)) + 1);
            const int gyHi = std::min(kMaxRings,
                static_cast<int>(std::ceil((static_cast<double>(r.Bottom()) - by + m) * invG - 1e-2)) - 1);
            for (int gy = gyLo; gy <= gyHi; ++gy)
            {
                const size_t row = static_cast<size_t>(gy + kMaxRings) * static_cast<size_t>(kGridSide);
                for (int gx = gxLo; gx <= gxHi; ++gx)
                    Blocked[row + static_cast<size_t>(gx + kMaxRings)] = 1u;
            }
        }

        for (int ring = 1; ring <= kMaxRings; ++ring)
        {
            bool found = false;
            Mathematics::Vector2 best = base;
            float bestDistSq = std::numeric_limits<float>::max();

            auto consider = [&](int gx, int gy) {
                if (Blocked[static_cast<size_t>(gy + kMaxRings) * static_cast<size_t>(kGridSide) +
                            static_cast<size_t>(gx + kMaxRings)])
                    return;
                const Mathematics::Vector2 p(
                    base.x + static_cast<float>(gx) * g,
                    base.y + static_cast<float>(gy) * g);
                const Mathematics::Rect candidate =
                    Mathematics::Rect{p.x, p.y, w, h}.Inflated(placementMargin);
                for (const Mathematics::Rect& r : Nearby)
                {
                    if (candidate.Overlaps(r))
                        return;
                }
                const Mathematics::Vector2 d = p - base;
                const float distSq = Mathematics::Vector2::Dot(d, d);
                if (distSq < bestDistSq)
                {
                    bestDistSq = distSq;
                    best = p;
                    found = true;
                }
            };

            for (int dx = -ring; dx <= ring; ++dx)
            {
                consider(dx, -ring);
                consider(dx, ring);
            }
            for (int dy = -ring + 1; dy <= ring - 1; ++dy)
            {
                consider(-ring, dy);
                consider(ring, dy);
            }

            if (found)
            {
                out = best;
                return;
            }
        }
    }
};

} // namespace Detail

template <typename WidthFn, typename HeightFn>
void ResolveNodeOverlaps(Graph::Model& model, const std::vector<std::string>& nodeIds,
                         WidthFn getWidth, HeightFn getHeight, bool snapToGrid = true)
{
    if (nodeIds.empty() || model.Nodes.empty())
        return;
    Detail::SpatialRectIndex index(model.Nodes.size());
    for (const Graph::Node& node : model.Nodes)
        index.Rects.push_back(Mathematics::Rect{node.PositionX, node.PositionY, getWidth(node), getHeight(node)});
    index.Rebuild();

    for (const std::string& id : nodeIds)
    {
        for (size_t i = 0; i < model.Nodes.size(); ++i)
        {
            if (model.Nodes[i].Id != id)
                continue;
            Mathematics::Vector2 resolved(model.Nodes[i].PositionX, model.Nodes[i].PositionY);
            index.FindNearest(i, resolved, resolved, false, snapToGrid);
            model.Nodes[i].PositionX = resolved.x;
            model.Nodes[i].PositionY = resolved.y;
            index.MarkMoved(i, resolved.x, resolved.y);
            break;
        }
    }
}

template <typename WidthFn, typename HeightFn>
void ResolveAllNodeOverlaps(Graph::Model& model, WidthFn getWidth, HeightFn getHeight)
{
    if (model.Nodes.empty())
        return;
    Detail::SpatialRectIndex index(model.Nodes.size());
    for (const Graph::Node& node : model.Nodes)
        index.Rects.push_back(Mathematics::Rect{node.PositionX, node.PositionY, getWidth(node), getHeight(node)});
    index.Rebuild();

    for (size_t i = 0; i < model.Nodes.size(); ++i)
    {
        Mathematics::Vector2 resolved(model.Nodes[i].PositionX, model.Nodes[i].PositionY);
        index.FindNearest(i, resolved, resolved);
        model.Nodes[i].PositionX = resolved.x;
        model.Nodes[i].PositionY = resolved.y;
        index.MarkMoved(i, resolved.x, resolved.y);
    }
}

} // namespace GameEngine::GraphNodeOverlap
