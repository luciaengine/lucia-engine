#include "FileSystem/SharedFileRead.h"
#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Mathematics/Vector2.h"
#include "ProcThreeTreeGlbExporter.h"
#include "ProcThreeTreeNativeBackend.h"
#include "Stylized/PlantCycle.h"
#include "Stylized/PlantBuilder.h"
#include "Stylized/Vegetation.h"
#include "Stylized/VegetationPaint.h"
#include "TestTempDir.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <fstream>
#include <set>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Json = nlohmann::json;

Json Recipe(int index)
{
    auto j = Json::parse(VegetationRecipe(index));
    j["detail"] = 0.1;
    return j;
}

testing::AssertionResult Generate(const Json& recipe, GeneratedAsset& asset, bool maps = true)
{
    GenerationOptions options;
    options.GenerateLODs = false;
    options.GenerateMaps = maps;
    std::string fallback, error;
    if (!TryGenerateAssetNative(recipe.dump(), options, asset, fallback, error))
        return testing::AssertionFailure() << fallback << " " << error;
    return testing::AssertionSuccess();
}

TEST(StylizedVegetation, EveryHabitatHasTenBoundedMeshesWithWindAndAtlasCoordinates)
{
    std::set<int> indices;
    for (int habitat = 0; habitat < kHabitatCount; ++habitat)
    {
        SCOPED_TRACE(HabitatName(habitat));
        for (int slot = 0; slot < kSpecimensPerHabitat; ++slot)
        {
            const int index = SpecimenIndex(habitat, slot);
            SCOPED_TRACE(SpecimenName(index));
            ASSERT_TRUE(indices.insert(index).second);
            EXPECT_EQ(SpecimenHabitat(index), habitat);
            EXPECT_EQ(SpecimenSlot(index), slot);
            GeneratedAsset asset;
            ASSERT_TRUE(Generate(Recipe(index), asset, false));
            EXPECT_EQ(asset.Species, SpecimenName(index));
            const bool tree = slot < 4 && habitat != 7 && index != 46 && index != 12;
            EXPECT_EQ(asset.MatParams.FixedBase, slot == 9 || index == 6 || tree);
            EXPECT_FALSE(asset.LeafMaps.HasData());
            EXPECT_GT(asset.Stats.TotalTriangles, 0u);
            EXPECT_GT(asset.Bounds.halfExtents.y, 0.f);
            EXPECT_TRUE(std::isfinite(asset.Bounds.Radius()));
            for (const auto* mesh : {&asset.Wood, &asset.Foliage})
            {
                EXPECT_EQ(mesh->Indices.size() % 3, 0u);
                EXPECT_TRUE(std::ranges::all_of(mesh->Indices, [&](auto i) { return i < mesh->Vertices.size(); }));
                EXPECT_EQ(mesh->Color0.size(), mesh->Vertices.size() * 4);
                EXPECT_EQ(mesh->TexCoords1.size(), mesh->Vertices.size() * 2);
                const auto unit = [](float x) { return x >= 0 && x <= 1; };
                EXPECT_TRUE(std::ranges::all_of(mesh->TexCoords1, unit));
                EXPECT_TRUE(std::ranges::all_of(mesh->Vertices, [&](const Vertex& v) {
                    for (int axis = 0; axis < 3; ++axis)
                        if (!std::isfinite(v.Position[axis]) || !std::isfinite(v.Normal[axis]) ||
                            std::abs(v.Position[axis] - asset.Bounds.center[axis]) > asset.Bounds.halfExtents[axis] + 1e-4f)
                            return false;
                    return unit(v.TexCoords[0]) && unit(v.TexCoords[1]);
                }));
            }
        }
    }
    EXPECT_EQ(indices.size(), 110u);
    EXPECT_EQ(SpecimenIndex(10, 8), 98);
    EXPECT_EQ(SpecimenIndex(0, 9), 99);
}

TEST(StylizedVegetation, DetailControlsTriangleAndTextureBudgets)
{
    auto recipe = Recipe(0);
    GeneratedAsset low, high;
    ASSERT_TRUE(Generate(recipe, low));
    recipe["detail"] = 0.7;
    ASSERT_TRUE(Generate(recipe, high));
    EXPECT_LT(low.Stats.TotalTriangles, high.Stats.TotalTriangles);
    EXPECT_LT(low.LeafMaps.Albedo.Width, high.LeafMaps.Albedo.Width);
    EXPECT_LT(low.BarkMaps.Normal.Width, high.BarkMaps.Normal.Width);
    EXPECT_EQ(high.LeafMaps.Orm.Height, high.LeafMaps.Albedo.Height);
}

TEST(StylizedVegetation, LayeredSpritesKeepTheirWindWhenMapsAreCached)
{
    for (const auto* output : {"painted", "pixel"})
    {
        SCOPED_TRACE(output);
        auto recipe = Recipe(0);
        recipe["output"] = output;
        recipe["pixels"] = 64;
        GeneratedAsset first, cached;
        ASSERT_TRUE(Generate(recipe, first));
        ASSERT_TRUE(Generate(recipe, cached, false));
        EXPECT_TRUE(first.MatParams.IsCard);
        EXPECT_TRUE(first.Wood.Vertices.empty());
        EXPECT_TRUE(first.Colliders.empty());
        EXPECT_FALSE(cached.LeafMaps.HasData());
        ASSERT_TRUE(first.LeafMaps.HasData());
        const auto& tex = first.LeafMaps.Albedo;
        EXPECT_EQ(std::max(tex.Width, tex.Height), first.MatParams.PixelArt ? 128u : 512u);
        EXPECT_EQ(first.MatParams.PixelArt, recipe["output"] == "pixel");
        EXPECT_EQ(tex.Mips.size(), first.MatParams.PixelArt ? 1u : 4u);
        const auto& base = tex.Mips.front().Data;
        bool padded = false;
        for (size_t p = 0; p < base.size(); p += 4)
            padded |= base[p + 3] == 0 && (base[p] || base[p + 1] || base[p + 2]);
        EXPECT_TRUE(padded);
        std::set<float> depths;
        for (const auto& vertex : first.Foliage.Vertices)
            depths.insert(vertex.Position[2]);
        EXPECT_EQ(depths.size(), 4u);
        const auto& wind = first.Foliage.TexCoords1;
        ASSERT_EQ(wind.size(), first.Foliage.Vertices.size() * 2);
        EXPECT_EQ(wind, cached.Foliage.TexCoords1);
        bool flexible = false, fixed = false;
        for (size_t i = 0; i < wind.size(); i += 2)
        {
            flexible |= wind[i] > 0;
            fixed |= wind[i] < 0;
        }
        EXPECT_TRUE(flexible && fixed);
    }
}

TEST(StylizedVegetation, TreesAnchorWoodAndKeepIndependentFoliageMotion)
{
    for (const int index : {0, 45, 54})
        for (const auto* output : {"model", "painted", "pixel"})
        {
            SCOPED_TRACE(index);
            SCOPED_TRACE(output);
            auto recipe = Recipe(index);
            recipe["output"] = output;
            GeneratedAsset plant;
            ASSERT_TRUE(Generate(recipe, plant, false));
            EXPECT_TRUE(plant.MatParams.FixedBase);
            EXPECT_TRUE(plant.MatParams.Unlit);
            const auto& weights = plant.Foliage.TexCoords1;
            size_t moving = 0, anchored = 0;
            for (size_t i = 0; i < weights.size(); i += 2)
            {
                moving += weights[i] > 0;
                anchored += weights[i] < 0;
            }
            EXPECT_GT(moving, 0u);
            if (plant.MatParams.IsCard)
                EXPECT_GT(anchored, 0u);
            else
                EXPECT_FALSE(plant.Wood.Vertices.empty());
        }
    for (const int index : {7, 46, 64})
    {
        GeneratedAsset plant;
        ASSERT_TRUE(Generate(Recipe(index), plant, false));
        EXPECT_FALSE(plant.MatParams.FixedBase);
    }
}

