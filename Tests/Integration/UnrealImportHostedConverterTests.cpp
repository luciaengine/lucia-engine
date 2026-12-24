// The unreal-import package's converter assembly, run the way the import modal
// runs it: RunHostedManagedConverter binds EditorHost.Run in UnrealConverter.dll
// on the engine's CoreCLR and inventories an empty/synthetic folder.

#include "Editor/Assets/UnityImportHostedConverter.h"

#include "Animation/AnimationClip.h"
#include "Animation/AnimationTimeline.h"
#include "Animation/Humanoid/HumanoidRig.h"
#include "Animation/TimelineSerializer.h"
#include "Assets/ModelAsset.h"
#include "Particles/CompiledParticleStack.h"
#include "Particles/ParticleStack/ParticleStackAuthoring.h"
#include "Particles/ParticleStack/ParticleStackDocument.h"
#include "Core/Engine.h"
#include "FileSystem/SharedFileRead.h"
#include "Platform/Process.h"
#include "Scripting/ScriptManager.h"
#include "Scripting/ScriptingABI.h"
#include "StagedTestPaths.h"
#include "Types/PathUtils.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
using namespace GameEngine;

namespace
{

void EnsureClrInitialized()
{
    auto& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
    {
        ApplicationConfig cfg;
        cfg.AssetDirectory = "Assets";
        ScriptsConfig scriptsConfig{};
        scriptsConfig.enableHotReload = false;
        engine.SetScriptsConfig(scriptsConfig);
        ASSERT_TRUE(engine.Initialize(cfg));
    }
    int32_t out = 0;
    (void)GE_Invoke(0ULL, "Nope.DoesNotExist", 18, &out);
    ASSERT_TRUE(engine.GetScriptManager().GetCLRHost().IsInitialized());
}

void AppendU16BE(std::vector<uint8_t>& b, uint16_t v)
{
    b.push_back(static_cast<uint8_t>(v >> 8));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}
void AppendU32BE(std::vector<uint8_t>& b, uint32_t v)
{
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}
void AppendF32BE(std::vector<uint8_t>& b, float v)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &v, 4);
    AppendU32BE(b, bits);
}
void AppendStrBE(std::vector<uint8_t>& b, std::string_view s)
{
    AppendU32BE(b, static_cast<uint32_t>(s.size()));
    b.insert(b.end(), s.begin(), s.end());
}
void AppendVec3SoABE(std::vector<uint8_t>& b, const std::vector<std::array<float, 3>>& arr)
{
    AppendU32BE(b, static_cast<uint32_t>(arr.size()));
    for (const auto& v : arr) AppendF32BE(b, v[0]);
    AppendU32BE(b, static_cast<uint32_t>(arr.size()));
    for (const auto& v : arr) AppendF32BE(b, v[1]);
    AppendU32BE(b, static_cast<uint32_t>(arr.size()));
    for (const auto& v : arr) AppendF32BE(b, v[2]);
}

