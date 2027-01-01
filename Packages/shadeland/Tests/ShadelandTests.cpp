#include "Island.h"
#include "IslandGround.h"
#include "IslandLight.h"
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

TEST(Shadeland, LibraryBrushLeavesTerrainAndPropsUnchanged)
{
    IslandGround ground;
    ground.Base.assign(1024 * 1024, 2.f);
    ground.BasePaint.resize(512 * 512 * 4);
    ground.Reset();
    ground.Eye = {3, 10, 7};
    ground.Forward = {0, -1, 0};
    ground.Tangent = .5f;
    ground.Distance = 10;
    Brush brush;
    brush.Tool = "preset";
    ground.Input(brush, "down", .5f, .5f, false);
    EXPECT_TRUE(ground.Input(brush, "up", .5f, .5f, false).empty());
    EXPECT_EQ(ground.Heights, ground.Base);
    EXPECT_TRUE(ground.Objects.empty());
}

TEST(Shadeland, LibraryBrushSamplesTerrainSpacesInstancesAndErasesUnderTheCursor)
{
    IslandGround ground;
    ground.Base.assign(1024 * 1024, 2.f);
    ground.BasePaint.resize(512 * 512 * 4);
    ground.Reset();
    ground.Eye = {3, 10, 7};
    ground.Forward = {0, -1, 0};
    ground.Tangent = .5f;
    ground.Distance = 10;
    PresetDab dab;
    Brush brush;
    brush.Tool = "preset";
    brush.Placement = &dab;
    brush.Spacing = 4;
    const auto paint = [&](const char* phase, bool shift = false) { ground.Input(brush, phase, .5f, .5f, shift); };
    paint("down");
    EXPECT_FLOAT_EQ(dab.Position.x, 3);
    EXPECT_FLOAT_EQ(dab.Position.y, 2);
    EXPECT_FLOAT_EQ(dab.Position.z, -7);
    EXPECT_FLOAT_EQ(dab.Scale, 1);
    EXPECT_FALSE(dab.Erase);
    paint("work");
    EXPECT_EQ(dab.Radius, 0);
    ground.Eye.x += 1;
    paint("work");
    EXPECT_EQ(dab.Radius, 0);
    brush.Density = 1;
    paint("work");
    EXPECT_GT(dab.Radius, 0);
    paint("up");
    ground.Tide = 3;
    paint("down");
    EXPECT_EQ(dab.Radius, 0);
    paint("up");
    paint("down", true);
    EXPECT_TRUE(dab.Erase);
    EXPECT_GT(dab.Radius, 0);
    paint("up");
    brush.Tool = "erase";
    paint("down");
    EXPECT_TRUE(dab.Erase);
    EXPECT_GT(dab.Radius, 0);
    paint("up");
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

TEST(Shadeland, HighlandSurveyMatchesSeed417AndRestoresOriginalIsland)
{
    IslandGround ground;
    ground.Base.resize(1024 * 1024, 1);
    ground.BasePaint.resize(512 * 512 * 4);
    ground.Generate(417, true, glm::radians(34.f));
    World::Drainage map(ground.Heights);
    map.Basins(ground.Paint);
    EXPECT_TRUE(map.Wet[131 * 256 + 116]);
    const auto full = map.Lakes(1);
    ASSERT_EQ(full.size(), 27990u);
    EXPECT_FLOAT_EQ(full[100], 5.290771484375f);
    EXPECT_LT(map.Lakes(.5f).size(), full.size());
    EXPECT_TRUE(map.Lakes(0).empty());
    int rain = 0;
    for (int i = 0; i < map.Count; ++i)
        if (map.Parent[i] < 0)
            rain += map.Rain[i];
    EXPECT_EQ(rain, map.Count);
    const auto original = ground.Heights;
    ground.BeginStroke();
    ground.Apply({{"tool", "erode"}, {"x", 0}, {"z", 0}});
    ground.CommitStroke(0, 1);
    EXPECT_NE(original, ground.Heights);
    const auto eroded = ground.Heights;
    ASSERT_TRUE(ground.Step(1, 0));
    EXPECT_EQ(original, ground.Heights);
    ASSERT_TRUE(ground.Step(0, 1));
    EXPECT_EQ(eroded, ground.Heights);
    ground.Generate(1);
    EXPECT_TRUE(ground.Authored());
    EXPECT_EQ(ground.Heights.front(), 1);
    EXPECT_EQ(ground.Paint, std::vector<uint8_t>(512 * 512 * 4));
}

TEST(Shadeland, CascadesSpanLedgesAndEraseOverLongSegments)
{
    World::Stream path{4, {{0, -5}, {0, 10}}};
    World::Cascades falls;
    falls.Append(path, [](double, double z)
                 { return z < 0 ? 8. : -2.; }, 0);
    EXPECT_EQ(falls.Data[0].size(), 4942u * 3);
    EXPECT_EQ(falls.Data[1].size(), 4942u * 4);
    EXPECT_EQ(falls.Data[2].size(), 4942u * 4);
    EXPECT_FLOAT_EQ(falls.Data[0][0], -2.28f);
    EXPECT_FLOAT_EQ(falls.Data[0][1], 8.14f);
    EXPECT_TRUE(path.Intersects({1, 3}, .4));
    EXPECT_FALSE(path.Intersects({3, 3}, .4));
    IslandGround ground;
    ground.Base.resize(1024 * 1024);
    ground.BasePaint.resize(512 * 512 * 4);
    ground.Reset();
    ground.BeginStroke();
    nlohmann::json stroke = {{"tide", 0}, {"wild", 0}, {"operations", nlohmann::json::array()}};
    for (float z : {-5.f, 10.f})
    {
        auto op = nlohmann::json{{"tool", "waterfall"}, {"x", 0}, {"z", z}, {"radius", 2}, {"start", z < 0}, {"remove", false}};
        ground.Apply(op);
        stroke["operations"].push_back(op);
    }
    ground.CommitStroke(0, 1);
    ASSERT_EQ(ground.Streams.size(), 1u);
    EXPECT_EQ(ground.Streams.front(), path);
    ground.BeginStroke();
    ground.Apply({{"tool", "waterfall"}, {"x", 1}, {"z", 3}, {"radius", 1}, {"start", true}, {"remove", true}});
    ground.CommitStroke(1, 2);
    EXPECT_TRUE(ground.Streams.empty());
    ASSERT_TRUE(ground.Step(2, 1));
    EXPECT_EQ(ground.Streams.front(), path);
    ASSERT_TRUE(ground.Step(1, 2));
    EXPECT_TRUE(ground.Streams.empty());
    uint64_t revision = 0;
    ASSERT_TRUE(ParseStrokes(nlohmann::json::array({stroke}).dump(), revision));
    ground.Replay(nlohmann::json::parse(SerializeStrokes(revision)).at(0));
    EXPECT_EQ(ground.Streams.front(), path);
    stroke["operations"][0]["radius"] = 100;
    EXPECT_FALSE(ParseStrokes(nlohmann::json::array({stroke}).dump(), revision));
}

TEST(Shadeland, LightingPreservesClearNoonAndCyclesContinuously)
{
    const auto noon = World::LightAt(12, 0, 0, 0);
    EXPECT_EQ(noon.Tints[0], glm::vec4(1, 1, 1, 0));
    EXPECT_EQ(noon.Caustics, 1);
    const auto night = World::LightAt(22.5, 0, 0, 0);
    EXPECT_EQ(night.Tints[2], glm::vec4(.24, .32, .44, 1));
    EXPECT_EQ(night.Tints[6].w, 1);
    EXPECT_EQ(night.Tints[0], World::LightAt(-1.5, 0, 0, 0).Tints[0]);
    const auto storm = World::LightAt(14, 1, .22, 0);
    EXPECT_EQ(storm.Tints[4].w, 1);
    EXPECT_EQ(storm.Tints[8].w, .22f);
    EXPECT_NEAR(storm.Caustics, .15f, 1e-6f);
}

TEST(Shadeland, OnlyNewBroadSandStrokesBuildWindShapedDunes)
{
    IslandGround ground;
    ground.Base.resize(1024 * 1024, 5);
    ground.BasePaint.resize(512 * 512 * 4);
    ground.Reset();
    nlohmann::json op = {{"tool","paint-sand"},{"x",0},{"z",0},{"radius",20},{"strength",10},{"dt",.1}};
    nlohmann::json stroke = {{"wild",0},{"operations",nlohmann::json::array({op,op,op})}};
    ground.Replay(stroke);
    EXPECT_EQ(ground.Heights, ground.Base);
    ground.Reset();
    stroke["bearing"] = .5;
    ground.Replay(stroke);
    EXPECT_GT(*std::max_element(ground.Heights.begin(),ground.Heights.end()),7.f);
    const auto dunes = ground.Heights;
    ground.Reset();
    stroke["bearing"] = 1.5;
    ground.Replay(stroke);
    EXPECT_NE(dunes,ground.Heights);
}

namespace
{
template <class Profile>
void WaterfallField(IslandGround& ground, Profile profile)
{
    ground.Base.resize(1024 * 1024);
    ground.BasePaint.resize(512 * 512 * 4);
    for (int j = 0; j < 1024; ++j)
        for (int i = 0; i < 1024; ++i)
            ground.Base[j * 1024 + i] = profile(i * .25f - 127.875f, j * .25f - 127.875f);
    ground.Reset();
    ground.Forward = {0, -1, 0};
    ground.Tangent = .5f;
}

std::string Pour(IslandGround& ground, float x, float z, bool remove = false)
{
    Brush brush;
    brush.Tool = "waterfall";
    ground.Eye = {0, 40, 0};
    ground.Input(brush, "down", .5f, .5f, remove);
    ground.Eye = {x, 40, z};
    ground.Input(brush, "move", .5f, .5f, remove);
    return ground.Input(brush, "up", .5f, .5f, remove);
}
}

TEST(Shadeland, WaterfallFlowsFromASingleDabToTheSeaAndReplaysIt)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return 4.f - x; });
    const auto edit = Pour(ground, 0, 0);
    ASSERT_FALSE(edit.empty());
    ASSERT_EQ(ground.Streams.size(), 1u);
    const auto stream = ground.Streams.front();
    EXPECT_NEAR(stream.Points.back().x, 4., .001);
    const auto end = stream.Points.back();
    ground.CommitStroke(0, 1);
    ASSERT_TRUE(ground.Step(1, 0));
    EXPECT_TRUE(ground.Streams.empty());
    ASSERT_TRUE(ground.Step(0, 1));
    EXPECT_EQ(ground.Streams.front(), stream);
    uint64_t revision = 0;
    ASSERT_TRUE(ParseStrokes("[" + edit + "]", revision));
    ground.Reset();
    ground.Replay(nlohmann::json::parse(SerializeStrokes(revision)).at(0));
    EXPECT_EQ(ground.Streams.front(), stream);
    EXPECT_FALSE(Pour(ground, end.x, end.y, true).empty());
    EXPECT_TRUE(ground.Streams.empty());
}

