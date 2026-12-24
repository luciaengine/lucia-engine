#include "ImportedPanels.h"
#include "ImportedOutfit.h"
#include "../Native/LiveCloth.h"
#include "../Native/LiveFace.h"
#include "Engine/Rendering/AnimationSampling.h"
#include "ECSModules/Rendering/ClipStore.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Assets/AnimationClip.h"
#include "Animation/Humanoid/HumanoidRig.h"
#include "RigTools.h"
#include "PosePresets.h"
#include "HumanoidNavigation.h"
#include "Authoring.h"
#include "CharacterDocument.h"
#include "HumanoidPanel.h"
#include "StarterRig.h"

#include "Assets/ModelAsset.h"
#include "Image/Encode.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "NativeScripting/PrebuiltModuleBinaries.h"
#include "NativeScripting/ToolchainFingerprint.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/SearchFieldWithFilter.h"
#include "UI/Controls/TextField.h"
#include "UI/UIManager.h"
#include "UndoRedo/UndoRedoService.h"

#include <fstream>
#include <gtest/gtest.h>
#include <numbers>

namespace GameEngine::Humanoid
{
namespace
{
struct LoopFixture : GlbBuilder
{
    LoopFixture()
    {
        auto source = MakeStarterRig();
        m_Data = source.Binary.substr(8);
        m_Model = std::move(source.Model);
        m_Model["asset"].erase("extras");
        m_Model["animations"] = nlohmann::json::array();
    }

    void Clip(const char* name, bool duplicate = false)
    {
        using Json = nlohmann::json;
        std::vector<float> times, angles, positions;
        for (int i = 0; i <= 20; ++i)
        {
            times.push_back(i * .05f);
            const float phase = duplicate && i >= 19 ? 0.f : float(i) * .06f;
            angles.insert(angles.end(), {0.f, std::sin(phase), 0.f, std::cos(phase)});
            positions.insert(positions.end(), {float(i), 0.f, 0.f});
        }
        const int time = Buffer(times, "SCALAR", 5126);
        m_Model["accessors"][time]["min"] = {0.f};
        m_Model["accessors"][time]["max"] = {1.f};
        Json clip;
        clip["name"] = name;
        clip["samplers"].push_back({{"input", time}, {"output", Buffer(angles, "VEC4", 5126, 4)}});
        clip["channels"].push_back({{"sampler", 0}, {"target", {{"node", 1}, {"path", "rotation"}}}});
        if (!duplicate)
        {
            clip["samplers"].push_back({{"input", time}, {"output", Buffer(positions, "VEC3", 5126, 3)}});
            clip["channels"].push_back({{"sampler", 1}, {"target", {{"node", 0}, {"path", "translation"}}}});
        }
        m_Model["animations"].push_back(std::move(clip));
    }

    using GlbBuilder::FinishGlb;
};

std::vector<float> Stream(const CharacterDocument& doc, size_t index)
{
    const auto& accessor = doc.Model.at("accessors").at(index);
    const auto& view = doc.Model.at("bufferViews").at(accessor.at("bufferView").get<size_t>());
    std::vector<float> values(view.at("byteLength").get<size_t>() / sizeof(float));
    std::memcpy(values.data(), doc.Binary.data() + 8 + view.value("byteOffset", 0u), values.size() * sizeof(float));
    return values;
}
}

TEST(Humanoid, ImportedCyclesCloseWithoutChangingSharedOneShotsOrRootTravel)
{
    LoopFixture fixture;
    fixture.Clip("WalkJog");
    fixture.Clip("Sprint_Loop");
    auto doc = fixture.FinishGlb();
    auto& clips = doc.Model["animations"];
    auto traveling = clips[0];
    traveling["channels"][0]["target"]["node"] = 0;
    auto shot = clips[0];
    shot["name"] = "RunningAttack";
    clips.push_back(shot);
    auto optOut = clips[1];
    optOut["extras"]["loop"] = false;
    clips.push_back(optOut);
    clips.push_back(traveling);
    CharacterDocument imported;
    std::string error;
    ASSERT_TRUE(imported.Open(doc.Encode(), error)) << error;
    const auto& result = imported.Model.at("animations");
    EXPECT_EQ(result[2], shot);
    EXPECT_EQ(result[3], optOut);
    EXPECT_EQ(result[4], traveling);
    EXPECT_EQ(imported.Binary.substr(8, doc.Binary.size() - 8), doc.Binary.substr(8));
    for (int i : {0, 1})
    {
        const auto& samplers = result[i].at("samplers");
        EXPECT_EQ(samplers[1], clips[i]["samplers"][1]);
        const auto keys = Stream(imported, samplers[0].at("output"));
        ASSERT_EQ(keys.size(), 84u);
        EXPECT_NEAR(keys[1], keys[81], .00001f);
        EXPECT_NEAR(keys[3], keys[83], .00001f);
        EXPECT_FLOAT_EQ(keys[41], std::sin(.6f));
        for (size_t j = 0; j < keys.size(); j += 4)
            EXPECT_NEAR(std::hypot(keys[j + 1], keys[j + 3]), 1.f, .00001f);
    }
    CharacterDocument reopened;
    ASSERT_TRUE(reopened.Open(imported.Encode(), error)) << error;
    EXPECT_EQ(reopened.Encode(), imported.Encode());
}

TEST(Humanoid, ImportedTransitionsKeepSourceKeysUnlessExplicitlyLooped)
{
    LoopFixture fixture;
    for (const char* name : {"FP_Walk_F_to_Jog_F_rf", "FP_Jog_F_to_Walk_F_lf", "IdleToRun",
                             "SWIM-TO-IDLE", "Walk2Run", "Jog -> Walk", "Idle_to_Crouch",
                             "IDLEToRun", "Jog_2_Walk", "Idle → Run", "Walk=>Run"})
        fixture.Clip(name);
    auto doc = fixture.FinishGlb();
    auto& clips = doc.Model["animations"];
    const size_t transitions = clips.size();
    // A clip can share its streams with a transition and explicitly opt into looping.
    auto loop = clips[0];
    loop["extras"]["loop"] = true;
    clips.push_back(loop);
    loop.erase("extras");
    for (const char* name : {"WalkJog", "Walk_02", "Run_Loop_2", "Walk_Together", "Walk_2_Loop"})
    {
        loop["name"] = name;
        clips.push_back(loop);
    }

    CharacterDocument result;
    std::string error;
    ASSERT_TRUE(result.Open(doc.Encode(), error)) << error;
    const auto& imported = result.Model.at("animations");
    ASSERT_EQ(imported.size(), clips.size());
    for (size_t i = 0; i < clips.size(); ++i)
    {
        SCOPED_TRACE(clips[i].at("name").get<std::string>());
        if (i < transitions)
            EXPECT_EQ(imported[i], clips[i]);
        else
            EXPECT_NE(imported[i].at("samplers")[0].at("output"), clips[i].at("samplers")[0].at("output"));
    }
    EXPECT_EQ(result.Binary.substr(8, doc.Binary.size() - 8), doc.Binary.substr(8));
}

TEST(Humanoid, TransitionIntentOverridesARepeatingTrack)
{
    LoopFixture fixture;
    fixture.Clip("Ready_to_Aim");
    auto doc = fixture.FinishGlb();
    auto& clips = doc.Model["animations"];
    auto unnamed = clips[0];
    unnamed.erase("name");
    clips.push_back(unnamed);
    unnamed["channels"].erase(size_t{0});
    clips.push_back(unnamed);
    unnamed["name"] = "Ready_to_Aim";
    clips.push_back(unnamed);

    // The translation repeats twice while the rotation changes throughout the clip.
    const auto index = clips[0]["samplers"][1]["output"].get<size_t>();
    const auto view = doc.Model["accessors"][index]["bufferView"].get<size_t>();
    const auto offset = doc.Model["bufferViews"][view]["byteOffset"].get<size_t>();
    auto keys = Stream(doc, index);
    for (size_t i = 0; i < keys.size() / 3; ++i)
        keys[i * 3] = static_cast<float>(i % 10);
    keys[keys.size() - 3] = .01f;
    std::memcpy(doc.Binary.data() + 8 + offset, keys.data(), keys.size() * sizeof(float));

    CharacterDocument result;
    std::string error;
    ASSERT_TRUE(result.Open(doc.Encode(), error)) << error;
    const auto& imported = result.Model.at("animations");
    EXPECT_EQ(imported[0], clips[0]);
    EXPECT_EQ(imported[1], clips[1]);
    EXPECT_NE(imported[2], clips[2]);
    EXPECT_EQ(imported[3], clips[3]);
}

TEST(Humanoid, MotionDetectsSingleAndMultipleCyclesWithoutNameHints)
{
    LoopFixture fixture;
    for (const char* name : {"", "Take 002", "mixamo.com", "Capture", "Take 005", "Take 006"})
        fixture.Clip(name);
    auto doc = fixture.FinishGlb();
    auto& clips = doc.Model["animations"];
    clips[0].erase("name");
    clips[5]["extras"]["loop"] = false;
    for (size_t clip = 0; clip < clips.size(); ++clip)
    {
        const auto& sampler = clips[clip]["samplers"][0];
        const size_t input = sampler["input"];
        const size_t output = sampler["output"];
        auto times = Stream(doc, input);
        auto keys = Stream(doc, output);
        for (size_t i = 0; i < times.size(); ++i)
        {
            float t = times[i];
            if (clip == 1)
                times[i] = t = t * t;
            const float cycles = clip == 2 ? 3.f : 1.f;
            float angle = .4f * std::sin(2.f * std::numbers::pi_v<float> * cycles * t) + .015f * t;
            if (clip == 3)
                angle = .4f * std::sin(std::numbers::pi_v<float> * t) + .015f * t;
            if (clip == 4)
                angle = i < 3 ? 0.f : i > 17 ? .015f : .4f * std::sin(2.f * std::numbers::pi_v<float> * t);
            const float sign = clip == 1 && i % 2 ? -1.f : 1.f;
            keys[i * 4 + 1] = sign * std::sin(angle);
            keys[i * 4 + 3] = sign * std::cos(angle);
        }
        auto write = [&](size_t index, const std::vector<float>& values) {
            const size_t view = doc.Model["accessors"][index]["bufferView"];
            const size_t offset = doc.Model["bufferViews"][view]["byteOffset"];
            std::memcpy(doc.Binary.data() + 8 + offset, values.data(), values.size() * sizeof(float));
        };
        write(input, times);
        write(output, keys);
    }

    CharacterDocument result;
    std::string error;
    ASSERT_TRUE(result.Open(doc.Encode(), error)) << error;
    const auto& imported = result.Model.at("animations");
    for (size_t i = 0; i < 3; ++i)
    {
        SCOPED_TRACE(i);
        const auto& samplers = imported[i].at("samplers");
        const auto keys = Stream(result, samplers[0].at("output"));
        EXPECT_NEAR(keys[1], keys[81], .00001f);
        EXPECT_EQ(samplers[1], clips[i]["samplers"][1]);
    }
    for (size_t i = 3; i < clips.size(); ++i)
        EXPECT_EQ(imported[i], clips[i]);
}

TEST(Humanoid, AutoFixLoopsDefaultsOnAndRestoresOriginalTimingAcrossUndoAndSave)
{
    LoopFixture fixture;
    fixture.Clip("Walk", true);
    fixture.Clip("Idle");
    auto source = fixture.FinishGlb();
    source.Model["extras"] = "Source metadata";
    CharacterDocument doc;
    std::string error;
    ASSERT_TRUE(doc.Open(source.Encode(), error)) << error;
    ASSERT_TRUE(doc.AutoFixLoops());
    const auto corrected = doc.Model.at("animations");
    ASSERT_NE(corrected, source.Model.at("animations"));
    doc.Model["animations"][1]["name"] = "Rest";
    StarterSettings settings;
    Editor::UndoRedoService undo;
    AuthoringHistory history;
    history.Attach(doc, settings, [] {});
    history.Begin(&undo, "Toggle Humanoid loop correction");
    ASSERT_TRUE(doc.SetAutoFixLoops(false));
    history.Commit();
    EXPECT_FALSE(doc.AutoFixLoops());
    for (size_t i : {0, 1})
        EXPECT_EQ(doc.Model["animations"][i]["samplers"], source.Model.at("animations")[i].at("samplers"));
    const auto off = doc.Encode();
    undo.Undo();
    EXPECT_TRUE(doc.AutoFixLoops());
    EXPECT_EQ(doc.Model["animations"][0], corrected[0]);
    undo.Redo();
    EXPECT_EQ(doc.Encode(), off);

    CharacterDocument reopened;
    ASSERT_TRUE(reopened.Open(off, error)) << error;
    EXPECT_FALSE(reopened.AutoFixLoops());
    EXPECT_EQ(reopened.Model.at("extras"), "Source metadata");
    ASSERT_TRUE(reopened.SetAutoFixLoops(true));
    EXPECT_EQ(reopened.Model["animations"][1]["name"], "Rest");
    EXPECT_EQ(reopened.Model["animations"][1]["samplers"], corrected[1].at("samplers"));
    EXPECT_EQ(reopened.Binary, doc.Binary);
    ASSERT_TRUE(reopened.SetAutoFixLoops(false));
    EXPECT_EQ(reopened.Encode(), off);
}

TEST(Humanoid, DuplicateLoopTailShortensOnlyTheClosedCycle)
{
    LoopFixture fixture;
    fixture.Clip("Run", true);
    auto doc = fixture.FinishGlb();
    CharacterDocument imported;
    std::string error;
    ASSERT_TRUE(imported.Open(doc.Encode(), error)) << error;
    const auto& sampler = imported.Model.at("animations")[0].at("samplers")[0];
    const auto times = Stream(imported, sampler.at("input"));
    ASSERT_EQ(times.size(), 20u);
    EXPECT_FLOAT_EQ(times.back(), .95f);
    EXPECT_EQ(Stream(imported, sampler.at("output")).size(), 80u);
}

TEST(Humanoid, ImportedCycleSoftensAnInternalFacingResetWithoutAffectingRootTravel)
{
    LoopFixture fixture;
    fixture.Clip("Walk_Run");
    auto doc = fixture.FinishGlb();
    const auto& sampler = doc.Model.at("animations")[0].at("samplers")[0];
    const auto index = sampler.at("output").get<size_t>();
    const auto view = doc.Model.at("accessors")[index].at("bufferView").get<size_t>();
    const auto offset = doc.Model.at("bufferViews")[view].at("byteOffset").get<size_t>();
    auto keys = Stream(doc, index);
    for (size_t i = 0; i <= 20; ++i)
    {
        const float angle = i < 10 ? -1.f : 1.f;
        keys[i*4+1] = std::sin(angle);
        keys[i*4+3] = std::cos(angle);
    }
    std::memcpy(doc.Binary.data() + 8 + offset, keys.data(), keys.size() * sizeof(float));
    CharacterDocument result;
    std::string error;
    ASSERT_TRUE(result.Open(doc.Encode(), error)) << error;
    const auto& samplers = result.Model.at("animations")[0].at("samplers");
    const auto fixed = Stream(result, samplers[0].at("output"));
    for (size_t i = 4; i < fixed.size(); i += 4)
        EXPECT_GT(std::abs(fixed[i+1]*fixed[i-3] + fixed[i+3]*fixed[i-1]), .95f);
    EXPECT_EQ(samplers[1], doc.Model.at("animations")[0].at("samplers")[1]);
}

TEST(Humanoid, ImportedRepeatedPoseBetweenMovingFramesKeepsTheOriginalClock)
{
    LoopFixture fixture;
    fixture.Clip("Jog");
    auto doc = fixture.FinishGlb();
    auto& clip = doc.Model["animations"][0];
    clip["channels"].erase(1);
    clip["samplers"].erase(1);
    const auto index = clip["samplers"][0]["output"].get<size_t>();
    const auto view = doc.Model["accessors"][index]["bufferView"].get<size_t>();
    const auto offset = doc.Model["bufferViews"][view]["byteOffset"].get<size_t>();
    auto keys = Stream(doc, index);
    for (size_t i = 0; i <= 20; ++i)
    {
        const float angle = .4f * std::sin(float(i == 10 ? 9 : i) * .314159265f);
        keys[i*4+1] = std::sin(angle);
        keys[i*4+3] = std::cos(angle);
    }
    std::memcpy(doc.Binary.data() + 8 + offset, keys.data(), keys.size() * sizeof(float));
    for (size_t node = 2; node <= 5; ++node)
    {
        auto sampler = clip["samplers"][0];
        clip["samplers"].push_back(sampler);
        clip["channels"].push_back({{"sampler", node - 1}, {"target", {{"node", node}, {"path", "rotation"}}}});
    }
    CharacterDocument result;
    std::string error;
    ASSERT_TRUE(result.Open(doc.Encode(), error)) << error;
    const auto& sampler = result.Model.at("animations")[0].at("samplers")[0];
    EXPECT_EQ(sampler.at("input"), clip["samplers"][0]["input"]);
    const auto fixed = Stream(result, sampler.at("output"));
    EXPECT_GT(fixed[37], fixed[41]);
    EXPECT_GT(fixed[41], fixed[45]);
    EXPECT_FLOAT_EQ(fixed[33], keys[33]);
}

TEST(Humanoid, ImportedLoopPolicyRespectsClipIntentAndNonlinearKeys)
{
    LoopFixture fixture;
    fixture.Clip("TrunkOpen");
    fixture.Clip("Take 002");
    fixture.Clip("Idle");
    fixture.Clip("Walk");
    auto doc = fixture.FinishGlb();
    auto& clips = doc.Model["animations"];
    clips[1]["extras"]["loop"] = true;
    clips[2]["samplers"][0]["interpolation"] = "STEP";
    clips[3]["samplers"][0]["interpolation"] = "CUBICSPLINE";
    auto& output = clips[3]["samplers"][0]["output"];
    auto keys = Stream(doc, output);
    std::vector<float> cubic;
    for (size_t i = 0; i < keys.size(); i += 4)
    {
        cubic.insert(cubic.end(), {0.f, .2f, 0.f, 0.f});
        cubic.insert(cubic.end(), keys.begin() + i, keys.begin() + i + 4);
        cubic.insert(cubic.end(), {0.f, .4f, 0.f, 0.f});
    }
    const size_t bytes = cubic.size() * sizeof(float);
    auto& views = doc.Model["bufferViews"];
    views.push_back({{"buffer", 0}, {"byteOffset", doc.Binary.size() - 8}, {"byteLength", bytes}});
    doc.Binary.append(reinterpret_cast<const char*>(cubic.data()), bytes);
    const auto length = static_cast<uint32>(doc.Binary.size() - 8);
    std::memcpy(doc.Binary.data(), &length, sizeof(length));
    doc.Model["buffers"][0]["byteLength"] = length;
    auto& accessor = doc.Model["accessors"][output.get<size_t>()];
    accessor["bufferView"] = views.size() - 1;
    accessor["count"] = cubic.size() / 4;

    CharacterDocument result;
    std::string error;
    ASSERT_TRUE(result.Open(doc.Encode(), error)) << error;
    const auto& imported = result.Model.at("animations");
    EXPECT_EQ(imported[0], clips[0]);
    EXPECT_NE(imported[1], clips[1]);
    EXPECT_EQ(imported[2], clips[2]);
    const auto fixed = Stream(result, imported[3].at("samplers")[0].at("output"));
    ASSERT_EQ(fixed.size(), cubic.size());
    EXPECT_NEAR(fixed[5], fixed[fixed.size() - 7], .00001f);
    EXPECT_FLOAT_EQ(fixed[9], fixed[fixed.size() - 11]);
}

TEST(Humanoid, StarterImportsWithSkinClipAndEditableWeights)
{
    auto source = MakeStarterRig();
    CharacterDocument edited;
    std::string error;
    ASSERT_TRUE(edited.Open(source.Encode(), error)) << error;
    edited.Model["meshes"][0]["weights"][0] = 0.6f;
    edited.Model["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"][0] = 0.25f;
    const auto bytes = edited.Encode();
    CharacterDocument reopened;
    ASSERT_TRUE(reopened.Open(bytes, error)) << error;
    EXPECT_EQ(reopened.Binary, source.Binary);
    EXPECT_EQ(reopened.Model, edited.Model);
    ModelAsset asset(GUID::Generate(), "Character.glb");
    ASSERT_TRUE(asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()), bytes.size()})) << asset.GetLoadFailure();
    ASSERT_FALSE(asset.GetMeshes().empty());
    for (const auto& mesh : asset.GetMeshes())
        EXPECT_TRUE(mesh.IsSkinned());
    ASSERT_FALSE(asset.GetMeshes()[0].MorphTargetDefaultWeights.empty());
    EXPECT_FLOAT_EQ(asset.GetMeshes()[0].MorphTargetDefaultWeights[0], 0.6f);
    ASSERT_FALSE(asset.GetAnimationNames().empty());
    EXPECT_EQ(asset.GetAnimationNames()[0], "Idle");
}

TEST(Humanoid, StarterBakesTheAuthoredShapeAndRestoresControls)
{
    StarterSettings settings;
    settings.Skirt = true;
    auto source = MakeStarterRig(settings);
    auto& meshes = source.Model["meshes"];
    meshes[0]["weights"] = {.6f, .24f};
    meshes.back()["weights"] = {.75f, .5f};
    const auto bytes = BakeStarter(source, settings).Encode();
    ModelAsset asset(GUID::Generate(), "Sunset.glb");
    ASSERT_TRUE(asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()), bytes.size()}));
    for (const auto& mesh : asset.GetMeshes())
        for (float weight : mesh.MorphTargetDefaultWeights)
            EXPECT_EQ(weight, 0.f);

    ModelAsset original(GUID::Generate(), "Starter.glb");
    const auto raw = source.Encode();
    ASSERT_TRUE(original.LoadFromData({reinterpret_cast<const uint8*>(raw.data()), raw.size()}));
    for (size_t i : {size_t{0}, meshes.size() - 1})
    {
        const auto& base = original.GetMeshes()[i];
        const auto& weights = base.MorphTargetDefaultWeights;
        const Mesh expected = CreateMorphedMesh(base, weights.data(), static_cast<uint32>(weights.size()));
        const auto& baked = asset.GetMeshes()[i];
        ASSERT_EQ(expected.Vertices.size(), baked.Vertices.size());
        for (size_t j = 0; j < baked.Vertices.size(); ++j)
            for (int axis = 0; axis < 3; ++axis)
                EXPECT_NEAR(baked.Vertices[j].Position[axis], expected.Vertices[j].Position[axis], .00001f);
    }
    CharacterDocument reopened;
    std::string error;
    ASSERT_TRUE(reopened.Open(bytes, error));
    ASSERT_TRUE(ReadStarterSettings(reopened, settings));
    EXPECT_EQ(reopened.Model["meshes"], meshes);
    EXPECT_EQ(BakeStarter(reopened, settings).Encode(), bytes);
}

TEST(Humanoid, FringeLengthKeepsRootsFixedAndMovesTips)
{
    const auto bytes = MakeStarterRig().Encode();
    ModelAsset asset(GUID::Generate(), "Starter.glb");
    ASSERT_TRUE(asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()), bytes.size()}));
    for (const auto& mesh : asset.GetMeshes())
    {
        if (mesh.Name != "Fringe")
            continue;
        ASSERT_EQ(mesh.MorphTargets.size(), 1u);
        EXPECT_EQ(mesh.MorphTargets.front().Name, "Length");
        const float full = 1.f;
        const Mesh longer = CreateMorphedMesh(mesh, &full, 1);
        ASSERT_FALSE(longer.Vertices.empty());
        EXPECT_FLOAT_EQ(longer.Vertices.front().Position[1], mesh.Vertices.front().Position[1]);
        EXPECT_NEAR(longer.Vertices.back().Position[1], mesh.Vertices.back().Position[1] - .055f, .00001f);
        return;
    }
    FAIL() << "Starter has no fringe mesh";
}

