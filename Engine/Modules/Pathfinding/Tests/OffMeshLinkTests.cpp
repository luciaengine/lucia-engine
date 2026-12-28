#include <gtest/gtest.h>

#include "Pathfinding/DetourNavMap.h"
#include "Pathfinding/NavSurfaceFile.h"
#include "Pathfinding/PathBuffer.h"

#include <DetourCommon.h>
#include <DetourNavMesh.h>

#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Pathfinding;

namespace
{

struct MeshData
{
    std::vector<float32> Vertices;
    std::vector<uint32> Indices;

    void AddFlatQuad(float32 minX, float32 maxX, float32 minZ, float32 maxZ, float32 y)
    {
        const uint32 base = static_cast<uint32>(Vertices.size() / 3);
        const std::array<float32, 12> verts{
            minX, y, minZ,
            maxX, y, minZ,
            minX, y, maxZ,
            maxX, y, maxZ,
        };
        Vertices.insert(Vertices.end(), verts.begin(), verts.end());
        const std::array<uint32, 6> tris{base + 0, base + 2, base + 1, base + 1, base + 2, base + 3};
        Indices.insert(Indices.end(), tris.begin(), tris.end());
    }

    DetourNavMap::InputGeometry AsInput(const OffMeshLink* links = nullptr, uint32 linkCount = 0) const
    {
        DetourNavMap::InputGeometry input;
        input.Vertices = Vertices.data();
        input.VertexCount = static_cast<uint32>(Vertices.size() / 3);
        input.Indices = Indices.data();
        input.TriangleCount = static_cast<uint32>(Indices.size() / 3);
        input.OffMeshLinks = links;
        input.OffMeshLinkCount = linkCount;
        return input;
    }
};

NavMeshSettings MakeSettings()
{
    NavMeshSettings settings;
    settings.CellSize = 0.5f;
    settings.AgentRadius = 0.4f;
    settings.AgentHeight = 1.8f;
    settings.MaxSlope = 45.0f;
    settings.StepHeight = 0.4f;
    return settings;
}

NavMeshChart MakeChart(const NavMeshSettings& settings)
{
    NavMeshChart chart;
    chart.Id = 0;
    chart.Origin = Mathematics::WorldPosition{0.0, 0.0, 0.0};
    chart.Span = 2.0f * DetourNavMap::GetTileSize(settings);
    return chart;
}

struct TileOffsets
{
    dtMeshHeader Header{};
    size_t Polys = 0;
    size_t OffMeshCons = 0;
};

TileOffsets ComputeTileOffsets(const std::vector<uint8>& data)
{
    TileOffsets offsets;
    std::memcpy(&offsets.Header, data.data(), sizeof(dtMeshHeader));
    const dtMeshHeader& h = offsets.Header;
    const size_t headerSize = static_cast<size_t>(dtAlign4(sizeof(dtMeshHeader)));
    const size_t vertsSize = static_cast<size_t>(dtAlign4(sizeof(float) * 3 * h.vertCount));
    const size_t polysSize = static_cast<size_t>(dtAlign4(sizeof(dtPoly) * h.polyCount));
    const size_t linksSize = static_cast<size_t>(dtAlign4(sizeof(dtLink) * h.maxLinkCount));
    const size_t detailMeshesSize = static_cast<size_t>(dtAlign4(sizeof(dtPolyDetail) * h.detailMeshCount));
    const size_t detailVertsSize = static_cast<size_t>(dtAlign4(sizeof(float) * 3 * h.detailVertCount));
    const size_t detailTrisSize = static_cast<size_t>(dtAlign4(sizeof(unsigned char) * 4 * h.detailTriCount));
    const size_t bvTreeSize = static_cast<size_t>(dtAlign4(sizeof(dtBVNode) * h.bvNodeCount));
    offsets.Polys = headerSize + vertsSize;
    offsets.OffMeshCons = offsets.Polys + polysSize + linksSize + detailMeshesSize + detailVertsSize +
                          detailTrisSize + bvTreeSize;
    return offsets;
}

template <typename T, typename Fn>
NavMeshTileData MutateTile(const NavMeshTileData& source, size_t byteOffset, Fn&& mutate)
{
    NavMeshTileData copy = source;
    T value{};
    std::memcpy(&value, copy.Data.data() + byteOffset, sizeof(T));
    mutate(value);
    std::memcpy(copy.Data.data() + byteOffset, &value, sizeof(T));
    return copy;
}

} // namespace