TEST(Shadeland, WaterfallCannotCrossARidgeEvenIfTheFarBankIsLower)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float z)
                   { return 10.f - x * .25f + std::max(0.f, 1.f - std::abs(x - 3.125f) * 4.f) + z * z; });
    ASSERT_FALSE(Pour(ground, 0, 0).empty());
    ASSERT_EQ(ground.Streams.size(), 1u);
    const auto& points = ground.Streams.front().Points;
    EXPECT_GT(points.back().x, 2.);
    EXPECT_LT(points.back().x, 3.);
    double h = ground.Height(0, 0);
    for (size_t i = 1; i < points.size(); ++i)
        for (int j = 1; j <= 32; ++j)
        {
            auto p = glm::mix(points[i - 1], points[i], j / 32.);
            double next = ground.Height(p.x, p.y);
            ASSERT_LE(next, h + 1e-5);
            h = next;
        }
}

TEST(Shadeland, WaterfallStopsOnFlatLandAndBelowWaterWithoutSavingAnEmptyStroke)
{
    IslandGround ground;
    WaterfallField(ground, [](float, float) { return 2.f; });
    EXPECT_TRUE(Pour(ground, 8, 0).empty());
    EXPECT_TRUE(ground.Streams.empty());
    ground.SavedTide = ground.Tide = 3;
    EXPECT_TRUE(Pour(ground, 0, 12).empty());
    EXPECT_TRUE(ground.Streams.empty());
}

