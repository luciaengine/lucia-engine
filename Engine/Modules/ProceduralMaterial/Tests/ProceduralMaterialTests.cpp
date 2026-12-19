#include "Image/Decode.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "ProceduralMaterial/MaterialGraphCompiler.h"
#include "ProceduralMaterial/MaterialGraphEvaluator.h"
#include "ProceduralMaterial/MaterialGraphExporter.h"
#include "ProceduralMaterial/MaterialGraphPresets.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::ProceduralMaterial;

TEST(ProceduralMaterialCompilerTest, RejectsCyclesUnknownNodesAndOutOfRangeParams)
{
    CompiledMaterialGraph compiled;
    std::string err;

    EXPECT_EQ(29u, GetMaterialNodeLibrary().size());

    // Cycle: invert(1) -> invert(2) -> invert(1) -> output(3)
    const char* cycleJson = R"({
      "format": 1, "size": 32,
      "nodes": [
        {"id": 1, "type": "invert"},
        {"id": 2, "type": "invert"},
        {"id": 3, "type": "output"}
      ],
      "links": [
        {"from": 1, "out": "out", "to": 2, "in": "in"},
        {"from": 2, "out": "out", "to": 1, "in": "in"},
        {"from": 2, "out": "out", "to": 3, "in": "baseColor"}
      ]
    })";
    EXPECT_FALSE(CompileMaterialGraphJson(cycleJson, compiled, err));
    EXPECT_FALSE(err.empty());

    // Unknown node type
    const char* unknownNodeJson = R"({
      "format": 1, "size": 32,
      "nodes": [{"id": 1, "type": "nonexistent_node"}, {"id": 2, "type": "output"}]
    })";
    EXPECT_FALSE(CompileMaterialGraphJson(unknownNodeJson, compiled, err));

    // Out-of-range param
    const char* badParamJson = R"({
      "format": 1, "size": 32,
      "nodes": [
        {"id": 1, "type": "perlin", "params": {"cells": 9999}},
        {"id": 2, "type": "output"}
      ],
      "links": [{"from": 1, "out": "out", "to": 2, "in": "height"}]
    })";
    EXPECT_FALSE(CompileMaterialGraphJson(badParamJson, compiled, err));
}

