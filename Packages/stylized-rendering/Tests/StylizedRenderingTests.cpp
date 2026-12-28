#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneSchemaRegistry.h"
#include "StylizedRendering.h"
#include "StylizedRenderingComponent.h"
#include "StylizedRenderingRuntime.h"
#include "StylizedRenderingSceneSchema.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <vector>

namespace GameEngine::StylizedRendering
{
namespace
{

bool IsFiniteColor(const ColorLinear& c)
{
    return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && std::isfinite(c.a);
}

void ExpectAllFinite(const ImageBuffer& image)
{
    ASSERT_TRUE(image.IsValid());
    for (const ColorLinear& pixel : image.Pixels)
    {
        EXPECT_TRUE(IsFiniteColor(pixel));
    }
}

ImageBuffer BoxDownsample2x(const ImageBuffer& source)
{
    const std::uint32_t outW = std::max(1u, source.Width / 2u);
    const std::uint32_t outH = std::max(1u, source.Height / 2u);
    ImageBuffer out(outW, outH);
    for (std::uint32_t y = 0; y < outH; ++y)
    {
        for (std::uint32_t x = 0; x < outW; ++x)
        {
            const ColorLinear c00 = source.SampleClamped(static_cast<int>(x * 2u), static_cast<int>(y * 2u));
            const ColorLinear c10 = source.SampleClamped(static_cast<int>(x * 2u + 1u), static_cast<int>(y * 2u));
            const ColorLinear c01 = source.SampleClamped(static_cast<int>(x * 2u), static_cast<int>(y * 2u + 1u));
            const ColorLinear c11 = source.SampleClamped(static_cast<int>(x * 2u + 1u), static_cast<int>(y * 2u + 1u));
            out.At(x, y) = ColorLinear(
                (c00.r + c10.r + c01.r + c11.r) * 0.25f,
                (c00.g + c10.g + c01.g + c11.g) * 0.25f,
                (c00.b + c10.b + c01.b + c11.b) * 0.25f,
                (c00.a + c10.a + c01.a + c11.a) * 0.25f);
        }
    }
    return out;
}

ImageBuffer BilinearUpscale(const ImageBuffer& source, std::uint32_t outW, std::uint32_t outH)
{
    ImageBuffer out(outW, outH);
    for (std::uint32_t y = 0; y < outH; ++y)
    {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(outH);
        for (std::uint32_t x = 0; x < outW; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(outW);
            out.At(x, y) = source.SampleBilinear(u, v);
        }
    }
    return out;
}

TEST(StylizedRenderingTests, ContourScalerPreservesFlatRegionsExactly)
{
    const ColorLinear flatColor(0.24f, 0.58f, 0.77f, 1.0f);
    const ImageBuffer source(8, 8, flatColor);

    for (float scale : {2.0f, 3.0f, 4.0f})
    {
        ContourScaleParams params;
        params.ScaleFactor = scale;
        const ImageBuffer scaled = ScalePixelArtContour(source, params);

        ASSERT_EQ(scaled.Width, static_cast<std::uint32_t>(8.0f * scale));
        ASSERT_EQ(scaled.Height, static_cast<std::uint32_t>(8.0f * scale));
        for (const ColorLinear& pixel : scaled.Pixels)
        {
            EXPECT_NEAR(pixel.r, flatColor.r, 1e-6f);
            EXPECT_NEAR(pixel.g, flatColor.g, 1e-6f);
            EXPECT_NEAR(pixel.b, flatColor.b, 1e-6f);
            EXPECT_NEAR(pixel.a, flatColor.a, 1e-6f);
        }
    }
}

TEST(StylizedRenderingTests, ContourScalerPreservesStraightOrthogonalEdges)
{
    ImageBuffer source(8, 8, ColorLinear(0.05f, 0.05f, 0.08f, 1.0f));
    for (std::uint32_t y = 0; y < source.Height; ++y)
    {
        for (std::uint32_t x = 4; x < source.Width; ++x)
            source.At(x, y) = ColorLinear(0.92f, 0.90f, 0.85f, 1.0f);
    }

    ContourScaleParams params;
    params.ScaleFactor = 3.0f;
    const ImageBuffer scaled = ScalePixelArtContour(source, params);
    ExpectAllFinite(scaled);

    for (std::uint32_t y = 0; y < scaled.Height; ++y)
    {
        for (std::uint32_t x = 0; x < 12; ++x)
            EXPECT_NEAR(scaled.At(x, y).r, 0.05f, 1e-6f);
        for (std::uint32_t x = 12; x < scaled.Width; ++x)
            EXPECT_NEAR(scaled.At(x, y).r, 0.92f, 1e-6f);
    }
}

TEST(StylizedRenderingTests, ContourScalerSmoothsDiagonalContours)
{
    const ColorLinear dark(0.04f, 0.06f, 0.12f, 1.0f);
    const ColorLinear light(0.94f, 0.95f, 0.98f, 1.0f);
    ImageBuffer source(8, 8, dark);
    for (std::uint32_t y = 0; y < source.Height; ++y)
    {
        for (std::uint32_t x = 0; x < source.Width; ++x)
        {
            if (x > y)
                source.At(x, y) = light;
        }
    }

    ContourScaleParams params2x;
    params2x.ScaleFactor = 2.0f;
    params2x.EdgeBlendWidth = 0.25f;
    const ImageBuffer scaled2x = ScalePixelArtContour(source, params2x);
    ASSERT_EQ(scaled2x.Width, 16u);
    ASSERT_EQ(scaled2x.Height, 16u);
    ExpectAllFinite(scaled2x);

    // At 2x scale, diagonal corner sub-texels should contain smooth blended values.
    int blendedCount = 0;
    for (const ColorLinear& pixel : scaled2x.Pixels)
    {
        const float luma = RelativeLuminance(pixel);
        if (luma > RelativeLuminance(dark) + 0.05f && luma < RelativeLuminance(light) - 0.05f)
            ++blendedCount;
    }
    EXPECT_GT(blendedCount, 0);

    // Far interior corners remain bit-exact untouched.
    EXPECT_NEAR(scaled2x.At(0, 15).r, dark.r, 1e-6f);
    EXPECT_NEAR(scaled2x.At(15, 0).r, light.r, 1e-6f);
}

TEST(StylizedRenderingTests, ContourScalerHandlesFractionalFreeScale)
{
    ImageBuffer source(8, 8, ColorLinear(0.15f, 0.25f, 0.45f, 1.0f));
    for (std::uint32_t y = 0; y < 8; ++y)
        for (std::uint32_t x = 0; x < 8; ++x)
            if (x + y >= 7)
                source.At(x, y) = ColorLinear(0.85f, 0.72f, 0.30f, 1.0f);

    ContourScaleParams params;
    params.ScaleFactor = 2.5f;
    const ImageBuffer scaled = ScalePixelArtContour(source, params);
    EXPECT_EQ(scaled.Width, 20u);
    EXPECT_EQ(scaled.Height, 20u);
    ExpectAllFinite(scaled);
    EXPECT_NEAR(scaled.At(0, 0).r, 0.15f, 1e-6f);
    EXPECT_NEAR(scaled.At(19, 19).r, 0.85f, 1e-6f);
}

TEST(StylizedRenderingTests, PerceptualDownsamplePreservesContrastOverBoxFilter)
{
    // Construct a 32x32 image with fine alternating lines and high-contrast edges.
    ImageBuffer source(32, 32, ColorLinear(0.20f, 0.20f, 0.22f, 1.0f));
    for (std::uint32_t y = 0; y < source.Height; ++y)
    {
        for (std::uint32_t x = 0; x < source.Width; ++x)
        {
            const bool fineBar = (x % 3u == 0u) || (y % 4u == 0u);
            const bool brightRegion = ((x / 8u + y / 8u) % 2u) == 0u;
            if (fineBar && brightRegion)
                source.At(x, y) = ColorLinear(0.95f, 0.94f, 0.90f, 1.0f);
            else if (fineBar)
                source.At(x, y) = ColorLinear(0.04f, 0.05f, 0.06f, 1.0f);
        }
    }

    PerceptualDownsampleParams params;
    params.ScaleFactor = 0.5f;
    params.ContrastStrength = 1.0f;
    params.MaxGain = 3.0f;
    const ImageBuffer perceptual = DownsamplePerceptual(source, params);
    const ImageBuffer box = BoxDownsample2x(source);

    ASSERT_EQ(perceptual.Width, 16u);
    ASSERT_EQ(perceptual.Height, 16u);
    ExpectAllFinite(perceptual);

    const float perceptualContrast = ComputeMeanLocalContrast(perceptual);
    const float boxContrast = ComputeMeanLocalContrast(box);
    EXPECT_GT(perceptualContrast, boxContrast);
}

TEST(StylizedRenderingTests, PerceptualDownsampleLeavesFlatRegionsExact)
{
    const ColorLinear flat(0.42f, 0.37f, 0.61f, 1.0f);
    const ImageBuffer source(16, 16, flat);

    PerceptualDownsampleParams params;
    params.ScaleFactor = 0.5f;
    const ImageBuffer out = DownsamplePerceptual(source, params);
    ASSERT_EQ(out.Width, 8u);
    ASSERT_EQ(out.Height, 8u);
    for (const ColorLinear& pixel : out.Pixels)
    {
        EXPECT_NEAR(pixel.r, flat.r, 1e-4f);
        EXPECT_NEAR(pixel.g, flat.g, 1e-4f);
        EXPECT_NEAR(pixel.b, flat.b, 1e-4f);
        EXPECT_NEAR(pixel.a, flat.a, 1e-4f);
    }
}

TEST(StylizedRenderingTests, PerceptualDownsampleClampsToUnitRange)
{
    ImageBuffer source(16, 16, ColorLinear(0.0f, 0.0f, 0.0f, 1.0f));
    for (std::uint32_t y = 0; y < 16; ++y)
        for (std::uint32_t x = 0; x < 16; ++x)
            if ((x + y) % 2u == 0u)
                source.At(x, y) = ColorLinear(1.0f, 1.0f, 1.0f, 1.0f);

    PerceptualDownsampleParams params;
    params.ScaleFactor = 0.5f;
    params.ContrastStrength = 2.0f;
    params.MaxGain = 5.0f;
    params.ClampToUnit = true;
    const ImageBuffer out = DownsamplePerceptual(source, params);
    ExpectAllFinite(out);
    for (const ColorLinear& pixel : out.Pixels)
    {
        EXPECT_GE(pixel.r, 0.0f);
        EXPECT_LE(pixel.r, 1.0f);
        EXPECT_GE(pixel.g, 0.0f);
        EXPECT_LE(pixel.g, 1.0f);
        EXPECT_GE(pixel.b, 0.0f);
        EXPECT_LE(pixel.b, 1.0f);
    }
}

TEST(StylizedRenderingTests, GradientUpscaleSharpensEdgeWithoutRinging)
{
    // High-contrast vertical step edge between 0.15 and 0.85.
    const float lowVal = 0.15f;
    const float highVal = 0.85f;
    ImageBuffer source(10, 10, ColorLinear(lowVal, lowVal, lowVal, 1.0f));
    for (std::uint32_t y = 0; y < source.Height; ++y)
    {
        for (std::uint32_t x = 5; x < source.Width; ++x)
            source.At(x, y) = ColorLinear(highVal, highVal, highVal, 1.0f);
    }

    GradientUpscaleParams params;
    params.ScaleFactor = 2.0f;
    params.EdgeSensitivity = 6.0f;
    params.DirectionalStretch = 1.8f;
    params.Sharpness = 0.85f;
    params.EnableSharpening = true;

    const ImageBuffer upscaled = UpscaleGradientSteered(source, params);
    const ImageBuffer bilinear = BilinearUpscale(source, upscaled.Width, upscaled.Height);

    ASSERT_EQ(upscaled.Width, 20u);
    ASSERT_EQ(upscaled.Height, 20u);
    ExpectAllFinite(upscaled);

    // Zero overshoot/ringing guarantee across the entire output buffer.
    for (const ColorLinear& pixel : upscaled.Pixels)
    {
        EXPECT_GE(pixel.r, lowVal - 1e-5f);
        EXPECT_LE(pixel.r, highVal + 1e-5f);
        EXPECT_GE(pixel.g, lowVal - 1e-5f);
        EXPECT_LE(pixel.g, highVal + 1e-5f);
        EXPECT_GE(pixel.b, lowVal - 1e-5f);
        EXPECT_LE(pixel.b, highVal + 1e-5f);
    }

    // Measure transition steepness across the center edge column (x=9 -> x=10).
    const float upscaledSlope = upscaled.At(10, 10).r - upscaled.At(9, 10).r;
    const float bilinearSlope = bilinear.At(10, 10).r - bilinear.At(9, 10).r;
    EXPECT_GT(upscaledSlope, bilinearSlope);
}

TEST(StylizedRenderingTests, ToonRampQuantizesCrisplyAndBlendsSmoothly)
{
    ToonRampParams crisp;
    crisp.Bands = 4;
    crisp.Softness = 0.0f;

    std::set<int> uniqueSteps;
    for (int i = 0; i <= 100; ++i)
    {
        const float t = static_cast<float>(i) / 100.0f;
        const float q = EvaluateToonRamp(t, crisp);
        EXPECT_GE(q, 0.0f);
        EXPECT_LE(q, 1.0f);
        uniqueSteps.insert(static_cast<int>(std::llround(q * 1000.0f)));
    }
    EXPECT_EQ(uniqueSteps.size(), 4u);

    ToonRampParams smooth = crisp;
    smooth.Softness = 0.5f;
    float previous = -1.0f;
    for (int i = 0; i <= 100; ++i)
    {
        const float t = static_cast<float>(i) / 100.0f;
        const float q = EvaluateToonRamp(t, smooth);
        EXPECT_GE(q + 1e-6f, previous);
        previous = q;
    }
    // Midpoint between band 0 and band 1 should lie strictly between 0 and 1/3.
    const float mid = EvaluateToonRamp(1.0f / 6.0f, smooth);
    EXPECT_GT(mid, 0.01f);
    EXPECT_LT(mid, 0.32f);
}

TEST(StylizedRenderingTests, ToonQuantizeAppliesTintsAndRimBoost)
{
    ImageBuffer gradient(16, 4);
    for (std::uint32_t y = 0; y < gradient.Height; ++y)
    {
        for (std::uint32_t x = 0; x < gradient.Width; ++x)
        {
            const float v = static_cast<float>(x) / static_cast<float>(gradient.Width - 1u);
            gradient.At(x, y) = ColorLinear(v, v, v, 1.0f);
        }
    }

    ToonRampParams noRim;
    noRim.Bands = 4;
    noRim.Softness = 0.0f;
    noRim.RimStrength = 0.0f;
    const ImageBuffer baseToon = ApplyToonQuantize(gradient, noRim);
    ExpectAllFinite(baseToon);

    ToonRampParams withRim = noRim;
    withRim.RimThreshold = 0.7f;
    withRim.RimStrength = 0.5f;
    const ImageBuffer rimToon = ApplyToonQuantize(gradient, withRim);
    ExpectAllFinite(rimToon);

    EXPECT_GT(RelativeLuminance(rimToon.At(15, 2)), RelativeLuminance(baseToon.At(15, 2)));
}

TEST(StylizedRenderingTests, RetroPaletteMappingMatchesExactEntriesAndDithers)
{
    const std::vector<RetroPalettePreset> presets = {
        RetroPalettePreset::AmberMonochrome,
        RetroPalettePreset::PhosphorGreen,
        RetroPalettePreset::SixteenColorClassic,
        RetroPalettePreset::WarmSunset,
        RetroPalettePreset::CoolNordic,
        RetroPalettePreset::PastelStudio,
    };

    for (RetroPalettePreset preset : presets)
    {
        const std::vector<ColorLinear> palette = BuildBuiltInPalette(preset);
        ASSERT_GE(palette.size(), 4u);
        for (const ColorLinear& entry : palette)
        {
            EXPECT_TRUE(IsFiniteColor(entry));
        }
    }

    ImageBuffer gradient(32, 8);
    for (std::uint32_t y = 0; y < gradient.Height; ++y)
    {
        for (std::uint32_t x = 0; x < gradient.Width; ++x)
        {
            const float v = static_cast<float>(x) / static_cast<float>(gradient.Width - 1u);
            gradient.At(x, y) = ColorLinear(v, v * 0.6f, 1.0f - v, 0.75f);
        }
    }

    const std::vector<ColorLinear> palette = BuildBuiltInPalette(RetroPalettePreset::AmberMonochrome);
    const ImageBuffer exact = QuantizeToPalette(gradient, palette, 0.0f, true);
    ExpectAllFinite(exact);

    for (const ColorLinear& pixel : exact.Pixels)
    {
        bool matched = false;
        for (const ColorLinear& entry : palette)
        {
            if (std::abs(pixel.r - entry.r) < 1e-5f &&
                std::abs(pixel.g - entry.g) < 1e-5f &&
                std::abs(pixel.b - entry.b) < 1e-5f)
            {
                matched = true;
                break;
            }
        }
        EXPECT_TRUE(matched);
        EXPECT_NEAR(pixel.a, 0.75f, 1e-6f);
    }

    // Smooth mid-tone band between palette entries 1 and 2 with ordered Bayer dithering
    // should mix multiple palette entries.
    const ColorLinear midpoint(
        (palette[1].r + palette[2].r) * 0.5f,
        (palette[1].g + palette[2].g) * 0.5f,
        (palette[1].b + palette[2].b) * 0.5f,
        1.0f);
    const ImageBuffer midGray(16, 16, midpoint);
    const ImageBuffer dithered = QuantizeToPalette(midGray, palette, 1.0f, true);
    std::set<int> usedColors;
    for (const ColorLinear& pixel : dithered.Pixels)
        usedColors.insert(static_cast<int>(std::llround(pixel.r * 1000.0f)));
    EXPECT_GT(usedColors.size(), 1u);
}

TEST(StylizedRenderingTests, NanInfAndDegenerateInputsAreSafe)
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    ImageBuffer dirty(6, 6, ColorLinear(0.5f, 0.5f, 0.5f, 1.0f));
    dirty.At(0, 0) = ColorLinear(nan, inf, -inf, nan);
    dirty.At(2, 3) = ColorLinear(-5.0f, nan, 2.0f, -1.0f);

