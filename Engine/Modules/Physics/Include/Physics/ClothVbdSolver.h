#pragma once

#include "Physics/PhysicsTypes.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Physics
{

/// Parameters for the Vertex Block Descent (VBD) implicit-Euler cloth solver
/// with offset geometric contact barriers and conservative motion balls.
struct ClothVbdSettings
{
    uint32 Cols = 8;
    uint32 Rows = 8;
    float32 Width = 1.0f;
    float32 Height = 1.0f;
    float32 TotalMass = 1.0f;

    float32 StretchStiffness = 800.0f;
    float32 ShearStiffness = 400.0f;
    float32 BendStiffness = 80.0f;
    /// Lagged Rayleigh damping coefficient applied to each incident spring Hessian.
    float32 RayleighDamping = 0.015f;

    uint32 Substeps = 2;
    uint32 IterationsPerSubstep = 8;
    uint32 MaxBacktrackSteps = 6;
    float32 BacktrackEnergyTolerance = 1.0e-6f;

    /// Offset geometric contact radius r (barrier energy is active for distance d < r).
    float32 ContactRadius = 0.025f;
    /// C2 repulsive barrier stiffness inside contact radius r.
    float32 ContactStiffness = 500.0f;
    /// Conservative motion ball factor gamma in (0, 1): ball radius = gamma * nearest distance.
    float32 MotionBallGamma = 0.4f;
    /// Safety offset subtracted from nearest contact distance before scaling by gamma.
    float32 ContactSafetyMargin = 1.0e-4f;
    /// Enable vertex-triangle and edge-edge offset geometric contact detection and barriers.
    bool EnableGeometricContact = true;
    /// Regularization added to each 3x3 vertex Hessian diagonal to guarantee SPD conditioning.
    float32 HessianRegularization = 1.0e-5f;
};

struct ClothVbdSpring
{
    uint32 VertexA = 0;
    uint32 VertexB = 0;
    float32 RestLength = 0.0f;
    float32 Stiffness = 0.0f;
};

enum class ClothContactKind : uint8
{
    VertexTriangle = 0,
    EdgeEdge = 1
};

/// Offset geometric contact pair detected between non-adjacent cloth primitives.
struct ClothContactPair
{
    ClothContactKind Kind = ClothContactKind::VertexTriangle;
    /// For VertexTriangle: {v, triA, triB, triC}. For EdgeEdge: {e0A, e0B, e1A, e1B}.
    uint32 Indices[4]{0u, 0u, 0u, 0u};
    /// Signed participation weights for each index summing to 0.
    float32 Weights[4]{0.0f, 0.0f, 0.0f, 0.0f};
    /// Unit contact normal pointing from primitive B toward primitive A.
    Vector3 Normal{0.0f, 1.0f, 0.0f};
    float32 Distance = 0.0f;
};

struct ClothBarrierEvaluation
{
    float32 Energy = 0.0f;
    float32 FirstDerivative = 0.0f;
    float32 SecondDerivative = 0.0f;
};

struct ClothVbdTelemetry
{
    uint32 ColorBatchCount = 0;
    uint32 TotalIterations = 0;
    uint32 VertexTriangleContactCount = 0;
    uint32 EdgeEdgeContactCount = 0;
    uint32 ActiveBarrierCount = 0;
    uint32 BacktrackCount = 0;
    float32 InitialEnergy = 0.0f;
    float32 FinalEnergy = 0.0f;
    float32 MinContactDistance = 0.0f;
    float32 MinMotionBallRadius = 0.0f;
};

struct ClothVbdColoring
{
    std::vector<uint32> VertexColors;
    std::vector<std::vector<uint32>> Batches;
};

/// Evaluates the C2 log-barrier energy and its first two derivatives wrt distance d.
/// Strictly zero with zero first/second derivatives for d >= contactRadius.
ClothBarrierEvaluation EvaluateOffsetBarrier(float32 distance, float32 contactRadius, float32 stiffness);

/// Computes the conservative motion ball radius gamma * max(nearestDistance - safetyMargin, 0).
float32 ComputeMotionBallRadius(float32 nearestDistance, float32 gamma, float32 safetyMargin = 1.0e-4f);

/// Solves a symmetric positive-definite 3x3 linear system A * x = b using LDL^T / Cholesky.
/// Returns false if matrix A is not positive definite even after regularization.
bool SolveSymmetric3x3(const float32 a[3][3], const float32 b[3], float32 outX[3]);

/// Computes conflict-free graph-colored batches over free vertices given spring edges.
/// Two vertices in the same batch never share an edge in `springs`.
ClothVbdColoring ComputeVbdGraphColoring(uint32 vertexCount,
                                         std::span<const float32> masses,
                                         std::span<const ClothVbdSpring> springs);

/// Detects non-adjacent vertex-triangle and edge-edge proximity pairs within `queryRadius`.
void DetectOffsetContactPairs(std::span<const Vector3> positions,
                              std::span<const uint32> triangleIndices,
                              float32 queryRadius,
                              std::vector<ClothContactPair>& outPairs,
                              uint32* outVertexTriangleCount = nullptr,
                              uint32* outEdgeEdgeCount = nullptr);

/// Implicit-Euler cloth solver using Vertex Block Descent (VBD):
/// - Conflict-free graph-colored vertex batches
/// - Per-vertex 3x3 SPD linear solve
/// - Lagged Rayleigh damping
/// - Offset geometric contact (vertex-triangle & edge-edge) with C2 barriers
/// - Conservative motion balls (radius = gamma * nearest distance)
/// - Energy-checked backtracking line search
class ClothVbdSolver
{
public:
    void InitializeGrid(const ClothVbdSettings& settings, const Vector3& origin = Vector3{});

    void InitializeCustomMesh(std::span<const Vector3> positions,
                              std::span<const uint32> triangleIndices,
                              std::span<const float32> masses,
                              const ClothVbdSettings& settings);

    void SetSettings(const ClothVbdSettings& settings);
    const ClothVbdSettings& GetSettings() const { return m_Settings; }

    void PinVertex(uint32 index, bool pinned);
    void SetVertexPosition(uint32 index, const Vector3& position, bool clearVelocity = true);
    bool IsVertexPinned(uint32 index) const;

    void Step(float32 deltaTime, const Vector3& gravity, const Vector3& externalAcceleration = Vector3{});

    float32 ComputeTotalEnergy(float32 substepDt, const Vector3& gravity) const;
    void RecomputeNormals();

    uint32 GetVertexCount() const { return static_cast<uint32>(m_Positions.size()); }
    uint32 GetTriangleCount() const { return static_cast<uint32>(m_Indices.size() / 3u); }
    const std::vector<Vector3>& GetPositions() const { return m_Positions; }
    const std::vector<Vector3>& GetPreviousPositions() const { return m_PrevPositions; }
    const std::vector<Vector3>& GetVelocities() const { return m_Velocities; }
    const std::vector<Vector3>& GetNormals() const { return m_Normals; }
    const std::vector<uint32>& GetIndices() const { return m_Indices; }
    const std::vector<ClothVbdSpring>& GetSprings() const { return m_Springs; }
    const std::vector<float32>& GetMasses() const { return m_Masses; }
    const ClothVbdColoring& GetColoring() const { return m_Coloring; }
    const ClothVbdTelemetry& GetLastTelemetry() const { return m_LastTelemetry; }
    const std::vector<ClothContactPair>& GetLastContacts() const { return m_ActiveContacts; }

private:
    void RebuildTopologyAndColoring();
    float32 EvaluateContactDistance(const ClothContactPair& contact,
                                    std::span<const Vector3> stepStartPositions,
                                    uint32 overrideVertex,
                                    const Vector3& overridePos) const;
    float32 ComputeSubstepEnergy(std::span<const Vector3> stepStartPositions,
                                 std::span<const Vector3> inertiaTargets,
                                 float32 substepDt) const;
    float32 ComputeLocalVertexEnergy(uint32 vertexIndex,
                                     const Vector3& candidatePos,
                                     const Vector3& inertiaTarget,
                                     std::span<const Vector3> stepStartPositions,
                                     float32 substepDt) const;
    void AccumulateVertexSystem(uint32 vertexIndex,
                                const Vector3& inertiaTarget,
                                std::span<const Vector3> stepStartPositions,
                                float32 substepDt,
                                float32 outHessian[3][3],
                                float32 outGradient[3]) const;

    ClothVbdSettings m_Settings{};
    std::vector<Vector3> m_Positions;
    std::vector<Vector3> m_PrevPositions;
    std::vector<Vector3> m_Velocities;
    std::vector<Vector3> m_Normals;
    std::vector<float32> m_Masses;
    std::vector<float32> m_RestMasses;
    std::vector<uint32> m_Indices;
    std::vector<ClothVbdSpring> m_Springs;
    std::vector<std::vector<uint32>> m_VertexSprings;
    std::vector<std::vector<uint32>> m_VertexContacts;
    std::vector<ClothContactPair> m_ActiveContacts;
    std::vector<float32> m_MotionBallRadii;
    ClothVbdColoring m_Coloring;
    ClothVbdTelemetry m_LastTelemetry{};
};

} // namespace GameEngine::Physics
