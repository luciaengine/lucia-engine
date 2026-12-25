#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <array>
#include <cstdint>
#include <vector>

namespace GameEngine::FluidPhysics
{

struct RodSegment
{
    int ParentIndex = -1; // -1 for root segment.
    Mathematics::Vector3 Position{};
    Mathematics::Quaternion Orientation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 LinearVelocity{};
    Mathematics::Vector3 AngularVelocity{};
    Mathematics::Vector3 ExternalForce{};
    Mathematics::Vector3 ExternalTorque{};
    float Mass = 1.0f;
    Mathematics::Vector3 LocalInertia{0.05f, 0.01f, 0.05f};
    float Length = 0.5f;
    float Radius = 0.04f;
    bool Kinematic = false;

    // Joint frame relative to parent and child bodies (used when ParentIndex >= 0).
    Mathematics::Vector3 ParentAnchor{0.0f, -0.25f, 0.0f};
    Mathematics::Vector3 ChildAnchor{0.0f, 0.25f, 0.0f};
    Mathematics::Quaternion RestRelativeOrientation = Mathematics::Quaternion::Identity();

    // Compliant 6D constraint compliances: alpha = 0 approaches inextensible/rigid limit.
    float StretchCompliance = 1.0e-6f;
    float BendCompliance = 1.0e-4f;
    float TwistCompliance = 1.0e-4f;

    // Saved predicted/previous positions for implicit velocity recovery.
    Mathematics::Vector3 PrevPosition{};
    Mathematics::Quaternion PrevOrientation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 PredictedPosition{};
    Mathematics::Quaternion PredictedOrientation = Mathematics::Quaternion::Identity();
};

struct RodSolverParameters
{
    int NewtonIterations = 6;
    float MinCompliance = 1.0e-8f;
    float LinearDamping = 0.02f;
    float AngularDamping = 0.04f;
    float MaxLinearStep = 1.0f;
    float MaxAngularStep = 0.6f;
    Mathematics::Vector3 Gravity{0.0f, -9.81f, 0.0f};
};

struct RodDiagnostics
{
    std::size_t SegmentCount = 0;
    float MaxStretchError = 0.0f;
    float MaxBendTwistError = 0.0f;
    float TotalPotentialResidual = 0.0f;
    int LastNewtonIterations = 0;
    bool TopologyValid = true;
};

struct RodLinearSystem
{
    // One 6x6 symmetric positive-definite diagonal block per segment (row-major double).
    std::vector<std::array<double, 36>> DiagBlocks;
    // One 6x6 coupling block H_{parent, child} per segment (unused for roots).
    std::vector<std::array<double, 36>> ParentChildBlocks;
    // One 6D RHS vector per segment.
    std::vector<std::array<double, 6>> Rhs;
    std::vector<int> Parents;
    std::vector<bool> Fixed;
    // Topological order (parents strictly before children).
    std::vector<int> TopoOrder;
};

// Acyclic rigid-segment rod hierarchy solver with compliant 6D stretch/bend/twist constraints.
// Solves each Gauss-Newton iteration in O(N) via exact leaf-to-root 6x6 block Schur elimination
// followed by root-to-leaf back-substitution (supports both chains and branching trees).
class StiffRodSolver
{
public:
    explicit StiffRodSolver(const RodSolverParameters& params = {});

    void SetParameters(const RodSolverParameters& params);
    const RodSolverParameters& GetParameters() const { return m_Params; }

    void Clear();
    int AddSegment(const RodSegment& segment);

    // Builds a straight vertical or horizontal pinned cantilever chain along axis direction.
    void BuildCantileverChain(int segmentCount,
                              float segmentLength,
                              const Mathematics::Vector3& rootPosition,
                              const Mathematics::Vector3& direction,
                              float segmentMass = 0.5f,
                              float stretchCompliance = 1.0e-6f,
                              float bendCompliance = 1.0e-4f,
                              float twistCompliance = 1.0e-4f);

    // Validates acyclic tree topology and computes topological traversal order.
    bool BuildTopology();
    bool IsTopologyValid() const { return m_TopologyValid; }

    void Step(float dt);

    // Assembles the current Gauss-Newton 6D block system for inspection or reference tests.
    bool AssembleNewtonSystem(float dt, RodLinearSystem& outSystem) const;

    // Exact O(N) leaf-to-root 6x6 block Schur elimination + root-to-leaf back-substitution.
    static bool SolveBlockTreeElimination(const RodLinearSystem& system,
                                          std::vector<std::array<double, 6>>& outDelta);

    // Naive dense global Gaussian elimination reference (used to prove exactness in tests).
    static bool SolveBlockTreeDenseReference(const RodLinearSystem& system,
                                             std::vector<std::array<double, 6>>& outDelta);

    const std::vector<RodSegment>& GetSegments() const { return m_Segments; }
    std::vector<RodSegment>& GetMutableSegments() { return m_Segments; }
    std::size_t GetSegmentCount() const { return m_Segments.size(); }

    RodDiagnostics ComputeDiagnostics() const;

private:
    static Mathematics::Quaternion ApplyRotationDelta(const Mathematics::Quaternion& q,
                                                      const Mathematics::Vector3& deltaWorld);
    static Mathematics::Vector3 ComputeRotationError(const Mathematics::Quaternion& parentQ,
                                                     const Mathematics::Quaternion& restRelQ,
                                                     const Mathematics::Quaternion& childQ);

    RodSolverParameters m_Params{};
    std::vector<RodSegment> m_Segments;
    std::vector<int> m_TopoOrder;
    std::vector<std::vector<int>> m_Children;
    bool m_TopologyValid = true;
    int m_LastNewtonIterations = 0;
};

} // namespace GameEngine::FluidPhysics
