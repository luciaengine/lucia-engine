#include "NedoBakerComponent.h"
#include "NedoBakerSceneSchema.h"
#include "NedoBakerService.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

using namespace GameEngine;
using namespace GameEngine::NedoBaker;

TEST(NedoBakerTests, CpuSelfTestAndParametersWorkWithoutGpu)
{
    std::string err;
    ASSERT_TRUE(NedoBakerService::RunCpuSelfTest(err)) << err;

    std::string paramsJson;
    ASSERT_TRUE(NedoBakerService::InspectParameters(Components::NedoPresetId::Swatch, {}, paramsJson, err)) << err;
    EXPECT_NE(paramsJson.find("\"frames\": 61"), std::string::npos);
    EXPECT_NE(paramsJson.find("\"deterministic\": true"), std::string::npos);
}

TEST(NedoBakerTests, ExampleScenesValidateParameters)
{
    for (auto preset : {Components::NedoPresetId::Sleeve,
                        Components::NedoPresetId::Contacts,
                        Components::NedoPresetId::Gust})
    {
        std::string json;
        std::string err;
        ASSERT_TRUE(NedoBakerService::InspectParameters(preset, {}, json, err))
            << NedoBakerService::PresetLabel(preset) << ": " << err;
        EXPECT_FALSE(json.empty());
    }
}

TEST(NedoBakerTests, SceneSchemaRoundTripsComponentFields)
{
    RegisterNedoBakerSceneSchema();
    ECS::World world;
    const auto entity = world.CreateEntity();
    Components::NedoBaker comp{};
    comp.Preset = Components::NedoPresetId::Gust;
    comp.Checkpoint = Components::NedoCheckpointId::Checkpoint20261208;
    comp.Precision = Components::NedoPrecisionId::Fp32;
    comp.Deterministic = false;
    world.AddComponentImmediate(entity, comp);

    ASSERT_TRUE(Scene::SceneSchemaRegistry::HasRegistered("NedoBaker"));
    const auto* schema = Scene::SceneSchemaRegistry::Find("NedoBaker");
    ASSERT_NE(schema, nullptr);
    std::vector<std::string> lines;
    schema->Serialize(world, entity, Scene::SceneWriteContext::WithoutWorld(), lines);

    const auto dst = world.CreateEntity();
    for (const auto& line : lines)
    {
        const auto eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::string key = line.substr(0, eq);
        ASSERT_TRUE(key.starts_with("NedoBaker."));
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, dst, {}, key.substr(10), line.substr(eq + 3), &err)) << err;
    }
    const auto* out = world.GetComponent<Components::NedoBaker>(dst);
    ASSERT_NE(out, nullptr);
    EXPECT_EQ(out->Preset, Components::NedoPresetId::Gust);
    EXPECT_EQ(out->Checkpoint, Components::NedoCheckpointId::Checkpoint20261208);
    EXPECT_EQ(out->Precision, Components::NedoPrecisionId::Fp32);
    EXPECT_FALSE(out->Deterministic);
}

TEST(NedoBakerTests, GpuProbeAndSwatchBakeAnalyzeExport)
{
    const auto probe = NedoBakerService::ProbeGpu();
    if (!probe.Available)
        GTEST_SKIP() << "WebGPU adapter unavailable: " << probe.Error;

    const auto tempRoot = std::filesystem::temp_directory_path() / "lucia-nedo-baker-test";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    const auto bakeDir = tempRoot / "bake_swatch";
    const auto objDir = tempRoot / "export_obj";

    Components::NedoBaker settings{};
    settings.Preset = Components::NedoPresetId::Swatch;
    settings.Checkpoint = Components::NedoCheckpointId::Checkpoint20261205;
    settings.Precision = Components::NedoPrecisionId::AutoFp16;
    settings.Deterministic = true;

    const auto summary = NedoBakerService::BakeToDirectory(settings, bakeDir);
    ASSERT_TRUE(summary.Success) << summary.Error;
    EXPECT_EQ(summary.Frames, 61u);
    EXPECT_EQ(summary.Vertices, 825u);
    EXPECT_LT(summary.MaxPinDriftMm, 1.0);
    EXPECT_TRUE(std::filesystem::exists(bakeDir / "web-dat.json"));
    EXPECT_TRUE(std::filesystem::exists(bakeDir / "web-dat.f32"));

    const auto analysis = NedoBakerService::AnalyzeBake(Components::NedoPresetId::Swatch, {}, bakeDir);
    ASSERT_TRUE(analysis.Success) << analysis.Error;
    EXPECT_FALSE(analysis.ReportJson.empty());

    const auto exported = NedoBakerService::ExportBake(
        Components::NedoPresetId::Swatch, {}, bakeDir, objDir, "obj");
    ASSERT_TRUE(exported.Success) << exported.Error;

    std::vector<float> xyz;
    std::vector<std::uint32_t> tris;
    std::string err;
    ASSERT_TRUE(NedoBakerService::LoadBakeFrameMesh(bakeDir, 30u, xyz, tris, err)) << err;
    EXPECT_EQ(xyz.size(), 825u * 3u);
    EXPECT_GT(tris.size(), 0u);
    std::filesystem::remove_all(tempRoot, ec);
}

TEST(NedoBakerTests, RestPoseMeshLoadsWithoutGpu)
{
    std::vector<float> restXyz;
    std::vector<std::uint32_t> tris;
    std::string err;
    ASSERT_TRUE(NedoBakerService::LoadRestPoseMesh(
        Components::NedoPresetId::Swatch, {}, restXyz, tris, err)) << err;
    EXPECT_EQ(restXyz.size(), 825u * 3u);
    EXPECT_GT(tris.size(), 0u);
}