TEST(Humanoid, GarmentAndMotionSettingsRoundTrip)
{
    StarterSettings motion;
    motion.Duration = 4.f;
    motion.Sway = 12.f;
    motion.Skirt = true;
    const auto source = MakeStarterRig(motion);
    CharacterDocument reopened;
    std::string error;
    ASSERT_TRUE(reopened.Open(source.Encode(), error)) << error;
    StarterSettings restored;
    ASSERT_TRUE(ReadStarterSettings(reopened, restored));
    EXPECT_EQ(restored.Duration, motion.Duration);
    EXPECT_EQ(restored.Sway, motion.Sway);
    EXPECT_TRUE(restored.Skirt);
    const auto& skirt = reopened.Model["meshes"].back();
    EXPECT_EQ(skirt["name"], "Skirt");
    EXPECT_EQ(skirt["primitives"][0]["targets"].size(), 2u);
    EXPECT_EQ(reopened.Model["animations"][0]["channels"].size(), 2u);
    reopened.Binary.back() ^= 1;
    EXPECT_FALSE(ReadStarterSettings(reopened, restored));
}

TEST(Humanoid, RefusesIncompleteOrExternalAssetsAndKeepsCurrentCharacter)
{
    auto document = MakeStarterRig();
    const auto original = document.Encode();
    std::string error;
    EXPECT_FALSE(document.Open("glTF", error));
    EXPECT_FALSE(document.Open(original.substr(0, original.size() - 1), error));
    auto other = document;
    other.Model["images"] = {{{"uri", "../skin.png"}}};
    EXPECT_FALSE(document.Open(other.Encode(), error));
    EXPECT_EQ(document.Encode(), original);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, AuthoringHistoryAndPreviewFollowEdits)
{
    auto doc = MakeStarterRig();
    StarterSettings settings;
    Editor::UndoRedoService undo;
    AuthoringHistory history;
    int refreshes = 0;
    history.Attach(doc, settings, [&] { ++refreshes; });
    CharacterPreview preview;
    ASSERT_TRUE(preview.Load(doc));
    const auto rest = preview.Render(doc, settings, "Face");
    history.Begin(&undo, "Change face");
    history.Preview([&] { doc.Model["meshes"][0]["weights"][0] = .8f; });
    history.Begin(&undo, "Change face");
    history.Preview([&] { doc.Model["meshes"][0]["weights"][0] = 1.f; });
    history.Commit();
    ASSERT_EQ(undo.GetUndoCount(), 1u);
    EXPECT_NE(preview.Render(doc, settings, "Face"), rest);
    undo.Undo();
    EXPECT_EQ(preview.Render(doc, settings, "Face"), rest);
    undo.Redo();
    EXPECT_EQ(refreshes, 2);
    EXPECT_EQ(doc.Model["meshes"][0]["weights"][0], 1.f);
    history.Begin(&undo, "Change duration");
    settings.Duration = 6.f;
    history.Commit();
    undo.Undo();
    EXPECT_EQ(settings.Duration, 3.f);
    history.Attach(doc, settings, {});
    undo.Redo();
    EXPECT_EQ(settings.Duration, 3.f);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, SculptSurvivesReopeningWithoutDoubling)
{
    auto doc = MakeStarterRig();
    doc.Model["asset"]["extras"]["luciaSculpt"].push_back({0.f, 1.54f, .153f, 0.f, 0.f, .025f, .05f, 0});
    auto baked = BakeStarter(doc, {});
    EXPECT_NE(baked.Binary, doc.Binary);
    const auto bytes = baked.Encode();
    CharacterDocument copy;
    std::string error;
    ASSERT_TRUE(copy.Open(bytes, error));
    StarterSettings settings;
    ASSERT_TRUE(ReadStarterSettings(copy, settings));
    EXPECT_EQ(BakeStarter(copy, settings).Encode(), bytes);
}

TEST(Humanoid, SceneToolsChangeTheRenderedCharacter)
{
    auto doc = MakeStarterRig();
    CharacterPreview preview;
    ASSERT_TRUE(preview.Load(doc));
    const auto studio = preview.Render(doc, {}, "Body");
    for (bool* option : {&preview.Clay, &preview.Wire, &preview.Rig, &preview.Markers,
                         &preview.Hair, &preview.Clothing, &preview.Perspective})
    {
        *option = !*option;
        EXPECT_NE(preview.Render(doc, {}, "Body"), studio);
        *option = !*option;
    }
    EXPECT_NE(preview.Render(doc, {}, "Face"), studio);
    EXPECT_TRUE(preview.Pick(300, 160));
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, MotionLibraryExportsReopenAndMoveThePreview)
{
    StarterSettings settings;
    auto doc = MakeStarterRig();
    CharacterPreview preview;
    ASSERT_TRUE(preview.Load(doc));
    for (const auto action : {Motion::Nod, Motion::Wave, Motion::Walk})
    {
        settings.Action = action;
        auto baked = BakeStarter(doc, settings);
        EXPECT_GT(baked.Model["animations"][0]["channels"].size(), 2u);
        CharacterDocument reopened;
        std::string error;
        ASSERT_TRUE(reopened.Open(baked.Encode(), error)) << error;
        StarterSettings restored;
        ASSERT_TRUE(ReadStarterSettings(reopened, restored));
        EXPECT_EQ(action, restored.Action);
        preview.Phase = 0;
        settings.Lift = settings.Sway = 0;
        const auto start = preview.Render(doc, settings, "Body");
        preview.Phase = 1.5f;
        EXPECT_NE(preview.Render(doc, settings, "Body"), start);
    }
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, ViewportFitsTheAvailableRectangleAndKeepsPickingCentered)
{
    auto doc = MakeStarterRig();
    CharacterPreview preview;
    ASSERT_TRUE(preview.Load(doc));
    for (const auto& [width, height] : {std::pair{1099, 652}, std::pair{420, 688}})
    {
        ASSERT_TRUE(preview.Resize(float(width), float(height)));
        EXPECT_FALSE(preview.Resize(float(width), float(height)));
        const auto& pixels = preview.Render(doc, {}, "Face");
        EXPECT_EQ(pixels.size(), size_t(width * height * 4));
        EXPECT_TRUE(preview.Pick(width / 2, height / 2));
        EXPECT_EQ(pixels[3], 255);
        EXPECT_EQ(pixels.back(), 255);
    }
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, EmbeddedColorAndMaskedPixelsAffectStudioPreview)
{
    auto doc = MakeStarterRig();
    CharacterPreview preview;
    ASSERT_TRUE(preview.Load(doc));
    const auto plain = preview.Render(doc, {}, "Face");
    const std::array<uint8, 4> red{255, 0, 0, 0};
    const auto png = Image::EncodePng(red, 1, 1);
    auto& model = doc.Model;
    auto& views = model["bufferViews"];
    views.push_back({{"buffer", 0}, {"byteOffset", doc.Binary.size() - 8}, {"byteLength", png.size()}});
    doc.Binary.append(reinterpret_cast<const char*>(png.data()), png.size());
    while (doc.Binary.size() % 4)
        doc.Binary.push_back(0);
    const auto length = static_cast<uint32>(doc.Binary.size() - 8);
    std::memcpy(doc.Binary.data(), &length, sizeof(length));
    model["buffers"][0]["byteLength"] = length;
    model["images"].push_back({{"bufferView", views.size() - 1}, {"mimeType", "image/png"}});
    model["textures"].push_back({{"source", 0}});
    for (auto& material : model["materials"])
        material["pbrMetallicRoughness"]["baseColorTexture"] = {{"index", 0}};
    ASSERT_TRUE(preview.Load(doc));
    const auto colored = preview.Render(doc, {}, "Face");
    EXPECT_TRUE(colored != plain);
    for (auto& material : model["materials"])
        material["alphaMode"] = "MASK";
    ASSERT_TRUE(preview.Load(doc));
    EXPECT_TRUE(preview.Render(doc, {}, "Face") != colored);
}
}

TEST(Humanoid, NeutralFaceUsesEyeSpaceAndLeavesNeckFixed)
{
    using namespace GameEngine::Humanoid;
    FaceShape shape;
    shape.Eyes = {0, 164, 10};
    const glm::vec3 tip(0, 161, 14);
    EXPECT_EQ(shape.Apply(tip), tip);
    shape.Weights[3] = 1.f;
    EXPECT_GT(shape.Apply(tip).z, tip.z);
    shape.Weights.fill(1.f);
    EXPECT_EQ(shape.Apply({0, 146, 3}), glm::vec3(0, 146, 3));
    EXPECT_EQ(shape.Apply({-6, 158, 11}).x, -shape.Apply({6, 158, 11}).x);
}

TEST(Humanoid, HeadFaceFrameDetectsBipedEyeRigAndDeformsFaceOnly)
{
    using namespace GameEngine::Humanoid;
    CharacterDocument doc;
    doc.Model = {
        {"meshes", nlohmann::json::array({{{"name", "Body"}}})},
        {"skins", nlohmann::json::array({{{"joints", nlohmann::json::array({0, 1, 2})}}})},
        {"nodes", nlohmann::json::array({
            {{"name", "Head"}, {"translation", {0.0, 0.8926, 0.0}}, {"children", {1, 2}}},
            {{"name", "L_Eye"}, {"translation", {0.043, 0.0312, -0.0215}}},
            {{"name", "R_Eye"}, {"translation", {0.043, 0.0312, 0.0215}}}
        })}
    };

    const auto detected = CharacterPreview::DetectHeadFaceFrame(doc);
    ASSERT_TRUE(detected.has_value());
    // Vertices are X-mirrored relative to raw glTF, so +X facing becomes -X in model space.
    EXPECT_NEAR(detected->Forward.x, -1.f, 1e-4f);
    EXPECT_NEAR(detected->UnitsPerCm, 0.043f / 6.4f, 1e-5f);

    HeadFaceFrame frame = *detected;
    frame.Shape.Weights[1] = 1.f; // Jaw width
    frame.Shape.Weights[3] = 1.f; // Nose length

    const glm::vec3 noseTip = frame.Eyes + frame.Forward * (4.f * frame.UnitsPerCm) - frame.Up * (2.8f * frame.UnitsPerCm);
    const glm::vec3 movedNose = frame.Apply(noseTip);
    EXPECT_GT(glm::dot(movedNose - noseTip, frame.Forward), 1e-4f);

    const glm::vec3 jawPoint = frame.Eyes + frame.Right * (5.f * frame.UnitsPerCm) - frame.Up * (6.f * frame.UnitsPerCm);
    const glm::vec3 movedJaw = frame.Apply(jawPoint);
    EXPECT_GT(glm::length(movedJaw - jawPoint), 1e-4f);

    const glm::vec3 torsoPoint(0.f, 0.50f, 0.f);
    EXPECT_EQ(frame.Apply(torsoPoint), torsoPoint);
}

TEST(Humanoid, HairSidecarUsesTheHairToggleAndSurvivesFaceEdits)
{
    using namespace GameEngine::Humanoid;
    CharacterPreview preview;
    CharacterDocument doc;
    auto read = [](const void*, size_t, void* context, ReceiveMesh receive) {
        const uint32_t indices[]{0, 1, 2};
        for (float x : {0.f, 0.f, 3.2f, -3.2f})
        {
            DnaVertex vertices[]{{x, 0, 0, 0, 0, 1, 0, 0}, {x + 1, 0, 0, 0, 0, 1, 1, 0},
                                 {x, 1, 0, 0, 0, 1, 0, 1}};
            if (!receive(context, vertices, 3, indices, 3))
                return false;
        }
        return true;
    };
    ASSERT_TRUE(preview.LoadFace(doc, read, {}));
    EXPECT_FALSE(preview.HasHairCards());
    EXPECT_FALSE(preview.LoadHair(doc, "invalid"));
    EXPECT_EQ(doc.Model["meshes"].size(), 4u);
    EXPECT_TRUE(preview.LoadHair(doc, MakeStarterRig().Encode()));
    EXPECT_TRUE(preview.HasHairCards());
    doc.Model["face"][0] = .5f;
    preview.Hair = false;
    EXPECT_FALSE(preview.Render(doc, {}, "Face").empty());
}

TEST(Humanoid, FaceTracksInterpolateAndRejectMismatchedSamples)
{
    using namespace GameEngine::Humanoid;
    FaceClip clip;
    EXPECT_FALSE(clip.Load({{"name","Blink"},{"fps",30},{"tracks",{{"a",{0,1}},{"b",{1}}}}}));
    ASSERT_TRUE(clip.Load({{"name","Blink"},{"fps",30},{"tracks",{{"a",{0,1,0}}}}}));
    EXPECT_NEAR(clip.Sample(1.f / 60)[0], .5f, 1.e-5f);
    EXPECT_NEAR(clip.Sample(2.f / 30)[0], 0.f, 1.e-5f);
}

TEST(Humanoid, StrandRootTracksTheMovingHeadAndRejectsTruncation)
{
    using namespace GameEngine::Humanoid;
    StrandGroom groom;
    std::string bytes("\x02\x00", 2);
    const float points[]{0, 0, 0, 0, 1, 0};
    bytes.append(reinterpret_cast<const char*>(points), sizeof(points));
    std::vector<glm::vec3> rest{{0, 0, 0}}, moved{{.6f, .8f, 0}};
    EXPECT_FALSE(groom.Load(bytes.substr(0, bytes.size() - 1), rest, false));
    ASSERT_TRUE(groom.Load(bytes, rest, false));
    ASSERT_TRUE(groom.Load(bytes, {{0, 0, 0}, {0, -42, 0}}, false));
    const auto root = groom.Root(0, rest);
    EXPECT_NEAR(glm::distance(groom.Root(0, moved) - root, moved[0]), 0.f, .0001f);
}

TEST(Humanoid, FitsTranslatedGroomAndSimulatesPinnedWindResponse)
{
    using namespace GameEngine::Humanoid;
    StrandGroom groom;
    std::string bytes;
    for (float x : {-7.f, 0.f, 7.f})
    {
        bytes.append("\x03\x00", 2);
        const float y = x == 0 ? 50.f : 46.f;
        const float points[]{x + 25, y, 0, x + 25, y - 10, 0, x + 25, y - 20, 0};
        bytes.append(reinterpret_cast<const char*>(points), sizeof(points));
    }
    const std::vector<glm::vec3> head{{-7, 6, 0}, {0, 10, 0}, {7, 6, 0}};
    ASSERT_TRUE(groom.Load(bytes, head, false, glm::vec3(0)));
    const auto root = groom.Root(1, head);
    EXPECT_LT(glm::distance(root, head[1]), .5f);
    groom.Wind = 1.f;
    for (int i = 0; i < 60; ++i)
        groom.Advance(1.f / 60, 0.f);
    EXPECT_EQ(groom.Root(1, head), root);
    EXPECT_GT(groom.Motion(1, 1.f).x, .1f);
    EXPECT_EQ(groom.Motion(1, 0.f), glm::vec3(0));
    groom.ResetMotion();
    EXPECT_EQ(groom.Motion(1, 1.f), glm::vec3(0));
}

TEST(Humanoid, BoundsExpressionWeightsAfterSamplingButKeepsSignedChannels)
{
    GameEngine::Humanoid::FaceClip clip;
    clip.Names = {"ctrl_expressions_mouthLipsStickyLPh3", "CTRL_expressions.eyeBlinkL", "neck_qx"};
    clip.Tracks = {{-1.94f, .4f}, {1.8f, .6f}, {-.4f, -.2f}};
    const auto sample = clip.Sample(.5f / clip.Rate);
    EXPECT_FLOAT_EQ(sample[0], 0.f);
    EXPECT_FLOAT_EQ(sample[1], 1.f);
    EXPECT_FLOAT_EQ(sample[2], -.3f);
}

TEST(Humanoid, SceneHairRespondsToWindAndHeadInertia)
{
    using namespace GameEngine::Humanoid;
    HairDynamics hair;
    float weights[HairChannels::Count]{1.f, .35f, .4f};
    for (int i = 0; i < 180; ++i)
        hair.Step(weights, 1.f / 60, 0, 0);
    EXPECT_GT(weights[HairChannels::Right], .2f);
    EXPECT_EQ(weights[HairChannels::Left], 0);
    weights[0] = -1;
    for (int i = 0; i < 180; ++i)
        hair.Step(weights, 1.f / 60, 0, 0);
    EXPECT_GT(weights[HairChannels::Left], .2f);
    EXPECT_EQ(weights[HairChannels::Right], 0);
    HairDynamics still;
    weights[0] = 0;
    still.Step(weights, 1.f / 60, 0, 0);
    still.Step(weights, 1.f / 60, .03f, 0);
    EXPECT_GT(weights[HairChannels::Left], 0.f);
}

TEST(Humanoid, ContactKeepsHairOutsideTemplesNeckAndShoulders)
{
    using namespace GameEngine::Humanoid;
    GroomContact contact{{0, 0, 0}, 1.f};
    const auto atTemple = contact.Resolve({9, 1, -7.5f}, {1, 1, -7.5f});
    EXPECT_GT(atTemple.x, 8.f);
    EXPECT_GT(contact.Resolve({7, -14, -6.5f}, {0, -14, -6.5f}).x, 5.8f);
    EXPECT_GT(contact.Resolve({8, -24, 2}, {8, -24, -10}).z, 4.f);
    EXPECT_LT(contact.Resolve({8, -24, -14}, {8, -24, 2}).z, -16.f);
}

TEST(Humanoid, SceneHairRoundTripsThroughGlbWithPinnedRoots)
{
    using namespace GameEngine;
    using namespace GameEngine::Humanoid;
    StrandGroom groom;
    std::string bytes("\x03\x00", 2);
    const float points[]{0, 0, 0, 0, -12, 0, 0, -26, 0};
    bytes.append(reinterpret_cast<const char*>(points), sizeof(points));
    ASSERT_TRUE(groom.Load(bytes, {{0, 0, 0}}, false));
    groom.Wind = -.6f;
    SceneHead scene;
    scene.Hair(groom, {}, false);
    auto glb = scene.Finish().Encode();
    ModelAsset asset(GUID::Generate(), "Hair.glb");
    ASSERT_TRUE(asset.LoadFromData({reinterpret_cast<const uint8*>(glb.data()), glb.size()}));
    ASSERT_EQ(asset.GetMeshCount(), 1u);
    const auto& mesh = asset.GetMesh(0);
    ASSERT_TRUE(HairChannels::Matches(mesh.MorphTargets));
    EXPECT_FLOAT_EQ(mesh.MorphTargetDefaultWeights[0], -.6f);
    Vector<Vertex> moved;
    float weights[HairChannels::Count]{0, 0, 0, 0, 1};
    ApplyMorphTargets(mesh, weights, HairChannels::Count, moved);
    ASSERT_EQ(moved.size(), 6u);
    EXPECT_FLOAT_EQ(moved.front().Position[0], mesh.Vertices.front().Position[0]);
    // Default glTF import mirrors X, including each morph displacement.
    EXPECT_NEAR(moved.back().Position[0] - mesh.Vertices.back().Position[0], -.07f, .0001f);
    auto targets = mesh.MorphTargets;
    targets[0].Name = "Other";
    EXPECT_FALSE(HairChannels::Matches(targets));
}

TEST(Humanoid, EmbeddedFaceImageDoesNotShiftFollowingMeshAccessors)
{
    using namespace GameEngine;
    using namespace GameEngine::Humanoid;
    SceneHead scene;
    Mesh mesh;
    mesh.Vertices.resize(3);
    mesh.Vertices[1].Position[0] = 10;
    mesh.Vertices[2].Position[1] = 10;
    mesh.Indices = {0, 1, 2};
    Image::Image8 pixel{{170, 105, 90, 255}, 1, 1, 4, true};
    scene.Surface(mesh, 0, {}, &pixel);
    scene.Surface(mesh, 1, {}, nullptr);
    const auto bytes = scene.Finish().Encode();
    ModelAsset asset(GUID::Generate(), "Portrait.glb");
    ASSERT_TRUE(asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()), bytes.size()}));
    ASSERT_EQ(asset.GetMeshCount(), 2u);
    EXPECT_NEAR(asset.GetMesh(1).Vertices[2].Position[1], .1f, .0001f);
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, GazeMovesBothIrisesAndCenterRestoresThePreview)
{
    auto doc = MakeStarterRig();
    CharacterPreview preview;
    preview.Starter = true;
    ASSERT_TRUE(preview.Load(doc));
    preview.Resize(480, 360);
    const auto center = preview.Render(doc, {}, "Eyes");
    preview.Gaze = {.8f, -.3f};
    const auto moved = preview.Render(doc, {}, "Eyes");
    for (int side = 0; side < 2; ++side)
    {
        int changed = 0;
        for (int y = 0; y < preview.Height; ++y)
            for (int x = side * preview.Width / 2; x < (side + 1) * preview.Width / 2; ++x)
            {
                const auto k = 4 * (y * preview.Width + x);
                changed += moved[k] != center[k];
            }
        EXPECT_GT(changed, 20);
    }
    preview.Gaze = {};
    EXPECT_EQ(center, preview.Render(doc, {}, "Eyes"));
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, StarterPoseStrengthAndCorrectives)
{
    for (const auto& pose : Poses)
        EXPECT_EQ(pose.Rotation("LeftUpperArm", 0, true), glm::quat(1, 0, 0, 0));
    const auto& squat = Poses[6];
    EXPECT_GT(squat.Rotation("RightLowerLeg", 1, true).x, .5f);
    EXPECT_LT(squat.Rotation("RightFoot", 1, true).x, 0.f);
    EXPECT_EQ(squat.Rotation("RightFoot", 1, false).x, 0.f);
    EXPECT_LT(Poses[0].Rotation("LeftUpperArm", 1, true).z, 0.f);
}

