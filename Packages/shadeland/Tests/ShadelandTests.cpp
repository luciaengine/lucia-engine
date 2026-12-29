#include "Island.h"
#include "IslandGround.h"
#include "IslandMeadow.h"
#include "IslandRoutes.h"
#include "IslandSession.h"
#include "IslandShore.h"

#include <algorithm>
#include <fstream>
#include <gtest/gtest.h>

using namespace GameEngine::Shadeland;

TEST(Shadeland, RendersAndEdits)
{
    IslandSession session;
    std::string error;
    ASSERT_TRUE(session.Initialize(error)) << error;
    ASSERT_TRUE(session.Run("drawIsland(704,396,0,{},null,true);drawIsland(704,396,0,{},null,true)", error)) << error;
    std::vector<uint8_t> color, depth;
    uint32_t width = 0, height = 0;
    ASSERT_TRUE(session.ReadFrame(color, depth, width, height));
    EXPECT_EQ(width, 704u);
    EXPECT_EQ(height, 396u);
    EXPECT_TRUE(std::ranges::any_of(color, [](auto v)
                                    { return v > 0 && v < 255; }));
    if (const char* path = std::getenv("ISLAND_CAPTURE"))
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(color.data()), color.size());
    ASSERT_TRUE(session.Run(R"(
        paintIsland({id:'raise',phase:'down',x:.5,y:.5});
        drawIsland(704,396,.08,{},null,true);
        paintIsland({id:'raise',phase:'up',x:.5,y:.5});
        drawIsland(704,396,0,{},null,true);
    )",
                            error))
        << error;
    EXPECT_NE(session.LastEdit(), "null");
    const auto before = depth;
    ASSERT_TRUE(session.ReadFrame(color, depth, width, height));
    EXPECT_NE(before, depth);
    uint64_t restored = 0;
    ASSERT_TRUE(ParseStrokes("[" + session.LastEdit() + "]", restored));
    ASSERT_TRUE(session.Run("restoreIsland(1," + SerializeStrokes(restored) + ");drawIsland(704,396,0,{},null,true)", error)) << error;
    ASSERT_TRUE(session.ReadFrame(color, depth, width, height));
    EXPECT_NE(before, depth);
    ASSERT_TRUE(session.Run("drawIsland(704,396,0.016,{},null,true);drawIsland(704,396,0.016,{},null,true);"
                            "drawIsland(352,198,0.016,{},null,true)",
                            error))
        << error;
    ASSERT_TRUE(session.ReadFrame(color, depth, width, height));
    EXPECT_EQ(width, 352u);
    EXPECT_EQ(height, 198u);
}

TEST(Shadeland, FixedTimeCloudsFollowRotationButIgnoreTranslation)
{
    IslandSession session;
    std::string error;
    ASSERT_TRUE(session.Initialize(error)) << error;
    ASSERT_TRUE(session.Run(R"(
        function paintSky(distance, yaw = 0) {
            const c = Math.cos(yaw), s = Math.sin(yaw), a = .23;
            const fwd = [s * Math.cos(a), Math.sin(a), -c * Math.cos(a)];
            const eye = [68, 4, -70].map((v, i) => v + fwd[i] * distance);
            const view = {eye, fwd, right:[c,0,s], up:[-s*Math.sin(a),Math.cos(a),c*Math.sin(a)],
                          near:.05,far:4000,tanHalf:.40,aspect:16/9};
            drawIsland(704,396,0,{},view,true);
        }
        paintSky(0);
        paintSky(0);
    )",
                            error))
        << error;
    std::vector<uint8_t> color, depth;
    uint32_t width = 0, height = 0;
    ASSERT_TRUE(session.ReadFrame(color, depth, width, height));
    ASSERT_EQ(width, 704u);
    ASSERT_EQ(height, 396u);
    // The top strip is entirely sky. ReadFrame returns bottom-up rows.
    const auto sky = color.size() - 112 * width * 4;
    const auto reference = color;
    for (const char* command : {"paintSky(11)", "paintSky(4)", "paintSky(0)"})
    {
        ASSERT_TRUE(session.Run(command, error)) << error;
        ASSERT_TRUE(session.ReadFrame(color, depth, width, height));
        EXPECT_TRUE(std::equal(reference.begin() + sky, reference.end(), color.begin() + sky)) << command;
    }
    ASSERT_TRUE(session.Run("paintSky(0, .35)", error)) << error;
    ASSERT_TRUE(session.ReadFrame(color, depth, width, height));
    EXPECT_FALSE(std::equal(reference.begin() + sky, reference.end(), color.begin() + sky));
}

