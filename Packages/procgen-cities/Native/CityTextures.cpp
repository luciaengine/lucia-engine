#include "CityTextures.h"

#include "Image/Encode.h"
#include "ProceduralMaterial/MaterialGraphCompiler.h"
#include "ProceduralMaterial/MaterialGraphEvaluator.h"
#include "ProceduralMaterial/MaterialGraphPresets.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::ProcgenCities
{
namespace
{
constexpr int kTile = 128;
constexpr int kWidth = 4 * kTile;
constexpr int kHeight = 2 * kTile;

void Paint(std::vector<std::uint8_t>& pixels, int tile, int x, int y, int width, int height, std::uint32_t rgb)
{
    for (int row = y; row < y + height; ++row)
    {
        for (int col = x; col < x + width; ++col)
        {
            const int index = ((tile / 4 * kTile + row) * kWidth + tile % 4 * kTile + col) * 4;
            pixels[index] = static_cast<std::uint8_t>(rgb >> 16);
            pixels[index + 1] = static_cast<std::uint8_t>(rgb >> 8);
            pixels[index + 2] = static_cast<std::uint8_t>(rgb);
        }
    }
}

std::uint8_t LinearToSrgbByte(float v)
{
    const float c = std::clamp(v, 0.0f, 1.0f);
    const float s = c <= 0.0031308f ? (c * 12.92f)
                                    : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
    return static_cast<std::uint8_t>(std::lround(std::clamp(s, 0.0f, 1.0f) * 255.0f));
}

std::uint8_t LinearToByte(float v)
{
    return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
}

ProceduralMaterial::GraphParamValue NumParam(float v)
{
    ProceduralMaterial::GraphParamValue p;
    p.Kind = ProceduralMaterial::GraphParamKind::Number;
    p.NumberValue = v;
    return p;
}

ProceduralMaterial::GraphParamValue IntParam(int v)
{
    ProceduralMaterial::GraphParamValue p;
    p.Kind = ProceduralMaterial::GraphParamKind::Int;
    p.IntValue = v;
    return p;
}

ProceduralMaterial::GraphParamValue ChoiceParam(std::string v)
{
    ProceduralMaterial::GraphParamValue p;
    p.Kind = ProceduralMaterial::GraphParamKind::Choice;
    p.ChoiceValue = std::move(v);
    return p;
}

ProceduralMaterial::GraphParamValue ColorParam(ColorLinear c)
{
    ProceduralMaterial::GraphParamValue p;
    p.Kind = ProceduralMaterial::GraphParamKind::Color;
    p.ColorValue = c;
    return p;
}

ProceduralMaterial::GraphParamValue StopsParam(std::vector<ProceduralMaterial::GradientStop> stops)
{
    ProceduralMaterial::GraphParamValue p;
    p.Kind = ProceduralMaterial::GraphParamKind::Stops;
    p.StopsValue = std::move(stops);
    return p;
}

ProceduralMaterial::GraphNodeDesc& PushGraphNode(ProceduralMaterial::MaterialGraphDocument& doc,
                                                 std::uint32_t id,
                                                 std::string type,
                                                 float x,
                                                 float y)
{
    ProceduralMaterial::GraphNodeDesc node;
    node.Id = id;
    node.Type = std::move(type);
    node.PosX = x;
    node.PosY = y;
    doc.Nodes.push_back(std::move(node));
    return doc.Nodes.back();
}

void PushGraphLink(ProceduralMaterial::MaterialGraphDocument& doc,
                   std::uint32_t fromNode,
                   std::string fromPort,
                   std::uint32_t toNode,
                   std::string toPort)
{
    doc.Links.push_back(
        ProceduralMaterial::GraphLink{fromNode, std::move(fromPort), toNode, std::move(toPort)});
}

ProceduralMaterial::MaterialGraphDocument BuildCityBrickGraph(std::uint32_t size, std::uint32_t seed)
{
    ProceduralMaterial::MaterialGraphDocument doc;
    doc.Name = "city_brick";
    doc.Size = size;
    doc.Seed = seed;
    doc.Material.Metallic = 0.0f;
    doc.Material.Roughness = 0.84f;

    auto& bricks = PushGraphNode(doc, 1, "bricks", 0.0f, 0.0f);
    bricks.Params.InsertOrAssign("columns", IntParam(8));
    bricks.Params.InsertOrAssign("rows", IntParam(16));
    bricks.Params.InsertOrAssign("mortar", NumParam(0.045f));
    bricks.Params.InsertOrAssign("offset", NumParam(0.5f));
    bricks.Params.InsertOrAssign("variation", NumParam(0.30f));
    bricks.Params.InsertOrAssign("mortarValue", NumParam(0.08f));

    auto& detail = PushGraphNode(doc, 2, "fbm", 0.0f, 180.0f);
    detail.Params.InsertOrAssign("cells", IntParam(14));
    detail.Params.InsertOrAssign("octaves", IntParam(4));
    detail.Params.InsertOrAssign("gain", NumParam(0.55f));

    auto& heightBlend = PushGraphNode(doc, 3, "blend", 220.0f, 80.0f);
    heightBlend.Params.InsertOrAssign("mode", ChoiceParam("overlay"));
    heightBlend.Params.InsertOrAssign("opacity", NumParam(0.24f));

    auto& albedoRamp = PushGraphNode(doc, 4, "ramp", 460.0f, -40.0f);
    albedoRamp.Params.InsertOrAssign(
        "stops", StopsParam({
                     {0.00f, {0.34f, 0.32f, 0.29f, 1.0f}},
                     {0.18f, {0.26f, 0.14f, 0.11f, 1.0f}},
                     {0.62f, {0.41f, 0.21f, 0.15f, 1.0f}},
                     {1.00f, {0.50f, 0.29f, 0.21f, 1.0f}},
                 }));

    auto& normal = PushGraphNode(doc, 5, "normal_from_height", 460.0f, 120.0f);
    normal.Params.InsertOrAssign("strength", NumParam(3.2f));

    auto& ao = PushGraphNode(doc, 6, "ambient_occlusion", 460.0f, 240.0f);
    ao.Params.InsertOrAssign("radius", NumParam(8.0f));
    ao.Params.InsertOrAssign("strength", NumParam(1.1f));

    PushGraphNode(doc, 7, "invert", 220.0f, 260.0f);
    auto& roughLevels = PushGraphNode(doc, 8, "levels", 460.0f, 360.0f);
    roughLevels.Params.InsertOrAssign("outLow", NumParam(0.68f));
    roughLevels.Params.InsertOrAssign("outHigh", NumParam(0.94f));

    auto& metal = PushGraphNode(doc, 9, "uniform", 460.0f, 460.0f);
    metal.Params.InsertOrAssign("color", ColorParam({0.0f, 0.0f, 0.0f, 1.0f}));

    PushGraphNode(doc, 10, "output", 760.0f, 160.0f);

    PushGraphLink(doc, 1, "value", 3, "a");
    PushGraphLink(doc, 2, "out", 3, "b");
    PushGraphLink(doc, 1, "mask", 3, "mask");
    PushGraphLink(doc, 3, "out", 4, "in");
    PushGraphLink(doc, 3, "out", 5, "height");
    PushGraphLink(doc, 3, "out", 6, "height");
    PushGraphLink(doc, 1, "mask", 7, "in");
    PushGraphLink(doc, 7, "out", 8, "in");
    PushGraphLink(doc, 4, "out", 10, "baseColor");
    PushGraphLink(doc, 5, "normal", 10, "normal");
    PushGraphLink(doc, 9, "out", 10, "metallic");
    PushGraphLink(doc, 8, "out", 10, "roughness");
    PushGraphLink(doc, 6, "out", 10, "occlusion");
    PushGraphLink(doc, 3, "out", 10, "height");
    return doc;
}

ProceduralMaterial::MaterialGraphDocument BuildCityCladdingGraph(std::uint32_t size, std::uint32_t seed)
{
    ProceduralMaterial::MaterialGraphDocument doc;
    doc.Name = "city_commercial";
    doc.Size = size;
    doc.Seed = seed;
    doc.Material.Metallic = 0.05f;
    doc.Material.Roughness = 0.72f;

    auto& panels = PushGraphNode(doc, 1, "bricks", 0.0f, 0.0f);
    panels.Params.InsertOrAssign("columns", IntParam(3));
    panels.Params.InsertOrAssign("rows", IntParam(4));
    panels.Params.InsertOrAssign("mortar", NumParam(0.025f));
    panels.Params.InsertOrAssign("offset", NumParam(0.0f));
    panels.Params.InsertOrAssign("variation", NumParam(0.18f));
    panels.Params.InsertOrAssign("mortarValue", NumParam(0.12f));

    auto& noise = PushGraphNode(doc, 2, "fbm", 0.0f, 180.0f);
    noise.Params.InsertOrAssign("cells", IntParam(10));
    noise.Params.InsertOrAssign("octaves", IntParam(4));
    noise.Params.InsertOrAssign("gain", NumParam(0.50f));

    auto& blend = PushGraphNode(doc, 3, "blend", 220.0f, 80.0f);
    blend.Params.InsertOrAssign("mode", ChoiceParam("overlay"));
    blend.Params.InsertOrAssign("opacity", NumParam(0.16f));

    auto& albedo = PushGraphNode(doc, 4, "ramp", 460.0f, -40.0f);
    albedo.Params.InsertOrAssign(
        "stops", StopsParam({
                     {0.00f, {0.20f, 0.21f, 0.22f, 1.0f}},
                     {0.25f, {0.36f, 0.37f, 0.38f, 1.0f}},
                     {0.75f, {0.48f, 0.49f, 0.49f, 1.0f}},
                     {1.00f, {0.58f, 0.58f, 0.56f, 1.0f}},
                 }));

    auto& normal = PushGraphNode(doc, 5, "normal_from_height", 460.0f, 120.0f);
    normal.Params.InsertOrAssign("strength", NumParam(2.0f));

    auto& rough = PushGraphNode(doc, 6, "levels", 460.0f, 280.0f);
    rough.Params.InsertOrAssign("outLow", NumParam(0.60f));
    rough.Params.InsertOrAssign("outHigh", NumParam(0.85f));

    auto& metal = PushGraphNode(doc, 7, "uniform", 460.0f, 400.0f);
    metal.Params.InsertOrAssign("color", ColorParam({0.05f, 0.05f, 0.05f, 1.0f}));

    PushGraphNode(doc, 8, "output", 760.0f, 160.0f);

    PushGraphLink(doc, 1, "value", 3, "a");
    PushGraphLink(doc, 2, "out", 3, "b");
    PushGraphLink(doc, 1, "mask", 3, "mask");
    PushGraphLink(doc, 3, "out", 4, "in");
    PushGraphLink(doc, 3, "out", 5, "height");
    PushGraphLink(doc, 2, "out", 6, "in");
    PushGraphLink(doc, 4, "out", 8, "baseColor");
    PushGraphLink(doc, 5, "normal", 8, "normal");
    PushGraphLink(doc, 7, "out", 8, "metallic");
    PushGraphLink(doc, 6, "out", 8, "roughness");
    PushGraphLink(doc, 3, "out", 8, "height");
    return doc;
}

ProceduralMaterial::MaterialGraphDocument BuildCityRoofGraph(std::uint32_t size, std::uint32_t seed)
{
    ProceduralMaterial::MaterialGraphDocument doc;
    doc.Name = "city_roof";
    doc.Size = size;
    doc.Seed = seed;
    doc.Material.Metallic = 0.0f;
    doc.Material.Roughness = 0.82f;

    auto& tiles = PushGraphNode(doc, 1, "bricks", 0.0f, 0.0f);
    tiles.Params.InsertOrAssign("columns", IntParam(6));
    tiles.Params.InsertOrAssign("rows", IntParam(12));
    tiles.Params.InsertOrAssign("mortar", NumParam(0.035f));
    tiles.Params.InsertOrAssign("offset", NumParam(0.5f));
    tiles.Params.InsertOrAssign("variation", NumParam(0.28f));
    tiles.Params.InsertOrAssign("mortarValue", NumParam(0.05f));

    auto& weather = PushGraphNode(doc, 2, "fbm", 0.0f, 180.0f);
    weather.Params.InsertOrAssign("cells", IntParam(12));
    weather.Params.InsertOrAssign("octaves", IntParam(4));
    weather.Params.InsertOrAssign("gain", NumParam(0.55f));

    auto& blend = PushGraphNode(doc, 3, "blend", 220.0f, 80.0f);
    blend.Params.InsertOrAssign("mode", ChoiceParam("overlay"));
    blend.Params.InsertOrAssign("opacity", NumParam(0.28f));

    auto& albedo = PushGraphNode(doc, 4, "ramp", 460.0f, -40.0f);
    albedo.Params.InsertOrAssign(
        "stops", StopsParam({
                     {0.00f, {0.06f, 0.07f, 0.08f, 1.0f}},
                     {0.35f, {0.12f, 0.13f, 0.15f, 1.0f}},
                     {0.75f, {0.18f, 0.19f, 0.21f, 1.0f}},
                     {1.00f, {0.25f, 0.26f, 0.28f, 1.0f}},
                 }));

    auto& normal = PushGraphNode(doc, 5, "normal_from_height", 460.0f, 120.0f);
    normal.Params.InsertOrAssign("strength", NumParam(3.4f));

    auto& rough = PushGraphNode(doc, 6, "levels", 460.0f, 280.0f);
    rough.Params.InsertOrAssign("outLow", NumParam(0.72f));
    rough.Params.InsertOrAssign("outHigh", NumParam(0.92f));

    auto& metal = PushGraphNode(doc, 7, "uniform", 460.0f, 400.0f);
    metal.Params.InsertOrAssign("color", ColorParam({0.0f, 0.0f, 0.0f, 1.0f}));

    PushGraphNode(doc, 8, "output", 760.0f, 160.0f);

    PushGraphLink(doc, 1, "value", 3, "a");
    PushGraphLink(doc, 2, "out", 3, "b");
    PushGraphLink(doc, 1, "mask", 3, "mask");
    PushGraphLink(doc, 3, "out", 4, "in");
    PushGraphLink(doc, 3, "out", 5, "height");
    PushGraphLink(doc, 2, "out", 6, "in");
    PushGraphLink(doc, 4, "out", 8, "baseColor");
    PushGraphLink(doc, 5, "normal", 8, "normal");
    PushGraphLink(doc, 7, "out", 8, "metallic");
    PushGraphLink(doc, 6, "out", 8, "roughness");
    PushGraphLink(doc, 3, "out", 8, "height");
    return doc;
}

ProceduralMaterial::MaterialGraphDocument BuildCitySidewalkGraph(std::uint32_t size, std::uint32_t seed)
{
    ProceduralMaterial::MaterialGraphDocument doc;
    doc.Name = "city_sidewalk";
    doc.Size = size;
    doc.Seed = seed;
    doc.Material.Metallic = 0.0f;
    doc.Material.Roughness = 0.85f;

    auto& slabs = PushGraphNode(doc, 1, "bricks", 0.0f, 0.0f);
    slabs.Params.InsertOrAssign("columns", IntParam(4));
    slabs.Params.InsertOrAssign("rows", IntParam(4));
    slabs.Params.InsertOrAssign("mortar", NumParam(0.025f));
    slabs.Params.InsertOrAssign("offset", NumParam(0.0f));
    slabs.Params.InsertOrAssign("variation", NumParam(0.14f));
    slabs.Params.InsertOrAssign("mortarValue", NumParam(0.10f));

    auto& grain = PushGraphNode(doc, 2, "fbm", 0.0f, 180.0f);
    grain.Params.InsertOrAssign("cells", IntParam(14));
    grain.Params.InsertOrAssign("octaves", IntParam(4));
    grain.Params.InsertOrAssign("gain", NumParam(0.52f));

    auto& blend = PushGraphNode(doc, 3, "blend", 220.0f, 80.0f);
    blend.Params.InsertOrAssign("mode", ChoiceParam("overlay"));
    blend.Params.InsertOrAssign("opacity", NumParam(0.20f));

    auto& albedo = PushGraphNode(doc, 4, "ramp", 460.0f, -40.0f);
    albedo.Params.InsertOrAssign(
        "stops", StopsParam({
                     {0.00f, {0.22f, 0.21f, 0.19f, 1.0f}},
                     {0.25f, {0.38f, 0.37f, 0.34f, 1.0f}},
                     {0.75f, {0.49f, 0.48f, 0.44f, 1.0f}},
                     {1.00f, {0.58f, 0.56f, 0.52f, 1.0f}},
                 }));

    auto& normal = PushGraphNode(doc, 5, "normal_from_height", 460.0f, 120.0f);
    normal.Params.InsertOrAssign("strength", NumParam(2.2f));

    auto& rough = PushGraphNode(doc, 6, "levels", 460.0f, 280.0f);
    rough.Params.InsertOrAssign("outLow", NumParam(0.78f));
    rough.Params.InsertOrAssign("outHigh", NumParam(0.92f));

    auto& metal = PushGraphNode(doc, 7, "uniform", 460.0f, 400.0f);
    metal.Params.InsertOrAssign("color", ColorParam({0.0f, 0.0f, 0.0f, 1.0f}));

    PushGraphNode(doc, 8, "output", 760.0f, 160.0f);

    PushGraphLink(doc, 1, "value", 3, "a");
    PushGraphLink(doc, 2, "out", 3, "b");
    PushGraphLink(doc, 1, "mask", 3, "mask");
    PushGraphLink(doc, 3, "out", 4, "in");
    PushGraphLink(doc, 3, "out", 5, "height");
    PushGraphLink(doc, 2, "out", 6, "in");
    PushGraphLink(doc, 4, "out", 8, "baseColor");
    PushGraphLink(doc, 5, "normal", 8, "normal");
    PushGraphLink(doc, 7, "out", 8, "metallic");
    PushGraphLink(doc, 6, "out", 8, "roughness");
    PushGraphLink(doc, 3, "out", 8, "height");
    return doc;
}

ProceduralMaterial::MaterialGraphDocument BuildCityGrassGraph(std::uint32_t size, std::uint32_t seed)
{
    ProceduralMaterial::MaterialGraphDocument doc;
    doc.Name = "city_grass";
    doc.Size = size;
    doc.Seed = seed;
    doc.Material.Metallic = 0.0f;
    doc.Material.Roughness = 0.90f;

    auto& macro = PushGraphNode(doc, 1, "fbm", 0.0f, 0.0f);
    macro.Params.InsertOrAssign("cells", IntParam(6));
    macro.Params.InsertOrAssign("octaves", IntParam(5));
    macro.Params.InsertOrAssign("gain", NumParam(0.55f));

    auto& micro = PushGraphNode(doc, 2, "fbm", 0.0f, 180.0f);
    micro.Params.InsertOrAssign("cells", IntParam(24));
    micro.Params.InsertOrAssign("octaves", IntParam(4));
    micro.Params.InsertOrAssign("gain", NumParam(0.62f));

    auto& blend = PushGraphNode(doc, 3, "blend", 220.0f, 80.0f);
    blend.Params.InsertOrAssign("mode", ChoiceParam("overlay"));
    blend.Params.InsertOrAssign("opacity", NumParam(0.45f));

    auto& albedo = PushGraphNode(doc, 4, "ramp", 460.0f, -40.0f);
    albedo.Params.InsertOrAssign(
        "stops", StopsParam({
                     {0.00f, {0.09f, 0.13f, 0.05f, 1.0f}},
                     {0.35f, {0.14f, 0.22f, 0.07f, 1.0f}},
                     {0.72f, {0.20f, 0.29f, 0.09f, 1.0f}},
                     {1.00f, {0.28f, 0.34f, 0.14f, 1.0f}},
                 }));

    auto& normal = PushGraphNode(doc, 5, "normal_from_height", 460.0f, 120.0f);
    normal.Params.InsertOrAssign("strength", NumParam(1.8f));

    auto& rough = PushGraphNode(doc, 6, "levels", 460.0f, 280.0f);
    rough.Params.InsertOrAssign("outLow", NumParam(0.85f));
    rough.Params.InsertOrAssign("outHigh", NumParam(0.96f));

    auto& metal = PushGraphNode(doc, 7, "uniform", 460.0f, 400.0f);
    metal.Params.InsertOrAssign("color", ColorParam({0.0f, 0.0f, 0.0f, 1.0f}));

    PushGraphNode(doc, 8, "output", 760.0f, 160.0f);

    PushGraphLink(doc, 1, "out", 3, "a");
    PushGraphLink(doc, 2, "out", 3, "b");
    PushGraphLink(doc, 3, "out", 4, "in");
    PushGraphLink(doc, 3, "out", 5, "height");
    PushGraphLink(doc, 2, "out", 6, "in");
    PushGraphLink(doc, 4, "out", 8, "baseColor");
    PushGraphLink(doc, 5, "normal", 8, "normal");
    PushGraphLink(doc, 7, "out", 8, "metallic");
    PushGraphLink(doc, 6, "out", 8, "roughness");
    PushGraphLink(doc, 3, "out", 8, "height");
    return doc;
}

ProceduralMaterial::MaterialGraphDocument BuildCityFoliageGraph(std::uint32_t size, std::uint32_t seed)
{
    ProceduralMaterial::MaterialGraphDocument doc;
    doc.Name = "city_foliage";
    doc.Size = size;
    doc.Seed = seed;
    doc.Material.Metallic = 0.0f;
    doc.Material.Roughness = 0.86f;

    auto& cells = PushGraphNode(doc, 1, "voronoi", 0.0f, 0.0f);
    cells.Params.InsertOrAssign("cells", IntParam(16));
    cells.Params.InsertOrAssign("mode", ChoiceParam("f1"));

    auto& dapple = PushGraphNode(doc, 2, "fbm", 0.0f, 180.0f);
    dapple.Params.InsertOrAssign("cells", IntParam(10));
    dapple.Params.InsertOrAssign("octaves", IntParam(4));
    dapple.Params.InsertOrAssign("gain", NumParam(0.56f));

    auto& blend = PushGraphNode(doc, 3, "blend", 220.0f, 80.0f);
    blend.Params.InsertOrAssign("mode", ChoiceParam("overlay"));
    blend.Params.InsertOrAssign("opacity", NumParam(0.45f));

    auto& albedo = PushGraphNode(doc, 4, "ramp", 460.0f, -40.0f);
    albedo.Params.InsertOrAssign(
        "stops", StopsParam({
                     {0.00f, {0.04f, 0.11f, 0.04f, 1.0f}},
                     {0.35f, {0.08f, 0.21f, 0.07f, 1.0f}},
                     {0.72f, {0.14f, 0.30f, 0.09f, 1.0f}},
                     {1.00f, {0.22f, 0.38f, 0.12f, 1.0f}},
                 }));

    auto& normal = PushGraphNode(doc, 5, "normal_from_height", 460.0f, 120.0f);
    normal.Params.InsertOrAssign("strength", NumParam(2.2f));

    auto& rough = PushGraphNode(doc, 6, "levels", 460.0f, 280.0f);
    rough.Params.InsertOrAssign("outLow", NumParam(0.78f));
    rough.Params.InsertOrAssign("outHigh", NumParam(0.94f));

    auto& metal = PushGraphNode(doc, 7, "uniform", 460.0f, 400.0f);
    metal.Params.InsertOrAssign("color", ColorParam({0.0f, 0.0f, 0.0f, 1.0f}));

    PushGraphNode(doc, 8, "output", 760.0f, 160.0f);

    PushGraphLink(doc, 1, "out", 3, "a");
    PushGraphLink(doc, 2, "out", 3, "b");
    PushGraphLink(doc, 3, "out", 4, "in");
    PushGraphLink(doc, 3, "out", 5, "height");
    PushGraphLink(doc, 2, "out", 6, "in");
    PushGraphLink(doc, 4, "out", 8, "baseColor");
    PushGraphLink(doc, 5, "normal", 8, "normal");
    PushGraphLink(doc, 7, "out", 8, "metallic");
    PushGraphLink(doc, 6, "out", 8, "roughness");
    PushGraphLink(doc, 3, "out", 8, "height");
    return doc;
}

ProceduralMaterial::MaterialGraphDocument BuildCityLeavesGraph(std::uint32_t size, std::uint32_t seed)
{
    ProceduralMaterial::MaterialGraphDocument doc;
    doc.Name = "city_leaves";
    doc.Size = size;
    doc.Seed = seed;
    doc.Material.Metallic = 0.0f;
    doc.Material.Roughness = 0.88f;

    auto& cells = PushGraphNode(doc, 1, "voronoi", 0.0f, 0.0f);
    cells.Params.InsertOrAssign("cells", IntParam(14));
    cells.Params.InsertOrAssign("mode", ChoiceParam("f1"));

    auto& noise = PushGraphNode(doc, 2, "fbm", 0.0f, 180.0f);
    noise.Params.InsertOrAssign("cells", IntParam(12));
    noise.Params.InsertOrAssign("octaves", IntParam(4));
    noise.Params.InsertOrAssign("gain", NumParam(0.58f));

    auto& blend = PushGraphNode(doc, 3, "blend", 220.0f, 80.0f);
    blend.Params.InsertOrAssign("mode", ChoiceParam("overlay"));
    blend.Params.InsertOrAssign("opacity", NumParam(0.45f));

    auto& albedo = PushGraphNode(doc, 4, "ramp", 460.0f, -40.0f);
    albedo.Params.InsertOrAssign(
        "stops", StopsParam({
                     {0.00f, {0.14f, 0.08f, 0.03f, 1.0f}},
                     {0.35f, {0.31f, 0.16f, 0.05f, 1.0f}},
                     {0.72f, {0.48f, 0.25f, 0.07f, 1.0f}},
                     {1.00f, {0.62f, 0.36f, 0.10f, 1.0f}},
                 }));

    auto& normal = PushGraphNode(doc, 5, "normal_from_height", 460.0f, 120.0f);
    normal.Params.InsertOrAssign("strength", NumParam(2.0f));

    auto& rough = PushGraphNode(doc, 6, "levels", 460.0f, 280.0f);
    rough.Params.InsertOrAssign("outLow", NumParam(0.82f));
    rough.Params.InsertOrAssign("outHigh", NumParam(0.95f));

    auto& metal = PushGraphNode(doc, 7, "uniform", 460.0f, 400.0f);
    metal.Params.InsertOrAssign("color", ColorParam({0.0f, 0.0f, 0.0f, 1.0f}));

    PushGraphNode(doc, 8, "output", 760.0f, 160.0f);

    PushGraphLink(doc, 1, "out", 3, "a");
    PushGraphLink(doc, 2, "out", 3, "b");
    PushGraphLink(doc, 3, "out", 4, "in");
    PushGraphLink(doc, 3, "out", 5, "height");
    PushGraphLink(doc, 2, "out", 6, "in");
    PushGraphLink(doc, 4, "out", 8, "baseColor");
    PushGraphLink(doc, 5, "normal", 8, "normal");
    PushGraphLink(doc, 7, "out", 8, "metallic");
    PushGraphLink(doc, 6, "out", 8, "roughness");
    PushGraphLink(doc, 3, "out", 8, "height");
    return doc;
}

ProceduralMaterial::MaterialGraphDocument BuildCityPresetGraph(CityPbrPreset preset, std::uint32_t size, std::uint32_t seed)
{
    switch (preset)
    {
    case CityPbrPreset::Road:
        return ProceduralMaterial::BuildProceduralMaterialPreset(
            ProceduralMaterial::ProceduralMaterialPreset::Cobblestone, size, seed);
    case CityPbrPreset::Building:
        return BuildCityBrickGraph(size, seed);
    case CityPbrPreset::Commercial:
        return BuildCityCladdingGraph(size, seed);
    case CityPbrPreset::Roof:
        return BuildCityRoofGraph(size, seed);
    case CityPbrPreset::Sidewalk:
        return BuildCitySidewalkGraph(size, seed);
    case CityPbrPreset::Grass:
        return BuildCityGrassGraph(size, seed);
    case CityPbrPreset::Stone:
        return ProceduralMaterial::BuildProceduralMaterialPreset(
            ProceduralMaterial::ProceduralMaterialPreset::MossyStone, size, seed);
    case CityPbrPreset::Bark:
        return ProceduralMaterial::BuildProceduralMaterialPreset(
            ProceduralMaterial::ProceduralMaterialPreset::WoodPlanks, size, seed);
    case CityPbrPreset::Foliage:
        return BuildCityFoliageGraph(size, seed);
    case CityPbrPreset::Leaves:
        return BuildCityLeavesGraph(size, seed);
    }
    return ProceduralMaterial::BuildProceduralMaterialPreset(
        ProceduralMaterial::ProceduralMaterialPreset::Cobblestone, size, seed);
}

bool WriteColorBufferPng(const std::filesystem::path& path,
                         const ProceduralMaterial::MaterialImageBuffer& buf,
                         bool encodeSrgb)
{
    if (buf.Empty())
        return false;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(buf.Width) * buf.Height * 4u, 255u);
    for (std::uint32_t y = 0; y < buf.Height; ++y)
    {
        for (std::uint32_t x = 0; x < buf.Width; ++x)
        {
            const ColorLinear c = buf.ColorAt(x, y);
            const std::size_t dst = (static_cast<std::size_t>(y) * buf.Width + x) * 4u;
            rgba[dst + 0u] = encodeSrgb ? LinearToSrgbByte(c.r) : LinearToByte(c.r);
            rgba[dst + 1u] = encodeSrgb ? LinearToSrgbByte(c.g) : LinearToByte(c.g);
            rgba[dst + 2u] = encodeSrgb ? LinearToSrgbByte(c.b) : LinearToByte(c.b);
            rgba[dst + 3u] = 255u;
        }
    }
    return Image::WritePngFile(path, rgba, buf.Width, buf.Height);
}

bool WriteScalarBufferPng(const std::filesystem::path& path,
                          const ProceduralMaterial::MaterialImageBuffer& buf,
                          std::uint32_t fallbackSize,
                          float fallbackValue)
{
    const std::uint32_t w = !buf.Empty() ? buf.Width : fallbackSize;
    const std::uint32_t h = !buf.Empty() ? buf.Height : fallbackSize;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * h * 4u, 255u);
    for (std::uint32_t y = 0; y < h; ++y)
    {
        for (std::uint32_t x = 0; x < w; ++x)
        {
            const float val = !buf.Empty() ? buf.ValueAt(x, y) : fallbackValue;
            const std::uint8_t byteVal = LinearToByte(val);
            const std::size_t dst = (static_cast<std::size_t>(y) * w + x) * 4u;
            rgba[dst + 0u] = byteVal;
            rgba[dst + 1u] = byteVal;
            rgba[dst + 2u] = byteVal;
            rgba[dst + 3u] = 255u;
        }
    }
    return Image::WritePngFile(path, rgba, w, h);
}

