#include "GaussianSplatting/SplatLodAndSort.h"

#include "Mathematics/Interpolation.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::GaussianSplatting
{
namespace
{

uint64 PackLodCell(int32 cx, int32 cy, int32 cz)
{
    const uint64 ux = static_cast<uint64>(static_cast<uint32>(cx)) & 0x1FFFFFULL;
    const uint64 uy = static_cast<uint64>(static_cast<uint32>(cy)) & 0x1FFFFFULL;
    const uint64 uz = static_cast<uint64>(static_cast<uint32>(cz)) & 0x3FFFFFULL;
    return (ux << 43u) | (uy << 22u) | uz;
}

} // namespace

SplatLodChain BuildSplatLodChain(const SplatCloud& base, uint32 maxLevels, float32 baseCellSizeMeters)
{
    SplatLodChain chain;
    if (base.Empty())
    {
        return chain;
    }

    chain.Levels.push_back(base);
    float32 cellSize = std::max(baseCellSizeMeters, 1.0e-3f);

    for (uint32 lv = 1; lv < std::max(maxLevels, 1u); ++lv)
    {
        const SplatCloud& prev = chain.Levels.back();
        if (prev.Size() <= 4u)
        {
            break;
        }

        const float32 invCell = 1.0f / cellSize;
        FlatMap<uint64, std::vector<size_t>> clusters;
        clusters.Reserve(prev.Size());

        for (size_t i = 0; i < prev.Splats.size(); ++i)
        {
            const Mathematics::Vector3& p = prev.Splats[i].Position;
            const int32 cx = static_cast<int32>(std::floor(p.x * invCell));
            const int32 cy = static_cast<int32>(std::floor(p.y * invCell));
            const int32 cz = static_cast<int32>(std::floor(p.z * invCell));
            clusters.GetOrInsert(PackLodCell(cx, cy, cz)).push_back(i);
        }

        if (clusters.Size() >= prev.Size())
        {
            cellSize *= 2.0f;
            continue;
        }

        SplatCloud next;
        next.ShDegree = prev.ShDegree;
        next.Splats.reserve(clusters.Size());

        for (const auto& kv : clusters)
        {
            const std::vector<size_t>& members = kv.second;
            float32 weightSum = 0.0f;
            Mathematics::Vector3 posSum{0.0f, 0.0f, 0.0f};
            Mathematics::Vector3 shDcSum{0.0f, 0.0f, 0.0f};
            float32 transRemain = 1.0f;
            Mathematics::Vector3 maxScale{0.0f, 0.0f, 0.0f};

            for (size_t idx : members)
            {
                const SplatGaussian& m = prev.Splats[idx];
                const float32 w = std::max(m.Opacity, 0.01f);
                weightSum += w;
                posSum = posSum + m.Position * w;
                shDcSum = shDcSum + m.ShDc * w;
                transRemain *= (1.0f - std::clamp(m.Opacity, 0.0f, 0.99f));
                maxScale.x = std::max(maxScale.x, m.Scale.x);
                maxScale.y = std::max(maxScale.y, m.Scale.y);
                maxScale.z = std::max(maxScale.z, m.Scale.z);
            }

            SplatGaussian merged;
            merged.Position = posSum * (1.0f / weightSum);
            merged.ShDc = shDcSum * (1.0f / weightSum);
            merged.Opacity = Math::Clamp01(1.0f - transRemain);
            merged.Rotation = prev.Splats[members[0]].Rotation;
            // Expand merged ellipsoid radius slightly to cover member cluster span.
            const float32 clusterSpread = 0.25f * cellSize;
            merged.Scale = Mathematics::Vector3{
                std::max(maxScale.x, clusterSpread),
                std::max(maxScale.y, clusterSpread),
                std::max(maxScale.z, clusterSpread)};
            next.Splats.push_back(merged);
        }

        next.RecomputeBounds();
        chain.Levels.push_back(std::move(next));
        cellSize *= 2.0f;
    }

    return chain;
}

std::vector<ProjectedSplat2D> SortSplatsBackToFront(const SplatCloud& cloud,
                                                    const Mathematics::Vector3& cameraPos,
                                                    const Mathematics::Matrix4x4& viewMatrix,
                                                    const Mathematics::Matrix4x4& projMatrix,
                                                    uint32 viewportWidth,
                                                    uint32 viewportHeight,
                                                    float32 nearZ)
{
    std::vector<ProjectedSplat2D> out;
    if (cloud.Empty() || viewportWidth == 0 || viewportHeight == 0)
    {
        return out;
    }

    const Mathematics::Matrix4x4 viewProj = projMatrix * viewMatrix;
    const float32 focalX = 0.5f * static_cast<float32>(viewportWidth) * std::abs(projMatrix[0][0]);
    const float32 focalY = 0.5f * static_cast<float32>(viewportHeight) * std::abs(projMatrix[1][1]);
    const glm::mat3 V3(viewMatrix.GetGLM());

    out.reserve(cloud.Splats.size());
    for (uint32 i = 0; i < static_cast<uint32>(cloud.Splats.size()); ++i)
    {
        const SplatGaussian& g = cloud.Splats[i];
        if (g.Opacity <= 1.0e-3f)
        {
            continue;
        }

        const Mathematics::Vector4 viewPos =
            viewMatrix.Transform(Mathematics::Vector4(g.Position.x, g.Position.y, g.Position.z, 1.0f));
        // LH camera looks down +Z in view space.
        if (viewPos.z <= std::max(nearZ, 1.0e-4f))
        {
            continue;
        }

        const Mathematics::Vector4 clipPos =
            viewProj.Transform(Mathematics::Vector4(g.Position.x, g.Position.y, g.Position.z, 1.0f));
        if (std::abs(clipPos.w) <= 1.0e-6f)
        {
            continue;
        }
        const float32 ndcX = clipPos.x / clipPos.w;
        const float32 ndcY = clipPos.y / clipPos.w;
        const float32 ndcZ = clipPos.z / clipPos.w;
        if (ndcZ < 0.0f || ndcZ > 1.0f || std::abs(ndcX) > 1.3f || std::abs(ndcY) > 1.3f)
        {
            continue;
        }

        const glm::mat3 cov3D = cloud.ComputeCovariance3D(i).GetGLM();
        const float32 invProjX = 1.0f / std::max(std::abs(projMatrix[0][0]), 1.0e-4f);
        const float32 invProjY = 1.0f / std::max(std::abs(projMatrix[1][1]), 1.0e-4f);
        const float32 limX = 1.3f * invProjX;
        const float32 limY = 1.3f * invProjY;
        const float32 tx = std::clamp(viewPos.x / viewPos.z, -limX, limX) * viewPos.z;
        const float32 ty = std::clamp(viewPos.y / viewPos.z, -limY, limY) * viewPos.z;
        const float32 invZ = 1.0f / viewPos.z;
        const float32 invZ2 = invZ * invZ;
        // EWA Jacobian matching Y-down CenterPx.y = (0.5 - ndcY * 0.5) * viewportHeight (column-major glm::mat3)
        const glm::mat3 J(
            focalX * invZ, 0.0f, 0.0f,
            0.0f, -focalY * invZ, 0.0f,
            -focalX * tx * invZ2, focalY * ty * invZ2, 0.0f);
        const glm::mat3 T = J * V3;
        const glm::mat3 cov2D = T * cov3D * glm::transpose(T);

        // Low-pass filter (+0.3 px^2 variance) prevents aliasing for sub-pixel splats.
        const float32 a = cov2D[0][0] + 0.3f;
        const float32 b = cov2D[1][0];
        const float32 c = cov2D[1][1] + 0.3f;
        const float32 det = a * c - b * b;
        if (det <= 1.0e-6f)
        {
            continue;
        }

        const float32 mid = 0.5f * (a + c);
        const float32 disc = std::sqrt(std::max(0.1f, mid * mid - det));
        const float32 maxEig = std::max(mid + disc, mid - disc);
        const float32 maxRadius = static_cast<float32>(std::max(viewportWidth, viewportHeight));
        const float32 radiusPx = std::min(std::ceil(3.0f * std::sqrt(std::max(maxEig, 0.0f))), maxRadius);

        ProjectedSplat2D item;
        item.SourceIndex = i;
        item.DepthNdcReverseZ = ndcZ;
        item.ViewDepth = viewPos.z;
        item.CenterPx = Mathematics::Vector2(
            (ndcX * 0.5f + 0.5f) * static_cast<float32>(viewportWidth),
            (0.5f - ndcY * 0.5f) * static_cast<float32>(viewportHeight));
        item.ConicInvCov2D = Mathematics::Vector3(c / det, -b / det, a / det);
        item.RadiusPx = radiusPx;
        item.Opacity = g.Opacity;
        item.Color = cloud.EvaluateColor(i, g.Position - cameraPos);
        out.push_back(item);
    }

    // Back-to-front in reverse-Z: smaller NDC depth (farther) sorts BEFORE larger NDC depth (nearer).
    std::sort(out.begin(), out.end(), [](const ProjectedSplat2D& lhs, const ProjectedSplat2D& rhs)
    {
        return lhs.DepthNdcReverseZ < rhs.DepthNdcReverseZ;
    });

    return out;
}

} // namespace GameEngine::GaussianSplatting
