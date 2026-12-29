#include "ProcgenCityMeshBuilder.h"

#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "ProcgenCitiesPipeline.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

namespace GameEngine::ProcgenCities
{
namespace
{

constexpr float kGroundClearance = 0.005f;

uint64_t HashFloatBits(uint64_t h, float v)
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

void AppendQuad(Mesh& mesh,
                const Mathematics::Vector3& p0,
                const Mathematics::Vector3& p1,
                const Mathematics::Vector3& p2,
                const Mathematics::Vector3& p3,
                const Mathematics::Vector3& normal,
                const Mathematics::Vector3& tangent,
                float uScale, float vScale)
{
    const uint32_t base = static_cast<uint32_t>(mesh.Vertices.size());
    auto push = [&](const Mathematics::Vector3& p, float u, float v) {
        Vertex vert{};
        vert.Position[0] = p.x;
        vert.Position[1] = p.y;
        vert.Position[2] = p.z;
        vert.Normal[0] = normal.x;
        vert.Normal[1] = normal.y;
        vert.Normal[2] = normal.z;
        vert.TexCoords[0] = u;
        vert.TexCoords[1] = v;
        vert.Tangent[0] = tangent.x;
        vert.Tangent[1] = tangent.y;
        vert.Tangent[2] = tangent.z;
        vert.Tangent[3] = 1.0f;
        mesh.Vertices.push_back(vert);
    };

    push(p0, 0.0f, 0.0f);
    push(p1, uScale, 0.0f);
    push(p2, uScale, vScale);
    push(p3, 0.0f, vScale);

    mesh.Indices.push_back(base + 0u);
    mesh.Indices.push_back(base + 1u);
    mesh.Indices.push_back(base + 2u);
    mesh.Indices.push_back(base + 0u);
    mesh.Indices.push_back(base + 2u);
    mesh.Indices.push_back(base + 3u);
}

void AppendRoadStrip(Mesh& mesh,
                     const RoadNode& a,
                     const RoadNode& b,
                     float halfWidth,
                     float thickness)
{
    const Mathematics::Vector2 delta = b.Position - a.Position;
    const float len = Length2(delta);
    if (len < 0.05f)
        return;

    const Mathematics::Vector2 dir(delta.x / len, delta.y / len);
    const Mathematics::Vector2 right(dir.y, -dir.x);
    const float rx = right.x * halfWidth;
    const float rz = right.y * halfWidth;

    const float ay0 = a.Elevation + kGroundClearance;
    const float ay1 = a.Elevation + kGroundClearance + thickness;
    const float by0 = b.Elevation + kGroundClearance;
    const float by1 = b.Elevation + kGroundClearance + thickness;

    const Mathematics::Vector3 aL0(a.Position.x - rx, ay0, a.Position.y - rz);
    const Mathematics::Vector3 aR0(a.Position.x + rx, ay0, a.Position.y + rz);
    const Mathematics::Vector3 aL1(a.Position.x - rx, ay1, a.Position.y - rz);
    const Mathematics::Vector3 aR1(a.Position.x + rx, ay1, a.Position.y + rz);

    const Mathematics::Vector3 bL0(b.Position.x - rx, by0, b.Position.y - rz);
    const Mathematics::Vector3 bR0(b.Position.x + rx, by0, b.Position.y + rz);
    const Mathematics::Vector3 bL1(b.Position.x - rx, by1, b.Position.y - rz);
    const Mathematics::Vector3 bR1(b.Position.x + rx, by1, b.Position.y + rz);

    const Mathematics::Vector3 dir3(dir.x, 0.0f, dir.y);
    const Mathematics::Vector3 right3(right.x, 0.0f, right.y);
    const Mathematics::Vector3 up(0.0f, 1.0f, 0.0f);
    const float uLen = len * 0.1f;
    const float vW = halfWidth * 0.2f;

    // Top deck
    AppendQuad(mesh, aL1, bL1, bR1, aR1, up, dir3, uLen, vW);
    // Right curb side
    AppendQuad(mesh, aR0, bR0, bR1, aR1, right3, dir3, uLen, thickness);
    // Left curb side
    AppendQuad(mesh, bL0, aL0, aL1, bL1, Mathematics::Vector3(-right3.x, 0.0f, -right3.z),
               Mathematics::Vector3(-dir3.x, 0.0f, -dir3.z), uLen, thickness);
}

void AppendBuildingMesh(Mesh& out, const GeneratedBuilding& building)
{
    const BuildingMesh& src = building.Mesh;
    if (!src.IsValid())
        return;

    const uint32_t base = static_cast<uint32_t>(out.Vertices.size());
    out.Vertices.reserve(out.Vertices.size() + src.Positions.size());
    out.Indices.reserve(out.Indices.size() + src.Indices.size());

    for (std::size_t i = 0; i < src.Positions.size(); ++i)
    {
        const Mathematics::Vector3& p = src.Positions[i];
        Mathematics::Vector3 n = src.Normals[i];
        const float nLen = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        if (!std::isfinite(nLen) || nLen < 1e-4f)
            n = Mathematics::Vector3(0.0f, 1.0f, 0.0f);
        else
            n = Mathematics::Vector3(n.x / nLen, n.y / nLen, n.z / nLen);

        Vertex v{};
        v.Position[0] = p.x;
        v.Position[1] = p.y;
        v.Position[2] = p.z;
        v.Normal[0] = n.x;
        v.Normal[1] = n.y;
        v.Normal[2] = n.z;

        // Simple world-scale planar/triplanar UV projection
        if (std::fabs(n.y) > 0.7f)
        {
            v.TexCoords[0] = p.x * 0.1f;
            v.TexCoords[1] = p.z * 0.1f;
            v.Tangent[0] = 1.0f;
            v.Tangent[1] = 0.0f;
            v.Tangent[2] = 0.0f;
        }
        else if (std::fabs(n.x) > std::fabs(n.z))
        {
            v.TexCoords[0] = p.z * 0.15f;
            v.TexCoords[1] = p.y * 0.15f;
            v.Tangent[0] = 0.0f;
            v.Tangent[1] = 0.0f;
            v.Tangent[2] = 1.0f;
        }
        else
        {
            v.TexCoords[0] = p.x * 0.15f;
            v.TexCoords[1] = p.y * 0.15f;
            v.Tangent[0] = 1.0f;
            v.Tangent[1] = 0.0f;
            v.Tangent[2] = 0.0f;
        }
        v.Tangent[3] = 1.0f;
        out.Vertices.push_back(v);
    }

    const std::size_t vertCount = src.Positions.size();
    for (std::size_t t = 0; t + 2 < src.Indices.size(); t += 3)
    {
        const uint32_t i0 = src.Indices[t];
        const uint32_t i1 = src.Indices[t + 1];
        const uint32_t i2 = src.Indices[t + 2];
        if (i0 < vertCount && i1 < vertCount && i2 < vertCount)
        {
            out.Indices.push_back(base + i0);
            out.Indices.push_back(base + i1);
            out.Indices.push_back(base + i2);
        }
    }
}

void AppendFallbackBlock(Mesh& mesh, float halfW, float height, float halfD)
{
    const Mathematics::Vector3 v000(-halfW, 0.0f, -halfD);
    const Mathematics::Vector3 v100(halfW, 0.0f, -halfD);
    const Mathematics::Vector3 v110(halfW, height, -halfD);
    const Mathematics::Vector3 v010(-halfW, height, -halfD);
    const Mathematics::Vector3 v001(-halfW, 0.0f, halfD);
    const Mathematics::Vector3 v101(halfW, 0.0f, halfD);
    const Mathematics::Vector3 v111(halfW, height, halfD);
    const Mathematics::Vector3 v011(-halfW, height, halfD);

    AppendQuad(mesh, v011, v111, v110, v010, {0, 1, 0}, {1, 0, 0}, 1.0f, 1.0f);
    AppendQuad(mesh, v001, v101, v111, v011, {0, 0, 1}, {1, 0, 0}, 1.0f, 1.0f);
    AppendQuad(mesh, v100, v000, v010, v110, {0, 0, -1}, {-1, 0, 0}, 1.0f, 1.0f);
    AppendQuad(mesh, v101, v100, v110, v111, {1, 0, 0}, {0, 0, -1}, 1.0f, 1.0f);
    AppendQuad(mesh, v000, v001, v011, v010, {-1, 0, 0}, {0, 0, 1}, 1.0f, 1.0f);
}

void AppendTri(Mesh& mesh,
               const Mathematics::Vector3& p0,
               const Mathematics::Vector3& p1,
               const Mathematics::Vector3& p2)
{
    const Mathematics::Vector3 e1 = p1 - p0;
    const Mathematics::Vector3 e2 = p2 - p0;
    Mathematics::Vector3 n = Mathematics::Vector3::Cross(e1, e2);
    const float len = n.Length();
    if (!std::isfinite(len) || len < 1e-5f)
        return;
    n = n / len;
    const Mathematics::Vector3 t = (e1.Length() > 1e-5f) ? (e1 / e1.Length()) : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    const uint32_t base = static_cast<uint32_t>(mesh.Vertices.size());
    auto push = [&](const Mathematics::Vector3& p, float u, float v) {
        Vertex vert{};
        vert.Position[0] = p.x;
        vert.Position[1] = p.y;
        vert.Position[2] = p.z;
        vert.Normal[0] = n.x;
        vert.Normal[1] = n.y;
        vert.Normal[2] = n.z;
        vert.TexCoords[0] = u;
        vert.TexCoords[1] = v;
        vert.Tangent[0] = t.x;
        vert.Tangent[1] = t.y;
        vert.Tangent[2] = t.z;
        vert.Tangent[3] = 1.0f;
        mesh.Vertices.push_back(vert);
    };
    push(p0, 0.0f, 0.0f);
    push(p1, 1.0f, 0.0f);
    push(p2, 0.5f, 1.0f);
    mesh.Indices.push_back(base + 0u);
    mesh.Indices.push_back(base + 1u);
    mesh.Indices.push_back(base + 2u);
}

void AppendRingSection(Mesh& mesh,
                       const Mathematics::Vector2& center,
                       float bottomY,
                       float topY,
                       float lowerR,
                       float upperR,
                       int sides = 6)
{
    const float step = 2.0f * std::numbers::pi_v<float> / static_cast<float>(sides);
    auto ringPt = [&](int i, float y, float r) {
        const float a = static_cast<float>(i % sides) * step;
        return Mathematics::Vector3(center.x + r * std::cos(a), y, center.y + r * std::sin(a));
    };
    for (int i = 0; i < sides; ++i)
    {
        const Mathematics::Vector3 p0 = ringPt(i, bottomY, lowerR);
        const Mathematics::Vector3 p1 = ringPt(i, topY, upperR);
        const Mathematics::Vector3 p2 = ringPt(i + 1, topY, upperR);
        const Mathematics::Vector3 p3 = ringPt(i + 1, bottomY, lowerR);
        AppendTri(mesh, p0, p1, p2);
        AppendTri(mesh, p0, p2, p3);
    }
}

void AppendParkTree(Mesh& mesh, const Mathematics::Vector2& center, float canopyRadius, float trunkHeight)
{
    // Trunk
    AppendRingSection(mesh, center, 0.0f, trunkHeight + 0.35f, 0.22f, 0.14f, 6);
    // Multi-tier canopy
    const float r = std::max(0.8f, canopyRadius);
    AppendRingSection(mesh, center, trunkHeight, trunkHeight + r * 0.45f, r * 0.15f, r, 6);
    AppendRingSection(mesh, center, trunkHeight + r * 0.45f, trunkHeight + r * 1.25f, r, r * 0.72f, 6);
    AppendRingSection(mesh, center, trunkHeight + r * 1.25f, trunkHeight + r * 1.65f, r * 0.72f, 0.02f, 6);
}

void AppendPitchedHouse(Mesh& mesh,
                        const Mathematics::Vector2& center,
                        float halfW,
                        float halfD,
                        float wallH,
                        float roofH)
{
    const Mathematics::Vector3 b00(center.x - halfW, 0.0f, center.y - halfD);
    const Mathematics::Vector3 b10(center.x + halfW, 0.0f, center.y - halfD);
    const Mathematics::Vector3 b11(center.x + halfW, 0.0f, center.y + halfD);
    const Mathematics::Vector3 b01(center.x - halfW, 0.0f, center.y + halfD);

    const Mathematics::Vector3 t00(center.x - halfW, wallH, center.y - halfD);
    const Mathematics::Vector3 t10(center.x + halfW, wallH, center.y - halfD);
    const Mathematics::Vector3 t11(center.x + halfW, wallH, center.y + halfD);
    const Mathematics::Vector3 t01(center.x - halfW, wallH, center.y + halfD);

    const Mathematics::Vector3 r0(center.x - halfW, wallH + roofH, center.y);
    const Mathematics::Vector3 r1(center.x + halfW, wallH + roofH, center.y);

    // Walls
    AppendQuad(mesh, b01, b11, t11, t01, {0, 0, 1}, {1, 0, 0}, 1.0f, 1.0f);
    AppendQuad(mesh, b10, b00, t00, t10, {0, 0, -1}, {-1, 0, 0}, 1.0f, 1.0f);
    AppendQuad(mesh, b11, b10, t10, t11, {1, 0, 0}, {0, 0, -1}, 1.0f, 1.0f);
    AppendQuad(mesh, b00, b01, t01, t00, {-1, 0, 0}, {0, 0, 1}, 1.0f, 1.0f);

    // Gable triangles
    AppendTri(mesh, t11, t10, r1);
    AppendTri(mesh, t00, t01, r0);

    // Sloped pitched roof planes
    AppendTri(mesh, t01, t11, r1);
    AppendTri(mesh, t01, r1, r0);
    AppendTri(mesh, t10, t00, r0);
    AppendTri(mesh, t10, r0, r1);
}

void AppendFlatResidentialPitchedRoof(Mesh& mesh, const GeneratedBuilding& building)
{
    if (building.Zone != ZoneType::Residential || building.Roof != RoofType::Flat || building.Floors.empty())
        return;
    const OrientedBox2D& top = building.Floors.back().Footprint;
    const float topY = building.TotalHeight;
    const float overhang = 0.25f;
    const float hw = top.HalfWidth + overhang;
    const float hd = top.HalfDepth + overhang;
    const float ridgeH = std::clamp(std::min(hw, hd) * 0.45f, 1.0f, 3.2f);
    const Mathematics::Vector2 u = top.AxisU;
    const Mathematics::Vector2 v = top.AxisV;
    auto pt = [&](float su, float sv, float y) {
        const Mathematics::Vector2 p = top.Center + u * su + v * sv;
        return Mathematics::Vector3(p.x, y, p.y);
    };
    const Mathematics::Vector3 c00 = pt(-hw, -hd, topY);
    const Mathematics::Vector3 c10 = pt(hw, -hd, topY);
    const Mathematics::Vector3 c11 = pt(hw, hd, topY);
    const Mathematics::Vector3 c01 = pt(-hw, hd, topY);
    const Mathematics::Vector3 r0 = pt(-hw, 0.0f, topY + ridgeH);
    const Mathematics::Vector3 r1 = pt(hw, 0.0f, topY + ridgeH);

    AppendTri(mesh, c01, c11, r1);
    AppendTri(mesh, c01, r1, r0);
    AppendTri(mesh, c10, c00, r0);
    AppendTri(mesh, c10, r0, r1);
    AppendTri(mesh, c11, c10, r1);
    AppendTri(mesh, c00, c01, r0);
}

float EstimateParkSize(const CityBlock& block)
{
    if (block.InsetBoundary.empty() || !PointInPolygon(block.InsetBoundary, block.Centroid))
        return 0.0f;
    float clearance = std::numeric_limits<float>::max();
    Mathematics::Vector2 start = block.InsetBoundary.back();
    for (const Mathematics::Vector2& end : block.InsetBoundary)
    {
        const Mathematics::Vector2 edge = end - start;
        const float lenSq = Dot2(edge, edge);
        const float t = lenSq > 0.0f ? std::clamp(Dot2(block.Centroid - start, edge) / lenSq, 0.0f, 1.0f) : 0.0f;
        clearance = std::min(clearance, Length2(block.Centroid - (start + edge * t)));
        start = end;
    }
    return clearance * 1.4f;
}

} // namespace

uint64_t HashProcgenCity(const Components::ProcgenCity& comp)
{
    Components::ProcgenCity clean = comp;
    SanitizeCityComponent(clean);

    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, clean.Seed);
    h = Hashing::HashCombine(h, clean.Plan);
    h = Hashing::HashCombine(h, clean.Surface);
    h = Hashing::HashCombine(h, clean.Circuit);
    h = Hashing::HashCombine(h, clean.RaceCircuit ? 1ull : 0ull);
    h = HashFloatBits(h, clean.WorldRadius);
    h = HashFloatBits(h, clean.GridAngleDegrees);
    h = HashFloatBits(h, clean.StreetBend);
    h = HashFloatBits(h, clean.RadialBlend);
    h = HashFloatBits(h, clean.HighwaySpacing);
    h = HashFloatBits(h, clean.LocalSpacing);
    h = HashFloatBits(h, clean.HighwayHalfWidth);
    h = HashFloatBits(h, clean.LocalHalfWidth);
    h = HashFloatBits(h, clean.RoadThickness);
    h = HashFloatBits(h, clean.FloorHeight);
    h = Hashing::HashCombine(h, static_cast<uint64_t>(clean.CommercialMinFloors));
    h = Hashing::HashCombine(h, static_cast<uint64_t>(clean.CommercialMaxFloors));
    h = Hashing::HashCombine(h, static_cast<uint64_t>(clean.ResidentialMinFloors));
    h = Hashing::HashCombine(h, static_cast<uint64_t>(clean.ResidentialMaxFloors));
    h = Hashing::HashCombine(h, static_cast<uint64_t>(clean.MaxBuildings));
    h = Hashing::HashCombine(h, clean.CastsShadows ? 1ull : 0ull);
    h = Hashing::HashCombine(h, clean.Revision);
    return h == 0u ? 1u : h;
}

