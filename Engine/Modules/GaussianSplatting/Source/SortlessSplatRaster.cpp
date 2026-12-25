#include "GaussianSplatting/SortlessSplatRaster.h"

#include "Mathematics/Interpolation.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace GameEngine::GaussianSplatting
{
namespace
{

uint64 PackNeighborCell(int32 cx, int32 cy, int32 cz)
{
    const uint64 ux = static_cast<uint64>(static_cast<uint32>(cx)) & 0x1FFFFFULL;
    const uint64 uy = static_cast<uint64>(static_cast<uint32>(cy)) & 0x1FFFFFULL;
    const uint64 uz = static_cast<uint64>(static_cast<uint32>(cz)) & 0x3FFFFFULL;
    return (ux << 43u) | (uy << 22u) | uz;
}

// Solves 3x3 symmetric positive-definite system A * x = b via Gaussian elimination with partial pivoting.
bool SolveSymmetric3x3(const std::array<std::array<float32, 3>, 3>& aIn,
                       const std::array<float32, 3>& bIn,
                       std::array<float32, 3>& outX)
{
    float32 m[3][4] = {
        {aIn[0][0], aIn[0][1], aIn[0][2], bIn[0]},
        {aIn[1][0], aIn[1][1], aIn[1][2], bIn[1]},
        {aIn[2][0], aIn[2][1], aIn[2][2], bIn[2]}};

    for (int col = 0; col < 3; ++col)
    {
        int pivot = col;
        float32 best = std::fabs(m[col][col]);
        for (int row = col + 1; row < 3; ++row)
        {
            const float32 mag = std::fabs(m[row][col]);
            if (mag > best)
            {
                best = mag;
                pivot = row;
            }
        }
        if (best <= 1.0e-8f)
            return false;
        if (pivot != col)
        {
            for (int k = col; k < 4; ++k)
                std::swap(m[col][k], m[pivot][k]);
        }
        const float32 invPivot = 1.0f / m[col][col];
        for (int row = col + 1; row < 3; ++row)
        {
            const float32 factor = m[row][col] * invPivot;
            for (int k = col; k < 4; ++k)
                m[row][k] -= factor * m[col][k];
        }
    }

    for (int row = 2; row >= 0; --row)
    {
        float32 sum = m[row][3];
        for (int k = row + 1; k < 3; ++k)
            sum -= m[row][k] * outX[static_cast<size_t>(k)];
        outX[static_cast<size_t>(row)] = sum / m[row][row];
    }
    return true;
}

struct ProjectedDisc
{
    uint32 SourceIndex = 0u;
    Mathematics::Vector3 CenterView{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 NormalView{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 NormalWorld{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 TangentUView{1.0f, 0.0f, 0.0f};
    Mathematics::Vector3 TangentVView{0.0f, 1.0f, 0.0f};
    Mathematics::Vector2 CenterPx{0.0f, 0.0f};
    float32 ScaleU = 0.01f;
    float32 ScaleV = 0.01f;
    float32 Opacity = 1.0f;
    Mathematics::Vector3 BaseColor{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 GradU{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 GradV{0.0f, 0.0f, 0.0f};
    int32 MinX = 0;
    int32 MaxX = 0;
    int32 MinY = 0;
    int32 MaxY = 0;
};

struct PixelAccum
{
    float32 WeightSum = 0.0f;
    Mathematics::Vector3 ColorSum{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 NormalSum{0.0f, 0.0f, 0.0f};
    // Weighted 3x3 normal equations for local screen-space linear color-plane fit: c(dx, dy) = c0 + gx*dx + gy*dy.
    std::array<std::array<float32, 3>, 3> Ata{};
    std::array<float32, 3> AtbR{};
    std::array<float32, 3> AtbG{};
    std::array<float32, 3> AtbB{};
    uint32 Count = 0u;
};

bool EvaluateDiscAtPixel(const ProjectedDisc& disc,
                         const Mathematics::Vector3& rayDirView,
                         float32 nearZ,
                         float32 radiusMult,
                         float32& outInvZ,
                         float32& outU,
                         float32& outV,
                         float32& outEllipseDistSq)
{
    const float32 denom = Mathematics::Vector3::Dot(rayDirView, disc.NormalView);
    if (std::fabs(denom) <= 1.0e-5f)
        return false;

    const float32 t = Mathematics::Vector3::Dot(disc.CenterView, disc.NormalView) / denom;
    if (t <= 0.0f)
        return false;

    const Mathematics::Vector3 hitView = rayDirView * t;
    if (hitView.z <= nearZ)
        return false;

    const Mathematics::Vector3 delta = hitView - disc.CenterView;
    const float32 u = Mathematics::Vector3::Dot(delta, disc.TangentUView);
    const float32 v = Mathematics::Vector3::Dot(delta, disc.TangentVView);
    const float32 rx = std::max(disc.ScaleU * radiusMult, 1.0e-4f);
    const float32 ry = std::max(disc.ScaleV * radiusMult, 1.0e-4f);
    const float32 nx = u / rx;
    const float32 ny = v / ry;
    const float32 distSq = nx * nx + ny * ny;
    if (distSq > 1.0f)
        return false;

    outInvZ = 1.0f / hitView.z;
    outU = u;
    outV = v;
    outEllipseDistSq = distSq;
    return true;
}

} // namespace

uint32 EncodeInverseDepthAtomicKey(float32 invDepth,
                                    float32 minInvDepth,
                                    float32 maxInvDepth)
{
    if (invDepth <= minInvDepth)
        return 0u;
    const float32 range = std::max(maxInvDepth - minInvDepth, 1.0e-6f);
    const float32 t = Math::Clamp01((invDepth - minInvDepth) / range);
    // Leave 0 reserved for "empty / background".
    constexpr float32 kMaxKey = static_cast<float32>(std::numeric_limits<uint32>::max() - 1u);
    const uint32 key = static_cast<uint32>(std::llround(static_cast<double>(t) * static_cast<double>(kMaxKey)));
    return std::max(key, 1u);
}

float32 DecodeInverseDepthAtomicKey(uint32 key,
                                    float32 minInvDepth,
                                    float32 maxInvDepth)
{
    if (key == 0u)
        return minInvDepth;
    constexpr double kMaxKey = static_cast<double>(std::numeric_limits<uint32>::max() - 1u);
    const double t = static_cast<double>(key) / kMaxKey;
    return static_cast<float32>(minInvDepth + t * (maxInvDepth - minInvDepth));
}

std::vector<PackedSurfaceDiscSplat> BuildSurfaceDiscsFromCloud(
    const SplatCloud& cloud,
    const Mathematics::Vector3& cameraPos,
    bool estimateLocalColorPlanes,
    float32 neighborSearchMultiplier)
{
    std::vector<PackedSurfaceDiscSplat> discs;
    if (cloud.Empty())
        return discs;

    discs.reserve(cloud.Size());
    float32 sumRadius = 0.0f;

    for (size_t i = 0; i < cloud.Splats.size(); ++i)
    {
        const SplatGaussian& g = cloud.Splats[i];
        const glm::mat3 rot = glm::mat3_cast(g.Rotation.Normalized().GetGLM());
        const Mathematics::Vector3 axes[3] = {
            Mathematics::Vector3(rot[0]).NormalizeOr({1.0f, 0.0f, 0.0f}),
            Mathematics::Vector3(rot[1]).NormalizeOr({0.0f, 1.0f, 0.0f}),
            Mathematics::Vector3(rot[2]).NormalizeOr({0.0f, 0.0f, 1.0f})};
        const float32 scales[3] = {
            std::max(std::fabs(g.Scale.x), 1.0e-4f),
            std::max(std::fabs(g.Scale.y), 1.0e-4f),
            std::max(std::fabs(g.Scale.z), 1.0e-4f)};

        // Smallest scale axis is the disc surface normal; other two form tangent basis.
        int normalAxis = 0;
        if (scales[1] < scales[normalAxis]) normalAxis = 1;
        if (scales[2] < scales[normalAxis]) normalAxis = 2;
        const int uAxis = (normalAxis + 1) % 3;
        const int vAxis = (normalAxis + 2) % 3;

        Mathematics::Vector3 normal = axes[normalAxis];
        const Mathematics::Vector3 toCam = cameraPos - g.Position;
        if (Mathematics::Vector3::Dot(normal, toCam) < 0.0f)
            normal = normal * -1.0f;

        const Mathematics::Vector3 tangentU = axes[uAxis];
        const Mathematics::Vector3 tangentV = Mathematics::Vector3::Cross(normal, tangentU).NormalizeOr(axes[vAxis]);
        const float32 scaleU = scales[uAxis];
        const float32 scaleV = scales[vAxis];
        const float32 maxRad = std::max(scaleU, scaleV);
        sumRadius += maxRad;

        const Mathematics::Vector3 viewDir = g.Position - cameraPos;
        const Mathematics::Vector3 color = cloud.EvaluateColor(i, viewDir);

        PackedSurfaceDiscSplat disc{};
        disc.PositionAndRadius = Mathematics::Vector4{g.Position.x, g.Position.y, g.Position.z, maxRad};
        disc.NormalAndOpacity = Mathematics::Vector4{normal.x, normal.y, normal.z, g.Opacity};
        disc.TangentUAndScaleU = Mathematics::Vector4{tangentU.x, tangentU.y, tangentU.z, scaleU};
        disc.TangentVAndScaleV = Mathematics::Vector4{tangentV.x, tangentV.y, tangentV.z, scaleV};
        disc.BaseColorAndConfidence = Mathematics::Vector4{color.x, color.y, color.z, 1.0f};
        discs.push_back(disc);
    }

    if (estimateLocalColorPlanes && discs.size() >= 3u)
    {
        const float32 avgRadius = std::max(sumRadius / static_cast<float32>(discs.size()), 1.0e-3f);
        const float32 cellSize = std::max(avgRadius * neighborSearchMultiplier, 1.0e-2f);
        const float32 invCell = 1.0f / cellSize;

        FlatMap<uint64, std::vector<uint32>> grid;
        grid.Reserve(discs.size());
        for (uint32 i = 0u; i < static_cast<uint32>(discs.size()); ++i)
        {
            const Mathematics::Vector4& pr = discs[i].PositionAndRadius;
            const int32 cx = static_cast<int32>(std::floor(pr.x * invCell));
            const int32 cy = static_cast<int32>(std::floor(pr.y * invCell));
            const int32 cz = static_cast<int32>(std::floor(pr.z * invCell));
            grid.GetOrInsert(PackNeighborCell(cx, cy, cz)).push_back(i);
        }

        for (uint32 i = 0u; i < static_cast<uint32>(discs.size()); ++i)
        {
            PackedSurfaceDiscSplat& disc = discs[i];
            const Mathematics::Vector3 p{disc.PositionAndRadius.x, disc.PositionAndRadius.y, disc.PositionAndRadius.z};
            const Mathematics::Vector3 tu{disc.TangentUAndScaleU.x, disc.TangentUAndScaleU.y, disc.TangentUAndScaleU.z};
            const Mathematics::Vector3 tv{disc.TangentVAndScaleV.x, disc.TangentVAndScaleV.y, disc.TangentVAndScaleV.z};
            const Mathematics::Vector3 c0{disc.BaseColorAndConfidence.x, disc.BaseColorAndConfidence.y, disc.BaseColorAndConfidence.z};
            const float32 searchRad = std::max(disc.PositionAndRadius.w * neighborSearchMultiplier, cellSize);
            const float32 searchRadSq = searchRad * searchRad;

            const int32 cx = static_cast<int32>(std::floor(p.x * invCell));
            const int32 cy = static_cast<int32>(std::floor(p.y * invCell));
            const int32 cz = static_cast<int32>(std::floor(p.z * invCell));

            // Fit 2D tangent gradient dC/du, dC/dv via ridge-regularized least squares.
            float32 a00 = 1.0e-3f;
            float32 a01 = 0.0f;
            float32 a11 = 1.0e-3f;
            Mathematics::Vector3 b0{0.0f, 0.0f, 0.0f};
            Mathematics::Vector3 b1{0.0f, 0.0f, 0.0f};

            for (int32 dz = -1; dz <= 1; ++dz)
            {
                for (int32 dy = -1; dy <= 1; ++dy)
                {
                    for (int32 dx = -1; dx <= 1; ++dx)
                    {
                        const auto* bucket = grid.Find(PackNeighborCell(cx + dx, cy + dy, cz + dz));
                        if (!bucket)
                            continue;
                        for (uint32 j : *bucket)
                        {
                            if (j == i)
                                continue;
                            const PackedSurfaceDiscSplat& nb = discs[j];
                            const Mathematics::Vector3 delta{
                                nb.PositionAndRadius.x - p.x,
                                nb.PositionAndRadius.y - p.y,
                                nb.PositionAndRadius.z - p.z};
                            const float32 dSq = delta.LengthSquared();
                            if (dSq > searchRadSq || dSq <= 1.0e-8f)
                                continue;
                            const float32 w = std::exp(-dSq / (0.5f * searchRadSq));
                            const float32 u = Mathematics::Vector3::Dot(delta, tu);
                            const float32 v = Mathematics::Vector3::Dot(delta, tv);
                            const Mathematics::Vector3 dc{
                                nb.BaseColorAndConfidence.x - c0.x,
                                nb.BaseColorAndConfidence.y - c0.y,
                                nb.BaseColorAndConfidence.z - c0.z};
                            a00 += w * u * u;
                            a01 += w * u * v;
                            a11 += w * v * v;
                            b0 = b0 + dc * (w * u);
                            b1 = b1 + dc * (w * v);
                        }
                    }
                }
            }

            const float32 det = a00 * a11 - a01 * a01;
            if (std::fabs(det) > 1.0e-6f)
            {
                const float32 invDet = 1.0f / det;
                const Mathematics::Vector3 gradU = (b0 * a11 - b1 * a01) * invDet;
                const Mathematics::Vector3 gradV = (b1 * a00 - b0 * a01) * invDet;
                disc.ColorGradU = Mathematics::Vector4{gradU.x, gradU.y, gradU.z, 0.0f};
                disc.ColorGradV = Mathematics::Vector4{gradV.x, gradV.y, gradV.z, 0.0f};
            }
        }
    }

    return discs;
}

SortlessRasterBuffer RasterizeSurfaceDiscsSortless(
    std::span<const PackedSurfaceDiscSplat> discs,
    const Mathematics::Vector3& cameraPos,
    const Mathematics::Matrix4x4& viewMatrix,
    const Mathematics::Matrix4x4& projMatrix,
    uint32 viewportWidth,
    uint32 viewportHeight,
    float32 nearZ,
    std::span<const float32> solidHullInvDepth,
    const SortlessRasterConfig& config,
    SortlessRasterStats* outStats)
{
    (void)cameraPos;
    SortlessRasterBuffer buffer;
    SortlessRasterStats stats{};

    if (viewportWidth == 0u || viewportHeight == 0u)
    {
        if (outStats) *outStats = stats;
        return buffer;
    }

    const size_t pixelCount = static_cast<size_t>(viewportWidth) * static_cast<size_t>(viewportHeight);
    buffer.Width = viewportWidth;
    buffer.Height = viewportHeight;
    buffer.AtomicMaxInvDepth.assign(pixelCount, 0u);
    buffer.ColorRgba.assign(pixelCount, config.BackgroundColor);
    buffer.NormalWorld.assign(pixelCount, Mathematics::Vector3{0.0f, 0.0f, 0.0f});
    buffer.ContributingDiscCount.assign(pixelCount, 0u);

    const bool hasSolidHull = config.EnableSolidHullReject && solidHullInvDepth.size() == pixelCount;
    if (hasSolidHull)
        buffer.SolidHullInvDepth.assign(solidHullInvDepth.begin(), solidHullInvDepth.end());

    const float32 projX = projMatrix[0][0];
    const float32 projY = projMatrix[1][1];
    if (std::fabs(projX) <= 1.0e-5f || std::fabs(projY) <= 1.0e-5f)
    {
        if (outStats) *outStats = stats;
        return buffer;
    }

    const Mathematics::Matrix4x4 viewProj = projMatrix * viewMatrix;
    const glm::mat3 view3(viewMatrix.GetGLM());
    const float32 safeNear = std::max(nearZ, 1.0e-4f);
    const float32 radiusMult = std::max(config.DiscRadiusMultiplier, 0.25f);
    const float32 invW = 1.0f / static_cast<float32>(viewportWidth);
    const float32 invH = 1.0f / static_cast<float32>(viewportHeight);

    std::vector<ProjectedDisc> projected;
    projected.reserve(discs.size());

    auto projectToPx = [&](const Mathematics::Vector3& viewPos, Mathematics::Vector2& outPx) -> bool
    {
        if (viewPos.z <= safeNear)
            return false;
        const float32 ndcX = projX * (viewPos.x / viewPos.z);
        const float32 ndcY = projY * (viewPos.y / viewPos.z);
        outPx.x = (ndcX * 0.5f + 0.5f) * static_cast<float32>(viewportWidth);
        outPx.y = (0.5f - ndcY * 0.5f) * static_cast<float32>(viewportHeight);
        return true;
    };

    for (uint32 i = 0u; i < static_cast<uint32>(discs.size()); ++i)
    {
        const PackedSurfaceDiscSplat& d = discs[i];
        if (d.NormalAndOpacity.w < config.MinOpacityThreshold)
        {
            ++stats.CulledDiscCount;
            continue;
        }

        const Mathematics::Vector4 vp = viewMatrix.Transform(
            Mathematics::Vector4{d.PositionAndRadius.x, d.PositionAndRadius.y, d.PositionAndRadius.z, 1.0f});
        if (vp.z <= safeNear)
        {
            ++stats.CulledDiscCount;
            continue;
        }

        const Mathematics::Vector4 cp = viewProj.Transform(
            Mathematics::Vector4{d.PositionAndRadius.x, d.PositionAndRadius.y, d.PositionAndRadius.z, 1.0f});
        if (std::fabs(cp.w) <= 1.0e-6f)
        {
            ++stats.CulledDiscCount;
            continue;
        }

        ProjectedDisc pd;
        pd.SourceIndex = i;
        pd.CenterView = Mathematics::Vector3{vp.x, vp.y, vp.z};
        pd.NormalWorld = Mathematics::Vector3{d.NormalAndOpacity.x, d.NormalAndOpacity.y, d.NormalAndOpacity.z}
                             .NormalizeOr({0.0f, 1.0f, 0.0f});
        pd.NormalView = Mathematics::Vector3(view3 * glm::vec3(pd.NormalWorld)).NormalizeOr({0.0f, 0.0f, 1.0f});
        const Mathematics::Vector3 tuWorld{d.TangentUAndScaleU.x, d.TangentUAndScaleU.y, d.TangentUAndScaleU.z};
        const Mathematics::Vector3 tvWorld{d.TangentVAndScaleV.x, d.TangentVAndScaleV.y, d.TangentVAndScaleV.z};
        pd.TangentUView = Mathematics::Vector3(view3 * glm::vec3(tuWorld)).NormalizeOr({1.0f, 0.0f, 0.0f});
        pd.TangentVView = Mathematics::Vector3(view3 * glm::vec3(tvWorld)).NormalizeOr({0.0f, 1.0f, 0.0f});
        pd.ScaleU = std::max(d.TangentUAndScaleU.w, 1.0e-4f);
        pd.ScaleV = std::max(d.TangentVAndScaleV.w, 1.0e-4f);
        pd.Opacity = d.NormalAndOpacity.w;
        pd.BaseColor = Mathematics::Vector3{d.BaseColorAndConfidence.x, d.BaseColorAndConfidence.y, d.BaseColorAndConfidence.z};
        pd.GradU = Mathematics::Vector3{d.ColorGradU.x, d.ColorGradU.y, d.ColorGradU.z};
        pd.GradV = Mathematics::Vector3{d.ColorGradV.x, d.ColorGradV.y, d.ColorGradV.z};

        if (!projectToPx(pd.CenterView, pd.CenterPx))
        {
            ++stats.CulledDiscCount;
            continue;
        }

        // Compute conservative screen bounds from tangent rectangle corners.
        const Mathematics::Vector3 extU = pd.TangentUView * (pd.ScaleU * radiusMult);
        const Mathematics::Vector3 extV = pd.TangentVView * (pd.ScaleV * radiusMult);
        float32 minPxX = pd.CenterPx.x;
        float32 maxPxX = pd.CenterPx.x;
        float32 minPxY = pd.CenterPx.y;
        float32 maxPxY = pd.CenterPx.y;
        bool anyCornerOutsideNear = false;

        for (float32 su : {-1.0f, 1.0f})
        {
            for (float32 sv : {-1.0f, 1.0f})
            {
                const Mathematics::Vector3 corner = pd.CenterView + extU * su + extV * sv;
                Mathematics::Vector2 cpx{};
                if (projectToPx(corner, cpx))
                {
                    minPxX = std::min(minPxX, cpx.x);
                    maxPxX = std::max(maxPxX, cpx.x);
                    minPxY = std::min(minPxY, cpx.y);
                    maxPxY = std::max(maxPxY, cpx.y);
                }
                else
                {
                    anyCornerOutsideNear = true;
                }
            }
        }

        if (anyCornerOutsideNear)
        {
            pd.MinX = 0;
            pd.MaxX = static_cast<int32>(viewportWidth) - 1;
            pd.MinY = 0;
            pd.MaxY = static_cast<int32>(viewportHeight) - 1;
        }
        else
        {
            pd.MinX = std::max(0, static_cast<int32>(std::floor(minPxX)));
            pd.MaxX = std::min(static_cast<int32>(viewportWidth) - 1, static_cast<int32>(std::ceil(maxPxX)));
            pd.MinY = std::max(0, static_cast<int32>(std::floor(minPxY)));
            pd.MaxY = std::min(static_cast<int32>(viewportHeight) - 1, static_cast<int32>(std::ceil(maxPxY)));
        }

        if (pd.MinX > pd.MaxX || pd.MinY > pd.MaxY)
        {
            ++stats.CulledDiscCount;
            continue;
        }

        projected.push_back(pd);
    }

    stats.ProjectedDiscCount = static_cast<uint32>(projected.size());

    // Precompute view-space rays per pixel.
    std::vector<Mathematics::Vector3> rays(pixelCount);
    for (uint32 py = 0u; py < viewportHeight; ++py)
    {
        const float32 ndcY = 1.0f - (static_cast<float32>(py) + 0.5f) * invH * 2.0f;
        const float32 ry = ndcY / projY;
        for (uint32 px = 0u; px < viewportWidth; ++px)
        {
            const float32 ndcX = (static_cast<float32>(px) + 0.5f) * invW * 2.0f - 1.0f;
            const float32 rx = ndcX / projX;
            rays[static_cast<size_t>(py) * viewportWidth + px] =
                Mathematics::Vector3{rx, ry, 1.0f}.Normalize();
        }
    }

    // Pass 1: depth-only solid hull reject + atomic max inverse depth.
    for (const ProjectedDisc& pd : projected)
    {
        for (int32 py = pd.MinY; py <= pd.MaxY; ++py)
        {
            for (int32 px = pd.MinX; px <= pd.MaxX; ++px)
            {
                const size_t idx = static_cast<size_t>(py) * viewportWidth + static_cast<size_t>(px);
                float32 invZ = 0.0f;
                float32 u = 0.0f;
                float32 v = 0.0f;
                float32 distSq = 0.0f;
                if (!EvaluateDiscAtPixel(pd, rays[idx], safeNear, radiusMult, invZ, u, v, distSq))
                    continue;

                if (hasSolidHull && invZ < solidHullInvDepth[idx])
                {
                    ++stats.DepthSamplesRejectedByHull;
                    continue;
                }

                const uint32 key = EncodeInverseDepthAtomicKey(invZ, config.MinInvDepth, config.MaxInvDepth);
                if (key > buffer.AtomicMaxInvDepth[idx])
                    buffer.AtomicMaxInvDepth[idx] = key;
            }
        }
    }

    // Pass 2: order-independent surface resolve + local linear color-plane fit at true screen positions.
    std::vector<PixelAccum> accum(pixelCount);
    const float32 relBand = std::clamp(config.DepthBandRelative, 0.0f, 0.5f);

    for (const ProjectedDisc& pd : projected)
    {
        for (int32 py = pd.MinY; py <= pd.MaxY; ++py)
        {
            for (int32 px = pd.MinX; px <= pd.MaxX; ++px)
            {
                const size_t idx = static_cast<size_t>(py) * viewportWidth + static_cast<size_t>(px);
                const uint32 winKey = buffer.AtomicMaxInvDepth[idx];
                if (winKey == 0u)
                    continue;

                float32 invZ = 0.0f;
                float32 u = 0.0f;
                float32 v = 0.0f;
                float32 distSq = 0.0f;
                if (!EvaluateDiscAtPixel(pd, rays[idx], safeNear, radiusMult, invZ, u, v, distSq))
                    continue;

                if (hasSolidHull && invZ < solidHullInvDepth[idx])
                    continue;

                const float32 winInvZ = DecodeInverseDepthAtomicKey(winKey, config.MinInvDepth, config.MaxInvDepth);
                const float32 minAcceptInvZ = winInvZ * (1.0f - relBand);
                if (invZ < minAcceptInvZ)
                    continue;

                // Gaussian falloff weight inside the disc footprint.
                const float32 w = std::max(pd.Opacity * std::exp(-2.0f * distSq), 1.0e-4f);
                const Mathematics::Vector3 sampleColor = pd.BaseColor + pd.GradU * u + pd.GradV * v;
                const Mathematics::Vector3 clampedColor{
                    std::max(sampleColor.x, 0.0f),
                    std::max(sampleColor.y, 0.0f),
                    std::max(sampleColor.z, 0.0f)};

                PixelAccum& pa = accum[idx];
                pa.WeightSum += w;
                pa.ColorSum = pa.ColorSum + clampedColor * w;
                pa.NormalSum = pa.NormalSum + pd.NormalWorld * w;
                ++pa.Count;

                if (config.EnableLocalColorPlaneFit)
                {
                    const float32 dx = pd.CenterPx.x - (static_cast<float32>(px) + 0.5f);
                    const float32 dy = pd.CenterPx.y - (static_cast<float32>(py) + 0.5f);
                    const float32 basis[3] = {1.0f, dx, dy};
                    for (int r = 0; r < 3; ++r)
                    {
                        const float32 wr = w * basis[r];
                        for (int c = 0; c < 3; ++c)
                            pa.Ata[static_cast<size_t>(r)][static_cast<size_t>(c)] += wr * basis[c];
                        pa.AtbR[static_cast<size_t>(r)] += wr * clampedColor.x;
                        pa.AtbG[static_cast<size_t>(r)] += wr * clampedColor.y;
                        pa.AtbB[static_cast<size_t>(r)] += wr * clampedColor.z;
                    }
                }
            }
        }
    }

    const float32 reg = std::max(config.PlaneFitRegularization, 1.0e-4f);
    for (size_t idx = 0; idx < pixelCount; ++idx)
    {
        const PixelAccum& pa = accum[idx];
        if (pa.Count == 0u || pa.WeightSum <= 0.0f)
            continue;

        ++stats.PixelsShaded;
        buffer.ContributingDiscCount[idx] = pa.Count;

        const float32 invWeight = 1.0f / pa.WeightSum;
        Mathematics::Vector3 outColor = pa.ColorSum * invWeight;

        if (config.EnableLocalColorPlaneFit && pa.Count >= 2u)
        {
            std::array<std::array<float32, 3>, 3> mat = pa.Ata;
            mat[1][1] += reg * pa.WeightSum;
            mat[2][2] += reg * pa.WeightSum;
            std::array<float32, 3> solR{};
            std::array<float32, 3> solG{};
            std::array<float32, 3> solB{};
            if (SolveSymmetric3x3(mat, pa.AtbR, solR) &&
                SolveSymmetric3x3(mat, pa.AtbG, solG) &&
                SolveSymmetric3x3(mat, pa.AtbB, solB))
            {
                outColor = Mathematics::Vector3{
                    std::max(solR[0], 0.0f),
                    std::max(solG[0], 0.0f),
                    std::max(solB[0], 0.0f)};
                ++stats.PlaneFitSolves;
            }
        }

        buffer.ColorRgba[idx] = Mathematics::Vector4{outColor.x, outColor.y, outColor.z, 1.0f};
        buffer.NormalWorld[idx] = pa.NormalSum.NormalizeOr({0.0f, 1.0f, 0.0f});
    }

    if (outStats)
        *outStats = stats;
    return buffer;
}

} // namespace GameEngine::GaussianSplatting
