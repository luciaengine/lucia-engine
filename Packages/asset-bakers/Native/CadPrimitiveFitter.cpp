#include "AssetBakers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <numeric>
#include <vector>

namespace GameEngine::AssetBakers
{
namespace
{

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kDegToRad = kPi / 180.0f;

struct FaceSample
{
    std::uint32_t FaceIndex = 0;
    Mathematics::Vector3 Center{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    float Area = 1.0f;
};

struct XorShift32
{
    std::uint32_t State = 1337u;

    std::uint32_t Next()
    {
        std::uint32_t x = State;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        State = x;
        return x;
    }

    std::uint32_t Index(std::uint32_t limit)
    {
        return (limit > 0u) ? (Next() % limit) : 0u;
    }
};

// Solves symmetric 3x3 eigenproblem A * v = lambda * v using Jacobi rotations.
// Returns eigenvalues sorted ascending and corresponding unit eigenvectors as columns.
void EigenSymmetric3x3(const std::array<std::array<double, 3>, 3>& inputA,
                       std::array<double, 3>& outValues,
                       std::array<Mathematics::Vector3, 3>& outVectors)
{
    auto a = inputA;
    std::array<std::array<double, 3>, 3> v = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};

    for (int iter = 0; iter < 40; ++iter)
    {
        int p = 0, q = 1;
        double maxOff = std::fabs(a[0][1]);
        if (std::fabs(a[0][2]) > maxOff)
        {
            p = 0;
            q = 2;
            maxOff = std::fabs(a[0][2]);
        }
        if (std::fabs(a[1][2]) > maxOff)
        {
            p = 1;
            q = 2;
            maxOff = std::fabs(a[1][2]);
        }
        if (maxOff < 1.0e-12)
            break;

        const double app = a[p][p];
        const double aqq = a[q][q];
        const double apq = a[p][q];
        const double phi = 0.5 * std::atan2(2.0 * apq, aqq - app);
        const double c = std::cos(phi);
        const double s = std::sin(phi);

        for (int k = 0; k < 3; ++k)
        {
            if (k == p || k == q)
                continue;
            const double akp = a[k][p];
            const double akq = a[k][q];
            a[k][p] = a[p][k] = c * akp - s * akq;
            a[k][q] = a[q][k] = s * akp + c * akq;
        }
        a[p][p] = c * c * app - 2.0 * s * c * apq + s * s * aqq;
        a[q][q] = s * s * app + 2.0 * s * c * apq + c * c * aqq;
        a[p][q] = a[q][p] = 0.0;

        for (int k = 0; k < 3; ++k)
        {
            const double vkp = v[k][p];
            const double vkq = v[k][q];
            v[k][p] = c * vkp - s * vkq;
            v[k][q] = s * vkp + c * vkq;
        }
    }

