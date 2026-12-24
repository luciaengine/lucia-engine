// The grass palette and presets: the automatic root and the default palette in linear light (the
// surface's decode is ColorSRGB's, GrassColorDecodeTests.cpp), and the presets
// (TerrainGrass/TerrainGrassPresets.h): Meadow is the component's defaults, a preset writes its whole
// look and no scene dial, and an edit away from the picked preset reads Custom.

#include <gtest/gtest.h>

#include "TerrainGrass/TerrainGrassPresets.h"
#include "TerrainGrass/TerrainGrassRecipe.h"
#include "Terrain/TerrainTypes.h"

#include "Types/Color.h"

#include <algorithm>
#include <filesystem>

namespace GameEngine::TerrainGrass
{
namespace
{
ColorLinear DecodeArgb(uint32 argb)
{
    return ColorSRGB::FromSRGB255(static_cast<uint8>((argb >> 16) & 0xFFu), static_cast<uint8>((argb >> 8) & 0xFFu),
                                  static_cast<uint8>(argb & 0xFFu))
        .ToLinear();
}

float32 Luminance(const ColorLinear& c)
{
    return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
}

// Every look dial a preset writes, field for field.
void ExpectSameLook(const Components::TerrainGrass& actual, const Components::TerrainGrass& expected)
{
    for (const auto dial : Detail::kTerrainGrassPresetFloatDials)
        EXPECT_FLOAT_EQ(actual.*dial, expected.*dial);
    for (const auto dial : Detail::kTerrainGrassPresetColorDials)
        EXPECT_EQ(actual.*dial, expected.*dial);
}

} // namespace

// Auto Root Color is the tip in shade: kTerrainGrassAutoRootLuminance of the tip's luminance in
// linear light, at the tip's chromaticity, within the 8-bit encode's rounding.
TEST(TerrainGrassPalette, AnAutomaticRootKeepsTheTipsChromaticityAtTheRootLuminanceInLinearLight)
{
    for (const uint32 tip : {0xFF79954Du, 0xFFB3DB4Du, 0xFF9CD334u, 0xFF6C8E4Bu, 0xFFA29B61u, 0xFFFFFFFFu})
    {
        const ColorLinear tipLinear = DecodeArgb(tip);
        const ColorLinear rootLinear = DecodeArgb(Components::TerrainGrassAutoRootColor(tip));
        EXPECT_NEAR(Luminance(rootLinear) / Luminance(tipLinear), Components::kTerrainGrassAutoRootLuminance, 0.02f)
            << std::hex << "tip 0x" << tip;
        const float32 tipSum = tipLinear.r + tipLinear.g + tipLinear.b;
        const float32 rootSum = rootLinear.r + rootLinear.g + rootLinear.b;
        EXPECT_NEAR(rootLinear.g / rootSum, tipLinear.g / tipSum, 0.02f) << std::hex << "tip 0x" << tip;
        EXPECT_NEAR(rootLinear.b / rootSum, tipLinear.b / tipSum, 0.02f) << std::hex << "tip 0x" << tip;
    }
}

// The default palette: a leaf tip and a brighter yellow-green back-light, in linear light.
TEST(TerrainGrassPalette, TheDefaultPaletteIsALeafAndAYellowGreenBacklight)
{
    const Components::TerrainGrass defaults{};
    const ColorLinear tip = DecodeArgb(defaults.TipColor);
    const ColorLinear backlight = DecodeArgb(defaults.BacklightColor);
    constexpr float32 kByte = 1.0f / 255.0f;
    EXPECT_NEAR(tip.r, 0.19f, kByte);
    EXPECT_NEAR(tip.g, 0.30f, kByte);
    EXPECT_NEAR(tip.b, 0.075f, kByte);
    EXPECT_NEAR(backlight.r, 0.50f, 2.0f * kByte);
    EXPECT_NEAR(backlight.g, 0.62f, 2.0f * kByte);
    EXPECT_NEAR(backlight.b, 0.12f, 2.0f * kByte);
}

TEST(TerrainGrassPresets, MeadowIsTheComponentDefaults)
{
    const Components::TerrainGrass defaults{};
    EXPECT_EQ(defaults.Preset, Components::TerrainGrassPreset::Meadow);
    Components::TerrainGrass picked{};
    ApplyTerrainGrassPreset(picked, Components::TerrainGrassPreset::Meadow);
    ExpectSameLook(picked, defaults);
}

// Lawn and Steppe set their palette, density, clump size, blade size, tilt and (for Lawn) ground
// spans, and every other look dial is the component's default.
TEST(TerrainGrassPresets, LawnAndSteppeSetTheirPaletteAndBladesOverTheDefaults)
{
    Components::TerrainGrass lawn{};
    lawn.BladesPerSquareMeter = 144.0f;
    lawn.ClumpSize = 0.55f;
    lawn.BladeHeight = 0.10f;
    lawn.BladeWidth = 0.011f;
    lawn.BladeTilt = 0.1f;
    lawn.RootFadeEnd = 0.02f;
    lawn.GroundTintHeight = 0.04f;
    lawn.TipColor = 0xFF6C8E4Bu;
    lawn.BacklightColor = 0xFFAAC859u;
    Components::TerrainGrass picked{};
    ApplyTerrainGrassPreset(picked, Components::TerrainGrassPreset::Lawn);
    ExpectSameLook(picked, lawn);

    Components::TerrainGrass steppe{};
    steppe.BladesPerSquareMeter = 32.0f;
    steppe.ClumpSize = 0.95f;
    steppe.BladeHeight = 0.46f;
    steppe.BladeWidth = 0.014f;
    steppe.BladeTilt = 0.35f;
    steppe.TipColor = 0xFFA29B61u;
    steppe.BacklightColor = 0xFFCEC581u;
    picked = {};
    ApplyTerrainGrassPreset(picked, Components::TerrainGrassPreset::Steppe);
    ExpectSameLook(picked, steppe);
}

// Stylized is short, dense and moss green, with a set root color in place of the automatic one, little
// color variation, large soft clumps, a small flutter and less light through the blades.
TEST(TerrainGrassPresets, StylizedIsAnEvenMossGreenFieldInSoftClumps)
{
    Components::TerrainGrass picked{};
    ApplyTerrainGrassPreset(picked, Components::TerrainGrassPreset::Stylized);
    EXPECT_EQ(picked.Preset, Components::TerrainGrassPreset::Stylized);
    EXPECT_EQ(picked.TipColor, 0xFF507338u);
    EXPECT_EQ(picked.RootColor, 0xFF4C702Eu);
    EXPECT_EQ(picked.BacklightColor, 0xFF708E54u);
    EXPECT_FLOAT_EQ(picked.BladesPerSquareMeter, 160.0f);
    EXPECT_FLOAT_EQ(picked.BladeHeight, 0.22f);
    EXPECT_FLOAT_EQ(picked.BladeWidth, 0.02f);
    EXPECT_FLOAT_EQ(picked.BladeTilt, 0.2f);
    EXPECT_FLOAT_EQ(picked.ClumpSize, 1.2f);
    EXPECT_FLOAT_EQ(picked.ClumpHeightVariance, 0.45f);
    EXPECT_FLOAT_EQ(picked.ClumpAlignment, 0.3f);
    EXPECT_FLOAT_EQ(picked.BladeBend, 0.25f);
    EXPECT_FLOAT_EQ(picked.BladeTwist, 0.1f);
    EXPECT_FLOAT_EQ(picked.BladeTaperStart, 0.55f);
    EXPECT_FLOAT_EQ(picked.TuftFan, 0.15f);
    EXPECT_FLOAT_EQ(picked.RandomScale, 0.3f);
    EXPECT_FLOAT_EQ(picked.WindRestingLean, 0.19f);
    EXPECT_FLOAT_EQ(picked.WindFlutterAmount, 0.1f);
    EXPECT_FLOAT_EQ(picked.RandomBrightness, 0.1f);
    EXPECT_FLOAT_EQ(picked.HueVariation, 0.035f);
    EXPECT_FLOAT_EQ(picked.Translucency, 0.35f);
    EXPECT_FLOAT_EQ(picked.RootFadeEnd, 0.07f);
    EXPECT_FLOAT_EQ(picked.CanopyShade, 0.85f);
}

// Every built-in preset stays within realistic real-world proportions: blades sit clear of the
// vertex stage's aspect cap, soil handover and ground tint end well below the tip, and height
// order matches Lawn < Stylized < Meadow < Steppe while density rises for shorter fields.
TEST(TerrainGrassPresets, BuiltInPresetsKeepRealisticProportionsAndOrdering)
{
    Components::TerrainGrass meadow{};
    Components::TerrainGrass lawn{};
    Components::TerrainGrass steppe{};
    Components::TerrainGrass stylized{};
    ApplyTerrainGrassPreset(meadow, Components::TerrainGrassPreset::Meadow);
    ApplyTerrainGrassPreset(lawn, Components::TerrainGrassPreset::Lawn);
    ApplyTerrainGrassPreset(steppe, Components::TerrainGrassPreset::Steppe);
    ApplyTerrainGrassPreset(stylized, Components::TerrainGrassPreset::Stylized);

    EXPECT_LT(lawn.BladeHeight, stylized.BladeHeight);
    EXPECT_LT(stylized.BladeHeight, meadow.BladeHeight);
    EXPECT_LT(meadow.BladeHeight, steppe.BladeHeight);

    EXPECT_LT(steppe.BladesPerSquareMeter, meadow.BladesPerSquareMeter);
    EXPECT_LT(meadow.BladesPerSquareMeter, lawn.BladesPerSquareMeter);
    EXPECT_LE(lawn.BladesPerSquareMeter, stylized.BladesPerSquareMeter);

    for (const Components::TerrainGrass& look : kTerrainGrassPresets)
    {
        EXPECT_GT(look.BladeHeight, 0.05f);
        EXPECT_LE(look.BladeHeight, 0.55f);
        EXPECT_LT(look.BladeWidth, look.BladeHeight * Terrain::kTerrainGrassMaxBladeAspect)
            << "preset width exceeds vertex aspect cap";
        EXPECT_LT(look.RootFadeEnd, look.BladeHeight * 0.5f)
            << "root fade swallows half the blade";
        EXPECT_LT(look.GroundTintHeight, look.BladeHeight * 0.6f)
            << "ground tint washes out the upper blade";
        EXPECT_GT(look.ClumpSize, 0.0f);
    }
}

TEST(TerrainGrassPresets, APresetWritesItsLookAndNoSceneDialAndAnEditAwayFromItReadsCustom)
{
    for (const Components::TerrainGrass& look : kTerrainGrassPresets)
    {
        Components::TerrainGrass grass{};
        grass.HueVariation = 0.9f;
        grass.Range = 80.0f;
        grass.MaskThreshold = 0.1f;
        grass.WindDirection = 1.0f;
        grass.WindStrength = 0.4f;
        grass.DensityFalloff = 3.0f;
        ApplyTerrainGrassPreset(grass, look.Preset);
        EXPECT_EQ(grass.Preset, look.Preset);
        ExpectSameLook(grass, look);
        EXPECT_FLOAT_EQ(grass.Range, 80.0f) << "a preset wrote a scene dial";
        EXPECT_FLOAT_EQ(grass.MaskThreshold, 0.1f) << "a preset wrote a scene dial";
        EXPECT_FLOAT_EQ(grass.WindDirection, 1.0f) << "a preset wrote a scene dial";
        EXPECT_FLOAT_EQ(grass.WindStrength, 0.4f) << "a preset wrote a scene dial";
        EXPECT_FLOAT_EQ(grass.DensityFalloff, 3.0f) << "a preset wrote a scene dial";

        ReconcileTerrainGrassPreset(grass);
        EXPECT_EQ(grass.Preset, look.Preset) << "an unedited preset reads Custom";
        grass.HueVariation += 0.05f;
        ReconcileTerrainGrassPreset(grass);
        EXPECT_EQ(grass.Preset, Components::TerrainGrassPreset::Custom);
    }
    // Custom names the dials as authored and writes none of them.
    Components::TerrainGrass grass{};
    grass.TipColor = 0xFF123456u;
    ApplyTerrainGrassPreset(grass, Components::TerrainGrassPreset::Custom);
    EXPECT_EQ(grass.Preset, Components::TerrainGrassPreset::Custom);
    EXPECT_EQ(grass.TipColor, 0xFF123456u);
}

TEST(TerrainGrassPresets, GrassRecipeParsesJsonNestedAndFlatAndClampsFields)
{
    constexpr std::string_view kJson = R"json({
        "name": "MarshReeds",
        "description": "Tall coastal reeds",
        "basePreset": "Steppe",
        "renderMode": "Blend",
        "density": {
            "bladesPerSquareMeter": 9999.0,
            "range": 180.0
        },
        "blade": {
            "bladeHeight": 1.35,
            "bladeWidth": 0.04,
            "bladeSegments": 99
        },
        "color": {
            "rootColor": "auto",
            "tipColor": "#556B2F",
            "backlightColor": [0.6, 0.8, 0.2]
        }
    })json";

    Components::TerrainGrass grass{};
    GrassRecipeMetadata meta{};
    std::string error;
    ASSERT_TRUE(ParseTerrainGrassRecipe(kJson, grass, &meta, &error)) << error;
    EXPECT_EQ(meta.Name, "MarshReeds");
    EXPECT_EQ(meta.Description, "Tall coastal reeds");
    EXPECT_EQ(meta.BasePreset, "Steppe");
    EXPECT_EQ(grass.RenderMode, Components::TerrainGrassRenderMode::Blend);
    EXPECT_EQ(grass.Preset, Components::TerrainGrassPreset::Custom);
    EXPECT_LE(grass.BladesPerSquareMeter, 256.0f);
    EXPECT_EQ(grass.BladeSegments, Components::kMaxTerrainGrassBladeSegments);
    EXPECT_FLOAT_EQ(grass.BladeHeight, 1.35f);
    EXPECT_EQ(grass.RootColor, Components::kTerrainGrassAutoRootColor);
    EXPECT_EQ(grass.TipColor, 0xFF556B2Fu);
    EXPECT_EQ(grass.BacklightColor, 0xFF99CC33u);
}

