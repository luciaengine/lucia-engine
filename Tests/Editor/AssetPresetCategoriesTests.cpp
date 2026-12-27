#include <gtest/gtest.h>

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetPresetCategories.h"
#include "Assets/AssetSearchProvider.h"
#include "Assets/AssetsDataProviders.h"

#include "../TestTempDir.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace GameEngine;

namespace
{
namespace fs = std::filesystem;

void TouchFile(const fs::path& path)
{
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << "{}";
}

TEST(AssetPresetCategoriesTests, DiscoversKnownPresetTypesWithVisualIcons)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("AssetPresetCategories_Known"));
    const fs::path root = temp.Path();

    TouchFile(root / "Foliage/Meadow.grass");
    TouchFile(root / "Water/Calm.oceanpreset");
    TouchFile(root / "Water/Deep.oceansettings");
    TouchFile(root / "Terrain/Alpine.terrainmatlib");
    TouchFile(root / "Sky/Sunny.daycycle.json");
    TouchFile(root / "FX/Sparks.particlestack");
    TouchFile(root / "Graphs/Clusters.graph");
    TouchFile(root / "Graphs/Locomotion.animgraph");
    // Non-preset files and dot-prefixed folders must be ignored.
    TouchFile(root / "Textures/Bark.png");
    TouchFile(root / "Scenes/Main.scene");
    TouchFile(root / ".Cache/Ignored.oceanpreset");
    TouchFile(root / ".Editor/Hidden.grass");

    const auto categories = DiscoverPresetCategories(root);
    ASSERT_EQ(categories.size(), 6u);

    EXPECT_EQ(categories[0].Id, "grass");
    EXPECT_EQ(categories[0].Label, "Grass Presets");
    EXPECT_EQ(categories[0].IconClass, "icon-preset-grass");
    ASSERT_EQ(categories[0].Files.size(), 1u);

    EXPECT_EQ(categories[1].Id, "ocean");
    EXPECT_EQ(categories[1].Label, "Ocean Presets");
    EXPECT_EQ(categories[1].IconClass, "icon-preset-ocean");
    ASSERT_EQ(categories[1].Files.size(), 2u);

    EXPECT_EQ(categories[2].Id, "terrain-materials");
    EXPECT_EQ(categories[2].Label, "Terrain Materials");
    EXPECT_EQ(categories[2].IconClass, "icon-preset-terrain-materials");
    ASSERT_EQ(categories[2].Files.size(), 1u);

    EXPECT_EQ(categories[3].Id, "day-cycle");
    EXPECT_EQ(categories[3].Label, "Day Cycles");
    EXPECT_EQ(categories[3].IconClass, "icon-preset-day-cycle");
    ASSERT_EQ(categories[3].Files.size(), 1u);

    EXPECT_EQ(categories[4].Id, "particles");
    EXPECT_EQ(categories[4].Label, "Particle Stacks");
    EXPECT_EQ(categories[4].IconClass, "icon-preset-particles");
    ASSERT_EQ(categories[4].Files.size(), 1u);

    EXPECT_EQ(categories[5].Id, "graph");
    EXPECT_EQ(categories[5].Label, "Graphs");
    EXPECT_EQ(categories[5].IconClass, "icon-preset-graph");
    ASSERT_EQ(categories[5].Files.size(), 2u);
}

TEST(AssetPresetCategoriesTests, AutoDiscoversNewUnknownPresetExtension)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("AssetPresetCategories_Auto"));
    const fs::path root = temp.Path();
    TouchFile(root / "Scenes/Main.scene");

    AssetsTreeDataProvider tree;
    tree.SetRootsFromDirectory(root);
    EXPECT_EQ(tree.GetChildCount(AssetsTreeDataProvider::kPresetsSectionId), 0);
    EXPECT_FALSE(tree.RefreshPresets());

    TouchFile(root / "Weather/Storm.weatherpreset");
    TouchFile(root / "General/Noon.preset");

    EXPECT_TRUE(tree.RefreshPresets());
    const int count = tree.GetChildCount(AssetsTreeDataProvider::kPresetsSectionId);
    ASSERT_EQ(count, 2);

    const TreeId firstId = tree.GetChildId(AssetsTreeDataProvider::kPresetsSectionId, 0);
    const TreeId secondId = tree.GetChildId(AssetsTreeDataProvider::kPresetsSectionId, 1);

    EXPECT_TRUE(tree.IsPresetCategory(firstId));
    EXPECT_EQ(tree.GetPresetCategoryId(firstId), "custom-preset");
    EXPECT_STREQ(tree.GetLabel(firstId), "Presets");
    EXPECT_EQ(tree.GetPresetCategoryIconClass(firstId), "icon-preset");

    EXPECT_TRUE(tree.IsPresetCategory(secondId));
    EXPECT_EQ(tree.GetPresetCategoryId(secondId), "custom-weather");
    EXPECT_STREQ(tree.GetLabel(secondId), "Weather Presets");
    EXPECT_EQ(tree.GetPresetCategoryIconClass(secondId), "icon-preset");
    EXPECT_EQ(tree.GetPresetCategoryFiles("custom-weather").size(), 1u);

    // Rescanning without disk changes reports unchanged.
    EXPECT_FALSE(tree.RefreshPresets());
}

