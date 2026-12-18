#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <span>
#include <string>
#include <vector>

namespace GameEngine::LevelDesign
{

enum class PlacementRelation
{
    On,
    Against,
    Facing,
    Ground,
    Span,
    Clearance,
    GearRatio,
};

struct PlacementObject
{
    std::string Id;
    Mathematics::Vector3 Position;
    Mathematics::Quaternion Rotation;
    Mathematics::Vector3 HalfExtents;
    bool Pinned = false;
};

struct PlacementConstraint
{
    PlacementRelation Relation = PlacementRelation::Ground;
    std::string Object;
    std::string Target;
    std::string EndTarget;
    /// Ground plane point, Facing point without a target, or offset from an On or Against face.
    /// Against uses only the part of the offset along the normal.
    Mathematics::Vector3 Point;
    /// World-space face direction. Zero selects +Y for Ground/On and +Z for Against.
    Mathematics::Vector3 Normal;
    float Gap = 0.0f;
    /// GearRatio only. Read the target's principal world-axis twist and apply ratio * twist + phase.
    float GearRatio = 1.0f;
    float GearPhase = 0.0f;
    Mathematics::Vector3 GearAxis{0.0f, 1.0f, 0.0f};
};

struct PlacementExclusion
{
    std::string Id;
    Mathematics::Vector3 Min;
    Mathematics::Vector3 Max;
};

enum class PlacementIssueKind
{
    InvalidInput,
    DependencyCycle,
    Unsatisfied,
    ExclusionOverlap,
};

struct PlacementIssue
{
    PlacementIssueKind Kind;
    std::string Object;
    std::string Target;
    std::string Message;
    /// Distance in world units, or radians for a Facing or GearRatio residual.
    float Error = 0.0f;
};

struct PlacementResult
{
    std::vector<PlacementObject> Objects;
    std::vector<PlacementIssue> Issues;
};

/// Resolve world-space placement, then measure residuals and exclusion penetration.
PlacementResult SolvePlacement(
    std::span<const PlacementObject> objects,
    std::span<const PlacementConstraint> constraints,
    std::span<const PlacementExclusion> exclusions = {},
    float tolerance = 0.001f);

} // namespace GameEngine::LevelDesign
