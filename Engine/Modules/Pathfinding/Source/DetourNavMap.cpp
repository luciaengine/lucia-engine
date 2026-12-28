#include "Pathfinding/DetourNavMap.h"
#include "Pathfinding/PathBuffer.h"
#include "Logger/Logger.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <exception>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>

#if GE_PATHFINDING_BACKEND_DETOUR
#include <Recast.h>
#include <DetourCommon.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#endif

namespace GameEngine::Pathfinding
{

#if GE_PATHFINDING_BACKEND_DETOUR

static_assert(sizeof(int) == sizeof(uint32), "Recast API expects int-sized indices");

// Polygons a raycast records on its way.
static constexpr int32 kMaxRaycastPolys = 256;
static constexpr Mathematics::Vector3 kPolySearchExtent{2.0f, 4.0f, 2.0f};
// Search nodes a query may visit: enough for a path across a full chart. A path holds at most one
// polygon for each node, so FindPath's polygon buffer of this size never cuts a path.
static constexpr int32 kQueryNodePool = 65535;

// The tallest cell is 0.2 m: finer tracks steps better, coarser loses a 0.4 m step to rounding.
static constexpr float32 kMaxCellHeight = 0.2f;
static constexpr float32 kCellHeightPerCellSize = 0.4f;
// Recast's demo values, in metres where they are lengths, scaled to the cell size below.
static constexpr float32 kMaxEdgeLengthMetres = 12.0f;
static constexpr float32 kMaxSimplificationError = 1.3f;
static constexpr int32 kMinRegionCells = 64;
static constexpr int32 kMergeRegionCells = 400;
static constexpr float32 kDetailSampleCells = 6.0f;
static constexpr int32 kMaxVertsPerPoly = 6;
// Cells beyond the agent radius a tile reads past its edge, so erosion near the edge sees the
// neighbouring geometry.
static constexpr int32 kTileBorderPaddingCells = 3;

namespace
{

float32 CellHeightFor(const NavMeshSettings& settings)
{
    return std::min(kMaxCellHeight, kCellHeightPerCellSize * settings.CellSize);
}

// The climb between neighbouring cells: the step, or a Max Slope slope's rise over one cell.
float32 CellClimbFor(const NavMeshSettings& settings)
{
    return WalkableClimb(settings.StepHeight, settings.MaxSlope, settings.CellSize);
}

// The climb rcFilterLedgeSpans tests: it compares the neighbours on both sides of a cell, two cells
// apart, so a slope within Max Slope rises up to twice a cell's climb across them. At the defaults
// (0.5 m cell, 0.4 m step, 45 degrees) the filter would otherwise mark any slope over 21.8 degrees
// as a ledge.
float32 LedgeClimbFor(const NavMeshSettings& settings)
{
    return WalkableClimb(settings.StepHeight, settings.MaxSlope, 2.0f * settings.CellSize);
}

// The Recast configuration one tile is built with (appendix E of the navigation surface design), and the
// ledge climb in cells, which rcConfig has no field for. Null, or the refused setting when no int32 holds a
// cell count of the settings or the cell count of a tile's heightfield: Recast indexes cells with int32.
const char* MakeRecastConfig(const NavMeshSettings& settings, rcConfig& outConfig, int32& outLedgeClimbCells)
{
    if (!(settings.CellSize > 0.0f && std::isfinite(settings.CellSize)))
        return "Cell Size is not a positive finite number";
    rcConfig cfg = {};
    cfg.cs = settings.CellSize;
    cfg.ch = CellHeightFor(settings);
    cfg.walkableSlopeAngle = settings.MaxSlope;
    int32 ledgeClimbCells = 0;
    if (!Math::TryCeilToInteger(settings.AgentHeight / cfg.ch, cfg.walkableHeight))
        return "Agent Height is not a number, or too large for Cell Size";
    if (!Math::TryFloorToInteger(CellClimbFor(settings) / cfg.ch, cfg.walkableClimb) ||
        !Math::TryFloorToInteger(LedgeClimbFor(settings) / cfg.ch, ledgeClimbCells))
        return "Step Height or Max Slope is not a number, or too large for Cell Size";
    if (!(settings.AgentRadius >= 0.0f))
        return "Agent Radius is negative or not a number";
    if (!Math::TryCeilToInteger(settings.AgentRadius / cfg.cs, cfg.walkableRadius))
        return "Agent Radius is too large for Cell Size";
    if (!Math::TryFloorToInteger(kMaxEdgeLengthMetres / cfg.cs, cfg.maxEdgeLen))
        return "Cell Size is too small";
    // The heightfield's side, its border on both sides included, in float64: for a radius near INT32_MAX
    // cells its square is past int64.
    const float64 side = static_cast<float64>(kNavMeshTileCells) +
                         2.0 * (static_cast<float64>(cfg.walkableRadius) + kTileBorderPaddingCells);
    if (side * side > static_cast<float64>(std::numeric_limits<int32>::max()))
        return "Agent Radius is too large for Cell Size";
    cfg.maxSimplificationError = kMaxSimplificationError;
    cfg.minRegionArea = kMinRegionCells;
    cfg.mergeRegionArea = kMergeRegionCells;
    cfg.maxVertsPerPoly = kMaxVertsPerPoly;
    cfg.detailSampleDist = kDetailSampleCells * cfg.cs;
    cfg.detailSampleMaxError = cfg.ch;
    cfg.tileSize = static_cast<int32>(kNavMeshTileCells);
    cfg.borderSize = cfg.walkableRadius + kTileBorderPaddingCells;
    cfg.width = cfg.tileSize + cfg.borderSize * 2;
    cfg.height = cfg.tileSize + cfg.borderSize * 2;
    outConfig = cfg;
    outLedgeClimbCells = ledgeClimbCells;
    return nullptr;
}

// Why Detour cannot hold `tile`'s bytes safely, or null when it can. Detour's addTile and its queries
// take the header's counts and every index in the data as they are, so each is checked here: the
// header, the section sizes summed in Detour's layout against the bytes, the coordinates against the
// key, and every polygon vertex, neighbour, detail and bounding-volume index against its array.
const char* RefuseTileData(const NavMeshTileData& tile)
{
    const std::vector<uint8>& data = tile.Data;
    if (data.size() < sizeof(dtMeshHeader))
        return "the tile is shorter than its header";
    dtMeshHeader header;
    std::memcpy(&header, data.data(), sizeof(header));
    if (header.magic != DT_NAVMESH_MAGIC || header.version != DT_NAVMESH_VERSION)
        return "the tile is not Detour tile data of this version";
    if (header.x != tile.Key.X || header.y != tile.Key.Z || header.layer != 0)
        return "the tile's coordinates are not its key's";
    const int32 counts[] = {header.polyCount,       header.vertCount,      header.maxLinkCount,
                            header.detailMeshCount, header.detailVertCount, header.detailTriCount,
                            header.bvNodeCount,     header.offMeshConCount, header.offMeshBase};
    for (const int32 count : counts)
        if (count < 0 || count > (1 << 20))
            return "a count in the tile's header is out of range";
    if (header.polyCount > static_cast<int32>(DetourNavMap::kMaxPolygonsPerTile) || header.maxLinkCount < 1 ||
        header.offMeshConCount > header.polyCount ||
        header.offMeshBase != header.polyCount - header.offMeshConCount ||
        header.detailMeshCount != header.offMeshBase)
        return "the tile's header does not describe a tile this engine builds";

    const size_t headerSize = static_cast<size_t>(dtAlign4(sizeof(dtMeshHeader)));
    const size_t vertsSize = static_cast<size_t>(dtAlign4(sizeof(float) * 3 * header.vertCount));
    const size_t polysSize = static_cast<size_t>(dtAlign4(sizeof(dtPoly) * header.polyCount));
    const size_t linksSize = static_cast<size_t>(dtAlign4(sizeof(dtLink) * header.maxLinkCount));
    const size_t detailMeshesSize = static_cast<size_t>(dtAlign4(sizeof(dtPolyDetail) * header.detailMeshCount));
    const size_t detailVertsSize = static_cast<size_t>(dtAlign4(sizeof(float) * 3 * header.detailVertCount));
    const size_t detailTrisSize = static_cast<size_t>(dtAlign4(sizeof(unsigned char) * 4 * header.detailTriCount));
    const size_t bvTreeSize = static_cast<size_t>(dtAlign4(sizeof(dtBVNode) * header.bvNodeCount));
    const size_t offMeshConsSize = static_cast<size_t>(dtAlign4(sizeof(dtOffMeshConnection) * header.offMeshConCount));
    if (headerSize + vertsSize + polysSize + linksSize + detailMeshesSize + detailVertsSize + detailTrisSize +
            bvTreeSize + offMeshConsSize !=
        data.size())
        return "the tile's sections do not add up to its size";

    const uint8* vertsAt = data.data() + headerSize;
    const uint8* polysAt = vertsAt + vertsSize;
    const uint8* detailMeshesAt = polysAt + polysSize + linksSize;
    const uint8* detailTrisAt = detailMeshesAt + detailMeshesSize + detailVertsSize;
    const uint8* bvTreeAt = detailTrisAt + detailTrisSize;
    const uint8* offMeshConsAt = bvTreeAt + bvTreeSize;
    for (int32 p = 0; p < header.offMeshBase; ++p)
    {
        dtPoly poly;
        std::memcpy(&poly, polysAt + sizeof(dtPoly) * p, sizeof(poly));
        if (poly.vertCount < 3 || poly.vertCount > DT_VERTS_PER_POLYGON || poly.getType() != DT_POLYTYPE_GROUND)
            return "a polygon of the tile is malformed";
        for (uint32 v = 0; v < poly.vertCount; ++v)
        {
            if (poly.verts[v] >= header.vertCount)
                return "a polygon of the tile names a vertex it does not have";
            const uint16 neighbour = poly.neis[v];
            if (neighbour != 0 && (neighbour & DT_EXT_LINK) == 0 && neighbour > header.offMeshBase)
                return "a polygon of the tile names a neighbor it does not have";
        }
        dtPolyDetail detail;
        std::memcpy(&detail, detailMeshesAt + sizeof(dtPolyDetail) * p, sizeof(detail));
        if (static_cast<uint64>(detail.vertBase) + detail.vertCount > static_cast<uint64>(header.detailVertCount) ||
            static_cast<uint64>(detail.triBase) + detail.triCount > static_cast<uint64>(header.detailTriCount))
            return "a detail mesh of the tile lies outside its arrays";
        for (uint32 t = 0; t < detail.triCount; ++t)
        {
            const uint8* triangle = detailTrisAt + 4 * (static_cast<size_t>(detail.triBase) + t);
            for (int32 corner = 0; corner < 3; ++corner)
                if (triangle[corner] >= poly.vertCount + detail.vertCount)
                    return "a detail triangle of the tile names a vertex it does not have";
        }
    }
    for (int32 p = header.offMeshBase; p < header.polyCount; ++p)
    {
        dtPoly poly;
        std::memcpy(&poly, polysAt + sizeof(dtPoly) * p, sizeof(poly));
        if (poly.vertCount != 2 || poly.getType() != DT_POLYTYPE_OFFMESH_CONNECTION)
            return "an off-mesh connection polygon of the tile is malformed";
        if (poly.verts[0] >= header.vertCount || poly.verts[1] >= header.vertCount)
            return "an off-mesh connection polygon names a vertex it does not have";
        if (poly.neis[0] != 0 || poly.neis[1] != 0)
            return "an off-mesh connection polygon carries unexpected neighbor links";
    }
    if (header.offMeshConCount > 0)
    {
        std::vector<uint8> seenPolys(static_cast<size_t>(header.offMeshConCount), 0);
        for (int32 c = 0; c < header.offMeshConCount; ++c)
        {
            dtOffMeshConnection con;
            std::memcpy(&con, offMeshConsAt + sizeof(dtOffMeshConnection) * c, sizeof(con));
            const int32 conPoly = static_cast<int32>(con.poly);
            if (conPoly < header.offMeshBase || conPoly >= header.polyCount)
                return "an off-mesh connection names a polygon it does not own";
            const size_t localIdx = static_cast<size_t>(conPoly - header.offMeshBase);
            if (seenPolys[localIdx] != 0)
                return "two off-mesh connections reference the same polygon";
            seenPolys[localIdx] = 1;
            for (int32 axis = 0; axis < 6; ++axis)
            {
                if (!std::isfinite(con.pos[axis]))
                    return "an off-mesh connection endpoint is not finite";
            }
            if (!std::isfinite(con.rad) || con.rad < 0.0f)
                return "an off-mesh connection radius is negative or not finite";
            if ((con.flags & ~static_cast<uint8>(DT_OFFMESH_CON_BIDIR)) != 0)
                return "an off-mesh connection carries invalid direction flags";
            OffMeshLinkType decodedType = OffMeshLinkType::Jump;
            uint32 decodedUserId = 0;
            if (!UnpackOffMeshUserId(con.userId, decodedType, decodedUserId))
                return "an off-mesh connection user id encodes an unknown link type";
            dtPoly poly;
            std::memcpy(&poly, polysAt + sizeof(dtPoly) * con.poly, sizeof(poly));
            float32 vertA[3]{};
            float32 vertB[3]{};
            std::memcpy(vertA, vertsAt + sizeof(float32) * 3 * poly.verts[0], sizeof(vertA));
            std::memcpy(vertB, vertsAt + sizeof(float32) * 3 * poly.verts[1], sizeof(vertB));
            constexpr float32 kEndpointEpsilon = 1.0e-3f;
            for (int32 axis = 0; axis < 3; ++axis)
            {
                if (std::abs(vertA[axis] - con.pos[axis]) > kEndpointEpsilon ||
                    std::abs(vertB[axis] - con.pos[axis + 3]) > kEndpointEpsilon)
                    return "an off-mesh connection endpoint does not match its polygon vertices";
            }
        }
    }
    for (int32 n = 0; n < header.bvNodeCount; ++n)
    {
        dtBVNode node;
        std::memcpy(&node, bvTreeAt + sizeof(dtBVNode) * n, sizeof(node));
        if (node.i >= header.offMeshBase || node.i < -header.bvNodeCount)
            return "a bounding-volume node of the tile names a polygon it does not have";
    }
    return nullptr;
}

bool RefuseTileReplacement(std::string* outRefusal, const char* reason)
{
    if (outRefusal)
        *outRefusal = reason;
    return false;
}

// Owns the Recast intermediates of one tile build and frees them on every exit path.
struct TileBuildScratch
{
    rcHeightfield* Heightfield = nullptr;
    rcCompactHeightfield* Compact = nullptr;
    rcContourSet* Contours = nullptr;
    rcPolyMesh* PolyMesh = nullptr;
    rcPolyMeshDetail* DetailMesh = nullptr;