TEST(Shadeland, KeepsLeafCardsOnTheDistantRidge)
{
    IslandSession session;
    std::string error;
    ASSERT_TRUE(session.Initialize(error)) << error;
    ASSERT_TRUE(session.Run(R"(
        const view = {eye:[26.49066665,17.67854785,12.64181415],
          fwd:[-.38302222,-.42261826,-.82139380],up:[-.17860620,.90630779,-.38302222],
          right:[.90630779,0,-.42261826],near:.05,far:4000,tanHalf:.57735027,aspect:16/9};
        drawIsland(960,540,0,{},view,true);
        drawIsland(960,540,0,{},view,true);
    )",
                            error))
        << error;
    std::vector<uint8_t> color, depth;
    uint32_t width = 0, height = 0;
    ASSERT_TRUE(session.ReadFrame(color, depth, width, height));
    ASSERT_EQ(width, 960u);
    ASSERT_EQ(height, 540u);
    // The leaf cards extend beyond the solid cores and obscure the sky on the upper left.
    int leaves = 0;
    for (size_t y = 0; y < 45; ++y)
        for (size_t x = 146; x < 228; ++x)
        {
            const auto offset = ((height - 1 - y) * width + x) * 4;
            if (color[offset + 1] > color[offset + 2] && color[offset] < 145)
                ++leaves;
        }
    EXPECT_GT(leaves, 1600);
}

TEST(Shadeland, StrokeHistoryPreservesBranchesAndRejectsBrokenInput)
{
    constexpr auto first = R"({"tide":0,"wild":0.5,"operations":[{"tool":"erase","x":0,"z":0,"radius":2}]})";
    const auto parent = AppendStroke(0, first);
    const auto child = AppendStroke(parent, first);
    EXPECT_EQ(SerializeStrokes(parent), std::string("[") + first + "]");
    uint64_t copy = 0;
    ASSERT_TRUE(ParseStrokes(SerializeStrokes(child), copy));
    const auto previous = copy;
    EXPECT_FALSE(ParseStrokes(R"([{"tide":0,"wild":0.5,"operations":[{"tool":"unknown"}]}])", copy));
    EXPECT_EQ(previous, copy);
    EXPECT_EQ(SerializeStrokes(0), "[]");
}

TEST(Shadeland, KeepsThePalmCrownFourMetersFromTheCamera)
{
    IslandSession session;
    std::string error;
    ASSERT_TRUE(session.Initialize(error)) << error;
    ASSERT_TRUE(session.Run(R"(
        const view = {eye:[20,8,-45],fwd:[0,0,-1],up:[0,1,0],right:[1,0,0],
                      near:.05,far:4000,tanHalf:.57735027,aspect:16/9};
        drawIsland(768,432,0,{wind:0},view,true);
    )",
                            error))
        << error;
    std::vector<uint8_t> color, depth;
    uint32_t width = 0, height = 0;
    ASSERT_TRUE(session.ReadFrame(color, depth, width, height));
    ASSERT_EQ(width, 768u);
    ASSERT_EQ(height, 432u);
    int leaves = 0;
    for (size_t y = 108; y < 324; ++y)
        for (size_t x = 192; x < 576; ++x)
        {
            const size_t offset = (y * width + x) * 4;
            if (color[offset + 1] > color[offset + 2])
                ++leaves;
        }
    EXPECT_GT(leaves, 65000);
}