TEST(ProceduralMaterialEvaluatorTest, All28NodesEvaluateFiniteAndSerialEqualsParallel)
{
    // Build a comprehensive DAG touching every single one of the 28 node types.
    const char* graphJson = R"({
      "format": 1,
      "name": "all_nodes",
      "size": 64,
      "seed": 4242,
      "nodes": [
        {"id": 1,  "type": "uniform", "params": {"color": [0.8, 0.2, 0.1, 1.0]}},
        {"id": 2,  "type": "perlin", "params": {"cells": 4}},
        {"id": 3,  "type": "fbm", "params": {"cells": 4, "octaves": 3, "gain": 0.5}},
        {"id": 4,  "type": "voronoi", "params": {"cells": 6, "mode": "f1"}},
        {"id": 5,  "type": "white"},
        {"id": 6,  "type": "gradient", "params": {"angle": 30.0, "repeats": 2, "wave": "sine"}},
        {"id": 7,  "type": "radial", "params": {"x": 0.5, "y": 0.5, "radius": 0.4}},
        {"id": 8,  "type": "bricks", "params": {"columns": 4, "rows": 4, "mortar": 0.05}},
        {"id": 9,  "type": "checker", "params": {"columns": 4, "rows": 4, "softness": 0.05}},
        {"id": 10, "type": "circle", "params": {"x": 0.5, "y": 0.5, "radius": 0.35}},
        {"id": 11, "type": "polygon", "params": {"sides": 6, "radius": 0.3}},
        {"id": 12, "type": "levels", "params": {"inLow": 0.1, "inHigh": 0.9, "gamma": 1.2}},
        {"id": 13, "type": "invert"},
        {"id": 14, "type": "blur", "params": {"radius": 16.0}},
        {"id": 15, "type": "warp", "params": {"strength": 0.04}},
        {"id": 16, "type": "transform", "params": {"offsetX": 0.1, "scaleX": 2.0, "rotate": 15.0}},
        {"id": 17, "type": "normal_from_height", "params": {"strength": 3.0}},
        {"id": 18, "type": "ambient_occlusion", "params": {"radius": 12.0, "strength": 1.5}},
        {"id": 19, "type": "ramp", "params": {"stops": [{"pos": 0.0, "color": [0.1, 0.1, 0.1, 1.0]}, {"pos": 1.0, "color": [0.9, 0.7, 0.4, 1.0]}]}},
        {"id": 20, "type": "hsv", "params": {"hue": 0.1, "saturation": 1.1, "brightness": 0.9}},
        {"id": 21, "type": "grayscale"},
        {"id": 22, "type": "split"},
        {"id": 23, "type": "combine"},
        {"id": 24, "type": "blend", "params": {"mode": "overlay", "opacity": 0.6}},
        {"id": 25, "type": "math", "params": {"op": "multiply"}},
        {"id": 26, "type": "clamp", "params": {"min": 0.0, "max": 1.0}},
        {"id": 27, "type": "mix", "params": {"factor": 0.5}},
        {"id": 28, "type": "output"}
      ],
      "links": [
        {"from": 3,  "out": "out", "to": 12, "in": "in"},
        {"from": 12, "out": "out", "to": 13, "in": "in"},
        {"from": 8,  "out": "value", "to": 14, "in": "in"},
        {"from": 14, "out": "out", "to": 15, "in": "in"},
        {"from": 2,  "out": "out", "to": 15, "in": "map"},
        {"from": 15, "out": "out", "to": 16, "in": "in"},
        {"from": 16, "out": "out", "to": 17, "in": "height"},
        {"from": 16, "out": "out", "to": 18, "in": "height"},
        {"from": 4,  "out": "out", "to": 19, "in": "in"},
        {"from": 19, "out": "out", "to": 20, "in": "in"},
        {"from": 20, "out": "out", "to": 21, "in": "in"},
        {"from": 1,  "out": "out", "to": 22, "in": "in"},
        {"from": 22, "out": "r",   "to": 23, "in": "r"},
        {"from": 5,  "out": "out", "to": 23, "in": "g"},
        {"from": 6,  "out": "out", "to": 23, "in": "b"},
        {"from": 7,  "out": "out", "to": 23, "in": "a"},
        {"from": 20, "out": "out", "to": 24, "in": "a"},
        {"from": 23, "out": "out", "to": 24, "in": "b"},
        {"from": 8,  "out": "mask", "to": 24, "in": "mask"},
        {"from": 9,  "out": "out", "to": 25, "in": "a"},
        {"from": 10, "out": "out", "to": 25, "in": "b"},
        {"from": 25, "out": "out", "to": 26, "in": "in"},
        {"from": 24, "out": "out", "to": 27, "in": "a"},
        {"from": 11, "out": "out", "to": 27, "in": "b"},
        {"from": 21, "out": "out", "to": 27, "in": "t"},
        {"from": 27, "out": "out", "to": 28, "in": "baseColor"},
        {"from": 17, "out": "normal", "to": 28, "in": "normal"},
        {"from": 13, "out": "out", "to": 28, "in": "metallic"},
        {"from": 26, "out": "out", "to": 28, "in": "roughness"},
        {"from": 18, "out": "out", "to": 28, "in": "occlusion"},
        {"from": 16, "out": "out", "to": 28, "in": "height"},
        {"from": 1,  "out": "out", "to": 28, "in": "emissive"}
      ]
    })";

    CompiledMaterialGraph compiled;
    std::string err;
    ASSERT_TRUE(CompileMaterialGraphJson(graphJson, compiled, err)) << err;

    BakedMaterialOutputs serialOut;
    ASSERT_TRUE(EvaluateMaterialGraph(compiled, serialOut, MaterialEvalOptions{nullptr, 0u}));

    JobSystem::WorkStealingThreadPool pool(4);
    BakedMaterialOutputs parallelOut;
    ASSERT_TRUE(EvaluateMaterialGraph(compiled, parallelOut, MaterialEvalOptions{&pool, 0u}));

    EXPECT_EQ(serialOut.BaseColor.Data, parallelOut.BaseColor.Data);
    EXPECT_EQ(serialOut.Normal.Data, parallelOut.Normal.Data);
    EXPECT_EQ(serialOut.Metallic.Data, parallelOut.Metallic.Data);
    EXPECT_EQ(serialOut.Roughness.Data, parallelOut.Roughness.Data);
    EXPECT_EQ(serialOut.Occlusion.Data, parallelOut.Occlusion.Data);
    EXPECT_EQ(serialOut.Height.Data, parallelOut.Height.Data);
    EXPECT_EQ(serialOut.Emissive.Data, parallelOut.Emissive.Data);

    // Every normal pixel is finite and unit length in tangent space.
    for (uint32 y = 0; y < parallelOut.Size; ++y)
    {
        for (uint32 x = 0; x < parallelOut.Size; ++x)
        {
            const ColorLinear n = parallelOut.Normal.ColorAt(x, y);
            const float32 nx = n.r * 2.0f - 1.0f;
            const float32 ny = n.g * 2.0f - 1.0f;
            const float32 nz = n.b * 2.0f - 1.0f;
            const float32 len = std::sqrt(nx * nx + ny * ny + nz * nz);
            ASSERT_NEAR(1.0f, len, 1.0e-3f);
            ASSERT_GT(nz, 0.0f);
        }
    }
}