TEST(TerrainGrassPresets, GrassRecipeParsesKeyValueFormatAndRoundTripsJson)
{
    constexpr std::string_view kKv = R"kv(
        # Solstice-style key = value .grass recipe
        name = FenSedge
        basePreset = Lawn
        blade_height = 0.88
        blade_width = 0.025
        blades_per_square_meter = 42.0
        wind_strength = 1.4
        tip_color = #6E8B3D
        root_color = #2E3B18
    )kv";

    Components::TerrainGrass parsed{};
    GrassRecipeMetadata meta{};
    std::string error;
    ASSERT_TRUE(ParseTerrainGrassRecipe(kKv, parsed, &meta, &error)) << error;
    EXPECT_EQ(meta.Name, "FenSedge");
    EXPECT_FLOAT_EQ(parsed.BladeHeight, 0.88f);
    EXPECT_FLOAT_EQ(parsed.BladesPerSquareMeter, 42.0f);
    EXPECT_FLOAT_EQ(parsed.WindStrength, 1.4f);
    EXPECT_EQ(parsed.TipColor, 0xFF6E8B3Du);
    EXPECT_EQ(parsed.RootColor, 0xFF2E3B18u);

    const std::string jsonText = SerializeTerrainGrassRecipe(parsed, meta);
    Components::TerrainGrass roundTrip{};
    GrassRecipeMetadata rtMeta{};
    ASSERT_TRUE(ParseTerrainGrassRecipe(jsonText, roundTrip, &rtMeta, &error)) << error;
    EXPECT_EQ(rtMeta.Name, meta.Name);
    EXPECT_FLOAT_EQ(roundTrip.BladeHeight, parsed.BladeHeight);
    EXPECT_FLOAT_EQ(roundTrip.BladesPerSquareMeter, parsed.BladesPerSquareMeter);
    EXPECT_FLOAT_EQ(roundTrip.WindStrength, parsed.WindStrength);
    EXPECT_EQ(roundTrip.TipColor, parsed.TipColor);
    EXPECT_EQ(roundTrip.RootColor, parsed.RootColor);
}