TEST(AssetPresetCategoriesTests, VirtualPresetPathsResolveMatchingIconClasses)
{
    EXPECT_EQ(PresetIconClassForPath("preset://grass"), "icon-preset-grass");
    EXPECT_EQ(PresetIconClassForPath("preset://ocean"), "icon-preset-ocean");
    EXPECT_EQ(PresetIconClassForPath("preset://terrain-materials"), "icon-preset-terrain-materials");
    EXPECT_EQ(PresetIconClassForPath("preset://day-cycle"), "icon-preset-day-cycle");
    EXPECT_EQ(PresetIconClassForPath("preset://particles"), "icon-preset-particles");
    EXPECT_EQ(PresetIconClassForPath("preset://graph"), "icon-preset-graph");
    EXPECT_EQ(PresetIconClassForPath("preset://custom-weather"), "icon-preset");
    EXPECT_EQ(PresetIconClassForPath("Assets/Textures/Bark.png"), "");
}

TEST(AssetPresetCategoriesTests, AssetSearchProviderMapsPresetTypesToPresetIcons)
{
    EXPECT_EQ(AssetSearchProvider::GetIconClassForType(AssetType::OceanPreset), "icon-preset-ocean");
    EXPECT_EQ(AssetSearchProvider::GetIconClassForType(AssetType::OceanSettings), "icon-preset-ocean");
    EXPECT_EQ(AssetSearchProvider::GetIconClassForType(AssetType::OceanWaveSpectrum), "icon-preset-ocean");
    EXPECT_EQ(AssetSearchProvider::GetIconClassForType(AssetType::TerrainMaterialLibrary), "icon-preset-terrain-materials");
    EXPECT_EQ(AssetSearchProvider::GetIconClassForType(AssetType::TerrainHeightmap), "icon-preset-terrain-materials");
    EXPECT_EQ(AssetSearchProvider::GetIconClassForType(AssetType::TerrainHeightLayer), "icon-preset-terrain-materials");
    EXPECT_EQ(AssetSearchProvider::GetIconClassForType(AssetType::DayCycleProfile), "icon-preset-day-cycle");
    EXPECT_EQ(AssetSearchProvider::GetIconClassForType(AssetType::ParticleStack), "icon-preset-particles");
    EXPECT_EQ(AssetSearchProvider::GetIconClassForType(AssetType::Graph), "icon-preset-graph");
    EXPECT_EQ(AssetSearchProvider::GetIconClassForType(AssetType::AnimationGraph), "icon-preset-anim-graph");
}

TEST(AssetPresetCategoriesTests, GraphFilesResolveDistinctIconClassesByKind)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("AssetPresetCategories_GraphKinds"));
    const fs::path root = temp.Path();

    const auto writeFile = [&](const char* relPath, const char* content) {
        const fs::path fullPath = root / relPath;
        fs::create_directories(fullPath.parent_path());
        std::ofstream out(fullPath, std::ios::binary);
        out << content;
        return fullPath;
    };

    const fs::path gameLogic = writeFile("Graphs/Logic.graph", "{\n  \"kind\": \"game_logic\"\n}\n");
    const fs::path procedural = writeFile("Graphs/Scatter.graph", "{\n  \"version\": 1,\n  \"kind\": \"procedural_geometry\"\n}\n");
    const fs::path animation = writeFile("Graphs/Locomotion.animgraph", "{\n  \"kind\": \"animation\"\n}\n");
    const fs::path emptyGraph = writeFile("Graphs/Empty.graph", "{}\n");

    EXPECT_EQ(PresetIconClassForPath(gameLogic), "icon-preset-graph");
    EXPECT_EQ(PresetIconClassForPath(procedural), "icon-preset-procedural-graph");
    EXPECT_EQ(PresetIconClassForPath(animation), "icon-preset-anim-graph");
    EXPECT_EQ(PresetIconClassForPath(emptyGraph), "icon-preset-graph");

    const auto allClasses = AllPresetIconClasses();
    const auto hasClass = [&](std::string_view target) {
        for (const char* cls : allClasses)
        {
            if (target == cls)
                return true;
        }
        return false;
    };
    EXPECT_TRUE(hasClass("icon-preset-graph"));
    EXPECT_TRUE(hasClass("icon-preset-procedural-graph"));
    EXPECT_TRUE(hasClass("icon-preset-anim-graph"));

    // All graph kinds remain grouped under the single "graph" preset category in the sidebar tree.
    const auto categories = DiscoverPresetCategories(root);
    ASSERT_EQ(categories.size(), 1u);
    EXPECT_EQ(categories[0].Id, "graph");
    EXPECT_EQ(categories[0].IconClass, "icon-preset-graph");
    EXPECT_EQ(categories[0].Files.size(), 4u);
}

} // namespace