TEST(Shadeland, UndoExchangesWholeStrokesIncludingOverlappingDabsAndBranches)
{
    IslandGround ground;
    ground.Base.resize(1024 * 1024);
    ground.BasePaint.resize(512 * 512 * 4);
    ground.Reset();
    ground.BeginStroke();
    for (int i = 0; i < 4; ++i)
        ground.Apply({{"tool", "raise"}, {"x", i}, {"z", 0}, {"radius", 6}, {"strength", 3}, {"dt", .05}, {"level", 0}, {"dx", 1}, {"dz", 0}});
    ground.CommitStroke(0, 10);
    const auto sculpted = ground.Heights;
    ASSERT_NE(sculpted, ground.Base);
    ground.BeginStroke();
    ground.Apply({{"tool", "paint-sand"}, {"x", 0}, {"z", 0}, {"radius", 4}});
    ground.Apply({{"tool", "tree"}, {"x", 1}, {"z", 1}, {"scale", 4}, {"yaw", 0}});
    ground.Apply({{"tool", "erase"}, {"x", 4}, {"z", 2}, {"radius", 1}});
    ground.CommitStroke(10, 11);
    const auto painted = ground.Paint;
    const auto objects = ground.Objects;
    ASSERT_NE(painted, ground.BasePaint);
    ASSERT_EQ(objects.size(), 2u);
    for (int i = 0; i < 3; ++i)
    {
        ASSERT_TRUE(ground.Step(11, 10));
        EXPECT_TRUE(ground.Objects.empty());
        EXPECT_EQ(ground.Paint, ground.BasePaint);
        EXPECT_EQ(ground.Heights, sculpted);
        ASSERT_TRUE(ground.Step(10, 0));
        EXPECT_EQ(ground.Heights, ground.Base);
        ASSERT_TRUE(ground.Step(0, 10));
        ASSERT_TRUE(ground.Step(10, 11));
        EXPECT_EQ(ground.Heights, sculpted);
        EXPECT_EQ(ground.Paint, painted);
        EXPECT_EQ(ground.Objects, objects);
    }
    ASSERT_TRUE(ground.Step(11, 10));
    ground.BeginStroke();
    ground.Apply({{"tool", "erase"}, {"x", -127}, {"z", 127}, {"radius", 10}});
    ground.CommitStroke(10, 15);
    ASSERT_TRUE(ground.Step(15, 10));
    EXPECT_FALSE(ground.Step(10, 11));
    EXPECT_EQ(ground.Paint, ground.BasePaint);
}

TEST(Shadeland, StrafingPastACliffDoesNotRefocusTheWholeIsland)
{
    IslandGround ground;
    ground.Heights.assign(IslandGround::Resolution * IslandGround::Resolution, -9.f);
    for (int z = 540; z < 572; ++z)
        std::fill_n(ground.Heights.begin() + z * IslandGround::Resolution + 480, 32, 12.f);
    ground.Forward = {0, 0, 1};
    ground.Eye = {-.03f, 4.f, 0};
    const float nearHit = ground.Intersect(ground.Forward, 420);
    const float before = ground.FocusDistance();
    ground.Eye.x += .06f;
    EXPECT_GT(ground.Intersect(ground.Forward, 420) - nearHit, 350.f);
    EXPECT_NEAR(before, ground.FocusDistance(), .1f);
    ground.Tide = -20.f;
    EXPECT_EQ(before, ground.FocusDistance());
}