    ~TileBuildScratch()
    {
        rcFreeHeightField(Heightfield);
        rcFreeCompactHeightfield(Compact);
        rcFreeContourSet(Contours);
        rcFreePolyMesh(PolyMesh);
        rcFreePolyMeshDetail(DetailMesh);
    }
};

} // namespace

struct DetourNavMap::Impl
{
    NavMeshSettings Settings;
    NavMeshChart Chart;
    dtNavMesh* NavMesh = nullptr;
    dtNavMeshQuery* NavQuery = nullptr;
    dtQueryFilter Filter;
    // Pool slots no tile holds, freed longest ago first: AddTile takes the front and RemoveTile
    // appends, so a slot (and the salt of its references) is reused as late as the pool allows.
    std::deque<int32> FreeSlots;
    // Each held tile as it was added, in key order. Detour links a tile in its own copy of the bytes,
    // so these are the bytes a file keeps: the same for the same build whatever the mesh around it.
    FlatMap<NavTileKey, NavMeshTileData, NavTileKeyLess> Tiles;
    // FindPath's buffers, kept between calls: path polygons, corners in the chart (x, y, z), corners in the world.
    // One thread at a time queries a map: NavigationPathfindingSystem in its exclusive update, or the editor's find_path
    // handler on the main thread before the frame's systems start (their waves join before the step ends).
    std::vector<dtPolyRef> PathPolys;
    std::vector<float32> StraightPath;
    std::vector<uint8> StraightPathFlags;
    std::vector<dtPolyRef> StraightPathRefs;
    std::vector<Mathematics::WorldPosition> PathPoints;
    std::vector<OffMeshLinkTraversal> PathTraversals;