TEST(StylizedVegetation, EachLayerHugsEveryOpaqueTexelAndPreservesOpenings)
{
    for (const auto* output : {"pixel", "painted"})
    {
        auto recipe = Recipe(8);
        recipe["output"] = output;
        recipe["detail"] = 0.9;
        GeneratedAsset asset;
        ASSERT_TRUE(Generate(recipe, asset));
        const auto& mesh = asset.Foliage;
        const auto& atlas = asset.LeafMaps.Albedo.Mips.front();
        std::vector<bool> covered(atlas.Width * atlas.Height);
        double area = 0;
        for (size_t i = 0; i < mesh.Indices.size(); i += 3)
        {
            const auto corner = [&](int k) {
                const auto& v = mesh.Vertices[mesh.Indices[i + k]];
                return Mathematics::Vector2{v.TexCoords[0] * atlas.Width, v.TexCoords[1] * atlas.Height};
            };
            const auto a = corner(0), b = corner(1), c = corner(2);
            const auto cross = [](auto x, auto y) { return x.x * y.y - x.y * y.x; };
            const float twiceArea = cross(b - a, c - a);
            ASSERT_GT(twiceArea, 0);
            area += twiceArea * 0.5;
            for (int y = int(std::min({a.y,b.y,c.y})); y + 0.5f < std::max({a.y,b.y,c.y}); ++y)
                for (int x = int(std::min({a.x,b.x,c.x})); x + 0.5f < std::max({a.x,b.x,c.x}); ++x)
                {
                    const Mathematics::Vector2 p{x+0.5f,y+0.5f};
                    if (cross(b-a,p-a) >= -0.01f && cross(c-b,p-b) >= -0.01f && cross(a-c,p-c) >= -0.01f)
                        covered[y * atlas.Width + x] = true;
                }
        }
        size_t solid = 0, missing = 0;
        for (size_t i = 0; i < covered.size(); ++i)
        {
            if (atlas.Data[i * 4 + 3])
            {
                ++solid;
                if (!covered[i])
                    ++missing;
            }
        }
        EXPECT_GT(solid, 0u);
        EXPECT_EQ(missing, 0u);
        EXPECT_NEAR(area, double(solid), solid * 0.001);
    }
}

TEST(StylizedVegetation, DescriptorValidatesOutputAndOnlyShowsApplicableControls)
{
    auto recipe = Recipe(0);
    recipe["density"] = 100;
    recipe["seed"] = -13;
    InspectorDescriptor descriptor;
    std::string error;
    ASSERT_TRUE(DescribeVegetation(recipe.dump(), descriptor, error)) << error;
    EXPECT_EQ(descriptor.Seed, 0);
    ASSERT_FALSE(descriptor.Tabs.empty());
    ASSERT_FALSE(descriptor.Tabs.front().Sections.empty());
    const auto hasField = [&](std::string_view key) {
        const auto& fields = descriptor.Tabs.at(0).Sections.at(0).Fields;
        return std::ranges::find(fields, key, &InspectorField::Key) != fields.end();
    };
    EXPECT_TRUE(hasField("detail"));
    EXPECT_TRUE(hasField("maturity"));
    EXPECT_TRUE(hasField("growSeconds"));
    EXPECT_TRUE(hasField("season"));
    EXPECT_TRUE(hasField("yearSeconds"));
    EXPECT_FALSE(hasField("pixels"));
    EXPECT_FALSE(hasField("hollowWidth"));
    EXPECT_FALSE(hasField("blossomSize"));
    EXPECT_FALSE(hasField("influence"));
    EXPECT_EQ(Json::parse(descriptor.RecipeJson).at("density").get<double>(), 1.6);
    recipe["output"] = "pixel";
    ASSERT_TRUE(DescribeVegetation(recipe.dump(), descriptor, error)) << error;
    EXPECT_TRUE(hasField("pixels"));
    for (auto invalid : {"{}", R"({"specimen":110})", R"({"specimen":0,"style":{"palette":[]}})",
                         R"({"specimen":4,"output":"unknown"})", R"({"specimen":9,"detail":"low"})",
                         R"({"specimen":0,"season":"invalid"})", R"({"specimen":0,"growSeconds":true})"})
    {
        EXPECT_FALSE(DescribeVegetation(invalid, descriptor, error));
        EXPECT_FALSE(error.empty());
    }
}

TEST(StylizedVegetation, ScaffoldBranchesInheritTrunkGrainAcrossTheCollar)
{
    for (const int habitat : {5, 6})
        for (const float detail : {0.1f, 0.65f, 1.0f})
        {
            SCOPED_TRACE(habitat);
            SCOPED_TRACE(detail);
            GeneratedAsset plant;
            auto recipe = Recipe(SpecimenIndex(habitat, 0));
            recipe["detail"] = detail;
            ASSERT_TRUE(Generate(recipe, plant, false));
            const auto& wood = plant.Wood;
            size_t contact = 0, transition = 0;
            for (size_t i = 0; i < wood.Vertices.size(); ++i)
            {
                const float weight = 1 - wood.Color0[i * 4 + 3];
                if (weight <= 0)
                    continue;
                ASSERT_LE(weight, 1);
                const auto& v = wood.Vertices[i];
                for (int k = 0; k < 2; ++k)
                {
                    ASSERT_LT(v.TexCoords[k], 0.25f);
                    ASSERT_GE(wood.TexCoords1[i * 2 + k], 0.0049f);
                    ASSERT_LE(wood.TexCoords1[i * 2 + k], 0.2451f);
                }
                // Exclude the passage so it cannot hide a missing branch blend.
                if (habitat == 6 && v.Position[1] < 4)
                    continue;
                contact += weight > 0.95f;
                transition += weight > 0.15f && weight < 0.85f;
            }
            EXPECT_GT(contact, 8u);
            EXPECT_GT(transition, 8u);
        }
}

