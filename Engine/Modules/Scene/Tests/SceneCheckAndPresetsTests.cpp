#include "AssetRuntime/PlayBuildContentCheck.h"
#include "Scene/ComponentPreset.h"
#include "Scene/SceneCheck.h"

#include <gtest/gtest.h>

using namespace GameEngine::Scene;
using namespace GameEngine::Assets;
using GameEngine::Mathematics::Vector3;

TEST(SceneCheckTests, DetectsAndFixesCoreRules)
{
    SceneCheckEntity valid{};
    valid.EntityId = 1;
    valid.Name = "Crate";
    valid.Components = {"MeshRenderer"};
    valid.ContentSignature = "crate.mesh";
    valid.HasRenderable = true;

    SceneCheckEntity dup = valid;
    dup.EntityId = 2;
    dup.Name = "Crate (1)";

    SceneCheckEntity broken{};
    broken.EntityId = 3;
    broken.Name = "Broken";
    broken.HasRenderable = true;
    broken.Scale = Vector3(1.0f, 0.0f, 1.0f);
    broken.References.push_back(SceneCheckReference{"Script", "target", 999, true, true});
    broken.References.push_back(SceneCheckReference{"Script", "optional", 0, true, false});
    broken.MissingAssetPaths.push_back("textures/missing.png");
    broken.RangeFields.push_back(SceneCheckRangeField{"Light", "intensity", 25.0, 0.0, 10.0});
    broken.TilemapUncoveredCells = 4;
    broken.TilemapMissingColliderCells = 2;

    SceneCheckEntity empty{};
    empty.EntityId = 4;
    empty.Name = "Empty";

    std::vector<SceneCheckEntity> entities{valid, dup, broken, empty};
    SceneCheckOptions opts{};
    opts.CheckEmptyObjects = true;

    auto findings = SceneChecker::Run(entities, opts);
    EXPECT_GE(findings.size(), 8u);

    std::vector<SceneCheckEdit> edits;
    const size_t fixed = SceneChecker::FixAll(findings, entities, edits);
    EXPECT_EQ(fixed, 5u);

    // Duplicate and empty object were removed.
    EXPECT_EQ(entities.size(), 2u);
    EXPECT_EQ(entities[1].EntityId, 3u);
    EXPECT_FLOAT_EQ(entities[1].Scale.y, 1.0f);
    EXPECT_EQ(entities[1].References[0].TargetEntityId, 0u);
    EXPECT_DOUBLE_EQ(entities[1].RangeFields[0].Value, 10.0);
}

TEST(SceneCheckTests, RefusesToDeleteReferencedOrPrefabDuplicate)
{
    SceneCheckEntity first{};
    first.EntityId = 10;
    first.Name = "Lamp";
    first.Components = {"Light"};

    SceneCheckEntity second = first;
    second.EntityId = 11;
    second.Name = "LampDup";
    second.ReferencedByOther = true;

    std::vector<SceneCheckEntity> entities{first, second};
    auto findings = SceneChecker::Run(entities);
    ASSERT_EQ(findings.size(), 1u);
    EXPECT_EQ(findings[0].Rule, SceneCheckRule::StackedDuplicate);
    EXPECT_FALSE(findings[0].CanFix());
}

TEST(ComponentPresetTests, CaptureRoundTripPartialApplyAndGlobDefault)
{
    nlohmann::json source = {
        {"intensity", 4.5},
        {"color", "#ffcc88"},
        {"targetEntity", 42},
        {"cookieAsset", "guid-cookie-1"},
        {"lightType", "Point"},
    };

    auto preset = ComponentPreset::Capture("WarmTorch", "Light", source, {"targetEntity"}, {"cookieAsset"});
    EXPECT_FALSE(preset.Properties.contains("targetEntity"));
    ASSERT_EQ(preset.AssetGuids.size(), 1u);
    EXPECT_EQ(preset.AssetGuids[0], "guid-cookie-1");

    preset.SetFieldIncluded("color", false);
    const std::string json = preset.ToJsonString();

    ComponentPreset loaded{};
    std::string err;
    ASSERT_TRUE(ComponentPreset::FromJsonString(json, loaded, &err)) << err;
    EXPECT_FALSE(loaded.IsFieldIncluded("color"));
    EXPECT_TRUE(loaded.IsFieldIncluded("intensity"));

    PresetManager mgr;
    mgr.RegisterPreset("warm_torch", loaded);
    mgr.AddDefaultRule(DefaultPresetRule{"Light", "Torch*", "warm_torch"});

    nlohmann::json target = {
        {"intensity", 1.0},
        {"color", "#ffffff"},
        {"targetEntity", 77},
        {"lightType", "Spot"},
    };
    const size_t written = mgr.ApplyDefaultPreset("Light", "Torch_Hallway_01", target, {"lightType"});
    EXPECT_GT(written, 0u);
    EXPECT_DOUBLE_EQ(target["intensity"].get<double>(), 4.5);
    EXPECT_EQ(target["color"].get<std::string>(), "#ffffff");
    EXPECT_EQ(target["targetEntity"].get<int>(), 77);
    EXPECT_EQ(target["lightType"].get<std::string>(), "Spot");

    EXPECT_TRUE(PresetManager::MatchesGlob("Torch_01", "torch*"));
    EXPECT_TRUE(PresetManager::MatchesGlob("WallA", "Wall?"));
    EXPECT_FALSE(PresetManager::MatchesGlob("Lamp", "Torch*"));
}

TEST(PlayBuildContentCheckTests, WarnsOncePerStrippedAssetAndSupportsAlwaysInclude)
{
    BuildContentPlan plan{};
    plan.StripUnreferenced = true;
    plan.ReferencedAssets.Insert("assets/player.mesh");
    plan.ExcludeGlobs.push_back("assets/dev/*");

    PlayBuildContentChecker checker;
    checker.SetPlan(plan);

    PlayContentWarning w{};
    EXPECT_FALSE(checker.RecordAssetLoad("assets/player.mesh", "Main", "line 1", w));
    EXPECT_TRUE(checker.RecordAssetLoad("assets/levels/level2.png", "Main", "Script.lua:42", w));
    EXPECT_EQ(w.Reason, BuildStripReason::Unreferenced);
    EXPECT_EQ(w.RemediationAction, "Add to Always Include");
    EXPECT_FALSE(checker.RecordAssetLoad("assets/levels/level2.png", "Main", "Script.lua:42", w));

    EXPECT_TRUE(checker.RecordAssetLoad("assets/dev/debug.png", "Main", "Debug.lua:9", w));
    EXPECT_EQ(w.Reason, BuildStripReason::ExcludedByPattern);
    EXPECT_EQ(w.RemediationAction, "Show Exclude From Build");

    checker.AddAlwaysInclude("assets/levels/level2.png");
    EXPECT_EQ(checker.ClassifyAsset("assets/levels/level2.png"), BuildStripReason::Included);
}
