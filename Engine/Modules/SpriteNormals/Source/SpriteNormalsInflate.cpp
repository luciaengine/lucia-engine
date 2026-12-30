// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Geometric multigrid-preconditioned Conjugate Gradient Poisson solver for -Laplacian(u) = 1.
// Ported in design from Arakuma-Studio/JasperEngine editor/spritenormals/SpriteNormalsInflate.cpp.

#include "SpriteNormalsField.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::SpriteNormals::Detail
{
namespace
{

constexpr float64 kRelativeTolerance = 1e-4;
constexpr int32 kPrePostSweeps = 2;
constexpr int32 kCoarsestSweeps = 28;
constexpr int32 kMinCoarseSide = 4;

struct Level
{
    int32 W = 0;
    int32 H = 0;
    float32 H2 = 1.0f;
    std::vector<uint8> Inside;
    std::vector<uint8> Diag;
    std::vector<float32> U;
    std::vector<float32> F;
    std::vector<float32> R;
};

void BuildDiag(Level& level, Border border)
{
    level.Diag.assign(static_cast<size_t>(level.W) * level.H, 0);
    for (int32 y = 0; y < level.H; ++y)
    {
        const int32 up = WrapCoord(y - 1, level.H, border);
        const int32 down = WrapCoord(y + 1, level.H, border);
        for (int32 x = 0; x < level.W; ++x)
        {
            const int32 left = WrapCoord(x - 1, level.W, border);
            const int32 right = WrapCoord(x + 1, level.W, border);
            uint8 d = 0;
            d += (left != x) ? 1 : 0;
            d += (right != x) ? 1 : 0;
            d += (up != y) ? 1 : 0;
            d += (down != y) ? 1 : 0;
            level.Diag[static_cast<size_t>(y) * level.W + x] = d;
        }
    }
}

float32 NeighborSum(const std::vector<float32>& vec, int32 x, int32 y, int32 w, int32 h, Border border)
{
    float32 sum = 0.0f;
    const int32 lx = WrapCoord(x - 1, w, border);
    const int32 rx = WrapCoord(x + 1, w, border);
    const int32 uy = WrapCoord(y - 1, h, border);
    const int32 dy = WrapCoord(y + 1, h, border);
    if (lx >= 0 && lx != x)
        sum += vec[static_cast<size_t>(y) * w + lx];
    if (rx >= 0 && rx != x)
        sum += vec[static_cast<size_t>(y) * w + rx];
    if (uy >= 0 && uy != y)
        sum += vec[static_cast<size_t>(uy) * w + x];
    if (dy >= 0 && dy != y)
        sum += vec[static_cast<size_t>(dy) * w + x];
    return sum;
}

void RedBlackGaussSeidel(Level& level, Border border, int32 sweeps)
{
    for (int32 s = 0; s < sweeps; ++s)
    {
        for (int32 color = 0; color < 2; ++color)
        {
            for (int32 y = 0; y < level.H; ++y)
            {
                for (int32 x = (y + color) & 1; x < level.W; x += 2)
                {
                    const size_t idx = static_cast<size_t>(y) * level.W + x;
                    if (!level.Inside[idx] || level.Diag[idx] == 0)
                        continue;
                    const float32 nSum = NeighborSum(level.U, x, y, level.W, level.H, border);
                    level.U[idx] = (level.F[idx] * level.H2 + nSum) / static_cast<float32>(level.Diag[idx]);
                }
            }
        }
    }
}

void ComputeResidual(Level& level, Border border)
{
    for (int32 y = 0; y < level.H; ++y)
    {
        for (int32 x = 0; x < level.W; ++x)
        {
            const size_t idx = static_cast<size_t>(y) * level.W + x;
            if (!level.Inside[idx])
            {
                level.R[idx] = 0.0f;
                continue;
            }
            const float32 nSum = NeighborSum(level.U, x, y, level.W, level.H, border);
            const float32 au = (static_cast<float32>(level.Diag[idx]) * level.U[idx] - nSum) / level.H2;
            level.R[idx] = level.F[idx] - au;
        }
    }
}

void Restrict(const Level& fine, Level& coarse)
{
    std::fill(coarse.F.begin(), coarse.F.end(), 0.0f);
    for (int32 cy = 0; cy < coarse.H; ++cy)
    {
        for (int32 cx = 0; cx < coarse.W; ++cx)
        {
            const size_t cIdx = static_cast<size_t>(cy) * coarse.W + cx;
            if (!coarse.Inside[cIdx])
                continue;
            float32 sum = 0.0f;
            int32 count = 0;
            for (int32 dy = 0; dy < 2; ++dy)
            {
                const int32 fy = std::min(cy * 2 + dy, fine.H - 1);
                for (int32 dx = 0; dx < 2; ++dx)
                {
                    const int32 fx = std::min(cx * 2 + dx, fine.W - 1);
                    const size_t fIdx = static_cast<size_t>(fy) * fine.W + fx;
                    if (fine.Inside[fIdx])
                    {
                        sum += fine.R[fIdx];
                        ++count;
                    }
                }
            }
            coarse.F[cIdx] = (count > 0) ? (sum / static_cast<float32>(count)) : 0.0f;
        }
    }
}

void ProlongateAdd(const Level& coarse, Level& fine)
{
    for (int32 fy = 0; fy < fine.H; ++fy)
    {
        const float32 cyf = (static_cast<float32>(fy) + 0.5f) * 0.5f - 0.5f;
        const int32 y0 = std::clamp(static_cast<int32>(std::floor(cyf)), 0, coarse.H - 1);
        const int32 y1 = std::clamp(y0 + 1, 0, coarse.H - 1);
        const float32 ty = Math::Clamp01(cyf - static_cast<float32>(y0));

        for (int32 fx = 0; fx < fine.W; ++fx)
        {
            const size_t fIdx = static_cast<size_t>(fy) * fine.W + fx;
            if (!fine.Inside[fIdx])
                continue;

            const float32 cxf = (static_cast<float32>(fx) + 0.5f) * 0.5f - 0.5f;
            const int32 x0 = std::clamp(static_cast<int32>(std::floor(cxf)), 0, coarse.W - 1);
            const int32 x1 = std::clamp(x0 + 1, 0, coarse.W - 1);
            const float32 tx = Math::Clamp01(cxf - static_cast<float32>(x0));

            const float32 v00 = coarse.U[static_cast<size_t>(y0) * coarse.W + x0];
            const float32 v10 = coarse.U[static_cast<size_t>(y0) * coarse.W + x1];
            const float32 v01 = coarse.U[static_cast<size_t>(y1) * coarse.W + x0];
            const float32 v11 = coarse.U[static_cast<size_t>(y1) * coarse.W + x1];

            const float32 top = Math::Lerp(v00, v10, tx);
            const float32 bot = Math::Lerp(v01, v11, tx);
            fine.U[fIdx] += Math::Lerp(top, bot, ty);
        }
    }
}

void VCycle(std::vector<Level>& levels, size_t idx, Border border)
{
    Level& level = levels[idx];
    if (idx + 1 == levels.size())
    {
        RedBlackGaussSeidel(level, border, kCoarsestSweeps);
        return;
    }

    RedBlackGaussSeidel(level, border, kPrePostSweeps);
    ComputeResidual(level, border);

    Level& coarse = levels[idx + 1];
    std::fill(coarse.U.begin(), coarse.U.end(), 0.0f);
    Restrict(level, coarse);

    VCycle(levels, idx + 1, border);

    ProlongateAdd(coarse, level);
    RedBlackGaussSeidel(level, border, kPrePostSweeps);
}

void ApplyLaplacian(const std::vector<float64>& x,
                    const Level& fine,
                    Border border,
                    std::vector<float64>& outAx)
{
    for (int32 y = 0; y < fine.H; ++y)
    {
        const int32 uy = WrapCoord(y - 1, fine.H, border);
        const int32 dy = WrapCoord(y + 1, fine.H, border);
        for (int32 xx = 0; xx < fine.W; ++xx)
        {
            const size_t idx = static_cast<size_t>(y) * fine.W + xx;
            if (!fine.Inside[idx])
            {
                outAx[idx] = 0.0;
                continue;
            }
            const int32 lx = WrapCoord(xx - 1, fine.W, border);
            const int32 rx = WrapCoord(xx + 1, fine.W, border);
            float64 nSum = 0.0;
            if (lx >= 0 && lx != xx)
                nSum += x[static_cast<size_t>(y) * fine.W + lx];
            if (rx >= 0 && rx != xx)
                nSum += x[static_cast<size_t>(y) * fine.W + rx];
            if (uy >= 0 && uy != y)
                nSum += x[static_cast<size_t>(uy) * fine.W + xx];
            if (dy >= 0 && dy != y)
                nSum += x[static_cast<size_t>(dy) * fine.W + xx];
            outAx[idx] = static_cast<float64>(fine.Diag[idx]) * x[idx] - nSum;
        }
    }
}

float64 Dot(const std::vector<float64>& a, const std::vector<float64>& b)
{
    float64 sum = 0.0;
    for (size_t i = 0; i < a.size(); ++i)
        sum += a[i] * b[i];
    return sum;
}

} // namespace

bool SolveInflatePoisson(const std::vector<uint8>& inside,
                         int32 width,
                         int32 height,
                         Border border,
                         std::vector<float32>& outHeight,
                         int32 maxIterations)
{
    const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    outHeight.assign(total, 0.0f);
    if (width <= 0 || height <= 0 || inside.size() != total)
        return false;

    size_t insideCount = 0;
    for (uint8 v : inside)
        insideCount += (v != 0) ? 1 : 0;
    if (insideCount == 0)
        return true;

    // Build multigrid hierarchy for the float V-cycle preconditioner.
    std::vector<Level> levels;
    Level finest{};
    finest.W = width;
    finest.H = height;
    finest.H2 = 1.0f;
    finest.Inside = inside;
    finest.U.assign(total, 0.0f);
    finest.F.assign(total, 0.0f);
    finest.R.assign(total, 0.0f);
    BuildDiag(finest, border);
    levels.push_back(std::move(finest));

    while (levels.back().W >= kMinCoarseSide * 2 && levels.back().H >= kMinCoarseSide * 2)
    {
        const Level& prev = levels.back();
        Level next{};
        next.W = (prev.W + 1) / 2;
        next.H = (prev.H + 1) / 2;
        next.H2 = prev.H2 * 4.0f;
        const size_t cTotal = static_cast<size_t>(next.W) * next.H;
        next.Inside.assign(cTotal, 0);
        next.U.assign(cTotal, 0.0f);
        next.F.assign(cTotal, 0.0f);
        next.R.assign(cTotal, 0.0f);
        for (int32 cy = 0; cy < next.H; ++cy)
        {
            for (int32 cx = 0; cx < next.W; ++cx)
            {
                bool anyIn = false;
                for (int32 dy = 0; dy < 2 && !anyIn; ++dy)
                {
                    const int32 fy = std::min(cy * 2 + dy, prev.H - 1);
                    for (int32 dx = 0; dx < 2 && !anyIn; ++dx)
                    {
                        const int32 fx = std::min(cx * 2 + dx, prev.W - 1);
                        if (prev.Inside[static_cast<size_t>(fy) * prev.W + fx] != 0)
                            anyIn = true;
                    }
                }
                next.Inside[static_cast<size_t>(cy) * next.W + cx] = anyIn ? 1 : 0;
            }
        }
        BuildDiag(next, border);
        levels.push_back(std::move(next));
    }

    // Preconditioned Conjugate Gradient in double precision.
    std::vector<float64> u(total, 0.0);
    std::vector<float64> r(total, 0.0);
    for (size_t i = 0; i < total; ++i)
        r[i] = inside[i] ? 1.0 : 0.0;

    const float64 rhsNorm = std::sqrt(Dot(r, r));
    if (rhsNorm <= 0.0)
        return true;

    auto applyPrecond = [&](const std::vector<float64>& rhs, std::vector<float64>& zOut) {
        Level& top = levels[0];
        for (size_t i = 0; i < total; ++i)
        {
            top.F[i] = static_cast<float32>(rhs[i]);
            top.U[i] = 0.0f;
        }
        VCycle(levels, 0, border);
        for (size_t i = 0; i < total; ++i)
            zOut[i] = top.Inside[i] ? static_cast<float64>(top.U[i]) : 0.0;
    };

    std::vector<float64> z(total, 0.0);
    applyPrecond(r, z);
    std::vector<float64> p = z;
    std::vector<float64> ap(total, 0.0);
    float64 rzOld = Dot(r, z);

    for (int32 iter = 0; iter < maxIterations; ++iter)
    {
        ApplyLaplacian(p, levels[0], border, ap);
        const float64 pAp = Dot(p, ap);
        if (std::fabs(pAp) < 1e-20)
            break;

        const float64 alpha = rzOld / pAp;
        for (size_t i = 0; i < total; ++i)
        {
            u[i] += alpha * p[i];
            r[i] -= alpha * ap[i];
        }

        const float64 rNorm = std::sqrt(Dot(r, r));
        if (rNorm / rhsNorm <= kRelativeTolerance)
            break;

        applyPrecond(r, z);
        const float64 rzNew = Dot(r, z);
        if (std::fabs(rzOld) < 1e-20)
            break;
        const float64 beta = rzNew / rzOld;
        for (size_t i = 0; i < total; ++i)
            p[i] = z[i] + beta * p[i];
        rzOld = rzNew;
    }

    // Take sqrt of the Poisson solution to produce a smooth, crease-free hemisphere-like height dome.
    for (size_t i = 0; i < total; ++i)
    {
        if (inside[i])
            outHeight[i] = static_cast<float32>(std::sqrt(std::max(0.0, u[i])));
    }
    return true;
}

} // namespace GameEngine::SpriteNormals::Detail