    std::array<int, 3> order = {0, 1, 2};
    std::sort(order.begin(), order.end(), [&](int i, int j) { return a[i][i] < a[j][j]; });
    for (int i = 0; i < 3; ++i)
    {
        const int col = order[i];
        outValues[i] = a[col][col];
        outVectors[i] = Mathematics::Vector3(
            static_cast<float>(v[0][col]),
            static_cast<float>(v[1][col]),
            static_cast<float>(v[2][col])).NormalizeOr({0.0f, 1.0f, 0.0f});
    }
}

template <std::size_t N>
bool SolveLinearSystem(std::array<std::array<double, N>, N> a,
                       std::array<double, N> b,
                       std::array<double, N>& outX)
{
    for (std::size_t col = 0; col < N; ++col)
    {
        std::size_t pivot = col;
        double bestAbs = std::fabs(a[col][col]);
        for (std::size_t row = col + 1; row < N; ++row)
        {
            const double mag = std::fabs(a[row][col]);
            if (mag > bestAbs)
            {
                bestAbs = mag;
                pivot = row;
            }
        }
        if (bestAbs < 1.0e-11)
            return false;
        if (pivot != col)
        {
            std::swap(a[pivot], a[col]);
            std::swap(b[pivot], b[col]);
        }

        const double diag = a[col][col];
        for (std::size_t row = col + 1; row < N; ++row)
        {
            const double factor = a[row][col] / diag;
            a[row][col] = 0.0;
            for (std::size_t k = col + 1; k < N; ++k)
                a[row][k] -= factor * a[col][k];
            b[row] -= factor * b[col];
        }
    }

    for (int row = static_cast<int>(N) - 1; row >= 0; --row)
    {
        double sum = b[static_cast<std::size_t>(row)];
        for (std::size_t k = static_cast<std::size_t>(row) + 1; k < N; ++k)
            sum -= a[static_cast<std::size_t>(row)][k] * outX[k];
        outX[static_cast<std::size_t>(row)] = sum / a[static_cast<std::size_t>(row)][static_cast<std::size_t>(row)];
    }
    return true;
}

void BuildBasis(const Mathematics::Vector3& axis,
                Mathematics::Vector3& outU,
                Mathematics::Vector3& outV)
{
    const Mathematics::Vector3 ref = (std::fabs(axis.y) < 0.9f)
        ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
        : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    outU = Mathematics::Vector3::Cross(ref, axis).NormalizeOr({1.0f, 0.0f, 0.0f});
    outV = Mathematics::Vector3::Cross(axis, outU).NormalizeOr({0.0f, 0.0f, 1.0f});
}

bool FitCircle2D(const std::vector<Mathematics::Vector2>& points,
                 Mathematics::Vector2& outCenter,
                 float& outRadius)
{
    if (points.size() < 3u)
        return false;

    double meanX = 0.0, meanY = 0.0;
    for (const auto& p : points)
    {
        meanX += p.x;
        meanY += p.y;
    }
    const double invN = 1.0 / static_cast<double>(points.size());
    meanX *= invN;
    meanY *= invN;

    // Solve 2*cx*x + 2*cy*y + c0 = x^2 + y^2 in centered coordinates.
    std::array<std::array<double, 3>, 3> ata{};
    std::array<double, 3> atb{};
    for (const auto& p : points)
    {
        const double x = static_cast<double>(p.x) - meanX;
        const double y = static_cast<double>(p.y) - meanY;
        const double row[3] = {2.0 * x, 2.0 * y, 1.0};
        const double rhs = x * x + y * y;
        for (int r = 0; r < 3; ++r)
        {
            for (int c = 0; c < 3; ++c)
                ata[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] += row[r] * row[c];
            atb[static_cast<std::size_t>(r)] += row[r] * rhs;
        }
    }

    std::array<double, 3> sol{};
    if (!SolveLinearSystem<3>(ata, atb, sol))
        return false;

    const double cx = sol[0];
    const double cy = sol[1];
    const double rSq = sol[2] + cx * cx + cy * cy;
    if (!std::isfinite(rSq) || rSq <= 1.0e-8)
        return false;

    outCenter = Mathematics::Vector2(static_cast<float>(cx + meanX), static_cast<float>(cy + meanY));
    outRadius = static_cast<float>(std::sqrt(rSq));
    return std::isfinite(outRadius) && outRadius > 1.0e-4f;
}

std::array<std::array<double, 3>, 3> ComputeCovariance(std::span<const FaceSample> faces,
                                                       std::span<const std::uint32_t> indices,
                                                       bool useNormals,
                                                       Mathematics::Vector3& outMean)
{
    double mx = 0.0, my = 0.0, mz = 0.0;
    for (std::uint32_t idx : indices)
    {
        const Mathematics::Vector3& v = useNormals ? faces[idx].Normal : faces[idx].Center;
        mx += v.x;
        my += v.y;
        mz += v.z;
    }
    const double invN = indices.empty() ? 0.0 : (1.0 / static_cast<double>(indices.size()));
    mx *= invN;
    my *= invN;
    mz *= invN;
    outMean = Mathematics::Vector3(static_cast<float>(mx), static_cast<float>(my), static_cast<float>(mz));

    std::array<std::array<double, 3>, 3> cov{};
    for (std::uint32_t idx : indices)
    {
        const Mathematics::Vector3& v = useNormals ? faces[idx].Normal : faces[idx].Center;
        const double d[3] = {v.x - mx, v.y - my, v.z - mz};
        for (int r = 0; r < 3; ++r)
        {
            for (int c = 0; c < 3; ++c)
                cov[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] += d[r] * d[c];
        }
    }
    return cov;
}

Mathematics::Vector3 AnalyticPrimitiveNormal(const Mathematics::Vector3& point,
                                              const FittedPrimitive& primitive)
{
    const Mathematics::Vector3 axis = primitive.Axis.NormalizeOr({0.0f, 1.0f, 0.0f});
    const Mathematics::Vector3 rel = point - primitive.Origin;

    switch (primitive.Type)
    {
    case PrimitiveType::Plane:
        return axis;
    case PrimitiveType::Sphere:
        return rel.NormalizeOr(axis);
    case PrimitiveType::Cylinder:
    {
        const float z = Mathematics::Vector3::Dot(rel, axis);
        const Mathematics::Vector3 radial = rel - axis * z;
        return radial.NormalizeOr(axis);
    }
    case PrimitiveType::Cone:
    {
        const float z = Mathematics::Vector3::Dot(rel, axis);
        const Mathematics::Vector3 radial = rel - axis * z;
        const Mathematics::Vector3 radialDir = radial.NormalizeOr({1.0f, 0.0f, 0.0f});
        return (radialDir * std::cos(primitive.HalfAngleRadians) -
                axis * std::sin(primitive.HalfAngleRadians)).NormalizeOr(axis);
    }
    case PrimitiveType::Torus:
    {
        const float z = Mathematics::Vector3::Dot(rel, axis);
        const Mathematics::Vector3 radial = rel - axis * z;
        const Mathematics::Vector3 radialDir = radial.NormalizeOr({1.0f, 0.0f, 0.0f});
        const Mathematics::Vector3 ringPoint = primitive.Origin + radialDir * primitive.Radius;
        return (point - ringPoint).NormalizeOr(axis);
    }
    case PrimitiveType::Unknown:
        return axis;
    }
    return axis;
}

void EvaluatePrimitiveResiduals(std::span<const FaceSample> faces,
                                std::span<const std::uint32_t> subset,
                                float distanceTolerance,
                                float cosNormalTolerance,
                                FittedPrimitive& primitive)
{
    primitive.FaceIndices.clear();
    if (subset.empty())
    {
        primitive.RmsError = std::numeric_limits<float>::max();
        primitive.MaxError = std::numeric_limits<float>::max();
        primitive.CoveragePercent = 0.0f;
        return;
    }

    double sumSq = 0.0;
    float maxErr = 0.0f;
    for (std::uint32_t idx : subset)
    {
        const float err = PointToPrimitiveDistance(faces[idx].Center, primitive);
        const Mathematics::Vector3 expectedNormal = AnalyticPrimitiveNormal(faces[idx].Center, primitive);
        const float normalCos = std::fabs(Mathematics::Vector3::Dot(faces[idx].Normal, expectedNormal));
        if (err <= distanceTolerance && normalCos >= cosNormalTolerance)
            primitive.FaceIndices.push_back(faces[idx].FaceIndex);
        sumSq += static_cast<double>(err) * static_cast<double>(err);
        maxErr = std::max(maxErr, err);
    }
    primitive.RmsError = static_cast<float>(std::sqrt(sumSq / static_cast<double>(subset.size())));
    primitive.MaxError = maxErr;
    primitive.CoveragePercent = 100.0f * static_cast<float>(primitive.FaceIndices.size()) /
                                static_cast<float>(subset.size());
}

void EvaluateInlierOnlyMetrics(std::span<const FaceSample> faces,
                               std::span<const std::uint32_t> subset,
                               float distanceTolerance,
                               float cosNormalTolerance,
                               FittedPrimitive& primitive)
{
    primitive.FaceIndices.clear();
    double sumSq = 0.0;
    float maxErr = 0.0f;
    std::size_t inliers = 0u;
    for (std::uint32_t idx : subset)
    {
        const float err = PointToPrimitiveDistance(faces[idx].Center, primitive);
        const Mathematics::Vector3 expectedNormal = AnalyticPrimitiveNormal(faces[idx].Center, primitive);
        const float normalCos = std::fabs(Mathematics::Vector3::Dot(faces[idx].Normal, expectedNormal));
        if (err <= distanceTolerance && normalCos >= cosNormalTolerance)
        {
            primitive.FaceIndices.push_back(idx);
            sumSq += static_cast<double>(err) * static_cast<double>(err);
            maxErr = std::max(maxErr, err);
            ++inliers;
        }
    }
    primitive.RmsError = (inliers > 0u)
        ? static_cast<float>(std::sqrt(sumSq / static_cast<double>(inliers)))
        : std::numeric_limits<float>::max();
    primitive.MaxError = (inliers > 0u) ? maxErr : std::numeric_limits<float>::max();
    primitive.CoveragePercent = subset.empty()
        ? 0.0f
        : (100.0f * static_cast<float>(inliers) / static_cast<float>(subset.size()));
}

bool FitPlaneFromSubset(std::span<const FaceSample> faces,
                        std::span<const std::uint32_t> indices,
                        FittedPrimitive& outPrim)
{
    if (indices.size() < 3u)
        return false;
    Mathematics::Vector3 mean;
    const auto cov = ComputeCovariance(faces, indices, false, mean);
    std::array<double, 3> vals{};
    std::array<Mathematics::Vector3, 3> vecs{};
    EigenSymmetric3x3(cov, vals, vecs);

    outPrim = {};
    outPrim.Type = PrimitiveType::Plane;
    outPrim.Origin = mean;
    outPrim.Axis = vecs[0].NormalizeOr({0.0f, 1.0f, 0.0f});
    return true;
}

bool FitSphereFromSubset(std::span<const FaceSample> faces,
                         std::span<const std::uint32_t> indices,
                         FittedPrimitive& outPrim)
{
    if (indices.size() < 4u)
        return false;

    double mx = 0.0, my = 0.0, mz = 0.0;
    for (std::uint32_t idx : indices)
    {
        mx += faces[idx].Center.x;
        my += faces[idx].Center.y;
        mz += faces[idx].Center.z;
    }
    const double invN = 1.0 / static_cast<double>(indices.size());
    mx *= invN;
    my *= invN;
    mz *= invN;

    std::array<std::array<double, 4>, 4> ata{};
    std::array<double, 4> atb{};
    for (std::uint32_t idx : indices)
    {
        const double x = faces[idx].Center.x - mx;
        const double y = faces[idx].Center.y - my;
        const double z = faces[idx].Center.z - mz;
        const double row[4] = {2.0 * x, 2.0 * y, 2.0 * z, 1.0};
        const double rhs = x * x + y * y + z * z;
        for (int r = 0; r < 4; ++r)
        {
            for (int c = 0; c < 4; ++c)
                ata[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] += row[r] * row[c];
            atb[static_cast<std::size_t>(r)] += row[r] * rhs;
        }
    }

    std::array<double, 4> sol{};
    if (!SolveLinearSystem<4>(ata, atb, sol))
        return false;

    const double rSq = sol[3] + sol[0] * sol[0] + sol[1] * sol[1] + sol[2] * sol[2];
    if (!std::isfinite(rSq) || rSq <= 1.0e-8)
        return false;

    Mathematics::Vector3 center(
        static_cast<float>(sol[0] + mx),
        static_cast<float>(sol[1] + my),
        static_cast<float>(sol[2] + mz));
    float radius = static_cast<float>(std::sqrt(rSq));

    // Short Gauss-Newton refinement minimizing exact radial error.
    for (int iter = 0; iter < 6; ++iter)
    {
        Mathematics::Vector3 shift(0.0f, 0.0f, 0.0f);
        float sumR = 0.0f;
        for (std::uint32_t idx : indices)
        {
            const Mathematics::Vector3 d = faces[idx].Center - center;
            const float dist = d.Length();
            if (dist < 1.0e-5f)
                continue;
            const Mathematics::Vector3 dir = d * (1.0f / dist);
            sumR += dist;
            shift = shift + dir * (dist - radius);
        }
        radius = sumR / static_cast<float>(indices.size());
        center = center + shift * (0.5f / static_cast<float>(indices.size()));
    }

    if (!std::isfinite(radius) || radius <= 1.0e-4f)
        return false;

    outPrim = {};
    outPrim.Type = PrimitiveType::Sphere;
    outPrim.Origin = center;
    outPrim.Axis = Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    outPrim.Radius = radius;
    return true;
}

bool FitCylinderWithAxis(std::span<const FaceSample> faces,
                         std::span<const std::uint32_t> indices,
                         const Mathematics::Vector3& axisInput,
                         FittedPrimitive& outPrim)
{
    if (indices.size() < 4u)
        return false;
    const Mathematics::Vector3 axis = axisInput.NormalizeOr({0.0f, 1.0f, 0.0f});
    Mathematics::Vector3 u, v;
    BuildBasis(axis, u, v);

    std::vector<Mathematics::Vector2> projected;
    projected.reserve(indices.size());
    float meanZ = 0.0f;
    for (std::uint32_t idx : indices)
    {
        const Mathematics::Vector3& p = faces[idx].Center;
        projected.emplace_back(Mathematics::Vector3::Dot(p, u), Mathematics::Vector3::Dot(p, v));
        meanZ += Mathematics::Vector3::Dot(p, axis);
    }
    meanZ /= static_cast<float>(indices.size());

    Mathematics::Vector2 center2D;
    float radius = 0.0f;
    if (!FitCircle2D(projected, center2D, radius))
        return false;

    outPrim = {};
    outPrim.Type = PrimitiveType::Cylinder;
    outPrim.Origin = u * center2D.x + v * center2D.y + axis * meanZ;
    outPrim.Axis = axis;
    outPrim.Radius = radius;
    return true;
}

bool FitCylinderFromSubset(std::span<const FaceSample> faces,
                           std::span<const std::uint32_t> indices,
                           FittedPrimitive& outPrim)
{
    if (indices.size() < 6u)
        return false;
    Mathematics::Vector3 meanNormal;
    const auto normalCov = ComputeCovariance(faces, indices, true, meanNormal);
    std::array<double, 3> vals{};
    std::array<Mathematics::Vector3, 3> vecs{};
    EigenSymmetric3x3(normalCov, vals, vecs);

    // Cylinder normals lie in the plane orthogonal to the cylinder axis, so the smallest eigenvector is the axis.
    FittedPrimitive best;
    float bestRms = std::numeric_limits<float>::max();
    for (int c = 0; c < 3; ++c)
    {
        FittedPrimitive candidate;
        if (!FitCylinderWithAxis(faces, indices, vecs[static_cast<std::size_t>(c)], candidate))
            continue;
        double sumSq = 0.0;
        for (std::uint32_t idx : indices)
        {
            const float d = PointToPrimitiveDistance(faces[idx].Center, candidate);
            sumSq += static_cast<double>(d) * static_cast<double>(d);
        }
        const float rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(indices.size())));
        if (rms < bestRms)
        {
            bestRms = rms;
            best = candidate;
        }
    }
    if (best.Type != PrimitiveType::Cylinder)
        return false;
    outPrim = best;
    return true;
}

