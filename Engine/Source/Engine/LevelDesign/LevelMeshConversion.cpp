#include "Engine/LevelDesign/LevelMeshConversion.h"

#include "Types/FlatMap.h"

#include <algorithm>
#include <limits>
#include <vector>

namespace GameEngine::LevelDesign
{
namespace
{

GameEngine::Vertex ToEngineVertex(const LevelMeshVertex& src)
{
    GameEngine::Vertex dst{};
    dst.Position[0] = src.Position.x;
    dst.Position[1] = src.Position.y;
    dst.Position[2] = src.Position.z;
    dst.Normal[0] = src.Normal.x;
    dst.Normal[1] = src.Normal.y;
    dst.Normal[2] = src.Normal.z;
    dst.TexCoords[0] = src.Uv0.x;
    dst.TexCoords[1] = src.Uv0.y;
    dst.Tangent[0] = src.Tangent.x;
    dst.Tangent[1] = src.Tangent.y;
    dst.Tangent[2] = src.Tangent.z;
    dst.Tangent[3] = src.Tangent.w;
    return dst;
}

void AppendUnpackedColor0(uint32 rgba8, Vector<float>& outColor0)
{
    constexpr float kInv255 = 1.0f / 255.0f;
    outColor0.push_back(static_cast<float>((rgba8 >> 0u) & 0xFFu) * kInv255);
    outColor0.push_back(static_cast<float>((rgba8 >> 8u) & 0xFFu) * kInv255);
    outColor0.push_back(static_cast<float>((rgba8 >> 16u) & 0xFFu) * kInv255);
    outColor0.push_back(static_cast<float>((rgba8 >> 24u) & 0xFFu) * kInv255);
}

void AppendUv1(const Mathematics::Vector2& uv1, Vector<float>& outUv1)
{
    outUv1.push_back(uv1.x);
    outUv1.push_back(uv1.y);
}

void PopulateMeshBounds(GameEngine::Mesh& mesh)
{
    if (mesh.Vertices.empty())
        return;
    float minX = std::numeric_limits<float>::infinity();
    float minY = std::numeric_limits<float>::infinity();
    float minZ = std::numeric_limits<float>::infinity();
    float maxX = -std::numeric_limits<float>::infinity();
    float maxY = -std::numeric_limits<float>::infinity();
    float maxZ = -std::numeric_limits<float>::infinity();
    for (const GameEngine::Vertex& v : mesh.Vertices)
    {
        minX = std::min(minX, v.Position[0]);
        minY = std::min(minY, v.Position[1]);
        minZ = std::min(minZ, v.Position[2]);
        maxX = std::max(maxX, v.Position[0]);
        maxY = std::max(maxY, v.Position[1]);
        maxZ = std::max(maxZ, v.Position[2]);
    }
    mesh.MinBounds[0] = minX;
    mesh.MinBounds[1] = minY;
    mesh.MinBounds[2] = minZ;
    mesh.MaxBounds[0] = maxX;
    mesh.MaxBounds[1] = maxY;
    mesh.MaxBounds[2] = maxZ;
}

} // namespace

GameEngine::Mesh ConvertBuiltLevelMeshToEngineMesh(const BuiltLevelMesh& built,
                                                   std::string_view name,
                                                   uint32 materialIndex,
                                                   bool includeColor0, bool includeUv1)
{
    GameEngine::Mesh mesh;
    mesh.Name.assign(name.begin(), name.end());
    mesh.MaterialIndex = materialIndex;
    mesh.PrimitiveTopology = MeshPrimitiveTopology::Triangles;

    mesh.Vertices.reserve(built.Vertices.size());
    if (includeColor0)
        mesh.Color0.reserve(built.Vertices.size() * 4u);
    if (includeUv1)
        mesh.TexCoords1.reserve(built.Vertices.size() * 2u);

    for (const LevelMeshVertex& v : built.Vertices)
    {
        mesh.Vertices.push_back(ToEngineVertex(v));
        if (includeColor0)
            AppendUnpackedColor0(v.Color, mesh.Color0);
        if (includeUv1)
            AppendUv1(v.Uv1, mesh.TexCoords1);
    }

    mesh.Indices.assign(built.Indices.begin(), built.Indices.end());
    PopulateMeshBounds(mesh);
    return mesh;
}

std::vector<GameEngine::Mesh> SplitBuiltLevelMeshByMaterial(
    const BuiltLevelMesh& built, const LevelMeshConversionOptions& options)
{
    std::vector<GameEngine::Mesh> result;
    const uint32 triCount = built.TriangleCount();
    if (triCount == 0u || built.Vertices.empty())
        return result;

    std::vector<uint32> uniqueSlots;
    uniqueSlots.reserve(triCount);
    for (uint32 t = 0; t < triCount; ++t)
    {
        const uint32 slot =
            t < built.TriangleMaterialSlots.size() ? built.TriangleMaterialSlots[t] : 0u;
        uniqueSlots.push_back(slot);
    }
    std::sort(uniqueSlots.begin(), uniqueSlots.end());
    uniqueSlots.erase(std::unique(uniqueSlots.begin(), uniqueSlots.end()), uniqueSlots.end());

    result.reserve(uniqueSlots.size());
    for (uint32 slot : uniqueSlots)
    {
        GameEngine::Mesh part;
        part.Name = options.BaseName + "_mat" + std::to_string(slot);
        part.MaterialIndex = slot;
        part.PrimitiveTopology = MeshPrimitiveTopology::Triangles;

        FlatMap<uint32, uint32> remap;
        for (uint32 t = 0; t < triCount; ++t)
        {
            const uint32 triSlot =
                t < built.TriangleMaterialSlots.size() ? built.TriangleMaterialSlots[t] : 0u;
            if (triSlot != slot)
                continue;

            for (uint32 corner = 0; corner < 3u; ++corner)
            {
                const uint32 srcIdx = built.Indices[static_cast<size_t>(t) * 3u + corner];
                if (srcIdx >= built.Vertices.size())
                    continue;
                uint32 dstIdx = 0u;
                if (const uint32* existing = remap.Find(srcIdx))
                {
                    dstIdx = *existing;
                }
                else
                {
                    dstIdx = static_cast<uint32>(part.Vertices.size());
                    remap.InsertOrAssign(srcIdx, dstIdx);
                    const LevelMeshVertex& v = built.Vertices[srcIdx];
                    part.Vertices.push_back(ToEngineVertex(v));
                    if (options.IncludeColor0)
                        AppendUnpackedColor0(v.Color, part.Color0);
                    if (options.IncludeUv1)
                        AppendUv1(v.Uv1, part.TexCoords1);
                }
                part.Indices.push_back(dstIdx);
            }
        }
        if (!part.Indices.empty())
        {
            PopulateMeshBounds(part);
            result.push_back(std::move(part));
        }
    }

    return result;
}

} // namespace GameEngine::LevelDesign
