#pragma once

#include "Animation/AnimationPose.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Animation
{

enum class RbfKernel : uint8_t
{
    Gaussian,
    ThinPlateSpline,
    Linear,
};

struct RbfPoseSample
{
    std::vector<float> Input;
    std::vector<float> OutputWeights;
};

struct RbfSolverConfig
{
    RbfKernel Kernel = RbfKernel::Gaussian;
    float Radius = 1.0f;
    float Regularization = 1e-4f;
    bool ClampOutputWeights = false;
    bool NormalizeWeights = false;
    float MinWeightThreshold = 0.0f;
};

/// Corrective bone delta driven by an RBF solver output weight.
struct RbfCorrectiveBone
{
    uint32_t BoneIndex = 0u;
    uint32_t WeightIndex = 0u;
    Mathematics::Vector3 TranslationOffset{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion RotationOffset = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 ScaleOffset{0.0f, 0.0f, 0.0f};
};

/// Radial basis function solver mapping arbitrary pose feature vectors to
/// corrective bone or morph weights using a regularized linear solve.
/// Supports Gaussian, thin-plate spline (with polynomial tail), and linear kernels.
class RbfPoseDriver
{
public:
    bool Build(std::span<const RbfPoseSample> samples, const RbfSolverConfig& config = {});
    void Clear();

    /// Evaluate the RBF solver into a caller-supplied buffer of size >= GetOutputDimension().
    bool Solve(std::span<const float> input, std::span<float> outWeights) const;

    /// Convenience overload resizing outWeights to GetOutputDimension().
    bool SolvePose(std::span<const float> input, std::vector<float>& outWeights) const;

    bool IsBuilt() const { return m_Built; }
    size_t GetInputDimension() const { return m_InputDim; }
    size_t GetOutputDimension() const { return m_OutputDim; }
    size_t GetSampleCount() const { return m_SampleCount; }
    const RbfSolverConfig& GetConfig() const { return m_Config; }

    /// Append a hemisphere-canonicalized quaternion (w >= 0) as 4 pose features.
    static void AppendQuaternionFeatures(const Mathematics::Quaternion& rotation,
                                         std::vector<float>& outFeatures);

    /// Apply weighted corrective bone deltas onto an AnimationPose.
    static void ApplyCorrectiveBones(AnimationPose& pose,
                                     std::span<const float> weights,
                                     std::span<const RbfCorrectiveBone> correctives);

private:
    double EvaluateKernel(double distance) const;
    bool SolveSystem(bool usePolynomialTail, size_t polyDim);

    RbfSolverConfig m_Config{};
    bool m_Built = false;
    bool m_HasPolynomialTail = false;
    size_t m_PolyDim = 0u;
    size_t m_InputDim = 0u;
    size_t m_OutputDim = 0u;
    size_t m_SampleCount = 0u;

    // Flattened sample inputs: m_SampleCount * m_InputDim.
    std::vector<double> m_SampleInputs;
    // Flattened RBF weights: m_SampleCount * m_OutputDim.
    std::vector<double> m_RbfWeights;
    // Flattened polynomial coefficients (TPS / Linear): m_PolyDim * m_OutputDim.
    std::vector<double> m_PolyWeights;
};

} // namespace GameEngine::Animation