TEST(Shadeland, WaterfallFollowsTheSteepBankWithoutMouseGuidance)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float z) { return 12.f - x * .2f - z; });
    ASSERT_FALSE(Pour(ground, 0, 0).empty());
    const auto& stream = ground.Streams.front();
    EXPECT_TRUE(stream.Downhill);
    const auto end = stream.Points.back();
    EXPECT_GT(end.y, 10.);
    EXPECT_NEAR(ground.Height(end.x, end.y), 0., .001);

    // Check both sides of each strip, including the changing width.
    World::Cascades falls;
    falls.Append(stream, [&](double x, double z) { return ground.Height(x, z); }, 0.);
    const auto& xyz = falls.Data[0];
    const auto& mark = falls.Data[1];
    size_t pairs = 0;
    for (size_t i = 2; i < mark.size() / 4 && mark[4 * i + 3] < 0; ++i)
    {
        if (mark[i * 4] != mark[(i - 2) * 4] || xyz[i * 3] <= xyz[(i - 2) * 3])
            continue;
        EXPECT_LE(xyz[i * 3 + 1], xyz[(i - 2) * 3 + 1]);
        ++pairs;
    }
    EXPECT_GT(pairs, 1000u);
}

TEST(Shadeland, WaterfallFinishesItsArcAtSeaLevelWhenTheShoreIsSteep)
{
    World::Cascades falls;
    const World::Stream stream{2., {{0, 0}, {2, 0}}, true};
    falls.Append(stream, [](double x, double) { return 8. - 4. * x; }, 0.);
    const auto& xyz = falls.Data[0];
    const auto& mark = falls.Data[1];
    size_t last = 0;
    for (size_t i = 0; i < mark.size() / 4 && mark[4 * i + 3] < 0; ++i)
        if (mark[i * 4] == 0.f)
            last = i;
    ASSERT_GT(last, 0u);
    EXPECT_GT(xyz[3 * last], 2.f);
    EXPECT_NEAR(xyz[3 * last + 1], .08f, .01f);
    EXPECT_EQ(stream.Points.back().x, 2.);
}

TEST(Shadeland, WaterfallOnACrestIsStableAcrossRayHitRoundoff)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float z) { return 12.f - std::abs(x - .125f) - 2.f * z; });
    Brush brush;
    brush.Tool = "waterfall";
    ground.Eye = {.12498f, 40, 0};
    ground.Input(brush, "down", .5f, .5f, false);
    ASSERT_FALSE(ground.Input(brush, "up", .5f, .5f, false).empty());
    ASSERT_EQ(ground.Streams.size(), 1u);
    EXPECT_EQ(ground.Streams.front().Points.front().x, .125);
    const auto end = ground.Streams.front().Points.back();
    EXPECT_NEAR(ground.Height(end.x, end.y), 0., .001);
}

