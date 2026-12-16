#include "Engine/GaussianSplatting/SplatSurfaceBaker.h"

#include "Assets/MeshGeometryUtils.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/MatrixOps.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine
{

void ComputeSplatSurfaceGridDimensions(const GaussianSplatting::SplatCloud& cloud,
                                       const SplatSurfaceBakeParams& params,
                                       uint32& outDimX,
                                       uint32& outDimY,
                                       uint32& outDimZ)
{
    outDimX = outDimY = outDimZ = 0u;
    if (cloud.Empty())
        return;

    Mathematics::AABB bounds = cloud.Bounds;
    if (bounds.min.x > bounds.max.x)
    {
        bounds = Mathematics::AABB::Empty();
        for (const auto& g : cloud.Splats)
        {
            const float32 r = std::max({g.Scale.x, g.Scale.y, g.Scale.z, 0.01f}) * 3.0f;
            bounds.Expand(g.Position - Mathematics::Vector3{r, r, r});
            bounds.Expand(g.Position + Mathematics::Vector3{r, r, r});
        }
    }

    const float32 pad = std::max(params.BoundsPaddingMeters, 0.05f);
    const Mathematics::Vector3 ext = (bounds.max - bounds.min) + Mathematics::Vector3{2.0f * pad, 2.0f * pad, 2.0f * pad};
    const float32 maxSpan = std::max({ext.x, ext.y, ext.z, 0.05f});
    const uint32 maxDim = std::clamp(params.MaxGridDim, 8u, 192u);
    float32 voxelSize = std::max(params.VoxelSizeMeters, 1.0e-3f);
    if (maxSpan / voxelSize > static_cast<float32>(maxDim - 2u))
        voxelSize = maxSpan / static_cast<float32>(maxDim - 2u);

    outDimX = std::clamp(static_cast<uint32>(std::ceil(ext.x / voxelSize)) + 2u, 4u, maxDim);
    outDimY = std::clamp(static_cast<uint32>(std::ceil(ext.y / voxelSize)) + 2u, 4u, maxDim);
    outDimZ = std::clamp(static_cast<uint32>(std::ceil(ext.z / voxelSize)) + 2u, 4u, maxDim);
}

Mesh BakeSplatSurfaceMesh(const GaussianSplatting::SplatCloud& cloud,
                          const SplatSurfaceBakeParams& params)
{
    Mesh empty{};
    if (cloud.Empty())
    {
        return empty;
    }

    Mathematics::AABB bounds = cloud.Bounds;
    if (bounds.min.x > bounds.max.x)
    {
        bounds = Mathematics::AABB::Empty();
        for (const auto& g : cloud.Splats)
        {
            const float32 r = std::max({g.Scale.x, g.Scale.y, g.Scale.z, 0.01f}) * 3.0f;
            bounds.Expand(g.Position - Mathematics::Vector3{r, r, r});
            bounds.Expand(g.Position + Mathematics::Vector3{r, r, r});
        }
    }

    const float32 pad = std::max(params.BoundsPaddingMeters, 0.05f);
    const Mathematics::Vector3 minB = bounds.min - Mathematics::Vector3{pad, pad, pad};
    const Mathematics::Vector3 maxB = bounds.max + Mathematics::Vector3{pad, pad, pad};
    const Mathematics::Vector3 ext = maxB - minB;
    const float32 maxSpan = std::max({ext.x, ext.y, ext.z, 0.05f});

    const uint32 maxDim = std::clamp(params.MaxGridDim, 8u, 192u);
    float32 voxelSize = std::max(params.VoxelSizeMeters, 1.0e-3f);
    if (maxSpan / voxelSize > static_cast<float32>(maxDim - 2u))
    {
        voxelSize = maxSpan / static_cast<float32>(maxDim - 2u);
    }

    const uint32 nx = std::clamp(static_cast<uint32>(std::ceil(ext.x / voxelSize)) + 2u, 4u, maxDim);
    const uint32 ny = std::clamp(static_cast<uint32>(std::ceil(ext.y / voxelSize)) + 2u, 4u, maxDim);
    const uint32 nz = std::clamp(static_cast<uint32>(std::ceil(ext.z / voxelSize)) + 2u, 4u, maxDim);

    VoxelGrid grid;
    grid.Origin = minB;
    grid.VoxelSize = voxelSize;
    grid.DimX = nx;
    grid.DimY = ny;
    grid.DimZ = nz;
    grid.Values.assign(static_cast<size_t>(nx) * ny * nz, 0.0f);
    std::vector<Mathematics::Vector3> colorAccum(grid.Values.size(), Mathematics::Vector3{0.0f, 0.0f, 0.0f});
    std::vector<float32> weightAccum(grid.Values.size(), 0.0f);

    const float32 iso = std::clamp(params.IsoDensity, 0.01f, 10.0f);
    constexpr float32 kShC0 = 0.28209479177387814f;

    // Accumulate Gaussian density and SH-DC color per voxel using local 3-sigma bounding window.
    for (size_t i = 0; i < cloud.Splats.size(); ++i)
    {
        const GaussianSplatting::SplatGaussian& g = cloud.Splats[i];
        if (g.Opacity <= 1.0e-3f)
        {
            continue;
        }

        const Mathematics::Vector3 linearRgb{
            std::max(0.0f, 0.5f + g.ShDc.x * kShC0),
            std::max(0.0f, 0.5f + g.ShDc.y * kShC0),
            std::max(0.0f, 0.5f + g.ShDc.z * kShC0),
        };
        const Mathematics::Matrix3x3 invCov = Mathematics::Inverse(cloud.ComputeCovariance3D(i));
        const float32 rMax = std::max({g.Scale.x, g.Scale.y, g.Scale.z, voxelSize}) * 3.0f;

        const uint32 ix0 = static_cast<uint32>(std::max(0, static_cast<int32>(std::floor((g.Position.x - rMax - minB.x) / voxelSize))));
        const uint32 ix1 = static_cast<uint32>(std::min(static_cast<int32>(nx) - 1, static_cast<int32>(std::ceil((g.Position.x + rMax - minB.x) / voxelSize))));
        const uint32 iy0 = static_cast<uint32>(std::max(0, static_cast<int32>(std::floor((g.Position.y - rMax - minB.y) / voxelSize))));
        const uint32 iy1 = static_cast<uint32>(std::min(static_cast<int32>(ny) - 1, static_cast<int32>(std::ceil((g.Position.y + rMax - minB.y) / voxelSize))));
        const uint32 iz0 = static_cast<uint32>(std::max(0, static_cast<int32>(std::floor((g.Position.z - rMax - minB.z) / voxelSize))));
        const uint32 iz1 = static_cast<uint32>(std::min(static_cast<int32>(nz) - 1, static_cast<int32>(std::ceil((g.Position.z + rMax - minB.z) / voxelSize))));

        for (uint32 z = iz0; z <= iz1; ++z)
        {
            const float32 wz = minB.z + (static_cast<float32>(z) + 0.5f) * voxelSize - g.Position.z;
            for (uint32 y = iy0; y <= iy1; ++y)
            {
                const float32 wy = minB.y + (static_cast<float32>(y) + 0.5f) * voxelSize - g.Position.y;
                for (uint32 x = ix0; x <= ix1; ++x)
                {
                    const float32 wx = minB.x + (static_cast<float32>(x) + 0.5f) * voxelSize - g.Position.x;
                    const Mathematics::Vector3 d{wx, wy, wz};
                    const Mathematics::Vector3 id = invCov.Transform(d);
                    const float32 mahal = Mathematics::Vector3::Dot(d, id);
                    if (mahal < 18.0f)
                    {
                        const size_t idx = (static_cast<size_t>(z) * ny + y) * nx + x;
                        const float32 w = g.Opacity * std::exp(-0.5f * mahal);
                        grid.Values[idx] += w;
                        colorAccum[idx] = colorAccum[idx] + linearRgb * w;
                        weightAccum[idx] += w;
                    }
                }
            }
        }
    }

    // ExtractMarchingCubesMesh treats values < isoLevel as inside (negative gradient = outward normal).
    // Negate accumulated densities so inside high-density regions have value < -iso.
    for (float32& v : grid.Values)
    {
        v = -v;
    }

    Mesh mesh = MeshGeometryUtils::ExtractMarchingCubesMesh(grid, -iso);
    mesh.Name = "BakedSplatSurface";
    mesh.Color0.resize(mesh.Vertices.size() * 4u);
    const float32 invSpan = 1.0f / std::max(maxSpan, 1.0e-4f);
    for (size_t vIdx = 0; vIdx < mesh.Vertices.size(); ++vIdx)
    {
        Vertex& v = mesh.Vertices[vIdx];
        v.TexCoords[0] = (v.Position[0] - minB.x) * invSpan;
        v.TexCoords[1] = (v.Position[2] - minB.z) * invSpan;

        const uint32 gx = static_cast<uint32>(std::clamp(static_cast<int32>(std::floor((v.Position[0] - minB.x) / voxelSize)), 0, static_cast<int32>(nx) - 1));
        const uint32 gy = static_cast<uint32>(std::clamp(static_cast<int32>(std::floor((v.Position[1] - minB.y) / voxelSize)), 0, static_cast<int32>(ny) - 1));
        const uint32 gz = static_cast<uint32>(std::clamp(static_cast<int32>(std::floor((v.Position[2] - minB.z) / voxelSize)), 0, static_cast<int32>(nz) - 1));

        Mathematics::Vector3 bakedColor{0.5f, 0.5f, 0.5f};
        float32 bestW = weightAccum[(static_cast<size_t>(gz) * ny + gy) * nx + gx];
        if (bestW > 1.0e-6f)
        {
            bakedColor = colorAccum[(static_cast<size_t>(gz) * ny + gy) * nx + gx] * (1.0f / bestW);
        }
        else
        {
            // Sample 1-ring neighborhood if surface vertex falls just outside peak voxel center.
            Mathematics::Vector3 sumC{0.0f, 0.0f, 0.0f};
            float32 sumW = 0.0f;
            for (int32 dz = -1; dz <= 1; ++dz)
            {
                const int32 nzIdx = std::clamp(static_cast<int32>(gz) + dz, 0, static_cast<int32>(nz) - 1);
                for (int32 dy = -1; dy <= 1; ++dy)
                {
                    const int32 nyIdx = std::clamp(static_cast<int32>(gy) + dy, 0, static_cast<int32>(ny) - 1);
                    for (int32 dx = -1; dx <= 1; ++dx)
                    {
                        const int32 nxIdx = std::clamp(static_cast<int32>(gx) + dx, 0, static_cast<int32>(nx) - 1);
                        const size_t nIdx = (static_cast<size_t>(nzIdx) * ny + nyIdx) * nx + nxIdx;
                        sumC = sumC + colorAccum[nIdx];
                        sumW += weightAccum[nIdx];
                    }
                }
            }
            if (sumW > 1.0e-6f)
                bakedColor = sumC * (1.0f / sumW);
        }

        mesh.Color0[vIdx * 4u + 0u] = Math::Clamp01(bakedColor.x);
        mesh.Color0[vIdx * 4u + 1u] = Math::Clamp01(bakedColor.y);
        mesh.Color0[vIdx * 4u + 2u] = Math::Clamp01(bakedColor.z);
        mesh.Color0[vIdx * 4u + 3u] = 1.0f;
    }
    return mesh;
}

} // namespace GameEngine
