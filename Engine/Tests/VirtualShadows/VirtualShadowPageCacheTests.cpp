#include "Engine/Rendering/VirtualShadows/VirtualShadowPageCache.h"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

namespace GameEngine::Engine::Renderer
{
namespace
{

constexpr VirtualShadowPage kSun{7, VirtualShadowLight::Directional, 3, 0, -17, 11};
constexpr VirtualShadowPage kSpot{7, VirtualShadowLight::Spot, 0, 1, 5, 9};
constexpr VirtualShadowPage kPoint{7, VirtualShadowLight::Point, 0, 1, 5, 9};

TEST(VirtualShadowPageCacheTests, AllLightFamiliesShareTilesWithoutAliasingTheirAddresses)
{
    VirtualShadowPageCache cache(9);
    auto sunNextLevel = kSun;
    ++sunNextLevel.Projection;
    auto pointAdjacentFace = kPoint;
    ++pointAdjacentFace.Projection;
    auto pointCoarse = kPoint;
    ++pointCoarse.Mip;
    auto distantSunPage = kSun;
    distantSunPage.X += int64_t{1} << 32;
    auto anotherSpot = kSpot;
    ++anotherSpot.LightId;
    auto anotherPoint = kPoint;
    ++anotherPoint.LightId;
    const std::array pages{kSun, kSpot, kPoint, sunNextLevel, pointAdjacentFace, pointCoarse,
                           distantSunPage, anotherSpot, anotherPoint, kPoint};

    const auto cold = cache.Plan(pages, 1, 0);
    ASSERT_EQ(cold.size(), 9u);
    std::set<uint32_t> tiles;
    for (const auto& row : cold)
    {
        EXPECT_TRUE(row.NeedsRender);
        EXPECT_TRUE(tiles.insert(row.Tile).second);
        EXPECT_TRUE(cache.MarkRendered(row));
    }
    const auto warm = cache.Plan(pages, 2, 0);
    ASSERT_EQ(warm.size(), cold.size());
    for (std::size_t index = 0; index < warm.size(); ++index)
    {
        EXPECT_EQ(warm[index].Page, cold[index].Page);
        EXPECT_EQ(warm[index].Tile, cold[index].Tile);
        EXPECT_FALSE(warm[index].NeedsRender);
    }
}

TEST(VirtualShadowPageCacheTests, CapacityProtectsRequestedPagesAndPrioritizesNewRequests)
{
    VirtualShadowPageCache cache(2);
    const auto warm = cache.Plan(std::array{kPoint}, 1, 0);
    ASSERT_EQ(warm.size(), 1u);
    ASSERT_TRUE(cache.MarkRendered(warm[0]));

    const auto saturated = cache.Plan(std::array{kSpot, kPoint, kSun}, 2, 1);
    ASSERT_EQ(saturated.size(), 3u);
    EXPECT_NE(saturated[0].Tile, kUnmappedShadowPage);
    EXPECT_EQ(saturated[1].Tile, warm[0].Tile);
    EXPECT_FALSE(saturated[1].NeedsRender);
    EXPECT_EQ(saturated[2].Tile, kUnmappedShadowPage);
}

TEST(VirtualShadowPageCacheTests, HigherPriorityPageCanReplaceAStillVisiblePageAfterRetirement)
{
    VirtualShadowPageCache cache(1);
    const auto low = cache.Plan(std::array{kPoint}, 1, 0);
    ASSERT_EQ(low.size(), 1u);
    ASSERT_TRUE(cache.MarkRendered(low[0]));

    const std::array demand{kSun, kPoint};
    const auto blocked = cache.Plan(demand, 2, 0);
    ASSERT_EQ(blocked.size(), 2u);
    EXPECT_EQ(blocked[0].Tile, kUnmappedShadowPage);
    EXPECT_EQ(blocked[1].Tile, kUnmappedShadowPage);

    const auto promoted = cache.Plan(demand, 3, 1);
    ASSERT_EQ(promoted.size(), 2u);
    EXPECT_EQ(promoted[0].Tile, low[0].Tile);
    EXPECT_TRUE(promoted[0].NeedsRender);
    EXPECT_EQ(promoted[1].Tile, kUnmappedShadowPage);
}

TEST(VirtualShadowPageCacheTests, EvictionWaitsForRetirementAndReusesTheLeastRecentTile)
{
    VirtualShadowPageCache cache(2);
    const auto spot = cache.Plan(std::array{kSpot}, 1, 0);
    const auto point = cache.Plan(std::array{kPoint}, 2, 0);
    ASSERT_EQ(spot.size(), 1u);
    ASSERT_EQ(point.size(), 1u);
    ASSERT_NE(spot[0].Tile, point[0].Tile);

    const auto blocked = cache.Plan(std::array{kSun}, 3, 0);
    ASSERT_EQ(blocked.size(), 1u);
    EXPECT_EQ(blocked[0].Tile, kUnmappedShadowPage);

    const auto reused = cache.Plan(std::array{kSun}, 4, 2);
    ASSERT_EQ(reused.size(), 1u);
    EXPECT_EQ(reused[0].Tile, spot[0].Tile);
    EXPECT_TRUE(reused[0].NeedsRender);
    EXPECT_FALSE(cache.MarkRendered(spot[0]));
    EXPECT_TRUE(cache.MarkRendered(reused[0]));
}

TEST(VirtualShadowPageCacheTests, InvalidationRejectsStaleSubmissionAndLeavesOtherLightsWarm)
{
    VirtualShadowPageCache cache(3);
    const std::array pages{kSun, kSpot, kPoint};
    const auto first = cache.Plan(pages, 1, 0);
    ASSERT_EQ(first.size(), 3u);
    for (const auto& row : first)
        ASSERT_TRUE(cache.MarkRendered(row));

    cache.MarkDirty(kSpot);
    const auto dirty = cache.Plan(pages, 2, 1);
    ASSERT_EQ(dirty.size(), 3u);
    EXPECT_TRUE(dirty[1].NeedsRender);
    cache.InvalidateLight(VirtualShadowLight::Spot, kSpot.LightId);
    EXPECT_FALSE(cache.MarkRendered(dirty[1]));

    const auto retry = cache.Plan(pages, 3, 2);
    ASSERT_EQ(retry.size(), 3u);
    EXPECT_FALSE(retry[0].NeedsRender);
    EXPECT_TRUE(retry[1].NeedsRender);
    EXPECT_FALSE(retry[2].NeedsRender);
    EXPECT_EQ(retry[1].Tile, first[1].Tile);
    EXPECT_TRUE(cache.MarkRendered(retry[1]));
}

TEST(VirtualShadowPageCacheTests, InvalidPointFaceAndLocalMipCoordinatesDoNotConsumeTiles)
{
    auto badFace = kPoint;
    badFace.Projection = 6;
    auto badMip = kSpot;
    badMip.Mip = 7; // The coarsest mip has only page (0, 0).
    auto badClip = kSun;
    badClip.Projection = kVirtualShadowClipLevels;
    VirtualShadowPageCache cache(1);
    const auto work = cache.Plan(std::array{badFace, badMip, badClip, kSun}, 1, 0);
    ASSERT_EQ(work.size(), 1u);
    EXPECT_EQ(work[0].Page, kSun);
    EXPECT_EQ(work[0].Tile, 0u);
}

std::vector<VirtualShadowPage> SunRow(int64_t first, uint32_t count, uint8_t level = 0)
{
    std::vector<VirtualShadowPage> pages;
    for (uint32_t index = 0; index < count; ++index)
    {
        auto page = kSun;
        page.Projection = level;
        page.X = first + index;
        pages.push_back(page);
    }
    return pages;
}

std::vector<int64_t> RenderAll(VirtualShadowPageCache& cache, std::span<const VirtualShadowPageWork> rows)
{
    std::vector<int64_t> rendered;
    for (const auto& row : rows)
    {
        EXPECT_NE(row.Tile, kUnmappedShadowPage);
        if (row.NeedsRender && cache.MarkRendered(row))
            rendered.push_back(row.Page.X);
    }
    return rendered;
}

TEST(VirtualShadowPageCacheTests, DeformedPagesStayPublishedAndRefreshWithinRenderBudget)
{
    VirtualShadowPageCache cache(64);
    auto pages = SunRow(0, 4, 0);
    const auto coarse = SunRow(100, 40, 3);
    pages.insert(pages.end(), coarse.begin(), coarse.end());
    ASSERT_EQ(RenderAll(cache, cache.Plan(pages, 1, 0)).size(), pages.size());

    cache.MarkDeformed();
    // Before the finest level reaches kVirtualShadowDeformedMaxAgeFrames, nothing refreshes.
    EXPECT_TRUE(RenderAll(cache, cache.Plan(pages, 2, 1)).empty());

    // Once fine pages cross their wait limit, all four fine pages refresh while coarse level 3 stays deferred.
    const uint64_t fineFrame = 1 + kVirtualShadowDeformedMaxAgeFrames + 1;
    const auto fineRows = cache.Plan(pages, fineFrame, fineFrame - 1);
    const auto fineRendered = RenderAll(cache, fineRows);
    EXPECT_EQ(fineRendered, (std::vector<int64_t>{0, 1, 2, 3}));

    // Coarse level 3 pages wait until (kVirtualShadowDeformedMaxAgeFrames << 3) and respect the budget.
    std::set<int64_t> coarseRefreshed;
    const uint64_t coarseStart = 1 + (kVirtualShadowDeformedMaxAgeFrames << 3);
    for (uint64_t frame = coarseStart; frame <= coarseStart + 2; ++frame)
    {
        const auto rows = cache.Plan(pages, frame, frame - 1);
        const auto rendered = RenderAll(cache, rows);
        EXPECT_LE(rendered.size(), kVirtualShadowDeformedRefreshBudget);
        coarseRefreshed.insert(rendered.begin(), rendered.end());
    }
    EXPECT_GE(coarseRefreshed.size(), kVirtualShadowDeformedRefreshBudget);
    EXPECT_TRUE(std::ranges::all_of(coarseRefreshed, [](int64_t coord) { return coord >= 100; }));
}

TEST(VirtualShadowPageCacheTests, NoDeformedPageWaitsForeverAndNearPagesRefreshMoreOften)
{
    VirtualShadowPageCache cache(256);
    auto pages = SunRow(0, 128, 0);
    const auto coarse = SunRow(1000, 128, 2);
    pages.insert(pages.end(), coarse.begin(), coarse.end());
    ASSERT_EQ(RenderAll(cache, cache.Plan(pages, 1, 0)).size(), pages.size());

    std::map<int64_t, uint64_t> lastRender;
    std::map<int64_t, uint64_t> longestWait;
    for (const auto& page : pages)
        lastRender[page.X] = 1;
    constexpr uint64_t kFrames = 400;
    for (uint64_t frame = 2; frame <= kFrames; ++frame)
    {
        cache.MarkDeformed();
        for (const int64_t x : RenderAll(cache, cache.Plan(pages, frame, frame - 1)))
        {
            longestWait[x] = std::max(longestWait[x], frame - lastRender[x]);
            lastRender[x] = frame;
        }
    }
    for (const auto& [x, frame] : lastRender)
        EXPECT_GT(frame, kFrames / 2) << "page " << x << " stopped refreshing";
    EXPECT_LT(longestWait[0], longestWait[127]) << "the nearest fine page waits less than the farthest";
    EXPECT_LT(longestWait[0], longestWait[1000]) << "the nearest fine page waits less than a coarse page";
}

TEST(VirtualShadowPageCacheTests, MissingPagesTakeTheRenderBudgetBeforeDeformedPages)
{
    VirtualShadowPageCache cache(64);
    const auto resident = SunRow(0, 10);
    ASSERT_EQ(RenderAll(cache, cache.Plan(resident, 1, 0)).size(), resident.size());

    cache.MarkDeformed();
    auto demand = SunRow(100, kVirtualShadowPageRenderBudget - 3);
    demand.insert(demand.end(), resident.begin(), resident.end());
    const uint64_t readyFrame = 1 + kVirtualShadowDeformedMaxAgeFrames + 2;
    const auto rows = cache.Plan(demand, readyFrame, readyFrame - 1);
    const auto refreshed = std::ranges::count_if(rows, [](const VirtualShadowPageWork& row)
                                                 { return row.NeedsRender && row.Page.X < 100; });
    EXPECT_EQ(refreshed, 3);
    EXPECT_EQ(std::ranges::count_if(rows, &VirtualShadowPageWork::NeedsRender), kVirtualShadowPageRenderBudget);
}

TEST(VirtualShadowPageCacheTests, ARefreshedPageKeepsItsTileContentAndANewPageDoesNot)
{
    VirtualShadowPageCache cache(64);
    const auto resident = SunRow(0, 4);
    ASSERT_EQ(RenderAll(cache, cache.Plan(resident, 1, 0)).size(), resident.size());

    cache.MarkDeformed();
    auto demand = SunRow(100, 2);
    demand.insert(demand.end(), resident.begin(), resident.end());
    const uint64_t readyFrame = 1 + kVirtualShadowDeformedMaxAgeFrames + 1;
    for (const auto& row : cache.Plan(demand, readyFrame, readyFrame - 1))
    {
        ASSERT_TRUE(row.NeedsRender);
        EXPECT_EQ(row.Refresh, row.Page.X < 100) << "page " << row.Page.X;
    }
}

// A cache that plans with a set of the demand and one map lookup per tile. The equivalence test
// runs it beside VirtualShadowPageCache and requires the same rows.
class ReferencePageCache
{
public:
    explicit ReferencePageCache(uint32_t tileCount) : m_Tiles(tileCount) {}