TEST(Shadeland, HoldingASculptBrushWorksWithoutMouseMotionAndUndoesAsOneStroke)
{
    IslandGround ground;
    ground.Base.resize(1024 * 1024);
    ground.BasePaint.resize(512 * 512 * 4);
    ground.Reset();
    ground.Eye = {0, 10, 0};
    ground.Forward = {0, -1, 0};
    ground.Tangent = .5f;
    ground.Distance = 10;
    Brush brush;
    brush.Tool = "lower";
    ground.Input(brush, "down", .5f, .5f, false);
    const float tapped = ground.Height(0, 0);
    for (int i = 0; i < 6; ++i)
        ground.Input(brush, "work", .5f, .5f, false);
    const auto edit = ground.Input(brush, "up", .5f, .5f, false);
    ASSERT_FALSE(edit.empty());
    EXPECT_LT(ground.Height(0, 0), tapped * 5);
    EXPECT_EQ(nlohmann::json::parse(edit).at("operations").size(), 7u);
    ground.CommitStroke(0, 1);
    EXPECT_TRUE(ground.Step(1, 0));
    EXPECT_EQ(ground.Heights, ground.Base);
}

TEST(Shadeland, SettledSculptMatchesTheReferenceAndWildGrowthFollowsHistory)
{
    IslandGround ground;
    ground.Base.assign(1024 * 1024, -.25f);
    ground.BasePaint.resize(512 * 512 * 4);
    ground.Reset();
    ground.Wild = 1;
    const char* tools[]{"raise", "cliff", "lower", "push", "noise", "smooth", "flatten"};
    const float expected[]{6.2099609375f, 8.f, .2314453125f, 1.8720703125f, .986328125f, 1.501953125f, 7.9951171875f};
    for (int i = 0; i < 7; ++i)
    {
        ground.BeginStroke();
        for (int j = 0; j < 24; ++j)
            ground.Apply({{"tool", tools[i]}, {"x", .125}, {"z", .125}, {"radius", 12}, {"strength", i < 3 ? 6 : .75}, {"dt", .05}, {"level", 8}, {"dx", 1}, {"dz", .25}});
        ground.CommitStroke(i, i + 1);
        EXPECT_FLOAT_EQ(ground.Heights[511 * 1024 + 511], expected[i]) << tools[i];
        if (!i)
        {
            EXPECT_FALSE(ground.Objects.empty());
            auto wild = ground.Objects;
            ASSERT_TRUE(ground.Step(1, 0));
            EXPECT_TRUE(ground.Objects.empty());
            EXPECT_EQ(ground.Heights, ground.Base);
            ASSERT_TRUE(ground.Step(0, 1));
            EXPECT_EQ(ground.Objects, wild);
        }
    }
}

TEST(Shadeland, AllSeedFamiliesMatchReferenceLandAreaAndRestoreTheAuthoredMap)
{
    IslandGround ground;
    ground.Base.assign(1024 * 1024, -.25f);
    ground.BasePaint.resize(512 * 512 * 4);
    const size_t scatter[]{277, 450, 376, 954, 773, 547, 557};
    const int dry[]{84640, 87377, 85382, 157163, 151367, 79907, 99067};
    int i = 0;
    for (unsigned seed : {2, 3, 4, 5, 6, 7, 987654321})
    {
        ground.Generate(seed);
        EXPECT_EQ(std::count_if(ground.Heights.begin(), ground.Heights.end(), [](float h)
                                { return h > 0; }),
                  dry[i++]);
        EXPECT_EQ(ground.Objects.size() + ground.Cliffs.size(), scatter[i - 1]);
        if (seed == 3)
        {
            ASSERT_EQ(ground.Cliffs.size(), 75u);
            const auto prior = ground.Cliffs;
            auto rock = prior.front();
            ground.BeginStroke();
            ground.Apply({{"tool", "erase"}, {"x", rock.x}, {"z", rock.z}, {"radius", .5}});
            ground.CommitStroke(0, 1);
            const auto kept = ground.Cliffs;
            EXPECT_TRUE(ground.Cleared.test(rock.cell));
            EXPECT_TRUE(std::ranges::none_of(kept, [&](auto item)
                                             { return item.cell == rock.cell; }));
            ASSERT_TRUE(ground.Step(1, 0));
            EXPECT_EQ(ground.Cliffs, prior);
            EXPECT_TRUE(ground.Cleared.none());
            ASSERT_TRUE(ground.Step(0, 1));
            EXPECT_EQ(ground.Cliffs, kept);
        }
    }
    const auto objects = ground.Objects;
    ground.Generate(1);
    EXPECT_EQ(ground.Height(0, 0), -.25f);
    EXPECT_TRUE(ground.Objects.empty());
    ground.Generate(987654321);
    EXPECT_EQ(objects, ground.Objects);
}

