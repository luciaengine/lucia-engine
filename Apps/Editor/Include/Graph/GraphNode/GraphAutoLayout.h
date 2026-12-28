#pragma once

#include "Graph/GraphModel.h"
#include "Graph/GraphNode/GraphNodeMetrics.h"
#include "Graph/GraphNode/GraphNodeOverlap.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <queue>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace GameEngine::GraphAutoLayout {

struct Options
{
    float HorizontalGap = 80.0f;
    float VerticalGap = 40.0f;
    float ComponentGap = 80.0f;
    float GridSize = GraphNodeMetrics::kGridSizeGraph;
    size_t MaxLinearRowNodes = 4;
    float RowWrapGap = 120.0f;
};

namespace Detail
{

struct DirectedEdge
{
    size_t From = 0;
    size_t To = 0;
    int FromPortOrder = 0;
    int ToPortOrder = 0;
};

inline int PortOrder(const Graph::Node& node, const std::string& portId, Graph::PortDirection dir)
{
    int ord = 0;
    for (const Graph::Port& port : node.Ports)
    {
        if (port.Direction != dir)
            continue;
        if (port.Id == portId)
            return ord;
        ++ord;
    }
    return ord;
}

inline float SnapValue(float value, float gridSize)
{
    if (gridSize <= 0.0f)
        return value;
    if (std::abs(gridSize - GraphNodeMetrics::kGridSizeGraph) < 1e-4f)
        return GraphNodeOverlap::SnapCoordinate(value);
    return std::round(value / gridSize) * gridSize;
}

inline bool CompareInitialPos(const std::vector<Graph::Node>& nodes, size_t a, size_t b)
{
    if (nodes[a].PositionY != nodes[b].PositionY)
        return nodes[a].PositionY < nodes[b].PositionY;
    if (nodes[a].PositionX != nodes[b].PositionX)
        return nodes[a].PositionX < nodes[b].PositionX;
    return nodes[a].Id < nodes[b].Id;
}

inline bool CompareLeftTop(const std::vector<Graph::Node>& nodes, size_t a, size_t b)
{
    if (nodes[a].PositionX != nodes[b].PositionX)
        return nodes[a].PositionX < nodes[b].PositionX;
    if (nodes[a].PositionY != nodes[b].PositionY)
        return nodes[a].PositionY < nodes[b].PositionY;
    return nodes[a].Id < nodes[b].Id;
}

} // namespace Detail

/**
 * Computes clean left-to-right layered node positions aligned by index with `model.Nodes`.
 * Breaks cycles deterministically, orders nodes within ranks with port-weighted barycenter
 * sweeps, centers columns per weakly connected component, and snaps to the graph grid.
 */