TEST(Humanoid, FabricReportsActualEdgeGrowthAndBodyContact)
{
    FabricInspection fit;
    const std::array<glm::vec3, 3> rest{{{0, 1.14f, 0}, {.1f, 1.14f, 0}, {0, 1.24f, 0}}};
    auto stretched = rest;
    stretched[1].x *= 1.2f;
    fit.Inspect(rest, stretched, {});
    EXPECT_NEAR(fit.Peak, .2f, .0001f);
    EXPECT_EQ(fit.Contacts, 1);
    EXPECT_EQ(fit.Faces, 1);
    EXPECT_FALSE(FabricInspection::Touches({1, 2, 1}));
    EXPECT_EQ(FabricInspection::Garment("Right sleeve"), FabricInspection::Garment("Jacket"));
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, SkeletonTargetsFollowPoseAndStayOffOtherPages)
{
    auto doc = MakeStarterRig();
    CharacterPreview preview;
    ASSERT_TRUE(preview.Load(doc));
    preview.Resize(480, 480);
    preview.Skeleton = true;
    preview.Render(doc, {}, "Pose");
    const auto rest = preview.Joints;
    ASSERT_FALSE(rest.empty());
    for (const auto& target : rest)
    {
        auto& node = doc.Model["nodes"].at(target.Node);
        const auto rotation = Poses[0].Rotation(node.at("name").get<std::string>(), 1, true);
        node["rotation"] = {rotation.x, rotation.y, rotation.z, rotation.w};
    }
    preview.Render(doc, {}, "Pose");
    ASSERT_EQ(rest.size(), preview.Joints.size());
    size_t moved = 0;
    for (size_t i = 0; i < rest.size(); ++i)
        moved += glm::distance(rest[i].Center, preview.Joints[i].Center) > 10.f;
    EXPECT_GT(moved, 2u);
    for (const auto& target : preview.Joints)
    {
        if (doc.Model["nodes"][target.Node]["name"] != "LeftLowerArm")
            continue;
        const auto part = preview.Part(int(target.Center.x), int(target.Center.y));
        ASSERT_TRUE(part);
        const auto name = doc.Model["meshes"][*part]["name"];
        EXPECT_TRUE(name == "Left sleeve" || name == "Left forearm") << name;
    }
    preview.Render(doc, {}, "Body");
    EXPECT_TRUE(preview.Joints.empty());
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, PosedSurfaceAndMeasurementsFollowTheVisibleCharacter)
{
    auto doc = MakeStarterRig();
    CharacterPreview preview;
    ASSERT_TRUE(preview.Load(doc));
    preview.Resize(480, 480);
    const auto rest = preview.SurfaceObj(doc, {});
    EXPECT_NE(rest.find("o Scarf\n"), std::string::npos);
    EXPECT_NE(rest.find("\nf "), std::string::npos);
    preview.Fabric.Visible[0] = false;
    EXPECT_EQ(preview.SurfaceObj(doc, {}).find("o Scarf\n"), std::string::npos);
    preview.Fabric.Visible[0] = true;
    doc.Model["meshes"][0]["weights"][0] = .8f;
    EXPECT_NE(preview.SurfaceObj(doc, {}), rest);
    EXPECT_NE(preview.MeasurementCsv(doc, {}).find("Face,"), std::string::npos);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, ClipAssemblyDrivesMultipleBonesAndRetainsTheOriginal)
{
    auto doc = MakeStarterRig();
    auto output = RigTools::AddClips(doc, {false, true, true, true}, 2.f);
    ASSERT_EQ(output.Model["animations"].size(), 4u);
    EXPECT_EQ(output.Model["animations"][1]["name"], "Nod");
    EXPECT_GE(output.Model["animations"][3]["channels"].size(), 6u);
    CharacterDocument loaded;
    std::string error;
    ASSERT_TRUE(loaded.Open(output.Encode(), error)) << error;
    EXPECT_EQ(doc.Model["animations"].size(), 1u);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, FitsSkeletonOnlyToUnboundBakedGeometry)
{
    auto doc = MakeStarterRig();
    EXPECT_TRUE(RigTools::Bind(doc).Binary.empty());
    doc.Model.erase("skins");
    doc.Model.erase("animations");
    doc.Model["nodes"] = nlohmann::json::array();
    auto& roots = doc.Model["scenes"][0]["nodes"];
    roots.clear();
    for (auto& mesh : doc.Model["meshes"])
    {
        const auto id = roots.size();
        roots.push_back(id);
        doc.Model["nodes"].push_back({{"mesh", id}});
        auto& fields = mesh["primitives"][0]["attributes"];
        fields.erase("JOINTS_0");
        fields.erase("WEIGHTS_0");
    }
    auto bound = RigTools::Bind(doc);
    ASSERT_EQ(bound.Model["skins"][0]["joints"].size(), 20u);
    CharacterDocument loaded;
    std::string error;
    ASSERT_TRUE(loaded.Open(bound.Encode(), error)) << error;
    EXPECT_TRUE(loaded.Model.at("nodes")[0].contains("skin"));
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, BrushedGroomExportsTintCombAndTrimWithFixedRoots)
{
    StrandGroom groom;
    std::string bytes("\x03\x00", 2);
    const float points[]{0,0,0, 0,-10,0, 0,-20,0};
    bytes.append(reinterpret_cast<const char*>(points), sizeof(points));
    ASSERT_TRUE(groom.Load(bytes, {{0,0,0}}, false));
    groom.SetEdits(nlohmann::json::array({{0, 2.f, 0.f, 0.f, .5f, 0xffc04020u}}));
    std::vector<glm::vec3> edited;
    groom.Ribbons([&](bool, float, glm::vec3 point, glm::vec3, glm::vec3, uint32_t tint) {
        EXPECT_EQ(tint, 0xffc04020u);
        edited.push_back(point);
    });
    ASSERT_GE(edited.size(), 2u);
    EXPECT_EQ(edited.front(), glm::vec3(0));
    EXPECT_EQ(edited.back(), glm::vec3(2,-10,0));
    SceneHead scene;
    scene.Hair(groom, {}, false);
    auto doc = scene.Finish();
    ASSERT_TRUE(doc.Model.contains("images"));
    std::string error;
    CharacterDocument loaded;
    EXPECT_TRUE(loaded.Open(doc.Encode(), error)) << error;
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, BeltDyeIsIndependentAndLegacyStartersStillOpen)
{
    StarterSettings settings;
    settings.Detailed = false;
    auto doc = MakeStarterRig(settings);
    auto& materials = doc.Model["materials"];
    ASSERT_EQ(materials.back()["name"], "Belt");
    for (auto& mesh : doc.Model["meshes"])
        if (mesh["name"] == "Belt")
        {
            auto& slot = mesh["primitives"][0]["material"];
            ASSERT_EQ(slot, materials.size() - 1);
            slot = 4;
        }
    materials.erase(materials.end() - 1);
    ASSERT_TRUE(ReadStarterSettings(doc, settings));
    EXPECT_EQ(doc.Model["materials"].size(), 10u);
}

TEST(Humanoid, PatternFrontBackAndLayerClearanceSurviveStarterBake)
{
    StarterSettings settings;
    settings.Skirt = true;
    auto doc = MakeStarterRig(settings);
    Tailoring pattern;
    pattern.Panels[4][0].Hem = .22f;
    pattern.Panels[4][1].Hem = -.1f;
    const auto front = pattern.Fit(4, {0,.615f,.24f});
    const auto back = pattern.Fit(4, {0,.615f,-.24f});
    EXPECT_GT(front.z, .27f);
    EXPECT_LT(std::abs(back.z), .23f);
    pattern.Store(doc.Model);
    auto output = BakeStarter(doc, settings);
    EXPECT_NE(output.Binary, MakeStarterRig(settings).Binary);
    ASSERT_TRUE(ReadStarterSettings(output, settings));
    EXPECT_FLOAT_EQ(Tailoring::Read(output.Model).Panels[4][0].Hem, .22f);
}

TEST(Humanoid, ClothLoopPinsTheWaistAndRespondsToFabric)
{
    Tailoring fit;
    DrapedCloth cloth;
    cloth.Solve(fit, 4, .7f);
    const glm::vec3 waist(.22f,.895f,0), hem(.304f,.615f,0);
    EXPECT_LT(glm::distance(cloth.Sample(waist, 0), waist), .00001f);
    EXPECT_GT(glm::distance(cloth.Sample(hem, 0), cloth.Sample(hem, 1.5f)), .001f);
    EXPECT_LT(glm::distance(cloth.Sample(hem, 0), cloth.Sample(hem, 6.283185f)), .0001f);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, DigitDetailsFollowMotionAndPersistWithPalette)
{
    StarterSettings settings;
    auto doc = MakeStarterRig(settings);
    size_t nails = 0;
    for (auto& mesh : doc.Model["meshes"])
        if (mesh["name"].get<std::string>().ends_with(" nail"))
            ++nails;
    ASSERT_EQ(nails, 20u);
    auto& extras = doc.Model["asset"]["extras"];
    extras["palette"] = {0xff112233u};
    extras["digits"] = {.4f, .8f, .5f};
    auto baked = BakeStarter(doc, settings);
    EXPECT_NE(baked.Binary, doc.Binary);
    ASSERT_TRUE(ReadStarterSettings(baked, settings));
    EXPECT_EQ(baked.Model["asset"]["extras"]["palette"], extras["palette"]);
    CharacterPreview preview;
    preview.Starter = true;
    ASSERT_TRUE(preview.Load(doc));
    preview.Resize(480, 360);
    const auto hand = preview.Render(doc, settings, "Hands");
    preview.Guide = true;
    EXPECT_NE(hand, preview.Render(doc, settings, "Hands"));
    const auto front = preview.Render(doc, settings, "Face");
    preview.Illustrated = true;
    const auto ink = preview.Render(doc, settings, "Face");
    EXPECT_NE(front, ink);
    EXPECT_GT(preview.InkPixels, 0u);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, ExportPreservesScreenSideAndEyeAim)
{
    auto doc = MakeStarterRig();
    auto& extras = doc.Model["asset"]["extras"];
    extras["gaze"] = {.75f, -.3f};
    extras["luciaSculpt"] = {{.13f, 1.56f, .08f, .025f, 0, 0, .08f, 0}};
    auto output = BakeStarter(doc, {});
    output.Model["asset"]["extras"].erase("luciaSculpt");
    CharacterPreview preview, baked;
    preview.Starter = baked.Starter = true;
    ASSERT_TRUE(preview.Load(doc));
    ASSERT_TRUE(baked.Load(output));
    preview.Gaze = {.75f, -.3f};
    EXPECT_EQ(preview.Render(doc, {}, "Face"), baked.Render(output, {}, "Face"));
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, BrushSmoothsLocalDisplacementAndViewsRetainRegistration)
{
    std::vector<SculptStroke> edits{{{0,0,0},{.1f,0,0},.2f,false}};
    const auto outside = SculptPoint({.15f,0,0}, edits);
    edits.push_back({{0,0,0},{},.1f,false,true});
    EXPECT_LT(SculptPoint({}, edits).x, .1f);
    EXPECT_GT(SculptPoint({}, edits).x, 0.f);
    EXPECT_EQ(outside, SculptPoint({.15f,0,0}, edits));
    CharacterPreview preview;
    preview.Drawing().Scale = 1.7f;
    preview.SelectDrawing(1);
    EXPECT_FLOAT_EQ(preview.Drawing().Scale, 1.f);
    EXPECT_FLOAT_EQ(preview.Yaw, 45.f);
    preview.SelectDrawing(0);
    EXPECT_FLOAT_EQ(preview.Drawing().Scale, 1.7f);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, ContactSeparatesDifferentGarmentsAndStrands)
{
    LayerContact layers;
    layers.Add(0, {-.04f,.99f,.2f},{.04f,.99f,.2f},{0,1.04f,.2f});
    const glm::vec3 p(0,1,.199f);
    EXPECT_EQ(layers.Resolve(0,p,.005f), p);
    EXPECT_NEAR(layers.Resolve(1,p,.005f).z, .205f, .0001f);
    StrandContact hair;
    const glm::vec3 point(0,-5,2);
    EXPECT_EQ(hair.Resolve(0, point), point);
    EXPECT_GT(glm::distance(point, hair.Resolve(1,point)), .001f);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, CorrectiveFadesAwayFromExamplePoseAndReopens)
{
    auto doc = MakeStarterRig();
    auto& extras = doc.Model["asset"]["extras"];
    extras["luciaSculpt"] = {{0.f,1.56f,.15f,.01f,0.f,0.f,.06f,0}};
    ASSERT_TRUE(CaptureCorrective(doc));
    EXPECT_NEAR(Strokes(doc).front().Delta.x, .01f, .0001f);
    doc.Model["nodes"][1]["rotation"] = {1,0,0,0};
    EXPECT_LT(Strokes(doc).front().Delta.x, .00001f);
    auto saved = BakeStarter(doc, {});
    StarterSettings settings;
    ASSERT_TRUE(ReadStarterSettings(saved, settings));
    EXPECT_LT(Strokes(saved).front().Delta.x, .00001f);
    saved.Model["nodes"][1].erase("rotation");
    EXPECT_NEAR(Strokes(saved).front().Delta.x, .01f, .0001f);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, WardrobeChangePreservesEditsAcrossUndoAndStitchesSurviveSave)
{
    StarterSettings settings;
    auto doc = MakeStarterRig(settings);
    doc.Model["meshes"][0]["weights"][0] = .42f;
    doc.Model["materials"].back()["pbrMetallicRoughness"]["roughnessFactor"] = .9f;
    const auto original = doc.Encode();
    Editor::UndoRedoService undo;
    AuthoringHistory history;
    history.Attach(doc, settings, {});
    history.Begin(&undo, "Add skirt");
    SetSkirt(doc, settings, true);
    history.Commit();
    EXPECT_EQ(doc.Model["meshes"].back()["name"], "Skirt");
    EXPECT_EQ(doc.Model["meshes"][0]["weights"][0], .42f);
    EXPECT_EQ(doc.Model["materials"].back()["pbrMetallicRoughness"]["roughnessFactor"], .9f);
    undo.Undo();
    EXPECT_EQ(doc.Encode(), original);
    undo.Redo();
    ASSERT_TRUE(settings.Skirt);
    Tailoring pattern;
    pattern.Stitches.push_back({4,2,0.f,.5f,1.f});
    EXPECT_NEAR(pattern.Fit(4, {0,.895f,.153f}).y, .9f, .0001f);
    pattern.Store(doc.Model);
    auto output = BakeStarter(doc, settings);
    ASSERT_TRUE(ReadStarterSettings(output, settings));
    EXPECT_EQ(Tailoring::Read(output.Model).Stitches, pattern.Stitches);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, FootCameraShowsBothFeetAndVisibleExportOmitsHiddenMeshes)
{
    StarterSettings settings;
    auto doc = MakeStarterRig(settings);
    CharacterPreview preview;
    ASSERT_TRUE(preview.Load(doc));
    preview.Resize(480, 360);
    preview.Render(doc, settings, "Feet");
    bool left = false, right = false;
    for (int y = 0; y < 360; y += 6)
        for (int x = 0; x < 480; x += 6)
            if (auto id = preview.Part(x,y))
            {
                const auto name = doc.Model["meshes"][*id]["name"].get<std::string>();
                ASSERT_TRUE(name.ends_with("foot") || name.find("toe ") != std::string::npos) << name;
                left |= name.starts_with("Left ");
                right |= name.starts_with("Right ");
            }
    EXPECT_TRUE(left && right);
    preview.Fabric.Visible[2] = false;
    auto output = preview.VisibleRig(BakeStarter(doc, settings));
    for (const auto& mesh : output.Model["meshes"])
    {
        const auto name = mesh["name"].get<std::string>();
        EXPECT_NE(name, "Belt");
        EXPECT_FALSE(name.ends_with(" nail") && name.find("toe ") != std::string::npos);
    }
    EXPECT_TRUE(preview.Load(output));
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, FaceProjectRestoresControlsWithoutSourceAssets)
{
    CharacterDocument doc;
    doc.Binary = "Private DNA source";
    CharacterPreview view;
    view.Face.emplace();
    view.ScalpSource = "Private hair source";
    doc.Model["face"] = view.Face->Weights;
    doc.Model["face"][0] = .55f;
    view.Gaze = {.2f,.4f};
    view.Scalp.Wind = -.4f;
    const auto data = view.FaceProject(doc);
    EXPECT_EQ(data.find("Private"), std::string::npos);
    doc.Model["face"][0] = 0.f;
    view.Gaze = {};
    view.Scalp.Wind = 0;
    doc.Binary += "x";
    EXPECT_FALSE(view.RestoreFaceProject(doc, data));
    EXPECT_EQ(doc.Model["face"][0], 0);
    doc.Binary.pop_back();
    ASSERT_TRUE(view.RestoreFaceProject(doc, data));
    EXPECT_FLOAT_EQ(doc.Model["face"][0].get<float>(), .55f);
    EXPECT_FLOAT_EQ(view.Gaze.y, .4f);
    EXPECT_FLOAT_EQ(view.Scalp.Wind, -.4f);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, DigitProfileMovesOnlyTheSelectedFingerAndItsPlate)
{
    auto doc = MakeStarterRig();
    const auto& model = doc.Model;
    const glm::vec3 tip(.855f,1.27f,-.039f);
    const glm::vec3 plate(.848f,1.278f,-.039f);
    const auto before = DigitDetail(model,"Left finger 1 nail").Apply(plate);
    doc.Model["asset"]["extras"]["profiles"]["Left finger 1"] = {1.f,0.f,.2f,.4f,.7f,0.f,.2f,.2f};
    const auto moved = DigitDetail(model,"Left finger 1").Apply(tip);
    const auto nail = DigitDetail(model,"Left finger 1 nail").Apply(plate);
    EXPECT_LT(moved.y,tip.y);
    EXPECT_LT(nail.y,before.y);
    EXPECT_EQ(DigitDetail(model,"Right finger 1").Apply(tip),tip);
    auto saved = BakeStarter(doc, {});
    StarterSettings settings;
    ASSERT_TRUE(ReadStarterSettings(saved, settings));
    EXPECT_EQ(saved.Model["asset"]["extras"]["profiles"],model["asset"]["extras"]["profiles"]);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, ReferenceSetIncludesPixelsAndIndependentAlignment)
{
    CharacterPreview preview, loaded;
    preview.SelectDrawing(3);
    auto& back = preview.Drawing();
    back.Photo = {{12, 45, 80, 255}, 1, 1, 4, true};
    back.Scale = 2.5f;
    back.Offset = {.1f,.2f};
    const auto saved = preview.SaveDrawings();
    ASSERT_TRUE(loaded.LoadDrawings(saved));
    EXPECT_EQ(loaded.DrawingIndex, 3);
    EXPECT_EQ(loaded.Drawing().Photo.Pixels, back.Photo.Pixels);
    EXPECT_EQ(loaded.Drawing().Scale, back.Scale);
    EXPECT_EQ(loaded.Drawing().Offset, back.Offset);
    EXPECT_FALSE(loaded.LoadDrawings(nlohmann::json::array()));
    EXPECT_EQ(loaded.Drawing().Photo.Pixels, back.Photo.Pixels);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, ClearingSmoothingKeepsCorrectiveIndices)
{
    auto doc = MakeStarterRig();
    auto& extras = doc.Model["asset"]["extras"];
    extras["luciaSculpt"] = {{0,0,0,.1f,0,0,.2f,0},{0,0,0,0,0,0,.1f,0,.4f},{0,0,0,0,.1f,0,.2f,0}};
    ASSERT_TRUE(CaptureCorrective(doc));
    EXPECT_LT(SculptPoint({}, Strokes(doc)).x,.1f);
    ClearSmoothing(doc);
    EXPECT_EQ(Strokes(doc).size(),2u);
    EXPECT_TRUE(extras["correctives"].contains("1"));
    EXPECT_FALSE(extras["correctives"].contains("2"));
    EXPECT_FLOAT_EQ(SculptPoint({},Strokes(doc)).x,.1f);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, ToeAndPlateTrackFootLength)
{
    auto doc = MakeStarterRig();
    auto& model = doc.Model;
    const glm::vec3 p(.05f,.06f,.186f);
    const auto rest = DigitDetail(model,"Left toe 1").Apply(p);
    for (auto& mesh : model["meshes"])
        if (mesh["name"] == "Left foot")
            mesh["weights"][0] = 1.f;
    const auto moved = DigitDetail(model,"Left toe 1").Apply(p);
    const auto nail = DigitDetail(model,"Left toe 1 nail").Apply(p);
    EXPECT_NEAR(moved.z-rest.z,.08f,.0001f);
    EXPECT_NEAR(nail.z,moved.z,.0001f);
    EXPECT_EQ(DigitDetail(model,"Right toe 1").Apply(p),rest);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, SweptLayerStopsFastCrossingsAndKeepsTangentialTravel)
{
    LayerContact layers;
    layers.Add(0, {-.2f,0,.2f},{.2f,0,.2f},{0,.4f,.2f});
    auto p = layers.Sweep(1,{0,.1f,.4f},{.05f,.1f,.02f},.005f);
    EXPECT_NEAR(p.z,.205f,.0001f);
    EXPECT_NEAR(p.x,.05f,.0001f);
    EXPECT_FLOAT_EQ(layers.Sweep(1,{1,.1f,.4f},{1,.1f,.02f},.005f).z,.02f);
}

TEST(Humanoid, DrawingsDriveShapeAndPose)
{
    CharacterPreview preview;
    auto& image = preview.Drawing().Photo;
    image.Width = image.Height = 100;
    image.Valid = true;
    image.Channels = 4;
    image.Pixels.resize(40000);
    for (int y = 0; y < 100; ++y)
        for (int x = 33; x < 67; ++x)
            image.Pixels[(y*100+x)*4+3] = 255;
    auto doc = MakeStarterRig();
    ASSERT_TRUE(preview.Reconstruct(doc,true));
    EXPECT_GT(doc.Model["meshes"][0]["weights"][0].get<float>(),.5f);
    EXPECT_TRUE(doc.Model["nodes"][7].contains("rotation"));
    const auto nodes = doc.Model["nodes"];
    ASSERT_TRUE(preview.Reconstruct(doc,false));
    EXPECT_EQ(nodes,doc.Model["nodes"]);
}

TEST(Humanoid, ConcaveCutRebuildsSkinnedGeometryAndRoundTrips)
{
    StarterSettings settings;
    settings.Skirt = true;
    auto doc = MakeStarterRig(settings);
    const auto original = doc.Binary;
    Tailoring pattern;
    pattern.Cuts[4][0] = {{0,0},{1,0},{1,1},{.5f,.5f},{0,1}};
    ASSERT_TRUE(pattern.ValidCut(4,0));
    pattern.Store(doc.Model);
    RebuildPanels(doc, settings);
    EXPECT_NE(doc.Binary, original);
    auto baked = BakeStarter(doc,settings);
    CharacterDocument loaded;
    std::string error;
    ASSERT_TRUE(loaded.Open(baked.Encode(),error)) << error;
    ASSERT_TRUE(ReadStarterSettings(loaded,settings));
    EXPECT_EQ(loaded.Binary,doc.Binary);
    pattern.Cuts[4][0] = {{0,0},{1,1},{0,1},{1,0}};
    EXPECT_FALSE(pattern.ValidCut(4,0));
}

TEST(Humanoid, SceneHeadBindsToBodyWithoutDiscardingAnimation)
{
    auto body = MakeStarterRig();
    SceneHead scene;
    Mesh mesh;
    mesh.Vertices.resize(3);
    mesh.Vertices[1].Position[0] = 10;
    mesh.Vertices[2].Position[1] = 10;
    mesh.Indices = {0,1,2};
    ASSERT_TRUE(scene.BindHead(body,{}));
    scene.Surface(mesh,0,{},nullptr);
    const auto count = body.Model["meshes"].size();
    body = scene.Finish();
    EXPECT_EQ(body.Model["meshes"].size(),count+1);
    EXPECT_EQ(body.Model["nodes"].back()["skin"],0);
    CharacterDocument loaded;
    std::string error;
    ASSERT_TRUE(loaded.Open(body.Encode(),error)) << error;
    EXPECT_EQ(loaded.Model["animations"].size(),1u);
    EXPECT_FALSE(SceneHead{}.BindHead({},{}));
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, NeighboringHairCellsAndMovingClothSeparate)
{
    StrandContact hair;
    const auto a = hair.Resolve(0,{.124f,0,0});
    const auto b = hair.Resolve(1,{.126f,0,0});
    EXPECT_NEAR(glm::distance(a,b),.045f,.0001f);
    LayerContact layers;
    layers.Add(0,{-.2f,0,.4f},{.2f,0,.4f},{0,.4f,.4f},{0,0,.3f});
    const glm::vec3 still(0,.1f,.2f);
    EXPECT_NEAR(layers.Sweep(1,still,still,.005f).z,.405f,.0001f);
}

TEST(Humanoid, DrawingProfileAndBackCanFitIndependently)
{
    CharacterPreview preview;
    auto doc = MakeStarterRig();
    const auto nodes = doc.Model["nodes"];
    EXPECT_FALSE(preview.Reconstruct(doc,true));
    for (int view : {2,3})
    {
        auto& image = preview.Drawings[view].Photo;
        image.Width = image.Height = 64;
        image.Valid = true;
        image.Channels = 4;
        image.Pixels.resize(64*64*4);
        for (int y = 0; y < 64; ++y)
            for (int x = 20; x < 44; ++x)
                image.Pixels[(y*64+x)*4+3] = 255;
        ASSERT_TRUE(preview.Reconstruct(doc,false));
        EXPECT_EQ(doc.Model["nodes"],nodes);
        if (view == 2)
            EXPECT_GT(doc.Model["meshes"][1]["weights"][0].get<float>(),0.f);
        else
            EXPECT_GT(doc.Model["meshes"][0]["weights"][0].get<float>(),0.f);
        image = {};
    }
}