std::vector<uint8_t> BuildMinimalSyntheticDna()
{
    std::vector<uint8_t> b;
    b.insert(b.end(), {'D', 'N', 'A'});
    AppendU16BE(b, 2);
    AppendU16BE(b, 1);
    const size_t tablePos = b.size();
    for (int i = 0; i < 8; ++i) AppendU32BE(b, 0);

    // Descriptor
    const uint32_t offDesc = static_cast<uint32_t>(b.size());
    AppendStrBE(b, "MH_RoundTrip");
    AppendU16BE(b, 2); // archetype
    AppendU16BE(b, 1); // female
    AppendU16BE(b, 27); // age
    AppendU32BE(b, 0); // metadata count
    AppendU16BE(b, 0); // cm
    AppendU16BE(b, 0); // deg
    AppendU16BE(b, 0); AppendU16BE(b, 2); AppendU16BE(b, 4); // Y-up
    AppendU16BE(b, 1); AppendU16BE(b, 0);
    AppendStrBE(b, "Standard");
    AppendStrBE(b, "LuciaTest");

    // Definition
    const uint32_t offDef = static_cast<uint32_t>(b.size());
    for (int i = 0; i < 4; ++i) { AppendU32BE(b, 1); AppendU16BE(b, 0); AppendU32BE(b, 0); } // LOD mappings
    AppendU32BE(b, 1); AppendStrBE(b, "CTRL_L_eye_blink"); // gui
    AppendU32BE(b, 1); AppendStrBE(b, "CTRL_expressions.eyeBlinkL"); // raw
    const std::vector<std::string_view> joints = {"root", "pelvis", "head", "FACIAL_L_Eye", "FACIAL_R_Eye"};
    AppendU32BE(b, static_cast<uint32_t>(joints.size()));
    for (auto j : joints) AppendStrBE(b, j);
    AppendU32BE(b, 1); AppendStrBE(b, "eyeBlinkL"); // blendshapes
    AppendU32BE(b, 0); // animated maps
    AppendU32BE(b, 1); AppendStrBE(b, "head_lod0_mesh"); // meshes
    AppendU32BE(b, 0); AppendU32BE(b, 0); // surjective map
    // Joint hierarchy
    const uint16_t hier[] = {0, 0, 1, 2, 2};
    AppendU32BE(b, 5);
    for (uint16_t h : hier) AppendU16BE(b, h);
    AppendVec3SoABE(b, {{0,0,0}, {0,95,0}, {0,70,0}, {-3.2f,3,8}, {3.2f,3,8}});
    AppendVec3SoABE(b, {{0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}});

    // Geometry
    const uint32_t offGeom = static_cast<uint32_t>(b.size());
    AppendU32BE(b, 1); // 1 mesh
    AppendVec3SoABE(b, {{-5,160,8}, {5,160,8}, {0,175,8}});
    AppendU32BE(b, 3); AppendF32BE(b, 0); AppendF32BE(b, 1); AppendF32BE(b, 0.5f);
    AppendU32BE(b, 3); AppendF32BE(b, 0); AppendF32BE(b, 0); AppendF32BE(b, 1);
    AppendVec3SoABE(b, {{0,0,1}, {0,0,1}, {0,0,1}});
    for (int l = 0; l < 3; ++l) { AppendU32BE(b, 3); AppendU32BE(b, 0); AppendU32BE(b, 1); AppendU32BE(b, 2); }
    AppendU32BE(b, 1); // 1 face
    AppendU32BE(b, 3); AppendU32BE(b, 0); AppendU32BE(b, 1); AppendU32BE(b, 2);
    AppendU16BE(b, 4);
    AppendU32BE(b, 3);
    for (int v = 0; v < 3; ++v) { AppendU32BE(b, 1); AppendF32BE(b, 1.0f); AppendU32BE(b, 1); AppendU16BE(b, 2); }
    AppendU32BE(b, 1); // 1 blendshape target
    AppendVec3SoABE(b, {{0, -0.5f, 0}});
    AppendU32BE(b, 1); AppendU32BE(b, 2);
    AppendU16BE(b, 0);

    auto patchU32 = [&](size_t at, uint32_t val) {
        b[at + 0] = static_cast<uint8_t>((val >> 24) & 0xFF);
        b[at + 1] = static_cast<uint8_t>((val >> 16) & 0xFF);
        b[at + 2] = static_cast<uint8_t>((val >> 8) & 0xFF);
        b[at + 3] = static_cast<uint8_t>(val & 0xFF);
    };
    patchU32(tablePos + 0, offDesc);
    patchU32(tablePos + 4, offDef);
    patchU32(tablePos + 28, offGeom);
    return b;
}

} // namespace

