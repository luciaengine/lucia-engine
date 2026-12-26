// SPDX-License-Identifier: MIT
// Clean-room C++20 implementation inspired by the design concept of learned
// graph-message MLP cloth optimization replacing linear solves (design reference: /neural-cloth-solver).
// No external code, weights, shaders, or assets were copied.

#include "Physics/NeuralClothSolver.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace GameEngine::Physics
{
namespace
{

constexpr float32 kMinEpsilon = 1.0e-8f;
constexpr float32 kMinEdgeLength = 1.0e-6f;
constexpr uint32 kMinHiddenSize = 4u;
constexpr uint32 kMaxHiddenSize = 64u;

// Portable deterministic PRNG (SplitMix64) so initialization is identical across platforms/STLs.
struct DeterministicRng
{
    uint64 State = 0u;

    explicit DeterministicRng(uint32 seed)
        : State(static_cast<uint64>(seed) + 0x9E3779B97F4A7C15ULL)
    {
    }

    float32 NextUniformSigned()
    {
        uint64 z = (State += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
        z = z ^ (z >> 31u);
        const uint32 top24 = static_cast<uint32>(z >> 40u);
        const float32 u = static_cast<float32>(top24) * (1.0f / 16777216.0f);
        return u * 2.0f - 1.0f;
    }
};

bool IsFiniteVec3(const Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool AllFiniteFloat(std::span<const float32> values)
{
    for (float32 v : values)
    {
        if (!std::isfinite(v))
            return false;
    }
    return true;
}

void AddEdgeUnique(std::vector<NeuralClothEdge>& edges,
                   std::vector<uint64>& seenKeys,
                   uint32 a,
                   uint32 b,
                   float32 restLength,
                   float32 stiffness)
{
    if (a == b || stiffness <= 0.0f || !std::isfinite(restLength) || restLength <= kMinEdgeLength)
        return;
    const uint32 lo = std::min(a, b);
    const uint32 hi = std::max(a, b);
    const uint64 key = (static_cast<uint64>(lo) << 32u) | static_cast<uint64>(hi);
    if (std::find(seenKeys.begin(), seenKeys.end(), key) != seenKeys.end())
        return;
    seenKeys.push_back(key);
    edges.push_back(NeuralClothEdge{ lo, hi, restLength, stiffness });
}

} // namespace

void NeuralClothWeights::InitializeDeterministic(uint32 seed,
                                                 uint32 hiddenSize,
                                                 float32 mlpOutputScale,
                                                 float32 directDescentGain)
{
    HiddenSize = std::clamp(hiddenSize, kMinHiddenSize, kMaxHiddenSize);
    DeterministicRng rng(seed);

    const float32 scale1 = std::sqrt(1.0f / static_cast<float32>(kNeuralClothInputFeatures));
    const float32 scale2 = std::sqrt(1.0f / static_cast<float32>(HiddenSize * 2u));
    const float32 safeOutScale = std::isfinite(mlpOutputScale) ? std::max(0.0f, mlpOutputScale) : 0.05f;
    const float32 scaleOut = safeOutScale * std::sqrt(1.0f / static_cast<float32>(HiddenSize));

    W1.resize(static_cast<size_t>(HiddenSize) * kNeuralClothInputFeatures);
    B1.assign(HiddenSize, 0.0f);
    for (float32& w : W1)
        w = rng.NextUniformSigned() * scale1;

    W2Self.resize(static_cast<size_t>(HiddenSize) * HiddenSize);
    W2Nbr.resize(static_cast<size_t>(HiddenSize) * HiddenSize);
    B2.assign(HiddenSize, 0.0f);
    for (float32& w : W2Self)
        w = rng.NextUniformSigned() * scale2;
    for (float32& w : W2Nbr)
        w = rng.NextUniformSigned() * scale2;

    WOut.resize(static_cast<size_t>(kNeuralClothOutputDim) * HiddenSize);
    BOut.assign(kNeuralClothOutputDim, 0.0f);
    for (float32& w : WOut)
        w = rng.NextUniformSigned() * scaleOut;

    DirectDescentGain = std::isfinite(directDescentGain) ? std::max(0.0f, directDescentGain) : 0.85f;
}

bool NeuralClothWeights::IsValid() const
{
    if (HiddenSize < kMinHiddenSize || HiddenSize > kMaxHiddenSize)
        return false;
    const size_t h = static_cast<size_t>(HiddenSize);
    if (W1.size() != h * kNeuralClothInputFeatures || B1.size() != h)
        return false;
    if (W2Self.size() != h * h || W2Nbr.size() != h * h || B2.size() != h)
        return false;
    if (WOut.size() != static_cast<size_t>(kNeuralClothOutputDim) * h || BOut.size() != kNeuralClothOutputDim)
        return false;
    if (!std::isfinite(DirectDescentGain))
        return false;

    return AllFiniteFloat(W1) && AllFiniteFloat(B1) &&
           AllFiniteFloat(W2Self) && AllFiniteFloat(W2Nbr) && AllFiniteFloat(B2) &&
           AllFiniteFloat(WOut) && AllFiniteFloat(BOut);
}

uint32 NeuralClothWeights::ParameterCount() const
{
    return static_cast<uint32>(W1.size() + B1.size() + W2Self.size() + W2Nbr.size() +
                               B2.size() + WOut.size() + BOut.size() + 1u);
}

Vector3 NeuralClothSolver::ClampNorm(const Vector3& vec, float32 maxNorm, bool& outClamped)
{
    outClamped = false;
    if (!IsFiniteVec3(vec) || !std::isfinite(maxNorm) || maxNorm <= 0.0f)
        return Vector3(0.0f, 0.0f, 0.0f);

    const float32 lenSq = vec.LengthSquared();
    const float32 maxSq = maxNorm * maxNorm;
    if (lenSq <= maxSq)
        return vec;

    outClamped = true;
    return vec * (maxNorm / std::sqrt(lenSq));
}

void NeuralClothSolver::RebuildAdjacency()
{
    m_VertexEdges.assign(m_Positions.size(), {});
    for (uint32 i = 0u; i < static_cast<uint32>(m_Edges.size()); ++i)
    {
        const NeuralClothEdge& edge = m_Edges[i];
        if (edge.VertexA < m_Positions.size() && edge.VertexB < m_Positions.size())
        {
            m_VertexEdges[edge.VertexA].push_back(i);
            m_VertexEdges[edge.VertexB].push_back(i);
        }
    }
}

void NeuralClothSolver::InitializeGrid(const NeuralClothSettings& settings, const Vector3& origin)
{
    m_Settings = settings;
    m_Settings.Cols = std::max(2u, m_Settings.Cols);
    m_Settings.Rows = std::max(2u, m_Settings.Rows);
    m_Settings.Width = std::max(1.0e-3f, std::isfinite(m_Settings.Width) ? m_Settings.Width : 1.0f);
    m_Settings.Height = std::max(1.0e-3f, std::isfinite(m_Settings.Height) ? m_Settings.Height : 1.0f);
    m_Settings.TotalMass = std::max(1.0e-4f, std::isfinite(m_Settings.TotalMass) ? m_Settings.TotalMass : 1.0f);
    m_Settings.Epsilon = std::max(kMinEpsilon, std::isfinite(m_Settings.Epsilon) ? m_Settings.Epsilon : 1.0e-6f);
    m_Settings.MaxStepNorm = std::max(1.0e-5f, std::isfinite(m_Settings.MaxStepNorm) ? m_Settings.MaxStepNorm : 0.05f);
    m_Settings.MomentumBeta = Math::Clamp01(std::isfinite(m_Settings.MomentumBeta) ? m_Settings.MomentumBeta : 0.85f);
    m_Settings.VarianceBeta = Math::Clamp01(std::isfinite(m_Settings.VarianceBeta) ? m_Settings.VarianceBeta : 0.95f);

    const uint32 cols = m_Settings.Cols;
    const uint32 rows = m_Settings.Rows;
    const uint32 vertexCount = cols * rows;
    const float32 dx = m_Settings.Width / static_cast<float32>(cols - 1u);
    const float32 dz = m_Settings.Height / static_cast<float32>(rows - 1u);
    const float32 diagLen = std::sqrt(dx * dx + dz * dz);
    const float32 vertexMass = m_Settings.TotalMass / static_cast<float32>(vertexCount);

    m_Positions.resize(vertexCount);
    m_PrevPositions.resize(vertexCount);
    m_Velocities.assign(vertexCount, Vector3(0.0f, 0.0f, 0.0f));
    m_Momentum.assign(vertexCount, Vector3(0.0f, 0.0f, 0.0f));
    m_Variance.assign(vertexCount, Vector3(0.0f, 0.0f, 0.0f));
    m_Masses.assign(vertexCount, vertexMass);
    m_Pinned.assign(vertexCount, 0u);
    m_Indices.clear();
    m_Edges.clear();

    for (uint32 r = 0u; r < rows; ++r)
    {
        for (uint32 c = 0u; c < cols; ++c)
        {
            const uint32 idx = r * cols + c;
            const Vector3 pos(origin.x + static_cast<float32>(c) * dx,
                              origin.y,
                              origin.z + static_cast<float32>(r) * dz);
            m_Positions[idx] = pos;
            m_PrevPositions[idx] = pos;
        }
    }

    std::vector<uint64> seenKeys;
    seenKeys.reserve(static_cast<size_t>(vertexCount) * 6u);

    for (uint32 r = 0u; r < rows; ++r)
    {
        for (uint32 c = 0u; c < cols; ++c)
        {
            const uint32 idx = r * cols + c;
            if (c + 1u < cols)
                AddEdgeUnique(m_Edges, seenKeys, idx, idx + 1u, dx, m_Settings.StretchStiffness);
            if (r + 1u < rows)
                AddEdgeUnique(m_Edges, seenKeys, idx, idx + cols, dz, m_Settings.StretchStiffness);
            if (c + 1u < cols && r + 1u < rows)
            {
                const uint32 a = idx;
                const uint32 b = idx + 1u;
                const uint32 d = idx + cols;
                const uint32 e = idx + cols + 1u;
                m_Indices.push_back(a);
                m_Indices.push_back(d);
                m_Indices.push_back(b);
                m_Indices.push_back(b);
                m_Indices.push_back(d);
                m_Indices.push_back(e);

                AddEdgeUnique(m_Edges, seenKeys, a, e, diagLen, m_Settings.ShearStiffness);
                AddEdgeUnique(m_Edges, seenKeys, b, d, diagLen, m_Settings.ShearStiffness);
            }
            if (c + 2u < cols)
                AddEdgeUnique(m_Edges, seenKeys, idx, idx + 2u, 2.0f * dx, m_Settings.BendStiffness);
            if (r + 2u < rows)
                AddEdgeUnique(m_Edges, seenKeys, idx, idx + 2u * cols, 2.0f * dz, m_Settings.BendStiffness);
        }
    }

    if (!m_Weights.IsValid() || m_Weights.HiddenSize != m_Settings.HiddenSize)
        m_Weights.InitializeDeterministic(m_Settings.WeightSeed, m_Settings.HiddenSize);

    RebuildAdjacency();
    m_LastTelemetry = NeuralClothStepTelemetry{};
}

void NeuralClothSolver::InitializeCustomMesh(std::span<const Vector3> positions,
                                             std::span<const uint32> triangleIndices,
                                             std::span<const float32> masses,
                                             std::span<const NeuralClothEdge> edges,
                                             const NeuralClothSettings& settings)
{
    m_Settings = settings;
    m_Settings.Epsilon = std::max(kMinEpsilon, std::isfinite(m_Settings.Epsilon) ? m_Settings.Epsilon : 1.0e-6f);
    m_Settings.MaxStepNorm = std::max(1.0e-5f, std::isfinite(m_Settings.MaxStepNorm) ? m_Settings.MaxStepNorm : 0.05f);
    m_Settings.MomentumBeta = Math::Clamp01(std::isfinite(m_Settings.MomentumBeta) ? m_Settings.MomentumBeta : 0.85f);
    m_Settings.VarianceBeta = Math::Clamp01(std::isfinite(m_Settings.VarianceBeta) ? m_Settings.VarianceBeta : 0.95f);

    const size_t count = positions.size();
    m_Positions.assign(positions.begin(), positions.end());
    m_PrevPositions = m_Positions;
    m_Velocities.assign(count, Vector3(0.0f, 0.0f, 0.0f));
    m_Momentum.assign(count, Vector3(0.0f, 0.0f, 0.0f));
    m_Variance.assign(count, Vector3(0.0f, 0.0f, 0.0f));
    m_Pinned.assign(count, 0u);
    m_Indices.assign(triangleIndices.begin(), triangleIndices.end());

    m_Masses.assign(count, count > 0u ? (m_Settings.TotalMass / static_cast<float32>(count)) : 1.0f);
    if (masses.size() == count)
    {
        for (size_t i = 0; i < count; ++i)
        {
            if (std::isfinite(masses[i]) && masses[i] > 0.0f)
                m_Masses[i] = masses[i];
            else
                m_Pinned[i] = 1u;
        }
    }

    m_Edges.clear();
    if (!edges.empty())
    {
        for (const NeuralClothEdge& edge : edges)
        {
            if (edge.VertexA < count && edge.VertexB < count && edge.VertexA != edge.VertexB &&
                std::isfinite(edge.RestLength) && edge.RestLength > kMinEdgeLength &&
                std::isfinite(edge.Stiffness) && edge.Stiffness > 0.0f)
            {
                m_Edges.push_back(edge);
            }
        }
    }
    else
    {
        std::vector<uint64> seenKeys;
        const size_t triCount = m_Indices.size() / 3u;
        for (size_t t = 0; t < triCount; ++t)
        {
            const uint32 i0 = m_Indices[t * 3u + 0u];
            const uint32 i1 = m_Indices[t * 3u + 1u];
            const uint32 i2 = m_Indices[t * 3u + 2u];
            if (i0 < count && i1 < count && i2 < count)
            {
                AddEdgeUnique(m_Edges, seenKeys, i0, i1, (m_Positions[i1] - m_Positions[i0]).Length(), m_Settings.StretchStiffness);
                AddEdgeUnique(m_Edges, seenKeys, i1, i2, (m_Positions[i2] - m_Positions[i1]).Length(), m_Settings.StretchStiffness);
                AddEdgeUnique(m_Edges, seenKeys, i2, i0, (m_Positions[i0] - m_Positions[i2]).Length(), m_Settings.StretchStiffness);
            }
        }
    }

    if (!m_Weights.IsValid() || m_Weights.HiddenSize != m_Settings.HiddenSize)
        m_Weights.InitializeDeterministic(m_Settings.WeightSeed, m_Settings.HiddenSize);

    RebuildAdjacency();
    m_LastTelemetry = NeuralClothStepTelemetry{};
}

void NeuralClothSolver::SetSettings(const NeuralClothSettings& settings)
{
    m_Settings = settings;
    m_Settings.Epsilon = std::max(kMinEpsilon, std::isfinite(m_Settings.Epsilon) ? m_Settings.Epsilon : 1.0e-6f);
    m_Settings.MaxStepNorm = std::max(1.0e-5f, std::isfinite(m_Settings.MaxStepNorm) ? m_Settings.MaxStepNorm : 0.05f);
    m_Settings.MomentumBeta = Math::Clamp01(std::isfinite(m_Settings.MomentumBeta) ? m_Settings.MomentumBeta : 0.85f);
    m_Settings.VarianceBeta = Math::Clamp01(std::isfinite(m_Settings.VarianceBeta) ? m_Settings.VarianceBeta : 0.95f);
}

void NeuralClothSolver::SetWeights(const NeuralClothWeights& weights)
{
    if (!weights.IsValid())
        return;
    m_Weights = weights;
    m_Settings.HiddenSize = weights.HiddenSize;
}

void NeuralClothSolver::PinVertex(uint32 index, bool pinned)
{
    if (index >= m_Pinned.size())
        return;
    m_Pinned[index] = pinned ? 1u : 0u;
    if (pinned)
    {
        m_Velocities[index] = Vector3(0.0f, 0.0f, 0.0f);
        m_Momentum[index] = Vector3(0.0f, 0.0f, 0.0f);
        m_Variance[index] = Vector3(0.0f, 0.0f, 0.0f);
    }
}

bool NeuralClothSolver::IsVertexPinned(uint32 index) const
{
    return index < m_Pinned.size() && m_Pinned[index] != 0u;
}

void NeuralClothSolver::SetVertexPosition(uint32 index, const Vector3& position, bool clearVelocity)
{
    if (index >= m_Positions.size() || !IsFiniteVec3(position))
        return;
    m_Positions[index] = position;
    if (clearVelocity)
    {
        m_PrevPositions[index] = position;
        m_Velocities[index] = Vector3(0.0f, 0.0f, 0.0f);
    }
}

void NeuralClothSolver::ResetOptimizerMemory()
{
    std::fill(m_Momentum.begin(), m_Momentum.end(), Vector3(0.0f, 0.0f, 0.0f));
    std::fill(m_Variance.begin(), m_Variance.end(), Vector3(0.0f, 0.0f, 0.0f));
}

float32 NeuralClothSolver::ComputeStretchEnergyForPositions(std::span<const Vector3> positions,
                                                            std::span<const NeuralClothEdge> edges)
{
    float32 energy = 0.0f;
    for (const NeuralClothEdge& edge : edges)
    {
        const Vector3 d = positions[edge.VertexB] - positions[edge.VertexA];
        const float32 dist = d.Length();
        const float32 stretch = dist - edge.RestLength;
        energy += 0.5f * edge.Stiffness * stretch * stretch;
    }
    return energy;
}

float32 NeuralClothSolver::ComputeStretchEnergy() const
{
    return ComputeStretchEnergyForPositions(m_Positions, m_Edges);
}

float32 NeuralClothSolver::ComputeStretchEnergyAndGradient(std::vector<Vector3>& outGradients) const
{
    const size_t n = m_Positions.size();
    outGradients.assign(n, Vector3(0.0f, 0.0f, 0.0f));

    float32 energy = 0.0f;
    for (const NeuralClothEdge& edge : m_Edges)
    {
        const Vector3 d = m_Positions[edge.VertexB] - m_Positions[edge.VertexA];
        const float32 lenSq = d.LengthSquared();
        const float32 dist = std::sqrt(lenSq);
        const float32 stretch = dist - edge.RestLength;
        energy += 0.5f * edge.Stiffness * stretch * stretch;

        if (dist > kMinEdgeLength)
        {
            const Vector3 forceDir = d * (edge.Stiffness * stretch / dist);
            outGradients[edge.VertexA] = outGradients[edge.VertexA] - forceDir;
            outGradients[edge.VertexB] = outGradients[edge.VertexB] + forceDir;
        }
    }

    for (size_t i = 0; i < n; ++i)
    {
        if (m_Pinned[i] != 0u)
            outGradients[i] = Vector3(0.0f, 0.0f, 0.0f);
    }

    return energy;
}

float32 NeuralClothSolver::ComputeImplicitEnergy(std::span<const Vector3> inertiaTargets, float32 substepDt) const
{
    const float32 invDtSq = (substepDt > kMinEpsilon) ? (1.0f / (substepDt * substepDt)) : 0.0f;
    float32 energy = ComputeStretchEnergyForPositions(m_Positions, m_Edges);
    for (size_t i = 0; i < m_Positions.size(); ++i)
    {
        if (m_Pinned[i] != 0u)
            continue;
        const Vector3 diff = m_Positions[i] - inertiaTargets[i];
        energy += 0.5f * m_Masses[i] * invDtSq * diff.LengthSquared();
    }
    return energy;
}

float32 NeuralClothSolver::ComputeImplicitEnergyAndGradient(std::span<const Vector3> positions,
                                                            std::span<const Vector3> inertiaTargets,
                                                            float32 substepDt,
                                                            std::vector<Vector3>& outGradients) const
{
    const size_t n = positions.size();
    const float32 invDtSq = (substepDt > kMinEpsilon) ? (1.0f / (substepDt * substepDt)) : 0.0f;
    outGradients.assign(n, Vector3(0.0f, 0.0f, 0.0f));

    float32 energy = 0.0f;
    for (size_t i = 0; i < n; ++i)
    {
        if (m_Pinned[i] != 0u)
            continue;
        const float32 weight = m_Masses[i] * invDtSq;
        const Vector3 diff = positions[i] - inertiaTargets[i];
        energy += 0.5f * weight * diff.LengthSquared();
        outGradients[i] = diff * weight;
    }

    for (const NeuralClothEdge& edge : m_Edges)
    {
        const Vector3 d = positions[edge.VertexB] - positions[edge.VertexA];
        const float32 dist = d.Length();
        const float32 stretch = dist - edge.RestLength;
        energy += 0.5f * edge.Stiffness * stretch * stretch;

        if (dist > kMinEdgeLength)
        {
            const Vector3 gradContrib = d * (edge.Stiffness * stretch / dist);
            outGradients[edge.VertexA] = outGradients[edge.VertexA] - gradContrib;
            outGradients[edge.VertexB] = outGradients[edge.VertexB] + gradContrib;
        }
    }

    for (size_t i = 0; i < n; ++i)
    {
        if (m_Pinned[i] != 0u)
            outGradients[i] = Vector3(0.0f, 0.0f, 0.0f);
    }

    return energy;
}

void NeuralClothSolver::PredictVertexDisplacements(std::span<const Vector3> gradients,
                                                   std::vector<Vector3>& outDisplacements,
                                                   float32* outMaxNorm,
                                                   uint32* outClampedCount)
{
    const size_t n = m_Positions.size();
    outDisplacements.assign(n, Vector3(0.0f, 0.0f, 0.0f));
    if (outMaxNorm != nullptr)
        *outMaxNorm = 0.0f;
    if (outClampedCount != nullptr)
        *outClampedCount = 0u;
    if (n == 0u || gradients.size() != n || !m_Weights.IsValid())
        return;

    const uint32 hidden = m_Weights.HiddenSize;
    const float32 eps = m_Settings.Epsilon;
    const float32 betaM = m_Settings.MomentumBeta;
    const float32 betaV = m_Settings.VarianceBeta;

    m_FeaturesScratch.assign(n * kNeuralClothInputFeatures, 0.0f);
    m_Hidden1Scratch.assign(n * hidden, 0.0f);
    m_HiddenNbrScratch.assign(n * hidden, 0.0f);
    m_Hidden2Scratch.assign(n * hidden, 0.0f);
    m_MessageScratch.assign(n, Vector3(0.0f, 0.0f, 0.0f));

    // Aggregate degree-normalized geometric neighbor stretch messages.
    for (const NeuralClothEdge& edge : m_Edges)
    {
        const Vector3 d = m_Positions[edge.VertexB] - m_Positions[edge.VertexA];
        const float32 dist = d.Length();
        if (dist <= kMinEdgeLength)
            continue;
        const Vector3 residual = d * ((dist - edge.RestLength) / dist);
        m_MessageScratch[edge.VertexA] = m_MessageScratch[edge.VertexA] + residual;
        m_MessageScratch[edge.VertexB] = m_MessageScratch[edge.VertexB] - residual;
    }

    // Update optimizer memory and pack per-vertex normalized input features.
    for (size_t i = 0; i < n; ++i)
    {
        if (m_Pinned[i] != 0u)
            continue;

        const Vector3 g = IsFiniteVec3(gradients[i]) ? gradients[i] : Vector3(0.0f, 0.0f, 0.0f);
        const float32 gLen = g.Length();
        const Vector3 gNorm = g * (1.0f / (gLen + eps));

        Vector3& m = m_Momentum[i];
        m.x = betaM * m.x + (1.0f - betaM) * g.x;
        m.y = betaM * m.y + (1.0f - betaM) * g.y;
        m.z = betaM * m.z + (1.0f - betaM) * g.z;

        Vector3& v = m_Variance[i];
        v.x = betaV * v.x + (1.0f - betaV) * (g.x * g.x);
        v.y = betaV * v.y + (1.0f - betaV) * (g.y * g.y);
        v.z = betaV * v.z + (1.0f - betaV) * (g.z * g.z);

        const Vector3 precond(
            g.x / (std::sqrt(std::max(0.0f, v.x)) + eps),
            g.y / (std::sqrt(std::max(0.0f, v.y)) + eps),
            g.z / (std::sqrt(std::max(0.0f, v.z)) + eps));

        const float32 degree = static_cast<float32>(std::max<size_t>(1u, m_VertexEdges[i].size()));
        const Vector3 msg = m_MessageScratch[i] * (1.0f / degree);

        float32* feat = &m_FeaturesScratch[i * kNeuralClothInputFeatures];
        feat[0] = gNorm.x;
        feat[1] = gNorm.y;
        feat[2] = gNorm.z;
        feat[3] = std::log1p(std::max(0.0f, gLen));
        feat[4] = std::tanh(m.x);
        feat[5] = std::tanh(m.y);
        feat[6] = std::tanh(m.z);
        feat[7] = std::tanh(precond.x);
        feat[8] = std::tanh(precond.y);
        feat[9] = std::tanh(precond.z);
        feat[10] = std::tanh(msg.x);
        feat[11] = std::tanh(msg.y);
        feat[12] = std::tanh(msg.z);

        // Layer 1 forward pass: h1 = tanh(W1 * x + b1).
        float32* h1 = &m_Hidden1Scratch[i * hidden];
        for (uint32 r = 0u; r < hidden; ++r)
        {
            float32 acc = m_Weights.B1[r];
            const float32* row = &m_Weights.W1[static_cast<size_t>(r) * kNeuralClothInputFeatures];
            for (uint32 c = 0u; c < kNeuralClothInputFeatures; ++c)
                acc += row[c] * feat[c];
            h1[r] = std::tanh(acc);
        }
    }

    // Graph message aggregation: mean of neighbor hidden embeddings.
    for (size_t i = 0; i < n; ++i)
    {
        if (m_Pinned[i] != 0u || m_VertexEdges[i].empty())
            continue;

        float32* nbrOut = &m_HiddenNbrScratch[i * hidden];
        uint32 validNeighbors = 0u;
        for (uint32 edgeIdx : m_VertexEdges[i])
        {
            const NeuralClothEdge& edge = m_Edges[edgeIdx];
            const uint32 neighbor = (edge.VertexA == static_cast<uint32>(i)) ? edge.VertexB : edge.VertexA;
            const float32* hNbr = &m_Hidden1Scratch[static_cast<size_t>(neighbor) * hidden];
            for (uint32 c = 0u; c < hidden; ++c)
                nbrOut[c] += hNbr[c];
            ++validNeighbors;
        }
        if (validNeighbors > 0u)
        {
            const float32 invCount = 1.0f / static_cast<float32>(validNeighbors);
            for (uint32 c = 0u; c < hidden; ++c)
                nbrOut[c] *= invCount;
        }
    }

    // Layer 2 message-passing MLP + output head combined with preconditioned descent direction.
    float32 maxNorm = 0.0f;
    uint32 clampedCount = 0u;
    const float32 stepScale = std::isfinite(m_Settings.StepScale) ? std::max(0.0f, m_Settings.StepScale) : 0.015f;
    const float32 mlpScale = std::isfinite(m_Settings.MlpResidualScale) ? m_Settings.MlpResidualScale : 0.1f;

    for (size_t i = 0; i < n; ++i)
    {
        if (m_Pinned[i] != 0u)
            continue;

        const float32* h1 = &m_Hidden1Scratch[i * hidden];
        const float32* hNbr = &m_HiddenNbrScratch[i * hidden];
        float32* h2 = &m_Hidden2Scratch[i * hidden];

        for (uint32 r = 0u; r < hidden; ++r)
        {
            float32 acc = m_Weights.B2[r];
            const float32* wSelf = &m_Weights.W2Self[static_cast<size_t>(r) * hidden];
            const float32* wNbr = &m_Weights.W2Nbr[static_cast<size_t>(r) * hidden];
            for (uint32 c = 0u; c < hidden; ++c)
                acc += wSelf[c] * h1[c] + wNbr[c] * hNbr[c];
            h2[r] = std::tanh(acc);
        }

        Vector3 mlpOut(m_Weights.BOut[0], m_Weights.BOut[1], m_Weights.BOut[2]);
        for (uint32 axis = 0u; axis < kNeuralClothOutputDim; ++axis)
        {
            const float32* wRow = &m_Weights.WOut[static_cast<size_t>(axis) * hidden];
            float32 acc = 0.0f;
            for (uint32 c = 0u; c < hidden; ++c)
                acc += wRow[c] * h2[c];
            mlpOut[axis] += acc;
        }

        const Vector3 g = IsFiniteVec3(gradients[i]) ? gradients[i] : Vector3(0.0f, 0.0f, 0.0f);
        const Vector3 v = m_Variance[i];
        const Vector3 precond(
            g.x / (std::sqrt(std::max(0.0f, v.x)) + eps),
            g.y / (std::sqrt(std::max(0.0f, v.y)) + eps),
            g.z / (std::sqrt(std::max(0.0f, v.z)) + eps));

        const Vector3 rawDelta = (-stepScale * m_Weights.DirectDescentGain) * precond + (stepScale * mlpScale) * mlpOut;
        bool wasClamped = false;
        const Vector3 bounded = ClampNorm(rawDelta, m_Settings.MaxStepNorm, wasClamped);
        outDisplacements[i] = bounded;
        if (wasClamped)
            ++clampedCount;
        maxNorm = std::max(maxNorm, bounded.Length());
    }

    if (outMaxNorm != nullptr)
        *outMaxNorm = maxNorm;
    if (outClampedCount != nullptr)
        *outClampedCount = clampedCount;
}

void NeuralClothSolver::Step(float32 deltaTime, const Vector3& gravity, const Vector3& externalAcceleration)
{
    m_LastTelemetry = NeuralClothStepTelemetry{};
    const size_t n = m_Positions.size();
    if (n == 0u || !std::isfinite(deltaTime) || deltaTime <= 0.0f)
        return;

    const Vector3 safeGravity = IsFiniteVec3(gravity) ? gravity : Vector3(0.0f, 0.0f, 0.0f);
    const Vector3 safeExt = IsFiniteVec3(externalAcceleration) ? externalAcceleration : Vector3(0.0f, 0.0f, 0.0f);
    const Vector3 totalAccel = safeGravity + safeExt;

    const uint32 substeps = std::max(1u, m_Settings.Substeps);
    const uint32 iters = std::max(1u, m_Settings.IterationsPerSubstep);
    const float32 substepDt = deltaTime / static_cast<float32>(substeps);
    const float32 dampingKeep = Math::Clamp01(1.0f - m_Settings.VelocityDamping);

    std::vector<Vector3> inertiaTargets(n);
    std::vector<Vector3> gradients(n);
    std::vector<Vector3> displacements(n);
    std::vector<Vector3> trialPositions(n);
    std::vector<Vector3> trialGradients;

    float32 stepSum = 0.0f;
    uint32 stepSamples = 0u;

    for (uint32 sub = 0u; sub < substeps; ++sub)
    {
        for (size_t i = 0; i < n; ++i)
        {
            m_PrevPositions[i] = m_Positions[i];
            if (m_Pinned[i] != 0u)
            {
                inertiaTargets[i] = m_Positions[i];
                continue;
            }
            const Vector3 predicted = m_Positions[i] + m_Velocities[i] * (substepDt * dampingKeep) +
                                      totalAccel * (substepDt * substepDt);
            inertiaTargets[i] = predicted;
            m_Positions[i] = predicted;
        }

        for (uint32 iter = 0u; iter < iters; ++iter)
        {
            const float32 energyBefore = ComputeImplicitEnergyAndGradient(m_Positions, inertiaTargets, substepDt, gradients);
            // Match ClothVbdSolver's telemetry contract: compare InitialEnergy and FinalEnergy
            // against the same substep's implicit-Euler objective (the final substep).
            if (iter == 0u)
                m_LastTelemetry.InitialEnergy = energyBefore;

            float32 iterMaxNorm = 0.0f;
            uint32 iterClamped = 0u;
            PredictVertexDisplacements(gradients, displacements, &iterMaxNorm, &iterClamped);
            m_LastTelemetry.ClampedVertexCount += iterClamped;

            float32 alpha = 1.0f;
            bool accepted = false;
            float32 acceptedEnergy = energyBefore;

            if (m_Settings.EnableEnergyDescentGuard)
            {
                for (uint32 bt = 0u; bt <= m_Settings.MaxBacktrackSteps; ++bt)
                {
                    for (size_t i = 0; i < n; ++i)
                        trialPositions[i] = (m_Pinned[i] != 0u) ? m_Positions[i] : (m_Positions[i] + displacements[i] * alpha);

                    const float32 trialEnergy = ComputeImplicitEnergyAndGradient(trialPositions, inertiaTargets, substepDt, trialGradients);
                    if (std::isfinite(trialEnergy) && trialEnergy <= energyBefore)
                    {
                        m_Positions.swap(trialPositions);
                        acceptedEnergy = trialEnergy;
                        accepted = true;
                        break;
                    }
                    alpha *= 0.5f;
                    ++m_LastTelemetry.BacktrackCount;
                }
            }
            else
            {
                for (size_t i = 0; i < n; ++i)
                {
                    if (m_Pinned[i] == 0u)
                        m_Positions[i] = m_Positions[i] + displacements[i];
                }
                acceptedEnergy = ComputeImplicitEnergy(inertiaTargets, substepDt);
                accepted = true;
            }

            if (accepted)
            {
                for (size_t i = 0; i < n; ++i)
                {
                    if (m_Pinned[i] != 0u)
                        continue;
                    const float32 dLen = (displacements[i] * alpha).Length();
                    stepSum += dLen;
                    ++stepSamples;
                    m_LastTelemetry.MaxVertexStepNorm = std::max(m_LastTelemetry.MaxVertexStepNorm, dLen);
                }
                m_LastTelemetry.FinalEnergy = acceptedEnergy;
            }
            else
            {
                m_LastTelemetry.FinalEnergy = energyBefore;
            }

            ++m_LastTelemetry.IterationsExecuted;
        }

        const float32 invDt = 1.0f / substepDt;
        for (size_t i = 0; i < n; ++i)
        {
            if (m_Pinned[i] != 0u)
            {
                m_Velocities[i] = Vector3(0.0f, 0.0f, 0.0f);
                continue;
            }
            m_Velocities[i] = (m_Positions[i] - m_PrevPositions[i]) * invDt;
            if (!IsFiniteVec3(m_Positions[i]) || !IsFiniteVec3(m_Velocities[i]))
                m_LastTelemetry.AllFinite = false;
        }
    }

    if (stepSamples > 0u)
        m_LastTelemetry.MeanVertexStepNorm = stepSum / static_cast<float32>(stepSamples);
}

NeuralClothGradientVerificationResult NeuralClothSolver::RunGradientDescentVerificationStep(float32 parameterLearningRate)
{
    NeuralClothGradientVerificationResult result{};
    const size_t n = m_Positions.size();
    if (n == 0u || !m_Weights.IsValid())
        return result;

    const float32 lr = (std::isfinite(parameterLearningRate) && parameterLearningRate > 0.0f)
        ? parameterLearningRate
        : 0.05f;

    std::vector<Vector3> pinnedSnapshot = m_Positions;
    std::vector<Vector3> gradients;
    result.EnergyBefore = ComputeStretchEnergyAndGradient(gradients);

    std::vector<Vector3> displacements;
    float32 maxNorm = 0.0f;
    uint32 clamped = 0u;
    PredictVertexDisplacements(gradients, displacements, &maxNorm, &clamped);
    result.MaxStepNorm = maxNorm;

    // Pure-CPU analytic parameter update on shared DirectDescentGain and BOut minimizing
    // first-order stretch energy delta: dE/dGain = sum_i dot(g_i, -stepScale * precond_i).
    const float32 eps = m_Settings.Epsilon;
    const float32 stepScale = std::max(1.0e-5f, m_Settings.StepScale);
    float32 dEnergyDGain = 0.0f;
    Vector3 dEnergyDBias(0.0f, 0.0f, 0.0f);

    for (size_t i = 0; i < n; ++i)
    {
        if (m_Pinned[i] != 0u)
            continue;
        const Vector3 v = m_Variance[i];
        const Vector3 precond(
            gradients[i].x / (std::sqrt(std::max(0.0f, v.x)) + eps),
            gradients[i].y / (std::sqrt(std::max(0.0f, v.y)) + eps),
            gradients[i].z / (std::sqrt(std::max(0.0f, v.z)) + eps));
        dEnergyDGain += Vector3::Dot(gradients[i], -stepScale * precond);
        dEnergyDBias = dEnergyDBias + gradients[i] * (stepScale * m_Settings.MlpResidualScale);
    }

    if (std::isfinite(dEnergyDGain))
        m_Weights.DirectDescentGain = std::clamp(m_Weights.DirectDescentGain - lr * dEnergyDGain * 1.0e-3f, 0.05f, 4.0f);
    for (uint32 axis = 0u; axis < kNeuralClothOutputDim; ++axis)
    {
        if (std::isfinite(dEnergyDBias[axis]))
            m_Weights.BOut[axis] = std::clamp(m_Weights.BOut[axis] - lr * dEnergyDBias[axis] * 1.0e-3f, -1.0f, 1.0f);
    }

    // Backtracking apply ensuring finite bounded update strictly reduces stretch energy.
    float32 alpha = 1.0f;
    std::vector<Vector3> trial(n);
    float32 bestEnergy = result.EnergyBefore;
    float32 bestMaxNorm = 0.0f;
    bool accepted = false;

    for (uint32 bt = 0u; bt <= 10u; ++bt)
    {
        float32 trialMaxNorm = 0.0f;
        for (size_t i = 0; i < n; ++i)
        {
            if (m_Pinned[i] != 0u)
            {
                trial[i] = m_Positions[i];
            }
            else
            {
                const Vector3 step = displacements[i] * alpha;
                trial[i] = m_Positions[i] + step;
                trialMaxNorm = std::max(trialMaxNorm, step.Length());
            }
        }

        const float32 trialEnergy = ComputeStretchEnergyForPositions(trial, m_Edges);
        if (std::isfinite(trialEnergy) && trialEnergy < result.EnergyBefore)
        {
            m_Positions.swap(trial);
            bestEnergy = trialEnergy;
            bestMaxNorm = trialMaxNorm;
            accepted = true;
            break;
        }
        alpha *= 0.5f;
    }

    result.EnergyAfter = bestEnergy;
    result.MaxStepNorm = accepted ? bestMaxNorm : maxNorm;
    result.UpdatedDirectDescentGain = m_Weights.DirectDescentGain;
    result.UpdatedOutputBiasNorm = Vector3(m_Weights.BOut[0], m_Weights.BOut[1], m_Weights.BOut[2]).Length();

    float32 maxPinDrift = 0.0f;
    bool allFinite = std::isfinite(result.EnergyBefore) && std::isfinite(result.EnergyAfter) &&
                     std::isfinite(result.MaxStepNorm) && m_Weights.IsValid();
    for (size_t i = 0; i < n; ++i)
    {
        if (!IsFiniteVec3(m_Positions[i]))
            allFinite = false;
        if (m_Pinned[i] != 0u)
            maxPinDrift = std::max(maxPinDrift, (m_Positions[i] - pinnedSnapshot[i]).Length());
    }

    result.PinnedMaxDrift = maxPinDrift;
    result.AllFinite = allFinite;
    result.StepWithinBounds = result.MaxStepNorm <= m_Settings.MaxStepNorm + 1.0e-5f;
    result.EnergyReduced = accepted && (result.EnergyAfter < result.EnergyBefore);
    return result;
}

} // namespace GameEngine::Physics