TEST(StylizedVegetation, SequoiaPassageInheritsTheBrokenBarkEdge)
{
    for (const float detail : {0.1f, 0.65f, 1.0f})
    {
        SCOPED_TRACE(detail);
        auto recipe = Recipe(SpecimenIndex(6, 0));
        recipe["detail"] = detail;
        GeneratedAsset plant;
        ASSERT_TRUE(Generate(recipe, plant, false));
        const auto& wood = plant.Wood;
        std::map<std::array<int, 3>, size_t> outside;
        int front = 0, back = 0, rootSeams = 0;
        for (size_t i = 0; i < wood.Vertices.size(); ++i)
        {
            const auto& v = wood.Vertices[i];
            const auto* p = v.Position;
            if (p[1] > 4 || p[1] < 0.1f || v.TexCoords[0] > 0.25f || v.TexCoords[1] > 0.25f)
                continue;
            const std::array<int, 3> key{int(std::round(p[0] * 10000)), int(std::round(p[1] * 10000)),
                                         int(std::round(p[2] * 10000))};
            const auto [it, fresh] = outside.emplace(key, i);
            if (fresh || wood.Color0[i * 4 + 3] > 0.001f)
                continue;
            const size_t j = it->second;
            // The passage meets the trunk's primary chart. At the wrap of
            // an embedded root both sides use the projected trunk chart.
            const bool root = wood.Color0[4 * j + 3] <= 0.001f;
            for (int k = 0; k < 2; ++k)
            {
                const float source = root ? wood.TexCoords1[j * 2 + k] : wood.Vertices[j].TexCoords[k];
                ASSERT_FLOAT_EQ(wood.TexCoords1[i * 2 + k], source);
            }
            for (int k = 0; k < 3; ++k)
            {
                ASSERT_FLOAT_EQ(wood.Color0[4 * i + k], wood.Color0[4 * j + k]);
                ASSERT_FLOAT_EQ(v.Normal[k], wood.Vertices[j].Normal[k]);
            }
            if (root)
                ++rootSeams;
            else if (p[2] < 0)
                ++front;
            else
                ++back;
        }
        EXPECT_GT(rootSeams, 0);
        EXPECT_GE(front, 8);
        EXPECT_GE(back, 8);
    }
}

TEST(StylizedVegetation, SequoiaControlsShapeTheHollowAndBrokenLeaderIndependently)
{
    InspectorDescriptor descriptor;
    std::string error;
    auto recipe = Recipe(SpecimenIndex(6, 0));
    ASSERT_TRUE(DescribeVegetation(recipe.dump(), descriptor, error)) << error;
    const auto& fields = descriptor.Tabs.at(0).Sections.at(0).Fields;
    for (auto key : {"hollowWidth", "rootFlare", "crownBreak", "barkRelief", "limbReach"})
        EXPECT_NE(std::ranges::find(fields, key, &InspectorField::Key), fields.end()) << key;
    GeneratedAsset small, wide, broken;
    recipe["hollowWidth"] = 0.7;
    ASSERT_TRUE(Generate(recipe, small, false));
    recipe["hollowWidth"] = 1.4;
    ASSERT_TRUE(Generate(recipe, wide, false));
    recipe["crownBreak"] = 0.2;
    ASSERT_TRUE(Generate(recipe, broken, false));
    const auto clearance = [](const Mesh& wood) {
        float gap = 10;
        for (const auto& v : wood.Vertices)
            if (v.Position[1] < 0.2f && v.TexCoords[0] < 0.25f && v.TexCoords[1] < 0.25f)
                gap = std::min(gap, std::abs(v.Position[0]));
        return gap;
    };
    EXPECT_GT(clearance(wide.Wood), clearance(small.Wood) + 0.08f);
    // A lateral can reach above the broken leader. Measure the central
    // wood itself rather than the bounding box of the entire crown.
    const auto rim = [](const Mesh& wood) {
        float height = 0;
        for (const auto& v : wood.Vertices)
            if (std::abs(v.Position[0]) < 1.5f && std::abs(v.Position[2]) < 1.5f)
                height = std::max(height, v.Position[1]);
        return height;
    };
    EXPECT_GT(rim(wide.Wood), rim(broken.Wood) + 0.4f);
}

TEST(StylizedVegetation, EachPlantHasAnIndependentGrowthClockAndContinuousYear)
{
    auto recipe = Recipe(0);
    recipe["maturity"] = 0.05;
    recipe["growSeconds"] = 10;
    recipe["yearSeconds"] = 40;
    const auto cycle = ReadPlantCycle(recipe);
    ASSERT_TRUE(cycle.Animated());
    const auto young = cycle.At(0), middle = cycle.At(5), mature = cycle.At(10);
    EXPECT_LT(young.Height, middle.Height);
    EXPECT_LT(middle.Height, mature.Height);
    EXPECT_LT(middle.Spread, middle.Height);
    EXPECT_FLOAT_EQ(mature.Spread, 1);
    EXPECT_EQ(mature, cycle.At(50));
    EXPECT_EQ(young.Palette, cycle.At(40).Palette);
    EXPECT_GT(young.Palette[1], young.Palette[0]);
    EXPECT_GT(mature.Palette[0], mature.Palette[1]);
    EXPECT_GT(cycle.At(20).Palette[2], 1);
    EXPECT_GT(cycle.At(30).Palette[1], 1);
    EXPECT_NEAR(cycle.At(39.999).Palette[1], young.Palette[1], 0.00001);
    GenerationOptions options;
    options.AnimatePlantCycle = true;
    options.GenerateMaps = false;
    options.GenerateLODs = false;
    GeneratedAsset asset, grown;
    std::string fallback, error;
    ASSERT_TRUE(TryGenerateAssetNative(recipe.dump(), options, asset, fallback, error)) << error;
    ASSERT_TRUE(Generate(Recipe(0), grown, false));
    EXPECT_EQ(asset.Bounds.halfExtents.y, grown.Bounds.halfExtents.y);
    EXPECT_TRUE(asset.Foliage.Color0 == grown.Foliage.Color0);
}

TEST(StylizedVegetation, SeasonAndMaturityAffectAllThreeOutputsWithoutGrowingStone)
{
    for (auto mode : {"model", "painted", "pixel"})
    {
        auto recipe = Recipe(0);
        recipe["output"] = mode;
        GeneratedAsset summer, autumn, young;
        recipe["season"] = "summer";
        ASSERT_TRUE(Generate(recipe, summer));
        recipe["season"] = "autumn";
        ASSERT_TRUE(Generate(recipe, autumn));
        if (autumn.MatParams.IsCard)
            EXPECT_TRUE(summer.LeafMaps.Albedo.Mips.front().Data != autumn.LeafMaps.Albedo.Mips.front().Data);
        else
            EXPECT_TRUE(summer.Foliage.Color0 != autumn.Foliage.Color0);
        recipe["maturity"] = 0.1;
        ASSERT_TRUE(Generate(recipe, young));
        EXPECT_LT(young.Bounds.halfExtents.y, autumn.Bounds.halfExtents.y * 0.5f);
        EXPECT_LT(young.Bounds.halfExtents.x / young.Bounds.halfExtents.y,
                  autumn.Bounds.halfExtents.x / autumn.Bounds.halfExtents.y);
    }
    auto rock = Recipe(SpecimenIndex(0, 9));
    GeneratedAsset before, after;
    ASSERT_TRUE(Generate(rock, before, false));
    rock["maturity"] = 0;
    ASSERT_TRUE(Generate(rock, after, false));
    EXPECT_EQ(before.Bounds.halfExtents.y, after.Bounds.halfExtents.y);
}