TEST(Humanoid, CustomCutAndSimulatedLayersRenderAndClear)
{
    StarterSettings settings;
    settings.Skirt = true;
    auto doc = MakeStarterRig(settings);
    const auto original = doc.Binary;
    Tailoring pattern;
    for (auto& pair : pattern.Cuts)
        pair[0] = {{0,0},{1,0},{.85f,.97f},{.33f,.6f},{0,.99f}};
    pattern.Store(doc.Model);
    RebuildPanels(doc,settings);
    CharacterPreview view;
    ASSERT_TRUE(view.Load(doc));
    view.SimulateCloth = true;
    auto before = view.Render(doc,settings,"Clothing");
    view.ClothPhase = 1.f;
    EXPECT_NE(view.Render(doc,settings,"Clothing"),before);
    CharacterDocument loaded;
    std::string error;
    ASSERT_TRUE(loaded.Open(BakeStarter(doc,settings).Encode(),error)) << error;
    ASSERT_TRUE(ReadStarterSettings(loaded,settings));
    Tailoring{}.Store(loaded.Model);
    RebuildPanels(loaded,settings);
    EXPECT_EQ(loaded.Binary,original);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, ManualDrawingHeightAndProfilePoseStayInProject)
{
    CharacterPreview preview, loaded;
    preview.SelectDrawing(2);
    auto& d = preview.Drawing();
    d.Photo = {{12,45,80,255},1,1,4,true};
    d.Crown = .15f;
    d.Floor = .85f;
    preview.CalibrateDrawings = false;
    preview.ProfileArms = true;
    const auto saved = preview.SaveDrawings();
    ASSERT_TRUE(loaded.LoadDrawings(saved));
    EXPECT_FLOAT_EQ(loaded.Drawing().Crown,d.Crown);
    EXPECT_FLOAT_EQ(loaded.Drawing().Floor,d.Floor);
    EXPECT_FALSE(loaded.CalibrateDrawings);
    EXPECT_TRUE(loaded.ProfileArms);
    auto bad = saved;
    bad["views"][2]["floor"] = .1f;
    EXPECT_FALSE(loaded.LoadDrawings(bad));
    EXPECT_FLOAT_EQ(loaded.Drawing().Floor,d.Floor);
}

TEST(Humanoid, RiggedExportKeepsDrapeWithSkinAndClips)
{
    StarterSettings settings;
    settings.Skirt = true;
    auto doc = MakeStarterRig(settings);
    CharacterPreview preview;
    ASSERT_TRUE(preview.Load(doc));
    const auto rest = preview.VisibleRig(BakeStarter(doc,settings));
    preview.SimulateCloth = true;
    preview.ClothPhase = .7f;
    preview.Render(doc,settings,"Clothing");
    auto fitted = preview.VisibleRig(BakeStarter(doc,settings));
    EXPECT_TRUE(fitted.Binary != rest.Binary);
    CharacterDocument loaded;
    std::string error;
    ASSERT_TRUE(loaded.Open(fitted.Encode(),error)) << error;
    EXPECT_EQ(loaded.Model.at("skins"),rest.Model.at("skins"));
    EXPECT_EQ(loaded.Model.at("animations"),rest.Model.at("animations"));
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, PairedCutEdgesMeetAtCorrespondingPoints)
{
    Tailoring pattern;
    pattern.Cuts[4][0] = {{.1f,0},{.9f,0},{1,1},{0,1}};
    pattern.Cuts[4][1] = {{.95f,.2f},{.1f,0},{0,1},{.8f,.9f}};
    pattern.Join[4].push_back({1,3});
    const auto front = pattern.JoinedPoint(4,0,{.925f,.25f});
    const auto back = pattern.JoinedPoint(4,1,{.9125f,.375f});
    EXPECT_LT(glm::distance(front,back),.00001f);
    EXPECT_GT(front.x,.2f);
    EXPECT_EQ(pattern.JoinedPoint(4,0,{.5f,.5f}),Tailoring{}.JoinedPoint(4,0,{.5f,.5f}));
    StarterSettings settings;
    settings.Skirt = true;
    auto doc = MakeStarterRig(settings);
    pattern.Store(doc.Model);
    RebuildPanels(doc,settings);
    auto baked = BakeStarter(doc,settings);
    ASSERT_TRUE(ReadStarterSettings(baked,settings));
    EXPECT_EQ(Tailoring::Read(baked.Model).Join,pattern.Join);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, FacialClipDrivesImportedRuntimeMorphWeights)
{
    SceneHead scene;
    Mesh mesh;
    mesh.Vertices.resize(3);
    mesh.Vertices[1].Position[0] = 1;
    mesh.Vertices[2].Position[1] = 1;
    mesh.Indices = {0,1,2};
    for (size_t i = 0; i < 4; ++i)
        scene.Surface(mesh,i,{},nullptr);
    FaceClip clip;
    ASSERT_TRUE(clip.Load({{"name","Blink"},{"fps",10},{"tracks",{{"a",{0,1,0}}}}}));
    auto sample = [](void*, const char* const*, const float* values, size_t, void* context, ReceivePose receive) {
        const DnaPoint points[] = {{0,0,0},{1,0,0},{0,1+values[0],0}};
        for (size_t i = 0; i < 4; ++i)
            if (!receive(context,i,points,3))
                return false;
        return true;
    };
    ASSERT_TRUE(scene.Animate(clip,&scene,sample,{}));
    const auto bytes = scene.Finish().Encode();
    ModelAsset asset(GUID::Generate(),"Expression.glb");
    ASSERT_TRUE(asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()),bytes.size()}));
    ASSERT_EQ(asset.GetEmbeddedClipGuids().size(),1u);
    EXPECT_NE(asset.GetSkeletonId(),0u);
    EXPECT_TRUE(asset.GetMesh(0).IsSkinned());
    auto& store = Engine::Renderer::ClipStore::Instance();
    const auto animation = store.Get(store.GetIndexIfPresent(asset.GetEmbeddedClipGuids()[0]));
    ASSERT_TRUE(animation);
    auto data = animation->GetRuntimeData();
    ASSERT_TRUE(data);
    for (const auto& part : asset.GetMeshes())
    {
        Components::MorphTargetWeights weights;
        weights.weightCount = uint32(part.MorphTargets.size());
        ASSERT_TRUE(Engine::Renderer::SampleMorphWeights(*data,.1f,part,weights));
        Vector<Vertex> moved;
        ApplyMorphTargets(part,weights.weights,weights.weightCount,moved);
        EXPECT_NEAR(moved[2].Position[1],.02f,.00001f);
        ASSERT_TRUE(Engine::Renderer::SampleMorphWeights(*data,.15f,part,weights));
        ApplyMorphTargets(part,weights.weights,weights.weightCount,moved);
        EXPECT_NEAR(moved[2].Position[1],.015f,.00001f);
    }
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, LongExpressionClipRetainsSingleFrameBlink)
{
    FaceClip clip;
    clip.Names = {"blink"};
    clip.Tracks.emplace_back(300,0.f);
    clip.Tracks[0][91] = 1.f;
    auto keys = clip.KeyFrames(64);
    EXPECT_EQ(keys.front(),0u);
    EXPECT_EQ(keys.back(),299u);
    EXPECT_TRUE(std::ranges::find(keys,91u) != keys.end());
    EXPECT_LE(keys.size(),64u);
}

TEST(Humanoid, TwoLinkDrawingFitDetectsRaisedForearmAndIgnoresStrayMarks)
{
    CharacterPreview preview;
    auto& image = preview.Drawing().Photo;
    image.Width = image.Height = 200;
    image.Valid = true;
    image.Channels = 4;
    image.Pixels.resize(200*200*4);
    auto fill = [&](int x0,int y0,int x1,int y1) {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                image.Pixels[(y*200+x)*4+3] = 255;
    };
    fill(83,10,117,189);
    fill(116,51,155,66);
    fill(144,26,156,62);
    fill(199,55,199,55);
    auto doc = MakeStarterRig();
    ASSERT_TRUE(preview.Reconstruct(doc,true));
    const auto& nodes = doc.Model.at("nodes");
    auto find = [&](std::string_view name) {
        for (const auto& node : nodes)
            if (node.at("name").get_ref<const std::string&>() == name)
                return node.value("rotation",std::array<float,4>{0,0,0,1})[2];
        return 0.f;
    };
    EXPECT_LT(std::abs(find("LeftUpperArm")),.21f);
    EXPECT_GT(find("LeftLowerArm"),.48f);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, DrawingPinUsesRegisteredCoordinatesAndSurvivesSave)
{
    CharacterPreview preview, loaded;
    preview.Resize(400,400);
    auto& d = preview.Drawing();
    d.Photo = {{12,45,80,255},1,1,4,true};
    d.Scale = .5f;
    d.Offset = {.1f,.1f};
    preview.Reference = true;
    preview.PinIndex = 3;
    ASSERT_FALSE(preview.PinDrawing({1,1}));
    ASSERT_TRUE(preview.PinDrawing({preview.Width*.6f,preview.Height*.6f}));
    ASSERT_TRUE(loaded.LoadDrawings(preview.SaveDrawings()));
    EXPECT_NEAR(loaded.Drawing().Pins[3][0],.5f,.001f);
    EXPECT_NEAR(loaded.Drawing().Pins[3][1],.5f,.001f);
}

TEST(Humanoid, RotatingTriangleStopsACrossingNearItsMovingCorner)
{
    LayerContact layers;
    layers.AddMoving(0,{-.15f,0,.2f},{.15f,0,.2f},{0,.3f,.2f},
                       {-.15f,0,.26f},{.15f,0,.26f},{0,.3f,.08f});
    const glm::vec3 still(0,.27f,.145f);
    EXPECT_NEAR(layers.Sweep(1,still,still,.003f).z,.203f,.0001f);
}

TEST(Humanoid, FoldContactIgnoresSewnNeighborsButSeparatesRemoteFabric)
{
    ClothFoldContact fold;
    glm::vec3 p(.2f,.8f,.1f);
    fold.Resolve(p,p,.005f);
    EXPECT_EQ(fold.Resolve(p,p,.005f),p);
    EXPECT_NEAR(glm::distance(fold.Resolve(-p,p,.005f),p),.005f,.0001f);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, CustomPanelsSupportOpeningsAndSeparatePieces)
{
    StarterSettings settings;
    settings.Skirt = true;
    auto doc = MakeStarterRig(settings);
    Tailoring fit;
    fit.Cuts[4][0] = {{0,0},{1,0},{1,1},{0,1}};
    fit.Pieces[4].push_back({0,true,{{.3f,.3f},{.3f,.7f},{.7f,.7f},{.7f,.3f}}});
    fit.Pieces[4].push_back({1,false,{{.2f,.4f},{.4f,.4f},{.3f,.75f}}});
    ASSERT_TRUE(fit.ValidPieces(4));
    fit.Store(doc.Model);
    RebuildPanels(doc,settings);
    auto baked = BakeStarter(doc,settings);
    CharacterDocument loaded;
    std::string error;
    ASSERT_TRUE(loaded.Open(baked.Encode(),error)) << error;
    ASSERT_TRUE(ReadStarterSettings(loaded,settings));
    EXPECT_EQ(Tailoring::Read(loaded.Model).Pieces,fit.Pieces);
    fit.Pieces[4].push_back({0,true,{{.4f,.4f},{.4f,.9f},{.5f,.5f}}});
    EXPECT_FALSE(fit.ValidPieces(4));
    fit.Pieces[4].back().Side = 9;
    EXPECT_FALSE(fit.ValidPieces(4));
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, ImportedGarmentPreservesDisconnectedGeometryAndRig)
{
    SceneHead source;
    Mesh mesh;
    mesh.Vertices.resize(3);
    mesh.Vertices[0].Position[1] = 100;
    mesh.Vertices[1].Position[0] = 15;
    mesh.Vertices[1].Position[1] = 100;
    mesh.Vertices[2].Position[1] = 120;
    mesh.Indices = {0,1,2};
    source.Surface(mesh,0,{},nullptr);
    mesh.Vertices[1].Position[0] = -15;
    source.Surface(mesh,1,{},nullptr);
    auto doc = MakeStarterRig();
    const auto rest = doc.Binary;
    Editor::UndoRedoService undo;
    AuthoringHistory history;
    StarterSettings editSettings;
    history.Attach(doc,editSettings,{});
    history.Begin(&undo,"Import garment");
    ASSERT_TRUE(ImportGarment(doc,{},1,source.Finish().Encode()));
    history.Commit();
    const auto custom = doc.Binary;
    undo.Undo();
    EXPECT_TRUE(doc.Binary == rest);
    undo.Redo();
    EXPECT_TRUE(doc.Binary == custom);
    auto output = BakeStarter(doc,{}).Encode();
    CharacterDocument loaded;
    std::string error;
    ASSERT_TRUE(loaded.Open(output,error)) << error;
    auto& model = loaded.Model;
    for (const auto& m : model["meshes"])
        if (m.at("name") == "Jacket")
        {
            const auto& attrs = m.at("primitives")[0].at("attributes");
            ASSERT_TRUE(attrs.contains("JOINTS_0"));
            EXPECT_EQ(model["accessors"].at(attrs.at("POSITION").get<size_t>())["count"],6);
        }
    StarterSettings settings;
    ASSERT_TRUE(ReadStarterSettings(loaded,settings));
    const auto fitted = loaded.Binary;
    EXPECT_FALSE(ImportGarment(loaded,settings,1,"bad"));
    EXPECT_TRUE(loaded.Binary == fitted);
    ASSERT_TRUE(ImportGarment(loaded,settings,1,{}));
    EXPECT_TRUE(loaded.Binary == rest);
}
}

namespace GameEngine::Humanoid
{
TEST(Humanoid, SettlingRecoversADeepInitialOverlapWithoutMovingAnExteriorPoint)
{
    LayerContact layers;
    layers.Add(0,{-.15f,0,.2f},{.15f,0,.2f},{0,.3f,.2f});
    EXPECT_NEAR(layers.Resolve(1,{0,.1f,.12f},.004f).z,.204f,.0001f);
    EXPECT_NEAR(layers.Resolve(1,{0,.1f,.27f},.004f).z,.27f,.0001f);
    EXPECT_NEAR(layers.Resolve(0,{0,.1f,.12f},.004f).z,.12f,.0001f);
}

TEST(Humanoid, SeamGraphJoinsPiecesAcrossLayersAndReindexesAfterRemoval)
{
    Tailoring t;
    Tailoring::Outline box{{0,0},{1,0},{1,1},{0,1}};
    t.Cuts[1][0] = box;
    t.Cuts[4][0] = box;
    t.Pieces[4].push_back({0,true,{{.2f,.2f},{.4f,.2f},{.3f,.4f}}});
    t.Pieces[4].push_back({0,false,box});
    ASSERT_TRUE(t.Sew({1,0,2},{4,3,0},true));
    ASSERT_TRUE(t.Sew({4,2,0},{4,3,2},false));
    EXPECT_FALSE(t.Sew({1,0,2},{1,0,2},false));
    EXPECT_FALSE(t.Sew({1,0,2},{4,3,5},false));
    nlohmann::json doc;
    t.Store(doc);
    auto fit = Tailoring::Read(doc);
    ASSERT_EQ(fit.Seams.size(),2u);
    EXPECT_LT(glm::distance(fit.JoinedPoint(1,0,{.25f,1}),fit.JoinedPoint(4,3,{.25f,0})),.00001f);
    EXPECT_LT(glm::distance(fit.JoinedPoint(4,0,{.3f,.2f}),fit.JoinedPoint(4,3,{.5f,1})),.00001f);
    fit.RemovePiece(4,0);
    ASSERT_EQ(fit.Seams.size(),1u);
    EXPECT_EQ(fit.Seams[0].B.Panel,2);
}

TEST(Humanoid, LiveDnaExportsRawControlsAndMapsImportedVertices)
{
    SceneHead scene;
    Mesh mesh;
    mesh.Vertices.resize(3);
    mesh.Vertices[1].Position[0] = 1;
    mesh.Vertices[2].Position[1] = 1;
    mesh.Indices = {0,1,2};
    for (size_t i = 0; i < 4; ++i)
        scene.Surface(mesh,i,{},nullptr);
    FaceClip clip;
    ASSERT_TRUE(clip.Load({{"name","Blink"},{"fps",10},{"tracks",{{"blink",{0,1,0}}}}}));
    ASSERT_TRUE(scene.Live(clip));
    auto bytes = scene.Finish().Encode();
    ModelAsset asset(GUID::Generate(),"Live.glb");
    ASSERT_TRUE(asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()),bytes.size()}));
    ASSERT_EQ(asset.GetEmbeddedClipGuids().size(),1u);
    auto& store = Engine::Renderer::ClipStore::Instance();
    auto data = store.Get(store.GetIndexIfPresent(asset.GetEmbeddedClipGuids()[0]))->GetRuntimeData();
    ASSERT_TRUE(data);
    for (const auto& part : asset.GetMeshes())
    {
        ASSERT_EQ(part.MorphTargets.size(),2u);
        EXPECT_EQ(part.MorphTargets[1].Name,"blink");
        Components::MorphTargetWeights weights;
        weights.weightCount = 2;
        ASSERT_TRUE(Engine::Renderer::SampleMorphWeights(*data,.05f,part,weights));
        EXPECT_FLOAT_EQ(weights.weights[0],1.f);
        EXPECT_NEAR(weights.weights[1],.5f,.00001f);
        EXPECT_EQ(part.MorphTargets[0].VertexIndices.size(),3u);
    }
}

TEST(Humanoid, DynamicOutfitRunsWindAndSkinOnImportedGeometry)
{
    StarterSettings settings;
    settings.Skirt = true;
    auto doc = MakeStarterRig(settings);
    CharacterPreview preview;
    ASSERT_TRUE(preview.Load(doc));
    preview.SimulateCloth = true;
    preview.RuntimeCloth = true;
    auto bytes = preview.VisibleRig(BakeStarter(doc,settings)).Encode();
    ModelAsset asset(GUID::Generate(),"Clothing.glb");
    ASSERT_TRUE(asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()),bytes.size()}));
    std::array<bool,5> found{};
    ClothContacts contacts, nextContacts;
    for (const auto& mesh : asset.GetMeshes())
    {
        if (mesh.MorphTargets.empty() || !mesh.MorphTargets.back().Name.starts_with("Humanoid.Cloth."))
            continue;
        ASSERT_TRUE(mesh.IsSkinned());
        const int id = mesh.MorphTargets.back().Name.back()-'0';
        ASSERT_GE(id,0);
        ASSERT_LT(id,5);
        found[id] = true;
        LiveCloth cloth;
        Vector<Vertex> out;
        std::vector<float> bones(1024*16);
        auto pose = glm::mat4(1);
        for (size_t j = 0; j < bones.size(); j+=16)
            std::copy_n(glm::value_ptr(pose),16,bones.data()+j);
        cloth.Step(mesh,bones,1.f/60,{},.6f,.94f,id,contacts,out);
        for (size_t j = 0; j < bones.size(); j+=16)
            bones[j+12] = .025f;
        cloth.Step(mesh,bones,1.f/60,{8,0,1},.6f,.94f,id,nextContacts,out);
        ASSERT_EQ(out.size(),mesh.Vertices.size());
        float distance = 0;
        for (size_t i = 0; i < out.size(); ++i)
        {
            float d = glm::distance(glm::make_vec3(out[i].Position),glm::make_vec3(mesh.Vertices[i].Position));
            ASSERT_TRUE(std::isfinite(d));
            const float y = mesh.Vertices[i].Position[1];
            if (id == 2 || (id > 0 && y > .875f && y < .935f))
                ASSERT_LT(d,.00001f) << "Layer " << id;
            distance = std::max(distance,d);
        }
        if (id != 2)
            EXPECT_GT(distance,.0001f);
        EXPECT_LT(distance,.15f);
    }
    EXPECT_TRUE(std::ranges::all_of(found,[](bool present) { return present; }));
}

TEST(Humanoid, MovingEdgeHitsNarrowTriangleBetweenClearEndpoints)
{
    LayerContact layers;
    layers.Add(0,{-.012f,0,.2f},{.012f,0,.2f},{0,.08f,.2f});
    glm::vec3 a(-.05f,.02f,.18f), b(.05f,.02f,.18f);
    const glm::vec3 travel(0,0,.04f);
    EXPECT_EQ(layers.Sweep(1,a+travel,a,.003f),a);
    EXPECT_EQ(layers.Sweep(1,b+travel,b,.003f),b);
    layers.SweepEdge(1,a+travel,b+travel,a,b,.003f);
    EXPECT_GE((a.z+b.z)*.5f,.2029f);
}

TEST(Humanoid, ThreeWaySeamSharesOneCornerAndUndoRestoresGeometry)
{
    Tailoring fit;
    Tailoring::Outline box{{.15f,0},{.85f,0},{.85f,1},{.15f,1}};
    fit.Cuts[1] = {box,box};
    fit.Pieces[1].push_back({0,false,{{.3f,.2f},{.5f,.2f},{.4f,.4f}}});
    auto doc = MakeStarterRig();
    StarterSettings settings;
    fit.Store(doc.Model);
    RebuildPanels(doc,settings);
    const auto rest = doc.Binary;
    Editor::UndoRedoService undo;
    AuthoringHistory history;
    history.Attach(doc,settings,{});
    history.Begin(&undo,"Sew panels");
    ASSERT_TRUE(fit.Sew({1,0,0},{1,1,0},false));
    ASSERT_TRUE(fit.Sew({1,0,3},{1,2,2},false));
    fit.Store(doc.Model);
    RebuildPanels(doc,settings);
    history.Commit();
    const auto sewn = doc.Binary;
    EXPECT_TRUE(rest != sewn);
    undo.Undo();
    EXPECT_TRUE(doc.Binary == rest);
    undo.Redo();
    EXPECT_TRUE(doc.Binary == sewn);
    const auto corner = fit.JoinedPoint(1,0,{.15f,0});
    EXPECT_LT(glm::distance(corner,fit.JoinedPoint(1,1,{.15f,0})),.00001f);
    EXPECT_LT(glm::distance(corner,fit.JoinedPoint(1,2,{.3f,.2f})),.00001f);
}

TEST(Humanoid, RuntimeSeamSharesPositionAcrossUvSplitsAndLayers)
{
    ClothContacts frame;
    const glm::vec3 bind{-.1f,.84f,.15f}, target = bind+glm::vec3(.02f,0,0);
    EXPECT_EQ(frame.Weld(bind,target),target);
    EXPECT_EQ(frame.Weld(bind+glm::vec3(1.e-7f),bind),target);
    EXPECT_EQ(frame.Weld(bind+glm::vec3(.001f),bind),bind);
    ClothContacts nextFrame;
    EXPECT_EQ(nextFrame.Weld(bind,bind),bind);
}

TEST(Humanoid, RuntimeSurfaceStopsFastCrossingsBetweenSparseVertices)
{
    Mesh mesh;
    mesh.Vertices.resize(3);
    const glm::vec3 corners[] = {{-.5f,.2f,.2f},{.5f,.2f,.2f},{0,1.2f,.2f}};
    for (size_t i = 0; i < 3; ++i)
        std::copy_n(glm::value_ptr(corners[i]),3,mesh.Vertices[i].Position);
    mesh.Indices = {0,1,2};
    LiveCloth cloth;
    ClothContacts frame;
    Vector<Vertex> out;
    cloth.Step(mesh,{},0,{},1,0,0,frame,out);
    const glm::vec3 start(.09f,.48f,.65f), end(.09f,.48f,-.21f);
    EXPECT_NEAR(frame.Sweep(1,start,end,.003f).z,.203f,.0001f);
    EXPECT_EQ(frame.Sweep(0,start,end,.003f),end);
    EXPECT_EQ(frame.Sweep(1,start+glm::vec3(1,0,0),end+glm::vec3(1,0,0),.003f),end+glm::vec3(1,0,0));
}