ProcgenCityCpuMesh BuildProcgenCity(const Components::ProcgenCity& comp)
{
    Components::ProcgenCity clean = comp;
    SanitizeCityComponent(clean);

    const CitySettings settings = ToCitySettings(clean);
    const CityGenerationResult city = GenerateCityPipeline(settings);

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "ProcgenCity";

    // Road network strips
    for (const RoadSegment& seg : city.Roads.Segments)
    {
        if (seg.StartNode >= city.Roads.Nodes.size() || seg.EndNode >= city.Roads.Nodes.size())
            continue;
        const float halfW = (seg.Tier == RoadTier::Highway)
                                ? clean.HighwayHalfWidth
                                : clean.LocalHalfWidth;
        AppendRoadStrip(*mesh,
                        city.Roads.Nodes[seg.StartNode],
                        city.Roads.Nodes[seg.EndNode],
                        halfW,
                        clean.RoadThickness);
    }

    // Extruded building lots/blocks with pitched roofs for residential structures
    const std::size_t buildingLimit =
        std::min(city.Buildings.size(), static_cast<std::size_t>(std::max(1, clean.MaxBuildings)));
    for (std::size_t i = 0; i < buildingLimit; ++i)
    {
        AppendBuildingMesh(*mesh, city.Buildings[i]);
        AppendFlatResidentialPitchedRoof(*mesh, city.Buildings[i]);
    }

    // Park trees/canopies and small pitched-roof park pavilions
    for (const CityBlock& block : city.BlocksAndLots.Blocks)
    {
        if (block.Zone != ZoneType::Park)
            continue;
        const float size = EstimateParkSize(block);
        if (size < 4.0f)
            continue;
        DeterministicRng rng(clean.Seed ^ (block.Id * 2654435761u));
        for (float sx : {-0.26f, 0.26f})
        {
            for (float sz : {-0.26f, 0.26f})
            {
                const Mathematics::Vector2 base = block.Centroid + Mathematics::Vector2(sx, sz) * size;
                const float radius = std::clamp(size * 0.16f, 0.9f, 2.4f) * rng.Range(0.75f, 1.05f);
                const float trunkH = rng.Range(1.8f, 3.0f);
                AppendParkTree(*mesh, base, radius, trunkH);
            }
        }
        if (size >= 10.0f)
            AppendPitchedHouse(*mesh, block.Centroid, 1.8f, 1.5f, 2.6f, 1.4f);
    }

    // Fallback city block if pipeline produced nothing
    if (mesh->Vertices.empty())
        AppendFallbackBlock(*mesh, 8.0f, 12.0f, 8.0f);

    // Offset every vertex slightly above y=0 to avoid clipping/z-fighting with the scene ground plane.
    for (auto& v : mesh->Vertices)
        v.Position[1] += kGroundClearance;

    const Mathematics::BoundingBox bounds =
        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    mesh->MinBounds[0] = bounds.center.x - bounds.halfExtents.x;
    mesh->MinBounds[1] = bounds.center.y - bounds.halfExtents.y;
    mesh->MinBounds[2] = bounds.center.z - bounds.halfExtents.z;
    mesh->MaxBounds[0] = bounds.center.x + bounds.halfExtents.x;
    mesh->MaxBounds[1] = bounds.center.y + bounds.halfExtents.y;
    mesh->MaxBounds[2] = bounds.center.z + bounds.halfExtents.z;

    ProcgenCityCpuMesh out{};
    out.CpuMesh = std::move(mesh);
    out.LocalBounds = bounds;
    out.Revision = HashProcgenCity(clean);
    out.BaseColor = Mathematics::Vector4(0.54f, 0.56f, 0.59f, 1.0f);
    out.Roughness = 0.78f;
    out.Metallic = 0.05f;
    return out;
}

} // namespace GameEngine::ProcgenCities