TEST(ProceduralMaterialEvaluatorTest, SeamlessWrapAndAmbientOcclusionCavityDarkening)
{
    const char* wrapJson = R"({
      "format": 1, "size": 64, "seed": 7,
      "nodes": [
        {"id": 1, "type": "perlin", "params": {"cells": 4}},
        {"id": 2, "type": "ambient_occlusion", "params": {"radius": 16.0, "strength": 2.0}},
        {"id": 3, "type": "output"}
      ],
      "links": [
        {"from": 1, "out": "out", "to": 3, "in": "height"},
        {"from": 2, "out": "out", "to": 3, "in": "occlusion"},
        {"from": 1, "out": "out", "to": 2, "in": "height"}
      ]
    })";
    CompiledMaterialGraph compiled;
    std::string err;
    ASSERT_TRUE(CompileMaterialGraphJson(wrapJson, compiled, err)) << err;
    BakedMaterialOutputs maps;
    ASSERT_TRUE(EvaluateMaterialGraph(compiled, maps));

    // Left/right and top/bottom seams wrap smoothly (small delta across boundary).
    float32 maxSeamDelta = 0.0f;
    for (uint32 i = 0; i < maps.Size; ++i)
    {
        maxSeamDelta = std::max(maxSeamDelta,
                                std::fabs(maps.Height.ValueAt(0u, i) - maps.Height.ValueAt(maps.Size - 1u, i)));
        maxSeamDelta = std::max(maxSeamDelta,
                                std::fabs(maps.Height.ValueAt(i, 0u) - maps.Height.ValueAt(i, maps.Size - 1u)));
    }
    EXPECT_LT(maxSeamDelta, 0.25f);

    // Deepest height pixel should have lower AO than highest ridge pixel.
    float32 minH = 2.0f, maxH = -1.0f;
    uint32 minX = 0, minY = 0, maxX = 0, maxY = 0;
    for (uint32 y = 0; y < maps.Size; ++y)
    {
        for (uint32 x = 0; x < maps.Size; ++x)
        {
            const float32 h = maps.Height.ValueAt(x, y);
            if (h < minH) { minH = h; minX = x; minY = y; }
            if (h > maxH) { maxH = h; maxX = x; maxY = y; }
        }
    }
    EXPECT_LT(maps.Occlusion.ValueAt(minX, minY), maps.Occlusion.ValueAt(maxX, maxY));
}

