#include "Engine/GaussianSplatting/SplatSurfaceBaker.h"

#include "Assets/MeshGeometryUtils.h"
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

    const float32 iso = std::clamp(params.IsoDensity, 0.01f, 10.0f);

    // Accumulate Gaussian density per voxel using local 3-sigma bounding window.
    for (size_t i = 0; i < cloud.Splats.size(); ++i)
    {
        const GaussianSplatting::SplatGaussian& g = cloud.Splats[i];
        if (g.Opacity <= 1.0e-3f)
        {
            continue;
        }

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
                        grid.Values[(static_cast<size_t>(z) * ny + y) * nx + x] +=
                            g.Opacity * std::exp(-0.5f * mahal);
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
    return mesh;
}

} // namespace GameEngine