    StylizedSettings settings;
    settings.Contour.ScaleFactor = nan;
    settings.Contour.ColorThreshold = -inf;
    settings.Downsample.ScaleFactor = -2.0f;
    settings.Downsample.ContrastStrength = inf;
    settings.Upscale.ScaleFactor = nan;
    settings.Upscale.Sharpness = inf;
    settings.Toon.Bands = -3;
    settings.Toon.Softness = nan;
    settings.Palette.DitherStrength = inf;

    for (StylizedMode mode : {
             StylizedMode::ContourPixelArt,
             StylizedMode::PerceptualDownsample,
             StylizedMode::GradientUpscale,
             StylizedMode::ToonQuantize,
             StylizedMode::RetroPalette,
         })
    {
        settings.Mode = mode;
        const ImageBuffer out = ProcessImage(dirty, settings);
        ExpectAllFinite(out);
    }

    // Degenerate empty image and empty palette return safely without crashing.
    const ImageBuffer empty;
    EXPECT_FALSE(ProcessImage(empty, settings).IsValid());
    EXPECT_TRUE(QuantizeToPalette(dirty, {}, 0.5f, true).IsValid());
    ExpectAllFinite(QuantizeToPalette(dirty, {}, 0.5f, true));
}

TEST(StylizedRenderingTests, ProcessImageComputesAccurateMetrics)
{
    const ImageBuffer swatch = MakePreviewSwatch(16, 16);
    ExpectAllFinite(swatch);

    StylizedSettings settings;
    settings.Mode = StylizedMode::RetroPalette;
    settings.Palette.Preset = RetroPalettePreset::SixteenColorClassic;
    const ImageBuffer output = ProcessImage(swatch, settings);
    const ProcessingMetrics metrics = ComputeMetrics(swatch, output, settings);

    EXPECT_EQ(metrics.InputWidth, 16u);
    EXPECT_EQ(metrics.InputHeight, 16u);
    EXPECT_EQ(metrics.OutputWidth, 16u);
    EXPECT_EQ(metrics.OutputHeight, 16u);
    EXPECT_EQ(metrics.PaletteEntries, 16u);
    EXPECT_TRUE(std::isfinite(metrics.InputLocalContrast));
    EXPECT_TRUE(std::isfinite(metrics.OutputLocalContrast));
}

TEST(StylizedRenderingComponentTests, RegistryFactoryWorldAndSchemaRoundTrip)
{
    using Comp = Components::StylizedRendering;
    RegisterStylizedRenderingSceneSchemas();
    const Comp defaults{};
    ECS::ComponentFactory::RegisterDefaultBytes(
        ECS::GetComponentTypeId<Comp>(), &defaults, sizeof(defaults), /*addable=*/true);

    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Comp>();
    EXPECT_TRUE(ECS::ComponentFactory::Has(typeId));
    EXPECT_EQ(ECS::ComponentFactory::GetDefaultByteSize(typeId), sizeof(Comp));
    const auto registered = ECS::ComponentFactory::RegisteredTypes();
    EXPECT_NE(std::find(registered.begin(), registered.end(), typeId), registered.end());

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(ECS::ComponentFactory::Create(world, entity, typeId));
    ASSERT_TRUE(world.HasComponent<Comp>(entity));

    Comp* comp = world.GetComponentForWrite<Comp>(entity);
    ASSERT_NE(comp, nullptr);
    comp->Mode = Components::StylizedRenderingMode::RetroPalette;
    comp->ContourScaleFactor = 4.0f;
    comp->DownsampleClampToUnit = false;
    comp->UpscaleEnableSharpening = false;
    comp->ToonBands = 6;
    comp->ToonShadowTint[0] = 0.1f;
    comp->ToonShadowTint[1] = 0.2f;
    comp->ToonShadowTint[2] = 0.3f;
    comp->ToonShadowTint[3] = 1.0f;
    comp->PalettePreset = Components::StylizedPalettePreset::WarmSunset;
    comp->PaletteDitherStrength = 0.6f;
    comp->PalettePreserveAlpha = false;

    const auto* schema = Scene::SceneSchemaRegistry::Find("StylizedRendering");
    ASSERT_NE(schema, nullptr);
    EXPECT_TRUE(schema->IsPresent(world, entity));

    std::vector<std::string> lines;
    schema->Serialize(world, entity, Scene::SceneWriteContext::WithoutWorld(), lines);
    EXPECT_FALSE(lines.empty());

    const ECS::EntityHandle restored = world.CreateEntity();
    const Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::string_view fullKey(line.data(), eq);
        const std::size_t dot = fullKey.find('.');
        ASSERT_NE(dot, std::string_view::npos);
        const std::string_view prop = fullKey.substr(dot + 1);
        const std::string_view val(line.data() + eq + 3, line.size() - eq - 3);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, restored, readCtx, prop, val, &err)) << line << ": " << err;
    }

    const Comp* loaded = world.GetComponent<Comp>(restored);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->Mode, Components::StylizedRenderingMode::RetroPalette);
    EXPECT_FLOAT_EQ(loaded->ContourScaleFactor, 4.0f);
    EXPECT_FALSE(loaded->DownsampleClampToUnit);
    EXPECT_FALSE(loaded->UpscaleEnableSharpening);
    EXPECT_EQ(loaded->ToonBands, 6);
    EXPECT_FLOAT_EQ(loaded->ToonShadowTint[0], 0.1f);
    EXPECT_FLOAT_EQ(loaded->ToonShadowTint[1], 0.2f);
    EXPECT_FLOAT_EQ(loaded->ToonShadowTint[2], 0.3f);
    EXPECT_FLOAT_EQ(loaded->ToonShadowTint[3], 1.0f);
    EXPECT_EQ(loaded->PalettePreset, Components::StylizedPalettePreset::WarmSunset);
    EXPECT_FLOAT_EQ(loaded->PaletteDitherStrength, 0.6f);
    EXPECT_FALSE(loaded->PalettePreserveAlpha);
}