    std::vector<VirtualShadowPageWork> Plan(std::span<const VirtualShadowPage> requests, uint64_t frame,
                                            uint64_t completedFrame)
    {
        std::set<VirtualShadowPage> demanded;
        std::vector<VirtualShadowPageWork> work;
        for (const auto& page : requests)
            if (IsValid(page) && demanded.insert(page).second)
                work.push_back({.Page = page});
        const auto residentCount = std::min(work.size(), m_Tiles.size());
        for (std::size_t index = residentCount; index < work.size(); ++index)
            demanded.erase(work[index].Page);

        std::vector<uint32_t> available;
        for (uint32_t index = 0; index < m_Tiles.size(); ++index)
        {
            const auto& tile = m_Tiles[index];
            if (!tile.Page || (tile.LastUse <= completedFrame && !demanded.contains(*tile.Page)))
                available.push_back(index);
        }
        std::ranges::sort(available, {}, [this](uint32_t index) {
            return std::tuple{m_Tiles[index].Page.has_value(), m_Tiles[index].LastUse, index};
        });
        std::size_t next = 0;
        for (auto& row : std::span(work).first(residentCount))
        {
            if (const auto found = m_Mappings.find(row.Page); found != m_Mappings.end())
                row.Tile = found->second;
            else if (next < available.size())
            {
                row.Tile = available[next++];
                auto& tile = m_Tiles[row.Tile];
                if (tile.Page)
                    m_Mappings.erase(*tile.Page);
                tile.Page = row.Page;
                Invalidate(tile);
                m_Mappings[row.Page] = row.Tile;
            }
            if (row.Tile == kUnmappedShadowPage)
                continue;
            auto& tile = m_Tiles[row.Tile];
            tile.LastUse = frame;
            row.Revision = tile.Revision;
            row.NeedsRender = !tile.Rendered;
            if (row.NeedsRender)
                tile.RenderFrame = frame;
        }
        RefreshDeformed(std::span(work).first(residentCount), frame);
        return work;
    }