TEST(StylizedVegetation, ReferenceEmbedsForegroundColorsAndSurvivesRemovalOfSource)
{
    TestUtils::ScopedTempDir dir(TestUtils::MakeUniqueTempDirectory("vegetation-style"));
    auto recipe = Recipe(0).dump();
    auto path = dir.Path() / "swatch.png";
    std::string error;
    const auto original = recipe;
    EXPECT_FALSE(ApplyStyleReference(path, recipe, error));
    std::vector<uint8_t> pixels(8 * 8 * 4);
    ASSERT_TRUE(Image::WritePngFile(path, pixels, 8, 8));
    EXPECT_FALSE(ApplyStyleReference(path, recipe, error));
    EXPECT_EQ(recipe, original);
    std::fill(pixels.begin(), pixels.end(), 255);
    for (int y = 2; y < 6; ++y)
        for (int x = 2; x < 6; ++x)
        {
            const int index = (8 * y + x) * 4;
            pixels[index] = x < 4 ? 160 : 32;
            pixels[index + 1] = 32;
            pixels[index + 2] = 64;
        }
    ASSERT_TRUE(Image::WritePngFile(path, pixels, 8, 8));
    ASSERT_TRUE(ApplyStyleReference(path, recipe, error)) << error;
    ASSERT_TRUE(std::filesystem::remove(path));
    EXPECT_EQ(recipe.find("vegetation-style"), std::string::npos);
    const auto style = Json::parse(recipe).at("style");
    EXPECT_EQ(style.at("name"), "swatch.png");
    EXPECT_EQ(style.at("palette").size(), 2u);
    EXPECT_GT(style.at("contrast").get<float>(), 0);
    EXPECT_GT(style.at("detail").get<float>(), 0);
    InspectorDescriptor descriptor;
    ASSERT_TRUE(DescribeVegetation(recipe, descriptor, error)) << error;
    const auto& fields = descriptor.Tabs.at(0).Sections.at(0).Fields;
    EXPECT_NE(std::ranges::find(fields, "influence", &InspectorField::Key), fields.end());
    GeneratedAsset before, after;
    ASSERT_TRUE(Generate(Json::parse(original), before, false));
    ASSERT_TRUE(Generate(Json::parse(recipe), after, false));
    EXPECT_NE(before.Foliage.Color0, after.Foliage.Color0);
}

TEST(StylizedVegetation, ExportEmbedsMorphAnimationAndTextures)
{
    TestUtils::ScopedTempDir dir(TestUtils::MakeUniqueTempDirectory("vegetation-glb"));
    GeneratedAsset asset;
    ASSERT_TRUE(Generate(Recipe(0), asset));
    std::string error;
    const auto path = dir.Path() / "oak.glb";
    ASSERT_TRUE(ExportGeneratedAssetToGlb(asset, path, &error)) << error;
    std::ifstream file(path, std::ios::binary);
    uint32_t header[5]{};
    ASSERT_TRUE(file.read(reinterpret_cast<char*>(header), sizeof(header)));
    ASSERT_EQ(header[0], 0x46546c67u);
    ASSERT_EQ(header[4], 0x4e4f534au);
    ASSERT_LT(header[3], header[2]);
    std::string text(header[3], ' ');
    ASSERT_TRUE(file.read(text.data(), header[3]));
    const auto gltf = Json::parse(text);
    const auto& mesh = gltf.at("meshes").at(0);
    const auto& clip = gltf.at("animations").at(0);
    EXPECT_EQ(clip.at("channels").at(0).at("target").at("path"), "weights");
    const auto& sampler = clip.at("samplers").at(0);
    const auto& accessors = gltf.at("accessors");
    const auto count = [&](const Json& index) { return accessors.at(index.get<size_t>()).at("count").get<size_t>(); };
    const auto keys = count(sampler.at("input"));
    ASSERT_GT(keys, 1u);
    ASSERT_FALSE(mesh.at("weights").empty());
    EXPECT_EQ(count(sampler.at("output")), keys * mesh.at("weights").size());
    for (const auto& part : mesh.at("primitives"))
    {
        EXPECT_EQ(part.at("targets").size(), mesh.at("weights").size());
        for (const auto& target : part.at("targets"))
            EXPECT_EQ(count(target.at("POSITION")), count(part.at("attributes").at("POSITION")));
    }
    for (const auto& target : mesh.at("primitives").at(0).at("targets"))
    {
        const auto& offset = accessors.at(target.at("POSITION").get<size_t>());
        EXPECT_EQ(offset.at("min"), Json::array({0, 0, 0}));
        EXPECT_EQ(offset.at("max"), Json::array({0, 0, 0}));
    }
    bool moves = false;
    for (const auto& target : mesh.at("primitives").at(1).at("targets"))
    {
        const auto& offset = accessors.at(target.at("POSITION").get<size_t>());
        moves |= offset.at("min") != offset.at("max");
    }
    EXPECT_TRUE(moves);
    for (const auto& material : gltf.at("materials"))
        EXPECT_TRUE(material.contains("extensions") && material.at("extensions").contains("KHR_materials_unlit"));
    ASSERT_FALSE(gltf.at("images").empty());
    for (const auto& image : gltf.at("images"))
        EXPECT_TRUE(image.contains("bufferView") && !image.contains("uri"));
}

TEST(StylizedVegetation, SurfacePngMatchesTheCorrespondingMaterialTile)
{
    TestUtils::ScopedTempDir dir(TestUtils::MakeUniqueTempDirectory("vegetation-material"));
    const auto recipe = Recipe(4);
    GeneratedAsset asset;
    ASSERT_TRUE(Generate(recipe, asset));
    const auto path = dir.Path() / "texture.png";
    std::string error;
    const auto& maps = asset.LeafMaps;
    const GeneratedTexture* channels[] = {&maps.Albedo, &maps.Normal, &maps.Orm, &maps.Scatter};
    const int cap = static_cast<int>(Paint::Spots);
    for (int channel = 0; channel < 4; ++channel)
    {
        ASSERT_TRUE(ExportVegetationTexture(recipe.dump(), cap, channel, path, error)) << error;
        ByteBuffer bytes;
        ASSERT_TRUE(ReadFileBytesShared(path, bytes));
        const auto image = Image::Decode8(bytes, "texture.png", Image::DecodeChannels::Rgba);
        const auto& source = channels[channel]->Mips.front();
        ASSERT_TRUE(image.Valid);
        ASSERT_EQ(image.Width * 4, source.Width);
        ASSERT_EQ(image.Height * 4, source.Height);
        for (uint32_t y = 0; y < image.Height; ++y)
        {
            const auto* start = image.Pixels.data() + y * image.Width * 4;
            const auto offset = ((y + image.Height * (cap / 4)) * source.Width + image.Width * (cap % 4)) * 4;
            EXPECT_TRUE(std::equal(start, start + image.Width * 4, source.Data.data() + offset));
        }
    }
    EXPECT_FALSE(ExportVegetationTexture(recipe.dump(), 16, 0, path, error));
    EXPECT_FALSE(ExportVegetationTexture(recipe.dump(), -1, 4, path, error));
}

TEST(StylizedVegetation, MossRootsAlongTheSoilAndRadiatesFromEachHangingNode)
{
    auto recipe = Recipe(6);
    recipe["detail"] = 0.65f;
    GeneratedAsset asset;
    const VegetationPaint palette(recipe);
    PlantBuilder builder(asset, palette, recipe);
    builder.MossCushion({0, 1, 0}, {1, 0.73f, 1}, 0, 0x4c5c0c, 0xe7ee33);
    const auto& mesh = asset.Foliage;
    size_t origins = 0, rigid = 0;
    for (size_t i = 0; i < mesh.Vertices.size(); ++i)
    {
        const auto& p = mesh.Vertices[i].Position;
        if (p[0] == 0 && p[1] == recipe.at("size").get<float>() && p[2] == 0 && mesh.TexCoords1[2 * i] == 0)
            ++origins;
    }
    for (size_t i = 0; i < mesh.Indices.size(); i += 3)
    {
        float motion = 0;
        for (size_t j = 0; j < 3; ++j)
            motion += mesh.TexCoords1[2 * mesh.Indices[i + j]];
        rigid += motion == 0;
    }
    EXPECT_GE(origins, 12u);
    EXPECT_EQ(rigid, 0u);

    const auto first = mesh.Vertices.size();
    builder.MossCushion({}, {1, 0.73f, 1}, 0, 0x4c5c0c, 0xe7ee33);
    std::set<std::array<float, 2>> roots;
    for (size_t i = first; i < mesh.Vertices.size(); ++i)
    {
        const auto& p = mesh.Vertices[i].Position;
        if (p[1] == 0 && mesh.TexCoords1[2 * i] == 0)
            roots.insert({p[0], p[2]});
    }
    EXPECT_GE(roots.size(), 12u);
}

