#include "ProceduralMaterial/MaterialGraphPresets.h"

#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>

namespace GameEngine::ProceduralMaterial
{
namespace
{

constexpr std::array<ProceduralMaterialPresetInfo, 5> kPresetInfos{{
    {ProceduralMaterialPreset::BrickWall, "brick_wall", "Brick Wall",
     "Running-bond masonry bricks with mortar crevices and weathered roughness."},
    {ProceduralMaterialPreset::Cobblestone, "cobblestone", "Cobblestone",
     "Organic warped stone pavers with recessed mortar and ambient cavity shading."},
    {ProceduralMaterialPreset::BrushedMetal, "brushed_metal", "Brushed Metal",
     "Anisotropic brushed steel micro-scratches with crisp metallic response."},
    {ProceduralMaterialPreset::WoodPlanks, "wood_planks", "Wood Planks",
     "Staggered oak floor planks with stretched grain noise and seam bevels."},
    {ProceduralMaterialPreset::MossyStone, "mossy_stone", "Mossy Stone",
     "Fractured slate stone blended with damp organic moss patches."},
}};

std::string NormalizeToken(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (char ch : ToLowerAscii(s))
    {
        if (ch == ' ' || ch == '-' || ch == '_')
            continue;
        out.push_back(ch);
    }
    return out;
}

GraphParamValue NumVal(float32 v)
{
    GraphParamValue p;
    p.Kind = GraphParamKind::Number;
    p.NumberValue = v;
    return p;
}

GraphParamValue IntVal(int32 v)
{
    GraphParamValue p;
    p.Kind = GraphParamKind::Int;
    p.IntValue = v;
    return p;
}

GraphParamValue ChoiceVal(std::string v)
{
    GraphParamValue p;
    p.Kind = GraphParamKind::Choice;
    p.ChoiceValue = std::move(v);
    return p;
}

GraphParamValue ColorVal(ColorLinear c)
{
    GraphParamValue p;
    p.Kind = GraphParamKind::Color;
    p.ColorValue = c;
    return p;
}

GraphParamValue StopsVal(std::vector<GradientStop> stops)
{
    GraphParamValue p;
    p.Kind = GraphParamKind::Stops;
    p.StopsValue = std::move(stops);
    return p;
}

GraphNodeDesc& PushNode(MaterialGraphDocument& doc, uint32 id, std::string type, float32 x,
                        float32 y)
{
    GraphNodeDesc node;
    node.Id = id;
    node.Type = std::move(type);
    node.PosX = x;
    node.PosY = y;
    doc.Nodes.push_back(std::move(node));
    return doc.Nodes.back();
}

void PushLink(MaterialGraphDocument& doc, uint32 fromNode, std::string fromPort, uint32 toNode,
              std::string toPort)
{
    doc.Links.push_back(
        GraphLink{fromNode, std::move(fromPort), toNode, std::move(toPort)});
}

MaterialGraphDocument BuildBrickWall(uint32 size, uint32 seed)
{
    MaterialGraphDocument doc;
    doc.Name = "brick_wall";
    doc.Size = size;
    doc.Seed = seed;
    doc.Material.Metallic = 0.0f;
    doc.Material.Roughness = 0.78f;

    auto& bricks = PushNode(doc, 1, "bricks", 0.0f, 0.0f);
    bricks.Params.InsertOrAssign("columns", IntVal(4));
    bricks.Params.InsertOrAssign("rows", IntVal(8));
    bricks.Params.InsertOrAssign("mortar", NumVal(0.055f));
    bricks.Params.InsertOrAssign("offset", NumVal(0.5f));
    bricks.Params.InsertOrAssign("variation", NumVal(0.32f));
    bricks.Params.InsertOrAssign("mortarValue", NumVal(0.08f));

    auto& detail = PushNode(doc, 2, "fbm", 0.0f, 180.0f);
    detail.Params.InsertOrAssign("cells", IntVal(12));
    detail.Params.InsertOrAssign("octaves", IntVal(4));
    detail.Params.InsertOrAssign("gain", NumVal(0.55f));

    auto& heightBlend = PushNode(doc, 3, "blend", 220.0f, 80.0f);
    heightBlend.Params.InsertOrAssign("mode", ChoiceVal("overlay"));
    heightBlend.Params.InsertOrAssign("opacity", NumVal(0.28f));

    auto& albedoRamp = PushNode(doc, 4, "ramp", 460.0f, -40.0f);
    albedoRamp.Params.InsertOrAssign(
        "stops", StopsVal({
                     {0.00f, {0.26f, 0.25f, 0.23f, 1.0f}},
                     {0.22f, {0.36f, 0.14f, 0.10f, 1.0f}},
                     {0.70f, {0.58f, 0.23f, 0.15f, 1.0f}},
                     {1.00f, {0.72f, 0.34f, 0.22f, 1.0f}},
                 }));

    auto& normal = PushNode(doc, 5, "normal_from_height", 460.0f, 120.0f);
    normal.Params.InsertOrAssign("strength", NumVal(4.5f));

    auto& ao = PushNode(doc, 6, "ambient_occlusion", 460.0f, 240.0f);
    ao.Params.InsertOrAssign("radius", NumVal(10.0f));
    ao.Params.InsertOrAssign("strength", NumVal(1.3f));

    auto& roughInvert = PushNode(doc, 7, "invert", 220.0f, 260.0f);
    auto& roughLevels = PushNode(doc, 8, "levels", 460.0f, 360.0f);
    roughLevels.Params.InsertOrAssign("outLow", NumVal(0.58f));
    roughLevels.Params.InsertOrAssign("outHigh", NumVal(0.94f));

    auto& metal = PushNode(doc, 9, "uniform", 460.0f, 460.0f);
    metal.Params.InsertOrAssign("color", ColorVal({0.0f, 0.0f, 0.0f, 1.0f}));

    PushNode(doc, 10, "output", 760.0f, 160.0f);

    PushLink(doc, 1, "value", 3, "a");
    PushLink(doc, 2, "out", 3, "b");
    PushLink(doc, 1, "mask", 3, "mask");
    PushLink(doc, 3, "out", 4, "in");
    PushLink(doc, 3, "out", 5, "height");
    PushLink(doc, 3, "out", 6, "height");
    PushLink(doc, 1, "mask", 7, "in");
    PushLink(doc, 7, "out", 8, "in");

    PushLink(doc, 4, "out", 10, "baseColor");
    PushLink(doc, 5, "normal", 10, "normal");
    PushLink(doc, 9, "out", 10, "metallic");
    PushLink(doc, 8, "out", 10, "roughness");
    PushLink(doc, 6, "out", 10, "occlusion");
    PushLink(doc, 3, "out", 10, "height");
    return doc;
}

MaterialGraphDocument BuildCobblestone(uint32 size, uint32 seed)
{
    MaterialGraphDocument doc;
    doc.Name = "cobblestone";
    doc.Size = size;
    doc.Seed = seed;
    doc.Material.Metallic = 0.0f;
    doc.Material.Roughness = 0.65f;

    auto& edges = PushNode(doc, 1, "voronoi", 0.0f, 0.0f);
    edges.Params.InsertOrAssign("cells", IntVal(7));
    edges.Params.InsertOrAssign("mode", ChoiceVal("edges"));

    auto& fbmWarp = PushNode(doc, 2, "fbm", 0.0f, 160.0f);
    fbmWarp.Params.InsertOrAssign("cells", IntVal(8));
    fbmWarp.Params.InsertOrAssign("octaves", IntVal(4));
    fbmWarp.Params.InsertOrAssign("gain", NumVal(0.55f));

    auto& warp = PushNode(doc, 3, "warp", 200.0f, 60.0f);
    warp.Params.InsertOrAssign("strength", NumVal(0.035f));

    auto& stoneLevels = PushNode(doc, 4, "levels", 380.0f, 60.0f);
    stoneLevels.Params.InsertOrAssign("inLow", NumVal(0.03f));
    stoneLevels.Params.InsertOrAssign("inHigh", NumVal(0.45f));
    stoneLevels.Params.InsertOrAssign("gamma", NumVal(0.65f));

    auto& heightBlend = PushNode(doc, 5, "blend", 560.0f, 60.0f);
    heightBlend.Params.InsertOrAssign("mode", ChoiceVal("overlay"));
    heightBlend.Params.InsertOrAssign("opacity", NumVal(0.30f));

    auto& albedo = PushNode(doc, 6, "ramp", 760.0f, -60.0f);
    albedo.Params.InsertOrAssign(
        "stops", StopsVal({
                     {0.00f, {0.10f, 0.10f, 0.09f, 1.0f}},
                     {0.25f, {0.26f, 0.27f, 0.29f, 1.0f}},
                     {0.68f, {0.42f, 0.43f, 0.45f, 1.0f}},
                     {1.00f, {0.56f, 0.55f, 0.53f, 1.0f}},
                 }));

    auto& normal = PushNode(doc, 7, "normal_from_height", 760.0f, 100.0f);
    normal.Params.InsertOrAssign("strength", NumVal(5.0f));

    auto& ao = PushNode(doc, 8, "ambient_occlusion", 760.0f, 220.0f);
    ao.Params.InsertOrAssign("radius", NumVal(12.0f));
    ao.Params.InsertOrAssign("strength", NumVal(1.5f));

    auto& roughLevels = PushNode(doc, 9, "levels", 760.0f, 340.0f);
    roughLevels.Params.InsertOrAssign("outLow", NumVal(0.45f));
    roughLevels.Params.InsertOrAssign("outHigh", NumVal(0.88f));

    auto& metal = PushNode(doc, 10, "uniform", 760.0f, 440.0f);
    metal.Params.InsertOrAssign("color", ColorVal({0.0f, 0.0f, 0.0f, 1.0f}));

    PushNode(doc, 11, "output", 1020.0f, 160.0f);

    PushLink(doc, 1, "out", 3, "in");
    PushLink(doc, 2, "out", 3, "map");
    PushLink(doc, 3, "out", 4, "in");
    PushLink(doc, 4, "out", 5, "a");
    PushLink(doc, 2, "out", 5, "b");
    PushLink(doc, 5, "out", 6, "in");
    PushLink(doc, 5, "out", 7, "height");
    PushLink(doc, 5, "out", 8, "height");
    PushLink(doc, 2, "out", 9, "in");

    PushLink(doc, 6, "out", 11, "baseColor");
    PushLink(doc, 7, "normal", 11, "normal");
    PushLink(doc, 10, "out", 11, "metallic");
    PushLink(doc, 9, "out", 11, "roughness");
    PushLink(doc, 8, "out", 11, "occlusion");
    PushLink(doc, 5, "out", 11, "height");
    return doc;
}

MaterialGraphDocument BuildBrushedMetal(uint32 size, uint32 seed)
{
    MaterialGraphDocument doc;
    doc.Name = "brushed_metal";
    doc.Size = size;
    doc.Seed = seed;
    doc.Material.Metallic = 0.95f;
    doc.Material.Roughness = 0.28f;

    auto& baseNoise = PushNode(doc, 1, "fbm", 0.0f, 0.0f);
    baseNoise.Params.InsertOrAssign("cells", IntVal(16));
    baseNoise.Params.InsertOrAssign("octaves", IntVal(4));
    baseNoise.Params.InsertOrAssign("gain", NumVal(0.6f));

    auto& streak = PushNode(doc, 2, "transform", 200.0f, 0.0f);
    streak.Params.InsertOrAssign("scaleX", NumVal(1.0f));
    streak.Params.InsertOrAssign("scaleY", NumVal(14.0f));

    auto& streakGray = PushNode(doc, 3, "grayscale", 380.0f, 0.0f);

    auto& heightLevels = PushNode(doc, 4, "levels", 540.0f, 0.0f);
    heightLevels.Params.InsertOrAssign("inLow", NumVal(0.25f));
    heightLevels.Params.InsertOrAssign("inHigh", NumVal(0.75f));

    auto& albedo = PushNode(doc, 5, "ramp", 720.0f, -80.0f);
    albedo.Params.InsertOrAssign(
        "stops", StopsVal({
                     {0.00f, {0.48f, 0.50f, 0.54f, 1.0f}},
                     {0.50f, {0.66f, 0.68f, 0.72f, 1.0f}},
                     {1.00f, {0.78f, 0.80f, 0.84f, 1.0f}},
                 }));

    auto& normal = PushNode(doc, 6, "normal_from_height", 720.0f, 80.0f);
    normal.Params.InsertOrAssign("strength", NumVal(1.5f));

    auto& ao = PushNode(doc, 7, "ambient_occlusion", 720.0f, 200.0f);
    ao.Params.InsertOrAssign("radius", NumVal(6.0f));
    ao.Params.InsertOrAssign("strength", NumVal(0.6f));

    auto& rough = PushNode(doc, 8, "levels", 720.0f, 320.0f);
    rough.Params.InsertOrAssign("outLow", NumVal(0.20f));
    rough.Params.InsertOrAssign("outHigh", NumVal(0.38f));

    auto& metal = PushNode(doc, 9, "uniform", 720.0f, 440.0f);
    metal.Params.InsertOrAssign("color", ColorVal({0.95f, 0.95f, 0.95f, 1.0f}));

    PushNode(doc, 10, "output", 980.0f, 160.0f);

    PushLink(doc, 1, "out", 2, "in");
    PushLink(doc, 2, "out", 3, "in");
    PushLink(doc, 3, "out", 4, "in");
    PushLink(doc, 4, "out", 5, "in");
    PushLink(doc, 4, "out", 6, "height");
    PushLink(doc, 4, "out", 7, "height");
    PushLink(doc, 4, "out", 8, "in");

    PushLink(doc, 5, "out", 10, "baseColor");
    PushLink(doc, 6, "normal", 10, "normal");
    PushLink(doc, 9, "out", 10, "metallic");
    PushLink(doc, 8, "out", 10, "roughness");
    PushLink(doc, 7, "out", 10, "occlusion");
    PushLink(doc, 4, "out", 10, "height");
    return doc;
}

MaterialGraphDocument BuildWoodPlanks(uint32 size, uint32 seed)
{
    MaterialGraphDocument doc;
    doc.Name = "wood_planks";
    doc.Size = size;
    doc.Seed = seed;
    doc.Material.Metallic = 0.0f;
    doc.Material.Roughness = 0.56f;

    auto& planks = PushNode(doc, 1, "bricks", 0.0f, 0.0f);
    planks.Params.InsertOrAssign("columns", IntVal(2));
    planks.Params.InsertOrAssign("rows", IntVal(8));
    planks.Params.InsertOrAssign("mortar", NumVal(0.025f));
    planks.Params.InsertOrAssign("offset", NumVal(0.35f));
    planks.Params.InsertOrAssign("variation", NumVal(0.28f));
    planks.Params.InsertOrAssign("mortarValue", NumVal(0.05f));

    auto& grainNoise = PushNode(doc, 2, "fbm", 0.0f, 180.0f);
    grainNoise.Params.InsertOrAssign("cells", IntVal(6));
    grainNoise.Params.InsertOrAssign("octaves", IntVal(5));
    grainNoise.Params.InsertOrAssign("gain", NumVal(0.55f));

    auto& grainStretch = PushNode(doc, 3, "transform", 180.0f, 180.0f);
    grainStretch.Params.InsertOrAssign("scaleX", NumVal(1.0f));
    grainStretch.Params.InsertOrAssign("scaleY", NumVal(12.0f));

    auto& grainGray = PushNode(doc, 4, "grayscale", 340.0f, 180.0f);

    auto& combined = PushNode(doc, 5, "blend", 500.0f, 80.0f);
    combined.Params.InsertOrAssign("mode", ChoiceVal("overlay"));
    combined.Params.InsertOrAssign("opacity", NumVal(0.45f));

    auto& albedo = PushNode(doc, 6, "ramp", 700.0f, -60.0f);
    albedo.Params.InsertOrAssign(
        "stops", StopsVal({
                     {0.00f, {0.09f, 0.06f, 0.04f, 1.0f}},
                     {0.25f, {0.28f, 0.16f, 0.09f, 1.0f}},
                     {0.68f, {0.48f, 0.29f, 0.16f, 1.0f}},
                     {1.00f, {0.62f, 0.40f, 0.23f, 1.0f}},
                 }));

    auto& normal = PushNode(doc, 7, "normal_from_height", 700.0f, 100.0f);
    normal.Params.InsertOrAssign("strength", NumVal(3.0f));

    auto& ao = PushNode(doc, 8, "ambient_occlusion", 700.0f, 220.0f);
    ao.Params.InsertOrAssign("radius", NumVal(8.0f));
    ao.Params.InsertOrAssign("strength", NumVal(1.1f));

    auto& rough = PushNode(doc, 9, "levels", 700.0f, 340.0f);
    rough.Params.InsertOrAssign("outLow", NumVal(0.42f));
    rough.Params.InsertOrAssign("outHigh", NumVal(0.76f));

    auto& metal = PushNode(doc, 10, "uniform", 700.0f, 440.0f);
    metal.Params.InsertOrAssign("color", ColorVal({0.0f, 0.0f, 0.0f, 1.0f}));

    PushNode(doc, 11, "output", 960.0f, 160.0f);

    PushLink(doc, 2, "out", 3, "in");
    PushLink(doc, 3, "out", 4, "in");
    PushLink(doc, 1, "value", 5, "a");
    PushLink(doc, 4, "out", 5, "b");
    PushLink(doc, 1, "mask", 5, "mask");
    PushLink(doc, 5, "out", 6, "in");
    PushLink(doc, 5, "out", 7, "height");
    PushLink(doc, 5, "out", 8, "height");
    PushLink(doc, 4, "out", 9, "in");

    PushLink(doc, 6, "out", 11, "baseColor");
    PushLink(doc, 7, "normal", 11, "normal");
    PushLink(doc, 10, "out", 11, "metallic");
    PushLink(doc, 9, "out", 11, "roughness");
    PushLink(doc, 8, "out", 11, "occlusion");
    PushLink(doc, 5, "out", 11, "height");
    return doc;
}

MaterialGraphDocument BuildMossyStone(uint32 size, uint32 seed)
{
    MaterialGraphDocument doc;
    doc.Name = "mossy_stone";
    doc.Size = size;
    doc.Seed = seed;
    doc.Material.Metallic = 0.0f;
    doc.Material.Roughness = 0.72f;

    auto& rock = PushNode(doc, 1, "voronoi", 0.0f, 0.0f);
    rock.Params.InsertOrAssign("cells", IntVal(5));
    rock.Params.InsertOrAssign("mode", ChoiceVal("f1"));

    auto& lichen = PushNode(doc, 2, "fbm", 0.0f, 160.0f);
    lichen.Params.InsertOrAssign("cells", IntVal(5));
    lichen.Params.InsertOrAssign("octaves", IntVal(5));
    lichen.Params.InsertOrAssign("gain", NumVal(0.58f));

    auto& rockBlend = PushNode(doc, 3, "blend", 200.0f, 40.0f);
    rockBlend.Params.InsertOrAssign("mode", ChoiceVal("overlay"));
    rockBlend.Params.InsertOrAssign("opacity", NumVal(0.55f));

    auto& mossMask = PushNode(doc, 4, "levels", 200.0f, 200.0f);
    mossMask.Params.InsertOrAssign("inLow", NumVal(0.46f));
    mossMask.Params.InsertOrAssign("inHigh", NumVal(0.68f));

    auto& stoneRamp = PushNode(doc, 5, "ramp", 420.0f, -40.0f);
    stoneRamp.Params.InsertOrAssign(
        "stops", StopsVal({
                     {0.00f, {0.16f, 0.17f, 0.19f, 1.0f}},
                     {0.50f, {0.31f, 0.33f, 0.35f, 1.0f}},
                     {1.00f, {0.46f, 0.47f, 0.48f, 1.0f}},
                 }));

    auto& mossRamp = PushNode(doc, 6, "ramp", 420.0f, 120.0f);
    mossRamp.Params.InsertOrAssign(
        "stops", StopsVal({
                     {0.00f, {0.09f, 0.17f, 0.05f, 1.0f}},
                     {0.60f, {0.19f, 0.33f, 0.08f, 1.0f}},
                     {1.00f, {0.31f, 0.45f, 0.14f, 1.0f}},
                 }));

    auto& albedoMix = PushNode(doc, 7, "mix", 640.0f, 40.0f);
    auto& normal = PushNode(doc, 8, "normal_from_height", 640.0f, 180.0f);
    normal.Params.InsertOrAssign("strength", NumVal(4.2f));

    auto& ao = PushNode(doc, 9, "ambient_occlusion", 640.0f, 300.0f);
    ao.Params.InsertOrAssign("radius", NumVal(10.0f));
    ao.Params.InsertOrAssign("strength", NumVal(1.35f));

    auto& rough = PushNode(doc, 10, "levels", 640.0f, 420.0f);
    rough.Params.InsertOrAssign("outLow", NumVal(0.54f));
    rough.Params.InsertOrAssign("outHigh", NumVal(0.95f));

    auto& metal = PushNode(doc, 11, "uniform", 640.0f, 520.0f);
    metal.Params.InsertOrAssign("color", ColorVal({0.0f, 0.0f, 0.0f, 1.0f}));

    PushNode(doc, 12, "output", 900.0f, 200.0f);

    PushLink(doc, 1, "out", 3, "a");
    PushLink(doc, 2, "out", 3, "b");
    PushLink(doc, 2, "out", 4, "in");
    PushLink(doc, 3, "out", 5, "in");
    PushLink(doc, 2, "out", 6, "in");
    PushLink(doc, 5, "out", 7, "a");
    PushLink(doc, 6, "out", 7, "b");
    PushLink(doc, 4, "out", 7, "t");
    PushLink(doc, 3, "out", 8, "height");
    PushLink(doc, 3, "out", 9, "height");
    PushLink(doc, 4, "out", 10, "in");

    PushLink(doc, 7, "out", 12, "baseColor");
    PushLink(doc, 8, "normal", 12, "normal");
    PushLink(doc, 11, "out", 12, "metallic");
    PushLink(doc, 10, "out", 12, "roughness");
    PushLink(doc, 9, "out", 12, "occlusion");
    PushLink(doc, 3, "out", 12, "height");
    return doc;
}

nlohmann::json SerializeParamValue(const GraphParamValue& val)
{
    switch (val.Kind)
    {
    case GraphParamKind::Number: return val.NumberValue;
    case GraphParamKind::Int: return val.IntValue;
    case GraphParamKind::Bool: return val.BoolValue;
    case GraphParamKind::Choice: return val.ChoiceValue;
    case GraphParamKind::Text: return val.TextValue;
    case GraphParamKind::Color:
        return nlohmann::json::array({val.ColorValue.r, val.ColorValue.g, val.ColorValue.b,
                                      val.ColorValue.a});
    case GraphParamKind::Stops:
    {
        nlohmann::json stops = nlohmann::json::array();
        for (const GradientStop& s : val.StopsValue)
        {
            stops.push_back(nlohmann::json{
                {"pos", s.Position},
                {"color", {s.Color.r, s.Color.g, s.Color.b, s.Color.a}},
            });
        }
        return stops;
    }
    }
    return nullptr;
}

} // namespace

std::span<const ProceduralMaterialPresetInfo> ListProceduralMaterialPresets()
{
    return kPresetInfos;
}

bool TryParseProceduralMaterialPreset(std::string_view keyOrName,
                                      ProceduralMaterialPreset& outPreset)
{
    const std::string target = NormalizeToken(keyOrName);
    if (target.empty())
        return false;
    for (const ProceduralMaterialPresetInfo& info : kPresetInfos)
    {
        if (NormalizeToken(info.Key) == target || NormalizeToken(info.DisplayName) == target)
        {
            outPreset = info.Preset;
            return true;
        }
    }
    return false;
}

MaterialGraphDocument BuildProceduralMaterialPreset(ProceduralMaterialPreset preset, uint32 size,
                                                    uint32 seed)
{
    const uint32 clampedSize = std::clamp(size, 8u, 4096u);
    switch (preset)
    {
    case ProceduralMaterialPreset::BrickWall: return BuildBrickWall(clampedSize, seed);
    case ProceduralMaterialPreset::Cobblestone: return BuildCobblestone(clampedSize, seed);
    case ProceduralMaterialPreset::BrushedMetal: return BuildBrushedMetal(clampedSize, seed);
    case ProceduralMaterialPreset::WoodPlanks: return BuildWoodPlanks(clampedSize, seed);
    case ProceduralMaterialPreset::MossyStone: return BuildMossyStone(clampedSize, seed);
    }
    return BuildBrickWall(clampedSize, seed);
}

std::string SerializeMaterialGraphJson(const MaterialGraphDocument& doc)
{
    nlohmann::json root;
    root["format"] = doc.FormatVersion;
    root["name"] = doc.Name;
    root["size"] = doc.Size;
    root["seed"] = doc.Seed;
    root["material"] = nlohmann::json{
        {"baseColor", {doc.Material.BaseColor.r, doc.Material.BaseColor.g,
                       doc.Material.BaseColor.b, doc.Material.BaseColor.a}},
        {"metallic", doc.Material.Metallic},
        {"roughness", doc.Material.Roughness},
        {"emissive",
         {doc.Material.Emissive.x, doc.Material.Emissive.y, doc.Material.Emissive.z}},
        {"emissiveStrength", doc.Material.EmissiveStrength},
        {"normalScale", doc.Material.NormalScale},
        {"occlusionStrength", doc.Material.OcclusionStrength},
        {"alpha", doc.Material.Alpha},
        {"alphaCutoff", doc.Material.AlphaCutoff},
        {"doubleSided", doc.Material.DoubleSided},
        {"size", {doc.Material.WorldSizeMeters.x, doc.Material.WorldSizeMeters.y}},
        {"parallax", doc.Material.Parallax},
    };

    nlohmann::json nodesJson = nlohmann::json::array();
    for (const GraphNodeDesc& node : doc.Nodes)
    {
        nlohmann::json jnode{
            {"id", node.Id},
            {"type", node.Type},
            {"at", {node.PosX, node.PosY}},
        };
        if (!node.Params.Empty())
        {
            nlohmann::json params = nlohmann::json::object();
            for (const auto& [pname, pval] : node.Params)
                params[pname] = SerializeParamValue(pval);
            jnode["params"] = std::move(params);
        }
        nodesJson.push_back(std::move(jnode));
    }
    root["nodes"] = std::move(nodesJson);

    nlohmann::json linksJson = nlohmann::json::array();
    for (const GraphLink& link : doc.Links)
    {
        linksJson.push_back(nlohmann::json{
            {"from", link.FromNode},
            {"out", link.FromPort},
            {"to", link.ToNode},
            {"in", link.ToPort},
        });
    }
    root["links"] = std::move(linksJson);
    return root.dump(2);
}

} // namespace GameEngine::ProceduralMaterial
