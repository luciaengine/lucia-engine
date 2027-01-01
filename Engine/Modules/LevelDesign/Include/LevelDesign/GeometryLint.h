#pragma once

#include "LevelDesign/PolyMesh.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace GameEngine::LevelDesign
{

/// A single triangle with material/appearance metadata used by headless geometry linters.
struct LintTriangle
{
    std::array<Mathematics::Vector3, 3> Positions{};
    uint32 MaterialSlot = 0;
    uint32 ColorRgba = 0xFFFFFFFFu;
    uint32 SourceId = 0;
};

/// Extract triangles from a PolyMesh using simple fan triangulation of each face.
std::vector<LintTriangle> ExtractLintTriangles(
    const PolyMesh& mesh,
    uint32 sourceId,
    const Mathematics::Matrix4x4& transform = Mathematics::Matrix4x4::Identity());

/// Extract triangles from a built LevelMesh.
std::vector<LintTriangle> ExtractLintTriangles(
    const BuiltLevelMesh& mesh,
    uint32 sourceId,
    const Mathematics::Matrix4x4& transform = Mathematics::Matrix4x4::Identity());

// ---------------------------------------------------------------------------
// Z-fighting linter
// ---------------------------------------------------------------------------

struct ZFightClash
{
    Mathematics::Vector3 Centroid{};
    Mathematics::Vector3 Normal{};
    float OverlapArea = 0.0f;
    float PlaneGap = 0.0f;
    std::array<uint32, 2> Triangles{};
    std::array<uint32, 2> Sources{};
    /// True when both faces share the same material slot and vertex color (redundant overdraw rather than flicker).
    bool SameLook = false;
};

struct ZFightLintOptions
{
    float MaxPlaneGap = 0.004f;
    float MinOverlapArea = 1e-3f;
    float MinNormalAlignment = 0.999f;
    /// Downward-facing triangles whose vertices all lie at or below this height are ignored.
    float HiddenBelowY = -std::numeric_limits<float>::infinity();
    /// Skip clashes whose centroid lies inside a closed solid shell.
    bool IgnoreBuried = true;
    std::size_t MaxClashes = 256;
};

struct ZFightLintResult
{
    std::vector<ZFightClash> Clashes;
    std::size_t TotalClashes = 0;

    std::size_t VisibleClashCount() const;
    std::size_t SameLookClashCount() const;
    bool IsClean() const { return VisibleClashCount() == 0; }
};

/// Detect overlapping coplanar same-facing triangles that compete in the depth buffer.
ZFightLintResult FindZFighting(
    std::span<const LintTriangle> triangles,
    const ZFightLintOptions& options = {});

// ---------------------------------------------------------------------------
// Inside-out closed body linter
// ---------------------------------------------------------------------------

struct InsideOutBodyIssue
{
    uint32 SourceId = 0;
    uint32 TriangleCount = 0;
    double SignedVolume = 0.0;
    Mathematics::Vector3 Centroid{};
};

struct InsideOutLintOptions
{
    float MinAbsVolume = 1e-5f;
    /// When true, negative-volume closed shells enclosed by a larger positive shell of the same SourceId are allowed.
    bool AllowEnclosedHollows = true;
};

struct InsideOutLintResult
{
    std::vector<InsideOutBodyIssue> Issues;
    bool IsClean() const { return Issues.empty(); }
};

/// Detect closed, edge-connected shells whose face winding yields a negative signed volume.
InsideOutLintResult FindInsideOutBodies(
    std::span<const LintTriangle> triangles,
    const InsideOutLintOptions& options = {});

// ---------------------------------------------------------------------------
// Turned-over open surface linter
// ---------------------------------------------------------------------------

struct TurnedOverSurfaceIssue
{
    uint32 TriangleIndex = 0;
    uint32 SourceId = 0;
    Mathematics::Vector3 Centroid{};
    Mathematics::Vector3 Normal{};
    float Area = 0.0f;
};

struct TurnedOverLintOptions
{
    float MinDownwardDot = 0.35f;
    float MinArea = 1e-4f;
    float RayMaxDistance = 1000.0f;
    std::size_t MaxIssues = 256;
};

struct TurnedOverLintResult
{
    std::vector<TurnedOverSurfaceIssue> Issues;
    std::size_t TotalIssues = 0;
    bool IsClean() const { return TotalIssues == 0; }
};

/// Detect open downward-facing triangles with no same-source surface overhead along +Y.
TurnedOverLintResult FindTurnedOverSurfaces(
    std::span<const LintTriangle> triangles,
    const TurnedOverLintOptions& options = {});

// ---------------------------------------------------------------------------
// Seen-from-behind backface linter
// ---------------------------------------------------------------------------

struct SeenFromBehindIssue
{
    uint32 TriangleIndex = 0;
    uint32 SourceId = 0;
    uint32 HitCount = 0;
    std::size_t FirstEyeIndex = 0;
    Mathematics::Vector3 HitPoint{};
    Mathematics::Vector3 Normal{};
};

struct SeenFromBehindLintOptions
{
    uint32 RaysPerEye = 256;
    float MaxDistance = 64.0f;
    float MinBackfaceDot = 1e-3f;
    std::size_t MaxIssues = 256;
};

struct SeenFromBehindLintResult
{
    std::vector<SeenFromBehindIssue> Issues;
    std::size_t TotalIssues = 0;
    bool IsClean() const { return TotalIssues == 0; }
};

/// Cast deterministic sphere rays from eye points and flag closest-hit triangles facing away from the viewer.
SeenFromBehindLintResult FindSeenFromBehind(
    std::span<const LintTriangle> triangles,
    std::span<const Mathematics::Vector3> eyePoints,
    const SeenFromBehindLintOptions& options = {});

} // namespace GameEngine::LevelDesign
