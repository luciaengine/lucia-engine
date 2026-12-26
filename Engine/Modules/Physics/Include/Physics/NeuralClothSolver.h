// SPDX-License-Identifier: MIT
// Clean-room C++20 implementation inspired by the design concept of learned
// graph-message MLP cloth optimization replacing linear solves (design reference: /neural-cloth-solver).
// No external code, weights, shaders, or assets were copied.

#pragma once

#include "Physics/PhysicsTypes.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Physics
{

// Input feature layout consumed per vertex by the shared-weight graph-message MLP:
//   [0..2]  normalized energy gradient direction
//   [3]     compressed gradient magnitude log1p(||g||)
//   [4..6]  optimizer momentum EMA (first moment, tanh-squashed)
//   [7..9]  optimizer RMS-preconditioned gradient (second moment, tanh-squashed)
//   [10..12] neighbor-aggregated edge-stretch message vector
inline constexpr uint32 kNeuralClothInputFeatures = 13u;
inline constexpr uint32 kNeuralClothOutputDim = 3u;

// Distance spring edge used by the neural cloth graph message passing and stretch energy.
struct NeuralClothEdge
{
    uint32 VertexA = 0u;
    uint32 VertexB = 0u;
    float32 RestLength = 0.0f;
    float32 Stiffness = 0.0f;
};

// Shared-weight parameters for the deterministic 2-layer graph-message MLP.
struct NeuralClothWeights
{
    uint32 HiddenSize = 16u;
    // Layer 1: [HiddenSize x kNeuralClothInputFeatures] + bias [HiddenSize]
    std::vector<float32> W1;
    std::vector<float32> B1;
    // Layer 2 (self + neighbor message): [HiddenSize x HiddenSize] each + bias [HiddenSize]
    std::vector<float32> W2Self;
    std::vector<float32> W2Nbr;
    std::vector<float32> B2;
    // Output head: [3 x HiddenSize] + bias [3]
    std::vector<float32> WOut;
    std::vector<float32> BOut;
    // Residual diagonal descent gain blending negative preconditioned gradient into the MLP output.
    float32 DirectDescentGain = 1.0f;

    // Deterministically initializes all weights using a fixed-sequence PRNG (Xavier scaling).
    void InitializeDeterministic(uint32 seed = 1337u,
                                 uint32 hiddenSize = 16u,
                                 float32 mlpOutputScale = 0.05f,
                                 float32 directDescentGain = 0.85f);

    bool IsValid() const;
    uint32 ParameterCount() const;
};

// Configuration for the implicit-Euler neural cloth solver.
struct NeuralClothSettings
{
    uint32 Cols = 8u;
    uint32 Rows = 8u;
    float32 Width = 1.0f;
    float32 Height = 1.0f;
    float32 TotalMass = 1.0f;

    float32 StretchStiffness = 600.0f;
    float32 ShearStiffness = 300.0f;
    float32 BendStiffness = 40.0f;
    float32 VelocityDamping = 0.02f;

    uint32 Substeps = 2u;
    uint32 IterationsPerSubstep = 6u;
    uint32 HiddenSize = 16u;
    uint32 WeightSeed = 1337u;

    // Optimizer memory EMA smoothing factors (momentum m, variance v).
    float32 MomentumBeta = 0.85f;
    float32 VarianceBeta = 0.95f;
    float32 Epsilon = 1.0e-6f;

    // Step scaling and hard per-vertex displacement norm bound (meters).
    float32 StepScale = 0.015f;
    float32 MaxStepNorm = 0.05f;
    // Weight of the learned MLP residual delta relative to the preconditioned descent direction.
    float32 MlpResidualScale = 0.1f;
    // Enables simple backtracking safeguard ensuring implicit energy does not increase per iteration.
    bool EnableEnergyDescentGuard = true;
    uint32 MaxBacktrackSteps = 6u;
};

// Per-step diagnostic metrics produced by NeuralClothSolver::Step.
struct NeuralClothStepTelemetry
{
    float32 InitialEnergy = 0.0f;
    float32 FinalEnergy = 0.0f;
    float32 MaxVertexStepNorm = 0.0f;
    float32 MeanVertexStepNorm = 0.0f;
    uint32 ClampedVertexCount = 0u;
    uint32 BacktrackCount = 0u;
    uint32 IterationsExecuted = 0u;
    bool AllFinite = true;
};

// Result of the pure-CPU gradient descent verification helper on quadratic stretch energy.
struct NeuralClothGradientVerificationResult
{
    float32 EnergyBefore = 0.0f;
    float32 EnergyAfter = 0.0f;
    float32 MaxStepNorm = 0.0f;
    float32 PinnedMaxDrift = 0.0f;
    float32 UpdatedDirectDescentGain = 0.0f;
    float32 UpdatedOutputBiasNorm = 0.0f;
    bool AllFinite = false;
    bool StepWithinBounds = false;
    bool EnergyReduced = false;
};

// Lightweight implicit-Euler cloth solver that replaces the linear solve with a deterministic
// shared-weight per-vertex graph-message MLP driven by normalized energy gradient, optimizer
// momentum/variance memory, and neighbor-aggregated edge messages.
class NeuralClothSolver
{
public:
    void InitializeGrid(const NeuralClothSettings& settings, const Vector3& origin = Vector3{});

    void InitializeCustomMesh(std::span<const Vector3> positions,
                              std::span<const uint32> triangleIndices,
                              std::span<const float32> masses,
                              std::span<const NeuralClothEdge> edges,
                              const NeuralClothSettings& settings);

    void SetSettings(const NeuralClothSettings& settings);
    const NeuralClothSettings& GetSettings() const { return m_Settings; }

    void SetWeights(const NeuralClothWeights& weights);
    const NeuralClothWeights& GetWeights() const { return m_Weights; }

    void PinVertex(uint32 index, bool pinned);
    bool IsVertexPinned(uint32 index) const;
    void SetVertexPosition(uint32 index, const Vector3& position, bool clearVelocity = true);

    // Advances the cloth simulation by deltaTime using the neural graph-message MLP step.
    void Step(float32 deltaTime, const Vector3& gravity, const Vector3& externalAcceleration = Vector3{});

    // Evaluates pure quadratic stretch energy sum_e 0.5 * k_e * (||x_b - x_a|| - L0_e)^2.
    float32 ComputeStretchEnergy() const;

    // Evaluates stretch energy + analytical per-vertex gradient (zeroed for pinned vertices).
    float32 ComputeStretchEnergyAndGradient(std::vector<Vector3>& outGradients) const;

    // Evaluates full implicit-Euler objective energy (inertia + stretch).
    float32 ComputeImplicitEnergy(std::span<const Vector3> inertiaTargets, float32 substepDt) const;

    // Runs one forward pass of the shared-weight graph-message MLP given per-vertex energy gradients,
    // returning bounded displacement updates (zero on pinned vertices, norm <= MaxStepNorm).
    void PredictVertexDisplacements(std::span<const Vector3> gradients,
                                    std::vector<Vector3>& outDisplacements,
                                    float32* outMaxNorm = nullptr,
                                    uint32* outClampedCount = nullptr);

    // Tiny pure-CPU gradient descent step verification helper: computes stretch energy and gradient,
    // runs the graph-message MLP update, applies one analytic gradient step to the shared output
    // parameters, and proves finite bounded updates that strictly reduce quadratic stretch energy.
    NeuralClothGradientVerificationResult RunGradientDescentVerificationStep(float32 parameterLearningRate = 0.05f);

    // Resets optimizer momentum (m) and variance (v) memory buffers to zero.
    void ResetOptimizerMemory();

    uint32 GetVertexCount() const { return static_cast<uint32>(m_Positions.size()); }
    uint32 GetTriangleCount() const { return static_cast<uint32>(m_Indices.size() / 3u); }
    const std::vector<Vector3>& GetPositions() const { return m_Positions; }
    const std::vector<Vector3>& GetVelocities() const { return m_Velocities; }
    const std::vector<Vector3>& GetMomentumMemory() const { return m_Momentum; }
    const std::vector<Vector3>& GetVarianceMemory() const { return m_Variance; }
    const std::vector<NeuralClothEdge>& GetEdges() const { return m_Edges; }
    const std::vector<uint32>& GetIndices() const { return m_Indices; }
    const NeuralClothStepTelemetry& GetLastTelemetry() const { return m_LastTelemetry; }

private:
    void RebuildAdjacency();
    float32 ComputeImplicitEnergyAndGradient(std::span<const Vector3> positions,
                                             std::span<const Vector3> inertiaTargets,
                                             float32 substepDt,
                                             std::vector<Vector3>& outGradients) const;
    static float32 ComputeStretchEnergyForPositions(std::span<const Vector3> positions,
                                                    std::span<const NeuralClothEdge> edges);
    static Vector3 ClampNorm(const Vector3& vec, float32 maxNorm, bool& outClamped);

    NeuralClothSettings m_Settings{};
    NeuralClothWeights m_Weights{};
    std::vector<Vector3> m_Positions;
    std::vector<Vector3> m_PrevPositions;
    std::vector<Vector3> m_Velocities;
    std::vector<Vector3> m_Momentum;
    std::vector<Vector3> m_Variance;
    std::vector<float32> m_Masses;
    std::vector<uint8> m_Pinned;
    std::vector<uint32> m_Indices;
    std::vector<NeuralClothEdge> m_Edges;
    std::vector<std::vector<uint32>> m_VertexEdges;
    NeuralClothStepTelemetry m_LastTelemetry{};

    // Scratch buffers reused across MLP forward passes to avoid per-iteration allocations.
    std::vector<float32> m_FeaturesScratch;
    std::vector<float32> m_Hidden1Scratch;
    std::vector<float32> m_HiddenNbrScratch;
    std::vector<float32> m_Hidden2Scratch;
    std::vector<Vector3> m_MessageScratch;
};

} // namespace GameEngine::Physics
