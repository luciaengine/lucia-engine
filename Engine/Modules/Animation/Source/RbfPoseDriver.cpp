#include "Animation/RbfPoseDriver.h"

#include "Animation/QuaternionMath.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Animation
{
namespace
{
constexpr double kPivotEpsilon = 1e-12;
constexpr double kMinRadius = 1e-5;
constexpr double kTpsZeroDistance = 1e-8;

// Solve A * X = B in place using Gaussian elimination with partial pivoting.
// A is dim x dim row-major; B is dim x rhsCols row-major.
bool SolveLinearSystem(std::vector<double>& matrix,
                       std::vector<double>& rhs,
                       size_t dim,
                       size_t rhsCols)
{
    for (size_t col = 0u; col < dim; ++col)
    {
        size_t pivotRow = col;
        double bestAbs = std::abs(matrix[col * dim + col]);
        for (size_t row = col + 1u; row < dim; ++row)
        {
            const double val = std::abs(matrix[row * dim + col]);
            if (val > bestAbs)
            {
                bestAbs = val;
                pivotRow = row;
            }
        }

        if (bestAbs < kPivotEpsilon || !std::isfinite(bestAbs))
            return false;

        if (pivotRow != col)
        {
            for (size_t c = col; c < dim; ++c)
                std::swap(matrix[col * dim + c], matrix[pivotRow * dim + c]);
            for (size_t c = 0u; c < rhsCols; ++c)
                std::swap(rhs[col * rhsCols + c], rhs[pivotRow * rhsCols + c]);
        }

        const double diag = matrix[col * dim + col];
        for (size_t row = col + 1u; row < dim; ++row)
        {
            const double factor = matrix[row * dim + col] / diag;
            matrix[row * dim + col] = 0.0;
            for (size_t c = col + 1u; c < dim; ++c)
                matrix[row * dim + c] -= factor * matrix[col * dim + c];
            for (size_t c = 0u; c < rhsCols; ++c)
                rhs[row * rhsCols + c] -= factor * rhs[col * rhsCols + c];
        }
    }

    for (size_t rowPlusOne = dim; rowPlusOne > 0u; --rowPlusOne)
    {
        const size_t row = rowPlusOne - 1u;
        const double diag = matrix[row * dim + row];
        for (size_t c = 0u; c < rhsCols; ++c)
        {
            double sum = rhs[row * rhsCols + c];
            for (size_t col = row + 1u; col < dim; ++col)
                sum -= matrix[row * dim + col] * rhs[col * rhsCols + c];
            rhs[row * rhsCols + c] = sum / diag;
        }
    }

    return true;
}

double EuclideanDistance(const double* a, const double* b, size_t dim)
{
    double sumSq = 0.0;
    for (size_t i = 0u; i < dim; ++i)
    {
        const double d = a[i] - b[i];
        sumSq += d * d;
    }
    return std::sqrt(sumSq);
}
} // namespace

double RbfPoseDriver::EvaluateKernel(double distance) const
{
    switch (m_Config.Kernel)
    {
        case RbfKernel::Gaussian:
        {
            const double sigma = std::max(kMinRadius, static_cast<double>(m_Config.Radius));
            const double scaled = distance / sigma;
            return std::exp(-(scaled * scaled));
        }
        case RbfKernel::ThinPlateSpline:
        {
            if (distance <= kTpsZeroDistance)
                return 0.0;
            return distance * distance * std::log(distance);
        }
        case RbfKernel::Linear:
            return distance;
    }
    return 0.0;
}

bool RbfPoseDriver::SolveSystem(bool usePolynomialTail, size_t polyDim)
{
    const size_t n = m_SampleCount;
    const size_t dim = usePolynomialTail ? (n + polyDim) : n;
    const double reg = std::max(0.0, static_cast<double>(m_Config.Regularization));

    std::vector<double> matrix(dim * dim, 0.0);
    std::vector<double> rhs(dim * m_OutputDim, 0.0);

    for (size_t i = 0u; i < n; ++i)
    {
        for (size_t j = 0u; j < n; ++j)
        {
            const double dist = EuclideanDistance(
                m_SampleInputs.data() + i * m_InputDim,
                m_SampleInputs.data() + j * m_InputDim,
                m_InputDim);
            matrix[i * dim + j] = EvaluateKernel(dist);
        }
        matrix[i * dim + i] += reg;

        if (usePolynomialTail)
        {
            matrix[i * dim + n] = 1.0;
            matrix[n * dim + i] = 1.0;
            for (size_t d = 1u; d < polyDim; ++d)
            {
                const double xVal = m_SampleInputs[i * m_InputDim + (d - 1u)];
                matrix[i * dim + (n + d)] = xVal;
                matrix[(n + d) * dim + i] = xVal;
            }
        }
    }

    for (size_t i = 0u; i < n; ++i)
    {
        for (size_t c = 0u; c < m_OutputDim; ++c)
            rhs[i * m_OutputDim + c] = m_RbfWeights[i * m_OutputDim + c];
    }

    if (!SolveLinearSystem(matrix, rhs, dim, m_OutputDim))
        return false;

    m_RbfWeights.assign(rhs.begin(), rhs.begin() + static_cast<std::ptrdiff_t>(n * m_OutputDim));
    if (usePolynomialTail)
        m_PolyWeights.assign(rhs.begin() + static_cast<std::ptrdiff_t>(n * m_OutputDim), rhs.end());
    else
        m_PolyWeights.clear();

    m_HasPolynomialTail = usePolynomialTail;
    m_PolyDim = usePolynomialTail ? polyDim : 0u;
    return true;
}

bool RbfPoseDriver::Build(std::span<const RbfPoseSample> samples, const RbfSolverConfig& config)
{
    Clear();
    if (samples.empty())
        return false;

    const size_t inputDim = samples.front().Input.size();
    const size_t outputDim = samples.front().OutputWeights.size();
    if (inputDim == 0u || outputDim == 0u)
        return false;

    for (const RbfPoseSample& sample : samples)
    {
        if (sample.Input.size() != inputDim || sample.OutputWeights.size() != outputDim)
            return false;
        for (float v : sample.Input)
        {
            if (!std::isfinite(v))
                return false;
        }
        for (float v : sample.OutputWeights)
        {
            if (!std::isfinite(v))
                return false;
        }
    }

    m_Config = config;
    m_InputDim = inputDim;
    m_OutputDim = outputDim;
    m_SampleCount = samples.size();

    m_SampleInputs.resize(m_SampleCount * m_InputDim);
    std::vector<double> targetOutputs(m_SampleCount * m_OutputDim);
    for (size_t i = 0u; i < m_SampleCount; ++i)
    {
        for (size_t d = 0u; d < m_InputDim; ++d)
            m_SampleInputs[i * m_InputDim + d] = static_cast<double>(samples[i].Input[d]);
        for (size_t c = 0u; c < m_OutputDim; ++c)
            targetOutputs[i * m_OutputDim + c] = static_cast<double>(samples[i].OutputWeights[c]);
    }

    auto resetTargets = [this, &targetOutputs]() { m_RbfWeights = targetOutputs; };

    bool solved = false;
    if (m_Config.Kernel == RbfKernel::ThinPlateSpline || m_Config.Kernel == RbfKernel::Linear)
    {
        // Prefer full affine polynomial tail when enough samples exist; fall back cleanly on
        // rank-deficient feature subsets (e.g. quaternions with a constant component).
        if (m_SampleCount >= m_InputDim + 1u)
        {
            resetTargets();
            solved = SolveSystem(true, m_InputDim + 1u);
        }
        if (!solved)
        {
            resetTargets();
            solved = SolveSystem(true, 1u);
        }
    }

    if (!solved)
    {
        resetTargets();
        const float savedReg = m_Config.Regularization;
        if (m_Config.Kernel != RbfKernel::Gaussian && m_Config.Regularization < 1e-6f)
            m_Config.Regularization = 1e-6f;
        solved = SolveSystem(false, 0u);
        m_Config.Regularization = savedReg;
    }

    if (!solved)
    {
        Clear();
        return false;
    }

    m_Built = true;
    return true;
}

void RbfPoseDriver::Clear()
{
    m_Built = false;
    m_HasPolynomialTail = false;
    m_PolyDim = 0u;
    m_InputDim = 0u;
    m_OutputDim = 0u;
    m_SampleCount = 0u;
    m_SampleInputs.clear();
    m_RbfWeights.clear();
    m_PolyWeights.clear();
}

bool RbfPoseDriver::Solve(std::span<const float> input, std::span<float> outWeights) const
{
    if (!m_Built || input.size() != m_InputDim || outWeights.size() < m_OutputDim)
        return false;

    std::vector<double> query(m_InputDim);
    for (size_t d = 0u; d < m_InputDim; ++d)
    {
        if (!std::isfinite(input[d]))
            return false;
        query[d] = static_cast<double>(input[d]);
    }

    std::vector<double> accum(m_OutputDim, 0.0);
    for (size_t i = 0u; i < m_SampleCount; ++i)
    {
        const double dist = EuclideanDistance(query.data(), m_SampleInputs.data() + i * m_InputDim, m_InputDim);
        const double phi = EvaluateKernel(dist);
        for (size_t c = 0u; c < m_OutputDim; ++c)
            accum[c] += phi * m_RbfWeights[i * m_OutputDim + c];
    }

    if (m_HasPolynomialTail)
    {
        for (size_t c = 0u; c < m_OutputDim; ++c)
        {
            accum[c] += m_PolyWeights[c];
            for (size_t d = 1u; d < m_PolyDim; ++d)
                accum[c] += m_PolyWeights[d * m_OutputDim + c] * query[d - 1u];
        }
    }

    float sum = 0.0f;
    for (size_t c = 0u; c < m_OutputDim; ++c)
    {
        float value = static_cast<float>(accum[c]);
        if (m_Config.ClampOutputWeights)
            value = Math::Clamp01(value);
        if (std::abs(value) < m_Config.MinWeightThreshold)
            value = 0.0f;
        outWeights[c] = value;
        sum += value;
    }

    if (m_Config.NormalizeWeights && sum > 1e-6f)
    {
        const float invSum = 1.0f / sum;
        for (size_t c = 0u; c < m_OutputDim; ++c)
            outWeights[c] *= invSum;
    }

    return true;
}

bool RbfPoseDriver::SolvePose(std::span<const float> input, std::vector<float>& outWeights) const
{
    if (!m_Built)
        return false;
    outWeights.resize(m_OutputDim);
    return Solve(input, outWeights);
}

void RbfPoseDriver::AppendQuaternionFeatures(const Mathematics::Quaternion& rotation,
                                             std::vector<float>& outFeatures)
{
    glm::quat g = rotation.Normalized().GetGLM();
    if (g.w < 0.0f)
        g = glm::quat(-g.w, -g.x, -g.y, -g.z);
    outFeatures.push_back(g.x);
    outFeatures.push_back(g.y);
    outFeatures.push_back(g.z);
    outFeatures.push_back(g.w);
}

void RbfPoseDriver::ApplyCorrectiveBones(AnimationPose& pose,
                                         std::span<const float> weights,
                                         std::span<const RbfCorrectiveBone> correctives)
{
    for (const RbfCorrectiveBone& corrective : correctives)
    {
        if (corrective.BoneIndex >= pose.BoneCount || corrective.WeightIndex >= weights.size())
            continue;
        const float w = weights[corrective.WeightIndex];
        if (std::abs(w) <= 1e-6f)
            continue;
        pose.Positions[corrective.BoneIndex] =
            pose.Positions[corrective.BoneIndex] + corrective.TranslationOffset * w;
        const Mathematics::Quaternion rotDelta =
            SlerpShort(Mathematics::Quaternion::Identity(), corrective.RotationOffset.Normalized(), w);
        pose.Rotations[corrective.BoneIndex] = (pose.Rotations[corrective.BoneIndex] * rotDelta).Normalized();
        pose.Scales[corrective.BoneIndex] =
            pose.Scales[corrective.BoneIndex] + corrective.ScaleOffset * w;
    }
}

} // namespace GameEngine::Animation