TEST(StylizedRenderingRuntimeTests, ExtractionPublishesActiveProfileAndClearsOnRemoval)
{
    using Comp = Components::StylizedRendering;
    ECS::ComponentRegistry::RegisterComponent<Comp>("StylizedRendering");

    auto& service = StylizedRenderingProfileService::Get();
    service.Clear();

    ECS::World world;
    StylizedRenderingExtractionSystem system;

    // Empty world leaves no active profile.
    system.Update(world, 0.0f);
    StylizedRenderingProfileSnapshot snap{};
    EXPECT_FALSE(service.TryGetActiveProfile(snap));

    // A disabled entity should be ignored when an enabled entity exists.
    const ECS::EntityHandle disabledEntity = world.CreateEntity();
    Comp disabledComp{};
    disabledComp.Mode = Components::StylizedRenderingMode::ToonQuantize;
    disabledComp.ToonBands = 2;
    world.AddComponentImmediate(disabledEntity, disabledComp);
    ECS::Entity(&world, disabledEntity).SetEnabled<Comp>(false);

    const ECS::EntityHandle activeEntity = world.CreateEntity();
    Comp activeComp{};
    activeComp.Mode = Components::StylizedRenderingMode::RetroPalette;
    activeComp.ToonBands = 5;
    activeComp.ToonRimStrength = 0.4f;
    activeComp.PalettePreset = Components::StylizedPalettePreset::WarmSunset;
    activeComp.PaletteDitherStrength = 0.35f;
    world.AddComponentImmediate(activeEntity, activeComp);

    system.Update(world, 0.0f);
    ASSERT_TRUE(service.TryGetActiveProfile(snap));
    EXPECT_EQ(snap.WorldId, world.GetWorldId());
    EXPECT_EQ(snap.Entity, activeEntity);
    EXPECT_EQ(snap.Parameters.Mode, Components::StylizedRenderingMode::RetroPalette);
    EXPECT_EQ(snap.Parameters.ToonBands, 5);
    EXPECT_EQ(snap.Parameters.PalettePreset, Components::StylizedPalettePreset::WarmSunset);
    EXPECT_FLOAT_EQ(snap.Parameters.PaletteDitherStrength, 0.35f);
    EXPECT_EQ(snap.ToonLut.size(), kToonLutResolution);
    EXPECT_EQ(snap.PaletteLut.size(), BuildBuiltInPalette(RetroPalettePreset::WarmSunset).size());
    for (const ColorLinear& entry : snap.ToonLut)
        EXPECT_TRUE(IsFiniteColor(entry));
    const std::uint64_t rev0 = snap.Revision;
    EXPECT_GT(rev0, 0u);

    // Identical re-extraction keeps the same revision without unnecessary churn.
    system.Update(world, 0.016f);
    ASSERT_TRUE(service.TryGetActiveProfile(snap));
    EXPECT_EQ(snap.Revision, rev0);

    // Modifying the component updates the snapshot and bumps Revision.
    activeComp.PalettePreset = Components::StylizedPalettePreset::PhosphorGreen;
    activeComp.ToonBands = 3;
    world.AddComponentImmediate(activeEntity, activeComp);
    system.Update(world, 0.016f);
    ASSERT_TRUE(service.TryGetActiveProfile(snap));
    EXPECT_GT(snap.Revision, rev0);
    EXPECT_EQ(snap.Parameters.PalettePreset, Components::StylizedPalettePreset::PhosphorGreen);
    EXPECT_EQ(snap.Parameters.ToonBands, 3);
    EXPECT_EQ(snap.PaletteLut.size(), BuildBuiltInPalette(RetroPalettePreset::PhosphorGreen).size());

    // Removing the non-active entity does not clear the active profile.
    service.ClearIfEntity(world.GetWorldId(), disabledEntity);
    EXPECT_TRUE(service.TryGetActiveProfile(snap));

    // Removing the active entity clears the profile on ClearIfEntity and on re-extraction.
    world.RemoveComponentImmediate<Comp>(activeEntity);
    service.ClearIfEntity(world.GetWorldId(), activeEntity);
    EXPECT_FALSE(service.TryGetActiveProfile(snap));

    // Re-adding and running extraction repopulates; running extraction after removal clears.
    world.AddComponentImmediate(activeEntity, activeComp);
    system.Update(world, 0.016f);
    ASSERT_TRUE(service.TryGetActiveProfile(snap));
    world.RemoveComponentImmediate<Comp>(activeEntity);
    system.Update(world, 0.016f);
    EXPECT_FALSE(service.TryGetActiveProfile(snap));

    service.Clear();
}

} // namespace
} // namespace GameEngine::StylizedRendering
