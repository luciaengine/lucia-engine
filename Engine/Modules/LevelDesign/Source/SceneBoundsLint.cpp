#include "LevelDesign/SceneBoundsLint.h"

#include <algorithm>
#include <numeric>

namespace GameEngine::LevelDesign
{
namespace
{
float IntervalOverlap(float minA, float maxA, float minB, float maxB)
{
    return std::min(maxA, maxB) - std::max(minA, minB);
}

void IncludeSupport(const Mathematics::AABB& object, const Mathematics::AABB& candidate,
                    float tolerance, float& smallestGap)
{
    const float gap = object.min.y - candidate.max.y;
    if (gap >= -tolerance)
        smallestGap = std::min(smallestGap, std::abs(gap));
}

void Report(SceneBoundsLintResult& result, std::size_t limit, const SceneBoundsIssue& issue)
{
    ++result.TotalIssues;
    if (result.Issues.size() < limit)
        result.Issues.push_back(issue);
}
} // namespace

SceneBoundsLintResult LintSceneBounds(std::span<const SceneLintBounds> objects, const SceneBoundsLintOptions& options)
{
    SceneBoundsLintResult result;
    std::vector<std::size_t> order(objects.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [objects](std::size_t a, std::size_t b)
    {
        return objects[a].Bounds.min.x < objects[b].Bounds.min.x;
    });

    std::vector<float> gaps;
    if (options.CheckSupport)
    {
        gaps.reserve(objects.size());
        for (const auto& object : objects)
            gaps.push_back(std::max(0.0f, object.Bounds.min.y - options.Ground));
    }

    for (std::size_t i = 0; i < order.size(); ++i)
    {
        const auto first = order[i];
        const auto& a = objects[first].Bounds;
        for (std::size_t j = i + 1; j < order.size(); ++j)
        {
            const auto second = order[j];
            const auto& b = objects[second].Bounds;
            if (b.min.x >= a.max.x)
                break;
            const float depthZ = IntervalOverlap(a.min.z, a.max.z, b.min.z, b.max.z);
            if (depthZ <= 0.0f)
                continue;
            const float depthX = IntervalOverlap(a.min.x, a.max.x, b.min.x, b.max.x);
            if (depthX <= 0.0f)
                continue;
            const float depthY = IntervalOverlap(a.min.y, a.max.y, b.min.y, b.max.y);
            const float depth = std::min({depthX, depthY, depthZ});
            if (depth > options.OverlapTolerance)
                Report(result, options.MaxIssues, {SceneBoundsIssueKind::Overlap, first, second, depth});
            if (options.CheckSupport)
            {
                IncludeSupport(a, b, options.SupportTolerance, gaps[first]);
                IncludeSupport(b, a, options.SupportTolerance, gaps[second]);
            }
        }
    }

    for (std::size_t i = 0; i < gaps.size(); ++i)
        if (gaps[i] > options.SupportTolerance)
            Report(result, options.MaxIssues, {SceneBoundsIssueKind::Unsupported, i, i, gaps[i]});
    return result;
}

std::optional<PlacementView> InspectSceneBounds(std::span<const SceneLintBounds> objects, const PlacementCamera& camera)
{
    std::vector<PlacementObject> poses;
    poses.reserve(objects.size());
    for (const auto& object : objects)
    {
        const auto extents = (object.Bounds.max - object.Bounds.min) * 0.5f;
        poses.push_back({object.Id, object.Bounds.min + extents, {}, extents, true});
    }
    return InspectPlacement(poses, camera);
}

} // namespace GameEngine::LevelDesign