TEST(Shadeland, WaterfallOnASideSlopeLeavesTheLipAsOneCurrent)
{
    World::Cascades falls;
    const World::Stream stream{4., {{0, 0}, {7, 0}}, true};
    // One bank falls away before the center. The other bank is a high ledge.
    falls.Append(stream, [](double x, double z)
                 { return 8. - .25 * x - 5. * std::max(0., x - 3.) - 3. * z; }, 0.);
    const auto& xyz = falls.Data[0];
    const auto& mark = falls.Data[1];
    size_t across = 0;
    for (size_t i = 0; i < mark.size() / 4 && mark[4 * i + 3] < 0; ++i)
    {
        if (std::abs(xyz[3 * i] - 3.) > .08f)
            continue;
        EXPECT_NEAR(xyz[3 * i + 1], 7.39f, .25f);
        ++across;
    }
    EXPECT_GE(across, 32u);
}

TEST(Shadeland, WaterfallCannotLaunchAgainFromAShelfBelowTheFallingWater)
{
    const World::Stream stream{2., {{0, 0}, {3, 0}}, true};
    World::Cascades bare, shelf;
    bare.Append(stream, [](double x, double) { return x < .5 ? 8. : -1.; }, 0.);
    shelf.Append(stream, [](double x, double) { return x < .5 ? 8. : x < 1.5 ? 6.4 : -1.; }, 0.);
    const auto& xyz = bare.Data[0];
    const auto& mark = bare.Data[1];
    size_t samples = 0;
    for (size_t i = 0; i < mark.size() / 4 && mark[4 * i + 3] < 0; ++i)
    {
        if (mark[i * 4] != 0.f || xyz[i * 3] < 2.75f || xyz[i * 3] > 3.f)
            continue;
        ASSERT_LT(i * 3 + 1, shelf.Data[0].size());
        EXPECT_NEAR(xyz[i * 3 + 1], shelf.Data[0][i * 3 + 1], .001f);
        ++samples;
    }
    EXPECT_GT(samples, 0u);
}

TEST(Shadeland, WaterfallOnATerraceHasFallingSprayWithoutAFloatingPool)
{
    const World::Stream stream{3., {{0, 0}, {8, 0}}, true};
    World::Cascades falls;
    falls.Append(stream, [](double x, double) { return x < 1. ? 9. : x < 5. ? 5. : -1.; }, 0.);
    const auto& xyz = falls.Data[0];
    const auto& mark = falls.Data[1];
    size_t spray = 0, pool = 0, airbornePool = 0;
    for (size_t i = 0; i < mark.size() / 4; ++i)
    {
        const float kind = mark[4 * i + 3];
        if (kind < -50.f)
            ++spray;
        if (kind == 1.f)
        {
            ++pool;
            if (xyz[3 * i + 1] > .2f)
                ++airbornePool;
        }
    }
    EXPECT_GT(spray, 0u);
    EXPECT_GT(pool, 0u);
    EXPECT_EQ(airbornePool, 0u);
}

TEST(Shadeland, WaterfallAppearsOnPressAndIgnoresSmallMouseMovements)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return 12.f - x; });
    Brush brush;
    brush.Tool = "waterfall";
    brush.Size = 0;
    ground.LakesDirty = ground.WaterDirty = false;
    ground.Eye = {0, 40, 0};
    ground.Input(brush, "down", .5f, .5f, false);
    ASSERT_EQ(ground.Streams.size(), 1u);
    EXPECT_TRUE(ground.WaterDirty);
    EXPECT_FALSE(ground.LakesDirty);
    const auto live = ground.Streams;
    EXPECT_NEAR(live.front().Points.back().x, 12., .001);
    ground.WaterDirty = false;
    ground.Eye = {-.15f, 40, .1f};
    ground.Input(brush, "move", .5f, .5f, false);
    EXPECT_FALSE(ground.Input(brush, "up", .5f, .5f, false).empty());
    EXPECT_FALSE(ground.WaterDirty);
    EXPECT_EQ(ground.Streams, live);
}

TEST(Shadeland, WaterfallPaintContinuesAcrossWaterWithoutConnectingSeparateBanks)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return std::abs(x) - 1.f; });
    Brush brush;
    brush.Tool = "waterfall";
    auto point = [&](float x, const char* phase) {
        ground.Eye = {x, 40, 0};
        return ground.Input(brush, phase, .5f, .5f, false);
    };
    point(-4, "down");
    point(0, "move");
    point(4, "move");
    point(2, "move");
    const auto edit = point(2, "up");
    const auto painted = ground.Streams;
    ASSERT_EQ(painted.size(), 2u);
    EXPECT_NEAR(painted[0].Points.back().x, -1., .001);
    EXPECT_NEAR(painted[1].Points.front().x, 4., .001);
    EXPECT_NEAR(painted[1].Points.back().x, 1., .001);
    ground.CommitStroke(0, 1);
    ASSERT_TRUE(ground.Step(1, 0));
    EXPECT_TRUE(ground.Streams.empty());
    ASSERT_TRUE(ground.Step(0, 1));
    EXPECT_EQ(ground.Streams, painted);
    uint64_t revision = 0;
    ASSERT_TRUE(ParseStrokes("[" + edit + "]", revision));
    ground.Reset();
    ground.Replay(nlohmann::json::parse(SerializeStrokes(revision)).at(0));
    EXPECT_EQ(ground.Streams, painted);

    auto incomplete = nlohmann::json::parse(edit);
    auto& operations = incomplete["operations"];
    while (!operations.back()["start"].get<bool>())
        operations.erase(operations.size() - 1);
    EXPECT_FALSE(ParseStrokes(nlohmann::json::array({incomplete}).dump(), revision));
    operations[1]["start"] = true;
    EXPECT_FALSE(ParseStrokes(nlohmann::json::array({incomplete}).dump(), revision));
}