bool WriteFlatNormalPng(const std::filesystem::path& path, std::uint32_t size)
{
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(size) * size * 4u, 255u);
    for (std::size_t i = 0; i < static_cast<std::size_t>(size) * size; ++i)
    {
        rgba[i * 4u + 0u] = 128u;
        rgba[i * 4u + 1u] = 128u;
        rgba[i * 4u + 2u] = 255u;
        rgba[i * 4u + 3u] = 255u;
    }
    return Image::WritePngFile(path, rgba, size, size);
}

} // namespace

bool WriteFacadeAtlas(const std::filesystem::path& path)
{
    // Top row contains the exterior plaster, recess, frame and door. The lower row is room scenery.
    std::vector<std::uint8_t> pixels(kWidth * kHeight * 4, 255);
    Paint(pixels, 0, 0, 0, 64, 64, 0x94bbca);
    Paint(pixels, 0, 64, 0, 64, 64, 0xf6e6cd);
    Paint(pixels, 0, 0, 64, 64, 64, 0xcb8967);
    Paint(pixels, 0, 64, 64, 64, 64, 0xd7dedd);
    Paint(pixels, 1, 0, 0, 128, 128, 0x52667a);
    Paint(pixels, 2, 0, 0, 128, 128, 0x192737);
    Paint(pixels, 3, 0, 0, 128, 128, 0x593e32);
    Paint(pixels, 3, 24, 18, 80, 48, 0x233d4d);
    Paint(pixels, 3, 94, 72, 10, 5, 0xe7b869);
    constexpr std::uint32_t kWalls[] = {0xffcf87, 0x547694, 0x29465e, 0xffe6bd};
    for (int room = 0; room < 4; ++room)
    {
        const int tile = room + 4;
        Paint(pixels, tile, 0, 0, 128, 128, kWalls[room]);
        Paint(pixels, tile, 0, 102, 128, 26, 0x233440);
        const int lamp = room % 2 ? 92 : 33;
        Paint(pixels, tile, lamp, 0, 3, 30, 0x263542);
        Paint(pixels, tile, lamp - 12, 27, 27, 11, 0x283641);
        Paint(pixels, tile, lamp - 10, 38, 23, 4, room == 2 ? 0x416178 : 0xfffadc);
        const int shelf = lamp > 60 ? 22 : 78;
        Paint(pixels, tile, shelf, 22, 29, 82, 0x243040);
        for (int y = 28; y < 98; y += 18)
            for (int x = 4; x < 24; x += 5)
                Paint(pixels, tile, shelf + x, y, 4, 12, ((x + y + room) % 3) ? 0x4f7480 : 0xc98d5c);
        Paint(pixels, tile, 21, 82, 83, 27, 0x162638);
        Paint(pixels, tile, 26, 76, 35, 18, 0x345268);
        Paint(pixels, tile, 65, 76, 34, 18, 0x345268);
        for (int x : {0, 110})
            Paint(pixels, tile, x, 0, 18, 128, 0x233c51);
    }
    return Image::WritePngFile(path, pixels, kWidth, kHeight);
}

