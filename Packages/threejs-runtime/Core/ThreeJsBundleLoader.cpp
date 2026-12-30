#include "ThreeJsBundleLoader.h"

#include "Engine/Rendering/ProceduralMeshInstanceService.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>

#ifdef GE_HAVE_MESHOPTIMIZER
#include <meshoptimizer.h>
#endif

namespace GameEngine::ThreeJsRuntime
{
namespace
{

float Sanitize01(float v)
{
    if (!std::isfinite(v))
        return 1.0f;
    return std::clamp(v, 0.0f, 1.0f);
}

bool ReadString(std::ifstream& in, std::string& out, std::uint32_t maxLen)
{
    std::uint32_t len = 0;
    in.read(reinterpret_cast<char*>(&len), sizeof(len));
    if (!in || len > maxLen)
        return false;
    out.resize(len);
    if (len > 0)
        in.read(out.data(), static_cast<std::streamsize>(len));
    return static_cast<bool>(in);
}

} // namespace

bool LoadThreeJsWorldBundle(const std::string& path,
                            ThreeJsWorldBundle& outBundle,
                            std::string* outError)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        if (outError)
            *outError = "Cannot open Three.js bundle file: " + path;
        return false;
    }

    char magic[4]{};
    in.read(magic, 4);
    const bool isV1 = (std::memcmp(magic, "T3WB", 4) == 0);
    const bool isV2 = (std::memcmp(magic, "T3W2", 4) == 0);
    if (!in || (!isV1 && !isV2))
    {
        if (outError)
            *outError = "Invalid Three.js bundle magic header (expected T3WB or T3W2): " + path;
        return false;
    }

    std::uint32_t batchCount = 0;
    in.read(reinterpret_cast<char*>(&batchCount), sizeof(batchCount));
    if (!in || batchCount > 256u || (isV1 && batchCount == 0u))
    {
        if (outError)
            *outError = "Invalid Three.js bundle batch count in: " + path;
        return false;
    }

    outBundle = ThreeJsWorldBundle{};
    outBundle.Batches.reserve(batchCount);
    bool haveAnyBounds = false;
    Mathematics::Vector3 minAll{};
    Mathematics::Vector3 maxAll{};

    auto readBatch = [&](std::uint32_t b,
                         std::string& outName,
                         ThreeJsBundleMaterial& outMat,
                         std::shared_ptr<Mesh>& outMesh,
                         Mathematics::BoundingBox& outBounds,
                         std::uint32_t& outVCount,
                         std::uint32_t& outICount) -> bool {
        if (!ReadString(in, outName, 4096u) ||
            !ReadString(in, outMat.AlbedoPath, 4096u) ||
            !ReadString(in, outMat.NormalPath, 4096u))
        {
            if (outError)
                *outError = "Failed reading Three.js bundle string header at batch " + std::to_string(b);
            return false;
        }

        float floats[13]{};
        in.read(reinterpret_cast<char*>(floats), sizeof(floats));
        in.read(reinterpret_cast<char*>(&outMat.Flags), sizeof(outMat.Flags));
        std::uint32_t vCount = 0;
        std::uint32_t iCount = 0;
        in.read(reinterpret_cast<char*>(&vCount), sizeof(vCount));
        in.read(reinterpret_cast<char*>(&iCount), sizeof(iCount));
        if (!in || vCount > 4500000u || iCount > 13500000u)
        {
            if (outError)
                *outError = "Invalid Three.js bundle geometry sizes in batch " + outName;
            return false;
        }

        outMat.BaseColor = {floats[0], floats[1], floats[2], floats[3]};
        outMat.Emissive[0] = floats[4];
        outMat.Emissive[1] = floats[5];
        outMat.Emissive[2] = floats[6];
        outMat.EmissionNits = floats[7];
        outMat.Roughness = floats[8];
        outMat.Metallic = floats[9];
        outMat.ClearCoat = floats[10];
        outMat.ClearCoatRoughness = floats[11];
        outMat.AlphaCutoff = floats[12];

        const bool hasCol = outMat.HasColor0();
        std::vector<float> pos(static_cast<std::size_t>(vCount) * 3u);
        std::vector<float> nrm(static_cast<std::size_t>(vCount) * 3u);
        std::vector<float> uvs(static_cast<std::size_t>(vCount) * 2u);
        std::vector<float> col(hasCol ? (static_cast<std::size_t>(vCount) * 4u) : 0u);
        std::vector<std::uint32_t> idx(iCount);

        in.read(reinterpret_cast<char*>(pos.data()), static_cast<std::streamsize>(pos.size() * sizeof(float)));
        in.read(reinterpret_cast<char*>(nrm.data()), static_cast<std::streamsize>(nrm.size() * sizeof(float)));
        in.read(reinterpret_cast<char*>(uvs.data()), static_cast<std::streamsize>(uvs.size() * sizeof(float)));
        if (hasCol)
            in.read(reinterpret_cast<char*>(col.data()), static_cast<std::streamsize>(col.size() * sizeof(float)));
        in.read(reinterpret_cast<char*>(idx.data()), static_cast<std::streamsize>(idx.size() * sizeof(std::uint32_t)));
        if (!in)
        {
            if (outError)
                *outError = "Truncated Three.js bundle payload in batch " + outName;
            return false;
        }

        auto mesh = std::make_shared<Mesh>();
        mesh->Name = outName;
        mesh->Vertices.resize(vCount);
        for (std::uint32_t i = 0; i < vCount; ++i)
        {
            Vertex& v = mesh->Vertices[i];
            v.Position[0] = std::isfinite(pos[i * 3u + 0u]) ? pos[i * 3u + 0u] : 0.0f;
            v.Position[1] = std::isfinite(pos[i * 3u + 1u]) ? pos[i * 3u + 1u] : 0.0f;
            v.Position[2] = std::isfinite(pos[i * 3u + 2u]) ? pos[i * 3u + 2u] : 0.0f;
            const float nx = std::isfinite(nrm[i * 3u + 0u]) ? nrm[i * 3u + 0u] : 0.0f;
            const float ny = std::isfinite(nrm[i * 3u + 1u]) ? nrm[i * 3u + 1u] : 1.0f;
            const float nz = std::isfinite(nrm[i * 3u + 2u]) ? nrm[i * 3u + 2u] : 0.0f;
            const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (nl > 1.0e-5f)
            {
                v.Normal[0] = nx / nl;
                v.Normal[1] = ny / nl;
                v.Normal[2] = nz / nl;
            }
            else
            {
                v.Normal[0] = 0.0f;
                v.Normal[1] = 1.0f;
                v.Normal[2] = 0.0f;
            }
            v.TexCoords[0] = std::isfinite(uvs[i * 2u + 0u]) ? uvs[i * 2u + 0u] : 0.0f;
            v.TexCoords[1] = std::isfinite(uvs[i * 2u + 1u]) ? uvs[i * 2u + 1u] : 0.0f;
            if (std::fabs(v.Normal[1]) < 0.9f)
            {
                const float tx = v.Normal[2];
                const float tz = -v.Normal[0];
                const float tl = std::sqrt(tx * tx + tz * tz);
                v.Tangent[0] = (tl > 1.0e-5f) ? (tx / tl) : 1.0f;
                v.Tangent[1] = 0.0f;
                v.Tangent[2] = (tl > 1.0e-5f) ? (tz / tl) : 0.0f;
            }
            else
            {
                v.Tangent[0] = 1.0f;
                v.Tangent[1] = 0.0f;
                v.Tangent[2] = 0.0f;
            }
            v.Tangent[3] = 1.0f;
        }

        if (hasCol)
        {
            mesh->Color0.resize(static_cast<std::size_t>(vCount) * 4u);
            for (std::size_t k = 0; k < mesh->Color0.size(); ++k)
                mesh->Color0[k] = Sanitize01(col[k]);
        }

        mesh->Indices = std::move(idx);
#ifdef GE_HAVE_MESHOPTIMIZER
        const std::size_t triCount = mesh->Indices.size() / 3u;
        const bool isIndexedMesh = (vCount < mesh->Indices.size() * 0.85f);
        if (triCount > 150000u && isIndexedMesh)
        {
            const std::size_t targetIndices = 120000u * 3u;
            std::vector<std::uint32_t> simplified(mesh->Indices.size());
            float lodError = 0.0f;
            const std::size_t newCount = meshopt_simplify(
                simplified.data(),
                mesh->Indices.data(),
                mesh->Indices.size(),
                &mesh->Vertices[0].Position[0],
                mesh->Vertices.size(),
                sizeof(Vertex),
                targetIndices,
                0.002f,
                meshopt_SimplifyLockBorder,
                &lodError);
            if (newCount >= 3u && newCount < mesh->Indices.size())
            {
                simplified.resize(newCount);
                std::vector<unsigned int> remap(mesh->Vertices.size(), ~0u);
                const std::size_t uniqueVerts = meshopt_generateVertexRemap(
                    remap.data(), simplified.data(), simplified.size(),
                    mesh->Vertices.data(), mesh->Vertices.size(), sizeof(Vertex));
                if (uniqueVerts > 0u && uniqueVerts <= mesh->Vertices.size())
                {
                    std::vector<Vertex> compactVerts(uniqueVerts);
                    for (std::size_t vi = 0; vi < mesh->Vertices.size(); ++vi)
                    {
                        if (remap[vi] != ~0u)
                            compactVerts[remap[vi]] = mesh->Vertices[vi];
                    }
                    if (hasCol && mesh->Color0.size() == mesh->Vertices.size() * 4u)
                    {
                        Vector<float> compactCol(uniqueVerts * 4u);
                        for (std::size_t vi = 0; vi < mesh->Vertices.size(); ++vi)
                        {
                            const unsigned int dst = remap[vi];
                            if (dst != ~0u)
                            {
                                compactCol[dst * 4u + 0u] = mesh->Color0[vi * 4u + 0u];
                                compactCol[dst * 4u + 1u] = mesh->Color0[vi * 4u + 1u];
                                compactCol[dst * 4u + 2u] = mesh->Color0[vi * 4u + 2u];
                                compactCol[dst * 4u + 3u] = mesh->Color0[vi * 4u + 3u];
                            }
                        }
                        mesh->Color0 = std::move(compactCol);
                    }
                    for (std::uint32_t& ix : simplified)
                        ix = remap[ix];
                    mesh->Vertices.assign(compactVerts.begin(), compactVerts.end());
                    mesh->Indices.assign(simplified.begin(), simplified.end());
                    vCount = static_cast<std::uint32_t>(mesh->Vertices.size());
                    iCount = static_cast<std::uint32_t>(mesh->Indices.size());
                }
            }
        }
#endif
        outBounds = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
        outMesh = std::move(mesh);
        outVCount = vCount;
        outICount = iCount;
        return true;
    };

    for (std::uint32_t b = 0; b < batchCount; ++b)
    {
        ThreeJsBundleBatch batch{};
        std::uint32_t vCount = 0, iCount = 0;
        if (!readBatch(b, batch.Name, batch.Material, batch.CpuMesh, batch.Bounds, vCount, iCount))
            return false;
        if (vCount > 0u)
        {
            const Mathematics::Vector3 bMin = batch.Bounds.center - batch.Bounds.halfExtents;
            const Mathematics::Vector3 bMax = batch.Bounds.center + batch.Bounds.halfExtents;
            if (!haveAnyBounds)
            {
                minAll = bMin;
                maxAll = bMax;
                haveAnyBounds = true;
            }
            else
            {
                minAll.x = std::min(minAll.x, bMin.x);
                minAll.y = std::min(minAll.y, bMin.y);
                minAll.z = std::min(minAll.z, bMin.z);
                maxAll.x = std::max(maxAll.x, bMax.x);
                maxAll.y = std::max(maxAll.y, bMax.y);
                maxAll.z = std::max(maxAll.z, bMax.z);
            }
        }
        outBundle.TotalVertices += vCount;
        outBundle.TotalTriangles += iCount / 3u;
        outBundle.Batches.push_back(std::move(batch));
    }

    if (isV2)
    {
        std::uint32_t instBatchCount = 0;
        in.read(reinterpret_cast<char*>(&instBatchCount), sizeof(instBatchCount));
        if (!in || instBatchCount > 256u)
        {
            if (outError)
                *outError = "Invalid Three.js v2 instanced batch count in: " + path;
            return false;
        }
        outBundle.InstancedBatches.reserve(instBatchCount);
        for (std::uint32_t ib = 0; ib < instBatchCount; ++ib)
        {
            ThreeJsInstancedBatch batch{};
            std::uint32_t vCount = 0, iCount = 0;
            if (!readBatch(batchCount + ib, batch.Name, batch.Material, batch.CpuMesh, batch.Bounds, vCount, iCount))
                return false;
            std::uint32_t instCount = 0;
            std::uint32_t hasInstCol = 0;
            in.read(reinterpret_cast<char*>(&instCount), sizeof(instCount));
            in.read(reinterpret_cast<char*>(&hasInstCol), sizeof(hasInstCol));
            if (!in || instCount > 200000u)
            {
                if (outError)
                    *outError = "Invalid Three.js v2 instance count in batch " + batch.Name;
                return false;
            }
            batch.Instances.resize(instCount);
            if (instCount > 0u)
            {
                std::vector<float> mats(static_cast<std::size_t>(instCount) * 16u);
                in.read(reinterpret_cast<char*>(mats.data()), static_cast<std::streamsize>(mats.size() * sizeof(float)));
                std::vector<float> cols;
                if (hasInstCol)
                {
                    cols.resize(static_cast<std::size_t>(instCount) * 4u);
                    in.read(reinterpret_cast<char*>(cols.data()), static_cast<std::streamsize>(cols.size() * sizeof(float)));
                }
                if (!in)
                {
                    if (outError)
                        *outError = "Truncated Three.js v2 instance payload in batch " + batch.Name;
                    return false;
                }
                for (std::uint32_t i = 0; i < instCount; ++i)
                {
                    auto& dst = batch.Instances[i];
                    std::memcpy(dst.Matrix, mats.data() + static_cast<std::size_t>(i) * 16u, sizeof(dst.Matrix));
                    if (hasInstCol)
                    {
                        dst.Color[0] = Sanitize01(cols[static_cast<std::size_t>(i) * 4u + 0u]);
                        dst.Color[1] = Sanitize01(cols[static_cast<std::size_t>(i) * 4u + 1u]);
                        dst.Color[2] = Sanitize01(cols[static_cast<std::size_t>(i) * 4u + 2u]);
                        dst.Color[3] = Sanitize01(cols[static_cast<std::size_t>(i) * 4u + 3u]);
                    }
                }
            }
            outBundle.TotalVertices += vCount;
            outBundle.TotalTriangles += iCount / 3u;
            outBundle.InstancedBatches.push_back(std::move(batch));
        }
    }

    if (haveAnyBounds)
    {
        outBundle.TotalBounds.center = (minAll + maxAll) * 0.5f;
        outBundle.TotalBounds.halfExtents = (maxAll - minAll) * 0.5f;
    }
    return true;
}

} // namespace GameEngine::ThreeJsRuntime
