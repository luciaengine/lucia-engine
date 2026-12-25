#pragma once

#include <cstddef>
#include <utility>
#include <vector>

namespace GameEngine::ProcgenDungeons
{

struct GraphEdge
{
    int U = 0;
    int V = 0;

    bool operator==(const GraphEdge&) const = default;
};

struct LevelGraph
{
    int VertexCount = 0;
    std::vector<GraphEdge> Edges;

    void AddEdge(int u, int v);
};

enum class ChainKind
{
    Cycle = 0,
    TreePath = 1
};

struct GraphChain
{
    ChainKind Kind = ChainKind::TreePath;
    // Ordered room indices along the chain.
    std::vector<int> Vertices;
    // Edges consumed exclusively by this chain.
    std::vector<GraphEdge> Edges;
    // Vertices that were already covered before this chain was added (empty only for the initial chain).
    std::vector<int> AttachmentVertices;
};

struct ChainDecompositionResult
{
    bool Valid = false;
    int SeedVertex = 0;
    std::vector<GraphChain> Chains;
};

// Decomposes a connected room graph into ordered small cycle ears and tree paths
// growing outward from seedVertex. Every edge is assigned to exactly one chain
// and every vertex is covered.
ChainDecompositionResult DecomposeLevelGraphChains(const LevelGraph& graph,
                                                   int seedVertex = 0,
                                                   int maxPreferredChainSize = 4);

// Independently validates completeness, edge uniqueness, and outward growth order.
bool ValidateChainDecomposition(const LevelGraph& graph, const ChainDecompositionResult& result);

// Builds a representative 9-room dungeon graph combining two cycles and a tree branch.
LevelGraph BuildSampleLevelGraph();

} // namespace GameEngine::ProcgenDungeons
