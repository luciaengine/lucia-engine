#include "GeoloJsMeshBuilder.h"

#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "GeoloFormationBuilder.h"
#include "Types/Fnv1a.h"

#include <cmath>
#include <cstring>

namespace GameEngine::GeoloJs
{
namespace
{

uint64_t HashFloatBits(uint64_t h, float v) noexcept
{
    const float normalized = (v == 0.0f) ? 0.0f : v;
    uint32_t bits = 0u;
    std::memcpy(&bits, &normalized, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

} // namespace

uint64_t HashGeoloFormation(const Components::GeoloFormation& comp)
{
    Components::GeoloFormation clean = comp;
    clean.Sanitize();

    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, clean.Seed);
    h = Hashing::HashCombine(h, clean.Mode);
    h = Hashing::HashCombine(h, clean.Variant);
    h = Hashing::HashCombine(h, clean.Rock);
    h = Hashing::HashCombine(h, clean.Lod);
    h = HashFloatBits(h, clean.Process);
    h = HashFloatBits(h, clean.Weathering);
    h = HashFloatBits(h, clean.Transport);
    h = HashFloatBits(h, clean.StrataStrength);
    h = HashFloatBits(h, clean.FractureDensity);
    h = HashFloatBits(h, clean.ScaleX);
    h = HashFloatBits(h, clean.ScaleY);
    h = HashFloatBits(h, clean.ScaleZ);
    h = Hashing::HashCombine(h, static_cast<uint64_t>(clean.GravelCount));
    h = HashFloatBits(h, clean.GravelSpread);
    h = Hashing::HashCombine(h, clean.CastsShadows ? 1ull : 0ull);
    h = Hashing::HashCombine(h, clean.Revision);
    return h == 0u ? 1u : h;
}

GeoloCpuMeshOutput BuildGeoloFormationMesh(const Components::GeoloFormation& comp)
{
    Components::GeoloFormation clean = comp;
    clean.Sanitize();

    const FormationBuildParams params = ToFormationParams(clean);
    const GeoloMeshData data = BuildGeoloGeometry(params);
    const LithologySpec& spec = GetLithologySpec(params.Rock);

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = std::string("GeoloJs_") + GeoloModeLabel(params.Mode);

    const std::size_t vertCount = data.VertexCount();
    mesh->Vertices.reserve(vertCount);

    for (std::size_t i = 0u; i < vertCount; ++i)
    {
        const std::size_t i3 = i * 3u;
        const float px = data.Positions[i3 + 0u];
        const float py = data.Positions[i3 + 1u];
        const float pz = data.Positions[i3 + 2u];
        float nx = (i3 + 2u < data.Normals.size()) ? data.Normals[i3 + 0u] : 0.0f;
        float ny = (i3 + 2u < data.Normals.size()) ? data.Normals[i3 + 1u] : 1.0f;
        float nz = (i3 + 2u < data.Normals.size()) ? data.Normals[i3 + 2u] : 0.0f;
        const float nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (!std::isfinite(nLen) || nLen < 1e-4f)
        {
            nx = 0.0f;
            ny = 1.0f;
            nz = 0.0f;
        }
        else
        {
            nx /= nLen;
            ny /= nLen;
            nz /= nLen;
        }

        Vertex v{};
        v.Position[0] = px;
        v.Position[1] = py;
        v.Position[2] = pz;
        v.Normal[0] = nx;
        v.Normal[1] = ny;
        v.Normal[2] = nz;

        // World-scale triplanar UV projection scaled by lithology tile size.
        const float uvScale = 1.0f / std::max(0.25f, spec.TileMeters);
        if (std::fabs(ny) > 0.7f)
        {
            v.TexCoords[0] = px * uvScale;
            v.TexCoords[1] = pz * uvScale;
            v.Tangent[0] = 1.0f;
            v.Tangent[1] = 0.0f;
            v.Tangent[2] = 0.0f;
        }
        else if (std::fabs(nx) > std::fabs(nz))
        {
            v.TexCoords[0] = pz * uvScale;
            v.TexCoords[1] = py * uvScale;
            v.Tangent[0] = 0.0f;
            v.Tangent[1] = 0.0f;
            v.Tangent[2] = 1.0f;
        }
        else
        {
            v.TexCoords[0] = px * uvScale;
            v.TexCoords[1] = py * uvScale;
            v.Tangent[0] = 1.0f;
            v.Tangent[1] = 0.0f;
            v.Tangent[2] = 0.0f;
        }
        v.Tangent[3] = 1.0f;
        mesh->Vertices.push_back(v);
    }

    mesh->Indices.reserve(data.Indices.size());
    for (std::size_t t = 0u; t + 2u < data.Indices.size(); t += 3u)
    {
        const uint32_t i0 = data.Indices[t + 0u];
        const uint32_t i1 = data.Indices[t + 1u];
        const uint32_t i2 = data.Indices[t + 2u];
        if (i0 < vertCount && i1 < vertCount && i2 < vertCount)
        {
            mesh->Indices.push_back(i0);
            mesh->Indices.push_back(i1);
            mesh->Indices.push_back(i2);
        }
    }

    const Mathematics::BoundingBox bounds =
        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    mesh->MinBounds[0] = bounds.center.x - bounds.halfExtents.x;
    mesh->MinBounds[1] = bounds.center.y - bounds.halfExtents.y;
    mesh->MinBounds[2] = bounds.center.z - bounds.halfExtents.z;
    mesh->MaxBounds[0] = bounds.center.x + bounds.halfExtents.x;
    mesh->MaxBounds[1] = bounds.center.y + bounds.halfExtents.y;
    mesh->MaxBounds[2] = bounds.center.z + bounds.halfExtents.z;

    GeoloCpuMeshOutput out{};
    out.CpuMesh = std::move(mesh);
    out.LocalBounds = bounds;
    out.Revision = HashGeoloFormation(clean);
    out.BaseColor = Mathematics::Vector4(spec.Color[0], spec.Color[1], spec.Color[2], 1.0f);
    out.Roughness = spec.Roughness;
    out.Metallic = 0.0f;
    out.Audit = data.Audit;
    return out;
}

} // namespace GameEngine::GeoloJs
