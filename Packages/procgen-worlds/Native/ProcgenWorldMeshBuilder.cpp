#include "ProcgenWorldMeshBuilder.h"

#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "ProcgenWorlds.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::ProcgenWorlds
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;

uint64_t HashFloatBits(uint64_t h, float v)
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

void BuildTerrainMesh(Mesh& mesh, const Components::ProcgenWorld& comp)
{
    const WorldMapParams params = ToWorldMapParams(comp);
    const WorldMapData map = GenerateWorldMap(params);
    if (!map.IsValid() || map.Width < 2u || map.Height < 2u)
        return;

    const uint32_t w = map.Width;
    const uint32_t h = map.Height;
    const float size = comp.WorldSizeMeters;
    const float halfSize = size * 0.5f;
    const float seaLevel = params.SeaLevel;
    const float elevScale = comp.ElevationScaleMeters;

    mesh.Vertices.reserve(static_cast<size_t>(w) * static_cast<size_t>(h));
    for (uint32_t y = 0u; y < h; ++y)
    {
        const float v = static_cast<float>(y) / static_cast<float>(h - 1u);
        const float z = v * size - halfSize;
        for (uint32_t x = 0u; x < w; ++x)
        {
            const float u = static_cast<float>(x) / static_cast<float>(w - 1u);
            const float wx = u * size - halfSize;
            const float e = map.Elevation[map.CellIndex(x, y)];
            const float wy = std::max(0.0f, e - seaLevel) * elevScale;

            Vertex vert{};
            vert.Position[0] = wx;
            vert.Position[1] = wy;
            vert.Position[2] = z;
            vert.Normal[0] = 0.0f;
            vert.Normal[1] = 1.0f;
            vert.Normal[2] = 0.0f;
            vert.TexCoords[0] = u;
            vert.TexCoords[1] = v;
            vert.Tangent[0] = 1.0f;
            vert.Tangent[1] = 0.0f;
            vert.Tangent[2] = 0.0f;
            vert.Tangent[3] = 1.0f;
            mesh.Vertices.push_back(vert);
        }
    }

    mesh.Indices.reserve(static_cast<size_t>(w - 1u) * static_cast<size_t>(h - 1u) * 6u);
    for (uint32_t y = 0u; y + 1u < h; ++y)
    {
        for (uint32_t x = 0u; x + 1u < w; ++x)
        {
            const uint32_t i00 = y * w + x;
            const uint32_t i10 = i00 + 1u;
            const uint32_t i01 = i00 + w;
            const uint32_t i11 = i01 + 1u;

            // CCW winding facing +Y
            mesh.Indices.push_back(i00);
            mesh.Indices.push_back(i01);
            mesh.Indices.push_back(i10);

            mesh.Indices.push_back(i10);
            mesh.Indices.push_back(i01);
            mesh.Indices.push_back(i11);
        }
    }

    Engine::Renderer::ProceduralMeshInstanceService::RecomputeSmoothNormals(mesh);
}

void BuildPlanetMesh(Mesh& mesh, const Components::ProcgenWorld& comp)
{
    const PlanetParams params = ToPlanetParams(comp);
    const ProceduralPlanetData planet = GenerateProceduralPlanet(params);
    if (!planet.IsValid())
        return;

    const size_t vertCount = planet.Directions.size();
    mesh.Vertices.reserve(vertCount);
    for (size_t i = 0u; i < vertCount; ++i)
    {
        const Mathematics::Vector3& dir = planet.Directions[i];
        const float elev = planet.Elevation[i];
        const float relief = std::max(0.0f, elev - planet.ResolvedSeaLevel) * comp.PlanetReliefMeters;
        const float radius = comp.PlanetRadiusMeters + relief;

        const float u = 0.5f + std::atan2(dir.z, dir.x) / (2.0f * kPi);
        const float v = 0.5f - std::asin(std::clamp(dir.y, -1.0f, 1.0f)) / kPi;

        Vertex vert{};
        vert.Position[0] = dir.x * radius;
        vert.Position[1] = dir.y * radius;
        vert.Position[2] = dir.z * radius;
        vert.Normal[0] = dir.x;
        vert.Normal[1] = dir.y;
        vert.Normal[2] = dir.z;
        vert.TexCoords[0] = u;
        vert.TexCoords[1] = v;
        // East tangent vector on unit sphere
        const float tx = -dir.z;
        const float tz = dir.x;
        const float tLen = std::sqrt(tx * tx + tz * tz);
        if (tLen > 1e-4f)
        {
            vert.Tangent[0] = tx / tLen;
            vert.Tangent[1] = 0.0f;
            vert.Tangent[2] = tz / tLen;
        }
        else
        {
            vert.Tangent[0] = 1.0f;
            vert.Tangent[1] = 0.0f;
            vert.Tangent[2] = 0.0f;
        }
        vert.Tangent[3] = 1.0f;
        mesh.Vertices.push_back(vert);
    }

    mesh.Indices.reserve(planet.Triangles.size() * 3u);
    for (const PlanetTriangle& tri : planet.Triangles)
    {
        if (tri.A >= vertCount || tri.B >= vertCount || tri.C >= vertCount)
            continue;
        // Verify outward winding relative to sphere center
        const Vertex& va = mesh.Vertices[tri.A];
        const Vertex& vb = mesh.Vertices[tri.B];
        const Vertex& vc = mesh.Vertices[tri.C];
        const float abx = vb.Position[0] - va.Position[0];
        const float aby = vb.Position[1] - va.Position[1];
        const float abz = vb.Position[2] - va.Position[2];
        const float acx = vc.Position[0] - va.Position[0];
        const float acy = vc.Position[1] - va.Position[1];
        const float acz = vc.Position[2] - va.Position[2];
        const float nx = aby * acz - abz * acy;
        const float ny = abz * acx - abx * acz;
        const float nz = abx * acy - aby * acx;
        const float outward = nx * va.Position[0] + ny * va.Position[1] + nz * va.Position[2];

        mesh.Indices.push_back(tri.A);
        if (outward >= 0.0f)
        {
            mesh.Indices.push_back(tri.B);
            mesh.Indices.push_back(tri.C);
        }
        else
        {
            mesh.Indices.push_back(tri.C);
            mesh.Indices.push_back(tri.B);
        }
    }

    Engine::Renderer::ProceduralMeshInstanceService::RecomputeSmoothNormals(mesh);
}

} // namespace