    void MarkRendered(const VirtualShadowPageWork& work)
    {
        auto& tile = m_Tiles[work.Tile];
        if (work.NeedsRender && tile.Page == work.Page && tile.Revision == work.Revision)
            tile.Rendered = true;
    }
    void MarkDirty(const VirtualShadowPage& page)
    {
        if (const auto found = m_Mappings.find(page); found != m_Mappings.end())
            Invalidate(m_Tiles[found->second]);
    }
    void MarkDeformed()
    {
        for (auto& tile : m_Tiles)
            tile.Deformed = tile.Rendered;
    }

private:
    struct Tile
    {
        std::optional<VirtualShadowPage> Page;
        uint64_t LastUse = 0;
        uint64_t Revision = 0;
        uint64_t RenderFrame = 0;
        bool Rendered = false;
        bool Deformed = false;
    };

    static bool IsValid(const VirtualShadowPage& page)
    {
        if (page.Family == VirtualShadowLight::Directional)
            return page.Projection < kVirtualShadowClipLevels && page.Mip == 0;
        if ((page.Family == VirtualShadowLight::Spot && page.Projection != 0) ||
            (page.Family == VirtualShadowLight::Point && page.Projection >= 6) || page.Mip > 7 || page.X < 0 ||
            page.Y < 0)
            return false;
        const int64_t side = kVirtualLocalShadowPagesPerAxis >> page.Mip;
        return page.X < side && page.Y < side;
    }