TEST(OffMeshLinkTests, PackUnpackAndValidateCoverAllTypesAndBounds)
{
    const std::array<OffMeshLinkType, kOffMeshLinkTypeCount> types{
        OffMeshLinkType::Jump,
        OffMeshLinkType::Ladder,
        OffMeshLinkType::DropOff,
        OffMeshLinkType::Portal,
        OffMeshLinkType::Door,
    };
    for (uint32 i = 0; i < types.size(); ++i)
    {
        uint32 packed = 0;
        ASSERT_TRUE(PackOffMeshUserId(types[i], 100u + i, packed));
        OffMeshLinkType decodedType = OffMeshLinkType::Jump;
        uint32 decodedId = 0;
        ASSERT_TRUE(UnpackOffMeshUserId(packed, decodedType, decodedId));
        EXPECT_EQ(decodedType, types[i]);
        EXPECT_EQ(decodedId, 100u + i);
    }

    // Raw untyped Detour userId (marker bit clear) preserves its full value.
    OffMeshLinkType rawType = OffMeshLinkType::Door;
    uint32 rawId = 0;
    ASSERT_TRUE(UnpackOffMeshUserId(0x12345678u, rawType, rawId));
    EXPECT_EQ(rawType, OffMeshLinkType::Jump);
    EXPECT_EQ(rawId, 0x12345678u);

    // Invalid packed type (marker bit set, type == 7) is rejected.
    EXPECT_FALSE(UnpackOffMeshUserId(kOffMeshTypedUserIdFlag | (7u << kOffMeshTypeShift) | 42u, rawType, rawId));

    // Exceeding 28-bit packed id fails packing and validation.
    uint32 overflowPacked = 0;
    EXPECT_FALSE(PackOffMeshUserId(OffMeshLinkType::Portal, kMaxOffMeshLinkUserId + 1u, overflowPacked));

    OffMeshLink link;
    link.Start = Mathematics::Vector3(1.0f, 0.0f, 1.0f);
    link.End = Mathematics::Vector3(5.0f, 0.0f, 1.0f);
    EXPECT_EQ(ValidateOffMeshLink(link), nullptr);

    OffMeshLink badEndpoint = link;
    badEndpoint.End.y = std::numeric_limits<float32>::quiet_NaN();
    EXPECT_NE(ValidateOffMeshLink(badEndpoint), nullptr);

    OffMeshLink badRadius = link;
    badRadius.Radius = -0.1f;
    EXPECT_NE(ValidateOffMeshLink(badRadius), nullptr);

    OffMeshLink badArea = link;
    badArea.Area = 64u;
    EXPECT_NE(ValidateOffMeshLink(badArea), nullptr);

    OffMeshLink badType = link;
    badType.Type = static_cast<OffMeshLinkType>(kOffMeshLinkTypeCount);
    EXPECT_NE(ValidateOffMeshLink(badType), nullptr);

    OffMeshLink badUserId = link;
    badUserId.UserId = kMaxOffMeshLinkUserId + 1u;
    EXPECT_NE(ValidateOffMeshLink(badUserId), nullptr);
}

TEST(OffMeshLinkTests, BuildTileRejectsInvalidOffMeshLinkDescriptors)
{
    const NavMeshSettings settings = MakeSettings();
    const NavTileKey key{0, 0, 0};

    MeshData geometry;
    geometry.AddFlatQuad(1.0f, 12.0f, 1.0f, 12.0f, 0.0f);

    NavMeshTileData tile;
    std::string error;

    // Non-zero count with null pointer.
    EXPECT_FALSE(DetourNavMap::BuildTile(settings, key, geometry.AsInput(nullptr, 1), tile, error));
    EXPECT_FALSE(error.empty());

    // Off-mesh link without walkable geometry.
    OffMeshLink validLink;
    validLink.Start = Mathematics::Vector3(2.0f, 0.0f, 4.0f);
    validLink.End = Mathematics::Vector3(8.0f, 0.0f, 4.0f);
    DetourNavMap::InputGeometry emptyGeo;
    emptyGeo.OffMeshLinks = &validLink;
    emptyGeo.OffMeshLinkCount = 1;
    EXPECT_FALSE(DetourNavMap::BuildTile(settings, key, emptyGeo, tile, error));
    EXPECT_FALSE(error.empty());

    // Negative radius.
    OffMeshLink negRad = validLink;
    negRad.Radius = -1.0f;
    EXPECT_FALSE(DetourNavMap::BuildTile(settings, key, geometry.AsInput(&negRad, 1), tile, error));
    EXPECT_FALSE(error.empty());

    // Infinite endpoint.
    OffMeshLink infPos = validLink;
    infPos.Start.x = std::numeric_limits<float32>::infinity();
    EXPECT_FALSE(DetourNavMap::BuildTile(settings, key, geometry.AsInput(&infPos, 1), tile, error));
    EXPECT_FALSE(error.empty());
}