TEST(Shadeland, WaterfallPaintsAcrossTheLipWithoutStackingSourcesOnRetrace)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return 8.f - x; });
    Brush brush;
    brush.Tool = "waterfall";
    brush.Size = 0;
    ground.Eye = {0, 40, 0};
    ground.Input(brush, "down", .5f, .5f, false);
    ground.Eye.z = 4;
    ground.Input(brush, "move", .5f, .5f, false);
    const auto across = ground.Streams;
    ASSERT_GE(across.size(), 5u);
    for (const auto& stream : across)
    {
        EXPECT_NEAR(stream.Points.front().x, 0., .001);
        EXPECT_NEAR(stream.Points.back().x, 8., .001);
        EXPECT_NEAR(stream.Points.front().y, stream.Points.back().y, .001);
    }
    ground.Eye.z = 0;
    EXPECT_FALSE(ground.Input(brush, "up", .5f, .5f, false).empty());
    EXPECT_EQ(ground.Streams, across);
    ground.CommitStroke(0, 1);
    ASSERT_TRUE(ground.Step(1, 0));
    EXPECT_TRUE(ground.Streams.empty());
    ASSERT_TRUE(ground.Step(0, 1));
    EXPECT_EQ(ground.Streams, across);
}

TEST(Shadeland, WaterfallFindsTheEdgeOfALevelShelf)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return 6.f - std::max(0.f, x - 3.125f); });
    ASSERT_FALSE(Pour(ground, 0, 0).empty());
    EXPECT_NEAR(ground.Streams.front().Points.back().x, 9.125, .001);
}

TEST(Shadeland, WaterfallTurnsWithTheValleyAndStopsInAClosedHollow)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float z)
                   { return 2.f + std::abs(x - 4.125f) + .35f * std::abs(z - 6.125f); });
    ASSERT_FALSE(Pour(ground, 0, 0).empty());
    const auto& path = ground.Streams.front().Points;
    EXPECT_DOUBLE_EQ(path.back().x, 4.125);
    EXPECT_DOUBLE_EQ(path.back().y, 6.125);
    EXPECT_GT(path[1].x, path[1].y);
    EXPECT_NEAR(ground.Height(path.back().x, path.back().y), 2., .01);
}

TEST(Shadeland, WaterfallDraggingOverItsCourseDoesNotSpawnMoreWater)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return 20.f - x; });
    ASSERT_FALSE(Pour(ground, 14, 0).empty());
    ASSERT_EQ(ground.Streams.size(), 1u);
    EXPECT_NEAR(ground.Streams.front().Points.back().x, 20., .001);
    EXPECT_TRUE(Pour(ground, 0, 0).empty());
    EXPECT_EQ(ground.Streams.size(), 1u);
}

TEST(Shadeland, WaterfallFindsAnOutletInsideTheBrushWhenTheCenterIsInASmallDivot)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float)
                   { return 6.f - x - .5f * std::max(0.f, 1.f - std::abs(x - .125f) * 4.f); });
    Brush brush;
    brush.Tool = "waterfall";
    ground.Eye = {.125f, 40, 0};
    ground.Input(brush, "down", .5f, .5f, false);
    ASSERT_FALSE(ground.Input(brush, "up", .5f, .5f, false).empty());
    ASSERT_EQ(ground.Streams.size(), 1u);
    const auto& stream = ground.Streams.front();
    EXPECT_LT(glm::length(stream.Points.front() - glm::dvec2(.125, 0)), stream.Width * .5);
    EXPECT_NEAR(stream.Points.back().x, 6., .001);
    for (size_t i = 1; i < stream.Points.size(); ++i)
        EXPECT_GT(stream.Points[i].x, stream.Points[i - 1].x);
}

TEST(Shadeland, WaterfallReroutesDuringSculptAndRestoresTheSettledRouteWithTheStroke)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return 12.f - x; });
    const auto source = Pour(ground, 0, 0);
    ASSERT_FALSE(source.empty());
    ground.CommitStroke(0, 1);
    const auto before = ground.Streams;
    Brush brush;
    brush.Tool = "cliff";
    brush.Size = .75f;
    brush.Strength = 1;
    brush.Seconds = .1f;
    brush.CliffHeight = 12;
    ground.Eye = {6, 40, .4f};
    ground.Distance = 10;
    ground.WaterDirty = false;
    ground.Input(brush, "down", .5f, .5f, false);
    EXPECT_TRUE(ground.WaterDirty);
    EXPECT_NE(ground.Streams, before);
    const auto edit = ground.Input(brush, "up", .5f, .5f, false);
    ASSERT_FALSE(edit.empty());
    ground.CommitStroke(1, 2);
    const auto after = ground.Streams;
    ASSERT_EQ(after.size(), 1u);
    EXPECT_NE(after, before);
    EXPECT_EQ(after.front().Width, before.front().Width);
    const auto& path = after.front().Points;
    ASSERT_GE(path.size(), 2u);
    EXPECT_EQ(path.front(), before.front().Points.front());
    EXPECT_TRUE(std::ranges::any_of(path, [](auto p) { return std::abs(p.y) > .3; }));
    double h = ground.Height(0, 0);
    for (size_t i = 1; i < path.size(); ++i)
        for (int j = 1; j <= 32; ++j)
        {
            const auto p = glm::mix(path[i - 1], path[i], j / 32.);
            const double next = ground.Height(p.x, p.y);
            EXPECT_LE(next, h + 1e-4);
            h = next;
        }
    ASSERT_TRUE(ground.Step(2, 1));
    EXPECT_EQ(ground.Streams, before);
    ASSERT_TRUE(ground.Step(1, 2));
    EXPECT_EQ(ground.Streams, after);
    uint64_t revision = 0;
    ASSERT_TRUE(ParseStrokes("[" + source + "," + edit + "]", revision));
    ground.Reset();
    const auto history = nlohmann::json::parse(SerializeStrokes(revision));
    for (const auto& stroke : history)
        ground.Replay(stroke);
    EXPECT_EQ(ground.Streams, after);
}