bool WriteRoadSurface(const std::filesystem::path& path, RoadSurface surface, float wear, std::uint32_t seed)
{
    if (surface >= RoadSurface::Count)
        return false;
    wear = ClampFinite(wear, 0.0f, 1.0f, 0.35f);
    DeterministicRng rng(seed);
    constexpr int kSize = 512;
    std::vector<std::uint8_t> pixels(kSize * kSize * 4, 255);

    // All octaves wrap at four world meters, including the fracture mask.
    std::vector<float> noise(kSize * kSize);
    for (auto& sample : noise)
        sample = rng.Range(-1, 1);
    auto field = [&](int x, int y, int period) {
        const int col = x / period;
        const int row = y / period;
        const int count = kSize / period;
        const float u = static_cast<float>(x % period) / period;
        const float v = static_cast<float>(y % period) / period;
        const auto at = [&](int i, int j) { return noise[(j % count) * kSize + i % count]; };
        const float t = u * u * (3 - 2 * u);
        return std::lerp(std::lerp(at(col, row), at(col + 1, row), t),
                         std::lerp(at(col, row + 1), at(col + 1, row + 1), t), v * v * (3 - 2 * v));
    };
    for (int y = 0; y < kSize; ++y)
    {
        for (int x = 0; x < kSize; ++x)
        {
            const float grain = noise[y * kSize + x];
            const float grit = field(x, y, 4);
            const float stone = field(x, y, 16);
            const float patch = field(x, y, 64);
            const float fracture = std::abs(patch + 0.16f * stone + 0.036f * grit);
            const float crack = std::max(0.0f, 1.0f - fracture * 32.0f) * wear;
            float shade = grain * 12 + grit * 5 + stone * 3 + patch * (4 + 16 * wear) - crack * 55;
            Mathematics::Vector3 base;
            switch (surface)
            {
            case RoadSurface::Race:
                base = {47, 49, 54};
                shade *= 0.65f;
                break;
            case RoadSurface::Asphalt:
                base = {69, 71, 74};
                break;
            case RoadSurface::Worn:
                base = {97, 96, 93};
                shade += 13 * grit + 9 * stone - crack * 45;
                break;
            case RoadSurface::Concrete:
                base = {163, 161, 152};
                shade *= 0.7f;
                if (x % 256 < 2 || y % 256 < 2)
                    shade -= 57;
                break;
            case RoadSurface::Pavers:
            {
                const int offset = (x + (y / 16 % 2) * 16) % kSize;
                base = {151, 100, 79};
                shade += noise[(y / 16) * kSize + offset / 32] * 21;
                if (offset % 32 < 2 || y % 16 < 2)
                    base = {76, 71, 66};
                break;
            }
            case RoadSurface::Gravel:
                base = {134, 125, 108};
                shade += 36 * grit + 12 * grain + (grit > 0.4f ? 18 : -7);
                break;
            case RoadSurface::Dirt:
                base = {147, 104, 67};
                shade += 13 * stone + 9 * patch + (grain > 0.95f ? 28 : 0);
                break;
            case RoadSurface::Count:
                return false;
            }
            auto* pixel = pixels.data() + (y * kSize + x) * 4;
            for (float channel : {base.x, base.y, base.z})
                *pixel++ = static_cast<std::uint8_t>(std::clamp(channel + shade, 0.0f, 255.0f));
        }
    }
    return Image::WritePngFile(path, pixels, kSize, kSize);
}