TEST(OffMeshLinkTests, BidirectionalJumpLinkBridgesGapAndEmitsTraversalMetadata)
{
    const NavMeshSettings settings = MakeSettings();
    const NavMeshChart chart = MakeChart(settings);

    // Two disjoint platforms inside tile (0, 0), separated by a 6 m gap along X.
    MeshData geometry;
    geometry.AddFlatQuad(2.0f, 10.0f, 4.0f, 16.0f, 0.0f);
    geometry.AddFlatQuad(16.0f, 24.0f, 4.0f, 16.0f, 0.0f);

    // Baseline without link cannot bridge the gap.
    {
        NavMeshTileData tileNoLink;
        std::string error;
        ASSERT_TRUE(DetourNavMap::BuildTile(settings, {0, 0, 0}, geometry.AsInput(), tileNoLink, error)) << error;
        DetourNavMap mapNoLink;
        ASSERT_TRUE(mapNoLink.Initialize(settings, chart));
        ASSERT_TRUE(mapNoLink.AddTile(tileNoLink));
        PathBuffer buffer;
        PathHandle handle;
        PathRequest req;
        req.Start = Mathematics::WorldPosition{5.0, 0.0, 10.0};
        req.End = Mathematics::WorldPosition{21.0, 0.0, 10.0};
        EXPECT_NE(mapNoLink.FindPath(req, buffer, handle), PathStatus::Complete);
    }

    OffMeshLink jumpLink;
    jumpLink.Start = Mathematics::Vector3(8.5f, 0.0f, 10.0f);
    jumpLink.End = Mathematics::Vector3(17.5f, 0.0f, 10.0f);
    jumpLink.Radius = 1.0f;
    jumpLink.Type = OffMeshLinkType::Jump;
    jumpLink.Bidirectional = true;
    jumpLink.UserId = 77u;

    NavMeshTileData tile;
    std::string error;
    ASSERT_TRUE(DetourNavMap::BuildTile(settings, {0, 0, 0}, geometry.AsInput(&jumpLink, 1), tile, error)) << error;

    DetourNavMap map;
    ASSERT_TRUE(map.Initialize(settings, chart));
    std::string refusal;
    ASSERT_TRUE(map.AddTile(tile, &refusal)) << refusal;
    EXPECT_EQ(map.GetOffMeshLinkCount(), 1u);

    // Forward traversal (Start -> End).
    PathBuffer buffer;
    PathHandle forwardPath;
    std::vector<OffMeshLinkTraversal> forwardTraversals;
    PathRequest forwardReq;
    forwardReq.Start = Mathematics::WorldPosition{4.0, 0.0, 10.0};
    forwardReq.End = Mathematics::WorldPosition{22.0, 0.0, 10.0};
    ASSERT_EQ(map.FindPath(forwardReq, buffer, forwardPath, forwardTraversals), PathStatus::Complete);
    ASSERT_EQ(forwardTraversals.size(), 1u);
    EXPECT_EQ(forwardTraversals[0].Type, OffMeshLinkType::Jump);
    EXPECT_EQ(forwardTraversals[0].UserId, 77u);
    EXPECT_TRUE(forwardTraversals[0].Forward);
    EXPECT_NEAR(forwardTraversals[0].Start.X, 8.5, 0.5);
    EXPECT_NEAR(forwardTraversals[0].End.X, 17.5, 0.5);
    EXPECT_LT(forwardTraversals[0].WaypointIndex, buffer.GetPointCount(forwardPath));

    // Traversal metadata is also stored on PathBuffer.
    std::vector<OffMeshLinkTraversal> bufferedTraversals;
    buffer.CopyTraversals(forwardPath, bufferedTraversals);
    ASSERT_EQ(bufferedTraversals.size(), 1u);
    EXPECT_EQ(bufferedTraversals[0].UserId, 77u);
    EXPECT_EQ(buffer.GetTraversalCount(forwardPath), 1u);

    // Reverse traversal (End -> Start) succeeds and marks Forward == false.
    PathHandle reversePath;
    std::vector<OffMeshLinkTraversal> reverseTraversals;
    PathRequest reverseReq = forwardReq;
    reverseReq.Start = forwardReq.End;
    reverseReq.End = forwardReq.Start;
    ASSERT_EQ(map.FindPath(reverseReq, buffer, reversePath, reverseTraversals), PathStatus::Complete);
    ASSERT_EQ(reverseTraversals.size(), 1u);
    EXPECT_EQ(reverseTraversals[0].Type, OffMeshLinkType::Jump);
    EXPECT_EQ(reverseTraversals[0].UserId, 77u);
    EXPECT_FALSE(reverseTraversals[0].Forward);
    EXPECT_NEAR(reverseTraversals[0].Start.X, 17.5, 0.5);
    EXPECT_NEAR(reverseTraversals[0].End.X, 8.5, 0.5);
}