TEST(ProceduralMaterialExporterTest, ExportsValidPngsAndMaterialJson)
{
    const char* json = R"({
      "format": 1, "name": "brick_wall", "size": 32, "seed": 99,
      "nodes": [
        {"id": 1, "type": "bricks", "params": {"columns": 4, "rows": 4}},
        {"id": 2, "type": "ramp"},
        {"id": 3, "type": "normal_from_height"},
        {"id": 4, "type": "output"}
      ],
      "links": [
        {"from": 1, "out": "value", "to": 2, "in": "in"},
        {"from": 1, "out": "value", "to": 3, "in": "height"},
        {"from": 2, "out": "out", "to": 4, "in": "baseColor"},
        {"from": 3, "out": "normal", "to": 4, "in": "normal"},
        {"from": 1, "out": "mask", "to": 4, "in": "roughness"}
      ]
    })";

    CompiledMaterialGraph compiled;
    std::string err;
    ASSERT_TRUE(CompileMaterialGraphJson(json, compiled, err)) << err;

    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "lucia_procmat_export_test";
    std::filesystem::remove_all(dir);

    ExportedMaterialFiles exported;
    ASSERT_TRUE(ExportMaterialGraph(compiled, dir, "brick", exported, err)) << err;
    EXPECT_TRUE(std::filesystem::exists(exported.MaterialJsonPath));
    EXPECT_EQ(3u, exported.WrittenTextures.size());

    for (const auto& tex : exported.WrittenTextures)
    {
        std::ifstream f(tex, std::ios::binary);
        ASSERT_TRUE(static_cast<bool>(f));
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                         std::istreambuf_iterator<char>());
        const Image::Image8 decoded =
            Image::Decode8(bytes, tex.filename().string(), Image::DecodeChannels::Rgba);
        EXPECT_TRUE(decoded.Valid);
        EXPECT_EQ(32u, decoded.Width);
        EXPECT_EQ(32u, decoded.Height);
    }

    std::filesystem::remove_all(dir);
}

TEST(ProceduralMaterialExporterTest, BakeMaterialGraphFileRoundTripAndMissingFileError)
{
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "lucia_procmat_bake_file_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    ExportedMaterialFiles exported;
    std::string err;
    EXPECT_FALSE(BakeMaterialGraphFile(dir / "does_not_exist.fmat.json", dir, exported, err));
    EXPECT_FALSE(err.empty());

    const std::filesystem::path graphPath = dir / "cobble.fmat.json";
    {
        std::ofstream out(graphPath, std::ios::binary);
        out << R"({
          "format": 1, "name": "cobble", "size": 32, "seed": 5,
          "nodes": [
            {"id": 1, "type": "bricks", "params": {"columns": 3, "rows": 3}},
            {"id": 2, "type": "normal_from_height"},
            {"id": 3, "type": "output"}
          ],
          "links": [
            {"from": 1, "out": "value", "to": 3, "in": "baseColor"},
            {"from": 1, "out": "value", "to": 2, "in": "height"},
            {"from": 2, "out": "normal", "to": 3, "in": "normal"},
            {"from": 1, "out": "mask", "to": 3, "in": "roughness"}
          ]
        })";
    }

    const std::filesystem::path outDir = dir / "out";
    ASSERT_TRUE(BakeMaterialGraphFile(graphPath, outDir, exported, err)) << err;
    EXPECT_EQ("cobble.mat", exported.MaterialJsonPath.filename().string());
    EXPECT_TRUE(std::filesystem::exists(exported.MaterialJsonPath));
    EXPECT_EQ(3u, exported.WrittenTextures.size());

    std::filesystem::remove_all(dir);
}