    void Invalidate(Tile& tile)
    {
        tile.Revision = m_NextRevision++;
        tile.Rendered = false;
        tile.Deformed = false;
    }

    void RefreshDeformed(std::span<VirtualShadowPageWork> rows, uint64_t frame)
    {
        const auto missing = static_cast<uint32_t>(std::ranges::count_if(rows, &VirtualShadowPageWork::NeedsRender));
        if (missing >= kVirtualShadowPageRenderBudget)
            return;
        std::vector<std::pair<VirtualShadowPageWork*, double>> deformed;
        std::array<uint32_t, 8> levelRanks{};
        for (auto& row : rows)
        {
            if (row.Tile == kUnmappedShadowPage || row.NeedsRender || !m_Tiles[row.Tile].Deformed)
                continue;
            const uint32_t level = row.Page.Family == VirtualShadowLight::Directional ? row.Page.Projection : row.Page.Mip;
            const uint32_t rank = levelRanks[std::min<uint32_t>(level, static_cast<uint32_t>(levelRanks.size() - 1))]++;
            const uint64_t age = frame - std::min(frame, m_Tiles[row.Tile].RenderFrame);
            const double limit = static_cast<double>(kVirtualShadowDeformedMaxAgeFrames << std::min(level, 16u)) *
                                 (1.0 + static_cast<double>(rank) / kVirtualShadowDeformedRefreshRowScale);
            if (static_cast<double>(age) < limit)
                continue;
            deformed.emplace_back(&row, static_cast<double>(age) / limit);
        }
        if (deformed.empty())
            return;
        const auto count = std::min<std::size_t>(
            deformed.size(), std::min(kVirtualShadowDeformedRefreshBudget, kVirtualShadowPageRenderBudget - missing));
        std::ranges::partial_sort(deformed, deformed.begin() + static_cast<std::ptrdiff_t>(count), {},
                                  [](const auto& candidate) { return -candidate.second; });
        for (const auto& [row, staleness] : std::span(deformed).first(count))
        {
            auto& tile = m_Tiles[row->Tile];
            Invalidate(tile);
            tile.RenderFrame = frame;
            row->Revision = tile.Revision;
            row->NeedsRender = true;
            row->Refresh = true;
        }
    }

