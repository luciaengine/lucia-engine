#pragma once

#include "Mathematics/Vector3.h"
#include "SdfAndProcgeoTypes.h"

#include <cstdint>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{

enum class BranchNodeKind : std::uint8_t
{
    Stem = 0,
    Lateral = 1,
    Bud = 2
};

struct BranchSegment
{
    Mathematics::Vector3 Start = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    Mathematics::Vector3 End = Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    float RadiusStart = 0.12f;
    float RadiusEnd = 0.08f;
    std::uint8_t Depth = 0;
    BranchNodeKind Kind = BranchNodeKind::Stem;
    bool HasBud = false;
    std::uint32_t ParentIndex = 0xFFFFFFFFu;
    std::uint32_t FirstChildIndex = 0;
    std::uint32_t ChildCount = 0;
    // Conservative subtree bounding sphere enclosing this segment, all descendants,
    // bud protrusion, smooth blend width, and fade width.
    Mathematics::Vector3 SubtreeBoundCenter = Mathematics::Vector3(0.0f, 0.5f, 0.0f);
    float SubtreeBoundRadius = 1.0f;
};

struct BranchingSdfSettings
{
    std::uint32_t Seed = 77u;
    std::uint32_t MaxDepth = 3;
    std::uint32_t LateralsPerNode = 2;
    float TrunkLength = 1.6f;
    float TrunkRadius = 0.18f;
    float LengthDecay = 0.72f;
    float RadiusDecay = 0.68f;
    float BranchAngleDeg = 38.0f;
    float SmoothBlend = 0.08f;
    float FadeWidth = 0.45f;
    float CupDepth = 0.35f;
    float BudScale = 1.65f;

    void Sanitize();
    bool operator==(const BranchingSdfSettings& other) const = default;
};

struct BranchSkeleton
{
    BranchingSdfSettings Settings;
    std::vector<BranchSegment> Segments;
    Bounds3D Bounds;
};

struct BranchEvalStats
{
    std::uint32_t VisitedSegments = 0;
    std::uint32_t CulledSubtrees = 0;
    std::uint32_t NearestSegmentIndex = 0xFFFFFFFFu;
};

struct BranchEvalResult
{
    float Distance = 1.0e6f;
    std::uint32_t NearestSegmentIndex = 0xFFFFFFFFu;
    float NearestParam = 0.0f;
    BranchNodeKind NearestKind = BranchNodeKind::Stem;
};

// Generates a deterministic stem/lateral/bud skeleton with conservative subtree bounding spheres.
BranchSkeleton BuildBranchSkeleton(const BranchingSdfSettings& settings);

// Brute-force evaluator iterating all segments (ground-truth reference).
BranchEvalResult EvaluateBranchingSdfBruteForce(const BranchSkeleton& skeleton,
                                                const Mathematics::Vector3& point,
                                                BranchEvalStats* outStats = nullptr);

// Non-recursive stack evaluator using conservative subtree bounding-sphere culling.
BranchEvalResult EvaluateBranchingSdfCulled(const BranchSkeleton& skeleton,
                                            const Mathematics::Vector3& point,
                                            BranchEvalStats* outStats = nullptr);

} // namespace GameEngine::SdfAndProcgeo
