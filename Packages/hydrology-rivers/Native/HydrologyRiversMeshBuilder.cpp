#include "HydrologyRiversMeshBuilder.h"

#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace GameEngine::HydrologyRivers
{
namespace
{

constexpr std::uint32_t kPreviewGridSize = 48u;
constexpr float kPreviewCellSize = 10.0f;
constexpr float kHorizontalScale = 0.1f;
constexpr float kVerticalScale = 0.12f;

std::uint64_t HashFloatBits(std::uint64_t seed, float value) noexcept
{
    const float safe = std::isfinite(value) ? value : 0.0f;
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &safe, sizeof(bits));
    return Hashing::HashCombine(seed, bits);
}

void FinalizeMesh(Mesh& mesh, HydrologyRiversMeshOutput& out)
{
    Engine::Renderer::ProceduralMeshInstanceService::RecomputeSmoothNormals(mesh);

    for (Vertex& v : mesh.Vertices)
    {
        const Mathematics::Vector3 n(v.Normal[0], v.Normal[1], v.Normal[2]);
        const Mathematics::Vector3 refForward = (std::fabs(n.z) < 0.9f)
            ? Mathematics::Vector3(0.0f, 0.0f, 1.0f)
            : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
        const Mathematics::Vector3 tangent =
            Mathematics::Vector3::Cross(refForward, n).NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
        v.Tangent[0] = tangent.x;
        v.Tangent[1] = tangent.y;
        v.Tangent[2] = tangent.z;
        v.Tangent[3] = 1.0f;
    }

    out.LocalBounds = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(mesh);
    mesh.MinBounds[0] = out.LocalBounds.center.x - out.LocalBounds.halfExtents.x;
    mesh.MinBounds[1] = out.LocalBounds.center.y - out.LocalBounds.halfExtents.y;
    mesh.MinBounds[2] = out.LocalBounds.center.z - out.LocalBounds.halfExtents.z;
    mesh.MaxBounds[0] = out.LocalBounds.center.x + out.LocalBounds.halfExtents.x;
    mesh.MaxBounds[1] = out.LocalBounds.center.y + out.LocalBounds.halfExtents.y;
    mesh.MaxBounds[2] = out.LocalBounds.center.z + out.LocalBounds.halfExtents.z;
}

void EmitQuadUp(Mesh& mesh, std::uint32_t a0, std::uint32_t b0, std::uint32_t b1, std::uint32_t a1)
{
    mesh.Indices.push_back(a0);
    mesh.Indices.push_back(b0);
    mesh.Indices.push_back(b1);
    mesh.Indices.push_back(a0);
    mesh.Indices.push_back(b1);
    mesh.Indices.push_back(a1);
}

void AppendBasinFallbackSurface(Mesh& mesh,
                                const Heightfield& carved,
                                float centerX,
                                float centerZ,
                                float minElev)
{
    if (!carved.IsValid() || carved.Width < 2u || carved.Height < 2u)
        return;

    const std::uint32_t w = carved.Width;
    const std::uint32_t h = carved.Height;
    const std::uint32_t baseVertex = static_cast<std::uint32_t>(mesh.Vertices.size());
    mesh.Vertices.reserve(mesh.Vertices.size() + static_cast<std::size_t>(w) * h);

    for (std::uint32_t y = 0u; y < h; ++y)
    {
        const float v = static_cast<float>(y) / static_cast<float>(h - 1u);
        for (std::uint32_t x = 0u; x < w; ++x)
        {
            const float u = static_cast<float>(x) / static_cast<float>(w - 1u);
            const float wx = (static_cast<float>(x) + 0.5f) * carved.CellSize;
            const float wz = (static_cast<float>(y) + 0.5f) * carved.CellSize;
            const float wy = carved.At(x, y);

            Vertex vert{};
            vert.Position[0] = (wx - centerX) * kHorizontalScale;
            vert.Position[1] = (wy - minElev) * kVerticalScale;
            vert.Position[2] = (wz - centerZ) * kHorizontalScale;
            vert.TexCoords[0] = u;
            vert.TexCoords[1] = v;
            mesh.Vertices.push_back(vert);
        }
    }

    for (std::uint32_t y = 0u; y + 1u < h; ++y)
    {
        for (std::uint32_t x = 0u; x + 1u < w; ++x)
        {
            const std::uint32_t v00 = baseVertex + y * w + x;
            const std::uint32_t v10 = baseVertex + y * w + (x + 1u);
            const std::uint32_t v01 = baseVertex + (y + 1u) * w + x;
            const std::uint32_t v11 = baseVertex + (y + 1u) * w + (x + 1u);
            mesh.Indices.push_back(v00);
            mesh.Indices.push_back(v01);
            mesh.Indices.push_back(v11);
            mesh.Indices.push_back(v00);
            mesh.Indices.push_back(v11);
            mesh.Indices.push_back(v10);
        }
    }
}

void AppendRiverRibbon(Mesh& mesh,
                       const RiverPolyline& river,
                       const Heightfield& carved,
                       const RiverParams& riverParams,
                       float centerX,
                       float centerZ,
                       float minElev)
{
    const std::size_t count = river.Vertices.size();
    if (count < 2u)
        return;

    const std::uint32_t baseVertex = static_cast<std::uint32_t>(mesh.Vertices.size());
    float cumulativeLength = 0.0f;
    Mathematics::Vector2 prevRight(1.0f, 0.0f);

    // 4-vertex channel cross-section per polyline vertex:
    //   0 = left bank crest, 1 = left water edge, 2 = right water edge, 3 = right bank crest.
    for (std::size_t i = 0u; i < count; ++i)
    {
        const RiverVertex& rv = river.Vertices[i];
        if (i > 0u)
            cumulativeLength += (rv.Position - river.Vertices[i - 1u].Position).Length();

        Mathematics::Vector2 forward(0.0f, 1.0f);
        if (i == 0u)
            forward = river.Vertices[1u].Position - river.Vertices[0u].Position;
        else if (i + 1u == count)
            forward = river.Vertices[i].Position - river.Vertices[i - 1u].Position;
        else
            forward = river.Vertices[i + 1u].Position - river.Vertices[i - 1u].Position;

        const float fLen = forward.Length();
        if (fLen > 1e-5f)
            forward = forward * (1.0f / fLen);
        else
            forward = Mathematics::Vector2(0.0f, 1.0f);

        // In right-handed XZ (X right, Z down-map, +Y up), right = (-fz, fx) gives right x forward = +Y.
        Mathematics::Vector2 right(-forward.y, forward.x);
        if (i > 0u && Mathematics::Vector2::Dot(right, prevRight) < 0.0f)
            right = right * -1.0f;
        prevRight = right;

        const float waterHalfW = std::max(2.0f, 0.65f * rv.Width);
        const float bankHalfW = waterHalfW + std::max(3.5f, waterHalfW * 0.85f);

        const Mathematics::Vector2 pLBank = rv.Position - right * bankHalfW;
        const Mathematics::Vector2 pLWater = rv.Position - right * waterHalfW;
        const Mathematics::Vector2 pRWater = rv.Position + right * waterHalfW;
        const Mathematics::Vector2 pRBank = rv.Position + right * bankHalfW;

        const float invCell = 1.0f / carved.CellSize;
        const float bedElev = carved.SampleBilinear(rv.Position.x * invCell - 0.5f,
                                                    rv.Position.y * invCell - 0.5f);
        const float waterElev = std::max(bedElev + 0.45f, rv.Elevation + 0.35f);

        const float leftTerrain = carved.SampleBilinear(pLBank.x * invCell - 0.5f,
                                                        pLBank.y * invCell - 0.5f);
        const float rightTerrain = carved.SampleBilinear(pRBank.x * invCell - 0.5f,
                                                         pRBank.y * invCell - 0.5f);
        const float bankLift = std::max(0.8f, riverParams.CarveDepth * 0.35f);
        const float leftBankElev = std::max(leftTerrain, waterElev + bankLift);
        const float rightBankElev = std::max(rightTerrain, waterElev + bankLift);

        const float flowV = cumulativeLength * 0.04f;
        const Mathematics::Vector2 pts[4] = {pLBank, pLWater, pRWater, pRBank};
        const float elevs[4] = {leftBankElev, waterElev, waterElev, rightBankElev};
        const float us[4] = {0.0f, 0.25f, 0.75f, 1.0f};

        for (int c = 0; c < 4; ++c)
        {
            Vertex v{};
            v.Position[0] = (pts[c].x - centerX) * kHorizontalScale;
            v.Position[1] = (elevs[c] - minElev) * kVerticalScale;
            v.Position[2] = (pts[c].y - centerZ) * kHorizontalScale;
            v.TexCoords[0] = us[c];
            v.TexCoords[1] = flowV;
            mesh.Vertices.push_back(v);
        }
    }

    for (std::size_t i = 0u; i + 1u < count; ++i)
    {
        const std::uint32_t row0 = baseVertex + static_cast<std::uint32_t>(i) * 4u;
        const std::uint32_t row1 = baseVertex + static_cast<std::uint32_t>(i + 1u) * 4u;
        EmitQuadUp(mesh, row0 + 0u, row0 + 1u, row1 + 1u, row1 + 0u);
        EmitQuadUp(mesh, row0 + 1u, row0 + 2u, row1 + 2u, row1 + 1u);
        EmitQuadUp(mesh, row0 + 2u, row0 + 3u, row1 + 3u, row1 + 2u);
    }
}

} // namespace