TEST(ProceduralMaterialPresetsTest, BuiltInPresetsCompileRoundTripAndPackVirtualPlanes)
{
    const auto presets = ListProceduralMaterialPresets();
    ASSERT_GE(presets.size(), 5u);

    for (const ProceduralMaterialPresetInfo& info : presets)
    {
        ProceduralMaterialPreset byKey{};
        EXPECT_TRUE(TryParseProceduralMaterialPreset(info.Key, byKey));
        EXPECT_EQ(info.Preset, byKey);

        ProceduralMaterialPreset byName{};
        EXPECT_TRUE(TryParseProceduralMaterialPreset(info.DisplayName, byName));
        EXPECT_EQ(info.Preset, byName);

        const MaterialGraphDocument doc = BuildProceduralMaterialPreset(info.Preset, 64u, 42u);
        const std::string jsonText = SerializeMaterialGraphJson(doc);
        ASSERT_FALSE(jsonText.empty());

        CompiledMaterialGraph compiled;
        std::string err;
        ASSERT_TRUE(CompileMaterialGraphJson(jsonText, compiled, err))
            << "Failed compiling preset '" << info.Key << "': " << err;
        EXPECT_EQ(64u, compiled.Size);

        BakedMaterialOutputs bakedA;
        ASSERT_TRUE(EvaluateMaterialGraph(compiled, bakedA));
        BakedMaterialOutputs bakedB;
        ASSERT_TRUE(EvaluateMaterialGraph(compiled, bakedB));
        EXPECT_EQ(bakedA.BaseColor.Data, bakedB.BaseColor.Data);
        EXPECT_EQ(bakedA.Normal.Data, bakedB.Normal.Data);

        PackedVirtualMaterialPlanes planesA{};
        ASSERT_TRUE(PackBakedMaterialToVirtualPlanes(bakedA, compiled.Material, planesA, err))
            << err;
        EXPECT_EQ(64u, planesA.Width);
        EXPECT_EQ(64u, planesA.Height);
        constexpr size_t kExpectedBytes = 64u * 64u * 4u;
        EXPECT_EQ(kExpectedBytes, planesA.AlbedoSrgbRgba8.size());
        EXPECT_EQ(kExpectedBytes, planesA.NormalLinearRgba8.size());
        EXPECT_EQ(kExpectedBytes, planesA.OrmLinearRgba8.size());

        // Verify non-trivial RGB variation across the generated surface.
        bool hasAlbedoVariation = false;
        for (size_t i = 4u; i < kExpectedBytes; i += 4u)
        {
            if (planesA.AlbedoSrgbRgba8[i] != planesA.AlbedoSrgbRgba8[0] ||
                planesA.AlbedoSrgbRgba8[i + 1u] != planesA.AlbedoSrgbRgba8[1] ||
                planesA.AlbedoSrgbRgba8[i + 2u] != planesA.AlbedoSrgbRgba8[2])
            {
                hasAlbedoVariation = true;
                break;
            }
        }
        EXPECT_TRUE(hasAlbedoVariation) << "Preset '" << info.Key << "' produced flat albedo";
    }
}

TEST(ProceduralMaterialEvaluatorTest, BakesFormulaValueAndAnalyticUvPartials)
{
    constexpr auto kGraph = R"json({
        "size": 8,
        "nodes": [
            {"id": 1, "type": "expression", "params": {"formula": "sin(u * v) / (1 + u)"}},
            {"id": 2, "type": "output"},
            {"id": 3, "type": "normal_from_height", "params": {"strength": 32}}
        ],
        "links": [
            {"from": 1, "out": "out", "to": 2, "in": "height"},
            {"from": 1, "out": "du", "to": 2, "in": "roughness"},
            {"from": 1, "out": "dv", "to": 2, "in": "metallic"},
            {"from": 1, "out": "out", "to": 3, "in": "height"},
            {"from": 3, "out": "normal", "to": 2, "in": "normal"}
        ]
    })json";
    CompiledMaterialGraph compiled;
    std::string error;
    ASSERT_TRUE(CompileMaterialGraphJson(kGraph, compiled, error)) << error;
    BakedMaterialOutputs outputs;
    ASSERT_TRUE(EvaluateMaterialGraph(compiled, outputs));
    constexpr float u = 0.5f;
    constexpr float v = 0.25f;
    const float value = std::sin(u * v) / (1 + u);
    const float slope = std::cos(u * v);
    EXPECT_FLOAT_EQ(outputs.Height.ValueAt(4, 2), value);
    EXPECT_FLOAT_EQ(outputs.Roughness.ValueAt(4, 2), (v * slope - value) / (1 + u));
    EXPECT_FLOAT_EQ(outputs.Metallic.ValueAt(4, 2), u * slope / (1 + u));

    // The edge texel keeps the analytic slope instead of sampling across the wrap seam.
    constexpr float analyticStrength = 32.0f * 2.0f / 256.0f;
    const float normalX = -v * analyticStrength;
    const float inverseLength = 1.0f / std::sqrt(1.0f + normalX * normalX);
    EXPECT_FLOAT_EQ(outputs.Normal.ColorAt(0, 2).r, normalX * inverseLength * 0.5f + 0.5f);
}