TEST(StylizedVegetation, IvyBladesSpreadFromThePetioleIntoThreeLobes)
{
    for (int index : {8, 44})
    {
        auto recipe = Recipe(index);
        recipe["detail"] = 0.65f;
        GeneratedAsset asset;
        ASSERT_TRUE(Generate(recipe, asset, false));
        const auto& mesh = asset.Foliage;
        std::map<float, int> lobes;
        for (size_t i = 0; i < mesh.Vertices.size(); ++i)
        {
            const auto& uv = mesh.Vertices[i].TexCoords;
            const float u = (4 * uv[0] - 1.02f) / 0.96f;
            const float v = (4 * uv[1] - 0.02f) / 0.96f;
            const auto near = [&](float x, float y) {
                return std::abs(u - x) < 0.045f && std::abs(v - y) < 0.045f;
            };
            auto& mask = lobes[mesh.TexCoords1[2 * i + 1]];
            if (near(0.5f, 0.25f) && mesh.TexCoords1[2 * i] < 0.01f)
                mask |= 1;
            if (near(0.08f, 0.57f)) mask |= 2;
            if (near(0.92f, 0.57f)) mask |= 4;
            if (near(0.50f, 0.97f)) mask |= 8;
        }
        EXPECT_GE(std::count_if(lobes.begin(), lobes.end(), [](const auto& pair) { return pair.second == 15; }), 6);
    }
}

TEST(StylizedVegetation, CherryScaffoldSharesIndicesWithTheMainTrunk)
{
    for (float detail : {0.1f, 0.65f, 1.0f})
    {
        auto recipe = Recipe(45);
        recipe["detail"] = detail;
        GeneratedAsset plant;
        ASSERT_TRUE(Generate(recipe, plant, false));
        const auto& wood = plant.Wood;
        std::vector<size_t> parent(wood.Vertices.size());
        for (size_t i = 0; i < parent.size(); ++i)
            parent[i] = i;
        const auto root = [&](size_t i) {
            while (parent[i] != i)
                i = parent[i] = parent[parent[i]];
            return i;
        };
        for (size_t i = 0; i < wood.Indices.size(); i += 3)
        {
            const auto head = root(wood.Indices[i]);
            parent[root(wood.Indices[i + 1])] = head;
            parent[root(wood.Indices[i + 2])] = head;
        }
        // The lower right limb must be joined through real triangle edges.
        float span = 0;
        for (size_t i = 0; i < parent.size(); ++i)
        {
            const auto& p = wood.Vertices[i].Position;
            if (root(i) == root(0) && p[1] > 2.0f && p[1] < 3.4f)
                span = std::max(span, p[0]);
        }
        EXPECT_GT(span, 3.1f);
    }
}

TEST(StylizedVegetation, WoodlandMossMovesInSoftRootedSprays)
{
    for (int index : {6, 99})
    {
        auto recipe = Recipe(index);
        recipe["detail"] = 0.65f;
        GeneratedAsset asset;
        ASSERT_TRUE(Generate(recipe, asset, false));
        const auto& mesh = asset.Foliage;
        struct Spray
        {
            int Anchors = 0;
            int Tips = 0;
            float Light = 0;
            float Shade = 1;
        };
        EXPECT_TRUE(asset.MatParams.FixedBase);
        std::map<float, Spray> groups;
        int capsules = 0, detached = 0;
        float stalkPhase = -1;
        float stalkFlex = -1;
        for (size_t i = 0; i < mesh.Vertices.size(); ++i)
        {
            const auto& v = mesh.Vertices[i];
            const auto tile = Paint(int(v.TexCoords[0] * 4) + 4 * int(v.TexCoords[1] * 4));
            if (tile == Paint::Stem)
            {
                stalkFlex = mesh.TexCoords1[i * 2];
                stalkPhase = mesh.TexCoords1[i * 2 + 1];
            }
            if (tile == Paint::Fruit)
            {
                ++capsules;
                detached += mesh.TexCoords1[i * 2] != stalkFlex || mesh.TexCoords1[i * 2 + 1] != stalkPhase;
            }
            if (tile != Paint::Moss)
                continue;
            auto& g = groups[mesh.TexCoords1[i * 2 + 1]];
            const float flex = mesh.TexCoords1[i * 2];
            g.Anchors += flex < 0.001f;
            g.Tips += flex > 0.12f;
            g.Light = std::max(g.Light, mesh.Color0[4 * i + 1]);
            g.Shade = std::min(g.Shade, mesh.Color0[4 * i + 1]);
        }
        // Many tips on a bank share a phase, with the darkest fibers
        // tucked under the lip and the brightest along the crest.
        const auto sprays = std::count_if(groups.begin(), groups.end(), [](const auto& entry) {
            const auto& g = entry.second;
            return g.Anchors >= 12 && g.Tips >= 12 && g.Light > g.Shade * 1.8f;
        });
        EXPECT_GE(sprays, 20);
        EXPECT_GT(capsules, 0);
        EXPECT_EQ(detached, 0);
    }
}

TEST(StylizedVegetation, NeighboringLeavesAndMossHaveDistinctPaintAndMargins)
{
    using Mathematics::Vector3;
    for (const auto paint : {Paint::Leaf, Paint::Pine, Paint::Grass, Paint::Moss})
    {
        SCOPED_TRACE(static_cast<int>(paint));
        auto recipe = Recipe(9);
        recipe["detail"] = 0.65f;
        GeneratedAsset asset;
        const VegetationPaint palette(recipe);
        PlantBuilder builder(asset, palette, recipe);
        std::set<int> spans, tips;
        for (int i = 0; i < 16; ++i)
        {
            const auto& vertices = asset.Foliage.Vertices;
            const size_t first = vertices.size();
            builder.Leaf(Vector3{}, {0, 1, 0}, 0.22f, 0x688922, paint);
            float width = 0;
            for (size_t j = first; j < vertices.size(); ++j)
                width = std::max(width, std::abs(vertices[j].Position[0]));
            spans.insert(int(width * 1000));
            tips.insert(int(vertices.back().TexCoords[1] * 1000));
        }
        EXPECT_GE(spans.size(), 6u);
        EXPECT_GE(tips.size(), 6u);
    }
}