TEST(Shadeland, WaterfallStopsBeforeANaturalBeachButCanReachTheSeaOverRock)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return std::max(5.f - x, 2.f - .18f * x); });
    ASSERT_FALSE(Pour(ground, 0, 0).empty());
    const auto end = ground.Streams.front().Points.back();
    EXPECT_GT(end.x, 3.);
    EXPECT_GT(ground.Height(end.x, end.y), 1.15);
    ground.Eye = {9, 40, 0};
    Brush brush;
    brush.Tool = "waterfall";
    ground.Input(brush, "down", .5f, .5f, false);
    EXPECT_TRUE(ground.Input(brush, "up", .5f, .5f, false).empty());
    for (size_t i = 2; i < ground.BasePaint.size(); i += 4)
        ground.BasePaint[i] = 255;
    ground.Reset();
    ASSERT_FALSE(Pour(ground, 0, 0).empty());
    EXPECT_NEAR(ground.Streams.front().Points.back().x, 2. / .18, .001);
}

TEST(Shadeland, WaterfallAvoidsPaintedSandBetweenProbesAndResumesWhenCleared)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return 9.f - x; });
    ASSERT_FALSE(Pour(ground, 0, 0).empty());
    ground.CommitStroke(0, 1);
    const auto original = ground.Streams;
    Brush brush;
    brush.Tool = "paint-sand";
    brush.Size = .8f;
    brush.Seconds = .1f;
    brush.Strength = 1;
    ground.Distance = 6;
    ground.Eye = {3.75f, 40, .25f};
    ground.Input(brush, "down", .5f, .5f, false);
    const auto diverted = ground.Streams;
    ASSERT_NE(diverted, original);
    const auto& path = diverted.front().Points;
    ASSERT_GE(path.size(), 2u);
    for (size_t i = 1; i < path.size(); ++i)
        for (int j = 0; j <= 64; ++j)
        {
            const auto p = glm::mix(path[i - 1], path[i], j / 64.);
            EXPECT_LT(ground.Surface().painted(p.x, p.y, 0), .45);
        }
    ASSERT_FALSE(ground.Input(brush, "up", .5f, .5f, false).empty());
    ground.CommitStroke(1, 2);
    EXPECT_NE(ground.Streams, original);
    ASSERT_TRUE(ground.Step(2, 1));
    EXPECT_EQ(ground.Streams, original);
    ASSERT_TRUE(ground.Step(1, 2));
    brush.Tool = "paint-auto";
    ground.Input(brush, "down", .5f, .5f, false);
    EXPECT_EQ(ground.Streams, original);
}

TEST(Shadeland, WaterfallCoveredAtItsSourceStaysEditableAndCanReappear)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return 8.f - x; });
    ASSERT_FALSE(Pour(ground, 0, 0).empty());
    ground.CommitStroke(0, 1);
    const auto before = ground.Streams;
    Brush brush;
    brush.Tool = "paint-sand";
    brush.Size = 1;
    brush.Strength = 1;
    brush.Seconds = .1f;
    ground.Distance = 8;
    ground.Input(brush, "down", .5f, .5f, false);
    ASSERT_FALSE(ground.Input(brush, "up", .5f, .5f, false).empty());
    ground.CommitStroke(1, 2);
    ASSERT_EQ(ground.Streams.size(), 1u);
    EXPECT_EQ(ground.Streams.front().Points.size(), 1u);
    ASSERT_TRUE(ground.Step(2, 1));
    EXPECT_EQ(ground.Streams, before);
    ASSERT_TRUE(ground.Step(1, 2));
    EXPECT_FALSE(Pour(ground, 0, 0, true).empty());
    EXPECT_TRUE(ground.Streams.empty());
}

TEST(Shadeland, WaterfallLoadingAnOlderCourseDoesNotContinueAcrossTheBeach)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return 7.f - x; });
    const auto stroke = nlohmann::json::parse(Pour(ground, 0, 0));
    const auto before = ground.Streams.front();
    for (int j = 0; j < 512; ++j)
        ground.BasePaint[(j * 512 + 263) * 4] = 255;
    ground.Reset();
    ground.Replay(stroke);
    ASSERT_EQ(ground.Streams.size(), 1u);
    EXPECT_EQ(ground.Streams.front().Points.front(), before.Points.front());
    EXPECT_GT(ground.Streams.front().Points.back().x, 2.);
    EXPECT_LT(ground.Streams.front().Points.back().x, 3.75);
}