TEST(TerrainGrassPresets, NewShapeGroomingAndStormDialsRoundTripInRecipe)
{
    Components::TerrainGrass source{};
    source.ClumpPull = 0.65f;
    source.BladeTipWidth = 0.35f;
    source.GroomingStrength = 0.45f;
    source.GroomingDirection = 1.25f;
    source.StormFlatten = 0.55f;

    const std::string text = SerializeTerrainGrassRecipe(source, GrassRecipeMetadata{.Name = "Groomed"});
    Components::TerrainGrass loaded{};
    std::string error;
    ASSERT_TRUE(ParseTerrainGrassRecipe(text, loaded, nullptr, &error)) << error;
    EXPECT_FLOAT_EQ(loaded.ClumpPull, 0.65f);
    EXPECT_FLOAT_EQ(loaded.BladeTipWidth, 0.35f);
    EXPECT_FLOAT_EQ(loaded.GroomingStrength, 0.45f);
    EXPECT_FLOAT_EQ(loaded.GroomingDirection, 1.25f);
    EXPECT_FLOAT_EQ(loaded.StormFlatten, 0.55f);
}

TEST(TerrainGrassPresets, CommittedExampleGrassRecipesDiscoverAndLoad)
{
    const std::filesystem::path foliageDir =
        std::filesystem::path(GE_REPO_SOURCE_DIR) / "Apps" / "Editor" / "Assets" / "Examples" / "Foliage";
    const auto recipes = ListTerrainGrassRecipes(foliageDir);
    ASSERT_GE(recipes.size(), 2u);

    bool foundCoastal = false;
    bool foundAlpine = false;
    bool foundReed = false;
    bool foundTrailside = false;
    bool foundTufts = false;
    bool foundTundra = false;
    for (const auto& info : recipes)
    {
        Components::TerrainGrass grass{};
        GrassRecipeMetadata meta{};
        std::string error;
        ASSERT_TRUE(LoadTerrainGrassRecipeFile(info.Path, grass, &meta, &error)) << error;
        EXPECT_GT(grass.BladesPerSquareMeter, 0.0f);
        EXPECT_GT(grass.BladeHeight, 0.0f);
        if (info.Name == "CoastalStormGrass")
            foundCoastal = true;
        if (info.Name == "AlpineMeadow")
            foundAlpine = true;
        if (info.Name == "HighlandReed")
            foundReed = true;
        if (info.Name == "WornTrailside")
            foundTrailside = true;
        if (info.Name == "HillsideTufts")
            foundTufts = true;
        if (info.Name == "FrostveilTundra")
            foundTundra = true;
    }
    EXPECT_TRUE(foundCoastal);
    EXPECT_TRUE(foundAlpine);
    EXPECT_TRUE(foundReed);
    EXPECT_TRUE(foundTrailside);
    EXPECT_TRUE(foundTufts);
    EXPECT_TRUE(foundTundra);
}

} // namespace GameEngine::TerrainGrass