bool FitConeFromSubset(std::span<const FaceSample> faces,
                       std::span<const std::uint32_t> indices,
                       FittedPrimitive& outPrim)
{
    if (indices.size() < 6u)
        return false;

    // Cone normals trace a circle on the unit sphere orthogonal to the axis: dot(n_i, axis) = -sin(alpha).
    Mathematics::Vector3 meanNormal;
    const auto normalCov = ComputeCovariance(faces, indices, true, meanNormal);
    std::array<double, 3> vals{};
    std::array<Mathematics::Vector3, 3> vecs{};
    EigenSymmetric3x3(normalCov, vals, vecs);

    Mathematics::Vector3 axis = vecs[0].NormalizeOr({0.0f, 1.0f, 0.0f});
    float avgDot = Mathematics::Vector3::Dot(meanNormal, axis);
    if (avgDot > 0.0f)
    {
        axis = axis * -1.0f;
        avgDot = -avgDot;
    }

    const float sinAlpha = std::clamp(-avgDot, 0.05f, 0.985f);
    const float halfAngle = std::asin(sinAlpha);

    // Solve for cone apex from dot(n_i, apex) = dot(n_i, p_i).
    std::array<std::array<double, 3>, 3> nnt{};
    std::array<double, 3> nnp{};
    for (std::uint32_t idx : indices)
    {
        const Mathematics::Vector3& n = faces[idx].Normal;
        const Mathematics::Vector3& p = faces[idx].Center;
        const double rhs = Mathematics::Vector3::Dot(n, p);
        const double nv[3] = {n.x, n.y, n.z};
        for (int r = 0; r < 3; ++r)
        {
            for (int c = 0; c < 3; ++c)
                nnt[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] += nv[r] * nv[c];
            nnp[static_cast<std::size_t>(r)] += nv[r] * rhs;
        }
    }

    std::array<double, 3> apexSol{};
    if (!SolveLinearSystem<3>(nnt, nnp, apexSol))
        return false;

    const Mathematics::Vector3 apex(
        static_cast<float>(apexSol[0]),
        static_cast<float>(apexSol[1]),
        static_cast<float>(apexSol[2]));
    if (!std::isfinite(apex.x) || !std::isfinite(apex.y) || !std::isfinite(apex.z))
        return false;

    outPrim = {};
    outPrim.Type = PrimitiveType::Cone;
    outPrim.Origin = apex;
    outPrim.Axis = axis;
    outPrim.HalfAngleRadians = halfAngle;
    return true;
}