TEST(Shadeland, WaterfallEmergesFromANarrowCleftBeforeSpreadingOverTheLip)
{
    World::Cascades falls;
    const World::Stream stream{4., {{0, 0}, {8, 0}}, true};
    falls.Append(stream, [](double x, double) { return 7. - std::max(0., x - 2.) * 3.; }, 0.);
    const auto& xyz = falls.Data[0];
    const auto& mark = falls.Data[1];
    double source = 0, lip = 0;
    float lastHeight = 100, lastTime = -1;
    for (size_t i = 0; i < mark.size() / 4 && mark[4 * i + 3] == -1; i += 2)
    {
        const double x = xyz[3 * i];
        if (i && x <= xyz[3 * (i - 2)])
            break;
        const double span = std::abs(xyz[3 * i + 2]);
        if (x == 0.)
            source = span;
        if (std::abs(x - 2.) < .1)
            lip = span;
        EXPECT_LE(xyz[3 * i + 1], lastHeight);
        EXPECT_GT(mark[4 * i + 1], lastTime);
        lastHeight = xyz[3 * i + 1];
        lastTime = mark[4 * i + 1];
    }
    EXPECT_GT(source, .25);
    EXPECT_LT(source, .55 * lip);
    EXPECT_GT(lip, 1.8);
    EXPECT_EQ(stream.Points.front(), glm::dvec2(0, 0));
}

TEST(Shadeland, OnlyFlowingSpringsGenerateBanksAtTheSource)
{
    World::Stream stream{4., {{5, 6}, {6, 6}, {10, 4}}, true};
    auto banks = [&]()
    {
        std::vector<glm::dvec2> locations;
        stream.SpringBanks([&](glm::dvec2 p, double size, double height, double yaw)
        {
            EXPECT_GT(size, 0.);
            EXPECT_GT(height, 0.);
            EXPECT_TRUE(std::isfinite(yaw));
            EXPECT_LT(glm::length(p - stream.Points.front()), stream.Width * .5);
            locations.push_back(p);
        });
        return locations;
    };
    const auto original = banks();
    EXPECT_FALSE(original.empty());
    stream.Points.back() = {12, 8};
    EXPECT_EQ(banks(), original);
    stream.Downhill = false;
    EXPECT_TRUE(banks().empty());
    stream.Downhill = true;
    stream.Points.resize(1);
    EXPECT_TRUE(banks().empty());
}

TEST(Shadeland, WaterfallCutsTwoLedgesAndRestoresTheBedWithOneStroke)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return 9.f - .32f * x; });
    const auto stroke = Pour(ground, 0, 0);
    ASSERT_FALSE(stroke.empty());
    ground.CommitStroke(0, 1);
    const auto carved = ground.Heights;
    const auto streams = ground.Streams;
    EXPECT_FALSE(carved == ground.Base);
    EXPECT_EQ(ground.Height(-3, 5), ground.BaseHeight(-3, 5));
    int drops = 0;
    bool steep = false;
    for (int i = -24; i < 0; ++i)
    {
        const double dy = ground.Height(i * .25, 0) - ground.Height((i + 1) * .25, 0);
        if (!steep && dy > .15)
            ++drops;
        steep = dy > .15;
    }
    EXPECT_GE(drops, 2);
    ASSERT_TRUE(ground.Step(1, 0));
    EXPECT_TRUE(ground.Heights == ground.Base);
    EXPECT_TRUE(ground.Streams.empty());
    ASSERT_TRUE(ground.Step(0, 1));
    EXPECT_TRUE(ground.Heights == carved);
    EXPECT_EQ(ground.Streams, streams);
    uint64_t revision = 0;
    ASSERT_TRUE(ParseStrokes("[" + stroke + "]", revision));
    ground.Reset();
    ground.Replay(nlohmann::json::parse(SerializeStrokes(revision)).at(0));
    EXPECT_TRUE(ground.Heights == carved);
    EXPECT_EQ(ground.Streams, streams);
}

TEST(Shadeland, WaterfallEraseRestoresTheFeederBedAndLeavesLegacyCoursesUntouched)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return 9.f - .32f * x; });
    auto stroke = nlohmann::json::parse(Pour(ground, 0, 0));
    ground.CommitStroke(0, 1);
    const auto fitted = ground.Streams.front();
    ASSERT_GE(fitted.Wet, 8u);
    const auto bed = ground.Heights;
    const auto spring = fitted.Inlet[fitted.Wet - 1];
    Brush brush;
    brush.Tool = "waterfall";
    ground.Eye = {spring.x, 40, spring.y};
    ground.Input(brush, "down", .5f, .5f, true);
    ASSERT_FALSE(ground.Input(brush, "up", .5f, .5f, true).empty());
    ground.CommitStroke(1, 2);
    EXPECT_TRUE(ground.Streams.empty());
    EXPECT_TRUE(ground.Heights == ground.Base);
    ASSERT_TRUE(ground.Step(2, 1));
    EXPECT_TRUE(ground.Heights == bed);
    EXPECT_EQ(ground.Streams.front(), fitted);
    ground.Reset();
    stroke["operations"].back().erase("channel");
    ground.Replay(stroke);
    EXPECT_TRUE(ground.Heights == ground.Base);
    EXPECT_TRUE(ground.Streams.front().Inlet.empty());
}