bool WriteProceduralPbrMaps(const std::filesystem::path& outputDir,
                            std::string_view baseName,
                            CityPbrPreset preset,
                            std::uint32_t size,
                            std::uint32_t seed,
                            PbrTextureSetPaths& outPaths,
                            std::vector<std::filesystem::path>& outWrittenFiles,
                            bool forceRegenerate)
{
    if (baseName.empty())
        return false;
    const std::uint32_t clampedSize = std::clamp(size, 64u, 1024u);
    std::error_code ec;
    std::filesystem::create_directories(outputDir, ec);

    const std::string stem(baseName);
    outPaths.AlbedoPath = outputDir / (stem + "_albedo.png");
    outPaths.NormalPath = outputDir / (stem + "_normal.png");
    outPaths.RoughnessPath = outputDir / (stem + "_roughness.png");

    const bool needAlbedo = forceRegenerate || !std::filesystem::is_regular_file(outPaths.AlbedoPath, ec);
    const bool needNormal = forceRegenerate || !std::filesystem::is_regular_file(outPaths.NormalPath, ec);
    const bool needRoughness = forceRegenerate || !std::filesystem::is_regular_file(outPaths.RoughnessPath, ec);
    if (!needAlbedo && !needNormal && !needRoughness)
        return true;

    const auto doc = BuildCityPresetGraph(preset, clampedSize, seed);
    ProceduralMaterial::CompiledMaterialGraph compiled;
    std::string error;
    if (!ProceduralMaterial::CompileMaterialGraph(doc, compiled, error))
        return false;

    ProceduralMaterial::BakedMaterialOutputs baked;
    ProceduralMaterial::MaterialEvalOptions opts{};
    opts.SizeOverride = clampedSize;
    if (!ProceduralMaterial::EvaluateMaterialGraph(compiled, baked, opts))
        return false;

    bool ok = true;
    if (needAlbedo)
    {
        if (WriteColorBufferPng(outPaths.AlbedoPath, baked.BaseColor, true))
            outWrittenFiles.push_back(outPaths.AlbedoPath);
        else
            ok = false;
    }
    if (needNormal)
    {
        const bool wrote = !baked.Normal.Empty()
                               ? WriteColorBufferPng(outPaths.NormalPath, baked.Normal, false)
                               : WriteFlatNormalPng(outPaths.NormalPath, clampedSize);
        if (wrote)
            outWrittenFiles.push_back(outPaths.NormalPath);
        else
            ok = false;
    }
    if (needRoughness)
    {
        if (WriteScalarBufferPng(outPaths.RoughnessPath, baked.Roughness, clampedSize, 0.82f))
            outWrittenFiles.push_back(outPaths.RoughnessPath);
        else
            ok = false;
    }
    return ok;
}