TEST(StylizedVegetation, WoodlandRockCarriesOneChartAcrossEachExposedWall)
{
    auto recipe = Recipe(6);
    recipe["detail"] = 1.0f;
    GeneratedAsset asset;
    const VegetationPaint palette(recipe);
    PlantBuilder builder(asset, palette, recipe);
    builder.Crag({}, {0.665f, 0.58f, 0.47f}, 0x868384, 0.192f, 0.71f, 10);
    const auto& mesh = asset.Wood;
    // There are two continuous indexed strips, with duplicate vertices
    // only at the two side seams and the transitions to the caps.
    std::map<std::array<float, 3>, size_t> samples;
    std::set<std::array<float, 2>> seams;
    int shared = 0;
    for (size_t i = 0; i < mesh.Vertices.size(); ++i)
    {
        const auto& v = mesh.Vertices[i];
        const auto& p = v.Position;
        const auto [it, fresh] = samples.emplace(std::array{p[0], p[1], p[2]}, i);
        if (fresh)
            continue;
        const auto& other = mesh.Vertices[it->second];
        for (int k = 0; k < 3; ++k)
            ASSERT_NEAR(v.Normal[k], other.Normal[k], 0.00001f);
        if (p[1] > 0.22f && p[1] < 0.43f)
        {
            seams.insert({v.TexCoords[0], other.TexCoords[0]});
            ++shared;
        }
    }
    EXPECT_GT(shared, 4);
    EXPECT_EQ(seams.size(), 2u);
    EXPECT_LT(mesh.Vertices.size(), mesh.Indices.size() / 2);
}

TEST(StylizedVegetation, WoodlandStoneReliefMatchesAcrossBothSideRidges)
{
    auto recipe = Recipe(6);
    recipe["detail"] = 0.65f;
    GeneratedTextureSet maps;
    VegetationPaint(recipe).Generate(maps, false);
    const auto& image = maps.Orm.Mips.front();
    const int size = image.Width / 4;
    const auto height = [&](int x, int y) {
        return int(image.Data[4 * ((y + size) * image.Width + x + 3 * size) + 3]);
    };
    // Each strip occupies half the padded tile. The end of one is
    // adjacent to the start of the other, in both directions.
    const int edge = int(0.0392f * size);
    const int offset = int(std::round(0.48f * size));
    for (int y = size / 10; y < 4 * size / 10; ++y)
        for (int x : {edge, size - 1 - edge})
            EXPECT_NEAR(height(x, y), height(size - 1 - x, y + offset), 1);
}

TEST(StylizedVegetation, SurfaceChartsKeepAreaThroughCapsAndFlaredFeet)
{
    // Reject texture lines masquerading as surfaces, including buried end caps.
    for (const int index : {0, 6, 7, 12, 36, 45, 46, 47, 48, 54, 63, 64, 76, 81, 85, 94, SpecimenIndex(7, 9)})
    {
        SCOPED_TRACE(SpecimenName(index));
        GeneratedAsset asset;
        auto recipe = Recipe(index);
        if (index == 36)
            recipe["detail"] = 0.65f;
        ASSERT_TRUE(Generate(recipe, asset, false));
        double flattened = 0;
        double stretched = 0;
        double bark = 0;
        double stretchedBark = 0;
        double foot = 0;
        double stretchedFoot = 0;
        double total = 0;
        for (const auto* mesh : {&asset.Wood, &asset.Foliage})
        {
            for (size_t i = 0; i < mesh->Indices.size(); i += 3)
            {
                const auto& a = mesh->Vertices[mesh->Indices[i]];
                const auto& b = mesh->Vertices[mesh->Indices[i + 1]];
                const auto& c = mesh->Vertices[mesh->Indices[i + 2]];
                const auto uv = [](const Vertex& v) { return Mathematics::Vector2{v.TexCoords[0], v.TexCoords[1]}; };
                const auto position = [](const Vertex& v) {
                    return Mathematics::Vector3{v.Position[0], v.Position[1], v.Position[2]};
                };
                const auto ab = uv(b) - uv(a);
                const auto ac = uv(c) - uv(a);
                const auto x = position(b) - position(a);
                const auto y = position(c) - position(a);
                const float area = Mathematics::Vector3::Cross(x, y).Length();
                const float determinant = std::abs(ab.x * ac.y - ab.y * ac.x);
                total += area;
                if (determinant == 0)
                    flattened += area;
                // Squared length of both texture derivatives divided by
                // area scale is k + 1/k for principal stretch ratio k.
                const auto u = x * ac.y - y * ab.y;
                const auto v = y * ab.x - x * ac.x;
                const float trace = Mathematics::Vector3::Dot(u, u) + Mathematics::Vector3::Dot(v, v);
                const bool distorted = trace > (8.0f + 1.0f / 8.0f) * area * determinant;
                if (distorted)
                    stretched += area;
                if (a.TexCoords[0] < 0.25f && a.TexCoords[1] < 0.25f)
                {
                    bark += area;
                    if (distorted)
                        stretchedBark += area;
                    if (index == 54 && (a.Position[1] + b.Position[1] + c.Position[1]) / 3 < 3.5f)
                    {
                        foot += area;
                        if (distorted)
                            stretchedFoot += area;
                    }
                }
            }
        }
        EXPECT_GT(total, 0.0);
        EXPECT_LT(flattened, 0.0001);
        EXPECT_LT(stretched, 0.015 * total);
        if (index == 36 || index == 45 || index == 54 || index == 81)
            EXPECT_LT(stretchedBark, 0.007 * bark);
        if (index == 54)
            EXPECT_LT(stretchedFoot, 0.004 * foot);
    }
}

TEST(StylizedVegetation, CherryBarkHasNoOpenRingsAboveGround)
{
    using Position = std::array<float, 3>;
    for (float detail : {0.1f, 0.65f, 1.0f})
    {
        auto recipe = Recipe(SpecimenIndex(5, 0));
        recipe["detail"] = detail;
        GeneratedAsset asset;
        ASSERT_TRUE(Generate(recipe, asset, false));
        const auto& mesh = asset.Wood;
        std::map<std::pair<Position, Position>, int> edges;
        for (size_t i = 0; i < mesh.Indices.size(); i += 3)
        {
            const auto& vertex = mesh.Vertices[mesh.Indices[i]];
            if (vertex.TexCoords[0] >= 0.25f || vertex.TexCoords[1] >= 0.25f)
                continue;
            const auto position = [&](int j) {
                const auto& p = mesh.Vertices[mesh.Indices[i + j]].Position;
                return Position{p[0], p[1], p[2]};
            };
            for (int j = 0; j < 3; ++j)
            {
                const auto a = position(j);
                const auto b = position((j + 1) % 3);
                if (a != b && std::max(a[1], b[1]) > 0.001f)
                    ++edges[std::minmax(a, b)];
            }
        }
        ASSERT_FALSE(edges.empty());
        EXPECT_EQ(std::ranges::count_if(edges, [](const auto& entry) { return entry.second == 1; }), 0);
    }
}

TEST(StylizedVegetation, MagnoliaCarriesLargeIvoryBloomsOnBothSidesOfTheCrown)
{
    TestUtils::ScopedTempDir dir(TestUtils::MakeUniqueTempDirectory("star-magnolia"));
    const auto path = dir.Path() / "magnolia.png";
    std::string error;
    ASSERT_TRUE(ExportVegetationThumbnail(VegetationRecipe(SpecimenIndex(5, 3)), path, error)) << error;
    ByteBuffer bytes;
    ASSERT_TRUE(ReadFileBytesShared(path, bytes));
    const auto image = Image::Decode8(bytes, "magnolia.png", Image::DecodeChannels::Rgba);
    ASSERT_TRUE(image.Valid);
    // Upper and lower blossoms on each side must retain their ivory faces
    // even when the small copper buds dominate the rest of the crown.
    int blooms[4]{};
    for (uint32_t y = 0; y < image.Height * 0.72f; ++y)
        for (uint32_t x = 0; x < image.Width; ++x)
        {
            const auto* p = &image.Pixels[4 * (y * image.Width + x)];
            if (p[3] > 128 && p[0] > 232 && p[1] > 212 && p[2] > 190)
                ++blooms[(x >= image.Width / 2) + 2 * (y >= image.Height * 0.39f)];
        }
    for (int area : blooms)
        EXPECT_GT(area, 540);
}

