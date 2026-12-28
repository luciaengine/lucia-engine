#include "ProcgenDungeonMeshBuilder.h"

#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "ProcgenDungeonsSceneBuilder.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cstring>

namespace GameEngine::ProcgenDungeons
{
namespace
{

uint64_t HashFloatBits(uint64_t h, float v)
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

void AppendQuad(Mesh& mesh,
                const float p0[3], const float p1[3], const float p2[3], const float p3[3],
                const float n[3], const float t[3],
                float uScale, float vScale)
{
    const uint32_t base = static_cast<uint32_t>(mesh.Vertices.size());

    auto push = [&](const float p[3], float u, float v) {
        Vertex vert{};
        vert.Position[0] = p[0];
        vert.Position[1] = p[1];
        vert.Position[2] = p[2];
        vert.Normal[0] = n[0];
        vert.Normal[1] = n[1];
        vert.Normal[2] = n[2];
        vert.TexCoords[0] = u;
        vert.TexCoords[1] = v;
        vert.Tangent[0] = t[0];
        vert.Tangent[1] = t[1];
        vert.Tangent[2] = t[2];
        vert.Tangent[3] = 1.0f;
        mesh.Vertices.push_back(vert);
    };

    push(p0, 0.0f, 0.0f);
    push(p1, uScale, 0.0f);
    push(p2, uScale, vScale);
    push(p3, 0.0f, vScale);

    // CCW outward winding
    mesh.Indices.push_back(base + 0u);
    mesh.Indices.push_back(base + 1u);
    mesh.Indices.push_back(base + 2u);
    mesh.Indices.push_back(base + 0u);
    mesh.Indices.push_back(base + 2u);
    mesh.Indices.push_back(base + 3u);
}

void AppendBox(Mesh& mesh, float cx, float cy, float cz, float hx, float hy, float hz, float uvPerMeter)
{
    const float x0 = cx - hx, x1 = cx + hx;
    const float y0 = cy - hy, y1 = cy + hy;
    const float z0 = cz - hz, z1 = cz + hz;
    const float sx = (x1 - x0) * uvPerMeter;
    const float sy = (y1 - y0) * uvPerMeter;
    const float sz = (z1 - z0) * uvPerMeter;

    const float v000[3] = {x0, y0, z0};
    const float v100[3] = {x1, y0, z0};
    const float v110[3] = {x1, y1, z0};
    const float v010[3] = {x0, y1, z0};
    const float v001[3] = {x0, y0, z1};
    const float v101[3] = {x1, y0, z1};
    const float v111[3] = {x1, y1, z1};
    const float v011[3] = {x0, y1, z1};

    // +Y top
    {
        const float n[3] = {0.0f, 1.0f, 0.0f};
        const float t[3] = {1.0f, 0.0f, 0.0f};
        AppendQuad(mesh, v011, v111, v110, v010, n, t, sx, sz);
    }
    // -Y bottom
    {
        const float n[3] = {0.0f, -1.0f, 0.0f};
        const float t[3] = {1.0f, 0.0f, 0.0f};
        AppendQuad(mesh, v000, v100, v101, v001, n, t, sx, sz);
    }
    // +Z front
    {
        const float n[3] = {0.0f, 0.0f, 1.0f};
        const float t[3] = {1.0f, 0.0f, 0.0f};
        AppendQuad(mesh, v001, v101, v111, v011, n, t, sx, sy);
    }
    // -Z back
    {
        const float n[3] = {0.0f, 0.0f, -1.0f};
        const float t[3] = {-1.0f, 0.0f, 0.0f};
        AppendQuad(mesh, v100, v000, v010, v110, n, t, sx, sy);
    }
    // +X right
    {
        const float n[3] = {1.0f, 0.0f, 0.0f};
        const float t[3] = {0.0f, 0.0f, -1.0f};
        AppendQuad(mesh, v101, v100, v110, v111, n, t, sz, sy);
    }
    // -X left
    {
        const float n[3] = {-1.0f, 0.0f, 0.0f};
        const float t[3] = {0.0f, 0.0f, 1.0f};
        AppendQuad(mesh, v000, v001, v011, v010, n, t, sz, sy);
    }
}

bool HasWalkableNeighbor(const Grid2D<DungeonCell>& grid, int x, int y)
{
    static constexpr int kDx[4] = {-1, 1, 0, 0};
    static constexpr int kDy[4] = {0, 0, -1, 1};
    for (int i = 0; i < 4; ++i)
    {
        const int nx = x + kDx[i];
        const int ny = y + kDy[i];
        if (grid.InBounds(nx, ny) && IsWalkableDungeonCell(grid.At(nx, ny)))
            return true;
    }
    return false;
}

} // namespace

uint64_t HashProcgenDungeon(const Components::ProcgenDungeon& comp)
{
    Components::ProcgenDungeon clean = comp;
    SanitizeDungeonComponent(clean);

    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, clean.Mode);
    h = Hashing::HashCombine(h, clean.MarkDoors ? 1ull : 0ull);
    h = Hashing::HashCombine(h, clean.CastsShadows ? 1ull : 0ull);
    h = Hashing::HashCombine(h, static_cast<uint64_t>(static_cast<uint32_t>(clean.Seed)));
    h = Hashing::HashCombine(h, static_cast<uint64_t>(clean.MapWidth));
    h = Hashing::HashCombine(h, static_cast<uint64_t>(clean.MapHeight));
    h = Hashing::HashCombine(h, static_cast<uint64_t>(clean.TargetRooms));
    h = HashFloatBits(h, clean.LoopEdgeRatio);
    h = HashFloatBits(h, clean.CavernFill);
    h = Hashing::HashCombine(h, static_cast<uint64_t>(clean.CavernIterations));
    h = HashFloatBits(h, clean.TileSize);
    h = HashFloatBits(h, clean.WallHeight);
    h = HashFloatBits(h, clean.FloorThickness);
    h = Hashing::HashCombine(h, clean.Revision);
    return h == 0u ? 1u : h;
}

