#include "GraphChainDecomposition.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <set>
#include <utility>
#include <vector>

namespace GameEngine::ProcgenDungeons
{
namespace
{

std::pair<int, int> CanonicalEdge(int u, int v)
{
    return (u <= v) ? std::make_pair(u, v) : std::make_pair(v, u);
}

struct AdjEntry
{
    int Neighbor = 0;
    std::size_t EdgeIndex = 0;
};

bool FindShortestCycleThroughSeed(int vertexCount,
                                  const std::vector<std::vector<AdjEntry>>& adj,
                                  int seed,
                                  int maxCycleEdges,
                                  std::vector<int>& outVertices,
                                  std::vector<std::size_t>& outEdgeIndices)
{
    // For each edge incident to seed, run BFS avoiding that edge to find the shortest
    // cycle back to seed; keep the globally shortest cycle found.
    std::size_t bestLen = static_cast<std::size_t>(maxCycleEdges) + 1u;
    bool found = false;

    for (const AdjEntry& first : adj[static_cast<std::size_t>(seed)])
    {
        const int startNeighbor = first.Neighbor;
        const std::size_t forbiddenEdge = first.EdgeIndex;

        std::vector<int> parentVertex(static_cast<std::size_t>(vertexCount), -1);
        std::vector<std::size_t> parentEdge(static_cast<std::size_t>(vertexCount), 0);
        std::vector<int> dist(static_cast<std::size_t>(vertexCount), -1);
        std::deque<int> queue;

        dist[static_cast<std::size_t>(startNeighbor)] = 1;
        parentVertex[static_cast<std::size_t>(startNeighbor)] = seed;
        parentEdge[static_cast<std::size_t>(startNeighbor)] = forbiddenEdge;
        queue.push_back(startNeighbor);

        while (!queue.empty())
        {
            const int cur = queue.front();
            queue.pop_front();
            const int curDist = dist[static_cast<std::size_t>(cur)];
            if (curDist >= maxCycleEdges || static_cast<std::size_t>(curDist) >= bestLen)
                continue;

            for (const AdjEntry& e : adj[static_cast<std::size_t>(cur)])
            {
                if (e.EdgeIndex == forbiddenEdge)
                    continue;
                if (e.Neighbor == seed)
                {
                    const std::size_t cycleLen = static_cast<std::size_t>(curDist + 1);
                    if (cycleLen < bestLen)
                    {
                        bestLen = cycleLen;
                        found = true;
                        std::vector<int> revVerts;
                        std::vector<std::size_t> revEdges;
                        revVerts.push_back(seed);
                        revEdges.push_back(e.EdgeIndex);
                        int trace = cur;
                        while (trace != seed)
                        {
                            revVerts.push_back(trace);
                            revEdges.push_back(parentEdge[static_cast<std::size_t>(trace)]);
                            trace = parentVertex[static_cast<std::size_t>(trace)];
                        }
                        revVerts.push_back(seed);
                        std::reverse(revVerts.begin(), revVerts.end());
                        std::reverse(revEdges.begin(), revEdges.end());
                        outVertices = std::move(revVerts);
                        outEdgeIndices = std::move(revEdges);
                    }
                    continue;
                }
                if (dist[static_cast<std::size_t>(e.Neighbor)] == -1)
                {
                    dist[static_cast<std::size_t>(e.Neighbor)] = curDist + 1;
                    parentVertex[static_cast<std::size_t>(e.Neighbor)] = cur;
                    parentEdge[static_cast<std::size_t>(e.Neighbor)] = e.EdgeIndex;
                    queue.push_back(e.Neighbor);
                }
            }
        }
    }

    return found;
}

bool FindUncoveredChord(const std::vector<GraphEdge>& edges,
                        const std::vector<std::uint8_t>& coveredVertex,
                        const std::vector<std::uint8_t>& coveredEdge,
                        std::size_t& outEdgeIndex)
{
    for (std::size_t i = 0; i < edges.size(); ++i)
    {
        if (coveredEdge[i])
            continue;
        if (coveredVertex[static_cast<std::size_t>(edges[i].U)] &&
            coveredVertex[static_cast<std::size_t>(edges[i].V)])
        {
            outEdgeIndex = i;
            return true;
        }
    }
    return false;
}

bool FindShortestCycleEar(int vertexCount,
                          const std::vector<std::vector<AdjEntry>>& adj,
                          const std::vector<std::uint8_t>& coveredVertex,
                          const std::vector<std::uint8_t>& coveredEdge,
                          int maxEdges,
                          std::vector<int>& outVertices,
                          std::vector<std::size_t>& outEdgeIndices)
{
    // BFS starting from every uncovered edge leaving a covered vertex, stepping only
    // through uncovered vertices until reaching any covered vertex again.
    std::size_t bestLen = static_cast<std::size_t>(maxEdges) + 1u;
    bool found = false;

    for (int start = 0; start < vertexCount; ++start)
    {
        if (!coveredVertex[static_cast<std::size_t>(start)])
            continue;

        for (const AdjEntry& first : adj[static_cast<std::size_t>(start)])
        {
            if (coveredEdge[first.EdgeIndex])
                continue;
            if (coveredVertex[static_cast<std::size_t>(first.Neighbor)])
                continue; // Handled as a 1-edge chord.

            std::vector<int> parentVertex(static_cast<std::size_t>(vertexCount), -1);
            std::vector<std::size_t> parentEdge(static_cast<std::size_t>(vertexCount), 0);
            std::vector<int> dist(static_cast<std::size_t>(vertexCount), -1);
            std::deque<int> queue;

            const int firstNode = first.Neighbor;
            dist[static_cast<std::size_t>(firstNode)] = 1;
            parentVertex[static_cast<std::size_t>(firstNode)] = start;
            parentEdge[static_cast<std::size_t>(firstNode)] = first.EdgeIndex;
            queue.push_back(firstNode);

            while (!queue.empty())
            {
                const int cur = queue.front();
                queue.pop_front();
                const int curDist = dist[static_cast<std::size_t>(cur)];
                if (curDist >= maxEdges || static_cast<std::size_t>(curDist) >= bestLen)
                    continue;

                for (const AdjEntry& e : adj[static_cast<std::size_t>(cur)])
                {
                    if (coveredEdge[e.EdgeIndex] || e.EdgeIndex == first.EdgeIndex)
                        continue;

                    if (coveredVertex[static_cast<std::size_t>(e.Neighbor)])
                    {
                        const std::size_t len = static_cast<std::size_t>(curDist + 1);
                        if (len < bestLen)
                        {
                            bestLen = len;
                            found = true;
                            std::vector<int> revVerts;
                            std::vector<std::size_t> revEdges;
                            revVerts.push_back(e.Neighbor);
                            revEdges.push_back(e.EdgeIndex);
                            int trace = cur;
                            while (trace != start)
                            {
                                revVerts.push_back(trace);
                                revEdges.push_back(parentEdge[static_cast<std::size_t>(trace)]);
                                trace = parentVertex[static_cast<std::size_t>(trace)];
                            }
                            revVerts.push_back(start);
                            std::reverse(revVerts.begin(), revVerts.end());
                            std::reverse(revEdges.begin(), revEdges.end());
                            outVertices = std::move(revVerts);
                            outEdgeIndices = std::move(revEdges);
                        }
                        continue;
                    }

                    if (dist[static_cast<std::size_t>(e.Neighbor)] == -1)
                    {
                        dist[static_cast<std::size_t>(e.Neighbor)] = curDist + 1;
                        parentVertex[static_cast<std::size_t>(e.Neighbor)] = cur;
                        parentEdge[static_cast<std::size_t>(e.Neighbor)] = e.EdgeIndex;
                        queue.push_back(e.Neighbor);
                    }
                }
            }
        }
    }

    return found;
}

bool FindOutwardTreePath(int vertexCount,
                         const std::vector<std::vector<AdjEntry>>& adj,
                         const std::vector<std::uint8_t>& coveredVertex,
                         const std::vector<std::uint8_t>& coveredEdge,
                         int maxSteps,
                         std::vector<int>& outVertices,
                         std::vector<std::size_t>& outEdgeIndices)
{
    for (int start = 0; start < vertexCount; ++start)
    {
        if (!coveredVertex[static_cast<std::size_t>(start)])
            continue;

        for (const AdjEntry& first : adj[static_cast<std::size_t>(start)])
        {
            if (coveredEdge[first.EdgeIndex] || coveredVertex[static_cast<std::size_t>(first.Neighbor)])
                continue;

            outVertices.clear();
            outEdgeIndices.clear();
            outVertices.push_back(start);

            int cur = first.Neighbor;
            std::size_t curEdge = first.EdgeIndex;
            std::vector<std::uint8_t> inPath(static_cast<std::size_t>(vertexCount), 0u);
            inPath[static_cast<std::size_t>(start)] = 1u;

            for (int step = 0; step < maxSteps; ++step)
            {
                outVertices.push_back(cur);
                outEdgeIndices.push_back(curEdge);
                inPath[static_cast<std::size_t>(cur)] = 1u;

                if (step + 1 >= maxSteps)
                    break;

                bool advanced = false;
                for (const AdjEntry& next : adj[static_cast<std::size_t>(cur)])
                {
                    if (coveredEdge[next.EdgeIndex] ||
                        coveredVertex[static_cast<std::size_t>(next.Neighbor)] ||
                        inPath[static_cast<std::size_t>(next.Neighbor)])
                    {
                        continue;
                    }
                    cur = next.Neighbor;
                    curEdge = next.EdgeIndex;
                    advanced = true;
                    break;
                }
                if (!advanced)
                    break;
            }
            return true;
        }
    }
    return false;
}

} // namespace

void LevelGraph::AddEdge(int u, int v)
{
    if (u == v || u < 0 || v < 0 || u >= VertexCount || v >= VertexCount)
        return;
    const auto canonical = CanonicalEdge(u, v);
    for (const GraphEdge& existing : Edges)
    {
        if (CanonicalEdge(existing.U, existing.V) == canonical)
            return;
    }
    Edges.push_back({canonical.first, canonical.second});
}

ChainDecompositionResult DecomposeLevelGraphChains(const LevelGraph& graph,
                                                   int seedVertex,
                                                   int maxPreferredChainSize)
{
    ChainDecompositionResult result;
    if (graph.VertexCount <= 0)
        return result;

    const int n = graph.VertexCount;
    const int seed = std::clamp(seedVertex, 0, n - 1);
    const int maxChainEdges = std::max(2, maxPreferredChainSize);
    result.SeedVertex = seed;

    // Deduplicate input edges canonically.
    std::vector<GraphEdge> edges;
    std::set<std::pair<int, int>> seen;
    for (const GraphEdge& e : graph.Edges)
    {
        if (e.U == e.V || e.U < 0 || e.V < 0 || e.U >= n || e.V >= n)
            continue;
        const auto canon = CanonicalEdge(e.U, e.V);
        if (seen.insert(canon).second)
            edges.push_back({canon.first, canon.second});
    }

    std::vector<std::vector<AdjEntry>> adj(static_cast<std::size_t>(n));
    for (std::size_t i = 0; i < edges.size(); ++i)
    {
        adj[static_cast<std::size_t>(edges[i].U)].push_back({edges[i].V, i});
        adj[static_cast<std::size_t>(edges[i].V)].push_back({edges[i].U, i});
    }

    std::vector<std::uint8_t> coveredVertex(static_cast<std::size_t>(n), 0u);
    std::vector<std::uint8_t> coveredEdge(edges.size(), 0u);
    coveredVertex[static_cast<std::size_t>(seed)] = 1u;

    if (n == 1 && edges.empty())
    {
        GraphChain single;
        single.Kind = ChainKind::TreePath;
        single.Vertices = {seed};
        result.Chains.push_back(std::move(single));
        result.Valid = true;
        return result;
    }

    // Step 1: Seed outward with a small cycle through the seed vertex when available.
    std::vector<int> chainVerts;
    std::vector<std::size_t> chainEdgeIndices;
    if (FindShortestCycleThroughSeed(n, adj, seed, maxChainEdges, chainVerts, chainEdgeIndices))
    {
        GraphChain chain;
        chain.Kind = ChainKind::Cycle;
        chain.Vertices = chainVerts;
        for (const int v : chainVerts)
            coveredVertex[static_cast<std::size_t>(v)] = 1u;
        for (const std::size_t edgeIdx : chainEdgeIndices)
        {
            coveredEdge[edgeIdx] = 1u;
            chain.Edges.push_back(edges[edgeIdx]);
        }
        result.Chains.push_back(std::move(chain));
    }

    // Step 2: Grow outward via chord edges, small cycle ears, and tree paths.
    const std::size_t maxIterations = edges.size() + static_cast<std::size_t>(n) + 4u;
    for (std::size_t iter = 0; iter < maxIterations; ++iter)
    {
        std::size_t chordIdx = 0;
        if (FindUncoveredChord(edges, coveredVertex, coveredEdge, chordIdx))
        {
            GraphChain chain;
            chain.Kind = ChainKind::Cycle;
            chain.Vertices = {edges[chordIdx].U, edges[chordIdx].V};
            chain.Edges = {edges[chordIdx]};
            chain.AttachmentVertices = {edges[chordIdx].U, edges[chordIdx].V};
            coveredEdge[chordIdx] = 1u;
            result.Chains.push_back(std::move(chain));
            continue;
        }

        if (FindShortestCycleEar(n, adj, coveredVertex, coveredEdge, maxChainEdges,
                                 chainVerts, chainEdgeIndices) ||
            FindShortestCycleEar(n, adj, coveredVertex, coveredEdge, n,
                                 chainVerts, chainEdgeIndices))
        {
            GraphChain chain;
            chain.Kind = ChainKind::Cycle;
            chain.Vertices = chainVerts;
            chain.AttachmentVertices.push_back(chainVerts.front());
            if (chainVerts.back() != chainVerts.front())
                chain.AttachmentVertices.push_back(chainVerts.back());
            for (const int v : chainVerts)
                coveredVertex[static_cast<std::size_t>(v)] = 1u;
            for (const std::size_t edgeIdx : chainEdgeIndices)
            {
                coveredEdge[edgeIdx] = 1u;
                chain.Edges.push_back(edges[edgeIdx]);
            }
            result.Chains.push_back(std::move(chain));
            continue;
        }

        if (FindOutwardTreePath(n, adj, coveredVertex, coveredEdge, maxChainEdges,
                                chainVerts, chainEdgeIndices))
        {
            GraphChain chain;
            chain.Kind = ChainKind::TreePath;
            chain.Vertices = chainVerts;
            chain.AttachmentVertices.push_back(chainVerts.front());
            for (const int v : chainVerts)
                coveredVertex[static_cast<std::size_t>(v)] = 1u;
            for (const std::size_t edgeIdx : chainEdgeIndices)
            {
                coveredEdge[edgeIdx] = 1u;
                chain.Edges.push_back(edges[edgeIdx]);
            }
            result.Chains.push_back(std::move(chain));
            continue;
        }

        break;
    }

    result.Valid = ValidateChainDecomposition(graph, result);
    return result;
}

bool ValidateChainDecomposition(const LevelGraph& graph, const ChainDecompositionResult& result)
{
    if (graph.VertexCount <= 0 || result.Chains.empty())
        return false;

    const int n = graph.VertexCount;
    std::set<std::pair<int, int>> expectedEdges;
    for (const GraphEdge& e : graph.Edges)
    {
        if (e.U == e.V || e.U < 0 || e.V < 0 || e.U >= n || e.V >= n)
            continue;
        expectedEdges.insert(CanonicalEdge(e.U, e.V));
    }

    std::vector<std::uint8_t> coveredVerts(static_cast<std::size_t>(n), 0u);
    std::set<std::pair<int, int>> usedEdges;

    for (std::size_t ci = 0; ci < result.Chains.size(); ++ci)
    {
        const GraphChain& chain = result.Chains[ci];
        if (chain.Vertices.empty())
            return false;

        if (ci > 0)
        {
            bool attached = false;
            for (const int v : chain.Vertices)
            {
                if (v >= 0 && v < n && coveredVerts[static_cast<std::size_t>(v)])
                {
                    attached = true;
                    break;
                }
            }
            if (!attached)
                return false;
        }

        for (const int v : chain.Vertices)
        {
            if (v < 0 || v >= n)
                return false;
            coveredVerts[static_cast<std::size_t>(v)] = 1u;
        }

        for (const GraphEdge& e : chain.Edges)
        {
            const auto canon = CanonicalEdge(e.U, e.V);
            if (expectedEdges.find(canon) == expectedEdges.end())
                return false;
            if (!usedEdges.insert(canon).second)
                return false; // Duplicate edge assignment
        }
    }

    for (const std::uint8_t flag : coveredVerts)
    {
        if (!flag)
            return false;
    }

    return usedEdges == expectedEdges;
}

LevelGraph BuildSampleLevelGraph()
{
    LevelGraph graph;
    graph.VertexCount = 9;
    // Primary 4-room entry cycle: 0-1-2-3-0
    graph.AddEdge(0, 1);
    graph.AddEdge(1, 2);
    graph.AddEdge(2, 3);
    graph.AddEdge(3, 0);
    // Secondary ear cycle attached to rooms 1 and 2: 1-4-5-2
    graph.AddEdge(1, 4);
    graph.AddEdge(4, 5);
    graph.AddEdge(5, 2);
    // Outward tree branch from room 5: 5-6-7, and side treasure room 3-8
    graph.AddEdge(5, 6);
    graph.AddEdge(6, 7);
    graph.AddEdge(3, 8);
    return graph;
}

} // namespace GameEngine::ProcgenDungeons