TEST(OffMeshLinkTests, OneWayDropOffLinkAllowsOnlyStartToEnd)
{
    const NavMeshSettings settings = MakeSettings();
    const NavMeshChart chart = MakeChart(settings);

    MeshData geometry;
    geometry.AddFlatQuad(2.0f, 10.0f, 4.0f, 16.0f, 3.0f);
    geometry.AddFlatQuad(14.0f, 22.0f, 4.0f, 16.0f, 0.0f);

    OffMeshLink dropLink;
    dropLink.Start = Mathematics::Vector3(8.5f, 3.0f, 10.0f);
    dropLink.End = Mathematics::Vector3(15.5f, 0.0f, 10.0f);
    dropLink.Radius = 1.0f;
    dropLink.Type = OffMeshLinkType::DropOff;
    dropLink.Bidirectional = false;
    dropLink.UserId = 19u;

    NavMeshTileData tile;
    std::string error;
    ASSERT_TRUE(DetourNavMap::BuildTile(settings, {0, 0, 0}, geometry.AsInput(&dropLink, 1), tile, error)) << error;

    DetourNavMap map;
    ASSERT_TRUE(map.Initialize(settings, chart));
    ASSERT_TRUE(map.AddTile(tile, &error)) << error;

    PathBuffer buffer;
    PathHandle path;
    std::vector<OffMeshLinkTraversal> traversals;

    PathRequest down;
    down.Start = Mathematics::WorldPosition{4.0, 3.0, 10.0};
    down.End = Mathematics::WorldPosition{20.0, 0.0, 10.0};
    ASSERT_EQ(map.FindPath(down, buffer, path, traversals), PathStatus::Complete);
    ASSERT_EQ(traversals.size(), 1u);
    EXPECT_EQ(traversals[0].Type, OffMeshLinkType::DropOff);
    EXPECT_EQ(traversals[0].UserId, 19u);
    EXPECT_TRUE(traversals[0].Forward);

    PathRequest up = down;
    up.Start = down.End;
    up.End = down.Start;
    EXPECT_NE(map.FindPath(up, buffer, path, traversals), PathStatus::Complete);
}

