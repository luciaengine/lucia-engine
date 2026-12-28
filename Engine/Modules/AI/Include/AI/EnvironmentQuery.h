#pragma once

#include "AI/ResponseCurve.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <functional>
#include <vector>

namespace GameEngine::AI
{

enum class EqsReferencePoint : uint8
{
    Querier = 0,
    Target = 1,
};

enum class EqsGeneratorType : uint8
{
    CircleRing = 0,
    Grid = 1,
    Cone = 2,
    PathReachable = 3,
};

enum class EqsConeDirection : uint8
{
    ReferenceForward = 0,
    TargetToQuerier = 1,
    QuerierToTarget = 2,
};

enum class EqsTestType : uint8
{
    Distance = 0,
    AngleDot = 1,
    LineOfSight = 2,
    CoverNormal = 3,
    HeightDelta = 4,
    NavMeshValidity = 5,
    PathReachable = 6,
};

enum class EqsDotMode : uint8
{
    QuerierForwardToCandidate = 0,
    TargetForwardToCandidate = 1,
    TargetToQuerierVsCandidate = 2,
    FlankPerpendicular = 3,
    BehindTarget = 4,
};

enum class EqsFilterMode : uint8
{
    FilterOnly = 0,
    ScoreOnly = 1,
    FilterAndScore = 2,
};

enum class EqsScoringEquation : uint8
{
    Linear = 0,
    InverseLinear = 1,
    Square = 2,
    InverseSquare = 3,
    CustomCurve = 4,
};

enum class EqsSelectionMode : uint8
{
    Best = 0,
    TopK = 1,
    All = 2,
};

/// Pluggable spatial callbacks and actors provided when executing an Environment Query.
struct EnvironmentQueryContext
{
    Mathematics::Vector3 QuerierPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 QuerierForward{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 TargetPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 TargetForward{0.0f, 0.0f, 1.0f};
    bool HasTarget = false;

    /// Returns true when the segment from `from` to `to` is unobstructed (clear line of sight).
    std::function<bool(const Mathematics::Vector3& from, const Mathematics::Vector3& to)> LineOfSightCallback;
    /// Returns true when `point` is navigable, writing the projected surface position to `outProjected`.
    std::function<bool(const Mathematics::Vector3& point, Mathematics::Vector3& outProjected)> NavMeshValidCallback;
    /// Returns true when `candidate` is path-reachable from `origin`, writing total path cost/length to `outPathCost`.
    std::function<bool(const Mathematics::Vector3& origin, const Mathematics::Vector3& candidate, float32& outPathCost)>
        PathReachableCallback;
    /// Samples the blocking cover direction (from candidate toward the wall/obstacle) relative to `threatPosition`.
    /// Returns true when usable cover exists at `point`.
    std::function<bool(const Mathematics::Vector3& point,
                       const Mathematics::Vector3& threatPosition,
                       Mathematics::Vector3& outCoverNormal)>
        CoverNormalCallback;
};

/// Configuration for spatial candidate generation around Querier or Target.
struct EqsGenerator
{
    EqsGeneratorType Type = EqsGeneratorType::CircleRing;
    EqsReferencePoint Center = EqsReferencePoint::Querier;
    EqsConeDirection ConeDirection = EqsConeDirection::ReferenceForward;

    float32 InnerRadius = 2.0f;
    float32 OuterRadius = 10.0f;
    uint32 RingCount = 3u;
    uint32 PointsPerRing = 8u;
    bool IncludeCenter = false;

    float32 GridHalfExtent = 8.0f;
    float32 GridSpacing = 2.0f;

    float32 ConeHalfAngleDegrees = 45.0f;
    float32 VerticalOffset = 0.0f;
    /// If true and NavMeshValidCallback is set, generated candidates are projected and invalid ones discarded early.
    bool ProjectToNavMesh = false;
};

/// A single composable filter and/or scoring test applied to generated candidates.
struct EqsTest
{
    EqsTestType Type = EqsTestType::Distance;
    EqsReferencePoint Reference = EqsReferencePoint::Target;
    EqsDotMode DotMode = EqsDotMode::FlankPerpendicular;
    EqsFilterMode FilterMode = EqsFilterMode::FilterAndScore;
    EqsScoringEquation Equation = EqsScoringEquation::Linear;
    ResponseCurve CustomCurve = ResponseCurve::FromPreset(CurvePreset::Linear, 1.0f, 0.5f);

    float32 MinValue = 0.0f;
    float32 MaxValue = 1.0f;
    float32 FilterMin = 0.0f;
    float32 FilterMax = 1.0f;
    float32 Weight = 1.0f;
    float32 RayHeightOffset = 0.0f;

    bool InvertScore = false;
    bool FilterRawValue = false;
    bool Use2DDistance = true;
    bool UseAbsoluteHeightDelta = true;
    bool ProjectCandidate = false;
};

/// Complete query description: candidate generator, composable test pipeline, and selection rule.
struct EqsQuery
{
    EqsGenerator Generator;
    std::vector<EqsTest> Tests;
    EqsSelectionMode SelectionMode = EqsSelectionMode::Best;
    uint32 MaxResults = 1u;
    bool IncludeFilteredInResult = false;
};

/// One evaluated candidate produced by EnvironmentQuery::Execute.
struct EqsItem
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Normal{0.0f, 0.0f, 0.0f};
    float32 Score = 0.0f;
    float32 PathCost = 0.0f;
    uint32 CandidateIndex = 0u;
    bool HasCover = false;
    bool HasLineOfSight = false;
    bool NavMeshValid = true;
    bool HasPathCost = false;
    bool FilteredOut = false;
};

struct EqsQueryResult
{
    std::vector<EqsItem> Items;
    uint32 GeneratedCount = 0u;
    uint32 SurvivingCount = 0u;

    const EqsItem* Best() const
    {
        for (const EqsItem& item : Items)
        {
            if (!item.FilteredOut)
                return &item;
        }
        return nullptr;
    }
};

/// Clean-room spatial Environment Query System (EQS) with generators, composable tests, filtering, and weighted ranking.
class EnvironmentQuery
{
public:
    static EqsQueryResult Execute(const EqsQuery& query, const EnvironmentQueryContext& context);
};

} // namespace GameEngine::AI
