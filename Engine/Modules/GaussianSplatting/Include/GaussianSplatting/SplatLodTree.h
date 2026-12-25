#pragma once

#include "GaussianSplatting/SplatCloud.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <limits>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::GaussianSplatting
{

inline constexpr uint32 kInvalidSplatLodNode = std::numeric_limits<uint32>::max();

enum class SplatLodBuildMode : uint8
{
    /// Bottom-up pair merge prioritizing most-similar spatial neighbors with covariance moment matching.
    QualityPairMerge = 0u,
    /// Fast grid-cell clustering doubling cell size each pass.
    FastGridCell = 1u,
};

struct SplatLodTreeConfig
{
    SplatLodBuildMode Mode = SplatLodBuildMode::QualityPairMerge;
    uint32 MaxTreeDepth = 16u;
    float32 InitialCellSizeMeters = 0.05f;
    float32 RedundancyPositionEpsilon = 1.0e-4f;
    float32 RedundancyScaleRatio = 1.05f;
    float32 RedundancyColorEpsilon = 0.02f;
    float32 ColorWeight = 0.35f;
    float32 OpacityWeight = 0.15f;
    bool PruneRedundantLevels = true;
};

struct SplatLodNode
{
    Mathematics::Vector3 Center{0.0f, 0.0f, 0.0f};
    float32 Radius = 0.0f;
    float32 GeometricError = 0.0f;
    /// Contiguous range of children: [FirstChildIndex, FirstChildIndex + ChildCount).
    uint32 FirstChildIndex = kInvalidSplatLodNode;
    uint32 ChildCount = 0u;
    uint32 Level = 0u; // 0 = root (coarsest), increasing toward leaves.
    uint32 SplatIndex = 0u;
    uint32 ParentIndex = kInvalidSplatLodNode;

    bool IsLeaf() const { return ChildCount == 0u; }
};

struct SplatLodTree
{
    /// Contains all splats referenced by Nodes (both internal merged nodes and leaves).
    SplatCloud Cloud;
    /// Nodes laid out coarse-to-fine with every internal node's children strictly contiguous.
    std::vector<SplatLodNode> Nodes;
    uint32 RootIndex = kInvalidSplatLodNode;
    uint32 LeafCount = 0u;
    uint32 MaxDepth = 0u;
    uint32 PrunedLevelCount = 0u;

    bool Empty() const { return Nodes.empty() || RootIndex == kInvalidSplatLodNode; }

    /// Verifies contiguous child layout, acyclic parent links, valid splat indices, and level ordering.
    bool ValidateContiguousLayout(std::string* outError = nullptr) const;
};

struct SplatLodFrontierParams
{
    Mathematics::Vector3 CameraPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 CameraForward{0.0f, 0.0f, 1.0f};
    float32 FovYRadians = 1.04719755f; // 60 degrees
    uint32 ViewportHeight = 1080u;
    uint32 HardSplatBudget = 16384u;
    /// Detail floor: nodes with foveated projected size below this value are not refined.
    float32 MinProjectedPixels = 1.5f;
    /// 0 disables foveation (uniform angular-size priority); 1 applies full peripheral falloff.
    float32 FoveationStrength = 1.0f;
    float32 FoveationInnerAngleRadians = 0.20f;
    float32 FoveationOuterAngleRadians = 0.85f;
    float32 PeripheralPriorityFloor = 0.25f;
    /// Optional residency mask indexed by node index (non-zero = resident).
    /// When provided, a parent stays selected whenever any of its children are not resident.
    std::span<const uint8> ResidentMask{};
};

struct SplatLodFrontierResult
{
    std::vector<uint32> SelectedNodeIndices;
    std::vector<uint32> SelectedSplatIndices;
    /// Non-resident child node indices that blocked expansion of high-priority parents.
    std::vector<uint32> RequestedChildNodeIndices;
    uint32 ExpandedNodeCount = 0u;
    uint32 BlockedByResidencyCount = 0u;
    uint32 StoppedByBudgetCount = 0u;
    uint32 StoppedByDetailFloorCount = 0u;
};

struct SplatLodSharedFrontierEntry
{
    uint32 TreeIndex = 0u;
    uint32 NodeIndex = 0u;
    uint32 SplatIndex = 0u;
};

struct SplatLodSharedFrontierResult
{
    std::vector<SplatLodSharedFrontierEntry> SelectedNodes;
    std::vector<std::pair<uint32, uint32>> RequestedChildNodes; // (treeIndex, nodeIndex)
    uint32 ExpandedNodeCount = 0u;
    uint32 BlockedByResidencyCount = 0u;
    uint32 StoppedByBudgetCount = 0u;
    uint32 StoppedByDetailFloorCount = 0u;
};

/// Builds a coarse-to-fine contiguous LOD tree from a source SplatCloud.
SplatLodTree BuildSplatLodTree(const SplatCloud& source,
                               const SplatLodTreeConfig& config = {});

/// Evaluates the foveated projected pixel priority for a single node.
float32 ComputeSplatLodNodePriority(const SplatLodNode& node,
                                    const SplatLodFrontierParams& params);

/// Performs a max-priority foveated angular-size frontier cut on a single LOD tree.
SplatLodFrontierResult SelectSplatLodFrontier(const SplatLodTree& tree,
                                              const SplatLodFrontierParams& params);

/// Performs a shared max-priority foveated frontier cut across multiple trees under one hard budget.
/// `residentMasks` (if non-empty) must have the same length as `trees`.
SplatLodSharedFrontierResult SelectSharedSplatLodFrontier(
    std::span<const SplatLodTree* const> trees,
    const SplatLodFrontierParams& params,
    std::span<const std::span<const uint8>> residentMasks = {});

} // namespace GameEngine::GaussianSplatting