    // Rebuilt from the tiles on first access after AddTile or RemoveTile changed them.
    mutable std::vector<float32> DebugVertices;
    mutable std::vector<uint32> DebugIndices;
    mutable std::vector<uint32> DebugBoundaryIndices;
    mutable bool DebugMeshDirty = true;
    mutable uint64 DebugMeshVersion = 0;

    ~Impl()
    {
        if (NavQuery)
        {
            dtFreeNavMeshQuery(NavQuery);
            NavQuery = nullptr;
        }
        if (NavMesh)
        {
            dtFreeNavMesh(NavMesh);
            NavMesh = nullptr;
        }
    }

    bool CreateQuery()
    {
        NavQuery = dtAllocNavMeshQuery();
        if (!NavQuery)
            return false;
        if (dtStatusFailed(NavQuery->init(NavMesh, kQueryNodePool)))
        {
            dtFreeNavMeshQuery(NavQuery);
            NavQuery = nullptr;
            return false;
        }
        return true;
    }

    // `local` is a point in one of Detour's float buffers.
    Mathematics::WorldPosition ToWorld(const float32* local) const
    {
        return Chart.ToWorld(Mathematics::Vector3(local[0], local[1], local[2]));
    }

    // An edge with no polygon across it: no neighbour inside the tile, and a tile-border edge whose
    // neighbouring tile linked no polygon to it.
    static bool IsBoundaryEdge(const dtMeshTile& tile, const dtPoly& poly, int32 edge)
    {
        const uint16 neighbour = poly.neis[edge];
        if (neighbour == 0)
            return true;
        if ((neighbour & DT_EXT_LINK) == 0)
            return false;
        for (uint32 link = poly.firstLink; link != DT_NULL_LINK; link = tile.links[link].next)
            if (tile.links[link].edge == edge)
                return false;
        return true;
    }