TEST(Humanoid, FastMovingInnerLayerSurvivesFinalTetherProjection)
{
    Mesh mesh;
    mesh.Vertices.resize(3);
    const glm::vec3 corners[] = {{-.03f,.42f,.18f},{.03f,.42f,.18f},{0,.6f,.18f}};
    for (size_t i = 0; i < 3; ++i)
        std::copy_n(glm::value_ptr(corners[i]),3,mesh.Vertices[i].Position);
    mesh.Indices = {0,1,2};
    LiveCloth cloth;
    ClothContacts first, next;
    Vector<Vertex> out;
    cloth.Step(mesh,{},0,{},1,0,4,first,out);
    next.Add(3,{-.3f,.3f,.34f},{.3f,.3f,.34f},{0,.8f,.34f},{0,0,.2f});
    cloth.Step(mesh,{},0,{},1,0,4,next,out);
    for (const auto& vertex : out)
        EXPECT_GE(vertex.Position[2],.343f);
}

TEST(Humanoid, ImportedStitchesChangeGeometryAndUndoWithoutChangingSource)
{
    SceneHead source;
    Mesh mesh;
    mesh.Vertices.resize(3);
    mesh.Vertices[0].Position[1] = 100;
    mesh.Vertices[1].Position[0] = 15;
    mesh.Vertices[1].Position[1] = 100;
    mesh.Vertices[2].Position[1] = 120;
    mesh.Indices = {0,1,2};
    source.Surface(mesh,0,{},nullptr);
    for (auto& vertex : mesh.Vertices)
        vertex.Position[2] += 5;
    source.Surface(mesh,1,{},nullptr);
    auto doc = MakeStarterRig();
    ASSERT_TRUE(ImportGarment(doc,{},1,source.Finish().Encode()));
    const auto rest = doc.Binary;
    Editor::UndoRedoService undo;
    AuthoringHistory history;
    StarterSettings settings;
    history.Attach(doc,settings,{});
    history.Begin(&undo,"Sew imported edges");
    auto& garment = doc.Model["asset"]["extras"]["garmentGeometry"]["Jacket"];
    garment["stitches"] = {{0,3,false,1}};
    RebuildPanels(doc,{});
    EXPECT_FALSE(rest == doc.Binary);
    history.Commit();
    const auto stitched = doc.Binary;
    undo.Undo();
    EXPECT_TRUE(rest == doc.Binary);
    undo.Redo();
    EXPECT_TRUE(stitched == doc.Binary);
    CharacterDocument loaded;
    std::string error;
    ASSERT_TRUE(loaded.Open(doc.Encode(),error));
    RebuildPanels(loaded,{});
    EXPECT_TRUE(loaded.Binary == stitched);
    auto& restored = doc.Model["asset"]["extras"]["garmentGeometry"]["Jacket"];
    restored["stitches"] = {{0,99999999,true,1}};
    RebuildPanels(doc,{});
    EXPECT_TRUE(rest == doc.Binary);
    restored.erase("stitches");
    RebuildPanels(doc,{});
    EXPECT_TRUE(rest == doc.Binary);
}
TEST(Humanoid, ImportedReversedCrossLayerJunctionUsesSharedSkinAndRejectsCollapse)
{
    SceneHead source;
    Mesh mesh;
    mesh.Vertices.resize(3);
    mesh.Vertices[0].Position[1] = 100;
    mesh.Vertices[1].Position[0] = 15;
    mesh.Vertices[1].Position[1] = 100;
    mesh.Vertices[2].Position[1] = 120;
    mesh.Indices = {0,1,2};
    source.Surface(mesh,0,{},nullptr);
    const auto glb = source.Finish().Encode();
    auto doc = MakeStarterRig();
    for (int id : {0,1,3})
        ASSERT_TRUE(ImportGarment(doc,{},id,glb));
    auto& library = doc.Model["asset"]["extras"]["garmentGeometry"];
    library["Jacket"]["stitches"] = {{0,1,true,3},{0,2,false,0}};
    ImportedPanels panels(library);
    ASSERT_TRUE(panels.Valid);
    for (bool end : {false,true})
    {
        const auto& a = panels.Layers[1].Points[panels.Layers[1].End(0,end)];
        const auto& b = panels.Layers[3].Points[panels.Layers[3].End(1,!end)];
        const auto& c = panels.Layers[0].Points[panels.Layers[0].End(2,end)];
        EXPECT_EQ(a.Anchor,0);
        EXPECT_EQ(b.Anchor,0);
        EXPECT_EQ(c.Anchor,0);
        for (int k = 0; k < 3; ++k)
        {
            EXPECT_EQ(a.Data[k],b.Data[k]);
            EXPECT_EQ(a.Data[k],c.Data[k]);
        }
    }
    library["Jacket"]["stitches"].push_back({0,1,false,1});
    EXPECT_FALSE(ImportedPanels(library).Valid);
    library["Jacket"]["stitches"].erase(2);
    ASSERT_TRUE(ImportGarment(doc,{},3,{}));
    EXPECT_EQ(library["Jacket"]["stitches"].size(),1u);
}

TEST(Humanoid, ImportedStitchRejectsAnEdgePairThatFlattensBothTriangles)
{
    SceneHead source;
    Mesh mesh;
    mesh.Vertices.resize(3);
    mesh.Indices = {0,1,2};
    for (int side : {-1,1})
    {
        mesh.Vertices[0].Position[0] = float(side);
        mesh.Vertices[0].Position[1] = 132;
        mesh.Vertices[1].Position[0] = side*16.f;
        mesh.Vertices[1].Position[1] = 137;
        mesh.Vertices[2].Position[0] = side*3.f;
        mesh.Vertices[2].Position[1] = 143;
        source.Surface(mesh,side < 0 ? 0 : 1,{},nullptr);
    }
    auto doc = MakeStarterRig();
    ASSERT_TRUE(ImportGarment(doc,{},0,source.Finish().Encode()));
    auto& library = doc.Model["asset"]["extras"]["garmentGeometry"];
    library["Scarf"]["stitches"] = {{0,3,false,0},{1,4,false,0}};
    EXPECT_FALSE(ImportedPanels(library).Valid);
}

TEST(Humanoid, OuterFabricClearsOverlappingFastenerInSkinDirection)
{
    ClothContacts contacts;
    const glm::vec3 outward(0,0,1);
    for (float z : {-.002f,.011f})
    {
        const glm::vec3 a(-.05f,.1f,z), b(.05f,.1f,z), c(0,.2f,z);
        contacts.AddMoving(0,a,b,c,a,b,c,outward);
    }
    const auto p = contacts.ClearLayer({0,.15f,0},outward,.004f);
    EXPECT_NEAR(p.z,.015f,.00001f);
    EXPECT_EQ(contacts.ClearLayer(p,outward,.004f),p);
    EXPECT_EQ(contacts.ClearLayer(p,-outward,.004f),p);
}

TEST(Humanoid, ClothFollowsBothSetsOfSkinWeights)
{
    Mesh mesh;
    mesh.Skinned = true;
    mesh.Vertices.resize(1);
    mesh.Joints0 = {0,0,0,0};
    mesh.Joints1 = {1,0,0,0};
    mesh.Weights0 = {.6f,0,0,0};
    mesh.Weights1 = {.4f,0,0,0};
    glm::mat4 bones[] = {glm::mat4(1),glm::mat4(1)};
    bones[1][3][0] = .25f;
    const auto skin = ClothSkin(mesh,0,{glm::value_ptr(bones[0]),32});
    EXPECT_FLOAT_EQ(skin[3][0],.1f);
    EXPECT_FLOAT_EQ(skin[0][0],1.f);
}

TEST(Humanoid, GarmentRolesSurviveAssetAndLodSuffixes)
{
    EXPECT_EQ(ImportedGarment("SK_Female_Jacket_LOD0.001"),"21");
    EXPECT_EQ(ImportedGarment("custom-denim-jeans.002"),"03");
    EXPECT_EQ(ImportedGarment("JacketButtons"),"");
    EXPECT_EQ(ImportedGarment("Teeth"),"");
    EXPECT_EQ(GarmentLabel("Outfit_Jeans_Belt"),"03");
    EXPECT_EQ(GarmentLabel("Slacks_Belt_LOD0.001"),"03");
    EXPECT_EQ(GarmentLabel("Turtleneck_Blazer"),"21");
    EXPECT_EQ(GarmentLabel("Leather_Belt"),"22");
}

TEST(Humanoid, ImportedOutfitPreservesBodyAnimationAndAuthoredMorphs)
{
    auto doc = MakeStarterRig();
    auto& meshes = doc.Model["meshes"];
    ASSERT_GE(meshes.size(),4u);
    meshes[0]["name"] = "Body";
    meshes[1]["name"] = "Wardrobe_Jeans";
    meshes[1].erase("weights");
    meshes[1].erase("extras");
    meshes[1]["primitives"][0].erase("targets");
    const auto original = doc;
    PrepareOutfit(doc);
    EXPECT_EQ(meshes[0],original.Model["meshes"][0]);
    EXPECT_EQ(doc.Model["skins"],original.Model["skins"]);
    EXPECT_EQ(doc.Model["animations"],original.Model["animations"]);
    EXPECT_EQ(doc.Binary.compare(8,original.Binary.size()-8,original.Binary,8),0);
    EXPECT_EQ(meshes[1]["extras"]["targetNames"][3],"Humanoid.Cloth.03");
    EXPECT_EQ(meshes[1]["primitives"][0]["attributes"],original.Model["meshes"][1]["primitives"][0]["attributes"]);
    const auto bytes = doc.Encode();
    CharacterDocument loaded;
    std::string error;
    ASSERT_TRUE(loaded.Open(bytes,error)) << error;
    PrepareOutfit(loaded);
    EXPECT_EQ(loaded.Encode(),bytes);
}

TEST(Humanoid, ImportedOutfitReservesPrivateSkinWithoutCuttingTriangles)
{
    auto doc = MakeStarterRig();
    auto& meshes = doc.Model["meshes"];
    meshes[0]["name"] = "Body";
    meshes[1]["name"] = "Jeans";
    for (size_t i : {0,1})
    {
        meshes[i].erase("weights");
        meshes[i].erase("extras");
        meshes[i]["primitives"][0].erase("targets");
    }
    const auto original = doc;
    PrepareOutfit(doc);
    EXPECT_EQ(meshes[0]["primitives"][0]["indices"],original.Model["meshes"][0]["primitives"][0]["indices"]);
    EXPECT_EQ(meshes[0]["primitives"][0]["attributes"],original.Model["meshes"][0]["primitives"][0]["attributes"]);
    EXPECT_EQ(doc.Model["animations"],original.Model["animations"]);
    ASSERT_TRUE(meshes[0].contains("extras"));
    EXPECT_EQ(meshes[0]["extras"]["targetNames"][0],"Humanoid.Contact");
    const auto bytes = doc.Encode();
    PrepareOutfit(doc);
    EXPECT_EQ(bytes,doc.Encode());
}

TEST(Humanoid, TrouserLiningYieldsAtTheInnerThighWithoutMovingTheDrape)
{
    ClothFolds pose;
    pose.Left.Thigh = {0,{.1,.95,0},{.1,.95,0}};
    pose.Right.Thigh = {1,{-.1,.95,0},{-.1,.95,0}};
    pose.Left.Knee = {2,{.1,.5,0},{.1,.5,0}};
    pose.Right.Knee = {3,{-.1,.5,0},{-.1,.5,0}};
    Mesh mesh;
    mesh.Skinned = true;
    mesh.Vertices.resize(2);
    mesh.Joints0 = {0,0,0,0,0,0,0,0};
    mesh.Weights0 = {1,0,0,0,1,0,0,0};
    for (auto& vertex : mesh.Vertices)
    {
        vertex.Position[1] = .82f;
        vertex.Normal[0] = -1;
    }
    mesh.Vertices[0].Position[0] = .02f;
    mesh.Vertices[1].Position[0] = .18f;
    ContactRelief relief;
    Vector<Vertex> out;
    std::vector<glm::vec3> support;
    relief.Pose(pose,false,false,false);
    relief.Apply(pose,mesh,{},out,support);
    EXPECT_FLOAT_EQ(out[0].Position[0],.02f);
    relief.Pose(pose,false,true,false);
    relief.Apply(pose,mesh,{},out,support);
    EXPECT_FLOAT_EQ(support[0].x,.02f);
    EXPECT_GT(out[0].Position[0],.04f);
    EXPECT_LT(out[0].Position[0],.057f);
    EXPECT_NEAR(out[1].Position[0],.175f,.0001f);
}

TEST(Humanoid, FootAndOpposingShinShareClearanceOnlyWhenLoaded)
{
    ClothFolds pose;
    pose.Left.Foot = {0,{}, {.04,.3,-.08}};
    pose.Left.Toe = {1,{}, {.04,.3,.08}};
    pose.Right.Knee = {2,{}, {-.04,.5,0}};
    pose.Right.Foot = {3,{}, {-.04,.1,0}};
    ContactRelief relief;
    relief.Pose(pose,false,true,false);
    EXPECT_FALSE(relief.Loaded());
    relief.Pose(pose,false,true,true);
    ASSERT_TRUE(relief.Loaded());
    const glm::vec3 foot(-.005f,.3f,0), shin(.005f,.3f,0);
    const auto shoe = relief.Separate(pose,0,foot,0);
    const auto cuff = relief.Separate(pose,2,shin,3);
    EXPECT_LT(cuff.x,shoe.x);
    EXPECT_GT(relief.Separate(pose,0,foot,-1).x,shoe.x);
    EXPECT_LT(relief.Separate(pose,2,shin,-1).x,cuff.x);
    EXPECT_EQ(relief.Separate(pose,4,foot,0),foot);
    Mesh mesh;
    mesh.Skinned = true;
    mesh.Vertices.resize(1);
    mesh.Vertices[0].Position[0] = .04f;
    mesh.Vertices[0].Position[1] = .30f;
    mesh.Vertices[0].Position[2] = .14f;
    mesh.Joints0 = {1,0,0,0};
    mesh.Weights0 = {1,0,0,0};
    Vector<Vertex> out;
    std::vector<glm::vec3> support;
    relief.Apply(pose,mesh,{},out,support);
    EXPECT_FLOAT_EQ(support[0].z,.14f);
    EXPECT_LT(out[0].Position[2],support[0].z);
    pose.Left.Foot.Posed.x = pose.Left.Toe.Posed.x = .18;
    relief.Pose(pose,false,true,true);
    EXPECT_FALSE(relief.Loaded());
    EXPECT_EQ(relief.Separate(pose,0,foot,0),foot);
}

TEST(Humanoid, MixedShoulderSeamReleasesAsTheArmLifts)
{
    ClothFolds pose;
    pose.Scale = 1;
    pose.Up = {0,1,0};
    pose.Shoulders[0] = {0,{.16,1.4,0},{.16,1.4,0}};
    pose.Elbows[0] = {1,{.46,1.4,0},{.16,1.1,0}};
    pose.Torso[0] = 2;
    Mesh mesh;
    mesh.Skinned = true;
    mesh.Vertices.resize(1);
    mesh.Joints0 = {2,3,0,0};
    mesh.Weights0 = {.5f,.5f,0,0};
    auto& vertex = mesh.Vertices.front();
    vertex.Position[0] = .12f;
    vertex.Position[1] = 1.32f;
    vertex.Normal[2] = 1;
    ContactRelief relief;
    Vector<Vertex> out;
    std::vector<glm::vec3> support;
    relief.Pose(pose,true,false,false);
    relief.Apply(pose,mesh,{},out,support);
    EXPECT_LT(out[0].Position[2],0);
    EXPECT_FLOAT_EQ(support[0].z,0);
    pose.Elbows[0].Posed = pose.Elbows[0].Rest;
    relief.Pose(pose,true,false,false);
    relief.Apply(pose,mesh,{},out,support);
    EXPECT_FLOAT_EQ(out[0].Position[2],0);
}

TEST(Humanoid, UnderarmPressureFadesAtAJointAndReleasesWithTheSleeve)
{
    ClothFolds pose;
    pose.Scale = 1;
    pose.Across = {1,0,0};
    pose.Up = {0,1,0};
    pose.Shoulders[0] = {0,{}, {.16,1.4,0}};
    pose.Elbows[0] = {1,{}, {.16,1.1,0}};
    Mesh mesh;
    mesh.Skinned = true;
    for (float weight : {1.f,.5f})
    {
        Vertex v{};
        v.Position[0] = .11f;
        v.Position[1] = 1.25f;
        mesh.Vertices.push_back(v);
        mesh.Joints0.insert(mesh.Joints0.end(),{0,1,0,0});
        mesh.Weights0.insert(mesh.Weights0.end(),{weight,1-weight,0,0});
    }
    ContactRelief relief;
    Vector<Vertex> out;
    std::vector<glm::vec3> support;
    relief.Pose(pose,true,false,false);
    relief.Apply(pose,mesh,{},out,support);
    ASSERT_EQ(out.size(),2u);
    EXPECT_GT(out[0].Position[0],.11f);
    EXPECT_LT(out[0].Position[0],.16f);
    EXPECT_FLOAT_EQ(out[1].Position[0],.11f);
    EXPECT_FLOAT_EQ(mesh.Vertices[0].Position[0],.11f);
    EXPECT_FLOAT_EQ(support[0].x,.11f);
    relief.Pose(pose,false,false,false);
    relief.Apply(pose,mesh,{},out,support);
    EXPECT_FLOAT_EQ(out[0].Position[0],.11f);
}

TEST(Humanoid, OnlyEmbeddedClosedGarmentEndsOpen)
{
    Mesh body, garment;
    constexpr uint32 sides = 16, rings = 7;
    for (auto* mesh : {&body,&garment})
    {
        const float radius = mesh == &body ? .05f : .06f;
        const float halfLength = mesh == &body ? .2f : .1f;
        for (uint32 i = 0; i < sides; ++i)
        {
            const float angle = 6.2831853f*i/sides;
            const auto normal = glm::vec3(std::cos(angle),0,std::sin(angle));
            for (uint32 ring = 0; ring < rings; ++ring)
            {
                Vertex v{};
                const float y = halfLength*(2.f*ring/(rings-1)-1.f);
                auto position = normal*radius+glm::vec3(0,y,0);
                std::copy_n(glm::value_ptr(position),3,v.Position);
                std::copy_n(glm::value_ptr(normal),3,v.Normal);
                mesh->Vertices.push_back(v);
                if (ring+1 == rings)
                    continue;
                const auto a = rings*i+ring, b = rings*((i+1)%sides)+ring;
                mesh->Indices.insert(mesh->Indices.end(),{a,a+1,b,b,a+1,b+1});
            }
        }
    }
    ClothBody surface;
    surface.Add(body,{});
    EXPECT_TRUE(OpenGarmentCaps(garment,surface).empty());
    for (uint32 rim = 0; rim < 2; ++rim)
    {
        Vertex center{};
        center.Position[1] = rim == 0 ? -.1f : .1f;
        garment.Vertices.push_back(center);
        for (uint32 i = 0; i < sides; ++i)
            garment.Indices.insert(garment.Indices.end(),{rings*i+rim*(rings-1),rings*((i+1)%sides)+rim*(rings-1),rings*sides+rim});
    }
    EXPECT_EQ(OpenGarmentCaps(garment,surface).size(),2*sides*(rings-1));
    for (auto& vertex : garment.Vertices)
        vertex.Position[0] += 1.f;
    EXPECT_TRUE(OpenGarmentCaps(garment,surface).empty());
}

TEST(Humanoid, DeepFoldLiftsSpatialNeighborsOnlyInsideTheShell)
{
    Mesh body;
    for (float z : {-.06f,.06f})
        for (float y : {-.12f,.12f})
            for (float x : {-.12f,.12f})
            {
                Vertex v{};
                v.Position[0] = x;
                v.Position[1] = y;
                v.Position[2] = z;
                v.Normal[2] = z > 0 ? 1.f : -1.f;
                body.Vertices.push_back(v);
            }
    body.Indices = {0,2,1,1,2,3,4,5,6,5,7,6};
    ClothBody surface;
    surface.Add(body,{});
    std::vector<glm::vec3> p = {{0,0,.02f},{.005f,0,.045f},{.005f,0,.045f},{.1f,0,.059f}};
    surface.FitRest(p);
    EXPECT_NEAR(p[0].z,.062f,.00001f);
    EXPECT_GT(p[1].z,.064f);
    EXPECT_EQ(p[1],p[2]);
    EXPECT_NEAR(p[3].z,.062f,.00001f);
    body.Indices.resize(6);
    ClothBody open;
    open.Add(body,{});
    std::vector<glm::vec3> outside = {{0,0,.02f}};
    open.FitRest(outside);
    EXPECT_FLOAT_EQ(outside[0].z,.02f);
}

TEST(Humanoid, LooseFoldKeepsPreviousSideBetweenPinnedStitches)
{
    const uint32 indices[] = {0,1,2};
    const float free[] = {0,0,0,1};
    glm::vec3 previous[] = {{-.1f,-.1f,0},{.1f,-.1f,0},{0,.1f,0},{0,0,.03f}};
    std::vector<glm::vec3> p(std::begin(previous),std::end(previous));
    p[3].z = -.001f;
    LayerContact::SeparateFolds(indices,p,previous,previous,free,.004f);
    EXPECT_GT(p[3].z,.003f);
    for (int i = 0; i < 3; ++i)
        EXPECT_EQ(p[i],previous[i]);
}

TEST(Humanoid, LooseFoldSeparatesCrossedEdgesAwayFromVertices)
{
    const uint32 indices[] = {0,1,2,3,4,5};
    const float free[] = {0,0,0,1,1,0};
    glm::vec3 previous[] = {{-.1f,0,0},{.1f,0,0},{0,-.02f,-.1f},
                            {0,-.1f,.03f},{0,.1f,.03f},{.01f,0,.1f}};
    std::vector<glm::vec3> p(std::begin(previous),std::end(previous));
    p[3].z = p[4].z = -.001f;
    LayerContact::SeparateFolds(indices,p,previous,previous,free,.004f);
    EXPECT_GT((p[3].z+p[4].z)*.5f,.003f);
    EXPECT_EQ(p[0],previous[0]);
    EXPECT_EQ(p[1],previous[1]);
}

TEST(Humanoid, AnonymousShellUsesBodyCoverageAndLeavesDistantObjectsAlone)
{
    Mesh body, piece;
    body.Indices = {0,1,2,2,1,3};
    for (float y : {0.f,1.8f})
        for (float x : {-.3f,.3f})
        {
            Vertex v{};
            v.Position[0] = x;
            v.Position[1] = y;
            v.Normal[2] = 1.f;
            body.Vertices.push_back(v);
        }
    ClothBody surface;
    surface.Add(body,{});
    piece.Indices = {0,1,2,2,1,3,2,3,4,4,3,5};
    auto classify = [&](float bottom,float top,float distance) {
        piece.Vertices.clear();
        for (float y : {bottom,(top+bottom)*.5f,top})
            for (float x : {-.1f,.1f})
            {
                auto v = body.Vertices.front();
                v.Position[0] = x;
                v.Position[1] = y;
                v.Position[2] = distance;
                piece.Vertices.push_back(v);
            }
        return GarmentShell(piece,surface,0,1.8f);
    };
    EXPECT_EQ(classify(.01f,.13f,.01f),"20");
    EXPECT_EQ(classify(.14f,1.f,.012f),"03");
    EXPECT_EQ(classify(.98f,1.45f,.008f),"11");
    EXPECT_EQ(classify(.6f,1.45f,.008f),"14");
    EXPECT_TRUE(classify(.6f,1.45f,.5f).empty());
    EXPECT_TRUE(classify(1.48f,1.78f,.01f).empty());
    EXPECT_TRUE(classify(.1f,1.6f,0).empty());
}