TEST(StylizedVegetation, CherryHasPaleBlossomsAndAnOpenRootArch)
{
    TestUtils::ScopedTempDir dir(TestUtils::MakeUniqueTempDirectory("flowering-cherry"));
    const auto path = dir.Path() / "cherry.png";
    std::string error;
    ASSERT_TRUE(ExportVegetationThumbnail(VegetationRecipe(SpecimenIndex(5, 0)), path, error)) << error;
    ByteBuffer bytes;
    ASSERT_TRUE(ReadFileBytesShared(path, bytes));
    const auto image = Image::Decode8(bytes, "cherry.png", Image::DecodeChannels::Rgba);
    ASSERT_TRUE(image.Valid);
    int pale = 0;
    int flowers = 0;
    int opening = 0;
    for (uint32_t y = 0; y < image.Height; ++y)
        for (uint32_t x = 0; x < image.Width; ++x)
        {
            const auto* p = &image.Pixels[4 * (y * image.Width + x)];
            if (y < image.Height / 2 && p[3] > 128 && p[0] > 160 && p[2] > 100)
            {
                ++flowers;
                if (p[0] > 232 && p[1] > 171 && p[2] > 176)
                    ++pale;
            }
            if (y > 0.76f * image.Height && y < 0.88f * image.Height &&
                x > 0.59f * image.Width && x < 0.67f * image.Width && p[3] == 0)
                ++opening;
        }
    EXPECT_GT(flowers, 3000);
    EXPECT_GT(pale, flowers * 0.46f);
    EXPECT_GT(opening, 36);
}

TEST(StylizedVegetation, TrumpetColonyHasAClosedContinuousFoot)
{
    // Independent UV charts may duplicate vertices but cannot leave a cut in the surface.
    using Position = std::array<float, 3>;
    for (const float detail : {0.1f, 0.65f, 1.0f})
    {
        auto recipe = Recipe(SpecimenIndex(7, 1));
        recipe["detail"] = detail;
        GeneratedAsset asset;
        ASSERT_TRUE(Generate(recipe, asset, false));
        std::map<std::pair<Position, Position>, int> edges;
        for (const auto* mesh : {&asset.Wood, &asset.Foliage})
        {
            const auto position = [&](size_t i) {
                const auto& p = mesh->Vertices[mesh->Indices[i]].Position;
                return Position{p[0], p[1], p[2]};
            };
            for (size_t i = 0; i < mesh->Indices.size(); i += 3)
                for (int j = 0; j < 3; ++j)
                {
                    const auto a = position(i + j);
                    const auto b = position(i + (j + 1) % 3);
                    if (a != b)
                        ++edges[std::minmax(a, b)];
                }
        }
        ASSERT_FALSE(edges.empty());
        EXPECT_EQ(std::ranges::count_if(edges, [](const auto& entry) { return entry.second != 2; }), 0);
    }
}

TEST(StylizedVegetation, BarrelCactusPreservesTheSunlitCrownAndGreenBase)
{
    TestUtils::ScopedTempDir dir(TestUtils::MakeUniqueTempDirectory("vegetation-light"));
    const auto path = dir.Path() / "cactus.png";
    std::string error;
    ASSERT_TRUE(ExportVegetationThumbnail(VegetationRecipe(SpecimenIndex(2, 5)), path, error)) << error;
    ByteBuffer bytes;
    ASSERT_TRUE(ReadFileBytesShared(path, bytes));
    const auto image = Image::Decode8(bytes, "cactus.png", Image::DecodeChannels::Rgba);
    ASSERT_TRUE(image.Valid);
    // The crown is about 35 sRGB levels brighter than the lower ribs.
    // Average outer thirds to avoid counting the individual spines.
    double light[2]{};
    int count[2]{};
    for (uint32_t y = 0; y < image.Height; ++y)
    {
        if (3 * y >= image.Height && 3 * y < 2 * image.Height)
            continue;
        const int half = 3 * y < image.Height ? 0 : 1;
        for (uint32_t x = 0; x < image.Width; ++x)
        {
            const auto* p = &image.Pixels[4 * (y * image.Width + x)];
            if (p[3] < 128)
                continue;
            light[half] += 0.3 * p[0] + 0.6 * p[1] + 0.1 * p[2];
            ++count[half];
        }
    }
    ASSERT_GT(count[0], 0);
    ASSERT_GT(count[1], 0);
    EXPECT_NEAR(light[0] / count[0] - light[1] / count[1], 35.0, 12.0);
}

TEST(StylizedVegetation, OakBarkHasLongRidgesAlongTheTrunk)
{
    auto recipe = Recipe(0);
    recipe["detail"] = 0.65;
    GeneratedTextureSet maps;
    VegetationPaint(recipe).Generate(maps, false);
    const auto& atlas = maps.Albedo.Mips.front();
    const int size = int(atlas.Width / 4);
    const int step = size / 20;
    ASSERT_GT(step, 0);
    const auto value = [&](int x, int y) {
        const auto* p = &atlas.Data[4 * (y * atlas.Width + x)];
        return (3 * p[0] + 6 * p[1] + p[2]) / 10;
    };
    // At a brush width the tone should change more across the grain than
    // along it. Exclude atlas padding and keep a minimum contrast on the ridges.
    int across = 0, along = 0, samples = 0;
    for (int y = size / 16; y + step < size - size / 16; ++y)
        for (int x = size / 16; x + step < size - size / 16; ++x)
        {
            const int center = value(x, y);
            across += std::abs(center - value(x + step, y));
            along += std::abs(center - value(x, y + step));
            ++samples;
        }
    EXPECT_GT(across, 15 * samples);
    EXPECT_GT(across, 1.6f * along);
}

TEST(StylizedVegetation, OuterOakRootsMeetTheGroundWithBroadFeet)
{
    auto recipe = Recipe(0);
    recipe["detail"] = 0.65;
    GeneratedAsset asset;
    ASSERT_TRUE(Generate(recipe, asset, false));
    const float ground = asset.Bounds.halfExtents.y * 0.02f;
    for (float side : {-1.0f, 1.0f})
    {
        SCOPED_TRACE(side);
        float reach = 0;
        for (const auto& vertex : asset.Wood.Vertices)
            if (vertex.Position[1] <= ground)
                reach = std::max(reach, side * vertex.Position[0]);
        ASSERT_GT(reach, 0);
        // Measure the depth of the contact patch near the end of each outer
        // root. A tube tapered down to a point only touches a sliver of soil.
        float front = reach, back = -reach;
        for (const auto& vertex : asset.Wood.Vertices)
        {
            if (vertex.Position[1] <= ground && side * vertex.Position[0] > reach * 0.97f)
            {
                front = std::min(front, vertex.Position[2]);
                back = std::max(back, vertex.Position[2]);
            }
        }
        EXPECT_GT(back - front, reach * 0.04f);
    }
}