TEST(Shadeland, PickingAPropDoesNotEraseTheGroundCover)
{
    IslandGround ground;
    ground.Base.resize(1024 * 1024, 3.f);
    ground.BasePaint.resize(512 * 512 * 4);
    ground.Reset();
    ground.Replay({{"operations", {{{"tool", "erase"}, {"type", "tree"}, {"x", .25}, {"z", .25}, {"radius", .001}}}}});
    EXPECT_TRUE(ground.Paint == ground.BasePaint);
    EXPECT_EQ(ground.Objects.size(), 1u);
}

TEST(Shadeland, FineVegetationFollowsSoilAndRecoversAfterErasing)
{
    IslandGround ground;
    ground.Base.resize(1024 * 1024, 3.f);
    ground.BasePaint.resize(512 * 512 * 4);
    ground.Reset();
    World::Meadow plants;
    const auto gather = [&]
    {
        plants.Invalidate({0, 0, 1023, 1023});
        plants.Gather(ground.Surface(), glm::mat4(1.f), {0, 3.35f, 0}, {0, 0, 1}, {1, 0, 0}, {0, 1, 0}, .36, 1.6);
    };
    gather();
    const auto populated = plants.Streams;
    EXPECT_GT(populated[0].size(), 100u);
    EXPECT_GT(populated[14].size() + populated[15].size() + populated[16].size(), 0u);
    EXPECT_GT(populated[11].size() + populated[12].size() + populated[13].size(), 0u);
    for (size_t i = 3; i < ground.Paint.size(); i += 4)
        ground.Paint[i] = 255;
    gather();
    EXPECT_TRUE(plants.Streams[0].empty());
    ground.Paint = ground.BasePaint;
    gather();
    EXPECT_TRUE(plants.Streams == populated);
}

TEST(Shadeland, SavedWildSettingControlsOnlyTheStrokeThatCreatedLand)
{
    IslandGround ground;
    ground.Base.resize(1024 * 1024, -.25f);
    ground.BasePaint.resize(512 * 512 * 4);
    ground.Reset();
    nlohmann::json op{{"tool", "raise"}, {"x", .125}, {"z", .125}, {"radius", 12}, {"strength", 6}, {"dt", .05}, {"level", 8}, {"dx", 1}, {"dz", .25}};
    nlohmann::json stroke{{"operations", std::vector<nlohmann::json>(24, op)}, {"wild", 0}, {"tide", .1}};
    ground.Replay(stroke);
    EXPECT_TRUE(ground.Objects.empty());
    const auto high = ground.Heights;
    ground.Reset();
    stroke["wild"] = 1;
    ground.Replay(stroke);
    EXPECT_EQ(ground.Heights, high);
    ASSERT_FALSE(ground.Objects.empty());
    auto growth = ground.Objects;
    ground.Reset();
    ground.Replay(stroke);
    EXPECT_EQ(ground.Objects, growth);
}