bool FitTorusWithAxis(std::span<const FaceSample> faces,
                      std::span<const std::uint32_t> indices,
                      const Mathematics::Vector3& centerInit,
                      const Mathematics::Vector3& axisInput,
                      FittedPrimitive& outPrim)
{
    if (indices.size() < 8u)
        return false;

    const Mathematics::Vector3 axis = axisInput.NormalizeOr({0.0f, 1.0f, 0.0f});
    Mathematics::Vector3 center = centerInit;

    std::vector<Mathematics::Vector2> rzPoints;
    rzPoints.reserve(indices.size());
    for (std::uint32_t idx : indices)
    {
        const Mathematics::Vector3 rel = faces[idx].Center - center;
        const float z = Mathematics::Vector3::Dot(rel, axis);
        const Mathematics::Vector3 radial = rel - axis * z;
        rzPoints.emplace_back(radial.Length(), z);
    }

    Mathematics::Vector2 circleCenter;
    float minorRadius = 0.0f;
    if (!FitCircle2D(rzPoints, circleCenter, minorRadius))
        return false;

    const float majorRadius = circleCenter.x;
    if (!std::isfinite(majorRadius) || majorRadius <= minorRadius * 0.6f || minorRadius <= 1.0e-4f)
        return false;

    center = center + axis * circleCenter.y;

    outPrim = {};
    outPrim.Type = PrimitiveType::Torus;
    outPrim.Origin = center;
    outPrim.Axis = axis;
    outPrim.Radius = majorRadius;
    outPrim.SecondaryRadius = minorRadius;
    return true;
}