ProcgenDungeonCpuMesh BuildProcgenDungeon(const Components::ProcgenDungeon& comp)
{
    Components::ProcgenDungeon clean = comp;
    SanitizeDungeonComponent(clean);

    const ProcgenDungeonsSettings settings = ToDungeonSettings(clean);
    const DungeonResult dungeon = GenerateDungeon(BuildDungeonConfig(settings));

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "ProcgenDungeon";

    const int w = dungeon.Grid.GetWidth();
    const int h = dungeon.Grid.GetHeight();
    const float tile = clean.TileSize;
    const float halfTile = tile * 0.5f;
    const float wallH = clean.WallHeight;
    const float floorT = clean.FloorThickness;
    const float halfFloorT = floorT * 0.5f;
    const float offsetX = static_cast<float>(w) * 0.5f * tile;
    const float offsetZ = static_cast<float>(h) * 0.5f * tile;
    constexpr float kUvPerMeter = 0.25f;

    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            const DungeonCell cell = dungeon.Grid.At(x, y);
            const float cx = (static_cast<float>(x) + 0.5f) * tile - offsetX;
            const float cz = (static_cast<float>(y) + 0.5f) * tile - offsetZ;

            if (IsWalkableDungeonCell(cell))
            {
                // Solid floor slab with top face at Y = 0
                AppendBox(*mesh, cx, -halfFloorT, cz, halfTile, halfFloorT, halfTile, kUvPerMeter);

                // Architectural threshold lintel over door cells
                if (cell == DungeonCell::Door)
                {
                    const float lintelH = std::max(0.35f, wallH * 0.22f);
                    AppendBox(*mesh, cx, wallH - lintelH * 0.5f, cz, halfTile, lintelH * 0.5f, halfTile * 0.4f, kUvPerMeter);
                }
                // Low stone plinth marker for Start/End rooms
                else if (cell == DungeonCell::Start || cell == DungeonCell::End)
                {
                    AppendBox(*mesh, cx, 0.15f, cz, halfTile * 0.45f, 0.15f, halfTile * 0.45f, kUvPerMeter);
                }
            }
            else if (HasWalkableNeighbor(dungeon.Grid, x, y))
            {
                // Boundary wall prism standing flush on top of the floor plane
                AppendBox(*mesh, cx, wallH * 0.5f, cz, halfTile, wallH * 0.5f, halfTile, kUvPerMeter);
            }
        }
    }

    // Fallback floor slab if generator produced an empty grid
    if (mesh->Vertices.empty())
    {
        AppendBox(*mesh, 0.0f, -halfFloorT, 0.0f, halfTile, halfFloorT, halfTile, kUvPerMeter);
    }

    const Mathematics::BoundingBox bounds =
        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    mesh->MinBounds[0] = bounds.center.x - bounds.halfExtents.x;
    mesh->MinBounds[1] = bounds.center.y - bounds.halfExtents.y;
    mesh->MinBounds[2] = bounds.center.z - bounds.halfExtents.z;
    mesh->MaxBounds[0] = bounds.center.x + bounds.halfExtents.x;
    mesh->MaxBounds[1] = bounds.center.y + bounds.halfExtents.y;
    mesh->MaxBounds[2] = bounds.center.z + bounds.halfExtents.z;

    ProcgenDungeonCpuMesh out{};
    out.CpuMesh = std::move(mesh);
    out.LocalBounds = bounds;
    out.Revision = HashProcgenDungeon(clean);
    out.BaseColor = Mathematics::Vector4(0.68f, 0.61f, 0.51f, 1.0f);
    out.Roughness = 0.82f;
    out.Metallic = 0.0f;
    return out;
}

} // namespace GameEngine::ProcgenDungeons