    std::vector<Tile> m_Tiles;
    std::map<VirtualShadowPage, uint32_t> m_Mappings;
    uint64_t m_NextRevision = 1;
};

// Pages of all families, a few invalid, drawn with repeats from a pool larger than the tiles.
std::vector<VirtualShadowPage> RandomDemand(std::mt19937& random)
{
    std::vector<VirtualShadowPage> demand(std::uniform_int_distribution<size_t>(0, 160)(random));
    for (auto& page : demand)
    {
        const auto family = static_cast<VirtualShadowLight>(random() % 3);
        const auto projection = static_cast<uint8_t>(random() % (family == VirtualShadowLight::Point ? 7 : 3));
        const auto mip = static_cast<uint8_t>(family == VirtualShadowLight::Directional ? random() % 5 / 4 : random() % 3);
        page = {random() % 2, family, projection, mip, static_cast<int64_t>(random() % 12) - 1,
                static_cast<int64_t>(random() % 6)};
    }
    return demand;
}

TEST(VirtualShadowPageCacheTests, PlanRowsMatchTheSetBasedReferenceOverRandomFrames)
{
    constexpr uint32_t kTiles = 48;
    VirtualShadowPageCache cache(kTiles);
    ReferencePageCache reference(kTiles);
    std::mt19937 random(11);
    size_t overflowFrames = 0;
    for (uint64_t frame = 1; frame <= 400; ++frame)
    {
        const uint64_t completed = frame - std::min<uint64_t>(frame, 1 + random() % 3);
        const auto demand = RandomDemand(random);
        const auto rows = cache.Plan(demand, frame, completed);
        const auto expected = reference.Plan(demand, frame, completed);
        ASSERT_EQ(rows.size(), expected.size()) << "frame " << frame;
        overflowFrames += rows.size() > kTiles ? 1 : 0;
        for (size_t index = 0; index < rows.size(); ++index)
        {
            const auto& row = rows[index];
            const auto& want = expected[index];
            ASSERT_EQ(std::tie(row.Page, row.Tile, row.Revision, row.NeedsRender, row.Refresh),
                      std::tie(want.Page, want.Tile, want.Revision, want.NeedsRender, want.Refresh))
                << "frame " << frame << " row " << index;
        }
        for (const auto& row : rows)
        {
            if (row.Tile == kUnmappedShadowPage || random() % 4 == 0)
                continue;
            cache.MarkRendered(row);
            reference.MarkRendered(row);
        }
        if (random() % 5 == 0)
        {
            cache.MarkDeformed();
            reference.MarkDeformed();
        }
        if (!demand.empty() && random() % 3 == 0)
        {
            const auto& page = demand[random() % demand.size()];
            cache.MarkDirty(page);
            reference.MarkDirty(page);
        }
    }
    EXPECT_GT(overflowFrames, 20u) << "the demand must often exceed the tiles";
}

TEST(VirtualShadowPageCacheTests, CropMapsTopLeftAtlasCoordinatesWithoutChangingPerspectiveDepth)
{
    constexpr float kDepth = 2.0f;
    constexpr float kPiOverTwo = 1.57079632679f;
    const auto projection = Mathematics::Matrix4x4::PerspectiveReverseZ(kPiOverTwo, 1.0f, 0.1f, 100.0f);
    const auto crop = CropVirtualShadowProjection(projection, 4, 1, 0);
    ASSERT_TRUE(crop);
    const auto expectCorner = [&](float x, float y, float expectedX, float expectedY) {
        const Mathematics::Vector4 position(x, y, kDepth, 1.0f);
        const auto original = projection.Transform(position);
        const auto page = crop->Transform(position);
        EXPECT_NEAR(page.x, expectedX * page.w, 1.0e-6f);
        EXPECT_NEAR(page.y, expectedY * page.w, 1.0e-6f);
        EXPECT_FLOAT_EQ(page.z, original.z);
        EXPECT_FLOAT_EQ(page.w, original.w);
    };

    expectCorner(-1.0f, 2.0f, -1.0f, 1.0f);
    expectCorner(0.0f, 1.0f, 1.0f, -1.0f);
    EXPECT_FALSE(CropVirtualShadowProjection(projection, 0, 0, 0));
    EXPECT_FALSE(CropVirtualShadowProjection(projection, 4, 0, 4));
}

TEST(VirtualShadowPageCacheTests, CoarsestDemandedDirectionalPagesResidentHonorsRenderBudgetAndRefreshingTiles)
{
    EXPECT_FALSE(VirtualShadowDirectionalCoarsestDemandedLevelResident({}));

    const VirtualShadowPage localPage{2, VirtualShadowLight::Spot, 0, 0, 0, 0};
    const VirtualShadowPage fineSun{1, VirtualShadowLight::Directional, 0, 0, 1, 2};
    const VirtualShadowPage canopyCoarseA{1, VirtualShadowLight::Directional, 2, 0, 1, 2};
    const VirtualShadowPage canopyCoarseB{1, VirtualShadowLight::Directional, 2, 0, 3, 4};

    const VirtualShadowPageWork localOnly[] = {
        {localPage, 0u, 1u, false, false},
    };
    EXPECT_FALSE(VirtualShadowDirectionalCoarsestDemandedLevelResident(localOnly));

    // When only clip levels 0..2 are demanded (no level 3), level 2 is the coarsest demanded level.
    const VirtualShadowPageWork canopyResidentAndInBudget[] = {
        {fineSun, kUnmappedShadowPage, 0u, false, false},
        {canopyCoarseA, 0u, 1u, false, false},
        {canopyCoarseB, 1u, 1u, true, false}, // mapped and first NeedsRender -> renders this frame
        {localPage, 2u, 1u, true, false},
    };
    EXPECT_TRUE(VirtualShadowDirectionalCoarsestDemandedLevelResident(canopyResidentAndInBudget));

    const VirtualShadowPageWork unmappedCoarse[] = {
        {fineSun, 0u, 1u, false, false},
        {canopyCoarseA, kUnmappedShadowPage, 0u, false, false},
    };
    EXPECT_FALSE(VirtualShadowDirectionalCoarsestDemandedLevelResident(unmappedCoarse));

    // Fill the full render budget with finer pages ahead of canopyCoarseB.
    std::vector<VirtualShadowPageWork> overBudget;
    for (uint32_t i = 0; i < kVirtualShadowPageRenderBudget; ++i)
        overBudget.push_back({{1, VirtualShadowLight::Directional, 0, 0, static_cast<int64_t>(i), 0}, i, 1u, true, false});
    overBudget.push_back({canopyCoarseB, kVirtualShadowPageRenderBudget, 1u, true, false});
    EXPECT_FALSE(VirtualShadowDirectionalCoarsestDemandedLevelResident(overBudget));

    // Refreshing tiles stay readable even when over the render budget.
    overBudget.back().Refresh = true;
    EXPECT_TRUE(VirtualShadowDirectionalCoarsestDemandedLevelResident(overBudget));
}

TEST(VirtualShadowPageCacheTests, RetirementReserveScalesWithInFlightFramesAndPoolCap)
{
    EXPECT_EQ(VirtualShadowRetirementReserve(0, 3), 0u);
    EXPECT_EQ(VirtualShadowRetirementReserve(1, 3), 0u);
    EXPECT_EQ(VirtualShadowRetirementReserve(2048, 0), 0u);

    EXPECT_EQ(VirtualShadowRetirementReserve(2048, 3), 96u);
    EXPECT_EQ(VirtualShadowRetirementReserve(2048, 2), 72u);
    EXPECT_EQ(VirtualShadowRetirementReserve(64, 3), 16u);
}

TEST(VirtualShadowPageCacheTests, InitialPoolSizeAndDemandGrowthDoubleUpToCap)
{
    EXPECT_EQ(VirtualShadowInitialPoolPages(2048), 256u);
    EXPECT_EQ(VirtualShadowInitialPoolPages(64), 64u);
    EXPECT_EQ(VirtualShadowInitialPoolPages(0), 0u);

    constexpr uint32_t kCap = 2048;
    constexpr uint32_t kFramesInFlight = 3;
    const uint32_t reserve256 = VirtualShadowRetirementReserve(256, kFramesInFlight);
    const uint32_t usable256 = 256u - reserve256;
    const uint32_t usable512 = 512u - VirtualShadowRetirementReserve(512, kFramesInFlight);
    const uint32_t usable1024 = 1024u - VirtualShadowRetirementReserve(1024, kFramesInFlight);

    EXPECT_EQ(VirtualShadowPoolPagesForDemand(256, kCap, 1, kFramesInFlight), 256u);
    EXPECT_EQ(VirtualShadowPoolPagesForDemand(256, kCap, usable256, kFramesInFlight), 256u);
    EXPECT_EQ(VirtualShadowPoolPagesForDemand(256, kCap, usable256 + 1, kFramesInFlight), 512u);
    EXPECT_EQ(VirtualShadowPoolPagesForDemand(512, kCap, usable512 + 1, kFramesInFlight), 1024u);
    EXPECT_EQ(VirtualShadowPoolPagesForDemand(1024, kCap, usable1024 + 1, kFramesInFlight), 2048u);
    EXPECT_EQ(VirtualShadowPoolPagesForDemand(2048, kCap, 10000, kFramesInFlight), 2048u);
    EXPECT_EQ(VirtualShadowPoolPagesForDemand(64, 64, 500, kFramesInFlight), 64u);
}

TEST(VirtualShadowPageCacheTests, RetirementReserveKeepsCoarsestDirectionalPagesResidentUnderOverflowChurn)
{
    constexpr uint32_t kPoolTiles = 256;
    constexpr uint32_t kFramesInFlight = 3;
    constexpr int64_t kCoarseCount = 64;
    constexpr int64_t kFineCount = 320;
    const uint32_t reserve = VirtualShadowRetirementReserve(kPoolTiles, kFramesInFlight);
    ASSERT_GT(reserve, 0u);

    VirtualShadowPageCache cache(kPoolTiles);
    std::vector<uint64_t> tileLastUse(kPoolTiles, 0);
    std::vector<std::optional<VirtualShadowPage>> tilePage(kPoolTiles);

    auto buildDemand = [](int64_t coarseStart, int64_t fineStart) {
        std::vector<VirtualShadowPage> demand;
        demand.reserve(kCoarseCount + kFineCount);
        for (int64_t i = 0; i < kCoarseCount; ++i)
            demand.push_back({1, VirtualShadowLight::Directional, 3, 0, coarseStart + i, 0});
        for (int64_t i = 0; i < kFineCount; ++i)
            demand.push_back({1, VirtualShadowLight::Directional, 0, 0, fineStart + i, 1});
        return demand;
    };

    uint64_t frame = 1;
    const auto advanceFrame = [&](const std::vector<VirtualShadowPage>& demand) {
        const uint64_t completed = frame > kFramesInFlight ? frame - kFramesInFlight : 0;
        const auto rows = cache.Plan(demand, frame, completed, reserve);
        uint32_t rendered = 0;
        uint32_t unrendered = 0;
        for (const auto& row : rows)
        {
            if (row.Tile == kUnmappedShadowPage)
                continue;
            if (row.Tile >= kPoolTiles)
            {
                ADD_FAILURE() << "tile index out of range at frame " << frame << ": " << row.Tile;
                continue;
            }
            if (tilePage[row.Tile] != row.Page)
            {
                EXPECT_LE(tileLastUse[row.Tile], completed) << "overwrote in-flight tile at frame " << frame;
                tilePage[row.Tile] = row.Page;
            }
            tileLastUse[row.Tile] = frame;
            if (row.NeedsRender)
            {
                ++unrendered;
                if (rendered < kVirtualShadowPageRenderBudget)
                {
                    ++rendered;
                    EXPECT_TRUE(cache.MarkRendered(row));
                }
            }
        }
        EXPECT_LE(unrendered, kVirtualShadowPageRenderBudget) << "frame " << frame;
        ++frame;
        return rows;
    };

    // Warm up the static overflowing demand until every coarsest page is resident and rendered.
    const auto warmupDemand = buildDemand(0, 0);
    for (uint32_t step = 0; step < 16; ++step)
        advanceFrame(warmupDemand);
    ASSERT_TRUE(VirtualShadowDirectionalCoarsestDemandedLevelResident(advanceFrame(warmupDemand)));

    // Steady-state churn matching Forest/canopy: new L3 edge pages arrive while overflowing L0 churns.
    int64_t coarseStart = 0;
    int64_t fineStart = 0;
    for (uint32_t step = 0; step < 30; ++step)
    {
        coarseStart += 2;
        fineStart += 32;
        const auto rows = advanceFrame(buildDemand(coarseStart, fineStart));
        EXPECT_TRUE(VirtualShadowDirectionalCoarsestDemandedLevelResident(rows))
            << "coarsest directional pages dropped residency during steady-state overflow at step " << step;
    }
}

TEST(VirtualShadowPageCacheTests, CoarsestPromotionDoesNotStarveFinestDeformedRefreshes)
{
    auto demand = SunRow(1000, 768, 3);
    const auto fine = SunRow(0, kVirtualShadowDeformedRefreshBudget, 0);
    demand.insert(demand.end(), fine.begin(), fine.end());

    VirtualShadowPageCache cache(static_cast<uint32_t>(demand.size()));
    ASSERT_EQ(RenderAll(cache, cache.Plan(demand, 1, 0)).size(), demand.size());

    cache.MarkDeformed();
    const uint64_t readyFrame = 1 + kVirtualShadowDeformedMaxAgeFrames + 2;
    const auto rows = cache.Plan(demand, readyFrame, readyFrame - 1);
    const auto refreshedFine = std::ranges::count_if(rows, [](const VirtualShadowPageWork& row) {
        return row.NeedsRender && row.Refresh && row.Page.Projection == 0;
    });
    EXPECT_EQ(refreshedFine, static_cast<std::ptrdiff_t>(kVirtualShadowDeformedRefreshBudget));
}

TEST(VirtualShadowPageCacheTests, MarkDeformedPagesLeavesPagesOutsidePredicateClean)
{
    constexpr VirtualShadowPage nearPage{1, VirtualShadowLight::Directional, 0, 0, 0, 0};
    constexpr VirtualShadowPage farPage{1, VirtualShadowLight::Directional, 0, 0, 4, 0};
    const std::array demand{nearPage, farPage};

    VirtualShadowPageCache cache(2);
    ASSERT_EQ(RenderAll(cache, cache.Plan(demand, 1, 0)).size(), demand.size());

    cache.MarkDeformedPages([&](const VirtualShadowPage& page) { return page == nearPage; });
    for (uint64_t frame = 2; frame <= kVirtualShadowDeformedMaxAgeFrames + 4; ++frame)
    {
        const auto rows = cache.Plan(demand, frame, frame - 1);
        ASSERT_EQ(rows.size(), 2u);
        EXPECT_FALSE(rows[1].NeedsRender) << "frame " << frame;
        EXPECT_FALSE(rows[1].Refresh) << "frame " << frame;
        if (rows[0].NeedsRender)
        {
            EXPECT_TRUE(rows[0].Refresh);
            EXPECT_TRUE(cache.MarkRendered(rows[0]));
        }
    }
}

TEST(VirtualShadowPageCacheTests, DeformedPagesWaitUntilTheirAgeReachesLimitBeforeRefreshing)
{
    auto demand = SunRow(0, 1, 0);
    const auto coarse = SunRow(100, 1, 3);
    demand.insert(demand.end(), coarse.begin(), coarse.end());

    VirtualShadowPageCache cache(static_cast<uint32_t>(demand.size()));
    ASSERT_EQ(RenderAll(cache, cache.Plan(demand, 1, 0)).size(), demand.size());

    cache.MarkDeformed();
    EXPECT_TRUE(RenderAll(cache, cache.Plan(demand, 2, 1)).empty());

    const uint64_t fineReadyFrame = 1 + kVirtualShadowDeformedMaxAgeFrames;
    const auto fineRows = cache.Plan(demand, fineReadyFrame, fineReadyFrame - 1);
    ASSERT_EQ(fineRows.size(), 2u);
    EXPECT_TRUE(fineRows[0].NeedsRender);
    EXPECT_FALSE(fineRows[1].NeedsRender);
    ASSERT_EQ(RenderAll(cache, fineRows).size(), 1u);

    const uint64_t coarseReadyFrame = 1 + (kVirtualShadowDeformedMaxAgeFrames << 3);
    const auto coarseRows = cache.Plan(demand, coarseReadyFrame, coarseReadyFrame - 1);
    ASSERT_EQ(coarseRows.size(), 2u);
    EXPECT_TRUE(coarseRows[1].NeedsRender);
}

} // namespace
} // namespace GameEngine::Engine::Renderer