std::uint64_t HashHydrologyRiversMesh(const Components::HydrologyRiver& comp)
{
    Components::HydrologyRiver clean = comp;
    clean.Sanitize();

    std::uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, static_cast<std::uint64_t>(clean.Preset));
    h = Hashing::HashCombine(h, static_cast<std::uint64_t>(clean.Profile));
    h = HashFloatBits(h, clean.AnnualRunoff);
    h = HashFloatBits(h, clean.AnnualEvaporation);
    h = HashFloatBits(h, clean.StreamThresholdArea);
    h = Hashing::HashCombine(h, clean.MeanderIterations);
    h = HashFloatBits(h, clean.CarveDepth);
    return h == 0u ? 1ull : h;
}

HydrologyRiversMeshOutput BuildHydrologyRiversMesh(const Components::HydrologyRiver& comp)
{
    Components::HydrologyRiver clean = comp;
    clean.Sanitize();

    HydrologyRiversMeshOutput out{};
    out.Hash = HashHydrologyRiversMesh(clean);
    out.BaseColor = Mathematics::Vector4(0.12f, 0.44f, 0.64f, 1.0f);
    out.Roughness = 0.12f;
    out.Metallic = 0.05f;
    out.DoubleSided = true;
    out.IsTreeOrFoliage = false;
    out.CpuMesh = std::make_shared<Mesh>();
    Mesh& mesh = *out.CpuMesh;
    mesh.Name = std::string("HydrologyRivers_") + BasinPresetLabel(clean.Preset);
    mesh.PrimitiveTopology = MeshPrimitiveTopology::Triangles;

    const Heightfield terrain = GenerateBasinPreset(clean.Preset, kPreviewGridSize, kPreviewGridSize, kPreviewCellSize);
    const HydrologyResult hydro = SolveHydrology(terrain, clean.BuildHydrologyParams());
    const RiverParams riverParams = clean.BuildRiverParams();
    RiverNetworkResult network = ExtractVectorRivers(hydro, riverParams);
    if (riverParams.MeanderIterations > 0u)
        MigrateRiverMeanders(network, riverParams);
    const Heightfield carved = CarveRiverValleys(terrain, network, riverParams);

    const float centerX = static_cast<float>(carved.Width) * carved.CellSize * 0.5f;
    const float centerZ = static_cast<float>(carved.Height) * carved.CellSize * 0.5f;

    float minElev = std::numeric_limits<float>::max();
    for (float e : carved.Elevations)
    {
        if (std::isfinite(e))
            minElev = std::min(minElev, e);
    }
    if (!std::isfinite(minElev))
        minElev = 0.0f;

    for (const RiverPolyline& river : network.Rivers)
    {
        AppendRiverRibbon(mesh, river, carved, riverParams, centerX, centerZ, minElev);
    }

    if (mesh.Vertices.empty() || mesh.Indices.empty())
    {
        AppendBasinFallbackSurface(mesh, carved, centerX, centerZ, minElev);
    }

    FinalizeMesh(mesh, out);
    return out;
}

} // namespace GameEngine::HydrologyRivers
