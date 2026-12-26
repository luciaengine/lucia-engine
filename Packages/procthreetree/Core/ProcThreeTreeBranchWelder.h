#pragma once

#include "Assets/ModelAsset.h"

#include <cstdint>

namespace GameEngine::ProcThreeTree
{

struct BranchCollarWeldOptions
{
    bool Enabled = true;
    /// When true, Color0 holds linear RGB vertex colors (AO/moss/weathering) instead of
    /// packed shader blend weights (x=jointWeight, y=youngSkin, z=rootPin).
    bool PreserveVertexColors = false;
    /// Scales cutout size and collar transition margins around the branch base (default 1.0).
    float RadiusScale = 1.0f;
    float MinRadiusRatio = 0.16f;
    float MaxParallelDot = 0.80f;
    float MinLengthRatio = 2.0f;
    uint32_t MinClearRing = 1u;
    float ClearSurfaceMargin = 0.18f;
    float ClearCenterMargin = 0.95f;
    float Ring1T = 0.28f;
    float Ring2T = 0.65f;
};

struct BranchCollarWeldStats
{
    uint32_t DetectedTubes = 0;
    uint32_t CandidateBranches = 0;
    uint32_t WeldedBranches = 0;
    uint32_t SkippedBranches = 0;
    uint32_t RemovedQuads = 0;
    uint32_t AddedCollarTriangles = 0;
    uint32_t AddedVertices = 0;
};

/// Clean-room cylindrical branch collar welding pass for regular tube wood meshes.
/// Opens non-overlapping rectangular cutouts in the primary trunk around qualified
/// primary branches and bridges each cutout to the first clear branch ring with two
/// smooth cubic Hermite transition rings, coincident UV-seam twins, and shared smooth normals.
BranchCollarWeldStats WeldBranchCollars(Mesh& wood, const BranchCollarWeldOptions& options = {});

} // namespace GameEngine::ProcThreeTree