TEST(Humanoid, OuterPanelSlidesAlongSkinWhenAnOpposingFoldCrossesItsEdge)
{
    Mesh body, garment;
    auto vertex = [](Mesh& mesh,float x,float y,float z) {
        Vertex v{};
        v.Position[0] = x;
        v.Position[1] = y;
        v.Position[2] = z;
        v.Normal[2] = 1.f;
        mesh.Vertices.push_back(v);
        mesh.Skinned = true;
        mesh.Joints0.insert(mesh.Joints0.end(),{0,0,0,0});
        mesh.Weights0.insert(mesh.Weights0.end(),{1,0,0,0});
    };
    // A flat panel rests on the XY plane. An approaching vertical
    // fold touches only its outer edge, between the corner samples.
    vertex(body,-.2f,-.2f,0);
    vertex(body,.2f,-.2f,0);
    vertex(body,0,.3f,0);
    vertex(body,.043f,-.02f,.01f);
    vertex(body,.043f,0,.02f);
    vertex(body,.043f,.02f,.01f);
    for (size_t i = 3; i < 6; ++i)
    {
        body.Vertices[i].Normal[0] = -1;
        body.Vertices[i].Normal[2] = 0;
    }
    body.Indices = {0,1,2,3,4,5};
    vertex(garment,-.05f,0,0);
    vertex(garment,.05f,-.05f,0);
    vertex(garment,.05f,.05f,0);
    garment.Indices = {0,1,2};
    LiveCloth cloth;
    ClothContacts contacts;
    contacts.Layer = 1;
    contacts.Body.Add(body,{});
    Vector<Vertex> out;
    cloth.Step(garment,{},.016f,{},.95f,.4f,1,contacts,out);
    for (const auto& v : out)
    {
        EXPECT_LT(v.Position[0],.043f);
        EXPECT_GT(v.Position[2],.01f);
    }
}

TEST(Humanoid, SkinRidgeBetweenClothCornersClearsTheWholeFace)
{
    Mesh body, garment;
    auto vertex = [](Mesh& mesh,float x,float y,float z) {
        Vertex v{};
        v.Position[0] = x;
        v.Position[1] = y;
        v.Position[2] = z;
        v.Normal[2] = 1.f;
        mesh.Vertices.push_back(v);
        mesh.Skinned = true;
        mesh.Joints0.insert(mesh.Joints0.end(),{0,0,0,0});
        mesh.Weights0.insert(mesh.Weights0.end(),{1,0,0,0});
    };
    for (float y : {0.f,.2f})
    {
        vertex(body,-.1f,y,0);
        vertex(body,-.02f,y,0);
        vertex(body,0,y,.011f);
        vertex(body,.02f,y,0);
        vertex(body,.1f,y,0);
    }
    for (uint32 i = 0; i < 4; ++i)
        body.Indices.insert(body.Indices.end(),{i,i+1,i+5,i+5,i+1,i+6});
    vertex(garment,-.05f,.04f,0);
    vertex(garment,.05f,.04f,0);
    vertex(garment,.05f,.16f,0);
    garment.Indices = {0,1,2};
    LiveCloth cloth;
    ClothContacts contacts;
    contacts.Body.Add(body,{});
    Vector<Vertex> out;
    cloth.Step(garment,{},.016f,{},.95f,.4f,3,contacts,out);
    for (const auto& v : out)
        EXPECT_GT(v.Position[2],.011f);
    EXPECT_FLOAT_EQ(body.Vertices[2].Position[2],.011f);
}

TEST(Humanoid, OutfitRecognizesClothingOnNamedMaterialAndAnonymousMesh)
{
    auto doc = MakeStarterRig();
    auto& meshes = doc.Model["meshes"];
    meshes[0]["name"] = "Body";
    auto& piece = meshes[1];
    piece["name"] = "Object.007";
    piece.erase("weights");
    piece.erase("extras");
    auto& prim = piece["primitives"][0];
    prim.erase("targets");
    prim["material"] = doc.Model["materials"].size();
    doc.Model["materials"].push_back({{"name","Woven_Trousers_Blue"}});
    PrepareOutfit(doc);
    ASSERT_TRUE(piece.contains("extras"));
    EXPECT_EQ(piece["extras"]["targetNames"][3],"Humanoid.Cloth.03");
}

TEST(Humanoid, ImportedHoodieLowersFoldsOnlyWithBothArmsDown)
{
    Animation::SkeletonData rig;
    rig.BoneNames = {"upperarm_l","lowerarm_l","upperarm_r","lowerarm_r","neck_01","spine_03"};
    rig.BoneCount = rig.SkinJointCount = 6;
    rig.JointNodes = {5,4,3,2,1,0};
    for (glm::vec3 p : {glm::vec3(.165f,1,0),glm::vec3(.165f,.7f,0),glm::vec3(-.165f,1,0),
                        glm::vec3(-.465f,1,0),glm::vec3(0,1.1f,0),glm::vec3(0,.8f,0)})
    {
        glm::mat4 m(1);
        m[3] = glm::vec4(p,1);
        rig.BindPose.insert(rig.BindPose.end(),glm::value_ptr(m),glm::value_ptr(m)+16);
    }
    std::vector<float> palette(96);
    for (size_t i = 0; i < 96; i+=16)
        std::copy_n(glm::value_ptr(glm::mat4(1)),16,palette.data()+i);
    ClothRig binding;
    binding.Bind(rig);
    const glm::dvec3 left(.13f,.923f,-.016f), right(-.13f,.923f,-.016f), waist(.13f,.5f,0);
    EXPECT_EQ(binding.Pose(palette).Lower(left),left);
    palette[32+12] = .3f;
    palette[32+13] = -.3f;
    const auto folds = binding.Pose(palette);
    EXPECT_NEAR(folds.Lower(left).y,left.y-.019f,.00001f);
    EXPECT_NEAR(folds.Lower(left).x,left.x,.000001);
    EXPECT_NEAR(folds.Lower(right).y,right.y-.019f,.00001f);
    EXPECT_EQ(folds.Lower(waist),waist);
    EXPECT_EQ(binding.Pose({}).Lower(left),left);
    // Rotate the rig in model space. The channel follows the torso.
    const auto turn = glm::rotate(glm::mat4(1),glm::radians(90.f),glm::vec3(0,0,1));
    for (size_t i = 0; i < palette.size(); i+=16)
    {
        const auto rotatedBone = turn*glm::make_mat4(palette.data()+i);
        std::copy_n(glm::value_ptr(rotatedBone),16,palette.data()+i);
    }
    const auto rotated = glm::vec3(turn*glm::vec4(left,1));
    EXPECT_NEAR(binding.Pose(palette).Lower(rotated).x,rotated.x+.019f,.00001f);
    rig.BoneNames.clear();
    binding.Bind(rig);
    EXPECT_EQ(binding.Pose(palette).Lower(left),left);
}

TEST(Humanoid, ImportedJointRecoversRestPositionFromGltfInverseBind)
{
    Animation::SkeletonData rig;
    rig.BoneNames = {"foot_l"};
    rig.BoneCount = 1;
    rig.BindPose.resize(16,0.f);
    glm::mat4 inverse(1);
    inverse[3][1] = -.12f;
    rig.InverseBind.assign(glm::value_ptr(inverse),glm::value_ptr(inverse)+16);
    const glm::mat4 identity(1);
    ClothRig binding;
    binding.Bind(rig);
    const auto pose = binding.Pose({glm::value_ptr(identity),16});
    EXPECT_NEAR(pose.Left.Foot.Posed.y,.12,.00001);
}

TEST(Humanoid, ImportedShoeAndCuffFollowTheirOwnJoints)
{
    Animation::SkeletonData rig;
    rig.BoneNames = {"thigh_l","calf_l","foot_l","ball_l"};
    rig.BoneCount = 4;
    std::vector<float> palette;
    for (float height : {.95f,.5f,.1f,.02f})
    {
        glm::mat4 m(1);
        m[3][1] = height;
        rig.BindPose.insert(rig.BindPose.end(),glm::value_ptr(m),glm::value_ptr(m)+16);
        const glm::mat4 identity(1);
        palette.insert(palette.end(),glm::value_ptr(identity),glm::value_ptr(identity)+16);
    }
    ClothRig rigMap;
    rigMap.Bind(rig);
    palette[16+12] = .03f;
    palette[32+12] = .06f;
    const auto folds = rigMap.Pose(palette);
    Mesh mesh;
    mesh.Skinned = true;
    mesh.Vertices.resize(1);
    mesh.Joints0 = {3,0,0,0};
    mesh.Weights0 = {1,0,0,0};
    const glm::vec3 bound(-.15f,0,0);
    EXPECT_NEAR(folds.Apply(mesh,0,0,{.1f,0,.1f},bound).x,.16f,.00001f);
    EXPECT_NEAR(folds.Apply(mesh,0,3,{.1f,.5f,0},bound).x,.13f,.00001f);
    EXPECT_EQ(folds.Apply(mesh,0,3,{.1f,.9f,0},bound),bound);
    EXPECT_EQ(folds.Apply(mesh,0,4,{.1f,0,.1f},bound),bound);
    EXPECT_EQ(rigMap.Pose({}).Apply(mesh,0,0,{.1f,0,.1f},bound),bound);
}

TEST(Humanoid, LiningYieldsOnlyToAnApproachingOppositeSurface)
{
    Mesh body;
    for (float z : {0.f,.012f})
        for (auto xy : {glm::vec2(-.1f,-.1f),glm::vec2(.1f,-.1f),glm::vec2(0,.1f)})
        {
            Vertex v{};
            v.Position[0] = xy.x;
            v.Position[1] = xy.y;
            v.Position[2] = z;
            v.Normal[2] = z == 0 ? 1.f : -1.f;
            body.Vertices.push_back(v);
        }
    body.Indices = {0,1,2};
    const glm::vec3 lining(0,0,.006f), outward(0,0,1);
    ClothBody open;
    open.Add(body,{});
    EXPECT_EQ(open.Compress(lining,outward),lining);
    body.Indices.insert(body.Indices.end(),{3,5,4});
    ClothBody pinched;
    pinched.Add(body,{});
    const auto resolved = pinched.Compress(lining,outward);
    EXPECT_NEAR(resolved.z,.002f,.00001f);
    EXPECT_EQ(pinched.Compress(resolved,outward),resolved);
}

TEST(Humanoid, ParallelContactMatchesSerialAcrossDeepAndShallowFolds)
{
    Mesh body;
    body.Indices = {0,1,2};
    for (const auto p : {glm::vec3(-1,-1,0),glm::vec3(1,-1,0),glm::vec3(0,1,0)})
    {
        Vertex v{};
        std::copy_n(glm::value_ptr(p),3,v.Position);
        v.Normal[2] = 1;
        body.Vertices.push_back(v);
    }
    std::vector<glm::vec3> points;
    for (int i = 0; i < 1024; ++i)
        points.emplace_back((i%32-16)*.002f,(i/32-16)*.002f,(i%7-4)*.006f);
    const auto project = [&](JobSystem::WorkStealingThreadPool* pool) {
        ClothBody surface;
        surface.Pool = pool;
        surface.Add(body,{});
        auto result = points;
        surface.FitPose(result);
        return result;
    };
    JobSystem::WorkStealingThreadPool pool(3);
    const auto serial = project(nullptr);
    ASSERT_NE(serial,points);
    EXPECT_EQ(project(&pool),serial);
}

TEST(Humanoid, FittedPanelFollowsSkinWhenItsOwnJointIsStationary)
{
    Mesh body, panel;
    for (auto* mesh : {&body,&panel})
    {
        mesh->Skinned = true;
        mesh->Indices = {0,1,2};
        const uint16 joint = mesh == &body ? 0 : 1;
        for (int i = 0; i < 3; ++i)
        {
            Vertex v{};
            const float size = mesh == &body ? .2f : .03f;
            v.Position[0] = (i == 1 ? 2.f : -1.f)*size;
            v.Position[1] = (i == 2 ? 2.f : -1.f)*size;
            v.Position[2] = mesh == &body ? 0.f : .045f;
            v.Normal[2] = 1.f;
            mesh->Vertices.push_back(v);
            mesh->Joints0.insert(mesh->Joints0.end(),{joint,0,0,0});
            mesh->Weights0.insert(mesh->Weights0.end(),{1,0,0,0});
        }
    }
    for (bool playback : {false,true})
    {
        LiveCloth cloth;
        for (float move : {0.f,.07f,-.04f})
        {
            glm::mat4 bones[] = {glm::mat4(1),glm::mat4(1)};
            bones[0][3][0] = move;
            const std::span<const float> palette(glm::value_ptr(bones[0]),32);
            ClothContacts contacts;
            contacts.FittedPlayback = playback;
            if (playback && move != 0)
            {
                ASSERT_TRUE(cloth.Bound(panel.Vertices.size(),body.Vertices.size()));
                EXPECT_FALSE(cloth.Bound(panel.Vertices.size(),body.Vertices.size()+1));
                contacts.Body.AddSamples(body,palette);
            }
            else
                contacts.Body.Add(body,palette);
            Vector<Vertex> out;
            cloth.Step(panel,palette,.016f,{},.95f,.4f,3,contacts,out);
            for (size_t i = 0; i < out.size(); ++i)
            {
                EXPECT_NEAR(out[i].Position[0],panel.Vertices[i].Position[0]+move,.006f);
                EXPECT_GT(out[i].Position[2],0.f);
            }
        }
    }
}

TEST(Humanoid, AnimatedBodyPushesThroughTetherForEveryGarmentRole)
{
    Mesh body, garment;
    for (auto* mesh : {&body,&garment})
    {
        mesh->Skinned = true;
        mesh->Indices = {0,1,2};
        mesh->Vertices.resize(3);
        for (int i = 0; i < 3; ++i)
        {
            auto& v = mesh->Vertices[i];
            const float size = mesh == &body ? .2f : .03f;
            v.Position[0] = (i == 1 ? 2.f : -1.f)*size;
            v.Position[1] = .905f + (i == 2 ? 2.f : -1.f)*size;
            v.Position[2] = mesh == &body ? .12f : .115f;
            v.Normal[2] = 1.f;
            mesh->Joints0.insert(mesh->Joints0.end(),{0,0,0,0});
            mesh->Weights0.insert(mesh->Weights0.end(),{1,0,0,0});
        }
    }
    for (int id = 0; id <= 4; ++id)
    {
        LiveCloth cloth;
        Vector<Vertex> out;
        for (float move : {0.f,.04f})
        {
            glm::mat4 bones[] = {glm::mat4(1),glm::mat4(1)};
            bones[0][3][2] = move;
            for (size_t i = 0; i < 3; ++i)
                garment.Joints0[4*i] = 1;
            const std::span<const float> palette(glm::value_ptr(bones[0]),32);
            ClothContacts contacts;
            contacts.Body.Add(body,palette);
            cloth.Step(garment,palette,1.f/60,{},.9f,.4f,id,contacts,out);
            ASSERT_EQ(out.size(),3u);
            for (const auto& v : out)
                EXPECT_GT(v.Position[2],.122f+move);
            EXPECT_FLOAT_EQ(body.Vertices[0].Position[2],.12f);
            EXPECT_FLOAT_EQ(garment.Vertices[0].Position[2],.115f);
        }
    }
}

TEST(Humanoid, FittedTrouserLegFollowsAnimatedSkinWhileWindStillMovesFabric)
{
    Mesh mesh;
    mesh.Vertices.resize(3);
    const glm::vec3 points[] = {{.13f,.24f,.105f},{.16f,.24f,.105f},{.13f,.52f,.105f}};
    mesh.Indices = {0,1,2};
    for (size_t i = 0; i < 3; ++i)
    {
        std::copy_n(glm::value_ptr(points[i]),3,mesh.Vertices[i].Position);
        mesh.Joints0.insert(mesh.Joints0.end(),{0,0,0,0});
        mesh.Weights0.insert(mesh.Weights0.end(),{1,0,0,0});
    }
    mesh.Skinned = true;
    ASSERT_TRUE(mesh.IsSkinned());
    LiveCloth cloth;
    Vector<Vertex> out;
    float movement = 0;
    for (int frame = 0; frame < 12; ++frame)
    {
        glm::mat4 pose(1.f);
        pose[3][0] = .25f*std::sin(float(frame));
        ClothContacts contacts;
        cloth.Step(mesh,{glm::value_ptr(pose),16},1.f/30,{2,0,0},.93f,.36f,3,contacts,out);
        for (size_t i = 0; i < 3; ++i)
        {
            const float distance = glm::distance(points[i],glm::make_vec3(out[i].Position));
            ASSERT_LT(distance,.006f);
            movement = std::max(movement,distance);
        }
    }
    EXPECT_GT(movement,.0001f);
}

TEST(Humanoid, RebuildPanelsKeepsAnimationSamplerAccessorsInBounds)
{
    StarterSettings walkSettings;
    walkSettings.Action = Motion::Walk;
    auto doc = MakeStarterRig(walkSettings);
    ASSERT_TRUE(doc.Model.contains("animations"));
    ASSERT_FALSE(doc.Model["animations"].empty());

    StarterSettings idleSettings = walkSettings;
    idleSettings.Action = Motion::Idle;
    RebuildPanels(doc, idleSettings);

    const size_t accessorCount = doc.Model["accessors"].size();
    for (const auto& anim : doc.Model["animations"])
    {
        for (const auto& sampler : anim["samplers"])
        {
            EXPECT_LT(sampler["input"].get<size_t>(), accessorCount);
            EXPECT_LT(sampler["output"].get<size_t>(), accessorCount);
        }
    }
}

TEST(Humanoid, SceneViewNavigationParityMatchesCameraGestures)
{
    using namespace Navigation;
    Settings settings;
    settings.LookSensitivity = 0.2f;
    settings.InvertY = false;
    settings.FastMoveMultiplier = 3.f;
    settings.ScrollWheelDollyEnabled = true;
    settings.ScrollWheelDollyReversed = false;

    CameraState state;
    SceneViewCameraGesture gesture;

    // Right-drag orbits with sensitivity & invertY
    gesture.BeginPress(Input::kMouseButton_Right, {100.f, 100.f}, false, false, false, false);
    EXPECT_TRUE(gesture.IsLooking());
    ApplyOrbitDelta(state, {50.f, 25.f}, settings);
    EXPECT_FLOAT_EQ(state.Yaw, 10.f);
    EXPECT_FLOAT_EQ(state.Pitch, 5.f);

    // Fly WASD + QE + Shift fast multiplier while RMB held
    FlyInput fly;
    fly.Forward = true;
    fly.Right = true;
    fly.Up = true;
    fly.Faster = true;
    EXPECT_TRUE(ApplyFlyStep(state, fly, 0.25f, settings));
    EXPECT_GT(state.Zoom, 1.f);
    EXPECT_LT(state.Pan.x, 0.f);
    EXPECT_GT(state.Pan.y, 0.f);
    gesture.EndPress(Input::kMouseButton_Right);

    // Alt + LMB orbits; Alt + Cmd/Ctrl + LMB pans; Space + LMB pans; Alt + RMB dollies
    gesture.BeginPress(Input::kMouseButton_Left, {0.f, 0.f}, true, false, false, false);
    EXPECT_TRUE(gesture.AltOrbiting);
    gesture.EndPress(Input::kMouseButton_Left);

    gesture.BeginPress(Input::kMouseButton_Left, {0.f, 0.f}, true, true, false, false);
    EXPECT_TRUE(gesture.Panning);
    gesture.EndPress(Input::kMouseButton_Left);

    gesture.BeginPress(Input::kMouseButton_Left, {0.f, 0.f}, false, false, false, true);
    EXPECT_TRUE(gesture.Panning);
    gesture.EndPress(Input::kMouseButton_Left);

    gesture.BeginPress(Input::kMouseButton_Right, {0.f, 0.f}, true, false, false, false);
    EXPECT_TRUE(gesture.Dollying);
    const float preDolly = state.Zoom;
    ApplyDollyDelta(state, 50.f);
    EXPECT_GT(state.Zoom, preDolly);
    gesture.EndPress(Input::kMouseButton_Right);

    // Scroll honors reversed and disabled settings
    const float z0 = state.Zoom;
    EXPECT_TRUE(ApplyScrollZoom(state, 1.f, settings));
    EXPECT_GT(state.Zoom, z0);
    settings.ScrollWheelDollyReversed = true;
    const float z1 = state.Zoom;
    EXPECT_TRUE(ApplyScrollZoom(state, 1.f, settings));
    EXPECT_LT(state.Zoom, z1);
    settings.ScrollWheelDollyEnabled = false;
    const float z2 = state.Zoom;
    EXPECT_FALSE(ApplyScrollZoom(state, 1.f, settings));
    EXPECT_FLOAT_EQ(state.Zoom, z2);

    // F and Shift+F frame region vs full character
    ApplyFrame(state, true);
    EXPECT_EQ(state.Frame, "Body");
    EXPECT_FLOAT_EQ(state.Zoom, 1.f);
    EXPECT_FLOAT_EQ(state.Pan.x, 0.f);
    ApplyFrame(state, false);
    EXPECT_TRUE(state.Frame.empty());
}

