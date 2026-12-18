#pragma once

#include "LevelDesign/PlacementView.h"
#include "Mathematics/Geometry.h"

namespace GameEngine::LevelDesign
{

struct SceneLintBounds
{
    std::string Id;
    Mathematics::AABB Bounds;
};

enum class SceneBoundsIssueKind
{
    Overlap,
    Unsupported,
};

struct SceneBoundsIssue
{
    SceneBoundsIssueKind Kind;
    std::size_t Object;
    std::size_t Other;
    /// Minimum AABB penetration or distance above the nearest candidate support, in meters.
    float Measurement;
};

struct SceneBoundsLintOptions
{
    float OverlapTolerance = 0.02f;
    float SupportTolerance = 0.1f;
    float Ground = 0.0f;
    bool CheckSupport = true;
    std::size_t MaxIssues = 200;
};

struct SceneBoundsLintResult
{
    std::vector<SceneBoundsIssue> Issues;
    std::size_t TotalIssues = 0;
};

/// Find intersecting bounds and candidates with no support near their bottom face. Bounds share +Y up.
SceneBoundsLintResult LintSceneBounds(std::span<const SceneLintBounds> objects, const SceneBoundsLintOptions& options);

/// Sample camera coverage of the same axis-aligned bounds used in lint.
std::optional<PlacementView> InspectSceneBounds(std::span<const SceneLintBounds> objects, const PlacementCamera& camera);

} // namespace GameEngine::LevelDesign