TEST(OffMeshLinkTests, AddTileRefusesCorruptedOffMeshLinkDataAndPreservesLiveTile)
{
    const NavMeshSettings settings = MakeSettings();
    const NavMeshChart chart = MakeChart(settings);

    MeshData geometry;
    geometry.AddFlatQuad(2.0f, 10.0f, 4.0f, 16.0f, 0.0f);
    geometry.AddFlatQuad(16.0f, 24.0f, 4.0f, 16.0f, 0.0f);

    const std::array<OffMeshLink, 2> links{{
        {Mathematics::Vector3(8.5f, 0.0f, 7.0f), Mathematics::Vector3(17.5f, 0.0f, 7.0f), 1.0f,
         OffMeshLinkType::Jump, true, 1u, kDefaultOffMeshArea, 1u},
        {Mathematics::Vector3(8.5f, 0.0f, 13.0f), Mathematics::Vector3(17.5f, 0.0f, 13.0f), 1.0f,
         OffMeshLinkType::Ladder, true, 1u, kDefaultOffMeshArea, 2u},
    }};

    NavMeshTileData tile;
    std::string error;
    ASSERT_TRUE(DetourNavMap::BuildTile(settings, {0, 0, 0}, geometry.AsInput(links.data(), 2), tile, error)) << error;
    const TileOffsets offsets = ComputeTileOffsets(tile.Data);
    ASSERT_EQ(offsets.Header.offMeshConCount, 2);

    DetourNavMap map;
    ASSERT_TRUE(map.Initialize(settings, chart));
    ASSERT_TRUE(map.AddTile(tile, &error)) << error;
    const uint32 livePolys = map.GetPolygonCount();
    const uint32 liveLinks = map.GetOffMeshLinkCount();

    const auto expectRefused = [&](const NavMeshTileData& bad, const char* expected) {
        std::string refusal;
        EXPECT_FALSE(map.AddTile(bad, &refusal)) << expected;
        EXPECT_EQ(refusal, expected);
    };

    expectRefused(MutateTile<dtMeshHeader>(tile, 0, [](dtMeshHeader& h) { h.offMeshBase -= 1; }),
                  "the tile's header does not describe a tile this engine builds");

    expectRefused(MutateTile<dtPoly>(tile, offsets.Polys + sizeof(dtPoly) * offsets.Header.offMeshBase,
                                     [](dtPoly& p) { p.vertCount = 3; }),
                  "an off-mesh connection polygon of the tile is malformed");

    expectRefused(MutateTile<dtOffMeshConnection>(tile, offsets.OffMeshCons,
                                                  [&](dtOffMeshConnection& c) { c.poly = static_cast<unsigned short>(offsets.Header.polyCount); }),
                  "an off-mesh connection names a polygon it does not own");

    expectRefused(MutateTile<dtOffMeshConnection>(tile, offsets.OffMeshCons + sizeof(dtOffMeshConnection),
                                                  [&](dtOffMeshConnection& c) { c.poly = static_cast<unsigned short>(offsets.Header.offMeshBase); }),
                  "two off-mesh connections reference the same polygon");

    expectRefused(MutateTile<dtOffMeshConnection>(tile, offsets.OffMeshCons,
                                                  [](dtOffMeshConnection& c) { c.pos[1] = std::numeric_limits<float>::quiet_NaN(); }),
                  "an off-mesh connection endpoint is not finite");

    expectRefused(MutateTile<dtOffMeshConnection>(tile, offsets.OffMeshCons,
                                                  [](dtOffMeshConnection& c) { c.rad = -0.5f; }),
                  "an off-mesh connection radius is negative or not finite");

    expectRefused(MutateTile<dtOffMeshConnection>(tile, offsets.OffMeshCons,
                                                  [](dtOffMeshConnection& c) { c.flags = 0x02u; }),
                  "an off-mesh connection carries invalid direction flags");

    expectRefused(MutateTile<dtOffMeshConnection>(tile, offsets.OffMeshCons,
                                                  [](dtOffMeshConnection& c) {
                                                      c.userId = kOffMeshTypedUserIdFlag | (7u << kOffMeshTypeShift);
                                                  }),
                  "an off-mesh connection user id encodes an unknown link type");

    expectRefused(MutateTile<dtOffMeshConnection>(tile, offsets.OffMeshCons,
                                                  [](dtOffMeshConnection& c) { c.pos[0] += 0.25f; }),
                  "an off-mesh connection endpoint does not match its polygon vertices");

    EXPECT_EQ(map.GetPolygonCount(), livePolys);
    EXPECT_EQ(map.GetOffMeshLinkCount(), liveLinks);
}