TEST(Humanoid, PreviewSamplesNormalMetallicRoughnessOcclusionAndEmissiveMaps)
{
    auto makeSolidPng = [](uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
        std::vector<uint8_t> pixels;
        for (int i = 0; i < 16; ++i)
        {
            pixels.push_back(r);
            pixels.push_back(g);
            pixels.push_back(b);
            pixels.push_back(a);
        }
        return Image::EncodePng(pixels, 4, 4);
    };

    auto buildQuadGlb = [&](const std::vector<std::vector<uint8_t>>& images,
                            nlohmann::json matExtra,
                            const nlohmann::json& pbrExtra) {
        CharacterDocument doc;
        const float pos[] = {-0.5f, -0.5f, 0.f,  0.5f, -0.5f, 0.f,  0.5f, 0.5f, 0.f,  -0.5f, 0.5f, 0.f};
        const float nrm[] = {0.f, 0.f, 1.f,      0.f, 0.f, 1.f,     0.f, 0.f, 1.f,    0.f, 0.f, 1.f};
        const float uv[]  = {0.f, 0.f,           1.f, 0.f,          1.f, 1.f,         0.f, 1.f};
        const uint16_t idx[] = {0, 1, 2, 0, 2, 3};

        std::string bin;
        auto append = [&](const void* ptr, size_t n) {
            const size_t offset = bin.size();
            bin.append(reinterpret_cast<const char*>(ptr), n);
            while (bin.size() % 4 != 0)
                bin.push_back('\0');
            return std::pair<size_t, size_t>{offset, n};
        };

        auto bvPos = append(pos, sizeof(pos));
        auto bvNrm = append(nrm, sizeof(nrm));
        auto bvUv  = append(uv, sizeof(uv));
        auto bvIdx = append(idx, sizeof(idx));

        nlohmann::json bufferViews = nlohmann::json::array({
            {{"buffer", 0}, {"byteOffset", bvPos.first}, {"byteLength", bvPos.second}, {"target", 34962}},
            {{"buffer", 0}, {"byteOffset", bvNrm.first}, {"byteLength", bvNrm.second}, {"target", 34962}},
            {{"buffer", 0}, {"byteOffset", bvUv.first},  {"byteLength", bvUv.second},  {"target", 34962}},
            {{"buffer", 0}, {"byteOffset", bvIdx.first}, {"byteLength", bvIdx.second}, {"target", 34963}}
        });
        nlohmann::json jsonImages = nlohmann::json::array();
        nlohmann::json jsonTextures = nlohmann::json::array();
        for (size_t i = 0; i < images.size(); ++i)
        {
            auto bv = append(images[i].data(), images[i].size());
            const size_t bvIndex = bufferViews.size();
            bufferViews.push_back({{"buffer", 0}, {"byteOffset", bv.first}, {"byteLength", bv.second}});
            jsonImages.push_back({{"bufferView", bvIndex}, {"mimeType", "image/png"}});
            jsonTextures.push_back({{"source", i}});
        }

        nlohmann::json pbr = {{"baseColorTexture", {{"index", 0}}},
                              {"metallicFactor", 1.0},
                              {"roughnessFactor", 1.0}};
        for (const auto& [k, v] : pbrExtra.items())
            pbr[k] = v;
        nlohmann::json mat = {{"name", "TestPbr"}, {"pbrMetallicRoughness", pbr}};
        for (const auto& [k, v] : matExtra.items())
            mat[k] = v;

        doc.Model = {
            {"asset", {{"version", "2.0"}}},
            {"scene", 0},
            {"scenes", {{{"nodes", {0}}}}},
            {"nodes", {{{"mesh", 0}}}},
            {"buffers", {{{"byteLength", bin.size()}}}},
            {"bufferViews", bufferViews},
            {"accessors", {
                {{"bufferView", 0}, {"componentType", 5126}, {"count", 4}, {"type", "VEC3"}, {"min", {-0.5, -0.5, 0.0}}, {"max", {0.5, 0.5, 0.0}}},
                {{"bufferView", 1}, {"componentType", 5126}, {"count", 4}, {"type", "VEC3"}},
                {{"bufferView", 2}, {"componentType", 5126}, {"count", 4}, {"type", "VEC2"}},
                {{"bufferView", 3}, {"componentType", 5123}, {"count", 6}, {"type", "SCALAR"}}
            }},
            {"images", jsonImages},
            {"textures", jsonTextures},
            {"materials", {mat}},
            {"meshes", {{{"name", "Quad"}, {"primitives", {{{"attributes", {{"POSITION", 0}, {"NORMAL", 1}, {"TEXCOORD_0", 2}}}, {"indices", 3}, {"material", 0}}}}}}}
        };

        const uint32_t binLen = static_cast<uint32_t>(bin.size());
        const uint32_t binType = 0x004E4942u;
        doc.Binary.resize(8 + bin.size());
        std::memcpy(doc.Binary.data(), &binLen, 4);
        std::memcpy(doc.Binary.data() + 4, &binType, 4);
        std::memcpy(doc.Binary.data() + 8, bin.data(), bin.size());
        return doc;
    };

    auto centerRgb = [](CharacterDocument& doc) {
        CharacterPreview view;
        view.Starter = false;
        view.Width = 64;
        view.Height = 64;
        EXPECT_TRUE(view.Load(doc));
        StarterSettings s;
        const auto& px = view.Render(doc, s, "Body");
        const size_t k = (32 * 64 + 32) * 4;
        return glm::ivec3(px[k], px[k + 1], px[k + 2]);
    };

    const auto basePng = makeSolidPng(180, 180, 180);
    const auto flatNrm = makeSolidPng(128, 128, 255);
    const auto tiltedNrm = makeSolidPng(255, 128, 140);
    const auto roughMr = makeSolidPng(0, 240, 0);
    const auto metalMr = makeSolidPng(0, 40, 255);
    const auto brightAo = makeSolidPng(255, 255, 255);
    const auto darkAo = makeSolidPng(20, 20, 20);
    const auto zeroEmissive = makeSolidPng(0, 0, 0);
    const auto redEmissive = makeSolidPng(255, 20, 20);

    // 1. Normal map changes shading
    auto docFlatNrm = buildQuadGlb({basePng, flatNrm}, {{"normalTexture", {{"index", 1}}}}, {});
    auto docTiltNrm = buildQuadGlb({basePng, tiltedNrm}, {{"normalTexture", {{"index", 1}}}}, {});
    EXPECT_NE(centerRgb(docFlatNrm), centerRgb(docTiltNrm));

    // 2. MetallicRoughness map changes shading
    auto docRough = buildQuadGlb({basePng, roughMr}, {}, {{"metallicRoughnessTexture", {{"index", 1}}}});
    auto docMetal = buildQuadGlb({basePng, metalMr}, {}, {{"metallicRoughnessTexture", {{"index", 1}}}});
    EXPECT_NE(centerRgb(docRough), centerRgb(docMetal));

    // 3. Occlusion map darkens ambient
    auto docBrightAo = buildQuadGlb({basePng, brightAo}, {{"occlusionTexture", {{"index", 1}}}}, {});
    auto docDarkAo   = buildQuadGlb({basePng, darkAo},   {{"occlusionTexture", {{"index", 1}}}}, {});
    const auto cBright = centerRgb(docBrightAo);
    const auto cDark = centerRgb(docDarkAo);
    EXPECT_GT(cBright.r + cBright.g + cBright.b, cDark.r + cDark.g + cDark.b);

    // 4. Emissive map adds glow
    auto docNoGlow  = buildQuadGlb({basePng, zeroEmissive}, {{"emissiveTexture", {{"index", 1}}}, {"emissiveFactor", {1.0, 1.0, 1.0}}}, {});
    auto docRedGlow = buildQuadGlb({basePng, redEmissive},  {{"emissiveTexture", {{"index", 1}}}, {"emissiveFactor", {1.0, 1.0, 1.0}}}, {});
    EXPECT_GT(centerRgb(docRedGlow).r, centerRgb(docNoGlow).r + 40);
}

TEST(Humanoid, FaceFeaturesRoundTripShippedPresetsAndTeethEyelashRender)
{
    auto doc = MakeStarterRig();
    FaceFeatures ff;
    ff.ShowTeeth = true;
    ff.Preview = TeethPreviewMode::Inspect;
    ff.JawOpen = 0.6f;
    ff.WornDown = 0.35f;
    ff.CentralGap = 0.55f;
    ff.UpperArchWidth = 0.7f;
    ff.GumExposure = 0.4f;
    ff.ShowEyelashes = true;
    ff.LashLength = 0.85f;
    ff.LashCurl = 0.75f;
    ff.NeckLength = 0.5f;
    ff.Regions = {0.2f, -0.1f, 0.3f, 0.4f, -0.2f, 0.1f};
    ff.Write(doc.Model);

    const auto loaded = FaceFeatures::Read(doc.Model);
    EXPECT_TRUE(loaded.ShowTeeth);
    EXPECT_NEAR(loaded.JawOpen, 0.6f, 1e-4f);
    EXPECT_NEAR(loaded.WornDown, 0.35f, 1e-4f);
    EXPECT_NEAR(loaded.CentralGap, 0.55f, 1e-4f);
    EXPECT_NEAR(loaded.LashLength, 0.85f, 1e-4f);
    EXPECT_NEAR(loaded.NeckLength, 0.5f, 1e-4f);
    EXPECT_NEAR(loaded.Regions[3], 0.4f, 1e-4f);

    // Non-destructive expression offsets
    FaceFeatures smilePreview = loaded;
    smilePreview.JawOpen = 0.1f;
    smilePreview.Preview = TeethPreviewMode::Smile;
    const auto es = smilePreview.EffectiveExpression();
    EXPECT_GT(es.JawOpen, smilePreview.JawOpen);
    EXPECT_NEAR(smilePreview.JawOpen, 0.1f, 1e-4f);
    smilePreview.Preview = TeethPreviewMode::Laugh;
    EXPECT_GT(smilePreview.EffectiveExpression().JawOpen, es.JawOpen);

    // Shipped presets
    const auto presets = ShippedFacePresets();
    ASSERT_EQ(presets.size(), 4u);
    EXPECT_STREQ(presets[0].Name, "Neutral");
    EXPECT_STREQ(presets[1].Name, "Anime");
    EXPECT_STREQ(presets[2].Name, "Sora");
    EXPECT_STREQ(presets[3].Name, "Lexi");

    // Teeth arch diagram responds to CentralGap / WornDown
    const auto diagA = RenderTeethArchDiagram(loaded, 220, 120);
    ASSERT_EQ(diagA.size(), size_t(220 * 120 * 4));
    FaceFeatures noGap = loaded;
    noGap.CentralGap = 0.f;
    noGap.WornDown = 0.f;
    const auto diagB = RenderTeethArchDiagram(noGap, 220, 120);
    EXPECT_NE(diagA, diagB);

    // Face measurements increase with neck length & head scale
    const auto mBase = ComputeFaceMeasurements(doc, noGap);
    FaceFeatures larger = noGap;
    larger.HeadScale = 0.6f;
    larger.NeckLength = 0.8f;
    const auto mLarger = ComputeFaceMeasurements(doc, larger);
    EXPECT_GT(mBase.IpdMm, 50.f);
    EXPECT_GT(mLarger.FaceWidthMm, mBase.FaceWidthMm);
    EXPECT_GT(mLarger.NeckLengthMm, mBase.NeckLengthMm);

    // Live render reflects teeth (ShowTeeth / CentralGap) and eyelashes (ShowEyelashes)
    StarterSettings s;
    CharacterPreview view;
    view.Width = 128;
    view.Height = 128;
    ASSERT_TRUE(view.Load(doc));
    view.Frame = "Mouth";

    FaceFeatures noTeeth = loaded;
    noTeeth.ShowTeeth = false;
    noTeeth.Write(doc.Model);
    const auto pxNoTeeth = view.Render(doc, s, "Face");

    loaded.Write(doc.Model);
    const auto pxTeeth = view.Render(doc, s, "Face");
    EXPECT_NE(pxNoTeeth, pxTeeth);

    view.Frame = "Eyes";
    FaceFeatures noLashes = loaded;
    noLashes.ShowEyelashes = false;
    noLashes.Write(doc.Model);
    const auto pxNoLashes = view.Render(doc, s, "Face");

    loaded.Write(doc.Model);
    const auto pxLashes = view.Render(doc, s, "Face");
    EXPECT_NE(pxNoLashes, pxLashes);
}

TEST(Humanoid, FootFeaturesRoundTripQuickShapesToeOutlineAndRender)
{
    auto doc = MakeStarterRig();
    FootFeatures f;
    f.ToeOffsetsMm = {0.f, 10.f, 3.f, -10.f, -22.f};
    f.ArchHeight = 0.72f;
    f.InstepHeight = 0.68f;
    f.ForefootWidth = 0.66f;
    f.ToeSpread = 0.45f;
    f.ToeCurl = 0.30f;
    f.AnklePitch = 12.f;
    f.Write(doc.Model);

    const auto loaded = FootFeatures::Read(doc.Model);
    EXPECT_NEAR(loaded.ToeOffsetsMm[1], 10.f, 1e-4f);
    EXPECT_NEAR(loaded.ToeOffsetsMm[4], -22.f, 1e-4f);
    EXPECT_NEAR(loaded.ArchHeight, 0.72f, 1e-4f);
    EXPECT_NEAR(loaded.ToeCurl, 0.30f, 1e-4f);
    EXPECT_NEAR(loaded.AnklePitch, 12.f, 1e-4f);

    // Quick shapes & toe outline presets
    FootFeatures q = loaded;
    ApplyFootQuickShape(q, 0); // Slender
    EXPECT_LT(q.ForefootWidth, 0.35f);
    ApplyFootQuickShape(q, 1); // Curled
    EXPECT_GT(q.ToeCurl, 0.5f);
    ApplyToeOutlinePreset(q, 2); // Level front
    EXPECT_NEAR(q.ToeOffsetsMm[1], 0.f, 1e-4f);

    // Shipped presets
    const auto presets = ShippedFootPresets();
    ASSERT_EQ(presets.size(), 4u);
    EXPECT_STREQ(presets[0].Name, "Defined instep");

    // Diagram responds to toe offsets
    const auto diagA = RenderToeOutlineDiagram(loaded, 240, 124);
    ASSERT_EQ(diagA.size(), size_t(240 * 124 * 4));
    const auto diagB = RenderToeOutlineDiagram(q, 240, 124);
    EXPECT_NE(diagA, diagB);

    // Measurements
    const auto mA = ComputeFootMeasurements(doc, loaded);
    EXPECT_GT(mA.LengthMm, 230.f);
    EXPECT_GT(mA.EuSize, 34.f);
    const auto mB = ComputeFootMeasurements(doc, q);
    EXPECT_LT(mB.ForefootWidthMm, mA.ForefootWidthMm);

    // Live render reflects toe offset change
    StarterSettings s;
    CharacterPreview view;
    view.Width = 128;
    view.Height = 128;
    ASSERT_TRUE(view.Load(doc));
    view.Frame = "Feet";
    loaded.Write(doc.Model);
    const auto pxA = view.Render(doc, s, "Feet");
    q.Write(doc.Model);
    const auto pxB = view.Render(doc, s, "Feet");
    EXPECT_NE(pxA, pxB);
}

TEST(Humanoid, GarmentCatalogPullPinTestsAndHeightRulerRender)
{
    const auto catalog = BuiltinGarmentCatalog();
    ASSERT_EQ(catalog.size(), 8u);
    for (const auto& item : catalog)
    {
        EXPECT_NE(std::string(item.Id), "");
        EXPECT_NE(std::string(item.Name), "");
        const auto thumb = RenderCatalogGarmentThumbnail(item, 64, 64);
        ASSERT_EQ(thumb.size(), size_t(64 * 64 * 4));
        // Ensure thumbnail has visible shading variation (not blank).
        uint8_t lo = 255, hi = 0;
        for (size_t i = 0; i < thumb.size(); i += 4)
        {
            lo = std::min(lo, thumb[i]);
            hi = std::max(hi, thumb[i]);
        }
        EXPECT_GT(hi - lo, 25);
    }

    // ApplyCatalogGarment on Starter enables Skirt and persists metadata
    StarterSettings s;
    auto doc = MakeStarterRig(s);
    FabricInspection fabric;
    const auto* skirt = FindCatalogGarment("knife_pleated_skirt");
    ASSERT_NE(skirt, nullptr);
    ApplyCatalogGarment(doc, s, fabric, *skirt, true);
    EXPECT_TRUE(s.Skirt);
    EXPECT_EQ(fabric.Selected, 4);
    EXPECT_TRUE(fabric.Visible[4]);
    EXPECT_EQ(doc.Model["asset"]["extras"]["activeGarmentCatalog"], "knife_pleated_skirt");

    // ApplyCatalogGarment on non-Starter stores reversible tint
    CharacterDocument imported;
    imported.Model = nlohmann::json::object();
    const auto* jacket = FindCatalogGarment("onyx_moto_jacket");
    ASSERT_NE(jacket, nullptr);
    ApplyCatalogGarment(imported, s, fabric, *jacket, false);
    ASSERT_TRUE(imported.Model["asset"]["extras"].contains("activeGarmentTint"));
    EXPECT_EQ(imported.Model["asset"]["extras"]["activeGarmentCatalog"], "onyx_moto_jacket");

    // GarmentTestState Pull + Pin round-trip, deformation, and Clear
    GarmentTestState tests;
    tests.Pins.push_back({1, glm::vec3(0.f, 1.1f, 0.1f), glm::vec3(0.15f, 1.15f, 0.2f), 0.25f, false});
    tests.Pins.push_back({1, glm::vec3(0.f, 1.1f, 0.1f), glm::vec3(0.f, 1.1f, 0.1f), 0.10f, true});
    tests.Write(doc.Model);
    const auto roundTrip = GarmentTestState::Read(doc.Model);
    ASSERT_EQ(roundTrip.Pins.size(), 2u);
    EXPECT_FALSE(roundTrip.Pins[0].Pinned);
    EXPECT_TRUE(roundTrip.Pins[1].Pinned);

    const glm::vec3 sampleFree(0.1f, 1.1f, 0.1f);
    const glm::vec3 movedFree = roundTrip.Apply(sampleFree, 1);
    EXPECT_GT(glm::distance(movedFree, sampleFree), 0.05f);
    const glm::vec3 samplePinned(0.f, 1.1f, 0.1f);
    const glm::vec3 movedPinned = roundTrip.Apply(samplePinned, 1);
    EXPECT_LT(glm::distance(movedPinned, samplePinned), glm::distance(movedFree, sampleFree));

    GarmentTestState::Clear(doc.Model);
    EXPECT_TRUE(GarmentTestState::Read(doc.Model).Pins.empty());

    // Height ruler draws right-edge pixels on Clothing when enabled, omits when disabled
    CharacterPreview view;
    view.Width = 240;
    view.Height = 200;
    ASSERT_TRUE(view.Load(doc));
    view.Frame = "Body";
    view.ShowHeightRuler = true;
    const auto withRuler = view.Render(doc, s, "Clothing");
    view.ShowHeightRuler = false;
    const auto noRuler = view.Render(doc, s, "Clothing");
    size_t rightEdgeDiffs = 0;
    size_t leftEdgeDiffs = 0;
    for (int y = 0; y < 200; ++y)
    {
        for (int x = 240 - 72; x < 240; ++x)
        {
            const size_t k = size_t((y * 240 + x) * 4);
            if (withRuler[k] != noRuler[k] || withRuler[k + 1] != noRuler[k + 1] ||
                withRuler[k + 2] != noRuler[k + 2])
                ++rightEdgeDiffs;
        }
        for (int x = 0; x < 32; ++x)
        {
            const size_t k = size_t((y * 240 + x) * 4);
            if (withRuler[k] != noRuler[k] || withRuler[k + 1] != noRuler[k + 1] ||
                withRuler[k + 2] != noRuler[k + 2])
                ++leftEdgeDiffs;
        }
    }
    EXPECT_GT(rightEdgeDiffs, 80u);
    EXPECT_EQ(leftEdgeDiffs, 0u);

    // Skeleton garment mask leaves head/hands/feet untinted and selects matching torso/leg joints
    EXPECT_FLOAT_EQ(CharacterPreview::JointGarmentMaskWeight("Head", 1), 0.f);
    EXPECT_FLOAT_EQ(CharacterPreview::JointGarmentMaskWeight("NeckTwist01", 1), 0.f);
    EXPECT_FLOAT_EQ(CharacterPreview::JointGarmentMaskWeight("L_Hand", 1), 0.f);
    EXPECT_FLOAT_EQ(CharacterPreview::JointGarmentMaskWeight("L_Hand", 4), 0.f);
    EXPECT_FLOAT_EQ(CharacterPreview::JointGarmentMaskWeight("L_Foot", 4), 0.f);
    EXPECT_FLOAT_EQ(CharacterPreview::JointGarmentMaskWeight("Spine02", 1), 1.f);
    EXPECT_FLOAT_EQ(CharacterPreview::JointGarmentMaskWeight("L_Upperarm", 1), 1.f);
    EXPECT_FLOAT_EQ(CharacterPreview::JointGarmentMaskWeight("L_Thigh", 4), 1.f);
    EXPECT_FLOAT_EQ(CharacterPreview::JointGarmentMaskWeight("R_Calf", 4), 1.f);
    EXPECT_FLOAT_EQ(CharacterPreview::JointGarmentMaskWeight("L_Thigh", 1), 0.f);
}

TEST(Humanoid, ParallelRenderMatchesSerialAndInteractiveResizeScalesPan)
{
    StarterSettings settings;
    auto doc = MakeStarterRig(settings);
    CharacterPreview serialPreview;
    CharacterPreview parallelPreview;
    ASSERT_TRUE(serialPreview.Load(doc));
    ASSERT_TRUE(parallelPreview.Load(doc));
    ASSERT_TRUE(serialPreview.Resize(320.f, 240.f));
    ASSERT_TRUE(parallelPreview.Resize(320.f, 240.f));

    const auto serialPixels = serialPreview.Render(doc, settings, "Body", nullptr, nullptr);
    JobSystem::WorkStealingThreadPool pool(4);
    const auto parallelPixels = parallelPreview.Render(doc, settings, "Body", nullptr, &pool);
    EXPECT_EQ(serialPixels, parallelPixels);

    // Interactive maxEdge caps resolution and keeps Pan scaled across settle.
    ASSERT_TRUE(serialPreview.Resize(1600.f, 900.f, 480.f));
    EXPECT_EQ(serialPreview.Width, 480);
    EXPECT_EQ(serialPreview.Height, 270);
    serialPreview.Pan = {20.f, -10.f};
    ASSERT_TRUE(serialPreview.Resize(1600.f, 900.f, 1100.f));
    EXPECT_EQ(serialPreview.Width, 1100);
    EXPECT_EQ(serialPreview.Height, 619);
    const float ratio = 619.f / 270.f;
    EXPECT_NEAR(serialPreview.Pan.x, 20.f * ratio, 0.01f);
    EXPECT_NEAR(serialPreview.Pan.y, -10.f * ratio, 0.01f);

    // Default 2-arg Resize keeps exact resolution up to 1600px.
    ASSERT_TRUE(serialPreview.Resize(1099.f, 652.f));
    EXPECT_EQ(serialPreview.Width, 1099);
    EXPECT_EQ(serialPreview.Height, 652);
}

TEST(Humanoid, MirrorJointEditUpdatesOppositeSliderAngles)
{
    auto doc = MakeStarterRig();
    const auto& nodes = doc.Model["nodes"];
    size_t leftArm = nodes.size();
    size_t rightArm = nodes.size();
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        const auto name = nodes[i].value("name", std::string());
        if (name == "LeftUpperArm")
            leftArm = i;
        else if (name == "RightUpperArm")
            rightArm = i;
    }
    ASSERT_LT(leftArm, nodes.size());
    ASSERT_LT(rightArm, nodes.size());

    JointPoseAngles state;
    state.Register(nodes[leftArm], leftArm);
    state.Register(nodes[rightArm], rightArm);

    // Edit LeftUpperArm Pitch and Yaw with mirror enabled.
    state.SetAxis(doc.Model, leftArm, 0, 30.f, true, true);
    state.SetAxis(doc.Model, leftArm, 1, 20.f, true, true);

    // Now edit only RightUpperArm Roll; mirrored Pitch and Yaw must stay intact.
    state.SetAxis(doc.Model, rightArm, 2, 15.f, true, false);

    const auto& r = doc.Model["nodes"][rightArm]["rotation"];
    const glm::quat actual(r[3].get<float>(), r[0].get<float>(), r[1].get<float>(), r[2].get<float>());
    const glm::quat expected(glm::radians(glm::vec3(30.f, -20.f, 15.f)));
    EXPECT_NEAR(std::abs(glm::dot(actual, expected)), 1.f, 1e-4f);
}

TEST(Humanoid, SilhouetteInsideRejectsNegativeCoordinatesOnLargeImages)
{
    Image::Image8 image;
    image.Valid = true;
    image.Width = 512;
    image.Height = 512;
    image.Pixels.assign(size_t(image.Width) * image.Height * 4, 0);
    // Fill a solid foreground block touching x = 0 and y = 0 (corner stays transparent).
    for (int y = 0; y < 64; ++y)
    {
        for (int x = 0; x < 64; ++x)
        {
            if (x == 0 && y == 0)
                continue;
            const size_t k = (size_t(y) * image.Width + x) * 4;
            image.Pixels[k + 0] = 200;
            image.Pixels[k + 1] = 200;
            image.Pixels[k + 2] = 200;
            image.Pixels[k + 3] = 255;
        }
    }
    const DrawingFit::Silhouette outline(image, 0, int(image.Height) - 1);
    ASSERT_TRUE(outline.Inside(0.f, 10.f));
    ASSERT_TRUE(outline.Inside(10.f, 0.f));
    EXPECT_FALSE(outline.Inside(-1.f, 10.f));
    EXPECT_FALSE(outline.Inside(10.f, -1.f));
}

