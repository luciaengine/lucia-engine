// SPDX-License-Identifier: MIT

#include "Physics/NeuralClothSolver.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <vector>

using namespace GameEngine::Physics;

namespace
{

bool AllFinite(const std::vector<Vector3>& points)
{
    for (const Vector3& p : points)
    {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
            return false;
    }
    return true;
}

} // namespace

TEST(NeuralClothSolverTests, DeterministicWeightInitializationMatchesAcrossInstances)
{
    NeuralClothWeights a;
    NeuralClothWeights b;
    NeuralClothWeights c;
    a.InitializeDeterministic(42u, 12u, 0.05f, 0.85f);
    b.InitializeDeterministic(42u, 12u, 0.05f, 0.85f);
    c.InitializeDeterministic(43u, 12u, 0.05f, 0.85f);

    ASSERT_TRUE(a.IsValid());
    ASSERT_TRUE(b.IsValid());
    ASSERT_TRUE(c.IsValid());
    EXPECT_EQ(a.ParameterCount(), b.ParameterCount());
    EXPECT_EQ(a.W1, b.W1);
    EXPECT_EQ(a.W2Self, b.W2Self);
    EXPECT_EQ(a.W2Nbr, b.W2Nbr);
    EXPECT_EQ(a.WOut, b.WOut);
    EXPECT_NE(a.W1, c.W1);
}

TEST(NeuralClothSolverTests, PredictionsAreBoundedAndMaskPinnedVertices)
{
    NeuralClothSettings settings{};
    settings.Cols = 4u;
    settings.Rows = 4u;
    settings.MaxStepNorm = 0.02f;
    settings.StepScale = 5.0f; // intentionally huge to force norm clamping

    NeuralClothSolver solver;
    solver.InitializeGrid(settings);
    solver.PinVertex(0u, true);
    solver.PinVertex(3u, true);

    std::vector<Vector3> hugeGradients(solver.GetVertexCount(), Vector3(1000.0f, -2000.0f, 500.0f));
    std::vector<Vector3> displacements;
    float32 maxNorm = 0.0f;
    uint32 clamped = 0u;
    solver.PredictVertexDisplacements(hugeGradients, displacements, &maxNorm, &clamped);

    ASSERT_EQ(displacements.size(), solver.GetVertexCount());
    EXPECT_LE(maxNorm, settings.MaxStepNorm + 1.0e-5f);
    EXPECT_GT(clamped, 0u);

    // Pinned vertices must produce exact zero displacement.
    EXPECT_FLOAT_EQ(displacements[0u].Length(), 0.0f);
    EXPECT_FLOAT_EQ(displacements[3u].Length(), 0.0f);

    // Free vertices must produce finite bounded updates.
    EXPECT_TRUE(AllFinite(displacements));
    EXPECT_GT(displacements[5u].Length(), 0.0f);
}

TEST(NeuralClothSolverTests, OptimizerMemoryTracksMomentumAndVarianceAcrossCalls)
{
    NeuralClothSettings settings{};
    settings.Cols = 3u;
    settings.Rows = 3u;
    settings.MomentumBeta = 0.8f;
    settings.VarianceBeta = 0.9f;

    NeuralClothSolver solver;
    solver.InitializeGrid(settings);
    solver.PinVertex(0u, true);

    std::vector<Vector3> gradients(solver.GetVertexCount(), Vector3(1.0f, -2.0f, 0.5f));
    std::vector<Vector3> displacements;
    solver.PredictVertexDisplacements(gradients, displacements);

    EXPECT_GT(solver.GetMomentumMemory()[4u].Length(), 0.0f);
    EXPECT_GT(solver.GetVarianceMemory()[4u].Length(), 0.0f);
    EXPECT_FLOAT_EQ(solver.GetMomentumMemory()[0u].Length(), 0.0f);

    solver.ResetOptimizerMemory();
    EXPECT_FLOAT_EQ(solver.GetMomentumMemory()[4u].Length(), 0.0f);
    EXPECT_FLOAT_EQ(solver.GetVarianceMemory()[4u].Length(), 0.0f);
}

