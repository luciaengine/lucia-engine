#include <gtest/gtest.h>

#include "Graph/GraphModel.h"
#include "Graph/GraphNode/GraphNodeIcons.h"
#include "Graph/GraphNode/GraphNodeRegistry.h"
#include "StagedTestPaths.h"
#include "UI/UIElement.h"

#include <filesystem>
#include <fstream>
#include <regex>
#include <string>
#include <unordered_set>

using namespace GameEngine;

TEST(GraphNodeIconsTests, IconPathForStemFormatsGraphNodeSvgs)
{
    EXPECT_EQ(GraphNodeIcons::IconPathForStem("add"), "editor:Icons/GraphNodes/add.svg");
    EXPECT_EQ(GraphNodeIcons::IconPathForStem(""), "");
}

TEST(GraphNodeIconsTests, RegisteredTypesCarryTheirKindsStems)
{
    auto& reg = GraphNodeRegistry::Get();
    const NodeTypeMeta* add = reg.FindNodeMeta(Graph::kKindIdMaterial, "Add");
    ASSERT_NE(add, nullptr);
    EXPECT_EQ(add->IconStem, "add");

    /* Alias fidelity: both texture sampler spellings share one glyph. */
    const NodeTypeMeta* sample = reg.FindNodeMeta(Graph::kKindIdMaterial, "SampleTexture2D");
    ASSERT_NE(sample, nullptr);
    EXPECT_EQ(sample->IconStem, "sample2d");

    const NodeTypeMeta* clip = reg.Find("animation", "ClipPlayer");
    ASSERT_NE(clip, nullptr);
    EXPECT_EQ(clip->IconStem, "clip");
}

TEST(GraphNodeIconsTests, CategoryStemsResolvePerKindByFirstSegment)
{
    auto& reg = GraphNodeRegistry::Get();
    EXPECT_EQ(reg.CategoryIconStem(Graph::kKindIdMaterial, "Math"), "category-math");
    EXPECT_EQ(reg.CategoryIconStem(Graph::kKindIdMaterial, "Math/Basic"), "category-math");
    EXPECT_EQ(reg.CategoryIconStem("animation", "State Machine"), "category-state");
    EXPECT_EQ(reg.CategoryIconStem(Graph::kKindIdMaterial, "NotARealCategory"), "");
}

TEST(GraphNodeIconsTests, ApplyIconClassSwapsAndClears)
{
    UIElement element;
    GraphNodeIcons::ApplyIconClass(element, "add");
    EXPECT_TRUE(element.HasClass("gn-icon--add"));

    GraphNodeIcons::ApplyIconClass(element, "blend");
    EXPECT_FALSE(element.HasClass("gn-icon--add"));
    EXPECT_TRUE(element.HasClass("gn-icon--blend"));

    GraphNodeIcons::ApplyIconClass(element, {});
    EXPECT_FALSE(element.HasClass("gn-icon--blend"));
}