uint64_t HashProcgenWorld(const Components::ProcgenWorld& comp)
{
    Components::ProcgenWorld clean = comp;
    SanitizeWorldComponent(clean);

    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, clean.Mode);
    h = Hashing::HashCombine(h, clean.SolveSeaLevelForOceanFraction ? 1ull : 0ull);
    h = Hashing::HashCombine(h, clean.CastsShadows ? 1ull : 0ull);
    h = Hashing::HashCombine(h, clean.Seed);
    h = Hashing::HashCombine(h, clean.Width);
    h = Hashing::HashCombine(h, clean.Height);
    h = Hashing::HashCombine(h, static_cast<uint64_t>(clean.Octaves));
    h = HashFloatBits(h, clean.NoiseFrequency);
    h = HashFloatBits(h, clean.RadialFalloff);
    h = HashFloatBits(h, clean.SeaLevel);
    h = HashFloatBits(h, clean.MoistureFrequency);
    h = HashFloatBits(h, clean.WorldSizeMeters);
    h = HashFloatBits(h, clean.ElevationScaleMeters);
    h = Hashing::HashCombine(h, static_cast<uint64_t>(clean.PlanetSubdivisions));
    h = HashFloatBits(h, clean.PlanetRadiusMeters);
    h = HashFloatBits(h, clean.PlanetReliefMeters);
    h = HashFloatBits(h, clean.PolarIceLatitude);
    h = HashFloatBits(h, clean.TargetOceanFraction);
    h = Hashing::HashCombine(h, clean.Revision);
    return h == 0u ? 1u : h;
}

ProcgenWorldCpuMesh BuildProcgenWorld(const Components::ProcgenWorld& comp)
{
    Components::ProcgenWorld clean = comp;
    SanitizeWorldComponent(clean);

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = (clean.Mode == static_cast<uint8_t>(WorldSpawnKind::SphericalPlanet))
                     ? "ProcgenWorldPlanet"
                     : "ProcgenWorldTerrain";

    if (clean.Mode == static_cast<uint8_t>(WorldSpawnKind::SphericalPlanet))
        BuildPlanetMesh(*mesh, clean);
    else
        BuildTerrainMesh(*mesh, clean);

    const Mathematics::BoundingBox bounds =
        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    mesh->MinBounds[0] = bounds.center.x - bounds.halfExtents.x;
    mesh->MinBounds[1] = bounds.center.y - bounds.halfExtents.y;
    mesh->MinBounds[2] = bounds.center.z - bounds.halfExtents.z;
    mesh->MaxBounds[0] = bounds.center.x + bounds.halfExtents.x;
    mesh->MaxBounds[1] = bounds.center.y + bounds.halfExtents.y;
    mesh->MaxBounds[2] = bounds.center.z + bounds.halfExtents.z;

    ProcgenWorldCpuMesh out{};
    out.CpuMesh = std::move(mesh);
    out.LocalBounds = bounds;
    out.Revision = HashProcgenWorld(clean);
    out.BaseColor = (clean.Mode == static_cast<uint8_t>(WorldSpawnKind::SphericalPlanet))
                        ? Mathematics::Vector4(0.30f, 0.49f, 0.64f, 1.0f) // Oceanic PBR tint
                        : Mathematics::Vector4(0.42f, 0.56f, 0.44f, 1.0f); // Earthy PBR tint
    out.Roughness = 0.86f;
    out.Metallic = 0.0f;
    return out;
}

} // namespace GameEngine::ProcgenWorlds
