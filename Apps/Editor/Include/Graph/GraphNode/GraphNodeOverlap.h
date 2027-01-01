#pragma once

#include "Graph/GraphModel.h"
#include "Graph/GraphNode/GraphNodeMetrics.h"
#include "Mathematics/Rect.h"
#include "Mathematics/Vector2.h"

#include <cmath>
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

inline bool RectsOverlapAny(const std::vector<Mathematics::Rect>& rects, size_t skipIndex,
                            const Mathematics::Rect& candidate)
{
    for (size_t i = 0; i < rects.size(); ++i)
    {
        if (i == skipIndex)
            continue;
        if (candidate.Overlaps(rects[i]))
            return true;
    }
    return false;
}

inline void FindNearestNonOverlappingRect(std::vector<Mathematics::Rect>& rects, size_t index,
                                          Mathematics::Vector2 desired,
                                          Mathematics::Vector2& out, bool requireMargin = false)
{
    const Mathematics::Vector2 base = SnapPosition(desired);
    out = base;
    const float w = rects[index].Width;
    const float h = rects[index].Height;
    const float placementMargin = GraphNodeMetrics::kGridSizeGraph;
    const float initialMargin = requireMargin ? placementMargin : 0.f;
    if (!RectsOverlapAny(rects, index, Mathematics::Rect{base.x, base.y, w, h}.Inflated(initialMargin)))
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
            const Mathematics::Rect candidate =
                Mathematics::Rect{p.x, p.y, w, h}.Inflated(placementMargin);
            if (RectsOverlapAny(rects, index, candidate))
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

} // namespace Detail

template <typename WidthFn, typename HeightFn>
void ResolveNodeOverlaps(Graph::Model& model, const std::vector<std::string>& nodeIds,
                         WidthFn getWidth, HeightFn getHeight)
{
    if (nodeIds.empty() || model.Nodes.empty())
        return;
    std::vector<Mathematics::Rect> rects;
    rects.reserve(model.Nodes.size());
    for (const Graph::Node& node : model.Nodes)
        rects.push_back(Mathematics::Rect{node.PositionX, node.PositionY, getWidth(node), getHeight(node)});

    for (const std::string& id : nodeIds)
    {
        for (size_t i = 0; i < model.Nodes.size(); ++i)
        {
            if (model.Nodes[i].Id != id)
                continue;
            Mathematics::Vector2 resolved(model.Nodes[i].PositionX, model.Nodes[i].PositionY);
            Detail::FindNearestNonOverlappingRect(rects, i, resolved, resolved);
            model.Nodes[i].PositionX = resolved.x;
            model.Nodes[i].PositionY = resolved.y;
            rects[i].X = resolved.x;
            rects[i].Y = resolved.y;
            break;
        }
    }
}

template <typename WidthFn, typename HeightFn>
void ResolveAllNodeOverlaps(Graph::Model& model, WidthFn getWidth, HeightFn getHeight)
{
    if (model.Nodes.empty())
        return;
    std::vector<Mathematics::Rect> rects;
    rects.reserve(model.Nodes.size());
    for (const Graph::Node& node : model.Nodes)
        rects.push_back(Mathematics::Rect{node.PositionX, node.PositionY, getWidth(node), getHeight(node)});

    for (size_t i = 0; i < model.Nodes.size(); ++i)
    {
        Mathematics::Vector2 resolved(model.Nodes[i].PositionX, model.Nodes[i].PositionY);
        Detail::FindNearestNonOverlappingRect(rects, i, resolved, resolved);
        model.Nodes[i].PositionX = resolved.x;
        model.Nodes[i].PositionY = resolved.y;
        rects[i].X = resolved.x;
        rects[i].Y = resolved.y;
    }
}

} // namespace GameEngine::GraphNodeOverlap