template <typename NodeSizeFn>
std::vector<std::pair<float, float>> ComputePositions(const Graph::Model& model,
                                                      NodeSizeFn nodeSize,
                                                      const Options& options = {})
{
    const size_t n = model.Nodes.size();
    std::vector<std::pair<float, float>> out(n);
    if (n == 0)
        return out;

    std::unordered_map<std::string, size_t> indexById;
    indexById.reserve(n);
    std::vector<std::pair<float, float>> sizes(n);
    for (size_t i = 0; i < n; ++i)
    {
        indexById.emplace(model.Nodes[i].Id, i);
        const auto rawSize = nodeSize(model.Nodes[i]);
        if constexpr (requires { rawSize.x; rawSize.y; })
            sizes[i] = {rawSize.x, rawSize.y};
        else
            sizes[i] = rawSize;
    }

    std::vector<Detail::DirectedEdge> allEdges;
    allEdges.reserve(model.Links.size());
    std::vector<std::vector<size_t>> undirected(n);
    std::vector<std::vector<size_t>> adj(n);
    std::vector<int> rawInDeg(n, 0);

    for (const Graph::Edge& link : model.Links)
    {
        const auto srcIt = indexById.find(link.SourceNodeId);
        const auto dstIt = indexById.find(link.TargetNodeId);
        if (srcIt == indexById.end() || dstIt == indexById.end())
            continue;
        const size_t u = srcIt->second;
        const size_t v = dstIt->second;
        if (u == v)
            continue;

        const size_t edgeIdx = allEdges.size();
        Detail::DirectedEdge e{};
        e.From = u;
        e.To = v;
        e.FromPortOrder = Detail::PortOrder(model.Nodes[u], link.SourcePortId, Graph::PortDirection::Out);
        e.ToPortOrder = Detail::PortOrder(model.Nodes[v], link.TargetPortId, Graph::PortDirection::In);
        allEdges.push_back(e);

        adj[u].push_back(edgeIdx);
        ++rawInDeg[v];
        undirected[u].push_back(v);
        undirected[v].push_back(u);
    }

    // Partition into weakly connected components.
    std::vector<bool> visited(n, false);
    std::vector<std::vector<size_t>> components;
    for (size_t i = 0; i < n; ++i)
    {
        if (visited[i])
            continue;
        std::vector<size_t> comp;
        std::queue<size_t> q;
        visited[i] = true;
        q.push(i);
        while (!q.empty())
        {
            const size_t cur = q.front();
            q.pop();
            comp.push_back(cur);
            for (size_t nb : undirected[cur])
            {
                if (!visited[nb])
                {
                    visited[nb] = true;
                    q.push(nb);
                }
            }
        }
        components.push_back(std::move(comp));
    }

    auto compKey = [&](const std::vector<size_t>& comp) {
        float minY = std::numeric_limits<float>::max();
        float minX = std::numeric_limits<float>::max();
        std::string minId;
        for (size_t idx : comp)
        {
            const Graph::Node& node = model.Nodes[idx];
            if (node.PositionY < minY ||
                (node.PositionY == minY && node.PositionX < minX) ||
                (node.PositionY == minY && node.PositionX == minX && (minId.empty() || node.Id < minId)))
            {
                minY = node.PositionY;
                minX = node.PositionX;
                minId = node.Id;
            }
        }
        return std::tuple{minY, minX, minId};
    };
    std::sort(components.begin(), components.end(),
              [&](const std::vector<size_t>& a, const std::vector<size_t>& b) {
                  return compKey(a) < compKey(b);
              });

    const float grid = options.GridSize > 0.0f ? options.GridSize : GraphNodeMetrics::kGridSizeGraph;
    float componentTopY = 0.0f;

    std::vector<uint8_t> color(n, 0); // 0=unvisited, 1=visiting, 2=done
    std::vector<bool> isDagEdge(allEdges.size(), false);
    std::vector<int> rank(n, 0);
    std::vector<int> inDeg(n, 0);
    std::vector<std::vector<size_t>> dagOut(n);
    std::vector<std::vector<size_t>> dagIn(n);

    for (std::vector<size_t>& comp : components)
    {
        if (comp.size() == 1)
        {
            const size_t idx = comp[0];
            out[idx] = {0.0f, Detail::SnapValue(componentTopY, grid)};
            componentTopY = out[idx].second + sizes[idx].second + options.ComponentGap;
            continue;
        }

        // Order DFS seeds from zero-in-degree nodes first, then remaining nodes left-to-right.
        std::sort(comp.begin(), comp.end(),
                  [&](size_t a, size_t b) {
                      const bool za = rawInDeg[a] == 0;
                      const bool zb = rawInDeg[b] == 0;
                      if (za != zb)
                          return za;
                      return Detail::CompareLeftTop(model.Nodes, a, b);
                  });

        for (size_t idx : comp)
        {
            color[idx] = 0;
            rank[idx] = 0;
            inDeg[idx] = 0;
            dagOut[idx].clear();
            dagIn[idx].clear();
        }

        auto dfs = [&](auto&& self, size_t u) -> void {
            color[u] = 1;
            for (size_t edgeIdx : adj[u])
            {
                const size_t v = allEdges[edgeIdx].To;
                if (color[v] == 1)
                {
                    isDagEdge[edgeIdx] = false;
                    continue;
                }
                isDagEdge[edgeIdx] = true;
                dagOut[u].push_back(edgeIdx);
                dagIn[v].push_back(edgeIdx);
                ++inDeg[v];
                if (color[v] == 0)
                    self(self, v);
            }
            color[u] = 2;
        };
        for (size_t idx : comp)
        {
            if (color[idx] == 0)
                dfs(dfs, idx);
        }

        // Longest-path rank assignment via Kahn's topological sort over DAG edges.
        std::queue<size_t> ready;
        for (size_t idx : comp)
        {
            if (inDeg[idx] == 0)
                ready.push(idx);
        }
        int maxRank = 0;
        while (!ready.empty())
        {
            const size_t u = ready.front();
            ready.pop();
            maxRank = std::max(maxRank, rank[u]);
            for (size_t edgeIdx : dagOut[u])
            {
                const size_t v = allEdges[edgeIdx].To;
                rank[v] = std::max(rank[v], rank[u] + 1);
                if (--inDeg[v] == 0)
                    ready.push(v);
            }
        }

        // Pull zero-in-degree source nodes right next to their earliest consumer.
        for (size_t idx : comp)
        {
            if (!dagIn[idx].empty() || dagOut[idx].empty())
                continue;
            int minSuccRank = std::numeric_limits<int>::max();
            for (size_t edgeIdx : dagOut[idx])
                minSuccRank = std::min(minSuccRank, rank[allEdges[edgeIdx].To]);
            if (minSuccRank != std::numeric_limits<int>::max() && minSuccRank > 1)
                rank[idx] = minSuccRank - 1;
        }

        std::vector<std::vector<size_t>> layers(static_cast<size_t>(maxRank + 1));
        for (size_t idx : comp)
            layers[static_cast<size_t>(rank[idx])].push_back(idx);

        for (auto& layer : layers)
        {
            std::sort(layer.begin(), layer.end(),
                      [&](size_t a, size_t b) { return Detail::CompareInitialPos(model.Nodes, a, b); });
        }

        std::unordered_map<size_t, float> orderInLayer;
        auto refreshOrders = [&]() {
            orderInLayer.clear();
            for (const auto& layer : layers)
            {
                for (size_t pos = 0; pos < layer.size(); ++pos)
                    orderInLayer[layer[pos]] = static_cast<float>(pos);
            }
        };
        refreshOrders();

        // Port-weighted barycenter crossing reduction (4 forward/backward sweeps).
        constexpr int kSweeps = 4;
        for (int sweep = 0; sweep < kSweeps; ++sweep)
        {
            // Forward pass: align consumers with producers and output port order.
            for (size_t r = 1; r < layers.size(); ++r)
            {
                auto& layer = layers[r];
                if (layer.size() <= 1)
                    continue;
                std::vector<std::pair<float, size_t>> keyed;
                keyed.reserve(layer.size());
                for (size_t idx : layer)
                {
                    if (dagIn[idx].empty())
                    {
                        keyed.push_back({orderInLayer[idx], idx});
                        continue;
                    }
                    float sum = 0.0f;
                    for (size_t edgeIdx : dagIn[idx])
                    {
                        const auto& e = allEdges[edgeIdx];
                        sum += orderInLayer[e.From] + static_cast<float>(e.FromPortOrder) * 0.05f;
                    }
                    keyed.push_back({sum / static_cast<float>(dagIn[idx].size()), idx});
                }
                std::stable_sort(keyed.begin(), keyed.end(),
                                 [&](const auto& a, const auto& b) {
                                     if (std::abs(a.first - b.first) > 1e-4f)
                                         return a.first < b.first;
                                     return Detail::CompareInitialPos(model.Nodes, a.second, b.second);
                                 });
                for (size_t i = 0; i < layer.size(); ++i)
                    layer[i] = keyed[i].second;
                refreshOrders();
            }

            // Backward pass: align feeders with consumers and consumer input port order.
            for (size_t r = layers.size(); r-- > 1;)
            {
                auto& layer = layers[r - 1];
                if (layer.size() <= 1)
                    continue;
                std::vector<std::pair<float, size_t>> keyed;
                keyed.reserve(layer.size());
                for (size_t idx : layer)
                {
                    if (dagOut[idx].empty())
                    {
                        keyed.push_back({orderInLayer[idx], idx});
                        continue;
                    }
                    float sum = 0.0f;
                    for (size_t edgeIdx : dagOut[idx])
                    {
                        const auto& e = allEdges[edgeIdx];
                        sum += orderInLayer[e.To] + static_cast<float>(e.ToPortOrder) * 0.05f;
                    }
                    keyed.push_back({sum / static_cast<float>(dagOut[idx].size()), idx});
                }
                std::stable_sort(keyed.begin(), keyed.end(),
                                 [&](const auto& a, const auto& b) {
                                     if (std::abs(a.first - b.first) > 1e-4f)
                                         return a.first < b.first;
                                     return Detail::CompareInitialPos(model.Nodes, a.second, b.second);
                                 });
                for (size_t i = 0; i < layer.size(); ++i)
                    layer[i] = keyed[i].second;
                refreshOrders();
            }
        }

        // Wrap pure single-row linear chains longer than MaxLinearRowNodes into grid-aligned rows.
        const bool isLinearChain = options.MaxLinearRowNodes > 0 &&
                                   layers.size() > options.MaxLinearRowNodes &&
                                   std::all_of(layers.begin(), layers.end(),
                                               [](const auto& l) { return l.size() == 1; });
        if (isLinearChain)
        {
            const size_t maxCols = options.MaxLinearRowNodes;
            const size_t numRows = (layers.size() + maxCols - 1) / maxCols;
            std::vector<float> colWidths(maxCols, 0.0f);
            std::vector<float> rowHeights(numRows, 0.0f);
            for (size_t r = 0; r < layers.size(); ++r)
            {
                const size_t idx = layers[r][0];
                const size_t col = r % maxCols;
                const size_t row = r / maxCols;
                colWidths[col] = std::max(colWidths[col], sizes[idx].first);
                rowHeights[row] = std::max(rowHeights[row], sizes[idx].second);
            }

            std::vector<float> colXs(maxCols, 0.0f);
            float colX = 0.0f;
            for (size_t c = 0; c < maxCols; ++c)
            {
                colXs[c] = Detail::SnapValue(colX, grid);
                const float minNextX = colXs[c] + colWidths[c] + options.HorizontalGap;
                colX = std::ceil(minNextX / grid) * grid;
            }

            float rowY = Detail::SnapValue(componentTopY, grid);
            float compMaxBottom = rowY;
            for (size_t row = 0; row < numRows; ++row)
            {
                const float snappedY = Detail::SnapValue(rowY, grid);
                const size_t rowStart = row * maxCols;
                const size_t rowEnd = std::min(rowStart + maxCols, layers.size());
                for (size_t r = rowStart; r < rowEnd; ++r)
                {
                    const size_t idx = layers[r][0];
                    const size_t col = r % maxCols;
                    out[idx] = {colXs[col], snappedY};
                    compMaxBottom = std::max(compMaxBottom, snappedY + sizes[idx].second);
                }
                const float minNextY = snappedY + rowHeights[row] + options.RowWrapGap;
                rowY = std::ceil(minNextY / grid) * grid;
            }
            componentTopY = compMaxBottom + options.ComponentGap;
            continue;
        }

        // Compute column X origins and tallest column height.
        std::vector<float> colWidth(layers.size(), 0.0f);
        std::vector<float> colHeight(layers.size(), 0.0f);
        float maxColHeight = 0.0f;
        for (size_t r = 0; r < layers.size(); ++r)
        {
            const auto& layer = layers[r];
            if (layer.empty())
                continue;
            float h = 0.0f;
            for (size_t i = 0; i < layer.size(); ++i)
            {
                const auto& sz = sizes[layer[i]];
                colWidth[r] = std::max(colWidth[r], sz.first);
                h += sz.second;
                if (i + 1 < layer.size())
                    h += options.VerticalGap;
            }
            colHeight[r] = h;
            maxColHeight = std::max(maxColHeight, h);
        }

        float colX = 0.0f;
        float compMaxBottom = componentTopY;
        for (size_t r = 0; r < layers.size(); ++r)
        {
            const auto& layer = layers[r];
            if (layer.empty())
                continue;
            const float snappedX = Detail::SnapValue(colX, grid);
            float y = componentTopY + (maxColHeight - colHeight[r]) * 0.5f;
            float prevBottom = -std::numeric_limits<float>::infinity();
            for (size_t idx : layer)
            {
                float snappedY = Detail::SnapValue(y, grid);
                if (std::isfinite(prevBottom) && snappedY < prevBottom + grid)
                    snappedY = std::ceil((prevBottom + grid) / grid) * grid;
                out[idx] = {snappedX, snappedY};
                prevBottom = snappedY + sizes[idx].second;
                compMaxBottom = std::max(compMaxBottom, prevBottom);
                y = snappedY + sizes[idx].second + options.VerticalGap;
            }
            const float minNextX = snappedX + colWidth[r] + options.HorizontalGap;
            colX = std::ceil(minNextX / grid) * grid;
        }

        componentTopY = compMaxBottom + options.ComponentGap;
    }

    return out;
}

template <typename NodeSizeFn>
bool Apply(Graph::Model& model, NodeSizeFn nodeSize, const Options& options = {})
{
    const auto positions = ComputePositions(model, nodeSize, options);
    bool moved = false;
    for (size_t i = 0; i < model.Nodes.size(); ++i)
    {
        if (std::abs(model.Nodes[i].PositionX - positions[i].first) > 0.5f ||
            std::abs(model.Nodes[i].PositionY - positions[i].second) > 0.5f)
        {
            moved = true;
            break;
        }
    }
    if (!moved)
        return false;
    for (size_t i = 0; i < model.Nodes.size(); ++i)
    {
        model.Nodes[i].PositionX = positions[i].first;
        model.Nodes[i].PositionY = positions[i].second;
    }
    return true;
}

} // namespace GameEngine::GraphAutoLayout