bool FitTorusFromSubset(std::span<const FaceSample> faces,
                        std::span<const std::uint32_t> indices,
                        FittedPrimitive& outPrim)
{
    if (indices.size() < 12u)
        return false;

    Mathematics::Vector3 meanPos;
    const auto posCov = ComputeCovariance(faces, indices, false, meanPos);
    std::array<double, 3> vals{};
    std::array<Mathematics::Vector3, 3> vecs{};
    EigenSymmetric3x3(posCov, vals, vecs);

    FittedPrimitive best;
    float bestRms = std::numeric_limits<float>::max();
    for (int c = 0; c < 3; ++c)
    {
        FittedPrimitive candidate;
        if (!FitTorusWithAxis(faces, indices, meanPos, vecs[static_cast<std::size_t>(c)], candidate))
            continue;
        double sumSq = 0.0;
        for (std::uint32_t idx : indices)
        {
            const float d = PointToPrimitiveDistance(faces[idx].Center, candidate);
            sumSq += static_cast<double>(d) * static_cast<double>(d);
        }
        const float rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(indices.size())));
        if (rms < bestRms)
        {
            bestRms = rms;
            best = candidate;
        }
    }
    if (best.Type != PrimitiveType::Torus)
        return false;
    outPrim = best;
    return true;
}