TEST(ProceduralMaterialCompilerTest, RejectsInvalidFormulaWithNodeId)
{
    constexpr auto kGraph = R"json({
        "size": 8,
        "nodes": [
            {"id": 7, "type": "expression", "params": {"formula": "sin(u); discarded"}},
            {"id": 2, "type": "output"}
        ],
        "links": [{"from": 7, "out": "out", "to": 2, "in": "height"}]
    })json";
    CompiledMaterialGraph compiled;
    std::string error;
    EXPECT_FALSE(CompileMaterialGraphJson(kGraph, compiled, error));
    EXPECT_NE(error.find("Expression node 7"), std::string::npos) << error;
}

TEST(ProceduralMaterialEvaluatorTest, BakesExecutedBranchesAndLoopCarriedDerivatives)
{
    constexpr auto kGraph = R"json({
        "size": 8,
        "nodes": [
            {"id": 1, "type": "expression", "params": {"formula":
                "let a = 0; repeat 3 { a = a * u + v; } if (u < v) { let doubled = 2 * a; a = doubled; } else { a = a * v; } return a;"}},
            {"id": 2, "type": "output"}
        ],
        "links": [
            {"from": 1, "out": "out", "to": 2, "in": "height"},
            {"from": 1, "out": "du", "to": 2, "in": "roughness"},
            {"from": 1, "out": "dv", "to": 2, "in": "metallic"}
        ]
    })json";
    CompiledMaterialGraph compiled;
    std::string error;
    ASSERT_TRUE(CompileMaterialGraphJson(kGraph, compiled, error)) << error;
    BakedMaterialOutputs outputs;
    ASSERT_TRUE(EvaluateMaterialGraph(compiled, outputs));

    // At (u,v) = (0.25, 0.5), the selected branch is 2*v*(1+u+u*u).
    EXPECT_FLOAT_EQ(outputs.Height.ValueAt(2, 4), 1.3125f);
    EXPECT_FLOAT_EQ(outputs.Roughness.ValueAt(2, 4), 1.5f);
    EXPECT_FLOAT_EQ(outputs.Metallic.ValueAt(2, 4), 2.625f);
    // At (0.5, 0.25), the selected branch is v*v*(1+u+u*u).
    EXPECT_FLOAT_EQ(outputs.Height.ValueAt(4, 2), 0.109375f);
    EXPECT_FLOAT_EQ(outputs.Roughness.ValueAt(4, 2), 0.125f);
    EXPECT_FLOAT_EQ(outputs.Metallic.ValueAt(4, 2), 0.875f);
}

TEST(ProceduralMaterialCompilerTest, BoundsFormulaControlFlowAndRequiresDeclaredLocals)
{
    for (const char* invalid : {
        "let a = 0; repeat 33 { a = a + 1; } return a;",
        "let a = 0; repeat u { a = a + 1; } return a;",
        "let a = 0; repeat 32 { repeat 32 { a = a + 1; } } return a;",
        "if (u == v) { let a = u; } return a;",
        "let u = 0; return u;",
        "let a = 0; if (u = v) { a = 1; } return a;",
        "let a = 0; if (u < = v) { a = 1; } return a;",
        "let a = 0; if (u > v) { a = u; }",
    })
    {
        std::string error;
        EXPECT_FALSE(Mathematics::ScalarExpression::Parse(invalid, error)) << invalid;
        EXPECT_FALSE(error.empty()) << invalid;
    }

    std::string error;
    const auto guarded = Mathematics::ScalarExpression::Parse(
        "let a = u; if (u != v) { a = u / v; } return a;", error);
    ASSERT_TRUE(guarded) << error;
    EXPECT_FLOAT_EQ(guarded->Evaluate(1, 0).Value, 0.0f);
    EXPECT_FLOAT_EQ(guarded->Evaluate(0, 0).Du, 1.0f);
}