bool WriteCityDefaultTextures(const std::filesystem::path& defaultsDir,
                              std::uint32_t size,
                              std::uint32_t seed,
                              CityDefaultTextureSets& outSets,
                              bool forceRegenerate)
{
    outSets = CityDefaultTextureSets{};
    bool ok = true;
    ok &= WriteProceduralPbrMaps(defaultsDir, "default_road", CityPbrPreset::Road, size, seed + 1u,
                                 outSets.Road, outSets.WrittenFiles, forceRegenerate);
    ok &= WriteProceduralPbrMaps(defaultsDir, "default_building", CityPbrPreset::Building, size, seed + 2u,
                                 outSets.Building, outSets.WrittenFiles, forceRegenerate);
    ok &= WriteProceduralPbrMaps(defaultsDir, "default_commercial", CityPbrPreset::Commercial, size, seed + 3u,
                                 outSets.Commercial, outSets.WrittenFiles, forceRegenerate);
    ok &= WriteProceduralPbrMaps(defaultsDir, "default_roof", CityPbrPreset::Roof, size, seed + 4u,
                                 outSets.Roof, outSets.WrittenFiles, forceRegenerate);
    ok &= WriteProceduralPbrMaps(defaultsDir, "default_sidewalk", CityPbrPreset::Sidewalk, size, seed + 5u,
                                 outSets.Sidewalk, outSets.WrittenFiles, forceRegenerate);
    ok &= WriteProceduralPbrMaps(defaultsDir, "default_grass", CityPbrPreset::Grass, size, seed + 6u,
                                 outSets.Grass, outSets.WrittenFiles, forceRegenerate);
    ok &= WriteProceduralPbrMaps(defaultsDir, "default_stone", CityPbrPreset::Stone, size, seed + 7u,
                                 outSets.Stone, outSets.WrittenFiles, forceRegenerate);
    ok &= WriteProceduralPbrMaps(defaultsDir, "default_bark", CityPbrPreset::Bark, size, seed + 8u,
                                 outSets.Bark, outSets.WrittenFiles, forceRegenerate);
    ok &= WriteProceduralPbrMaps(defaultsDir, "default_foliage", CityPbrPreset::Foliage, size, seed + 9u,
                                 outSets.Foliage, outSets.WrittenFiles, forceRegenerate);
    ok &= WriteProceduralPbrMaps(defaultsDir, "default_leaves", CityPbrPreset::Leaves, size, seed + 10u,
                                 outSets.Leaves, outSets.WrittenFiles, forceRegenerate);
    return ok;
}

} // namespace GameEngine::ProcgenCities