TEST(NeuralClothSolverTests, GradientDescentVerificationReducesQuadraticStretchEnergy)
{
    NeuralClothSettings settings{};
    settings.Cols = 5u;
    settings.Rows = 5u;
    settings.Width = 1.0f;
    settings.Height = 1.0f;
    settings.StretchStiffness = 500.0f;
    settings.ShearStiffness = 200.0f;
    settings.BendStiffness = 0.0f;
    settings.StepScale = 0.02f;
    settings.MaxStepNorm = 0.04f;
    settings.MlpResidualScale = 0.05f;

    NeuralClothSolver solver;
    solver.InitializeGrid(settings);
    for (uint32 c = 0u; c < settings.Cols; ++c)
        solver.PinVertex(c, true);

    // Perturb free vertices downward to introduce significant stretch energy.
    for (uint32 r = 1u; r < settings.Rows; ++r)
    {
        for (uint32 c = 0u; c < settings.Cols; ++c)
        {
            const uint32 idx = r * settings.Cols + c;
            const Vector3 p = solver.GetPositions()[idx];
            solver.SetVertexPosition(idx, Vector3(p.x, p.y - 0.15f * static_cast<float32>(r), p.z));
        }
    }

    const float32 initialEnergy = solver.ComputeStretchEnergy();
    ASSERT_GT(initialEnergy, 1.0f);

    float32 prevEnergy = initialEnergy;
    for (int step = 0; step < 5; ++step)
    {
        const NeuralClothGradientVerificationResult res = solver.RunGradientDescentVerificationStep(0.05f);
        EXPECT_TRUE(res.AllFinite);
        EXPECT_TRUE(res.StepWithinBounds);
        EXPECT_TRUE(res.EnergyReduced);
        EXPECT_FLOAT_EQ(res.PinnedMaxDrift, 0.0f);
        EXPECT_LT(res.EnergyAfter, prevEnergy);
        EXPECT_LE(res.MaxStepNorm, settings.MaxStepNorm + 1.0e-5f);
        prevEnergy = res.EnergyAfter;
    }

    EXPECT_LT(prevEnergy, initialEnergy);
}

TEST(NeuralClothSolverTests, ImplicitClothStepRemainsFiniteRespectsPinsAndBounds)
{
    NeuralClothSettings settings{};
    settings.Cols = 6u;
    settings.Rows = 6u;
    settings.Substeps = 2u;
    settings.IterationsPerSubstep = 6u;
    settings.MaxStepNorm = 0.05f;
    settings.EnableEnergyDescentGuard = true;

    NeuralClothSolver solver;
    solver.InitializeGrid(settings, Vector3(0.0f, 2.0f, 0.0f));
    solver.PinVertex(0u, true);
    solver.PinVertex(settings.Cols - 1u, true);

    const Vector3 pinA = solver.GetPositions()[0u];
    const Vector3 pinB = solver.GetPositions()[settings.Cols - 1u];

    const Vector3 gravity(0.0f, -9.81f, 0.0f);
    for (int frame = 0; frame < 10; ++frame)
    {
        solver.Step(1.0f / 60.0f, gravity);
        const NeuralClothStepTelemetry& t = solver.GetLastTelemetry();
        EXPECT_TRUE(t.AllFinite);
        EXPECT_LE(t.MaxVertexStepNorm, settings.MaxStepNorm + 1.0e-5f);
        EXPECT_LE(t.FinalEnergy, t.InitialEnergy + 1.0e-3f);
        EXPECT_EQ(t.IterationsExecuted, settings.Substeps * settings.IterationsPerSubstep);
    }

    EXPECT_TRUE(AllFinite(solver.GetPositions()));
    EXPECT_NEAR((solver.GetPositions()[0u] - pinA).Length(), 0.0f, 1.0e-6f);
    EXPECT_NEAR((solver.GetPositions()[settings.Cols - 1u] - pinB).Length(), 0.0f, 1.0e-6f);

    // Bottom edge drops under gravity.
    const uint32 bottomIdx = (settings.Rows - 1u) * settings.Cols;
    EXPECT_LT(solver.GetPositions()[bottomIdx].y, 2.0f);
}

TEST(NeuralClothSolverTests, RejectsInvalidWeightsAndGuardsNonFiniteGradients)
{
    NeuralClothSolver solver;
    NeuralClothSettings settings{};
    settings.Cols = 3u;
    settings.Rows = 3u;
    solver.InitializeGrid(settings);

    const NeuralClothWeights validBefore = solver.GetWeights();
    NeuralClothWeights badWeights;
    badWeights.HiddenSize = 0u;
    solver.SetWeights(badWeights);
    EXPECT_EQ(solver.GetWeights().HiddenSize, validBefore.HiddenSize);

    const float32 kNaN = std::numeric_limits<float32>::quiet_NaN();
    std::vector<Vector3> badGrads(solver.GetVertexCount(), Vector3(kNaN, kNaN, kNaN));
    std::vector<Vector3> displacements;
    solver.PredictVertexDisplacements(badGrads, displacements);
    EXPECT_TRUE(AllFinite(displacements));
}