TEST(Shadeland, ErasingANeighboringRowOfWaterfallsLeavesNoRaisedBanks)
{
    IslandGround ground;
    WaterfallField(ground, [](float x, float) { return 9.f - .32f * x; });
    Brush brush;
    brush.Tool = "waterfall";
    brush.Size = 0;
    ground.Eye = {0, 40, 0};
    ground.Input(brush, "down", .5f, .5f, false);
    ground.Eye.z = 9;
    ground.Input(brush, "move", .5f, .5f, false);
    ASSERT_FALSE(ground.Input(brush, "up", .5f, .5f, false).empty());
    ground.CommitStroke(0, 1);
    ASSERT_GT(ground.Streams.size(), 3u);
    ASSERT_FALSE(ground.Heights == ground.Base);
    brush.Size = 1;
    ground.Eye.z = 4.5;
    ground.Input(brush, "down", .5f, .5f, true);
    ASSERT_FALSE(ground.Input(brush, "up", .5f, .5f, true).empty());
    ground.CommitStroke(1, 2);
    EXPECT_TRUE(ground.Streams.empty());
    EXPECT_TRUE(ground.Heights == ground.Base);
}

TEST(Shadeland, WaterfallPatternUsesMetersAcrossTheChangingSheet)
{
    for (double width : {.8, 3.8, 12.})
    {
        World::Cascades falls;
        const World::Stream stream{width, {{0, 0}, {8, 0}}, true};
        falls.Append(stream, [](double x, double) { return 7. - std::max(0., x - 3.) * 2.; }, 0.);
        const auto& xyz = falls.Data[0];
        const auto& mark = falls.Data[1];
        const auto& flow = falls.Data[2];
        ASSERT_EQ(flow.size(), mark.size());
        size_t samples = 0;
        for (size_t i = 0; i < mark.size() / 4; ++i)
        {
            if (mark[i * 4 + 3] != -1.f)
                continue;
            // The centerline runs down +X. The wet edge uses normalized U,
            // while every meter in -Z must cover one meter of the pattern.
            EXPECT_NEAR(flow[i * 4 + 2], -xyz[i * 3 + 2], 1e-5);
            EXPECT_LE(std::abs(mark[i * 4]), 1.14f);
            ++samples;
        }
        EXPECT_GT(samples, 500u);
    }
}

TEST(Shadeland, WaterfallSpraysOnEachSmallLandingAndAtSea)
{
    World::Cascades falls;
    const World::Stream stream{2., {{0, 0}, {12, 0}}, true};
    falls.Append(stream, [](double x, double)
    {
        return x < 2. ? 7. : x < 5. ? 6.55 : x < 8. ? 5.95 : -1.;
    }, 0.);
    const auto& xyz = falls.Data[0];
    const auto& mark = falls.Data[1];
    const auto& flow = falls.Data[2];
    std::array<int, 3> spray{};
    std::array<int, 2> foam{};
    for (size_t i = 0; i < mark.size() / 4; ++i)
    {
        const float h = xyz[3 * i + 1], kind = mark[4 * i + 3];
        if (kind > 1.5f)
        {
            if (std::abs(h - 6.69f) < .02f)
                ++spray[0];
            if (std::abs(h - 6.09f) < .02f)
                ++spray[1];
            if (h < .2f)
                ++spray[2];
        }
        if (flow.size() == mark.size() && kind == -1.f && flow[i * 4 + 3] > .1f)
        {
            if (std::abs(h - 6.69f) < .02f)
                ++foam[0];
            if (std::abs(h - 6.09f) < .02f)
                ++foam[1];
        }
    }
    for (auto count : spray)
        EXPECT_GT(count, 0);
    for (auto count : foam)
        EXPECT_GT(count, 0);
}

TEST(Shadeland, SpringVegetationFollowsTheWetHeadAndLeavesTheOutletClear)
{
    World::Stream stream{3., {{0, 0}, {8, 0}}, true};
    auto plants = [&]()
    {
        std::vector<glm::dvec2> points;
        stream.SpringPlants([&](auto p, double size, double yaw, bool)
        {
            EXPECT_TRUE(std::isfinite(yaw));
            EXPECT_GT(size, 0.);
            points.push_back(p);
        });
        return points;
    };
    const auto lip = plants();
    EXPECT_FALSE(lip.empty());
    EXPECT_EQ(lip, plants());
    stream.Inlet = {{-1, 0}, {-2, 0}, {-3, 0}};
    stream.Wet = stream.Inlet.size();
    const auto atSpring = plants();
    EXPECT_FALSE(atSpring.empty());
    for (auto p : atSpring)
    {
        EXPECT_LT(glm::length(p - stream.Inlet.back()), 1.5);
        EXPECT_TRUE(p.x < -3. || std::abs(p.y) > stream.BrookRadius());
    }
    stream.Points.resize(1);
    EXPECT_TRUE(plants().empty());
}
