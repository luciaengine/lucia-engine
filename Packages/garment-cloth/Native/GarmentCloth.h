#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Physics/ClothCollision.h"
#include "Physics/ClothVbdSolver.h"

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace GameEngine::GarmentCloth
{

using Mathematics::Quaternion;
using Mathematics::Vector2;
using Mathematics::Vector3;

inline constexpr std::uint32_t kMaxBonesPerVertex = 4u;
inline constexpr std::uint32_t kMaxHandlesPerVertex = 4u;
inline constexpr std::uint32_t kMaxProxyTrianglesPerVertex = 3u;

enum class GarmentPreset : std::uint8_t
{
    PanelSkirt = 0,
    TunicCape = 1,
    FlowingBanner = 2,
    TailoredSleeve = 3
};

struct VertexBoneWeights
{
    std::array<std::uint16_t, kMaxBonesPerVertex> BoneIndices{};
    std::array<float, kMaxBonesPerVertex> Weights{};

    void Normalize();
};

/// Render-resolution garment mesh with bone weights for skin-aware cloth rig building.
struct GarmentMesh
{
    std::vector<Vector3> Positions;
    std::vector<Vector3> Normals;
    std::vector<Vector2> UVs;
    std::vector<std::uint32_t> Indices;
    std::vector<VertexBoneWeights> BoneWeights;
    /// Vertices flagged as pinned to the body/garment seam (e.g. waistband or collar).
    std::vector<bool> Pinned;

    std::uint32_t GetVertexCount() const { return static_cast<std::uint32_t>(Positions.size()); }
    std::uint32_t GetTriangleCount() const { return static_cast<std::uint32_t>(Indices.size() / 3u); }
    void RecomputeNormals();
};

// -----------------------------------------------------------------------------
// 1. Automatic Cloth Rig Building
// -----------------------------------------------------------------------------

struct ClothRigSettings
{
    std::uint32_t TargetHandleCount = 24u;
    /// Relative importance of bone-weight distance during farthest-point sampling.
    float BoneWeightMetricScale = 0.65f;
    /// Relative importance of surface normal / patch-shape distance during sampling.
    float PatchNormalMetricScale = 0.25f;
    /// Smoothness exponent for handle binding weights.
    float BindingFalloffSharpness = 2.0f;

    bool operator==(const ClothRigSettings&) const = default;
    void Sanitize();
};

struct VertexHandleBinding
{
    std::array<std::uint32_t, kMaxHandlesPerVertex> HandleIndices{};
    std::array<float, kMaxHandlesPerVertex> Weights{};
    std::uint32_t Count = 0u;
};

struct ClothRig
{
    /// Indices into the source GarmentMesh selected via skin-aware farthest-point sampling.
    std::vector<std::uint32_t> HandleSourceVertices;
    std::vector<Vector3> HandleRestPositions;
    std::vector<Vector3> HandleRestNormals;
    std::vector<VertexBoneWeights> HandleBoneWeights;
    std::vector<bool> HandlePinned;
    /// Sparse proxy net triangles indexed into handle space [0, HandleCount).
    std::vector<std::uint32_t> ProxyIndices;
    /// Per-render-vertex bindings to up to 4 nearest handles (weights normalized to sum to 1).
    std::vector<VertexHandleBinding> VertexBindings;
    float MinHandleSpacing = 0.0f;
    float MeanHandleSpacing = 0.0f;

    std::uint32_t GetHandleCount() const { return static_cast<std::uint32_t>(HandleRestPositions.size()); }
    std::uint32_t GetProxyTriangleCount() const { return static_cast<std::uint32_t>(ProxyIndices.size() / 3u); }
};

/// Skin-aware farthest-point sampling over a garment mesh (using bone weights and patch shape)
/// and normalized binding of each render vertex to up to 4 handles.
ClothRig BuildAutomaticClothRig(const GarmentMesh& garment, const ClothRigSettings& settings);

// -----------------------------------------------------------------------------
// 2. Cloth Proxy Mesh Skinning
// -----------------------------------------------------------------------------

struct ProxyTriangleInfluence
{
    std::uint32_t TriangleIndex = 0u;
    float BaryU = 1.0f;
    float BaryV = 0.0f;
    float BaryW = 0.0f;
    /// Rest offset from closest point on triangle expressed in the triangle's orthonormal frame.
    Vector3 LocalPositionOffset{};
    /// Rest render-vertex normal expressed in the triangle's orthonormal frame.
    Vector3 LocalNormal{};
    float Weight = 0.0f;
};

struct ProxyVertexBinding
{
    std::array<ProxyTriangleInfluence, kMaxProxyTrianglesPerVertex> Influences{};
    std::uint32_t Count = 0u;
};

struct ProxyMeshSkinningBinding
{
    std::vector<Vector3> RestProxyPositions;
    std::vector<std::uint32_t> ProxyIndices;
    std::vector<ProxyVertexBinding> VertexBindings;
};

/// Binds every render vertex at rest to up to 3 triangles of a sparse simulated handle net.
ProxyMeshSkinningBinding BindMeshToProxy(std::span<const Vector3> renderRestPositions,
                                         std::span<const Vector3> renderRestNormals,
                                         std::span<const Vector3> proxyRestPositions,
                                         std::span<const std::uint32_t> proxyIndices);

/// Deforms render vertex positions and normals from deformed proxy triangles using
/// weighted orthonormal-frame interpolation (exact at rest and under rigid transforms).
void DeformMeshFromProxy(const ProxyMeshSkinningBinding& binding,
                         std::span<const Vector3> deformedProxyPositions,
                         std::vector<Vector3>& outPositions,
                         std::vector<Vector3>& outNormals);

// -----------------------------------------------------------------------------
// 3. Hand-Cloth Interaction Probes
// -----------------------------------------------------------------------------

struct HandClothProbe
{
    std::uint32_t BoneIndex = 0u;
    Vector3 LocalOffset{};
    Vector3 Center{};
    /// Outward-from-body unit direction; nearby cloth handles are pushed strictly opposite (-OutwardFromBodyDirection).
    Vector3 OutwardFromBodyDirection{0.0f, 0.0f, 1.0f};
    float Radius = 0.16f;
    float Strength = 0.85f;
    float MaxPushDistance = 0.12f;
    bool Enabled = true;
};

struct HandProbePushResult
{
    std::uint32_t AffectedHandleCount = 0u;
    float TotalDisplacement = 0.0f;
    float MaxDisplacement = 0.0f;
};

/// Updates a probe's world center and outward direction from a skeleton bone pose.
void UpdateHandProbeFromBonePose(HandClothProbe& probe,
                                 const Vector3& bonePosition,
                                 const Quaternion& boneRotation,
                                 const Vector3& localOutwardDirection);

/// Pushes cloth handles within active probes strictly toward the body (along -OutwardFromBodyDirection).
HandProbePushResult ApplyHandClothProbes(std::span<const HandClothProbe> probes,
                                         std::span<const std::uint8_t> pinnedHandles,
                                         std::span<Vector3> handlePositions);

// -----------------------------------------------------------------------------
// 4. Sewing Pattern Triangulation (PSLG + CDT + Ruppert Interior Refinement)
// -----------------------------------------------------------------------------

struct PatternSegment
{
    Vector2 Start{};
    Vector2 End{};
    bool IsBoundary = false;
};

struct SewingPattern
{
    /// Counter-clockwise outer boundary polygon.
    std::vector<Vector2> Boundary;
    /// Optional internal seam/dart segments (may intersect each other or the boundary).
    std::vector<PatternSegment> InternalSegments;
};

struct PatternTriangulationSettings
{
    float MinAngleDegrees = 20.0f;
    float MaxArea = 0.08f;
    std::uint32_t MaxSteinerPoints = 200u;
    double MergeTolerance = 1.0e-6;
    bool EnableRefinement = true;

    bool operator==(const PatternTriangulationSettings&) const = default;
    void Sanitize();
};

struct PatternTriangulationResult
{
    std::vector<Vector2> Vertices;
    /// Index triples guaranteed CCW for every valid triangle.
    std::vector<std::uint32_t> Indices;
    /// Planarized constraint subsegments after intersection splitting.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> ConstraintEdges;
    std::uint32_t SplitSegmentCount = 0u;
    std::uint32_t SteinerPointCount = 0u;
    std::uint32_t InvertedTriangleCount = 0u;
    float MinAngleDegrees = 0.0f;
    float MaxArea = 0.0f;

    std::uint32_t GetTriangleCount() const { return static_cast<std::uint32_t>(Indices.size() / 3u); }
};

/// Robust exact-sign 2D orientation predicate (> 0 CCW, < 0 CW, == 0 collinear).
double RobustOrient2D(const Vector2& a, const Vector2& b, const Vector2& c);

/// Robust exact-sign 2D incircle predicate (> 0 inside circumcircle of CCW (a,b,c), < 0 outside, == 0 cocircular).
double RobustInCircle2D(const Vector2& a, const Vector2& b, const Vector2& c, const Vector2& d);

/// Splits intersecting pattern segments into a planar straight-line graph, computes a
/// constrained Delaunay triangulation inside the cloth boundary, and runs Ruppert-style
/// refinement on interior faces only.
PatternTriangulationResult TriangulateSewingPattern(const SewingPattern& pattern,
                                                    const PatternTriangulationSettings& settings);

// -----------------------------------------------------------------------------
// Garment Cloth Package Settings, Presets & Live Simulation
// -----------------------------------------------------------------------------

struct GarmentClothSettings
{
    GarmentPreset Preset = GarmentPreset::PanelSkirt;
    std::uint32_t HandleCount = 24u;
    std::uint32_t VbdIterations = 8u;
    float StretchStiffness = 750.0f;
    float ContactRadius = 0.025f;
    float PatternMinAngleDegrees = 20.0f;
    float PatternMaxArea = 0.08f;
    bool IncludeDartSeams = true;
    bool EnableHandProbe = true;
    float HandProbeStrength = 0.85f;

    bool operator==(const GarmentClothSettings&) const = default;
    void Sanitize();
};

struct GarmentClothTelemetry
{
    std::uint32_t RenderVertexCount = 0u;
    std::uint32_t RenderTriangleCount = 0u;
    std::uint32_t HandleCount = 0u;
    std::uint32_t ProxyTriangleCount = 0u;
    std::uint32_t PatternTriangleCount = 0u;
    std::uint32_t PatternSteinerPoints = 0u;
    std::uint32_t PatternSplitSegments = 0u;
    std::uint32_t PatternInvertedTriangles = 0u;
    std::uint32_t VbdColorBatches = 0u;
    std::uint32_t VbdIterations = 0u;
    std::uint32_t ActiveBarrierContacts = 0u;
    std::uint32_t HandProbeAffectedHandles = 0u;
    float TotalEnergy = 0.0f;
    float PatternMinAngleDegrees = 0.0f;
};

const char* GarmentPresetLabel(GarmentPreset preset);
GarmentMesh BuildGarmentPreset(GarmentPreset preset);
SewingPattern BuildSewingPatternPreset(GarmentPreset preset, bool includeDartSeams);

/// Self-contained garment cloth runtime combining automatic rig building, proxy skinning,
/// VBD handle simulation, hand-cloth interaction probes, and pattern triangulation telemetry.
class GarmentClothSession
{
public:
    void Rebuild(const GarmentClothSettings& settings);
    void StepSimulation(float deltaTime);

    const GarmentClothSettings& GetSettings() const { return m_Settings; }
    const GarmentMesh& GetRenderMesh() const { return m_RenderMesh; }
    const ClothRig& GetRig() const { return m_Rig; }
    const ProxyMeshSkinningBinding& GetProxyBinding() const { return m_ProxyBinding; }
    const PatternTriangulationResult& GetPatternResult() const { return m_PatternResult; }
    const std::vector<Vector3>& GetDeformedPositions() const { return m_DeformedPositions; }
    const std::vector<Vector3>& GetDeformedNormals() const { return m_DeformedNormals; }
    const Physics::ClothVbdSolver& GetSolver() const { return m_Solver; }
    const GarmentClothTelemetry& GetTelemetry() const { return m_Telemetry; }

private:
    GarmentClothSettings m_Settings{};
    GarmentMesh m_RenderMesh{};
    ClothRig m_Rig{};
    ProxyMeshSkinningBinding m_ProxyBinding{};
    PatternTriangulationResult m_PatternResult{};
    Physics::ClothVbdSolver m_Solver{};
    std::vector<Vector3> m_DeformedPositions;
    std::vector<Vector3> m_DeformedNormals;
    HandClothProbe m_HandProbe{};
    float m_TimeSeconds = 0.0f;
    GarmentClothTelemetry m_Telemetry{};
};

} // namespace GameEngine::GarmentCloth