TEST(UnrealImportHostedConverter, PackageAssemblyListsThroughEditorHostRun)
{
    const fs::path converterDll = TestPaths::ExecutableDirectory() / "TestData" / "Packages" /
                                  "unreal-import" / "Tools" / "UnrealConverter.dll";
    if (!fs::exists(converterDll))
        GTEST_SKIP() << "UnrealConverter.dll was not staged beside test binary: " << converterDll;

    EnsureClrInitialized();

    const fs::path emptyDir = fs::temp_directory_path() /
                              ("ge-unreal-import-hosted-converter-" +
                               std::to_string(Platform::GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(emptyDir, ec);
    fs::create_directories(emptyDir, ec);

    std::string stdoutAll;
    const std::atomic<bool> cancelRequested{false};
    const ConverterRunResult result = RunHostedManagedConverter(
        converterDll, "GameEngine.UnrealConverter.EditorHost, UnrealConverter", "Run",
        {"--list", PathToUtf8(emptyDir)},
        [&stdoutAll](const std::string& line) { stdoutAll += line; }, cancelRequested);

    EXPECT_TRUE(result.Spawned) << result.StderrTail;
    EXPECT_EQ(result.ExitCode, 0) << result.StderrTail;
    EXPECT_NE(stdoutAll.find("\"sourceMode\":\"uncooked\""), std::string::npos) << stdoutAll;

    fs::remove_all(emptyDir, ec);
}

TEST(UnrealImportHostedConverter, MetaHumanDnaRoundTripsIntoLuciaModelAndHumanoidRig)
{
    const fs::path converterDll = TestPaths::ExecutableDirectory() / "TestData" / "Packages" /
                                  "unreal-import" / "Tools" / "UnrealConverter.dll";
    if (!fs::exists(converterDll))
        GTEST_SKIP() << "UnrealConverter.dll was not staged beside test binary: " << converterDll;

    EnsureClrInitialized();

    const fs::path workDir = fs::temp_directory_path() /
                             ("ge-unreal-import-mh-roundtrip-" +
                              std::to_string(Platform::GetCurrentProcessId()));
    const fs::path inDir = workDir / "in";
    const fs::path outDir = workDir / "out";
    std::error_code ec;
    fs::remove_all(workDir, ec);
    fs::create_directories(inDir, ec);
    fs::create_directories(outDir, ec);

    const auto dnaBytes = BuildMinimalSyntheticDna();
    {
        std::ofstream ofs(inDir / "MH_RoundTrip.dna", std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(dnaBytes.data()), static_cast<std::streamsize>(dnaBytes.size()));
    }

    std::string stdoutAll;
    const std::atomic<bool> cancelRequested{false};
    const ConverterRunResult result = RunHostedManagedConverter(
        converterDll, "GameEngine.UnrealConverter.EditorHost, UnrealConverter", "Run",
        {"--input", PathToUtf8(inDir), "--project", PathToUtf8(outDir), "--json"},
        [&stdoutAll](const std::string& line) { stdoutAll += line + "\n"; }, cancelRequested);

    ASSERT_TRUE(result.Spawned) << result.StderrTail;
    ASSERT_EQ(result.ExitCode, 0) << result.StderrTail;

    const fs::path humanoidPath = outDir / "assets" / "Humanoids_Unreal" / "MH_RoundTrip.humanoid";
    const fs::path rigPath = outDir / "assets" / "Humanoids_Unreal" / "MH_RoundTrip.humanoidrig";
    ASSERT_TRUE(fs::exists(humanoidPath)) << stdoutAll;
    ASSERT_TRUE(fs::exists(rigPath)) << stdoutAll;

    std::string glbBytes;
    ASSERT_TRUE(ReadFileTextShared(humanoidPath, glbBytes));
    ModelAsset model(GUID::Generate(), "MH_RoundTrip.glb");
    ASSERT_TRUE(model.LoadFromData({reinterpret_cast<const uint8*>(glbBytes.data()), glbBytes.size()}))
        << model.GetLoadFailure();
    ASSERT_FALSE(model.GetMeshes().empty());
    EXPECT_EQ(model.GetMeshes()[0].MorphTargets.size(), 1u);

    std::string rigBytes;
    ASSERT_TRUE(ReadFileTextShared(rigPath, rigBytes));
    Animation::HumanoidRig rig(GUID::Generate(), "MH_RoundTrip.humanoidrig");
    ASSERT_TRUE(rig.LoadFromData({reinterpret_cast<const uint8*>(rigBytes.data()), rigBytes.size()}));
    EXPECT_GE(rig.BoneMap().size(), 4u);

    fs::remove_all(workDir, ec);
}

TEST(UnrealImportHostedConverter, ParticleStackAndTimelineSchemasParseInNativeEngine)
{
    // Verify the exact .particlestack JSON schema emitted by LuciaParticleStackEmitter
    // (covering all 14 built-in processors) parses, validates, and compiles cleanly in Lucia.
    const std::string pstackJson = R"({
      "version": 1,
      "entryPhase": 1,
      "lifetime": 2.0,
      "phases": [{
        "id": 1,
        "label": "NS_FireSparks",
        "processors": [
          {"type": "emitRate", "id": 2, "label": "Spawn Rate", "stage": "emission",
           "parameters": {"rate": {"mode": "constant", "value": 40.0}}},
          {"type": "emitBurst", "id": 3, "label": "Spawn Burst", "stage": "emission",
           "parameters": {"time": 0.0, "count": 24}},
          {"type": "shape", "id": 4, "label": "Shape", "stage": "birth",
           "parameters": {"shape": "sphere", "radius": 0.35}},
          {"type": "velocityCone", "id": 5, "label": "Launch", "stage": "birth",
           "parameters": {"space": "local", "direction": [0.0, 1.0, 0.0], "spread": 35.0,
                          "speed": {"mode": "range", "minimum": 2.0, "maximum": 4.5}}},
          {"type": "property", "id": 6, "label": "Birth Lifetime", "stage": "birth",
           "parameters": {"target": "lifetime", "operation": "set",
                          "value": [{"mode": "range", "minimum": 1.0, "maximum": 2.0}]}},
          {"type": "acceleration", "id": 7, "label": "Gravity", "stage": "update",
           "parameters": {"space": "world", "acceleration": [
             {"mode": "constant", "value": 0.0},
             {"mode": "constant", "value": -9.8},
             {"mode": "constant", "value": 0.0}]}},
          {"type": "drag", "id": 8, "label": "Drag", "stage": "update",
           "parameters": {"mode": "exponential", "drag": {"mode": "constant", "value": 0.8}}},
          {"type": "limitSpeed", "id": 9, "label": "Limit Speed", "stage": "update",
           "parameters": {"speed": {"mode": "constant", "value": 6.0}}},
          {"type": "noise", "id": 10, "label": "Curl Noise", "stage": "update",
           "parameters": {"mode": "force", "algorithm": "analytic",
                          "strength": {"mode": "constant", "value": 1.2},
                          "wavelength": {"mode": "constant", "value": 1.0}}},
          {"type": "orbit", "id": 11, "label": "Vortex", "stage": "update",
           "parameters": {"axis": [0.0, 1.0, 0.0],
                          "radial": {"mode": "constant", "value": -0.5},
                          "tangential": {"mode": "constant", "value": 1.5}}},
          {"type": "collision", "id": 12, "label": "Collision", "stage": "update",
           "parameters": {"source": "plane", "planeNormal": [0.0, 1.0, 0.0],
                          "planeOffset": 0.0, "bounce": 0.6, "damping": 0.15, "killOnContact": false}},
          {"type": "property", "id": 13, "label": "Fade Alpha", "stage": "update",
           "parameters": {"target": "alpha", "operation": "multiply", "basis": "birth",
                          "value": [{"mode": "curve", "curve": [{"time": 0.0, "value": 1.0}, {"time": 1.0, "value": 0.0}]}]}},
          {"type": "event", "id": 14, "label": "Sub-Emitter", "stage": "event",
           "parameters": {"trigger": "death", "action": "emit", "subEmitter": "subEmitter1",
                          "count": 4, "inherit": ["velocity", "color"]}},
          {"type": "light", "id": 15, "label": "Light", "stage": "update",
           "parameters": {"intensity": {"mode": "constant", "value": 3.5},
                          "range": {"mode": "constant", "value": 3.0}}},
          {"type": "trail", "id": 16, "label": "Trail", "stage": "update",
           "parameters": {"lifetime": 0.4, "points": 24, "spacing": 0.1, "dieWithParticle": false}}
        ]
      }]
    })";

    Particles::StackDocument parsedStack;
    std::vector<Particles::StackDiagnostic> diags;
    ASSERT_TRUE(Particles::ParseParticleStack(pstackJson, parsedStack, diags))
        << (diags.empty() ? std::string("parse failed") : (diags[0].Path + ": " + diags[0].Message));
    ASSERT_EQ(parsedStack.Phases.size(), 1u);
    EXPECT_EQ(parsedStack.Phases[0].Processors.size(), 15u);

    auto compiled = Particles::CompileParticleStack(
        std::make_shared<const Particles::StackDocument>(std::move(parsedStack)), diags);
    EXPECT_NE(compiled, nullptr)
        << (diags.empty() ? std::string("compile failed") : (diags[0].Path + ": " + diags[0].Message));

    // Verify the exact .timeline JSON schema emitted by LuciaTimelineEmitter parses cleanly
    // through Lucia's strict Animation::LoadTimelineFromJson.
    const nlohmann::json timelineJson = nlohmann::json::parse(R"({
      "schemaVersion": 1,
      "assetType": "Timeline",
      "tracks": [
        {
          "type": "position3d",
          "name": "HeroActor Position",
          "targetPath": "HeroActor",
          "propertyPath": "Transform.position",
          "enabled": true,
          "imported": true,
          "updateMode": "continuous",
          "interpolation": "linear",
          "loopWrap": false,
          "markers": [],
          "clips": [],
          "valueKeys": [
            {"time": 0.0, "value": [0.0, 0.0, 0.0], "componentCount": 3, "inHandle": [0.0, 0.0], "outHandle": [0.0, 0.0], "handleMode": "balanced"},
            {"time": 2.0, "value": [1.0, 0.0, 5.0], "componentCount": 3, "inHandle": [0.0, 0.0], "outHandle": [0.0, 0.0], "handleMode": "balanced"}
          ],
          "methodKeys": [],
          "audioKeys": [],
          "animationKeys": []
        },
        {
          "type": "audio",
          "name": "Audio: SW_Explosion",
          "enabled": true,
          "imported": true,
          "updateMode": "continuous",
          "interpolation": "linear",
          "loopWrap": false,
          "useBlend": false,
          "markers": [],
          "clips": [
            {"clipGuid": "00000000-0000-0000-0000-000000000000", "assetType": "Audio", "name": "SW_Explosion",
             "sourcePath": "Audio_Unreal/SW_Explosion.wav", "offsetOnTimeline": 0.5, "inTime": 0.0, "outTime": 1.0,
             "muted": false, "fadeInDuration": 0.0, "fadeOutDuration": 0.0, "markers": []}
          ],
          "valueKeys": [],
          "methodKeys": [],
          "audioKeys": [
            {"time": 0.5, "audioGuid": "00000000-0000-0000-0000-000000000000", "sourcePath": "Audio_Unreal/SW_Explosion.wav",
             "name": "SW_Explosion", "startOffset": 0.0, "endOffset": 1.0, "volumeDb": -3.0, "pitchScale": 1.0}
          ],
          "animationKeys": []
        },
        {
          "type": "event",
          "name": "Sequencer Events",
          "enabled": true,
          "imported": true,
          "updateMode": "discrete",
          "interpolation": "linear",
          "loopWrap": false,
          "markers": [{"time": 1.0, "name": "OnExplosionTrigger"}],
          "clips": [],
          "valueKeys": [],
          "methodKeys": [{"time": 1.0, "methodName": "OnExplosionTrigger", "arguments": "intensity=1"}],
          "audioKeys": [],
          "animationKeys": []
        }
      ]
    })");

    Animation::Timeline timeline;
    std::string tlError;
    ASSERT_TRUE(Animation::LoadTimelineFromJson(timelineJson, timeline, &tlError)) << tlError;
    EXPECT_EQ(timeline.Tracks.size(), 3u);
    EXPECT_EQ(timeline.Tracks[0].ValueKeys.size(), 2u);
    EXPECT_EQ(timeline.Tracks[1].AudioKeys.size(), 1u);
    EXPECT_EQ(timeline.Tracks[2].MethodKeys.size(), 1u);
}