    void RefreshDebugMesh() const
    {
        if (!DebugMeshDirty)
            return;
        DebugMeshDirty = false;
        static std::atomic<uint64> s_DebugMeshVersions{0};
        DebugMeshVersion = ++s_DebugMeshVersions;
        DebugVertices.clear();
        DebugIndices.clear();
        DebugBoundaryIndices.clear();

        if (!NavMesh)
            return;

        // Extract debug geometry from the navmesh (use const pointer to
        // select the public const overload of getTile).
        const dtNavMesh* navMeshConst = NavMesh;
        for (int32 i = 0; i < navMeshConst->getMaxTiles(); ++i)
        {
            const dtMeshTile* tile = navMeshConst->getTile(i);
            if (!tile || !tile->header)
                continue;

            const uint32 baseVertex = static_cast<uint32>(DebugVertices.size() / 3);

            for (int32 v = 0; v < tile->header->vertCount; ++v)
            {
                // The debug mesh holds 32-bit world values: the marked narrowing of each vertex.
                const Mathematics::Vector3 world = ToWorld(&tile->verts[v * 3]) - Mathematics::WorldPosition{};
                DebugVertices.insert(DebugVertices.end(), world.v, world.v + 3);
            }

            for (int32 p = 0; p < tile->header->polyCount; ++p)
            {
                const dtPoly& poly = tile->polys[p];
                if (poly.getType() == DT_POLYTYPE_OFFMESH_CONNECTION)
                    continue;

                // Triangulate the polygon as a fan
                for (int32 t = 2; t < static_cast<int32>(poly.vertCount); ++t)
                {
                    DebugIndices.push_back(baseVertex + poly.verts[0]);
                    DebugIndices.push_back(baseVertex + poly.verts[t - 1]);
                    DebugIndices.push_back(baseVertex + poly.verts[t]);
                }

                for (int32 edge = 0; edge < static_cast<int32>(poly.vertCount); ++edge)
                {
                    if (!IsBoundaryEdge(*tile, poly, edge))
                        continue;
                    DebugBoundaryIndices.push_back(baseVertex + poly.verts[edge]);
                    DebugBoundaryIndices.push_back(baseVertex + poly.verts[(edge + 1) % poly.vertCount]);
                }
            }
        }
    }
};

DetourNavMap::DetourNavMap()
    : m_Impl(std::make_unique<Impl>())
{
}

DetourNavMap::~DetourNavMap() = default;
DetourNavMap::DetourNavMap(DetourNavMap&&) noexcept = default;
DetourNavMap& DetourNavMap::operator=(DetourNavMap&&) noexcept = default;

const char* DetourNavMap::RefuseSettings(const NavMeshSettings& settings)
{
    rcConfig config = {};
    int32 ledgeClimbCells = 0;
    return MakeRecastConfig(settings, config, ledgeClimbCells);
}

bool DetourNavMap::Initialize(const NavMeshSettings& settings, const NavMeshChart& chart)
{
    m_Impl = std::make_unique<Impl>();
    rcConfig config = {};
    int32 ledgeClimbCells = 0;
    if (MakeRecastConfig(settings, config, ledgeClimbCells) || !chart.HasIdentityRotation())
        return false;

    // The origin is zero: tiles are built and kept in the chart's frame.
    dtNavMeshParams params = {};
    params.tileWidth = GetTileSize(settings);
    params.tileHeight = params.tileWidth;
    params.maxTiles = static_cast<int32>(kMaxTiles);
    params.maxPolys = static_cast<int32>(kMaxPolygonsPerTile);

    m_Impl->NavMesh = dtAllocNavMesh();
    if (!m_Impl->NavMesh)
        return false;
    if (dtStatusFailed(m_Impl->NavMesh->init(&params)) || !m_Impl->CreateQuery())
    {
        m_Impl = std::make_unique<Impl>();
        return false;
    }
    m_Impl->Settings = settings;
    m_Impl->Chart = chart;
    for (int32 slot = 0; slot < static_cast<int32>(kMaxTiles); ++slot)
        m_Impl->FreeSlots.push_back(slot);
    return true;
}

bool DetourNavMap::IsBuilt() const
{
    return m_Impl && m_Impl->NavMesh != nullptr && m_Impl->NavQuery != nullptr;
}

const NavMeshSettings& DetourNavMap::GetSettings() const
{
    return m_Impl->Settings;
}

const NavMeshChart& DetourNavMap::GetChart() const
{
    return m_Impl->Chart;
}

float32 DetourNavMap::GetTileSize(const NavMeshSettings& settings)
{
    return static_cast<float32>(kNavMeshTileCells) * settings.CellSize;
}

void DetourNavMap::GetTileBounds(const NavMeshSettings& settings, int32 tileX, int32 tileZ, float32& outMinX,
                                 float32& outMinZ, float32& outMaxX, float32& outMaxZ)
{
    const float32 tileSize = GetTileSize(settings);
    outMinX = static_cast<float32>(tileX) * tileSize;
    outMinZ = static_cast<float32>(tileZ) * tileSize;
    outMaxX = outMinX + tileSize;
    outMaxZ = outMinZ + tileSize;
}

float32 DetourNavMap::GetTileBorder(const NavMeshSettings& settings)
{
    const float32 radiusCells = std::ceil(settings.AgentRadius / settings.CellSize);
    return (radiusCells + static_cast<float32>(kTileBorderPaddingCells)) * settings.CellSize;
}

bool DetourNavMap::BuildTile(const NavMeshSettings& settings, const NavTileKey& key, const InputGeometry& geometry,
                             NavMeshTileData& outTile, std::string& outError)
{
    outTile = {};
    outTile.Key = key;
    rcConfig cfg = {};
    int32 ledgeClimbCells = 0;
    if (const char* refusal = MakeRecastConfig(settings, cfg, ledgeClimbCells))
    {
        outError = std::string("the navigation mesh settings are refused: ") + refusal;
        return false;
    }
    if (geometry.OffMeshLinkCount > 0 && !geometry.OffMeshLinks)
    {
        outError = "off-mesh link count is non-zero but no descriptors were supplied";
        return false;
    }
    if (!geometry.Vertices || geometry.VertexCount == 0 || !geometry.Indices || geometry.TriangleCount == 0)
    {
        if (geometry.OffMeshLinkCount > 0)
        {
            outError = "off-mesh links require walkable geometry in the tile";
            return false;
        }
        return true;
    }
    if (geometry.OffMeshLinkCount > kMaxPolygonsPerTile)
    {
        outError = "the tile has more off-mesh links than a tile can hold";
        return false;
    }
    std::vector<float32> offMeshVerts;
    std::vector<float32> offMeshRadii;
    std::vector<uint16> offMeshFlags;
    std::vector<uint8> offMeshAreas;
    std::vector<uint8> offMeshDirs;
    std::vector<uint32> offMeshUserIds;
    if (geometry.OffMeshLinkCount > 0)
    {
        const size_t linkCount = static_cast<size_t>(geometry.OffMeshLinkCount);
        offMeshVerts.reserve(linkCount * 6);
        offMeshRadii.reserve(linkCount);
        offMeshFlags.reserve(linkCount);
        offMeshAreas.reserve(linkCount);
        offMeshDirs.reserve(linkCount);
        offMeshUserIds.reserve(linkCount);
        for (uint32 i = 0; i < geometry.OffMeshLinkCount; ++i)
        {
            const OffMeshLink& link = geometry.OffMeshLinks[i];
            if (const char* reason = ValidateOffMeshLink(link))
            {
                outError = std::string("off-mesh link ") + std::to_string(i) + " refused: " + reason;
                return false;
            }
            uint32 packedId = 0;
            if (!PackOffMeshUserId(link.Type, link.UserId, packedId))
            {
                outError = std::string("off-mesh link ") + std::to_string(i) + " refused: could not pack type and user id";
                return false;
            }
            offMeshVerts.push_back(link.Start.x);
            offMeshVerts.push_back(link.Start.y);
            offMeshVerts.push_back(link.Start.z);
            offMeshVerts.push_back(link.End.x);
            offMeshVerts.push_back(link.End.y);
            offMeshVerts.push_back(link.End.z);
            offMeshRadii.push_back(link.Radius);
            offMeshFlags.push_back(link.Flags);
            offMeshAreas.push_back(link.Area);
            offMeshDirs.push_back(link.Bidirectional ? static_cast<uint8>(DT_OFFMESH_CON_BIDIR) : uint8{0});
            offMeshUserIds.push_back(packedId);
        }
    }

    Mathematics::Vector3 geometryMin;
    Mathematics::Vector3 geometryMax;
    rcCalcBounds(geometry.Vertices, static_cast<int32>(geometry.VertexCount), geometryMin.v, geometryMax.v);
    float32 minX = 0.0f, minZ = 0.0f, maxX = 0.0f, maxZ = 0.0f;
    GetTileBounds(settings, key.X, key.Z, minX, minZ, maxX, maxZ);
    const float32 border = static_cast<float32>(cfg.borderSize) * cfg.cs;
    cfg.bmin[0] = minX - border;
    cfg.bmin[1] = geometryMin.y;
    cfg.bmin[2] = minZ - border;
    cfg.bmax[0] = maxX + border;
    cfg.bmax[1] = geometryMax.y;
    cfg.bmax[2] = maxZ + border;

    rcContext ctx(false);
    TileBuildScratch scratch;
    scratch.Heightfield = rcAllocHeightfield();
    if (!scratch.Heightfield ||
        !rcCreateHeightfield(&ctx, *scratch.Heightfield, cfg.width, cfg.height, cfg.bmin, cfg.bmax, cfg.cs, cfg.ch))
    {
        outError = "Recast could not allocate the tile's heightfield";
        return false;
    }

    const int32 triCount = static_cast<int32>(geometry.TriangleCount);
    const auto* indices = reinterpret_cast<const int32*>(geometry.Indices);
    std::vector<uint8> triAreas(static_cast<size_t>(triCount), 0);
    rcMarkWalkableTriangles(&ctx, cfg.walkableSlopeAngle, geometry.Vertices, static_cast<int32>(geometry.VertexCount),
                            indices, triCount, triAreas.data());
    if (!rcRasterizeTriangles(&ctx, geometry.Vertices, static_cast<int32>(geometry.VertexCount), indices,
                              triAreas.data(), triCount, *scratch.Heightfield, cfg.walkableClimb))
    {
        outError = "Recast could not rasterize the tile's triangles";
        return false;
    }

    rcFilterLowHangingWalkableObstacles(&ctx, cfg.walkableClimb, *scratch.Heightfield);
    rcFilterLedgeSpans(&ctx, cfg.walkableHeight, ledgeClimbCells, *scratch.Heightfield);
    rcFilterWalkableLowHeightSpans(&ctx, cfg.walkableHeight, *scratch.Heightfield);

    scratch.Compact = rcAllocCompactHeightfield();
    if (!scratch.Compact ||
        !rcBuildCompactHeightfield(&ctx, cfg.walkableHeight, cfg.walkableClimb, *scratch.Heightfield,
                                   *scratch.Compact))
    {
        outError = "Recast could not compact the tile's heightfield";
        return false;
    }
    rcFreeHeightField(scratch.Heightfield);
    scratch.Heightfield = nullptr;

    // Carves are cut before erosion, so the agent keeps its radius from them as from a wall.
    for (uint32 i = 0; i < geometry.CarveCount; ++i)
    {
        const CarvePrism& carve = geometry.Carves[i];
        rcMarkConvexPolyArea(&ctx, carve.Points, static_cast<int32>(carve.PointCount), carve.MinY, carve.MaxY,
                             RC_NULL_AREA, *scratch.Compact);
    }

    if (!rcErodeWalkableArea(&ctx, cfg.walkableRadius, *scratch.Compact) ||
        !rcBuildDistanceField(&ctx, *scratch.Compact) ||
        !rcBuildRegions(&ctx, *scratch.Compact, cfg.borderSize, cfg.minRegionArea, cfg.mergeRegionArea))
    {
        outError = "Recast could not partition the tile into regions";
        return false;
    }

    scratch.Contours = rcAllocContourSet();
    if (!scratch.Contours ||
        !rcBuildContours(&ctx, *scratch.Compact, cfg.maxSimplificationError, cfg.maxEdgeLen, *scratch.Contours))
    {
        outError = "Recast could not trace the tile's contours";
        return false;
    }

    scratch.PolyMesh = rcAllocPolyMesh();
    if (!scratch.PolyMesh || !rcBuildPolyMesh(&ctx, *scratch.Contours, cfg.maxVertsPerPoly, *scratch.PolyMesh))
    {
        outError = "Recast could not build the tile's polygons";
        return false;
    }
    scratch.DetailMesh = rcAllocPolyMeshDetail();
    if (!scratch.DetailMesh || !rcBuildPolyMeshDetail(&ctx, *scratch.PolyMesh, *scratch.Compact,
                                                     cfg.detailSampleDist, cfg.detailSampleMaxError,
                                                     *scratch.DetailMesh))
    {
        outError = "Recast could not build the tile's detail mesh";
        return false;
    }

    rcPolyMesh& polyMesh = *scratch.PolyMesh;
    if (polyMesh.npolys == 0)
        return true;
    if (static_cast<uint64>(polyMesh.npolys) + static_cast<uint64>(geometry.OffMeshLinkCount) > kMaxPolygonsPerTile)
    {
        outError = "the tile has " + std::to_string(polyMesh.npolys) + " polygons and " +
                   std::to_string(geometry.OffMeshLinkCount) + " off-mesh links, and a tile holds " +
                   std::to_string(kMaxPolygonsPerTile) + ": raise Cell Size or reduce off-mesh links";
        return false;
    }
    for (int32 i = 0; i < polyMesh.npolys; ++i)
        polyMesh.flags[i] = 1;

    dtNavMeshCreateParams params = {};
    params.verts = polyMesh.verts;
    params.vertCount = polyMesh.nverts;
    params.polys = polyMesh.polys;
    params.polyAreas = polyMesh.areas;
    params.polyFlags = polyMesh.flags;
    params.polyCount = polyMesh.npolys;
    params.nvp = polyMesh.nvp;
    params.detailMeshes = scratch.DetailMesh->meshes;
    params.detailVerts = scratch.DetailMesh->verts;
    params.detailVertsCount = scratch.DetailMesh->nverts;
    params.detailTris = scratch.DetailMesh->tris;
    params.detailTriCount = scratch.DetailMesh->ntris;
    if (geometry.OffMeshLinkCount > 0)
    {
        params.offMeshConVerts = offMeshVerts.data();
        params.offMeshConRad = offMeshRadii.data();
        params.offMeshConFlags = offMeshFlags.data();
        params.offMeshConAreas = offMeshAreas.data();
        params.offMeshConDir = offMeshDirs.data();
        params.offMeshConUserID = offMeshUserIds.data();
        params.offMeshConCount = static_cast<int32>(geometry.OffMeshLinkCount);
    }
    params.walkableHeight = settings.AgentHeight;
    params.walkableRadius = settings.AgentRadius;
    params.walkableClimb = CellClimbFor(settings);
    params.tileX = key.X;
    params.tileY = key.Z;
    params.tileLayer = 0;
    rcVcopy(params.bmin, polyMesh.bmin);
    rcVcopy(params.bmax, polyMesh.bmax);
    params.cs = cfg.cs;
    params.ch = cfg.ch;
    params.buildBvTree = true;

    uint8* navData = nullptr;
    int32 navDataSize = 0;
    if (!dtCreateNavMeshData(&params, &navData, &navDataSize))
    {
        outError = "Detour refused the tile's polygons";
        return false;
    }
    dtMeshHeader builtHeader{};
    if (navDataSize >= static_cast<int32>(sizeof(dtMeshHeader)))
        std::memcpy(&builtHeader, navData, sizeof(builtHeader));
    outTile.Data.assign(navData, navData + navDataSize);
    outTile.PolygonCount = builtHeader.polyCount > 0 ? static_cast<uint32>(builtHeader.polyCount)
                                                     : static_cast<uint32>(polyMesh.npolys);
    dtFree(navData);
    return true;
}

bool DetourNavMap::AddTile(const NavMeshTileData& tile, std::string* outRefusal)
{
    if (outRefusal)
        outRefusal->clear();
    if (!IsBuilt())
        return RefuseTileReplacement(outRefusal, "The navigation mesh is not initialized");
    if (!tile.Data.empty())
        if (const char* refusal = RefuseTileData(tile))
            return RefuseTileReplacement(outRefusal, refusal);

    // All host and Detour allocations precede removal. The metadata copy also protects an
    // input borrowed from the stored tile; publication uses a no-allocation swap.
    NavMeshTileData staged = tile;
    static_assert(std::is_nothrow_swappable_v<NavMeshTileData>);
    dtNavMesh& navMesh = *m_Impl->NavMesh;
    const dtTileRef oldRef = navMesh.getTileRefAt(staged.Key.X, staged.Key.Z, 0);
    if (!staged.Data.empty() && m_Impl->FreeSlots.empty() && oldRef == 0)
        return RefuseTileReplacement(outRefusal, "The navigation tile pool is full");

    std::unique_ptr<uint8, decltype(&dtFree)> candidate(nullptr, dtFree);
    std::unique_ptr<uint8, decltype(&dtFree)> backup(nullptr, dtFree);
    int32 backupBytes = 0;
    if (!staged.Data.empty())
    {
        candidate.reset(static_cast<uint8*>(dtAlloc(staged.Data.size(), DT_ALLOC_PERM)));
        if (!candidate)
            return RefuseTileReplacement(outRefusal, "Not enough memory for the replacement navigation tile");
        std::memcpy(candidate.get(), staged.Data.data(), staged.Data.size());
        if (oldRef != 0)
        {
            const dtMeshTile* oldTile = navMesh.getTileByRef(oldRef);
            backupBytes = oldTile->dataSize;
            backup.reset(static_cast<uint8*>(dtAlloc(static_cast<size_t>(backupBytes), DT_ALLOC_PERM)));
            if (!backup)
                return RefuseTileReplacement(outRefusal, "Not enough memory to preserve the current navigation tile");
            // Live bytes retain runtime area and flag edits that the authored copy does not hold.
            std::memcpy(backup.get(), oldTile->data, static_cast<size_t>(backupBytes));
        }
    }

    const bool inserted = !m_Impl->Tiles.Contains(staged.Key);
    NavMeshTileData& metadata = m_Impl->Tiles.GetOrInsert(staged.Key);
    try
    {
        if (oldRef != 0)
            m_Impl->FreeSlots.push_back(static_cast<int32>(navMesh.decodePolyIdTile(oldRef)));
    }
    catch (...)
    {
        if (inserted)
            m_Impl->Tiles.Erase(staged.Key);
        throw;
    }
    if (oldRef != 0 && dtStatusFailed(navMesh.removeTile(oldRef, nullptr, nullptr)))
    {
        m_Impl->FreeSlots.pop_back();
        if (inserted)
            m_Impl->Tiles.Erase(staged.Key);
        return RefuseTileReplacement(outRefusal, "Detour could not remove the current navigation tile");
    }
    if (staged.Data.empty())
    {
        // No walkable area: Detour holds nothing, the map keeps the key and the content hash.
        std::swap(metadata, staged);
        if (oldRef != 0)
            m_Impl->DebugMeshDirty = true;
        return true;
    }

    // The FIFO includes the old slot only after every previously vacant slot. Detour's current
    // salt belongs to the new publication; a failed insertion restores the exact old reference.
    const int32 slot = m_Impl->FreeSlots.front();
    const dtMeshTile* slotTile = static_cast<const dtNavMesh&>(navMesh).getTile(slot);
    const dtTileRef slotRef = navMesh.encodePolyId(slotTile->salt, static_cast<uint32>(slot), 0);
    const dtStatus added = navMesh.addTile(candidate.get(), static_cast<int32>(staged.Data.size()),
                                         DT_TILE_FREE_DATA, slotRef, nullptr);
    if (dtStatusFailed(added))
    {
        if (oldRef != 0)
        {
            const dtStatus restored = navMesh.addTile(backup.get(), backupBytes, DT_TILE_FREE_DATA, oldRef, nullptr);
            if (dtStatusFailed(restored))
            {
                Logger::Log::Error("Detour could not restore navigation tile ({}, {}) after refusing its replacement",
                                   staged.Key.X, staged.Key.Z);
                std::terminate();
            }
            backup.release();
            m_Impl->FreeSlots.pop_back();
        }
        if (inserted)
            m_Impl->Tiles.Erase(staged.Key);
        return RefuseTileReplacement(outRefusal, "Detour refused the replacement navigation tile");
    }
    candidate.release();
    m_Impl->FreeSlots.pop_front();
    std::swap(metadata, staged);
    m_Impl->DebugMeshDirty = true;
    return true;
}

bool DetourNavMap::RemoveTile(const NavTileKey& key)
{
    if (!IsBuilt())
        return false;
    dtNavMesh& navMesh = *m_Impl->NavMesh;
    const dtTileRef ref = navMesh.getTileRefAt(key.X, key.Z, 0);
    if (ref)
    {
        if (dtStatusFailed(navMesh.removeTile(ref, nullptr, nullptr)))
            return false;
        m_Impl->FreeSlots.push_back(static_cast<int32>(navMesh.decodePolyIdTile(ref)));
        m_Impl->DebugMeshDirty = true;
    }
    return m_Impl->Tiles.Erase(key) || ref != 0;
}

uint32 DetourNavMap::GetTileCount() const
{
    if (!IsBuilt())
        return 0;
    const dtNavMesh* navMesh = m_Impl->NavMesh;
    uint32 count = 0;
    for (int32 i = 0; i < navMesh->getMaxTiles(); ++i)
    {
        const dtMeshTile* tile = navMesh->getTile(i);
        if (tile && tile->header)
            ++count;
    }
    return count;
}

uint32 DetourNavMap::GetPolygonCount() const
{
    if (!IsBuilt())
        return 0;
    const dtNavMesh* navMesh = m_Impl->NavMesh;
    uint32 count = 0;
    for (int32 i = 0; i < navMesh->getMaxTiles(); ++i)
    {
        const dtMeshTile* tile = navMesh->getTile(i);
        if (tile && tile->header)
            count += static_cast<uint32>(tile->header->polyCount);
    }
    return count;
}

uint32 DetourNavMap::GetOffMeshLinkCount() const
{
    if (!IsBuilt())
        return 0;
    const dtNavMesh* navMesh = m_Impl->NavMesh;
    uint32 count = 0;
    for (int32 i = 0; i < navMesh->getMaxTiles(); ++i)
    {
        const dtMeshTile* tile = navMesh->getTile(i);
        if (tile && tile->header)
            count += static_cast<uint32>(tile->header->offMeshConCount);
    }
    return count;
}

void DetourNavMap::CopyOffMeshLinks(std::vector<OffMeshLink>& outLinks) const
{
    outLinks.clear();
    if (!IsBuilt())
        return;
    const dtNavMesh* navMesh = m_Impl->NavMesh;
    for (int32 i = 0; i < navMesh->getMaxTiles(); ++i)
    {
        const dtMeshTile* tile = navMesh->getTile(i);
        if (!tile || !tile->header || !tile->offMeshCons)
            continue;
        for (int32 c = 0; c < tile->header->offMeshConCount; ++c)
        {
            const dtOffMeshConnection& con = tile->offMeshCons[c];
            OffMeshLink link;
            link.Start = Mathematics::Vector3(con.pos[0], con.pos[1], con.pos[2]);
            link.End = Mathematics::Vector3(con.pos[3], con.pos[4], con.pos[5]);
            link.Radius = con.rad;
            link.Bidirectional = (con.flags & DT_OFFMESH_CON_BIDIR) != 0;
            if (static_cast<int32>(con.poly) < tile->header->polyCount)
            {
                const dtPoly& poly = tile->polys[con.poly];
                link.Flags = poly.flags;
                link.Area = poly.getArea();
            }
            UnpackOffMeshUserId(con.userId, link.Type, link.UserId);
            outLinks.push_back(link);
        }
    }
}

uint64 DetourNavMap::GetTileDataBytes() const
{
    if (!IsBuilt())
        return 0;
    const dtNavMesh* navMesh = m_Impl->NavMesh;
    uint64 bytes = 0;
    for (int32 i = 0; i < navMesh->getMaxTiles(); ++i)
    {
        const dtMeshTile* tile = navMesh->getTile(i);
        if (tile && tile->header)
            bytes += static_cast<uint64>(tile->dataSize);
    }
    return bytes;
}

void DetourNavMap::CopyTiles(std::vector<NavMeshTileData>& out) const
{
    out.clear();
    if (!IsBuilt())
        return;
    out.reserve(m_Impl->Tiles.Size());
    for (const auto& [key, tile] : m_Impl->Tiles)
        out.push_back(tile);
}

PathStatus DetourNavMap::FindPath(const PathRequest& request, PathBuffer& pathBuffer, PathHandle& outPath) const
{
    return FindPath(request, pathBuffer, outPath, m_Impl->PathTraversals);
}

PathStatus DetourNavMap::FindPath(const PathRequest& request, PathBuffer& pathBuffer, PathHandle& outPath,
                                  std::vector<OffMeshLinkTraversal>& outTraversals) const
{
    outTraversals.clear();
    if (!IsBuilt())
        return PathStatus::Failed;

    const Mathematics::Vector3 startPos = m_Impl->Chart.ToChart(request.Start);
    const Mathematics::Vector3 endPos = m_Impl->Chart.ToChart(request.End);
    const Mathematics::Vector3 extent(request.AgentRadius * 4.0f, request.AgentHeight, request.AgentRadius * 4.0f);

    dtPolyRef startRef = 0, endRef = 0;
    Mathematics::Vector3 nearestStartPos;
    Mathematics::Vector3 nearestEndPos;

    dtStatus status = m_Impl->NavQuery->findNearestPoly(startPos.v, extent.v, &m_Impl->Filter,
                                                         &startRef, nearestStartPos.v);
    if (dtStatusFailed(status) || startRef == 0)
        return PathStatus::Failed;

    status = m_Impl->NavQuery->findNearestPoly(endPos.v, extent.v, &m_Impl->Filter,
                                                &endRef, nearestEndPos.v);
    if (dtStatusFailed(status) || endRef == 0)
        return PathStatus::Failed;

    std::vector<dtPolyRef>& pathPolys = m_Impl->PathPolys;
    pathPolys.resize(kQueryNodePool);
    int32 pathPolyCount = 0;
    const dtStatus findPathStatus = m_Impl->NavQuery->findPath(
        startRef, endRef, nearestStartPos.v, nearestEndPos.v,
        &m_Impl->Filter, pathPolys.data(), &pathPolyCount, kQueryNodePool);
    if (dtStatusFailed(findPathStatus) || pathPolyCount == 0)
        return PathStatus::Failed;

    // Off-mesh connections can contribute both entry and exit waypoints, so budget 2 per polygon plus endpoints.
    const int32 maxStraightPathPoints = pathPolyCount * 2 + 2;
    std::vector<float32>& straightPath = m_Impl->StraightPath;
    std::vector<uint8>& straightPathFlags = m_Impl->StraightPathFlags;
    std::vector<dtPolyRef>& straightPathRefs = m_Impl->StraightPathRefs;
    straightPath.resize(static_cast<std::size_t>(maxStraightPathPoints) * 3);
    straightPathFlags.resize(static_cast<std::size_t>(maxStraightPathPoints));
    straightPathRefs.resize(static_cast<std::size_t>(maxStraightPathPoints));
    int32 straightPathCount = 0;
    const dtStatus straightStatus = m_Impl->NavQuery->findStraightPath(
        nearestStartPos.v, nearestEndPos.v, pathPolys.data(), pathPolyCount, straightPath.data(),
        straightPathFlags.data(), straightPathRefs.data(), &straightPathCount, maxStraightPathPoints);
    if (dtStatusFailed(straightStatus) || straightPathCount == 0)
        return PathStatus::Failed;

    std::vector<Mathematics::WorldPosition>& points = m_Impl->PathPoints;
    points.resize(static_cast<std::size_t>(straightPathCount));
    for (int32 i = 0; i < straightPathCount; ++i)
        points[i] = m_Impl->ToWorld(&straightPath[i * 3]);

    // Extract off-mesh link traversal metadata using the straight path vertex flags and polygon refs.
    std::vector<OffMeshLinkTraversal> localTraversals;
    int32 polyCursor = 0;
    for (int32 i = 0; i < straightPathCount; ++i)
    {
        if ((straightPathFlags[static_cast<std::size_t>(i)] & DT_STRAIGHTPATH_OFFMESH_CONNECTION) == 0)
            continue;
        const dtPolyRef offMeshRef = straightPathRefs[static_cast<std::size_t>(i)];
        const dtOffMeshConnection* con = m_Impl->NavMesh->getOffMeshConnectionByRef(offMeshRef);
        if (!con)
            continue;

        dtPolyRef prevRef = 0;
        for (int32 p = polyCursor; p < pathPolyCount; ++p)
        {
            if (pathPolys[static_cast<std::size_t>(p)] == offMeshRef)
            {
                prevRef = (p > 0) ? pathPolys[static_cast<std::size_t>(p - 1)] : 0;
                polyCursor = p + 1;
                break;
            }
        }

        float32 linkStart[3]{con->pos[0], con->pos[1], con->pos[2]};
        float32 linkEnd[3]{con->pos[3], con->pos[4], con->pos[5]};
        if (prevRef != 0)
        {
            float32 epStart[3]{};
            float32 epEnd[3]{};
            if (dtStatusSucceed(m_Impl->NavMesh->getOffMeshConnectionPolyEndPoints(prevRef, offMeshRef, epStart, epEnd)))
            {
                std::memcpy(linkStart, epStart, sizeof(linkStart));
                std::memcpy(linkEnd, epEnd, sizeof(linkEnd));
            }
        }

        const Mathematics::Vector3 startVec(linkStart[0], linkStart[1], linkStart[2]);
        const Mathematics::Vector3 authoredA(con->pos[0], con->pos[1], con->pos[2]);
        const Mathematics::Vector3 authoredB(con->pos[3], con->pos[4], con->pos[5]);
        const bool forward = (startVec - authoredA).LengthSquared() <= (startVec - authoredB).LengthSquared();

        OffMeshLinkTraversal traversal;
        traversal.WaypointIndex = static_cast<uint32>(i);
        UnpackOffMeshUserId(con->userId, traversal.Type, traversal.UserId);
        traversal.Start = m_Impl->ToWorld(linkStart);
        traversal.End = m_Impl->ToWorld(linkEnd);
        traversal.Forward = forward;
        localTraversals.push_back(traversal);
    }

    outPath = pathBuffer.AllocatePath(points.data(), static_cast<uint32>(points.size()));
    if (!localTraversals.empty())
        pathBuffer.SetTraversals(outPath, localTraversals);
    if (&outTraversals != &m_Impl->PathTraversals)
        outTraversals = std::move(localTraversals);

    // Partial: the search did not reach the end polygon, or a buffer cut the path short of it.
    const bool isPartial = dtStatusDetail(findPathStatus, DT_PARTIAL_RESULT) ||
                           dtStatusDetail(findPathStatus, DT_BUFFER_TOO_SMALL) ||
                           dtStatusDetail(straightStatus, DT_BUFFER_TOO_SMALL);
    return isPartial ? PathStatus::Partial : PathStatus::Complete;
}

bool DetourNavMap::IsPointNavigable(const Mathematics::WorldPosition& point, float32 radius) const
{
    if (!IsBuilt())
        return false;

    const Mathematics::Vector3 pos = m_Impl->Chart.ToChart(point);
    const Mathematics::Vector3 extent(radius, radius * 2.0f, radius);

    dtPolyRef ref = 0;
    Mathematics::Vector3 nearestPos;
    dtStatus status = m_Impl->NavQuery->findNearestPoly(pos.v, extent.v, &m_Impl->Filter, &ref, nearestPos.v);
    if (dtStatusFailed(status) || ref == 0)
        return false;

    // Check XZ distance to nearest navigable point (height is checked separately
    // with a more generous tolerance since navmesh Y can differ from query Y due
    // to terrain slope within a polygon).
    const float32 dx = nearestPos.x - pos.x;
    const float32 dz = nearestPos.z - pos.z;
    const float32 distXZSq = dx * dx + dz * dz;
    const float32 dy = std::abs(nearestPos.y - pos.y);
    return distXZSq <= radius * radius && dy <= radius * 2.0f;
}

bool DetourNavMap::GetClosestNavigablePoint(const Mathematics::WorldPosition& point, float32 searchRadius,
                                             Mathematics::WorldPosition& outPoint) const
{
    if (!IsBuilt())
        return false;

    const Mathematics::Vector3 pos = m_Impl->Chart.ToChart(point);
    const Mathematics::Vector3 extent(searchRadius, searchRadius, searchRadius);

    dtPolyRef ref = 0;
    Mathematics::Vector3 nearestPos;
    dtStatus status = m_Impl->NavQuery->findNearestPoly(pos.v, extent.v, &m_Impl->Filter, &ref, nearestPos.v);
    if (dtStatusFailed(status) || ref == 0)
        return false;

    // Reject results outside the requested search radius in the XZ plane
    // (Detour's extent is an AABB, so corner results can exceed the radius).
    const float32 dx = nearestPos.x - pos.x;
    const float32 dz = nearestPos.z - pos.z;
    if (dx * dx + dz * dz > searchRadius * searchRadius)
        return false;

    outPoint = m_Impl->ToWorld(nearestPos.v);
    return true;
}

// NOTE: The start position is snapped to the nearest point on the navmesh via
// findNearestPoly before the raycast is performed. This means the actual ray
// origin may differ from `start` if the start is off-mesh.
// The returned hit point is along the snapped ray, not the original ray.
// Callers that need the exact ray origin should verify the start is on the
// navmesh (e.g., via IsPointNavigable) before calling Raycast.
bool DetourNavMap::Raycast(const Mathematics::WorldPosition& start, const Mathematics::WorldPosition& end,
                           Mathematics::WorldPosition& outHit) const
{
    if (!IsBuilt())
        return false;

    const Mathematics::Vector3 startPos = m_Impl->Chart.ToChart(start);
    const Mathematics::Vector3 endPos = m_Impl->Chart.ToChart(end);

    dtPolyRef startRef = 0;
    Mathematics::Vector3 nearestPos;
    dtStatus status = m_Impl->NavQuery->findNearestPoly(startPos.v, kPolySearchExtent.v,
                                                         &m_Impl->Filter, &startRef, nearestPos.v);
    if (dtStatusFailed(status) || startRef == 0)
        return false;

    float32 t = 0.0f;
    Mathematics::Vector3 hitNormal;
    dtPolyRef pathPolys[kMaxRaycastPolys];
    int32 pathPolyCount = 0;

    status = m_Impl->NavQuery->raycast(startRef, nearestPos.v, endPos.v, &m_Impl->Filter,
                                        &t, hitNormal.v, pathPolys, &pathPolyCount, kMaxRaycastPolys);
    if (dtStatusFailed(status))
        return false;

    if (t >= 1.0f)
        return false; // No hit, ray reached end

    const Mathematics::Vector3 hit = Mathematics::Lerp(nearestPos, endPos, t);
    outHit = m_Impl->ToWorld(hit.v);
    return true;
}

uint32 DetourNavMap::GetDebugVertexCount() const
{
    m_Impl->RefreshDebugMesh();
    return static_cast<uint32>(m_Impl->DebugVertices.size() / 3);
}

uint32 DetourNavMap::GetDebugTriangleCount() const
{
    m_Impl->RefreshDebugMesh();
    return static_cast<uint32>(m_Impl->DebugIndices.size() / 3);
}

const float32* DetourNavMap::GetDebugVertices() const
{
    m_Impl->RefreshDebugMesh();
    return m_Impl->DebugVertices.empty() ? nullptr : m_Impl->DebugVertices.data();
}

uint32 DetourNavMap::GetDebugBoundaryEdgeCount() const
{
    m_Impl->RefreshDebugMesh();
    return static_cast<uint32>(m_Impl->DebugBoundaryIndices.size() / 2);
}

const uint32* DetourNavMap::GetDebugBoundaryIndices() const
{
    m_Impl->RefreshDebugMesh();
    return m_Impl->DebugBoundaryIndices.empty() ? nullptr : m_Impl->DebugBoundaryIndices.data();
}

uint64 DetourNavMap::GetDebugMeshVersion() const
{
    m_Impl->RefreshDebugMesh();
    return m_Impl->DebugMeshVersion;
}

const uint32* DetourNavMap::GetDebugIndices() const
{
    m_Impl->RefreshDebugMesh();
    return m_Impl->DebugIndices.empty() ? nullptr : m_Impl->DebugIndices.data();
}

void* DetourNavMap::GetDetourNavMesh() const
{
    return m_Impl ? m_Impl->NavMesh : nullptr;
}

void* DetourNavMap::GetDetourNavMeshQuery() const
{
    return m_Impl ? m_Impl->NavQuery : nullptr;
}

#else // !GE_PATHFINDING_BACKEND_DETOUR

struct DetourNavMap::Impl
{
};

DetourNavMap::DetourNavMap()
    : m_Impl(std::make_unique<Impl>())
{
}

DetourNavMap::~DetourNavMap() = default;
DetourNavMap::DetourNavMap(DetourNavMap&&) noexcept = default;
DetourNavMap& DetourNavMap::operator=(DetourNavMap&&) noexcept = default;

bool DetourNavMap::Initialize(const NavMeshSettings& /*settings*/, const NavMeshChart& /*chart*/)
{
    return false;
}

bool DetourNavMap::IsBuilt() const
{
    return false;
}

const NavMeshSettings& DetourNavMap::GetSettings() const
{
    static const NavMeshSettings kNone;
    return kNone;
}

const NavMeshChart& DetourNavMap::GetChart() const
{
    static const NavMeshChart kNone;
    return kNone;
}

float32 DetourNavMap::GetTileSize(const NavMeshSettings& settings)
{
    return static_cast<float32>(kNavMeshTileCells) * settings.CellSize;
}

void DetourNavMap::GetTileBounds(const NavMeshSettings& settings, int32 tileX, int32 tileZ, float32& outMinX,
                                 float32& outMinZ, float32& outMaxX, float32& outMaxZ)
{
    const float32 tileSize = GetTileSize(settings);
    outMinX = static_cast<float32>(tileX) * tileSize;
    outMinZ = static_cast<float32>(tileZ) * tileSize;
    outMaxX = outMinX + tileSize;
    outMaxZ = outMinZ + tileSize;
}

float32 DetourNavMap::GetTileBorder(const NavMeshSettings& /*settings*/)
{
    return 0.0f;
}

// No setting is at fault without the backend: refuse none, and let the bake fail where Initialize fails.
const char* DetourNavMap::RefuseSettings(const NavMeshSettings& /*settings*/)
{
    return nullptr;
}

bool DetourNavMap::BuildTile(const NavMeshSettings& /*settings*/, const NavTileKey& /*key*/,
                             const InputGeometry& /*geometry*/, NavMeshTileData& /*outTile*/, std::string& outError)
{
    outError = "the engine was built without the Recast/Detour backend";
    return false;
}

bool DetourNavMap::AddTile(const NavMeshTileData& /*tile*/, std::string* /*outRefusal*/)
{
    return false;
}

bool DetourNavMap::RemoveTile(const NavTileKey& /*key*/)
{
    return false;
}

uint32 DetourNavMap::GetTileCount() const
{
    return 0;
}

uint32 DetourNavMap::GetPolygonCount() const
{
    return 0;
}

uint32 DetourNavMap::GetOffMeshLinkCount() const
{
    return 0;
}

void DetourNavMap::CopyOffMeshLinks(std::vector<OffMeshLink>& outLinks) const
{
    outLinks.clear();
}

uint64 DetourNavMap::GetTileDataBytes() const
{
    return 0;
}

void DetourNavMap::CopyTiles(std::vector<NavMeshTileData>& out) const
{
    out.clear();
}

PathStatus DetourNavMap::FindPath(const PathRequest& /*request*/, PathBuffer& /*pathBuffer*/, PathHandle& /*outPath*/) const
{
    return PathStatus::Failed;
}

PathStatus DetourNavMap::FindPath(const PathRequest& /*request*/, PathBuffer& /*pathBuffer*/, PathHandle& /*outPath*/,
                                  std::vector<OffMeshLinkTraversal>& outTraversals) const
{
    outTraversals.clear();
    return PathStatus::Failed;
}

bool DetourNavMap::IsPointNavigable(const Mathematics::WorldPosition& /*point*/, float32 /*radius*/) const
{
    return false;
}

bool DetourNavMap::GetClosestNavigablePoint(const Mathematics::WorldPosition& /*point*/, float32 /*searchRadius*/,
                                             Mathematics::WorldPosition& /*outPoint*/) const
{
    return false;
}

bool DetourNavMap::Raycast(const Mathematics::WorldPosition& /*start*/, const Mathematics::WorldPosition& /*end*/,
                           Mathematics::WorldPosition& /*outHit*/) const
{
    return false;
}

uint32 DetourNavMap::GetDebugVertexCount() const
{
    return 0;
}

uint32 DetourNavMap::GetDebugTriangleCount() const
{
    return 0;
}

const float32* DetourNavMap::GetDebugVertices() const
{
    return nullptr;
}

const uint32* DetourNavMap::GetDebugIndices() const
{
    return nullptr;
}

uint64 DetourNavMap::GetDebugMeshVersion() const
{
    return 0;
}

uint32 DetourNavMap::GetDebugBoundaryEdgeCount() const
{
    return 0;
}

const uint32* DetourNavMap::GetDebugBoundaryIndices() const
{
    return nullptr;
}

void* DetourNavMap::GetDetourNavMesh() const
{
    return nullptr;
}

void* DetourNavMap::GetDetourNavMeshQuery() const
{
    return nullptr;
}

#endif // GE_PATHFINDING_BACKEND_DETOUR

} // namespace GameEngine::Pathfinding