TEST(OffMeshLinkTests, OffMeshLinksRoundTripThroughNavSurfaceFileAndCrossTiles)
{
    const NavMeshSettings settings = MakeSettings();
    const NavMeshChart chart = MakeChart(settings);
    const float32 tileSize = DetourNavMap::GetTileSize(settings); // 32 m

    // Tile (0, 0) ends at X=28, tile (1, 0) begins at X=36 (an 8 m gap across the tile boundary).
    MeshData leftGeo;
    leftGeo.AddFlatQuad(2.0f, 28.0f, 4.0f, 16.0f, 0.0f);
    MeshData rightGeo;
    rightGeo.AddFlatQuad(tileSize + 4.0f, tileSize + 24.0f, 4.0f, 16.0f, 0.0f);

    const std::array<OffMeshLink, 3> leftLinks{{
        {Mathematics::Vector3(26.5f, 0.0f, 10.0f), Mathematics::Vector3(tileSize + 5.5f, 0.0f, 10.0f), 1.5f,
         OffMeshLinkType::Portal, true, 1u, kDefaultOffMeshArea, 501u},
        {Mathematics::Vector3(6.0f, 0.0f, 7.0f), Mathematics::Vector3(12.0f, 0.0f, 7.0f), 0.75f,
         OffMeshLinkType::Door, false, 1u, kDefaultOffMeshArea, 502u},
        {Mathematics::Vector3(6.0f, 0.0f, 13.0f), Mathematics::Vector3(12.0f, 0.0f, 13.0f), 0.6f,
         OffMeshLinkType::Ladder, true, 1u, kDefaultOffMeshArea, 503u},
    }};

    NavMeshTileData leftTile;
    NavMeshTileData rightTile;
    std::string error;
    ASSERT_TRUE(DetourNavMap::BuildTile(settings, {0, 0, 0}, leftGeo.AsInput(leftLinks.data(), 3), leftTile, error)) << error;
    ASSERT_TRUE(DetourNavMap::BuildTile(settings, {0, 1, 0}, rightGeo.AsInput(), rightTile, error)) << error;

    // Serialize through NavSurfaceFile.
    NavSurfaceData surface;
    surface.Areas = DefaultNavSurfaceAreas();
    surface.FlagNames = DefaultNavSurfaceFlagNames();
    NavSurfaceProfile& profile = surface.Profiles.emplace_back();
    profile.Radius = settings.AgentRadius;
    profile.Height = settings.AgentHeight;
    profile.MaxSlope = settings.MaxSlope;
    profile.StepHeight = settings.StepHeight;
    NavSurfaceChart& surfaceChart = profile.Charts.emplace_back();
    surfaceChart.Chart = chart;
    surfaceChart.Tiles.push_back({0, 0, leftTile.PolygonCount, 1u, leftTile.Data});
    surfaceChart.Tiles.push_back({1, 0, rightTile.PolygonCount, 2u, rightTile.Data});

    std::vector<uint8> bytes;
    ASSERT_TRUE(WriteNavSurface(surface, bytes));
    NavSurfaceData loaded;
    ASSERT_TRUE(ReadNavSurface(bytes, loaded, error)) << error;
    ASSERT_EQ(loaded.Profiles.size(), 1u);
    ASSERT_EQ(loaded.Profiles[0].Charts.size(), 1u);

    DetourNavMap map;
    ASSERT_TRUE(map.Initialize(settings, chart));
    for (const NavSurfaceTile& t : loaded.Profiles[0].Charts[0].Tiles)
    {
        std::string refusal;
        ASSERT_TRUE(map.AddTile({{0, t.X, t.Z}, t.Data, t.PolygonCount, t.ContentHash}, &refusal)) << refusal;
    }

    EXPECT_EQ(map.GetOffMeshLinkCount(), 3u);
    std::vector<OffMeshLink> copiedLinks;
    map.CopyOffMeshLinks(copiedLinks);
    ASSERT_EQ(copiedLinks.size(), 3u);
    bool sawPortal = false;
    bool sawDoor = false;
    bool sawLadder = false;
    for (const OffMeshLink& link : copiedLinks)
    {
        if (link.UserId == 501u)
        {
            sawPortal = link.Type == OffMeshLinkType::Portal && link.Bidirectional;
        }
        else if (link.UserId == 502u)
        {
            sawDoor = link.Type == OffMeshLinkType::Door && !link.Bidirectional;
        }
        else if (link.UserId == 503u)
        {
            sawLadder = link.Type == OffMeshLinkType::Ladder && link.Bidirectional;
        }
    }
    EXPECT_TRUE(sawPortal);
    EXPECT_TRUE(sawDoor);
    EXPECT_TRUE(sawLadder);

    // Path crosses the tile seam via the Portal off-mesh link.
    PathBuffer buffer;
    PathHandle path;
    std::vector<OffMeshLinkTraversal> traversals;
    PathRequest req;
    req.Start = Mathematics::WorldPosition{10.0, 0.0, 10.0};
    req.End = Mathematics::WorldPosition{tileSize + 15.0, 0.0, 10.0};
    ASSERT_EQ(map.FindPath(req, buffer, path, traversals), PathStatus::Complete);
    ASSERT_EQ(traversals.size(), 1u);
    EXPECT_EQ(traversals[0].Type, OffMeshLinkType::Portal);
    EXPECT_EQ(traversals[0].UserId, 501u);
}