TEST(StylizedVegetation, AncientOakShowsACreamLipBelowTheVermilionShelf)
{
    TestUtils::ScopedTempDir dir(TestUtils::MakeUniqueTempDirectory("vegetation-oak"));
    const auto path = dir.Path() / "oak.png";
    std::string error;
    ASSERT_TRUE(ExportVegetationThumbnail(VegetationRecipe(SpecimenIndex(0, 0)), path, error)) << error;
    ByteBuffer bytes;
    ASSERT_TRUE(ReadFileBytesShared(path, bytes));
    const auto oak = Image::Decode8(bytes, "oak.png", Image::DecodeChannels::Rgba);
    ASSERT_TRUE(oak.Valid);

    // Let the shelf move on the trunk. Count only the visible span of pale rim
    // directly below a red-orange cap, excluding bark highlights and clear pixels.
    const auto pixel = [&](uint32_t x, uint32_t y) { return &oak.Pixels[4 * (y * oak.Width + x)]; };
    uint32_t widest = 0;
    for (uint32_t y = oak.Height / 2; y < oak.Height * 4 / 5; ++y)
    {
        uint32_t span = 0;
        for (uint32_t x = oak.Width * 9 / 20; x < oak.Width * 4 / 5; ++x)
        {
            const auto* lip = pixel(x, y);
            bool matched = false;
            if (lip[3] && lip[0] >= 215 && lip[1] >= 172 && lip[2] >= 106 && lip[0] > lip[2])
            {
                for (uint32_t dy = 1; dy <= oak.Height / 40; ++dy)
                {
                    const auto* cap = pixel(x, y - dy);
                    matched |= cap[3] && cap[0] >= 175 && cap[0] >= cap[1] + 80 && cap[2] < 88;
                }
            }
            span = matched ? span + 1 : 0;
            widest = std::max(widest, span);
        }
    }
    EXPECT_GE(widest, oak.Width / 50);
}

TEST(StylizedVegetation, LeafAndBarkStructureFollowSpecies)
{
    // Hold the seed fixed. A change in the arrangement of ribs or bark
    // plates must also change relief, independently of vertex tint.
    const auto relief = [](int specimen, Paint tile) {
        auto recipe = Recipe(specimen);
        recipe["seed"] = 117;
        GeneratedTextureSet maps;
        VegetationPaint(recipe).Generate(maps, false);
        const auto& image = maps.Orm.Mips.front();
        const int size = image.Width / 4;
        std::vector<uint8_t> result;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                result.push_back(image.Data[4 * ((y + int(tile) / 4 * size) * image.Width + x + int(tile) % 4 * size) + 3]);
        return result;
    };
    EXPECT_TRUE(relief(16, Paint::Leaf) != relief(10, Paint::Leaf));
    EXPECT_TRUE(relief(12, Paint::Grass) != relief(14, Paint::Grass));
    EXPECT_TRUE(relief(45, Paint::Bark) != relief(0, Paint::Bark));
    EXPECT_TRUE(relief(9, Paint::Bark) != relief(81, Paint::Bark));
    EXPECT_TRUE(relief(6, Paint::Moss) != relief(69, Paint::Moss));
    EXPECT_TRUE(relief(6, Paint::Stone) != relief(15, Paint::Stone));
}

TEST(StylizedVegetation, PixelRowsRemainOnOneGridDuringAnimation)
{
    auto recipe = Recipe(0);
    recipe["output"] = "pixel";
    recipe["pixels"] = 73;
    GeneratedAsset asset;
    ASSERT_TRUE(Generate(recipe, asset));
    const auto& mesh = asset.Foliage;
    ASSERT_FALSE(mesh.Indices.empty());
    const float pitch = mesh.TexCoords1[1];
    ASSERT_GT(pitch, 0);
    for (size_t i = 0; i < mesh.Indices.size(); i += 3)
    {
        const auto a = mesh.Indices[i];
        for (int j = 1; j <= 2; ++j)
        {
            const auto b = mesh.Indices[i + j];
            ASSERT_EQ(mesh.TexCoords1[2 * a], mesh.TexCoords1[2 * b]);
            ASSERT_EQ(mesh.TexCoords1[2 * b + 1], pitch);
            for (int k = 0; k < 2; ++k)
            {
                const float steps = (mesh.Vertices[a].Position[k] - mesh.Vertices[b].Position[k]) / pitch;
                ASSERT_NEAR(steps, std::round(steps), 0.0001f);
            }
        }
    }
    TestUtils::ScopedTempDir dir(TestUtils::MakeUniqueTempDirectory("pixel-wind"));
    const auto path = dir.Path() / "tree.glb";
    std::string error;
    ASSERT_TRUE(ExportGeneratedAssetToGlb(asset, path, &error)) << error;
    std::ifstream file(path, std::ios::binary);
    uint32_t header[5]{};
    ASSERT_TRUE(file.read(reinterpret_cast<char*>(header), sizeof(header)));
    ASSERT_LT(header[3], header[2]);
    std::string text(header[3], ' ');
    ASSERT_TRUE(file.read(text.data(), header[3]));
    const auto gltf = Json::parse(text);
    EXPECT_EQ(gltf.at("animations").at(0).at("samplers").at(0).at("interpolation"), "STEP");
}

TEST(StylizedVegetation, PixelSheetAndThumbnailAreReadablePngImages)
{
    TestUtils::ScopedTempDir dir(TestUtils::MakeUniqueTempDirectory("vegetation-sheet"));
    auto recipe = Recipe(SpecimenIndex(7, 9));
    recipe["output"] = "pixel";
    recipe["pixels"] = 72;
    std::string error;
    const auto path = dir.Path() / "preview.png";
    ByteBuffer bytes;
    ASSERT_TRUE(ExportVegetationThumbnail(recipe.dump(), path, error)) << error;
    ASSERT_TRUE(ReadFileBytesShared(path, bytes));
    const auto thumb = Image::Decode8(bytes, "preview.png", Image::DecodeChannels::Rgba);
    ASSERT_TRUE(thumb.Valid);
    EXPECT_EQ(std::max(thumb.Width, thumb.Height), 72u);
    ASSERT_TRUE(ExportVegetationSheet(recipe.dump(), path, error)) << error;
    ASSERT_TRUE(ReadFileBytesShared(path, bytes));
    const auto sheet = Image::Decode8(bytes, "preview.png", Image::DecodeChannels::Rgba);
    ASSERT_TRUE(sheet.Valid);
    EXPECT_EQ(sheet.Width, 1536u);
    EXPECT_EQ(sheet.Height, 1024u);
    // A 72-pixel recipe uses four display pixels per cell, including shadows.
    for (uint32_t y = 0; y < sheet.Height; ++y)
        for (uint32_t x = 0; x < sheet.Width; ++x)
        {
            const auto* cell = &sheet.Pixels[4 * ((y / 4 * 4) * sheet.Width + x / 4 * 4)];
            const auto* actual = &sheet.Pixels[4 * (y * sheet.Width + x)];
            ASSERT_TRUE(std::equal(cell, cell + 4, actual)) << x << ", " << y;
        }
    size_t colored = 0;
    for (size_t i = 0; i < sheet.Pixels.size(); i += 4)
        colored += sheet.Pixels[i] != sheet.Pixels.front();
    EXPECT_GT(colored, sheet.Width * sheet.Height / 10u);
}
} // namespace
} // namespace GameEngine::ProcThreeTree