TEST(GraphNodeIconsTests, EveryRegisteredStemHasACssRule)
{
    namespace fs = std::filesystem;
    // StageEditorAssets stages the sheet beside the Editor binary, so it lives under this
    // test's OWN configuration: <build>/bin/<Config>/Apps/Editor/. Anchored to the test
    // executable rather than the working directory, which is what a spelled-out list of
    // configurations gets wrong two ways: a configuration nobody listed skips silently, and
    // a listed sibling's stale sheet answers for the configuration actually under test.
    fs::path stagedConfigDir = TestPaths::ExecutableDirectory();
    if (stagedConfigDir.filename() == "Tests")
        stagedConfigDir = stagedConfigDir.parent_path();

    fs::path css;
    for (const char* relative :
         {"Apps/Editor/Assets/UI/theme/graph-node-icons.css",
          "Apps/Editor/Editor.app/Contents/Resources/Assets/UI/theme/graph-node-icons.css"})
    {
        const fs::path candidate = stagedConfigDir / relative;
        if (fs::exists(candidate))
        {
            css = candidate;
            break;
        }
    }
    // EditorTests does not depend on StageEditorAssets, so a tests-only build legitimately
    // has no staged sheet to check against.
    if (css.empty())
        GTEST_SKIP() << "staged graph-node-icons.css not found under " << stagedConfigDir.string()
                     << " (build the Editor target to stage it)";

    std::ifstream in(css);
    std::string sheet((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    auto& reg = GraphNodeRegistry::Get();
    for (std::string_view kind : {Graph::kKindIdMaterial, Graph::kKindIdGameLogic,
                                  std::string_view("animation"),
                                  Graph::kKindIdProceduralGeometry})
    {
        for (const NodeTypeMeta& meta : reg.GetAllTypes(kind))
        {
            if (meta.IconStem.empty())
                continue;
            EXPECT_NE(sheet.find(".gn-icon--" + meta.IconStem), std::string::npos)
                << kind << "/" << meta.TypeId << " stem '" << meta.IconStem
                << "' has no CSS rule";
        }
    }
}

TEST(GraphNodeIconsTests, ProceduralGeometryNodesAndCategoriesHaveUniqueIconsAndSvgs)
{
    namespace fs = std::filesystem;
    fs::path stagedConfigDir = TestPaths::ExecutableDirectory();
    if (stagedConfigDir.filename() == "Tests")
        stagedConfigDir = stagedConfigDir.parent_path();

    fs::path iconsDir;
    for (const char* relative :
         {"Apps/Editor/Assets/Icons/GraphNodes",
          "Apps/Editor/Editor.app/Contents/Resources/Assets/Icons/GraphNodes"})
    {
        const fs::path candidate = stagedConfigDir / relative;
        if (fs::exists(candidate))
        {
            iconsDir = candidate;
            break;
        }
    }

    auto& reg = GraphNodeRegistry::Get();
    const auto pgTypes = reg.GetAllTypes(Graph::kKindIdProceduralGeometry);
    ASSERT_GE(pgTypes.size(), 22u);

    std::unordered_set<std::string> seenStems;
    for (const NodeTypeMeta& meta : pgTypes)
    {
        EXPECT_FALSE(meta.IconStem.empty()) << "Missing IconStem for " << meta.TypeId;
        EXPECT_TRUE(seenStems.insert(meta.IconStem).second)
            << "Duplicate IconStem '" << meta.IconStem << "' on " << meta.TypeId;
        if (!iconsDir.empty())
        {
            EXPECT_TRUE(fs::exists(iconsDir / (meta.IconStem + ".svg")))
                << "Missing SVG for " << meta.TypeId << " (" << meta.IconStem << ".svg)";
        }
    }

    for (const std::string& category : reg.GetCategories(Graph::kKindIdProceduralGeometry))
    {
        const std::string catStem = reg.CategoryIconStem(Graph::kKindIdProceduralGeometry, category);
        EXPECT_FALSE(catStem.empty()) << "Missing category icon for " << category;
        if (!iconsDir.empty() && !catStem.empty())
        {
            EXPECT_TRUE(fs::exists(iconsDir / (catStem + ".svg")))
                << "Missing category SVG for " << category << " (" << catStem << ".svg)";
        }
    }

    if (!iconsDir.empty())
    {
        static const std::regex kHexColor(R"(#[0-9A-Fa-f]{6})");
        auto countColors = [&](const fs::path& svgPath) {
            std::ifstream in(svgPath);
            std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            std::unordered_set<std::string> colors;
            for (std::sregex_iterator it(body.begin(), body.end(), kHexColor), end; it != end; ++it)
            {
                std::string hex = it->str();
                for (char& ch : hex)
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (hex != "#ffffff" && hex != "#000000")
                    colors.insert(hex);
            }
            return colors.size();
        };
        for (const std::string& stem : seenStems)
            EXPECT_GE(countColors(iconsDir / (stem + ".svg")), 2u) << "Expected multi-colored SVG: " << stem;
        for (const char* cat : {"category-attributes", "category-clustering", "category-filtering"})
            EXPECT_GE(countColors(iconsDir / (std::string(cat) + ".svg")), 2u) << "Expected multi-colored SVG: " << cat;
        EXPECT_GE(countColors(iconsDir.parent_path() / "state-tree.svg"), 2u);
    }
}

TEST(GraphNodeIconsTests, AllGraphNodeSvgsAndVfxIconsAreMultiColoredAndCssMapped)
{
    namespace fs = std::filesystem;
    fs::path stagedConfigDir = TestPaths::ExecutableDirectory();
    if (stagedConfigDir.filename() == "Tests")
        stagedConfigDir = stagedConfigDir.parent_path();

    fs::path iconsDir;
    fs::path cssPath;
    for (const char* relative :
         {"Apps/Editor/Assets",
          "Apps/Editor/Editor.app/Contents/Resources/Assets"})
    {
        const fs::path candidateIcons = stagedConfigDir / relative / "Icons" / "GraphNodes";
        const fs::path candidateCss = stagedConfigDir / relative / "UI" / "theme" / "graph-node-icons.css";
        if (fs::exists(candidateIcons) && fs::exists(candidateCss))
        {
            iconsDir = candidateIcons;
            cssPath = candidateCss;
            break;
        }
    }
    if (iconsDir.empty())
        GTEST_SKIP() << "staged GraphNodes icons/CSS not found under " << stagedConfigDir.string();

    static const std::regex kHexColor(R"(#[0-9A-Fa-f]{6})");
    auto countColors = [&](const fs::path& svgPath) {
        std::ifstream in(svgPath);
        std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::unordered_set<std::string> colors;
        for (std::sregex_iterator it(body.begin(), body.end(), kHexColor), end; it != end; ++it)
        {
            std::string hex = it->str();
            for (char& ch : hex)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (hex != "#ffffff" && hex != "#000000")
                colors.insert(hex);
        }
        return colors.size();
    };

    size_t svgCount = 0u;
    for (const fs::directory_entry& entry : fs::directory_iterator(iconsDir))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".svg")
            continue;
        ++svgCount;
        EXPECT_GE(countColors(entry.path()), 2u) << "Expected multi-colored SVG: " << entry.path().filename().string();
    }
    EXPECT_GE(svgCount, 199u);
    EXPECT_GE(countColors(iconsDir.parent_path() / "VfxGraph.svg"), 2u);

    std::ifstream inCss(cssPath);
    std::string css((std::istreambuf_iterator<char>(inCss)), std::istreambuf_iterator<char>());
    for (const char* stem : {
             "category-vfx-spawn", "category-vfx-init", "category-vfx-force",
             "category-vfx-overlife", "category-vfx-collision", "category-vfx-output",
             "vfx-spawn-rate", "vfx-spawn-burst", "vfx-spawn-periodic", "vfx-spawn-distance",
             "vfx-init-sphere", "vfx-init-box", "vfx-init-cone", "vfx-init-ring",
             "vfx-init-velocity", "vfx-init-velocity-cone", "vfx-init-lifetime",
             "vfx-init-size", "vfx-init-color", "vfx-init-rotation",
             "vfx-force-gravity", "vfx-force-curl", "vfx-force-drag", "vfx-force-vortex",
             "vfx-force-attractor", "vfx-force-wind", "vfx-force-turbulence",
             "vfx-color-over-life", "vfx-size-over-life", "vfx-alpha-over-life",
             "vfx-velocity-over-life", "vfx-rotation-over-life", "vfx-subuv-animation",
             "vfx-collision-plane",
             "vfx-billboard-output", "vfx-ribbon-output", "vfx-mesh-output",
         })
    {
        EXPECT_TRUE(fs::exists(iconsDir / (std::string(stem) + ".svg"))) << "Missing VFX SVG: " << stem;
        EXPECT_NE(css.find(std::string(".gn-icon--") + stem), std::string::npos) << "Missing VFX CSS rule: " << stem;
    }
}