// Finds a normal-cluster RANSAC primitive among Plane, Sphere, Cylinder, Cone, Torus on remaining faces.
bool FindBestRansacPrimitive(std::span<const FaceSample> faces,
                             std::span<const std::uint32_t> remaining,
                             const CadFitParams& params,
                             float absTol,
                             float cosNormalTol,
                             XorShift32& rng,
                             FittedPrimitive& outBest)
{
    if (remaining.size() < 2u)
        return false;

    bool foundAny = false;
    float bestScore = -1.0f;
    const std::uint32_t remCount = static_cast<std::uint32_t>(remaining.size());

    auto consider = [&](FittedPrimitive cand) {
        EvaluateInlierOnlyMetrics(faces, remaining, absTol, cosNormalTol, cand);
        if (cand.FaceIndices.empty())
            return;
        // Curved primitives must span at least 6 inliers and 3 distinct non-antiparallel normal directions
        // so opposite parallel planar faces (e.g., on a box) cannot collapse into a fake cylinder or sphere.
        if (cand.Type != PrimitiveType::Plane)
        {
            if (cand.FaceIndices.size() < 6u)
                return;
            std::vector<Mathematics::Vector3> distinctNormals;
            for (std::uint32_t idx : cand.FaceIndices)
            {
                const Mathematics::Vector3& n = faces[idx].Normal;
                bool matched = false;
                for (const Mathematics::Vector3& rep : distinctNormals)
                {
                    if (std::fabs(Mathematics::Vector3::Dot(n, rep)) >= 0.985f)
                    {
                        matched = true;
                        break;
                    }
                }
                if (!matched)
                {
                    distinctNormals.push_back(n);
                    if (distinctNormals.size() >= 3u)
                        break;
                }
            }
            if (distinctNormals.size() < 3u)
                return;
        }
        // Prefer high inlier coverage and low RMS error, with mild simplicity bonus for planes/spheres/cylinders.
        float simplicity = 1.0f;
        switch (cand.Type)
        {
        case PrimitiveType::Plane:    simplicity = 1.04f; break;
        case PrimitiveType::Sphere:   simplicity = 1.02f; break;
        case PrimitiveType::Cylinder: simplicity = 1.01f; break;
        case PrimitiveType::Cone:     simplicity = 1.00f; break;
        case PrimitiveType::Torus:    simplicity = 0.99f; break;
        default: break;
        }
        const float errFactor = 1.0f / (1.0f + cand.RmsError / std::max(absTol, 1.0e-4f));
        const float score = static_cast<float>(cand.FaceIndices.size()) * simplicity * (0.75f + 0.25f * errFactor);
        if (!foundAny || score > bestScore)
        {
            foundAny = true;
            bestScore = score;
            outBest = std::move(cand);
        }
    };

    const std::uint32_t iterations = std::max(16u, params.MaxRansacIterations);
    for (std::uint32_t iter = 0; iter < iterations; ++iter)
    {
        // 1. Seeded plane test from a single face normal (fast and exact for faceted CAD solids like boxes/caps).
        const FaceSample& f0 = faces[remaining[rng.Index(remCount)]];
        {
            FittedPrimitive plane;
            plane.Type = PrimitiveType::Plane;
            plane.Origin = f0.Center;
            plane.Axis = f0.Normal;

            std::vector<std::uint32_t> cluster;
            for (std::uint32_t idx : remaining)
            {
                const float d = PointToPrimitiveDistance(faces[idx].Center, plane);
                const float nd = std::fabs(Mathematics::Vector3::Dot(faces[idx].Normal, plane.Axis));
                if (d <= absTol && nd >= cosNormalTol)
                    cluster.push_back(idx);
            }
            if (cluster.size() >= 2u)
            {
                FittedPrimitive refined;
                if (FitPlaneFromSubset(faces, cluster, refined))
                    consider(std::move(refined));
                else
                    consider(std::move(plane));
            }
        }

        // 2. Seeded cylinder test from two non-parallel face normals: axis = normalize(cross(n0, n1)).
        const FaceSample& f1 = faces[remaining[rng.Index(remCount)]];
        const Mathematics::Vector3 crossAxis = Mathematics::Vector3::Cross(f0.Normal, f1.Normal);
        if (crossAxis.LengthSquared() > 0.08f)
        {
            const Mathematics::Vector3 axis = crossAxis.NormalizeOr({0.0f, 1.0f, 0.0f});
            std::vector<std::uint32_t> radialCluster;
            for (std::uint32_t idx : remaining)
            {
                if (std::fabs(Mathematics::Vector3::Dot(faces[idx].Normal, axis)) <= std::sin(params.NormalToleranceDegrees * kDegToRad))
                    radialCluster.push_back(idx);
            }
            if (radialCluster.size() >= 6u)
            {
                FittedPrimitive cyl;
                if (FitCylinderWithAxis(faces, radialCluster, axis, cyl))
                    consider(std::move(cyl));
            }
        }
    }

    // 3. Whole-remaining-cluster analytic fits for Sphere, Cylinder, Cone, and Torus.
    FittedPrimitive whole;
    if (FitSphereFromSubset(faces, remaining, whole))
        consider(std::move(whole));
    if (FitCylinderFromSubset(faces, remaining, whole))
        consider(std::move(whole));
    if (FitConeFromSubset(faces, remaining, whole))
        consider(std::move(whole));
    if (FitTorusFromSubset(faces, remaining, whole))
        consider(std::move(whole));

    return foundAny;
}

} // namespace

void CadFitParams::Sanitize()
{
    DistanceTolerance = std::clamp(SanitizeFloat(DistanceTolerance, 0.02f), 1.0e-5f, 0.5f);
    NormalToleranceDegrees = std::clamp(SanitizeFloat(NormalToleranceDegrees, 18.0f), 1.0f, 60.0f);
    MaxRansacIterations = std::clamp(MaxRansacIterations, 16u, 1024u);
    MinClusterFraction = std::clamp(SanitizeFloat(MinClusterFraction, 0.08f), 0.01f, 0.9f);
}

