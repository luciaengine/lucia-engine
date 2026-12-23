#include "LevelDesign/SemanticWorldMap.h"

#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::LevelDesign
{
namespace
{

uint64 PackCoord2D(int32 x, int32 z)
{
    return (static_cast<uint64>(static_cast<uint32>(x)) << 32u) |
           static_cast<uint64>(static_cast<uint32>(z));
}

void UnpackCoord2D(uint64 key, int32& outX, int32& outZ)
{
    outX = static_cast<int32>(static_cast<uint32>(key >> 32u));
    outZ = static_cast<int32>(static_cast<uint32>(key & 0xFFFFFFFFull));
}

int32 FloorDiv(int32 value, int32 divisor)
{
    int32 q = value / divisor;
    const int32 r = value % divisor;
    if (r != 0 && ((r < 0) != (divisor < 0)))
        --q;
    return q;
}

float32 UnitFloatFromSeed(uint64 digest)
{
    constexpr double kInv = 1.0 / 16777216.0;
    return static_cast<float32>(static_cast<double>((digest >> 40u) & 0xFFFFFFull) * kInv);
}

uint64 CellSeed(uint32 worldSeed, int32 gx, int32 gz, uint32 salt)
{
    uint64 h = Hashing::Fnv1a64Value(Hashing::kFnv1a64OffsetBasis, worldSeed);
    h = Hashing::Fnv1a64Value(h, gx);
    h = Hashing::Fnv1a64Value(h, gz);
    return Hashing::Fnv1a64Value(h, salt);
}

const char* KindToString(SemanticCellKind kind)
{
    switch (kind)
    {
        case SemanticCellKind::Empty:    return "empty";
        case SemanticCellKind::Grass:    return "grass";
        case SemanticCellKind::Road:     return "road";
        case SemanticCellKind::Sidewalk: return "sidewalk";
        case SemanticCellKind::Building: return "building";
        case SemanticCellKind::Trees:    return "trees";
        case SemanticCellKind::Water:    return "water";
        case SemanticCellKind::Plaza:    return "plaza";
        case SemanticCellKind::Props:    return "props";
    }
    return "empty";
}

bool StringToKind(const std::string& name, SemanticCellKind& outKind)
{
    if (name == "empty") { outKind = SemanticCellKind::Empty; return true; }
    if (name == "grass") { outKind = SemanticCellKind::Grass; return true; }
    if (name == "road") { outKind = SemanticCellKind::Road; return true; }
    if (name == "sidewalk") { outKind = SemanticCellKind::Sidewalk; return true; }
    if (name == "building") { outKind = SemanticCellKind::Building; return true; }
    if (name == "trees") { outKind = SemanticCellKind::Trees; return true; }
    if (name == "water") { outKind = SemanticCellKind::Water; return true; }
    if (name == "plaza") { outKind = SemanticCellKind::Plaza; return true; }
    if (name == "props") { outKind = SemanticCellKind::Props; return true; }
    return false;
}

float32 GroundSurfaceY(const SemanticCell& cell, const SemanticWorldMapConfig& cfg)
{
    switch (cell.Kind)
    {
        case SemanticCellKind::Road:     return cell.ElevationMeters - cfg.RoadRecessMeters;
        case SemanticCellKind::Sidewalk: return cell.ElevationMeters + cfg.SidewalkCurbMeters;
        case SemanticCellKind::Water:    return cell.ElevationMeters - cfg.WaterDepthMeters;
        default:                         return cell.ElevationMeters;
    }
}

float32 BuildingRoofY(const SemanticCell& cell, const SemanticWorldMapConfig& cfg)
{
    const uint32 stories = std::max<uint32>(1u, cell.Stories);
    return cell.ElevationMeters + static_cast<float32>(stories) * cfg.StoryHeightMeters;
}

uint32 GroundMaterialSlot(SemanticCellKind kind)
{
    // Materials: 0=grass, 1=road, 2=sidewalk, 3=plaza, 4=water
    switch (kind)
    {
        case SemanticCellKind::Road:     return 1u;
        case SemanticCellKind::Sidewalk: return 2u;
        case SemanticCellKind::Plaza:    return 3u;
        case SemanticCellKind::Water:    return 4u;
        default:                         return 0u;
    }
}

void AddQuad(PolyMesh& mesh,
             const Mathematics::Vector3& p0,
             const Mathematics::Vector3& p1,
             const Mathematics::Vector3& p2,
             const Mathematics::Vector3& p3,
             uint32 materialSlot,
             const Mathematics::Vector2& uv0,
             const Mathematics::Vector2& uv1,
             const Mathematics::Vector2& uv2,
             const Mathematics::Vector2& uv3)
{
    const uint32 base = static_cast<uint32>(mesh.Positions.size());
    mesh.Positions.push_back(p0);
    mesh.Positions.push_back(p1);
    mesh.Positions.push_back(p2);
    mesh.Positions.push_back(p3);

    PolyFace face;
    face.FirstCorner = static_cast<uint32>(mesh.Corners.size());
    face.CornerCount = 4u;
    face.MaterialSlot = materialSlot;
    face.SmoothingGroup = 0u;
    face.Uv.Mode = UvMode::Manual;

    mesh.Corners.push_back(base + 0u);
    mesh.Corners.push_back(base + 1u);
    mesh.Corners.push_back(base + 2u);
    mesh.Corners.push_back(base + 3u);
    mesh.CornerUvs.push_back(uv0);
    mesh.CornerUvs.push_back(uv1);
    mesh.CornerUvs.push_back(uv2);
    mesh.CornerUvs.push_back(uv3);
    mesh.Faces.push_back(face);
}

void AddTri(PolyMesh& mesh,
            const Mathematics::Vector3& p0,
            const Mathematics::Vector3& p1,
            const Mathematics::Vector3& p2,
            uint32 materialSlot,
            const Mathematics::Vector2& uv0,
            const Mathematics::Vector2& uv1,
            const Mathematics::Vector2& uv2)
{
    const uint32 base = static_cast<uint32>(mesh.Positions.size());
    mesh.Positions.push_back(p0);
    mesh.Positions.push_back(p1);
    mesh.Positions.push_back(p2);

    PolyFace face;
    face.FirstCorner = static_cast<uint32>(mesh.Corners.size());
    face.CornerCount = 3u;
    face.MaterialSlot = materialSlot;
    face.SmoothingGroup = 0u;
    face.Uv.Mode = UvMode::Manual;

    mesh.Corners.push_back(base + 0u);
    mesh.Corners.push_back(base + 1u);
    mesh.Corners.push_back(base + 2u);
    mesh.CornerUvs.push_back(uv0);
    mesh.CornerUvs.push_back(uv1);
    mesh.CornerUvs.push_back(uv2);
    mesh.Faces.push_back(face);
}

void AddFacadeWindows(PolyMesh& mesh,
                      int32 dx,
                      int32 dz,
                      float32 minX,
                      float32 maxX,
                      float32 minZ,
                      float32 maxZ,
                      float32 baseY,
                      float32 wallBottom,
                      float32 roofY,
                      float32 cellSize,
                      float32 storyHeight,
                      uint32 mat)
{
    constexpr float32 kOffset = 0.025f;
    const float32 marginH = 0.26f * cellSize;
    const uint32 storyCount = static_cast<uint32>(std::max(0.0f, std::floor((roofY - baseY) / storyHeight + 1.0e-3f)));
    for (uint32 s = 0u; s < storyCount; ++s)
    {
        const float32 storyBase = baseY + static_cast<float32>(s) * storyHeight;
        if (storyBase < wallBottom - 1.0e-4f || storyBase + storyHeight > roofY + 1.0e-4f)
            continue;
        const float32 wBot = storyBase + 0.34f * storyHeight;
        const float32 wTop = storyBase + 0.78f * storyHeight;
        if (dz < 0)
        {
            const float32 z = minZ - kOffset;
            AddQuad(mesh, {minX + marginH, wBot, z}, {minX + marginH, wTop, z},
                    {maxX - marginH, wTop, z}, {maxX - marginH, wBot, z},
                    mat, {0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f});
        }
        else if (dz > 0)
        {
            const float32 z = maxZ + kOffset;
            AddQuad(mesh, {minX + marginH, wBot, z}, {maxX - marginH, wBot, z},
                    {maxX - marginH, wTop, z}, {minX + marginH, wTop, z},
                    mat, {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f});
        }
        else if (dx < 0)
        {
            const float32 x = minX - kOffset;
            AddQuad(mesh, {x, wBot, minZ + marginH}, {x, wBot, maxZ - marginH},
                    {x, wTop, maxZ - marginH}, {x, wTop, minZ + marginH},
                    mat, {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f});
        }
        else if (dx > 0)
        {
            const float32 x = maxX + kOffset;
            AddQuad(mesh, {x, wBot, minZ + marginH}, {x, wTop, minZ + marginH},
                    {x, wTop, maxZ - marginH}, {x, wBot, maxZ - marginH},
                    mat, {0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f});
        }
    }
}

void AddTopQuad(PolyMesh& mesh, float32 minX, float32 maxX, float32 minZ, float32 maxZ, float32 y, uint32 mat);
void AddSideWallQuad(PolyMesh& mesh,
                     int32 dx,
                     int32 dz,
                     float32 minX,
                     float32 maxX,
                     float32 minZ,
                     float32 maxZ,
                     float32 bottomY,
                     float32 topY,
                     uint32 mat);

void AddMergedRoof(PolyMesh& mesh,
                   float32 minX,
                   float32 maxX,
                   float32 minZ,
                   float32 maxZ,
                   float32 roofY,
                   uint32 roofVariant,
                   bool pitchedRoofs,
                   uint32 mat,
                   float32& outTopY)
{
    const float32 spanX = maxX - minX;
    const float32 spanZ = maxZ - minZ;
    const float32 midX = 0.5f * (minX + maxX);
    const float32 midZ = 0.5f * (minZ + maxZ);

    if (!pitchedRoofs || roofVariant == 0u)
    {
        AddTopQuad(mesh, minX, maxX, minZ, maxZ, roofY, mat);
        // Low perimeter parapet lip
        constexpr float32 kParapetH = 0.22f;
        const float32 t = std::min(0.16f, 0.20f * std::min(spanX, spanZ));
        const float32 topY = roofY + kParapetH;
        // Outer walls
        AddSideWallQuad(mesh, 0, -1, minX, maxX, minZ, maxZ, roofY, topY, mat);
        AddSideWallQuad(mesh, 0, 1, minX, maxX, minZ, maxZ, roofY, topY, mat);
        AddSideWallQuad(mesh, -1, 0, minX, maxX, minZ, maxZ, roofY, topY, mat);
        AddSideWallQuad(mesh, 1, 0, minX, maxX, minZ, maxZ, roofY, topY, mat);
        // Inner walls (facing inward)
        AddSideWallQuad(mesh, 0, 1, minX + t, maxX - t, minZ, minZ + t, roofY, topY, mat);
        AddSideWallQuad(mesh, 0, -1, minX + t, maxX - t, maxZ - t, maxZ, roofY, topY, mat);
        AddSideWallQuad(mesh, 1, 0, minX, minX + t, minZ + t, maxZ - t, roofY, topY, mat);
        AddSideWallQuad(mesh, -1, 0, maxX - t, maxX, minZ + t, maxZ - t, roofY, topY, mat);
        // Top cap strips
        AddTopQuad(mesh, minX, maxX, minZ, minZ + t, topY, mat);
        AddTopQuad(mesh, minX, maxX, maxZ - t, maxZ, topY, mat);
        AddTopQuad(mesh, minX, minX + t, minZ + t, maxZ - t, topY, mat);
        AddTopQuad(mesh, maxX - t, maxX, minZ + t, maxZ - t, topY, mat);
        outTopY = topY;
        return;
    }

    const float32 ridgeHeight = std::clamp(0.32f * std::min(spanX, spanZ), 0.70f, 2.40f);
    const float32 ridgeY = roofY + ridgeHeight;
    outTopY = ridgeY;

    if (roofVariant == 1u)
    {
        if (spanX >= spanZ)
        {
            // Continuous gable ridge along X
            AddQuad(mesh,
                    {minX, roofY, minZ}, {minX, ridgeY, midZ}, {maxX, ridgeY, midZ}, {maxX, roofY, minZ},
                    mat, {0.0f, 0.0f}, {0.0f, spanZ * 0.5f}, {spanX, spanZ * 0.5f}, {spanX, 0.0f});
            AddQuad(mesh,
                    {minX, roofY, maxZ}, {maxX, roofY, maxZ}, {maxX, ridgeY, midZ}, {minX, ridgeY, midZ},
                    mat, {0.0f, 0.0f}, {spanX, 0.0f}, {spanX, spanZ * 0.5f}, {0.0f, spanZ * 0.5f});
            AddTri(mesh,
                   {minX, roofY, minZ}, {minX, roofY, maxZ}, {minX, ridgeY, midZ},
                   mat, {0.0f, 0.0f}, {spanZ, 0.0f}, {spanZ * 0.5f, ridgeHeight});
            AddTri(mesh,
                   {maxX, roofY, maxZ}, {maxX, roofY, minZ}, {maxX, ridgeY, midZ},
                   mat, {0.0f, 0.0f}, {spanZ, 0.0f}, {spanZ * 0.5f, ridgeHeight});
        }
        else
        {
            // Continuous gable ridge along Z
            AddQuad(mesh,
                    {minX, roofY, minZ}, {minX, roofY, maxZ}, {midX, ridgeY, maxZ}, {midX, ridgeY, minZ},
                    mat, {0.0f, 0.0f}, {spanZ, 0.0f}, {spanZ, spanX * 0.5f}, {0.0f, spanX * 0.5f});
            AddQuad(mesh,
                    {maxX, roofY, maxZ}, {maxX, roofY, minZ}, {midX, ridgeY, minZ}, {midX, ridgeY, maxZ},
                    mat, {0.0f, 0.0f}, {spanZ, 0.0f}, {spanZ, spanX * 0.5f}, {0.0f, spanX * 0.5f});
            AddTri(mesh,
                   {minX, roofY, minZ}, {midX, ridgeY, minZ}, {maxX, roofY, minZ},
                   mat, {0.0f, 0.0f}, {spanX * 0.5f, ridgeHeight}, {spanX, 0.0f});
            AddTri(mesh,
                   {maxX, roofY, maxZ}, {midX, ridgeY, maxZ}, {minX, roofY, maxZ},
                   mat, {0.0f, 0.0f}, {spanX * 0.5f, ridgeHeight}, {spanX, 0.0f});
        }
    }
    else
    {
        if (std::fabs(spanX - spanZ) < 1.0e-3f)
        {
            const Mathematics::Vector3 apex{midX, ridgeY, midZ};
            AddTri(mesh, {minX, roofY, minZ}, apex, {maxX, roofY, minZ}, mat, {0.0f, 0.0f}, {0.5f, 1.0f}, {1.0f, 0.0f});
            AddTri(mesh, {maxX, roofY, maxZ}, apex, {minX, roofY, maxZ}, mat, {0.0f, 0.0f}, {0.5f, 1.0f}, {1.0f, 0.0f});
            AddTri(mesh, {minX, roofY, maxZ}, apex, {minX, roofY, minZ}, mat, {0.0f, 0.0f}, {0.5f, 1.0f}, {1.0f, 0.0f});
            AddTri(mesh, {maxX, roofY, minZ}, apex, {maxX, roofY, maxZ}, mat, {0.0f, 0.0f}, {0.5f, 1.0f}, {1.0f, 0.0f});
        }
        else if (spanX > spanZ)
        {
            const float32 inset = 0.5f * spanZ;
            const Mathematics::Vector3 r0{minX + inset, ridgeY, midZ};
            const Mathematics::Vector3 r1{maxX - inset, ridgeY, midZ};
            AddQuad(mesh, {minX, roofY, minZ}, r0, r1, {maxX, roofY, minZ},
                    mat, {0.0f, 0.0f}, {inset, inset}, {spanX - inset, inset}, {spanX, 0.0f});
            AddQuad(mesh, {maxX, roofY, maxZ}, r1, r0, {minX, roofY, maxZ},
                    mat, {0.0f, 0.0f}, {inset, inset}, {spanX - inset, inset}, {spanX, 0.0f});
            AddTri(mesh, {minX, roofY, maxZ}, r0, {minX, roofY, minZ},
                   mat, {0.0f, 0.0f}, {0.5f, 1.0f}, {1.0f, 0.0f});
            AddTri(mesh, {maxX, roofY, minZ}, r1, {maxX, roofY, maxZ},
                   mat, {0.0f, 0.0f}, {0.5f, 1.0f}, {1.0f, 0.0f});
        }
        else
        {
            const float32 inset = 0.5f * spanX;
            const Mathematics::Vector3 r0{midX, ridgeY, minZ + inset};
            const Mathematics::Vector3 r1{midX, ridgeY, maxZ - inset};
            AddQuad(mesh, {minX, roofY, maxZ}, r1, r0, {minX, roofY, minZ},
                    mat, {0.0f, 0.0f}, {inset, inset}, {spanZ - inset, inset}, {spanZ, 0.0f});
            AddQuad(mesh, {maxX, roofY, minZ}, r0, r1, {maxX, roofY, maxZ},
                    mat, {0.0f, 0.0f}, {inset, inset}, {spanZ - inset, inset}, {spanZ, 0.0f});
            AddTri(mesh, {minX, roofY, minZ}, r0, {maxX, roofY, minZ},
                   mat, {0.0f, 0.0f}, {0.5f, 1.0f}, {1.0f, 0.0f});
            AddTri(mesh, {maxX, roofY, maxZ}, r1, {minX, roofY, maxZ},
                   mat, {0.0f, 0.0f}, {0.5f, 1.0f}, {1.0f, 0.0f});
        }
    }
}

void AddTopQuad(PolyMesh& mesh, float32 minX, float32 maxX, float32 minZ, float32 maxZ, float32 y, uint32 mat)
{
    // Outward +Y CCW winding
    AddQuad(mesh,
            {minX, y, minZ},
            {minX, y, maxZ},
            {maxX, y, maxZ},
            {maxX, y, minZ},
            mat,
            {minX, minZ},
            {minX, maxZ},
            {maxX, maxZ},
            {maxX, minZ});
}

void AddSideWallQuad(PolyMesh& mesh,
                     int32 dx,
                     int32 dz,
                     float32 minX,
                     float32 maxX,
                     float32 minZ,
                     float32 maxZ,
                     float32 bottomY,
                     float32 topY,
                     uint32 mat)
{
    if (topY <= bottomY + 1.0e-4f)
        return;

    const float32 h = topY - bottomY;
    const float32 span = (dx != 0) ? (maxZ - minZ) : (maxX - minX);
    if (dz < 0)
    {
        // -Z outward CCW
        AddQuad(mesh,
                {minX, bottomY, minZ},
                {minX, topY, minZ},
                {maxX, topY, minZ},
                {maxX, bottomY, minZ},
                mat,
                {0.0f, 0.0f}, {0.0f, h}, {span, h}, {span, 0.0f});
    }
    else if (dz > 0)
    {
        // +Z outward CCW
        AddQuad(mesh,
                {minX, bottomY, maxZ},
                {maxX, bottomY, maxZ},
                {maxX, topY, maxZ},
                {minX, topY, maxZ},
                mat,
                {0.0f, 0.0f}, {span, 0.0f}, {span, h}, {0.0f, h});
    }
    else if (dx < 0)
    {
        // -X outward CCW
        AddQuad(mesh,
                {minX, bottomY, minZ},
                {minX, bottomY, maxZ},
                {minX, topY, maxZ},
                {minX, topY, minZ},
                mat,
                {0.0f, 0.0f}, {span, 0.0f}, {span, h}, {0.0f, h});
    }
    else if (dx > 0)
    {
        // +X outward CCW
        AddQuad(mesh,
                {maxX, bottomY, minZ},
                {maxX, topY, minZ},
                {maxX, topY, maxZ},
                {maxX, bottomY, maxZ},
                mat,
                {0.0f, 0.0f}, {0.0f, h}, {span, h}, {span, 0.0f});
    }
}

float32 PointToSegmentDistanceSq2D(const Mathematics::Vector2& p,
                                   const Mathematics::Vector2& a,
                                   const Mathematics::Vector2& b)
{
    const Mathematics::Vector2 ab = b - a;
    const float32 lenSq = ab.x * ab.x + ab.y * ab.y;
    if (lenSq <= 1.0e-8f)
    {
        const Mathematics::Vector2 d = p - a;
        return d.x * d.x + d.y * d.y;
    }
    const Mathematics::Vector2 ap = p - a;
    const float32 t = Math::Clamp01((ap.x * ab.x + ap.y * ab.y) / lenSq);
    const Mathematics::Vector2 closest{a.x + ab.x * t, a.y + ab.y * t};
    const Mathematics::Vector2 d = p - closest;
    return d.x * d.x + d.y * d.y;
}

} // namespace

SemanticWorldMap::SemanticWorldMap(SemanticWorldMapConfig config)
    : m_Config(config)
{
    m_Config.CellSizeMeters = std::max(m_Config.CellSizeMeters, 0.25f);
    m_Config.ChunkCells = std::max(m_Config.ChunkCells, 1u);
    m_Config.StoryHeightMeters = std::max(m_Config.StoryHeightMeters, 1.0f);
}

SemanticChunkCoord SemanticWorldMap::CellToChunk(int32 gx, int32 gz) const
{
    const int32 span = static_cast<int32>(m_Config.ChunkCells);
    return SemanticChunkCoord{FloorDiv(gx, span), FloorDiv(gz, span)};
}

void SemanticWorldMap::MarkChunkDirty(SemanticChunkCoord coord)
{
    m_DirtyChunkKeys.Insert(PackCoord2D(coord.X, coord.Z));
}

bool SemanticWorldMap::SetCell(int32 gx, int32 gz, const SemanticCell& cell)
{
    const uint64 key = PackCoord2D(gx, gz);
    const SemanticCell previous = GetCell(gx, gz);
    if (previous == cell)
        return false;

    if (cell.Kind == SemanticCellKind::Empty)
        m_Cells.Erase(key);
    else
        m_Cells.InsertOrAssign(key, cell);

    const SemanticChunkCoord owning = CellToChunk(gx, gz);
    MarkChunkDirty(owning);

    const int32 span = static_cast<int32>(m_Config.ChunkCells);
    const int32 localX = gx - owning.X * span;
    const int32 localZ = gz - owning.Z * span;
    if (localX == 0)
        MarkChunkDirty({owning.X - 1, owning.Z});
    if (localX == span - 1)
        MarkChunkDirty({owning.X + 1, owning.Z});
    if (localZ == 0)
        MarkChunkDirty({owning.X, owning.Z - 1});
    if (localZ == span - 1)
        MarkChunkDirty({owning.X, owning.Z + 1});

    return true;
}

uint32 SemanticWorldMap::PaintRect(int32 minX, int32 minZ, int32 maxX, int32 maxZ, const SemanticCell& cell)
{
    if (minX > maxX)
        std::swap(minX, maxX);
    if (minZ > maxZ)
        std::swap(minZ, maxZ);

    uint32 changed = 0u;
    for (int32 gz = minZ; gz <= maxZ; ++gz)
    {
        for (int32 gx = minX; gx <= maxX; ++gx)
        {
            if (SetCell(gx, gz, cell))
                ++changed;
        }
    }
    return changed;
}

uint32 SemanticWorldMap::PaintBrush(float32 worldX, float32 worldZ, float32 radiusMeters, const SemanticCell& cell)
{
    if (radiusMeters < 0.0f)
        return 0u;

    const float32 cellSize = m_Config.CellSizeMeters;
    const int32 minX = static_cast<int32>(std::floor((worldX - radiusMeters) / cellSize));
    const int32 maxX = static_cast<int32>(std::floor((worldX + radiusMeters) / cellSize));
    const int32 minZ = static_cast<int32>(std::floor((worldZ - radiusMeters) / cellSize));
    const int32 maxZ = static_cast<int32>(std::floor((worldZ + radiusMeters) / cellSize));
    const float32 radiusSq = radiusMeters * radiusMeters;

    uint32 changed = 0u;
    for (int32 gz = minZ; gz <= maxZ; ++gz)
    {
        const float32 cz = (static_cast<float32>(gz) + 0.5f) * cellSize;
        for (int32 gx = minX; gx <= maxX; ++gx)
        {
            const float32 cx = (static_cast<float32>(gx) + 0.5f) * cellSize;
            const float32 dx = cx - worldX;
            const float32 dz = cz - worldZ;
            if (dx * dx + dz * dz <= radiusSq)
            {
                if (SetCell(gx, gz, cell))
                    ++changed;
            }
        }
    }
    return changed;
}

uint32 SemanticWorldMap::PaintPolyline(std::span<const Mathematics::Vector2> worldPointsXZ,
                                       float32 halfWidthMeters,
                                       const SemanticCell& cell)
{
    if (worldPointsXZ.empty() || halfWidthMeters < 0.0f)
        return 0u;
    if (worldPointsXZ.size() == 1u)
        return PaintBrush(worldPointsXZ[0].x, worldPointsXZ[0].y, halfWidthMeters, cell);

    const float32 cellSize = m_Config.CellSizeMeters;
    const float32 halfWidthSq = halfWidthMeters * halfWidthMeters;
    uint32 changed = 0u;

    for (size_t seg = 0u; seg + 1u < worldPointsXZ.size(); ++seg)
    {
        const Mathematics::Vector2& a = worldPointsXZ[seg];
        const Mathematics::Vector2& b = worldPointsXZ[seg + 1u];
        const int32 minX = static_cast<int32>(std::floor((std::min(a.x, b.x) - halfWidthMeters) / cellSize));
        const int32 maxX = static_cast<int32>(std::floor((std::max(a.x, b.x) + halfWidthMeters) / cellSize));
        const int32 minZ = static_cast<int32>(std::floor((std::min(a.y, b.y) - halfWidthMeters) / cellSize));
        const int32 maxZ = static_cast<int32>(std::floor((std::max(a.y, b.y) + halfWidthMeters) / cellSize));

        for (int32 gz = minZ; gz <= maxZ; ++gz)
        {
            const float32 cz = (static_cast<float32>(gz) + 0.5f) * cellSize;
            for (int32 gx = minX; gx <= maxX; ++gx)
            {
                const float32 cx = (static_cast<float32>(gx) + 0.5f) * cellSize;
                if (PointToSegmentDistanceSq2D({cx, cz}, a, b) <= halfWidthSq)
                {
                    if (SetCell(gx, gz, cell))
                        ++changed;
                }
            }
        }
    }

    return changed;
}

SemanticCell SemanticWorldMap::GetCell(int32 gx, int32 gz) const
{
    if (const SemanticCell* found = m_Cells.Find(PackCoord2D(gx, gz)))
        return *found;
    return SemanticCell{};
}

std::vector<SemanticChunkCoord> SemanticWorldMap::DirtyChunks() const
{
    std::vector<SemanticChunkCoord> out;
    out.reserve(m_DirtyChunkKeys.Size());
    for (uint64 key : m_DirtyChunkKeys)
    {
        int32 x = 0;
        int32 z = 0;
        UnpackCoord2D(key, x, z);
        out.push_back(SemanticChunkCoord{x, z});
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<SemanticChunkCoord> SemanticWorldMap::RebuildDirtyChunks()
{
    const std::vector<SemanticChunkCoord> dirty = DirtyChunks();
    m_DirtyChunkKeys.Clear();

    std::vector<SemanticChunkCoord> rebuilt;
    rebuilt.reserve(dirty.size());

    for (const SemanticChunkCoord& coord : dirty)
    {
        const uint64 key = PackCoord2D(coord.X, coord.Z);
        uint64 nextRev = 1u;
        if (const SemanticChunkBuild* existing = m_Chunks.Find(key))
            nextRev = existing->Revision + 1u;

        SemanticChunkBuild build = BuildChunk(coord, nextRev);
        const bool isEmpty = build.TerrainAndRoadsMesh.Empty() && build.StructuresMesh.Empty() &&
                             build.Props.empty() && build.CollisionBoxes.empty();
        if (isEmpty)
        {
            if (m_Chunks.Contains(key))
            {
                m_Chunks.Erase(key);
                rebuilt.push_back(coord);
            }
            continue;
        }

        m_Chunks.InsertOrAssign(key, std::move(build));
        rebuilt.push_back(coord);
    }

    return rebuilt;
}

void SemanticWorldMap::SetPropAsset(const std::string& category, const std::string& assetPath)
{
    if (category.empty())
        return;
    if (assetPath.empty())
        m_Config.PropAssets.Erase(category);
    else
        m_Config.PropAssets.InsertOrAssign(category, assetPath);
}

SemanticChunkBuild SemanticWorldMap::BuildChunk(SemanticChunkCoord coord, uint64 nextRevision) const
{
    SemanticChunkBuild build;
    build.Coord = coord;
    build.Revision = nextRevision;
    build.TerrainAndRoadsMesh.Materials = {"grass", "road", "sidewalk", "plaza", "water"};
    build.StructuresMesh.Materials = {"building_wall", "building_roof", "building_window"};

    const int32 span = static_cast<int32>(m_Config.ChunkCells);
    const int32 startX = coord.X * span;
    const int32 startZ = coord.Z * span;
    const float32 cs = m_Config.CellSizeMeters;

    constexpr int32 kDirs[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
    constexpr float32 kTwoPi = 2.0f * std::numbers::pi_v<float32>;

    for (int32 lz = 0; lz < span; ++lz)
    {
        const int32 gz = startZ + lz;
        const float32 minZ = static_cast<float32>(gz) * cs;
        const float32 maxZ = minZ + cs;

        for (int32 lx = 0; lx < span; ++lx)
        {
            const int32 gx = startX + lx;
            const SemanticCell cell = GetCell(gx, gz);
            if (cell.Kind == SemanticCellKind::Empty)
                continue;

            const float32 minX = static_cast<float32>(gx) * cs;
            const float32 maxX = minX + cs;
            const float32 groundY = GroundSurfaceY(cell, m_Config);
            const uint32 groundMat = GroundMaterialSlot(cell.Kind);

            AddTopQuad(build.TerrainAndRoadsMesh, minX, maxX, minZ, maxZ, groundY, groundMat);
            build.Bounds.Expand(Mathematics::Vector3{minX, groundY, minZ});
            build.Bounds.Expand(Mathematics::Vector3{maxX, groundY, maxZ});

            // Vertical skirts/curbs against lower or empty neighbors
            for (const auto& dir : kDirs)
            {
                const SemanticCell nb = GetCell(gx + dir[0], gz + dir[1]);
                const float32 skirtBottom =
                    (nb.Kind == SemanticCellKind::Empty) ? (groundY - 0.25f) : GroundSurfaceY(nb, m_Config);
                if (groundY > skirtBottom + 1.0e-4f)
                {
                    AddSideWallQuad(build.TerrainAndRoadsMesh, dir[0], dir[1],
                                    minX, maxX, minZ, maxZ, skirtBottom, groundY, groundMat);
                }
            }

            if (cell.Kind == SemanticCellKind::Building)
            {
                const float32 baseY = cell.ElevationMeters;
                const float32 roofY = BuildingRoofY(cell, m_Config);

                for (const auto& dir : kDirs)
                {
                    const SemanticCell nb = GetCell(gx + dir[0], gz + dir[1]);
                    const bool nbIsBuilding = (nb.Kind == SemanticCellKind::Building);
                    const float32 wallBottom =
                        nbIsBuilding ? std::max(baseY, BuildingRoofY(nb, m_Config)) : baseY;
                    if (roofY > wallBottom + 1.0e-4f)
                    {
                        AddSideWallQuad(build.StructuresMesh, dir[0], dir[1],
                                        minX, maxX, minZ, maxZ, wallBottom, roofY, 0u);
                        if (m_Config.FacadeWindows)
                        {
                            AddFacadeWindows(build.StructuresMesh, dir[0], dir[1],
                                             minX, maxX, minZ, maxZ,
                                             baseY, wallBottom, roofY, cs, m_Config.StoryHeightMeters, 2u);
                        }
                    }
                }
            }
            else if (cell.Kind == SemanticCellKind::Trees)
            {
                const uint64 hYaw = CellSeed(m_Config.WorldSeed, gx, gz, 1u);
                const uint64 hScale = CellSeed(m_Config.WorldSeed, gx, gz, 2u);
                const float32 cx = minX + 0.5f * cs;
                const float32 cz = minZ + 0.5f * cs;
                SemanticPropPlacement tree;
                tree.Category = "tree";
                tree.Position = {cx, groundY, cz};
                tree.YawRadians = UnitFloatFromSeed(hYaw) * kTwoPi;
                tree.Scale = 0.85f + UnitFloatFromSeed(hScale) * 0.45f;
                tree.Variant = cell.Variant;
                build.Props.push_back(std::move(tree));

                const float32 trunkHalf = std::min(0.28f, cs * 0.18f);
                const Mathematics::AABB trunkBox{{cx - trunkHalf, groundY, cz - trunkHalf},
                                                 {cx + trunkHalf, groundY + 3.0f, cz + trunkHalf}};
                build.CollisionBoxes.push_back(trunkBox);
                build.Bounds.Expand(trunkBox);
            }
            else if (cell.Kind == SemanticCellKind::Sidewalk)
            {
                bool bordersRoad = false;
                Mathematics::Vector2 toRoad{0.0f, 1.0f};
                for (const auto& dir : kDirs)
                {
                    if (GetCell(gx + dir[0], gz + dir[1]).Kind == SemanticCellKind::Road)
                    {
                        bordersRoad = true;
                        toRoad = {static_cast<float32>(dir[0]), static_cast<float32>(dir[1])};
                        break;
                    }
                }
                if (bordersRoad && ((gx + gz) & 1) == 0)
                {
                    SemanticPropPlacement lamp;
                    lamp.Category = "street_lamp";
                    lamp.Position = {minX + 0.5f * cs + toRoad.x * cs * 0.35f,
                                     groundY,
                                     minZ + 0.5f * cs + toRoad.y * cs * 0.35f};
                    lamp.YawRadians = std::atan2(toRoad.x, toRoad.y);
                    lamp.Scale = 1.0f;
                    lamp.Variant = cell.Variant;
                    build.Props.push_back(std::move(lamp));
                }
            }
            else if (cell.Kind == SemanticCellKind::Props)
            {
                const uint64 hYaw = CellSeed(m_Config.WorldSeed, gx, gz, 3u);
                SemanticPropPlacement prop;
                prop.Category = "prop";
                prop.Position = {minX + 0.5f * cs, groundY, minZ + 0.5f * cs};
                prop.YawRadians = UnitFloatFromSeed(hYaw) * kTwoPi;
                prop.Scale = 1.0f;
                prop.Variant = cell.Variant;
                build.Props.push_back(std::move(prop));
            }
        }
    }

    // Maximal-rectangle merging of contiguous same-profile buildings for unified roofs & colliders.
    std::vector<uint8> roofVisited(static_cast<size_t>(span) * static_cast<size_t>(span), 0u);
    auto sameRoofProfile = [](const SemanticCell& a, const SemanticCell& b)
    {
        return b.Kind == SemanticCellKind::Building &&
               a.Stories == b.Stories &&
               (a.Variant % 3u) == (b.Variant % 3u) &&
               std::fabs(a.ElevationMeters - b.ElevationMeters) < 1.0e-4f;
    };

    for (int32 lz = 0; lz < span; ++lz)
    {
        for (int32 lx = 0; lx < span; ++lx)
        {
            const size_t idx0 = static_cast<size_t>(lz * span + lx);
            if (roofVisited[idx0])
                continue;
            const SemanticCell seed = GetCell(startX + lx, startZ + lz);
            if (seed.Kind != SemanticCellKind::Building)
                continue;

            int32 w = 1;
            while (lx + w < span)
            {
                const size_t nextIdx = static_cast<size_t>(lz * span + lx + w);
                if (roofVisited[nextIdx] || !sameRoofProfile(seed, GetCell(startX + lx + w, startZ + lz)))
                    break;
                ++w;
            }
            int32 h = 1;
            while (lz + h < span)
            {
                bool rowMatches = true;
                for (int32 dx = 0; dx < w; ++dx)
                {
                    const size_t nextIdx = static_cast<size_t>((lz + h) * span + lx + dx);
                    if (roofVisited[nextIdx] || !sameRoofProfile(seed, GetCell(startX + lx + dx, startZ + lz + h)))
                    {
                        rowMatches = false;
                        break;
                    }
                }
                if (!rowMatches)
                    break;
                ++h;
            }

            for (int32 dz = 0; dz < h; ++dz)
            {
                for (int32 dx = 0; dx < w; ++dx)
                    roofVisited[static_cast<size_t>((lz + dz) * span + lx + dx)] = 1u;
            }

            const float32 minX = static_cast<float32>(startX + lx) * cs;
            const float32 maxX = static_cast<float32>(startX + lx + w) * cs;
            const float32 minZ = static_cast<float32>(startZ + lz) * cs;
            const float32 maxZ = static_cast<float32>(startZ + lz + h) * cs;
            const float32 baseY = seed.ElevationMeters;
            const float32 roofY = BuildingRoofY(seed, m_Config);
            float32 topY = roofY;
            AddMergedRoof(build.StructuresMesh, minX, maxX, minZ, maxZ, roofY,
                          seed.Variant % 3u, m_Config.PitchedRoofs, 1u, topY);
            const Mathematics::AABB box{{minX, baseY, minZ}, {maxX, topY, maxZ}};
            build.CollisionBoxes.push_back(box);
            build.Bounds.Expand(box);
        }
    }

    return build;
}

const SemanticChunkBuild* SemanticWorldMap::FindChunk(SemanticChunkCoord coord) const
{
    return m_Chunks.Find(PackCoord2D(coord.X, coord.Z));
}

std::vector<SemanticChunkCoord> SemanticWorldMap::AllChunks() const
{
    std::vector<SemanticChunkCoord> out;
    out.reserve(m_Chunks.Size());
    for (const auto& kv : m_Chunks)
        out.push_back(kv.second.Coord);
    std::sort(out.begin(), out.end());
    return out;
}

nlohmann::json SemanticWorldMap::ToJson() const
{
    nlohmann::json j;
    j["version"] = 1;
    nlohmann::json propAssetsJson = nlohmann::json::object();
    for (const auto& kv : m_Config.PropAssets)
        propAssetsJson[kv.first] = kv.second;

    j["config"] = {
        {"cellSizeMeters", m_Config.CellSizeMeters},
        {"chunkCells", m_Config.ChunkCells},
        {"storyHeightMeters", m_Config.StoryHeightMeters},
        {"roadRecessMeters", m_Config.RoadRecessMeters},
        {"sidewalkCurbMeters", m_Config.SidewalkCurbMeters},
        {"waterDepthMeters", m_Config.WaterDepthMeters},
        {"worldSeed", m_Config.WorldSeed},
        {"pitchedRoofs", m_Config.PitchedRoofs},
        {"facadeWindows", m_Config.FacadeWindows},
        {"propAssets", std::move(propAssetsJson)},
    };

    struct StoredCell
    {
        int32 X = 0;
        int32 Z = 0;
        SemanticCell Cell{};
    };
    std::vector<StoredCell> sorted;
    sorted.reserve(m_Cells.Size());
    for (const auto& kv : m_Cells)
    {
        int32 gx = 0;
        int32 gz = 0;
        UnpackCoord2D(kv.first, gx, gz);
        sorted.push_back({gx, gz, kv.second});
    }
    std::sort(sorted.begin(), sorted.end(), [](const StoredCell& a, const StoredCell& b)
              {
                  if (a.Z != b.Z)
                      return a.Z < b.Z;
                  return a.X < b.X;
              });

    nlohmann::json cellsJson = nlohmann::json::array();
    for (const StoredCell& item : sorted)
    {
        cellsJson.push_back({
            {"x", item.X},
            {"z", item.Z},
            {"kind", KindToString(item.Cell.Kind)},
            {"elevation", item.Cell.ElevationMeters},
            {"stories", item.Cell.Stories},
            {"variant", item.Cell.Variant},
        });
    }
    j["cells"] = std::move(cellsJson);
    return j;
}

bool SemanticWorldMap::FromJson(const nlohmann::json& j, SemanticWorldMap& outMap, std::string* outError)
{
    if (!j.is_object())
    {
        if (outError)
            *outError = "SemanticWorldMap JSON must be an object";
        return false;
    }

    SemanticWorldMapConfig cfg{};
    if (j.contains("config") && j["config"].is_object())
    {
        const nlohmann::json& c = j["config"];
        cfg.CellSizeMeters = c.value("cellSizeMeters", cfg.CellSizeMeters);
        cfg.ChunkCells = c.value("chunkCells", cfg.ChunkCells);
        cfg.StoryHeightMeters = c.value("storyHeightMeters", cfg.StoryHeightMeters);
        cfg.RoadRecessMeters = c.value("roadRecessMeters", cfg.RoadRecessMeters);
        cfg.SidewalkCurbMeters = c.value("sidewalkCurbMeters", cfg.SidewalkCurbMeters);
        cfg.WaterDepthMeters = c.value("waterDepthMeters", cfg.WaterDepthMeters);
        cfg.WorldSeed = c.value("worldSeed", cfg.WorldSeed);
        cfg.PitchedRoofs = c.value("pitchedRoofs", cfg.PitchedRoofs);
        cfg.FacadeWindows = c.value("facadeWindows", cfg.FacadeWindows);
        if (c.contains("propAssets") && c["propAssets"].is_object())
        {
            for (const auto& [cat, val] : c["propAssets"].items())
            {
                if (val.is_string())
                    cfg.PropAssets.InsertOrAssign(cat, val.get<std::string>());
            }
        }
    }

    SemanticWorldMap loaded(cfg);
    if (j.contains("cells"))
    {
        if (!j["cells"].is_array())
        {
            if (outError)
                *outError = "SemanticWorldMap 'cells' must be an array";
            return false;
        }
        for (const nlohmann::json& item : j["cells"])
        {
            if (!item.is_object() || !item.contains("x") || !item.contains("z") || !item.contains("kind"))
            {
                if (outError)
                    *outError = "SemanticWorldMap cell entry missing x, z, or kind";
                return false;
            }
            SemanticCellKind kind = SemanticCellKind::Empty;
            if (!item["kind"].is_string() || !StringToKind(item["kind"].get<std::string>(), kind))
            {
                if (outError)
                    *outError = "SemanticWorldMap cell has invalid kind";
                return false;
            }
            SemanticCell cell{};
            cell.Kind = kind;
            cell.ElevationMeters = item.value("elevation", 0.0f);
            cell.Stories = static_cast<uint8>(std::clamp(item.value("stories", 2), 1, 255));
            cell.Variant = static_cast<uint8>(std::clamp(item.value("variant", 0), 0, 255));
            loaded.SetCell(item["x"].get<int32>(), item["z"].get<int32>(), cell);
        }
    }

    outMap = std::move(loaded);
    return true;
}

} // namespace GameEngine::LevelDesign