TEST(Shadeland, FishFindOpenWaterAfterAnEditAndAvoidRocks)
{
    IslandGround ground;
    ground.Base.resize(1024 * 1024, -2.f);
    ground.BasePaint.resize(512 * 512 * 4);
    ground.Reset();
    std::vector<glm::vec3> rocks;
    World::Lagoon lagoon{ground.Surface(), rocks};
    World::FishRoute route;
    ASSERT_TRUE(lagoon.Plan(route, 3, 0, {}));
    EXPECT_TRUE(lagoon.Clear(route));
    auto original = route.Path;
    rocks.emplace_back(route.Path[0], route.Path[1], 1);
    EXPECT_FALSE(lagoon.Clear(route));
    ASSERT_TRUE(lagoon.Plan(route, 3, 0, {}));
    EXPECT_TRUE(lagoon.Clear(route));
    EXPECT_NE(original, route.Path);
    rocks.clear();
    std::fill(ground.Heights.begin(), ground.Heights.end(), 2);
    EXPECT_FALSE(lagoon.Plan(route, 3, 0, {}));
    EXPECT_TRUE(route.Path.empty());
    ground.Reset();
    ASSERT_TRUE(lagoon.Plan(route, 3, 0, {}));
    EXPECT_EQ(original, route.Path);
}

TEST(Shadeland, ClosedPondLosesSwellAndAnOpenChannelRestoresIt)
{
    World::Field heights(1024 * 1024, -2);
    World::ShoreAccess access;
    std::vector<uint8_t> data;
    ASSERT_TRUE(access.Update(heights, 0, data));
    const auto center = (128 * 256 + 128) * 2;
    EXPECT_EQ(data[center], 255);
    EXPECT_FALSE(access.Update(heights, 0, data));
    for (int j = 400; j < 624; j++)
        for (int i = 400; i < 624; i++)
            if (std::max(std::abs(i - 512), std::abs(j - 512)) >= 80)
                heights[j * 1024 + i] = 1;
    ASSERT_TRUE(access.Update(heights, 0, data));
    EXPECT_EQ(data[center], 0);
    EXPECT_EQ(data[center + 1], 255);
    ASSERT_TRUE(access.Update(heights, 1.5, data));
    EXPECT_EQ(data[center], 255);
    for (int j = 480; j < 544; j++)
        for (int i = 400; i < 512; i++)
            heights[j * 1024 + i] = -2;
    ASSERT_TRUE(access.Update(heights, 0, data));
    EXPECT_EQ(data[center], 255);
}

TEST(Shadeland, RippleStepsConsumeEachDropOnceAndPauseWithTheOcean)
{
    World::Ripples water;
    EXPECT_EQ(water.Advance(1, true), 0);
    water.Splash({1, 1, 1, .5}, true);
    EXPECT_EQ(water.Advance(1, true), 0);
    ASSERT_EQ(water.Advance(1 + 1.f / 30, true), 2);
    const auto first = water.Step({1, 1, 1}, 10);
    EXPECT_EQ(first.Count, 1);
    EXPECT_EQ(water.Window.w, 1.f);
    const auto window = water.Window;
    const auto second = water.Step({1, 1, 1}, 10);
    EXPECT_EQ(second.Count, 0);
    EXPECT_EQ(second.From, window);
    EXPECT_EQ(water.Advance(1.05f, false), 0);
    EXPECT_EQ(water.Window.w, 0.f);
}

TEST(Shadeland, CausticSitesFollowTheSimulationClockAtTwentyHertz)
{
    const World::CausticTile initial(0), hold(.049f), step(.05f), later(3.f);
    EXPECT_EQ(initial.Sites, hold.Sites);
    EXPECT_NE(initial.Sites, step.Sites);
    EXPECT_EQ(later.Sites, World::CausticTile(3.f).Sites);
    // Reference tile, seed 47. The ID is permanent as each site drifts and pulses.
    EXPECT_FLOAT_EQ(initial.Sites[0].x, .52259958f);
    EXPECT_FLOAT_EQ(initial.Sites[0].w, .056209523f);
    EXPECT_FLOAT_EQ(later.Sites[0].x, .52123046f);
    EXPECT_FLOAT_EQ(later.Sites[0].y, .14079693f);
    EXPECT_FLOAT_EQ(later.Sites[0].w, .71056586f);
    for (size_t i = 0; i < initial.Sites.size(); ++i)
        EXPECT_EQ(initial.Sites[i].z, later.Sites[i].z);
}