std::string_view PrimitiveTypeLabel(PrimitiveType type)
{
    switch (type)
    {
    case PrimitiveType::Unknown:  return "Unknown";
    case PrimitiveType::Plane:    return "Plane";
    case PrimitiveType::Sphere:   return "Sphere";
    case PrimitiveType::Cylinder: return "Cylinder";
    case PrimitiveType::Cone:     return "Cone";
    case PrimitiveType::Torus:    return "Torus";
    }
    return "Unknown";
}

float PointToPrimitiveDistance(const Mathematics::Vector3& point, const FittedPrimitive& primitive)
{
    const Mathematics::Vector3 axis = primitive.Axis.NormalizeOr({0.0f, 1.0f, 0.0f});
    const Mathematics::Vector3 rel = point - primitive.Origin;

    switch (primitive.Type)
    {
    case PrimitiveType::Plane:
        return std::fabs(Mathematics::Vector3::Dot(rel, axis));
    case PrimitiveType::Sphere:
        return std::fabs(rel.Length() - primitive.Radius);
    case PrimitiveType::Cylinder:
    {
        const float z = Mathematics::Vector3::Dot(rel, axis);
        const Mathematics::Vector3 radial = rel - axis * z;
        return std::fabs(radial.Length() - primitive.Radius);
    }
    case PrimitiveType::Cone:
    {
        const float z = Mathematics::Vector3::Dot(rel, axis);
        const Mathematics::Vector3 radial = rel - axis * z;
        const float r = radial.Length();
        const float cosA = std::cos(primitive.HalfAngleRadians);
        const float sinA = std::sin(primitive.HalfAngleRadians);
        const float projAlongSlant = r * sinA + z * cosA;
        if (projAlongSlant < 0.0f)
            return rel.Length();
        return std::fabs(r * cosA - z * sinA);
    }
    case PrimitiveType::Torus:
    {
        const float z = Mathematics::Vector3::Dot(rel, axis);
        const Mathematics::Vector3 radial = rel - axis * z;
        const float qx = radial.Length() - primitive.Radius;
        return std::fabs(std::sqrt(qx * qx + z * z) - primitive.SecondaryRadius);
    }
    case PrimitiveType::Unknown:
        return std::numeric_limits<float>::max();
    }
    return std::numeric_limits<float>::max();
}