TEST(Humanoid, BakeStarterComposesAuthoredHairRotationInIdle)
{
    StarterSettings settings;
    auto source = MakeStarterRig(settings);
    size_t hair = source.Model["nodes"].size();
    for (size_t i = 0; i < source.Model["nodes"].size(); ++i)
        if (source.Model["nodes"][i].value("name", std::string()) == "Hair")
            hair = i;
    ASSERT_LT(hair, source.Model["nodes"].size());

    const glm::quat authored = glm::angleAxis(glm::radians(25.f), glm::vec3(0.f, 1.f, 0.f));
    source.Model["nodes"][hair]["rotation"] = {authored.x, authored.y, authored.z, authored.w};

    const auto baked = BakeStarter(source, settings);
    const auto& idle = baked.Model.at("animations").at(0);
    size_t samplerIndex = idle.at("samplers").size();
    for (const auto& channel : idle.at("channels"))
        if (channel.at("target").at("node").get<size_t>() == hair &&
            channel.at("target").at("path").get<std::string>() == "rotation")
            samplerIndex = channel.at("sampler").get<size_t>();
    ASSERT_LT(samplerIndex, idle.at("samplers").size());

    const auto keys = Stream(baked, idle.at("samplers").at(samplerIndex).at("output").get<size_t>());
    ASSERT_GE(keys.size(), 4u);
    const glm::quat frame0(keys[3], keys[0], keys[1], keys[2]);
    EXPECT_NEAR(std::abs(glm::dot(frame0, authored)), 1.f, 1e-4f);
}

TEST(Humanoid, SculptCorrectiveSkipsUnriggedAndKeepsOriginalIndex)
{
    CharacterDocument unrigged;
    unrigged.Model = {{"asset", {{"extras", {{"luciaSculpt", {{0.f, 0.f, 0.f, .1f, 0.f, 0.f, .2f, 0}}}}}}}};
    const auto before = unrigged.Model;
    EXPECT_FALSE(CaptureCorrective(unrigged));
    EXPECT_EQ(unrigged.Model, before);

    auto doc = MakeStarterRig();
    auto& extras = doc.Model["asset"]["extras"];
    // Entry 0 is skipped (non-positive radius); entry 1 is valid and bound as a corrective at index "1".
    extras["luciaSculpt"] = {
        {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0},
        {0.f, 0.f, 0.f, .1f, 0.f, 0.f, .2f, 0}
    };
    ASSERT_TRUE(CaptureCorrective(doc));
    ASSERT_TRUE(extras.contains("correctives") && extras["correctives"].contains("1"));

    // Move a joint far from the captured pose; the corrective must fade stroke 1.
    const size_t joint = doc.Model["skins"][0]["joints"][0].get<size_t>();
    doc.Model["nodes"][joint]["rotation"] = {0.f, .70710678f, 0.f, .70710678f};
    const auto strokes = Strokes(doc);
    ASSERT_EQ(strokes.size(), 1u);
    EXPECT_LT(strokes[0].Delta.x, .05f);
}

TEST(Humanoid, ApplySculptValidatesAllPrimitivesBeforeMutating)
{
    auto doc = MakeStarterRig();
    ASSERT_GE(doc.Model["meshes"].size(), 2u);
    doc.Model["asset"]["extras"]["luciaSculpt"] = {{0.f, 1.f, 0.f, .05f, 0.f, 0.f, 2.f, 0}};
    const size_t lastPos = doc.Model["meshes"].back()["primitives"][0]["attributes"]["POSITION"].get<size_t>();
    doc.Model["accessors"][lastPos]["sparse"] = nlohmann::json::object();

    const auto binaryBefore = doc.Binary;
    const auto modelBefore = doc.Model;
    EXPECT_FALSE(ApplySculpt(doc));
    EXPECT_EQ(doc.Binary, binaryBefore);
    EXPECT_EQ(doc.Model, modelBefore);

    auto badPos = MakeStarterRig();
    badPos.Model["asset"]["extras"]["luciaSculpt"] = {{0.f, 1.f, 0.f, .05f, 0.f, 0.f, 2.f, 0}};
    badPos.Model["meshes"][0]["primitives"][0]["attributes"]["POSITION"] = "invalid";
    EXPECT_NO_THROW(EXPECT_FALSE(ApplySculpt(badPos)));

    auto badView = MakeStarterRig();
    badView.Model["asset"]["extras"]["luciaSculpt"] = {{0.f, 1.f, 0.f, .05f, 0.f, 0.f, 2.f, 0}};
    const size_t firstPos = badView.Model["meshes"][0]["primitives"][0]["attributes"]["POSITION"].get<size_t>();
    badView.Model["accessors"][firstPos]["bufferView"] = "invalid";
    EXPECT_NO_THROW(EXPECT_FALSE(ApplySculpt(badView)));
}

TEST(Humanoid, LiveFaceRejectsOutOfBoundsVertexIndices)
{
    Mesh mesh;
    mesh.Vertices.resize(2);
    MorphTarget map;
    map.Name = "Humanoid.DNA.0";
    map.VertexIndices = {1u, 0u};
    map.PositionDeltas = {0.f, 1.e-10f, 0.f, 0.f, 2.e-10f, 0.f};
    mesh.MorphTargets.push_back(std::move(map));

    const std::array<DnaPoint, 2> neutral{{{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}}};
    const std::array<DnaPoint, 2> pose{{{0.f, 10.f, 0.f}, {0.f, 20.f, 0.f}}};

    Vector<Vertex> out;
    ASSERT_TRUE(LiveFace::ApplyPose(mesh, 1.f, neutral, pose, out));
    EXPECT_NEAR(out[1].Position[1], .1f, 1.e-5f);
    EXPECT_NEAR(out[0].Position[1], .2f, 1.e-5f);

    mesh.MorphTargets[0].VertexIndices = {0u, 2u};
    EXPECT_FALSE(LiveFace::ApplyPose(mesh, 1.f, neutral, pose, out));
}

TEST(Humanoid, FacePlaybackRejectsEmptyTracksAndNonFiniteTime)
{
    FaceClip emptyTrack;
    emptyTrack.Names = {"a"};
    emptyTrack.Tracks = {{}};
    EXPECT_TRUE(emptyTrack.Sample(0.f).empty());

    FaceClip mismatchedTracks;
    mismatchedTracks.Names = {"a", "b"};
    mismatchedTracks.Tracks = {{0.f, 1.f}, {}};
    EXPECT_TRUE(mismatchedTracks.Sample(0.f).empty());

    FacePlayback playback;
    FaceClip valid;
    ASSERT_TRUE(valid.Load({{"name", "Blink"}, {"fps", 30}, {"tracks", {{"a", {0, 1}}}}}));
    playback.Clips.push_back(std::move(valid));

    bool called = false;
    auto sample = [](void* player, const char* const*, const float*, size_t, void*, ReceivePose) {
        *static_cast<bool*>(player) = true;
        return true;
    };

    playback.Time = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(playback.Evaluate(&called, sample));
    EXPECT_FALSE(playback.Active);
    EXPECT_FALSE(called);

    playback.Time = std::numeric_limits<float>::infinity();
    EXPECT_FALSE(playback.Evaluate(&called, sample));
    EXPECT_FALSE(playback.Active);
    EXPECT_FALSE(called);

    playback.Time = 0.f;
    EXPECT_TRUE(playback.Evaluate(&called, sample));
    EXPECT_TRUE(playback.Active);
    EXPECT_TRUE(called);
}

TEST(Humanoid, ClothRotationRemovesScaleAndHandlesDegenerateBasis)
{
    const glm::dmat3 rotY90 = glm::mat3_cast(glm::angleAxis(std::numbers::pi * 0.5, glm::dvec3(0., 1., 0.)));
    const glm::dquat expected90 = ClothRotation(rotY90);
    const glm::dquat uniformScaled = ClothRotation(rotY90 * 2.0);
    const glm::dmat3 nonUniformScale(glm::dvec3(2.0, 0., 0.), glm::dvec3(0., 0.5, 0.), glm::dvec3(0., 0., 3.0));
    const glm::dquat nonUniformScaled = ClothRotation(rotY90 * nonUniformScale);

    EXPECT_NEAR(glm::length(uniformScaled), 1.0, 1.e-5);
    EXPECT_NEAR(std::abs(glm::dot(uniformScaled, expected90)), 1.0, 1.e-5);
    EXPECT_NEAR(glm::length(nonUniformScaled), 1.0, 1.e-5);
    EXPECT_NEAR(std::abs(glm::dot(nonUniformScaled, expected90)), 1.0, 1.e-5);

    const glm::dvec3 rotated = uniformScaled * glm::dvec3(1., 0., 0.);
    EXPECT_NEAR(rotated.x, 0.0, 1.e-5);
    EXPECT_NEAR(rotated.y, 0.0, 1.e-5);
    EXPECT_NEAR(rotated.z, -1.0, 1.e-5);

    const glm::dmat3 rotY180 = glm::mat3_cast(glm::angleAxis(std::numbers::pi, glm::dvec3(0., 1., 0.)));
    const glm::dquat expected180 = ClothRotation(rotY180);
    const glm::dquat scaled180 = ClothRotation(rotY180 * 3.0);
    EXPECT_NEAR(glm::length(scaled180), 1.0, 1.e-5);
    EXPECT_NEAR(std::abs(glm::dot(scaled180, expected180)), 1.0, 1.e-5);

    const glm::dquat zeroScale = ClothRotation(glm::dmat3(0.0));
    EXPECT_TRUE(std::isfinite(zeroScale.w) && std::isfinite(zeroScale.x) &&
                std::isfinite(zeroScale.y) && std::isfinite(zeroScale.z));
    EXPECT_NEAR(glm::length(zeroScale), 1.0, 1.e-5);
    EXPECT_NEAR(std::abs(zeroScale.w), 1.0, 1.e-5);

    glm::dmat3 oneZeroColumn = rotY90;
    oneZeroColumn[1] = glm::dvec3(0.0);
    const glm::dquat partialZero = ClothRotation(oneZeroColumn);
    EXPECT_TRUE(std::isfinite(partialZero.w) && std::isfinite(partialZero.x) &&
                std::isfinite(partialZero.y) && std::isfinite(partialZero.z));
    EXPECT_NEAR(glm::length(partialZero), 1.0, 1.e-5);
}

TEST(Humanoid, RuntimePrebuiltBinaryMatchesPackageManifest)
{
    const std::filesystem::path manifestPath =
        std::filesystem::path(GE_REPO_SOURCE_DIR) / "Packages/humanoid/package.json";
    std::ifstream stream(manifestPath);
    ASSERT_TRUE(stream.is_open()) << manifestPath;
    const nlohmann::json manifest = nlohmann::json::parse(stream);
    ASSERT_TRUE(manifest.contains("modules") && manifest["modules"].is_array());

    int runtimeCppModules = 0;
    for (const auto& entry : manifest["modules"])
    {
        if (entry.value("kind", "") != "Runtime" || entry.value("lang", "") != "Cpp")
            continue;
        ++runtimeCppModules;
        const std::string moduleName = entry.at("name").get<std::string>();
        const std::string prebuiltRel = entry.at("prebuilt").get<std::string>();
        const std::filesystem::path prebuiltDir =
            std::filesystem::path(GE_HUMANOID_PREBUILT_DIR) / prebuiltRel;
        const auto lookup = NativeScripting::FindPrebuiltModule(
            prebuiltDir, NativeScripting::HostToolchainFingerprint(), moduleName, "");
        EXPECT_FALSE(lookup.Dll.empty())
            << "Declared runtime C++ module '" << moduleName << "' not found under "
            << prebuiltDir << " (" << lookup.Reason << ")";
    }
    EXPECT_EQ(runtimeCppModules, 1);
}

struct HumanoidPanelTestAccess
{
    static void Bind(HumanoidPanel& panel) { panel.OnLayoutBound(); }
};

TEST(Humanoid, SearchFilterDeferredRefreshSkipsDetachedOrDestroyedPanel)
{
    UIManager manager(nullptr);
    auto rootOwned = std::make_unique<UIElement>();
    UIElement* root = rootOwned.get();
    manager.SetRoot(std::move(rootOwned));

    auto attachPanel = [&]() {
        auto panelOwned = std::make_unique<HumanoidPanel>();
        HumanoidPanel* panel = panelOwned.get();

        auto searchOwned = std::make_unique<SearchFieldWithFilter>();
        searchOwned->SetId("HumanoidSearch");
        SearchFieldWithFilter* search = searchOwned.get();
        panel->AddChild(std::move(searchOwned));

        auto nameOwned = std::make_unique<Label>();
        nameOwned->SetId("CharacterName");
        Label* nameLabel = nameOwned.get();
        panel->AddChild(std::move(nameOwned));

        auto fieldsOwned = std::make_unique<UIElement>();
        fieldsOwned->SetId("CharacterFields");
        panel->AddChild(std::move(fieldsOwned));

        root->AddChild(std::move(panelOwned));
        HumanoidPanelTestAccess::Bind(*panel);
        return std::tuple{panel, search, nameLabel};
    };

    // Detaching removes the panel from the UIManager without freeing it, letting
    // the test observe deterministically whether the deferred Refresh() still ran.
    {
        auto [panel, search, nameLabel] = attachPanel();
        nameLabel->SetText("SENTINEL");
        ASSERT_NE(search->GetField(), nullptr);
        ASSERT_TRUE(search->GetField()->OnChar('s'));

        auto detached = root->TakeChild(panel);
        ASSERT_NE(detached, nullptr);
        manager.DrainDeferredActionsOnce();
        EXPECT_EQ(nameLabel->GetText(), "SENTINEL");
    }

    // Destroying the panel before draining must not touch freed memory.
    {
        auto [panel, search, nameLabel] = attachPanel();
        (void)nameLabel;
        ASSERT_NE(search->GetField(), nullptr);
        ASSERT_TRUE(search->GetField()->OnChar('h'));
        root->RemoveChild(panel);
        manager.DrainDeferredActionsOnce();
    }
}

TEST(Humanoid, ColorSwatchClickHandlesMaterialWithoutPbrMetallicRoughness)
{
    auto doc = MakeStarterRig();
    ASSERT_TRUE(doc.Model.contains("materials") && doc.Model["materials"].is_array() &&
                !doc.Model["materials"].empty());
    doc.Model["materials"][0].erase("pbrMetallicRoughness");
    ASSERT_FALSE(doc.Model["materials"][0].contains("pbrMetallicRoughness"));

    const std::filesystem::path tempGlb =
        std::filesystem::temp_directory_path() / "lucia_humanoid_no_pbr_test.glb";
    {
        std::ofstream out(tempGlb, std::ios::binary | std::ios::trunc);
        const std::string encoded = doc.Encode();
        out.write(encoded.data(), static_cast<std::streamsize>(encoded.size()));
    }
    struct Cleanup
    {
        std::filesystem::path Path;
        ~Cleanup()
        {
            std::error_code ec;
            std::filesystem::remove(Path, ec);
        }
    } cleanup{tempGlb};

    UIManager manager(nullptr);
    auto rootOwned = std::make_unique<UIElement>();
    auto panelOwned = std::make_unique<HumanoidPanel>();
    HumanoidPanel* panel = panelOwned.get();
    auto fieldsOwned = std::make_unique<UIElement>();
    fieldsOwned->SetId("CharacterFields");
    panel->AddChild(std::move(fieldsOwned));
    rootOwned->AddChild(std::move(panelOwned));
    manager.SetRoot(std::move(rootOwned));

    bool pickerOpened = false;
    ColorPickerCallbacks capturedCallbacks;
    panel->SetOpenColorPickerWindow([&](uint32, float, ColorPickerCallbacks callbacks) {
        pickerOpened = true;
        capturedCallbacks = std::move(callbacks);
    });

    ASSERT_EQ(panel->OpenFile(tempGlb), "");
    UIElement* swatch = panel->FindById("HumanoidColor0"_sid);
    ASSERT_NE(swatch, nullptr);

    UIEvent click;
    click.Id = kEventMouseDown;
    ASSERT_NO_THROW(swatch->DispatchEvent<kEventMouseDown>(click));
    EXPECT_TRUE(pickerOpened);
    ASSERT_TRUE(capturedCallbacks.onCancel);
    ASSERT_TRUE(capturedCallbacks.onApply);
    ASSERT_NO_THROW(capturedCallbacks.onCancel());
    ASSERT_NO_THROW(capturedCallbacks.onApply(0xff336699u, true));
}

TEST(Humanoid, LayeredGarmentsOfSameKindCollideAgainstEachOther)
{
    auto makePanel = [](float halfW, float yLow, float yHigh, float z) {
        Mesh mesh;
        mesh.Vertices.resize(3);
        const glm::vec3 corners[] = {{-halfW, yLow, z}, {halfW, yLow, z}, {0.f, yHigh, z}};
        for (size_t i = 0; i < 3; ++i)
        {
            std::copy_n(glm::value_ptr(corners[i]), 3, mesh.Vertices[i].Position);
            mesh.Vertices[i].Normal[2] = 1.f;
        }
        mesh.Indices = {0, 1, 2};
        return mesh;
    };

    const Mesh innerMesh = makePanel(.3f, .3f, .8f, .24f);
    const Mesh outerMesh = makePanel(.04f, .42f, .6f, .248f);
    LiveCloth innerCloth, outerCloth;
    Vector<Vertex> innerOut, outerOut;

    constexpr int kTopKind = 1;
    for (int frame = 0; frame < 12; ++frame)
    {
        ClothContacts contacts;
        contacts.Layer = 0;
        innerCloth.Step(innerMesh, {}, 1.f / 60.f, {}, 1.f, 0.f, kTopKind, contacts, innerOut);
        contacts.Layer = 1;
        outerCloth.Step(outerMesh, {}, 1.f / 60.f, {0.f, 0.f, -24.f}, .4f, .8f, kTopKind, contacts, outerOut);
    }

    float innerMinZ = innerOut[0].Position[2];
    for (const auto& v : innerOut)
        innerMinZ = std::min(innerMinZ, v.Position[2]);

    for (const auto& v : outerOut)
        EXPECT_GE(v.Position[2], innerMinZ + .003f);
}

TEST(Humanoid, ImportedFacialRigEyesDetectedAndSidecarStrandGroomsLoadOnImportedHumanoid)
{
    // Build a valid GLB resembling an imported character (with FACIAL_L_Eye / FACIAL_R_Eye
    // child joints under Head, faceFeatures extras, and sidecar StrandGroom strands).
    auto doc = MakeStarterRig();
    doc.Model["asset"].erase("extras");
    size_t headIdx = SIZE_MAX;
    for (size_t i = 0; i < doc.Model["nodes"].size(); ++i)
    {
        if (doc.Model["nodes"][i].value("name", std::string()) == "Head")
        {
            headIdx = i;
            break;
        }
    }
    ASSERT_NE(headIdx, SIZE_MAX);
    const size_t eyeL = doc.Model["nodes"].size();
    doc.Model["nodes"].push_back({{"name", "FACIAL_L_Eye"}, {"translation", {-0.032, 0.04, 0.08}}});
    const size_t eyeR = doc.Model["nodes"].size();
    doc.Model["nodes"].push_back({{"name", "FACIAL_R_Eye"}, {"translation", {0.032, 0.04, 0.08}}});
    doc.Model["nodes"][headIdx]["children"].push_back(eyeL);
    doc.Model["nodes"][headIdx]["children"].push_back(eyeR);
    doc.Model["asset"]["extras"]["faceFeatures"] = {
        {"showTeeth", true}, {"jawOpen", 0.25f}, {"lashLength", 0.7f}
    };

    CharacterDocument reopened;
    std::string err;
    ASSERT_TRUE(reopened.Open(doc.Encode(), err)) << err;

    const auto frame = CharacterPreview::DetectHeadFaceFrame(reopened);
    ASSERT_TRUE(frame.has_value()) << "Expected FACIAL_L_Eye / FACIAL_R_Eye to resolve HeadFaceFrame";
    EXPECT_GT(frame->UnitsPerCm, 0.001f);

    const auto ff = FaceFeatures::Read(reopened.Model);
    EXPECT_TRUE(ff.ShowTeeth);
    EXPECT_NEAR(ff.JawOpen, 0.25f, 1e-4f);
    EXPECT_NEAR(ff.LashLength, 0.7f, 1e-4f);

    CharacterPreview preview;
    preview.Starter = false;
    ASSERT_TRUE(preview.Load(reopened));
    ASSERT_TRUE(preview.ImportedFace.has_value());

    // Build synthetic StrandGroom binary payload anchored on the head mesh surface (in cm)
    auto encodeStrand = [](std::string& buf, const std::vector<glm::vec3>& pts) {
        const uint16_t count = static_cast<uint16_t>(pts.size());
        buf.append(reinterpret_cast<const char*>(&count), sizeof(count));
        for (const auto& p : pts)
        {
            const float xyz[3] = {p.x, p.y, p.z};
            buf.append(reinterpret_cast<const char*>(xyz), sizeof(xyz));
        }
    };
    ModelAsset loadedModel(GUID::Generate(), "ImportedCharacter.glb");
    const std::string glbBytes = reopened.Encode();
    ASSERT_TRUE(loadedModel.LoadFromData({reinterpret_cast<const uint8*>(glbBytes.data()), glbBytes.size()}));
    const Mesh* faceMesh = &loadedModel.GetMeshes()[0];
    for (const auto& m : loadedModel.GetMeshes())
        if (m.Name == "Face") { faceMesh = &m; break; }
    ASSERT_GE(faceMesh->Vertices.size(), 4u);
    const auto vCm = [&](size_t idx) {
        const auto& v = faceMesh->Vertices[idx % faceMesh->Vertices.size()];
        return glm::vec3(v.Position[0] * 100.f, v.Position[1] * 100.f, v.Position[2] * 100.f);
    };
    const glm::vec3 r0 = vCm(0), r1 = vCm(faceMesh->Vertices.size() / 3);
    const glm::vec3 b0 = vCm(faceMesh->Vertices.size() / 2), b1 = vCm((faceMesh->Vertices.size() * 2) / 3);
    std::string scalpBin, browBin;
    encodeStrand(scalpBin, {r0, r0 + glm::vec3(0.f, -3.f, -1.f), r0 + glm::vec3(0.f, -6.f, -2.f)});
    encodeStrand(scalpBin, {r1, r1 + glm::vec3(0.f, -3.f, -1.f), r1 + glm::vec3(0.f, -6.f, -2.f)});
    encodeStrand(browBin, {b0, b0 + glm::vec3(0.5f, 0.2f, 0.1f)});
    encodeStrand(browBin, {b1, b1 + glm::vec3(-0.5f, 0.2f, 0.1f)});

    EXPECT_TRUE(preview.LoadSidecarGrooms(scalpBin, browBin));
    EXPECT_EQ(preview.Scalp.Count(), 2u);
    EXPECT_EQ(preview.Brows.Count(), 2u);

    // Also verify Lucia's HumanoidRig loader parses the imported character rig mapping format
    const std::string rigJson = R"({
        "version": 1,
        "auto": true,
        "boneMap": [
            {"canonical": "Hips", "sourceBoneName": "pelvis", "sourceBoneOccurrence": 0, "retargetPoseRotation": [1,0,0,0]},
            {"canonical": "Head", "sourceBoneName": "head", "sourceBoneOccurrence": 0, "retargetPoseRotation": [1,0,0,0]},
            {"canonical": "LeftEye", "sourceBoneName": "FACIAL_L_Eye", "sourceBoneOccurrence": 0, "retargetPoseRotation": [1,0,0,0]},
            {"canonical": "RightEye", "sourceBoneName": "FACIAL_R_Eye", "sourceBoneOccurrence": 0, "retargetPoseRotation": [1,0,0,0]}
        ],
        "chains": [{"kind": "Head", "start": "Head", "end": "Head", "includeBones": ["Head"]}],
        "translationBones": ["Hips"],
        "attachments": []
    })";
    Animation::HumanoidRig rig(GUID::Generate(), "ImportedCharacter.humanoidrig");
    ASSERT_TRUE(rig.LoadFromData({reinterpret_cast<const uint8*>(rigJson.data()), rigJson.size()}));
    EXPECT_EQ(rig.BoneMap().size(), 4u);
}

}
