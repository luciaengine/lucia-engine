#include "AI/EnvironmentQuery.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace GameEngine::AI
{
namespace
{

constexpr float32 kPi = 3.14159265358979323846f;
constexpr float32 kTwoPi = 2.0f * kPi;
constexpr float32 kDegToRad = kPi / 180.0f;
constexpr float32 kEpsilon = 1.0e-5f;
constexpr float32 kScoreTieEpsilon = 1.0e-6f;

Mathematics::Vector3 ResolvePosition(const EnvironmentQueryContext& context, EqsReferencePoint point)
{
    return (point == EqsReferencePoint::Target && context.HasTarget) ? context.TargetPosition : context.QuerierPosition;
}

Mathematics::Vector3 ResolveForwardXZ(const EnvironmentQueryContext& context, EqsReferencePoint point)
{
    const Mathematics::Vector3 raw =
        (point == EqsReferencePoint::Target && context.HasTarget) ? context.TargetForward : context.QuerierForward;
    const Mathematics::Vector3 flat(raw.x, 0.0f, raw.z);
    return flat.NormalizeOr({0.0f, 0.0f, 1.0f});
}

Mathematics::Vector3 DirectionBetween(const Mathematics::Vector3& from, const Mathematics::Vector3& to, bool flatXZ)
{
    Mathematics::Vector3 delta = to - from;
    if (flatXZ)
        delta.y = 0.0f;
    return delta.NormalizeOrZero();
}

float32 ComputeDistance(const Mathematics::Vector3& a, const Mathematics::Vector3& b, bool flatXZ)
{
    Mathematics::Vector3 delta = b - a;
    if (flatXZ)
        delta.y = 0.0f;
    return delta.Length();
}

float32 ApplyEquation(EqsScoringEquation equation, const ResponseCurve& curve, float32 normalized)
{
    const float32 t = Math::Clamp01(normalized);
    switch (equation)
    {
    case EqsScoringEquation::Linear:
        return t;
    case EqsScoringEquation::InverseLinear:
        return 1.0f - t;
    case EqsScoringEquation::Square:
        return t * t;
    case EqsScoringEquation::InverseSquare:
    {
        const float32 inv = 1.0f - t;
        return inv * inv;
    }
    case EqsScoringEquation::CustomCurve:
        return Math::Clamp01(curve.Evaluate(t));
    }
    return t;
}

void PushCandidate(std::vector<EqsItem>& out,
                   const EqsGenerator& generator,
                   const EnvironmentQueryContext& context,
                   const Mathematics::Vector3& rawPosition,
                   uint32& nextIndex)
{
    EqsItem item;
    item.Position = rawPosition;
    item.CandidateIndex = nextIndex++;

    if (generator.ProjectToNavMesh && context.NavMeshValidCallback)
    {
        Mathematics::Vector3 projected;
        if (!context.NavMeshValidCallback(item.Position, projected))
            return;
        item.Position = projected;
        item.NavMeshValid = true;
    }

    out.push_back(item);
}

void GenerateCircleRing(const EqsGenerator& generator,
                        const EnvironmentQueryContext& context,
                        const Mathematics::Vector3& center,
                        std::vector<EqsItem>& out,
                        uint32& nextIndex)
{
    if (generator.IncludeCenter)
        PushCandidate(out, generator, context, center, nextIndex);

    const uint32 ringCount = std::max(generator.RingCount, 1u);
    const uint32 pointsPerRing = std::max(generator.PointsPerRing, 1u);
    const float32 inner = std::max(generator.InnerRadius, 0.0f);
    const float32 outer = std::max(generator.OuterRadius, inner);

    for (uint32 ring = 0; ring < ringCount; ++ring)
    {
        const float32 t = (ringCount > 1u) ? static_cast<float32>(ring) / static_cast<float32>(ringCount - 1u) : 1.0f;
        const float32 radius = Math::Lerp(inner, outer, t);
        for (uint32 p = 0; p < pointsPerRing; ++p)
        {
            const float32 angle = (kTwoPi * static_cast<float32>(p)) / static_cast<float32>(pointsPerRing);
            const Mathematics::Vector3 pos(center.x + std::sin(angle) * radius, center.y,
                                           center.z + std::cos(angle) * radius);
            PushCandidate(out, generator, context, pos, nextIndex);
        }
    }
}

void GenerateGrid(const EqsGenerator& generator,
                  const EnvironmentQueryContext& context,
                  const Mathematics::Vector3& center,
                  std::vector<EqsItem>& out,
                  uint32& nextIndex)
{
    const float32 halfExtent = std::max(generator.GridHalfExtent, 0.0f);
    const float32 spacing = std::max(generator.GridSpacing, kEpsilon);
    const int32 steps = static_cast<int32>(std::floor(halfExtent / spacing + 1.0e-4f));

    for (int32 z = -steps; z <= steps; ++z)
    {
        for (int32 x = -steps; x <= steps; ++x)
        {
            const Mathematics::Vector3 pos(center.x + static_cast<float32>(x) * spacing, center.y,
                                           center.z + static_cast<float32>(z) * spacing);
            PushCandidate(out, generator, context, pos, nextIndex);
        }
    }
}

Mathematics::Vector3 ResolveConeDirection(const EqsGenerator& generator, const EnvironmentQueryContext& context)
{
    switch (generator.ConeDirection)
    {
    case EqsConeDirection::ReferenceForward:
        return ResolveForwardXZ(context, generator.Center);
    case EqsConeDirection::TargetToQuerier:
        if (context.HasTarget)
            return DirectionBetween(context.TargetPosition, context.QuerierPosition, true);
        break;
    case EqsConeDirection::QuerierToTarget:
        if (context.HasTarget)
            return DirectionBetween(context.QuerierPosition, context.TargetPosition, true);
        break;
    }
    return ResolveForwardXZ(context, generator.Center);
}

void GenerateCone(const EqsGenerator& generator,
                  const EnvironmentQueryContext& context,
                  const Mathematics::Vector3& center,
                  std::vector<EqsItem>& out,
                  uint32& nextIndex)
{
    if (generator.IncludeCenter)
        PushCandidate(out, generator, context, center, nextIndex);

    const uint32 ringCount = std::max(generator.RingCount, 1u);
    const uint32 pointsPerRing = std::max(generator.PointsPerRing, 1u);
    const float32 inner = std::max(generator.InnerRadius, 0.0f);
    const float32 outer = std::max(generator.OuterRadius, inner);
    const float32 halfAngleRad = std::clamp(generator.ConeHalfAngleDegrees, 0.0f, 180.0f) * kDegToRad;

    const Mathematics::Vector3 forward = ResolveConeDirection(generator, context).NormalizeOr({0.0f, 0.0f, 1.0f});
    const float32 baseYaw = std::atan2(forward.x, forward.z);

    for (uint32 ring = 0; ring < ringCount; ++ring)
    {
        const float32 rt = (ringCount > 1u) ? static_cast<float32>(ring) / static_cast<float32>(ringCount - 1u) : 1.0f;
        const float32 radius = Math::Lerp(inner, outer, rt);
        for (uint32 p = 0; p < pointsPerRing; ++p)
        {
            const float32 offsetAngle = (pointsPerRing > 1u)
                                            ? Math::Lerp(-halfAngleRad, halfAngleRad,
                                                         static_cast<float32>(p) / static_cast<float32>(pointsPerRing - 1u))
                                            : 0.0f;
            const float32 angle = baseYaw + offsetAngle;
            const Mathematics::Vector3 pos(center.x + std::sin(angle) * radius, center.y,
                                           center.z + std::cos(angle) * radius);
            PushCandidate(out, generator, context, pos, nextIndex);
        }
    }
}

void GenerateCandidates(const EqsGenerator& generator,
                        const EnvironmentQueryContext& context,
                        std::vector<EqsItem>& out,
                        EqsReferencePoint& outPathOrigin,
                        bool& outHasPathCosts)
{
    out.clear();
    outHasPathCosts = false;
    outPathOrigin = generator.Center;

    Mathematics::Vector3 center = ResolvePosition(context, generator.Center);
    center.y += generator.VerticalOffset;
    uint32 nextIndex = 0u;

    switch (generator.Type)
    {
    case EqsGeneratorType::CircleRing:
        GenerateCircleRing(generator, context, center, out, nextIndex);
        break;
    case EqsGeneratorType::Grid:
        GenerateGrid(generator, context, center, out, nextIndex);
        break;
    case EqsGeneratorType::Cone:
        GenerateCone(generator, context, center, out, nextIndex);
        break;
    case EqsGeneratorType::PathReachable:
    {
        if (!context.PathReachableCallback)
            return;
        std::vector<EqsItem> rawCandidates;
        GenerateCircleRing(generator, context, center, rawCandidates, nextIndex);
        outHasPathCosts = true;
        for (EqsItem& candidate : rawCandidates)
        {
            float32 pathCost = 0.0f;
            if (!context.PathReachableCallback(center, candidate.Position, pathCost))
                continue;
            candidate.PathCost = pathCost;
            candidate.HasPathCost = true;
            out.push_back(candidate);
        }
        break;
    }
    }
}

struct EvaluatedTest
{
    float32 RawValue = 0.0f;
    float32 Score = 0.0f;
    bool PassedPrerequisite = true;
};

EvaluatedTest EvaluateTest(const EqsTest& test,
                           const EnvironmentQueryContext& context,
                           EqsItem& item,
                           EqsReferencePoint cachedPathOrigin,
                           bool hasCachedPathCosts)
{
    EvaluatedTest out;
    const Mathematics::Vector3 refPos = ResolvePosition(context, test.Reference);
    bool isBoolTest = false;

    switch (test.Type)
    {
    case EqsTestType::Distance:
        out.RawValue = ComputeDistance(refPos, item.Position, test.Use2DDistance);
        break;
    case EqsTestType::AngleDot:
    {
        Mathematics::Vector3 dirA;
        Mathematics::Vector3 dirB;
        switch (test.DotMode)
        {
        case EqsDotMode::QuerierForwardToCandidate:
            dirA = ResolveForwardXZ(context, EqsReferencePoint::Querier);
            dirB = DirectionBetween(context.QuerierPosition, item.Position, true);
            out.RawValue = (Mathematics::Vector3::Dot(dirA, dirB) + 1.0f) * 0.5f;
            break;
        case EqsDotMode::TargetForwardToCandidate:
            dirA = ResolveForwardXZ(context, EqsReferencePoint::Target);
            dirB = DirectionBetween(ResolvePosition(context, EqsReferencePoint::Target), item.Position, true);
            out.RawValue = (Mathematics::Vector3::Dot(dirA, dirB) + 1.0f) * 0.5f;
            break;
        case EqsDotMode::TargetToQuerierVsCandidate:
        {
            const Mathematics::Vector3 targetPos = ResolvePosition(context, EqsReferencePoint::Target);
            dirA = DirectionBetween(targetPos, context.QuerierPosition, true);
            dirB = DirectionBetween(targetPos, item.Position, true);
            out.RawValue = (Mathematics::Vector3::Dot(dirA, dirB) + 1.0f) * 0.5f;
            break;
        }
        case EqsDotMode::FlankPerpendicular:
        {
            dirA = ResolveForwardXZ(context, EqsReferencePoint::Target);
            dirB = DirectionBetween(ResolvePosition(context, EqsReferencePoint::Target), item.Position, true);
            out.RawValue = 1.0f - std::abs(Mathematics::Vector3::Dot(dirA, dirB));
            break;
        }
        case EqsDotMode::BehindTarget:
        {
            dirA = ResolveForwardXZ(context, EqsReferencePoint::Target);
            dirB = DirectionBetween(ResolvePosition(context, EqsReferencePoint::Target), item.Position, true);
            out.RawValue = (-Mathematics::Vector3::Dot(dirA, dirB) + 1.0f) * 0.5f;
            break;
        }
        }
        break;
    }
    case EqsTestType::LineOfSight:
    {
        isBoolTest = true;
        const Mathematics::Vector3 offset(0.0f, test.RayHeightOffset, 0.0f);
        const bool clear =
            context.LineOfSightCallback ? context.LineOfSightCallback(refPos + offset, item.Position + offset) : true;
        item.HasLineOfSight = clear;
        out.RawValue = clear ? 1.0f : 0.0f;
        out.PassedPrerequisite = clear;
        break;
    }
    case EqsTestType::CoverNormal:
    {
        const Mathematics::Vector3 threatPos =
            context.HasTarget ? context.TargetPosition : ResolvePosition(context, test.Reference);
        Mathematics::Vector3 coverNormal;
        const bool hasCover =
            context.CoverNormalCallback && context.CoverNormalCallback(item.Position, threatPos, coverNormal);
        if (hasCover)
        {
            const Mathematics::Vector3 normalizedCover = coverNormal.NormalizeOrZero();
            const Mathematics::Vector3 toThreat = DirectionBetween(item.Position, threatPos, true);
            item.HasCover = true;
            item.Normal = normalizedCover;
            out.RawValue = Math::Clamp01(Mathematics::Vector3::Dot(normalizedCover, toThreat));
            out.PassedPrerequisite = true;
        }
        else
        {
            item.HasCover = false;
            out.RawValue = 0.0f;
            out.PassedPrerequisite = false;
        }
        break;
    }
    case EqsTestType::HeightDelta:
    {
        const float32 delta = item.Position.y - refPos.y;
        out.RawValue = test.UseAbsoluteHeightDelta ? std::abs(delta) : delta;
        break;
    }
    case EqsTestType::NavMeshValidity:
    {
        isBoolTest = true;
        bool valid = true;
        if (context.NavMeshValidCallback)
        {
            Mathematics::Vector3 projected;
            valid = context.NavMeshValidCallback(item.Position, projected);
            if (valid && test.ProjectCandidate)
                item.Position = projected;
        }
        item.NavMeshValid = valid;
        out.RawValue = valid ? 1.0f : 0.0f;
        out.PassedPrerequisite = valid;
        break;
    }
    case EqsTestType::PathReachable:
    {
        bool reachable = false;
        float32 cost = 0.0f;
        if (hasCachedPathCosts && cachedPathOrigin == test.Reference && item.HasPathCost)
        {
            reachable = true;
            cost = item.PathCost;
        }
        else if (context.PathReachableCallback)
        {
            reachable = context.PathReachableCallback(refPos, item.Position, cost);
            if (reachable)
            {
                item.PathCost = cost;
                item.HasPathCost = true;
            }
        }
        out.PassedPrerequisite = reachable;
        if (test.MaxValue > test.MinValue)
        {
            out.RawValue = reachable ? cost : test.MaxValue;
        }
        else
        {
            isBoolTest = true;
            out.RawValue = reachable ? 1.0f : 0.0f;
        }
        break;
    }
    }

    float32 normalized = 0.0f;
    if (isBoolTest)
    {
        normalized = out.RawValue;
    }
    else if (test.MaxValue > test.MinValue)
    {
        normalized = Math::Clamp01((out.RawValue - test.MinValue) / (test.MaxValue - test.MinValue));
    }
    else
    {
        normalized = Math::Clamp01(out.RawValue);
    }

    float32 score = ApplyEquation(test.Equation, test.CustomCurve, normalized);
    if (test.InvertScore)
        score = 1.0f - score;
    if (test.Type == EqsTestType::PathReachable && !out.PassedPrerequisite)
        score = 0.0f;
    out.Score = Math::Clamp01(score);
    return out;
}

} // namespace

EqsQueryResult EnvironmentQuery::Execute(const EqsQuery& query, const EnvironmentQueryContext& context)
{
    EqsQueryResult result;
    std::vector<EqsItem> candidates;
    EqsReferencePoint cachedPathOrigin = query.Generator.Center;
    bool hasCachedPathCosts = false;
    GenerateCandidates(query.Generator, context, candidates, cachedPathOrigin, hasCachedPathCosts);
    result.GeneratedCount = static_cast<uint32>(candidates.size());

    float32 totalPositiveWeight = 0.0f;
    for (const EqsTest& test : query.Tests)
    {
        if (test.FilterMode != EqsFilterMode::FilterOnly && test.Weight > 0.0f)
            totalPositiveWeight += test.Weight;
    }

    for (EqsItem& item : candidates)
    {
        float32 weightedSum = 0.0f;
        bool filtered = false;

        for (const EqsTest& test : query.Tests)
        {
            const EvaluatedTest evaluated = EvaluateTest(test, context, item, cachedPathOrigin, hasCachedPathCosts);
            const bool doesFilter = test.FilterMode == EqsFilterMode::FilterOnly ||
                                    test.FilterMode == EqsFilterMode::FilterAndScore;
            if (doesFilter)
            {
                if (test.Type == EqsTestType::PathReachable && !evaluated.PassedPrerequisite)
                {
                    filtered = true;
                    break;
                }
                const float32 valueToCheck = test.FilterRawValue ? evaluated.RawValue : evaluated.Score;
                if (valueToCheck < test.FilterMin || valueToCheck > test.FilterMax)
                {
                    filtered = true;
                    break;
                }
            }

            if (test.FilterMode != EqsFilterMode::FilterOnly && test.Weight > 0.0f)
                weightedSum += evaluated.Score * test.Weight;
        }

        item.FilteredOut = filtered;
        if (!filtered)
        {
            item.Score = (totalPositiveWeight > kEpsilon) ? (weightedSum / totalPositiveWeight) : 1.0f;
            ++result.SurvivingCount;
        }
        else
        {
            item.Score = 0.0f;
        }
    }

    const Mathematics::Vector3 querierPos = context.QuerierPosition;
    std::stable_sort(candidates.begin(), candidates.end(),
                     [&querierPos](const EqsItem& a, const EqsItem& b) {
                         if (a.FilteredOut != b.FilteredOut)
                             return !a.FilteredOut;
                         if (std::abs(a.Score - b.Score) > kScoreTieEpsilon)
                             return a.Score > b.Score;
                         const float32 distA = (a.Position - querierPos).LengthSquared();
                         const float32 distB = (b.Position - querierPos).LengthSquared();
                         if (std::abs(distA - distB) > kScoreTieEpsilon)
                             return distA < distB;
                         return a.CandidateIndex < b.CandidateIndex;
                     });

    if (!query.IncludeFilteredInResult)
    {
        std::erase_if(candidates, [](const EqsItem& item) { return item.FilteredOut; });
    }

    uint32 limit = 0u;
    switch (query.SelectionMode)
    {
    case EqsSelectionMode::Best:
        limit = 1u;
        break;
    case EqsSelectionMode::TopK:
        limit = query.MaxResults;
        break;
    case EqsSelectionMode::All:
        limit = 0u;
        break;
    }

    if (limit > 0u && candidates.size() > limit)
    {
        if (!query.IncludeFilteredInResult)
        {
            candidates.resize(limit);
        }
        else
        {
            // Keep top-K surviving items plus filtered items when debugging.
            std::vector<EqsItem> trimmed;
            trimmed.reserve(candidates.size());
            uint32 kept = 0u;
            for (const EqsItem& item : candidates)
            {
                if (!item.FilteredOut)
                {
                    if (kept >= limit)
                        continue;
                    ++kept;
                }
                trimmed.push_back(item);
            }
            candidates = std::move(trimmed);
        }
    }

    result.Items = std::move(candidates);
    return result;
}

} // namespace GameEngine::AI