CadFitResult FitCadPrimitives(const MeshData& rawMesh, const CadFitParams& rawParams)
{
    CadFitParams params = rawParams;
    params.Sanitize();

    CadFitResult out;
    if (!rawMesh.IsValid())
        return out;

    MeshData mesh = rawMesh;
    mesh.Sanitize();

    // Extract face centroids, unit face normals, and bounding box diagonal.
    Mathematics::Vector3 bMin = mesh.Positions.front();
    Mathematics::Vector3 bMax = mesh.Positions.front();
    for (const Mathematics::Vector3& p : mesh.Positions)
    {
        bMin.x = std::min(bMin.x, p.x);
        bMin.y = std::min(bMin.y, p.y);
        bMin.z = std::min(bMin.z, p.z);
        bMax.x = std::max(bMax.x, p.x);
        bMax.y = std::max(bMax.y, p.y);
        bMax.z = std::max(bMax.z, p.z);
    }
    const float diagonal = std::max(1.0e-4f, (bMax - bMin).Length());
    out.AbsoluteTolerance = params.UseRelativeTolerance
        ? (params.DistanceTolerance * diagonal)
        : params.DistanceTolerance;

    const std::size_t triCount = mesh.TriangleCount();
    std::vector<FaceSample> faces;
    faces.reserve(triCount);
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const std::uint32_t i0 = mesh.Indices[t * 3u + 0u];
        const std::uint32_t i1 = mesh.Indices[t * 3u + 1u];
        const std::uint32_t i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Positions.size() || i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
            continue;
        const Mathematics::Vector3& p0 = mesh.Positions[i0];
        const Mathematics::Vector3& p1 = mesh.Positions[i1];
        const Mathematics::Vector3& p2 = mesh.Positions[i2];
        const Mathematics::Vector3 cross = Mathematics::Vector3::Cross(p1 - p0, p2 - p0);
        const float len = cross.Length();
        if (len < 1.0e-8f)
            continue;
        FaceSample s;
        s.FaceIndex = static_cast<std::uint32_t>(t);
        s.Center = (p0 + p1 + p2) * (1.0f / 3.0f);
        s.Normal = cross * (1.0f / len);
        s.Area = 0.5f * len;
        faces.push_back(s);
    }

    if (faces.empty())
        return out;

    std::vector<std::uint32_t> allIndices(faces.size());
    std::iota(allIndices.begin(), allIndices.end(), 0u);

    const float cosNormalTol = std::cos(params.NormalToleranceDegrees * kDegToRad);

    // Step 1: Evaluate global best single analytic primitive with simplicity tie-breaking.
    std::vector<FittedPrimitive> candidates;
    FittedPrimitive cand;
    if (FitPlaneFromSubset(faces, allIndices, cand))
    {
        EvaluatePrimitiveResiduals(faces, allIndices, out.AbsoluteTolerance, cosNormalTol, cand);
        candidates.push_back(std::move(cand));
    }
    if (FitSphereFromSubset(faces, allIndices, cand))
    {
        EvaluatePrimitiveResiduals(faces, allIndices, out.AbsoluteTolerance, cosNormalTol, cand);
        candidates.push_back(std::move(cand));
    }
    if (FitCylinderFromSubset(faces, allIndices, cand))
    {
        EvaluatePrimitiveResiduals(faces, allIndices, out.AbsoluteTolerance, cosNormalTol, cand);
        candidates.push_back(std::move(cand));
    }
    if (FitConeFromSubset(faces, allIndices, cand))
    {
        EvaluatePrimitiveResiduals(faces, allIndices, out.AbsoluteTolerance, cosNormalTol, cand);
        candidates.push_back(std::move(cand));
    }
    if (FitTorusFromSubset(faces, allIndices, cand))
    {
        EvaluatePrimitiveResiduals(faces, allIndices, out.AbsoluteTolerance, cosNormalTol, cand);
        candidates.push_back(std::move(cand));
    }

    if (!candidates.empty())
    {
        // Choose highest coverage first; break near-ties by lowest RMS and simpler primitive type.
        std::sort(candidates.begin(), candidates.end(), [&](const FittedPrimitive& a, const FittedPrimitive& b) {
            const float covDiff = a.CoveragePercent - b.CoveragePercent;
            if (std::fabs(covDiff) > 5.0f)
                return a.CoveragePercent > b.CoveragePercent;
            const float rmsDiff = a.RmsError - b.RmsError;
            if (std::fabs(rmsDiff) > out.AbsoluteTolerance * 0.25f)
                return a.RmsError < b.RmsError;
            return static_cast<std::uint8_t>(a.Type) < static_cast<std::uint8_t>(b.Type);
        });
        out.BestPrimitive = candidates.front();
    }

    // Step 2: Iterative multi-primitive segmentation for compound shapes (e.g., boxes, capped cylinders).
    out.FaceResidualErrors.assign(triCount, std::numeric_limits<float>::max());
    if (params.SegmentMultiplePrimitives)
    {
        std::vector<std::uint32_t> remaining = allIndices;
        const std::size_t minClusterSize = std::max<std::size_t>(
            2u, static_cast<std::size_t>(std::ceil(params.MinClusterFraction * static_cast<float>(faces.size()))));
        XorShift32 rng{params.RandomSeed == 0u ? 1337u : params.RandomSeed};

        std::size_t coveredFaces = 0u;
        double totalSumSq = 0.0;

        while (remaining.size() >= minClusterSize && out.Primitives.size() < 24u)
        {
            FittedPrimitive seg;
            if (!FindBestRansacPrimitive(faces, remaining, params, out.AbsoluteTolerance, cosNormalTol, rng, seg))
                break;
            if (seg.FaceIndices.size() < minClusterSize)
                break;

            std::vector<std::uint8_t> consumed(faces.size(), 0u);
            std::vector<std::uint32_t> origFaceIndices;
            origFaceIndices.reserve(seg.FaceIndices.size());
            for (std::uint32_t sampleIdx : seg.FaceIndices)
            {
                consumed[sampleIdx] = 1u;
                const std::uint32_t origIdx = faces[sampleIdx].FaceIndex;
                origFaceIndices.push_back(origIdx);
                const float err = PointToPrimitiveDistance(faces[sampleIdx].Center, seg);
                out.FaceResidualErrors[origIdx] = err;
                totalSumSq += static_cast<double>(err) * static_cast<double>(err);
                ++coveredFaces;
            }
            seg.FaceIndices = std::move(origFaceIndices);
            seg.CoveragePercent = 100.0f * static_cast<float>(seg.FaceIndices.size()) /
                                  static_cast<float>(faces.size());
            out.Primitives.push_back(std::move(seg));

            std::vector<std::uint32_t> nextRemaining;
            nextRemaining.reserve(remaining.size());
            for (std::uint32_t idx : remaining)
            {
                if (consumed[idx] == 0u)
                    nextRemaining.push_back(idx);
            }
            if (nextRemaining.size() == remaining.size())
                break;
            remaining.swap(nextRemaining);
        }

        if (coveredFaces > 0u)
        {
            out.TotalRmsError = static_cast<float>(std::sqrt(totalSumSq / static_cast<double>(coveredFaces)));
            out.TotalCoveragePercent = 100.0f * static_cast<float>(coveredFaces) / static_cast<float>(faces.size());
        }
    }

    // Fallback to global single primitive when segmentation yielded nothing or was disabled.
    if (out.Primitives.empty() && out.BestPrimitive.Type != PrimitiveType::Unknown)
    {
        out.Primitives.push_back(out.BestPrimitive);
        for (const FaceSample& f : faces)
            out.FaceResidualErrors[f.FaceIndex] = PointToPrimitiveDistance(f.Center, out.BestPrimitive);
        out.TotalRmsError = out.BestPrimitive.RmsError;
        out.TotalCoveragePercent = out.BestPrimitive.CoveragePercent;
    }

    return out;
}

} // namespace GameEngine::AssetBakers
