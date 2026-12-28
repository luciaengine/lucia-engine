#include "CutscenePlayerComponent.h"
#include "CutscenePlayerSceneSchema.h"
#include "CutsceneSequencer.h"
#include "CutsceneSequencerSystem.h"
#include "DialogueComponent.h"
#include "DialogueSceneBuilder.h"
#include "DialogueVm.h"
#include "SalientSelector.h"

#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneIOContext.h"
#include "Scene/SceneSchemaRegistry.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>

#include <string>
#include <vector>

using namespace GameEngine::DialogueAndCutscenes;

namespace
{

bool ContainsLogKind(const std::vector<DialogueLogEntry>& log, DialogueLogKind kind)
{
    for (const DialogueLogEntry& entry : log)
    {
        if (entry.Kind == kind)
            return true;
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------
// Dialogue VM Tests
// ---------------------------------------------------------------------------

TEST(DialogueVmTest, ParsesBranchingScriptAndInterpolatesVariables)
{
    const char* script = R"(
// Sample branching script
set player = "Ari"
set level = 3
set ratio = 1.5
set ready = true

=== start ===
cmd camera_focus guide
Guide: Hello {player}, level {level} ready={ready} ratio={ratio}.
* Enter vault if ready && level >= 3 -> vault
* Stay outside -> outside

=== vault ===
Guide: Vault unlocked.
end

=== outside ===
Guide: Staying at the gate.
end
)";

    DialogueVm vm;
    std::vector<DialogueParseError> errors;
    ASSERT_TRUE(vm.LoadScript(script, errors)) << (errors.empty() ? "" : errors.front().Message);
    ASSERT_TRUE(errors.empty());

    ASSERT_TRUE(vm.Start("start"));
    EXPECT_FALSE(vm.IsFinished());
    EXPECT_EQ(vm.GetCurrentNode(), "start");
    ASSERT_TRUE(vm.HasCurrentLine());
    EXPECT_EQ(vm.GetCurrentLine().Speaker, "Guide");
    EXPECT_EQ(vm.GetCurrentLine().Text, "Hello Ari, level 3 ready=true ratio=1.5.");

    ASSERT_EQ(vm.GetCommandLog().size(), 1u);
    EXPECT_EQ(vm.GetCommandLog()[0].Name, "camera_focus");
    EXPECT_EQ(vm.GetCommandLog()[0].Payload, "guide");

    ASSERT_EQ(vm.GetAvailableChoices().size(), 2u);
    EXPECT_EQ(vm.GetAvailableChoices()[0].TargetNode, "vault");

    ASSERT_TRUE(vm.Choose(0));
    EXPECT_EQ(vm.GetCurrentNode(), "vault");
    EXPECT_EQ(vm.GetCurrentLine().Text, "Vault unlocked.");
    EXPECT_TRUE(vm.Advance());
    EXPECT_TRUE(vm.IsFinished());
}

TEST(DialogueVmTest, EvaluatesTypedVariablesAndBooleanComparisons)
{
    DialogueVariableMap vars;
    vars["flag"] = DialogueValue::FromBool(true);
    vars["count"] = DialogueValue::FromInt(5);
    vars["weight"] = DialogueValue::FromFloat(2.5);
    vars["role"] = DialogueValue::FromString("scout");

    auto evalBool = [&](const char* expr) {
        const DialogueExpressionResult res = EvaluateDialogueExpression(expr, vars);
        EXPECT_TRUE(res.Ok) << expr << ": " << res.Error;
        return res.Value.AsBool();
    };

    EXPECT_TRUE(evalBool("flag && count == 5"));
    EXPECT_TRUE(evalBool("count != 4 && count >= 5 && count <= 5"));
    EXPECT_TRUE(evalBool("weight > 2.0 && weight < 3.0"));
    EXPECT_TRUE(evalBool("role == \"scout\" && !(role == \"medic\")"));
    EXPECT_TRUE(evalBool("false || (count > 10 || weight == 2.5)"));
    EXPECT_FALSE(evalBool("!flag || count < 3"));
    EXPECT_TRUE(evalBool("count + weight == 7.5"));

    const DialogueExpressionResult concat =
        EvaluateDialogueExpression("\"rank:\" + role", vars);
    ASSERT_TRUE(concat.Ok);
    EXPECT_EQ(concat.Value.AsString(), "rank:scout");
}

TEST(DialogueVmTest, ReportsLineNumbersForMalformedScripts)
{
    const char* badScript = R"(
set orphan_no_eq 123
Guide: outside any node
=== intro ===
set bad_expr = 1 +
* missing arrow choice
)";

    DialogueVm vm;
    std::vector<DialogueParseError> errors;
    EXPECT_FALSE(vm.LoadScript(badScript, errors));
    ASSERT_GE(errors.size(), 4u);

    EXPECT_EQ(errors[0].Line, 2);
    EXPECT_EQ(errors[1].Line, 3);
    EXPECT_EQ(errors[2].Line, 5);
    EXPECT_EQ(errors[3].Line, 6);
}

TEST(DialogueVmTest, RejectsUnknownTargetsDuplicateLabelsAndDeepNesting)
{
    const char* badScript = R"(
=== dup ===
goto missing_node
=== dup ===
* bad -> nowhere
)";

    DialogueVm vm;
    std::vector<DialogueParseError> errors;
    EXPECT_FALSE(vm.LoadScript(badScript, errors));

    bool sawDup = false;
    bool sawMissing = false;
    bool sawNowhere = false;
    for (const DialogueParseError& err : errors)
    {
        if (err.Message.find("Duplicate") != std::string::npos)
            sawDup = true;
        if (err.Message.find("missing_node") != std::string::npos)
            sawMissing = true;
        if (err.Message.find("nowhere") != std::string::npos)
            sawNowhere = true;
    }
    EXPECT_TRUE(sawDup);
    EXPECT_TRUE(sawMissing);
    EXPECT_TRUE(sawNowhere);

    std::string deepExpr;
    for (int i = 0; i < 80; ++i)
        deepExpr.push_back('(');
    deepExpr += "true";
    for (int i = 0; i < 80; ++i)
        deepExpr.push_back(')');

    DialogueVariableMap vars;
    const DialogueExpressionResult res = EvaluateDialogueExpression(deepExpr, vars);
    EXPECT_FALSE(res.Ok);
}

TEST(DialogueVmTest, FiltersConditionalChoicesAndUpdatesWithVariables)
{
    const char* script = R"(
set has_key = false
set trust = 0

=== gate ===
Guard: Halt.
* Show key if has_key -> inside
* Persuade if trust >= 2 -> inside
* Walk away -> bye

=== inside ===
Guard: Proceed.
end

=== bye ===
Guard: Safe travels.
end
)";

    DialogueVm vm;
    std::vector<DialogueParseError> errors;
    ASSERT_TRUE(vm.LoadScript(script, errors));
    ASSERT_TRUE(vm.Start());

    ASSERT_EQ(vm.GetAvailableChoices().size(), 1u);
    EXPECT_EQ(vm.GetAvailableChoices()[0].Text, "Walk away");

    vm.SetVariable("has_key", DialogueValue::FromBool(true));
    vm.RefreshAvailableChoices();
    ASSERT_EQ(vm.GetAvailableChoices().size(), 2u);
    EXPECT_EQ(vm.GetAvailableChoices()[0].Text, "Show key");

    vm.SetVariable("trust", DialogueValue::FromInt(3));
    vm.RefreshAvailableChoices();
    ASSERT_EQ(vm.GetAvailableChoices().size(), 3u);
    EXPECT_EQ(vm.GetAvailableChoices()[1].Text, "Persuade");
}

TEST(DialogueVmTest, TracksVisitCountsAndDeterministicExecutionLog)
{
    const char* script = R"(
=== hub ===
Host: Back at the hub.
* Visit annex -> annex
* Finish -> done

=== annex ===
Host: Annex logged.
goto hub

=== done ===
Host: All done.
end
)";

    DialogueVm vmA;
    DialogueVm vmB;
    std::vector<DialogueParseError> errors;
    ASSERT_TRUE(vmA.LoadScript(script, errors));
    ASSERT_TRUE(vmB.LoadScript(script, errors));

    auto runSequence = [](DialogueVm& vm) {
        ASSERT_TRUE(vm.Start());
        ASSERT_TRUE(vm.Choose(0)); // hub -> annex -> hub
        ASSERT_TRUE(vm.Advance()); // advance past annex line to auto-goto hub
        ASSERT_TRUE(vm.Choose(0)); // hub -> annex -> hub
        ASSERT_TRUE(vm.Advance());
        ASSERT_TRUE(vm.Choose(1)); // hub -> done
        ASSERT_TRUE(vm.Advance());
        EXPECT_TRUE(vm.IsFinished());
    };

    runSequence(vmA);
    runSequence(vmB);

    EXPECT_EQ(vmA.GetVisitCount("hub"), 3u);
    EXPECT_EQ(vmA.GetVisitCount("annex"), 2u);
    EXPECT_EQ(vmA.GetVisitCount("done"), 1u);
    EXPECT_EQ(vmA.GetVisitCount("nonexistent"), 0u);

    ASSERT_EQ(vmA.GetExecutionLog().size(), vmB.GetExecutionLog().size());
    for (std::size_t i = 0; i < vmA.GetExecutionLog().size(); ++i)
    {
        EXPECT_EQ(vmA.GetExecutionLog()[i].Kind, vmB.GetExecutionLog()[i].Kind);
        EXPECT_EQ(vmA.GetExecutionLog()[i].NodeName, vmB.GetExecutionLog()[i].NodeName);
        EXPECT_EQ(vmA.GetExecutionLog()[i].Detail, vmB.GetExecutionLog()[i].Detail);
    }
}

TEST(DialogueVmTest, ExecutesCommandsAndConditionalJumps)
{
    const char* script = R"(
set score = 4

=== check ===
cmd eval_start now
if score >= 5 goto high
if score < 5 goto low

=== high ===
Judge: High score branch.
end

=== low ===
Judge: Low score branch.
end
)";

    DialogueVm vm;
    std::vector<DialogueCommandEvent> received;
    vm.SetCommandCallback([&](const DialogueCommandEvent& evt) { received.push_back(evt); });

    std::vector<DialogueParseError> errors;
    ASSERT_TRUE(vm.LoadScript(script, errors));
    ASSERT_TRUE(vm.Start());

    ASSERT_EQ(received.size(), 1u);
    EXPECT_EQ(received[0].Name, "eval_start");
    EXPECT_EQ(received[0].Payload, "now");
    EXPECT_EQ(vm.GetCurrentNode(), "low");
    EXPECT_EQ(vm.GetCurrentLine().Text, "Low score branch.");
}

TEST(DialogueVmTest, TerminatesSafelyOnInfiniteGotoLoop)
{
    const char* script = R"(
=== loop_a ===
goto loop_b

=== loop_b ===
goto loop_a
)";

    DialogueVm vm;
    std::vector<DialogueParseError> errors;
    ASSERT_TRUE(vm.LoadScript(script, errors));
    ASSERT_TRUE(vm.Start());

    EXPECT_TRUE(vm.IsFinished());
    EXPECT_TRUE(ContainsLogKind(vm.GetExecutionLog(), DialogueLogKind::Error));
}

TEST(DialogueVmTest, ExpressionRejectsDivisionByZeroAndUnterminatedStrings)
{
    DialogueVariableMap vars;
    EXPECT_FALSE(EvaluateDialogueExpression("10 / 0", vars).Ok);
    EXPECT_FALSE(EvaluateDialogueExpression("\"unterminated", vars).Ok);
    EXPECT_FALSE(EvaluateDialogueExpression("1 = 1", vars).Ok);
    EXPECT_FALSE(EvaluateDialogueExpression("true & false", vars).Ok);
}

// ---------------------------------------------------------------------------
// Cutscene Cue Sequencer Tests
// ---------------------------------------------------------------------------

TEST(CutsceneSequencerTest, DelayAndDurationAdvanceDeterministically)
{
    CutsceneSequencer seq;
    std::vector<std::string> events;
    seq.SetOnActivate([&](const ActiveCueSnapshot& cue) { events.push_back("activate:" + cue.CueType); });
    seq.SetOnComplete([&](const ActiveCueSnapshot& cue) { events.push_back("complete:" + cue.CueType); });
    seq.SetOnCancel([&](const ActiveCueSnapshot& cue) { events.push_back("cancel:" + cue.CueType); });

    const std::vector<CueDefinition> cues = {
        CueDefinition{"camera", "pan", 0.5f, "", 1.0f},
    };
    const auto handles = seq.BeginLine(cues);
    ASSERT_EQ(handles.size(), 1u);
    EXPECT_TRUE(handles[0].IsValid());

    seq.Step(0.25f);
    EXPECT_TRUE(events.empty());
    ASSERT_EQ(seq.GetLiveCueCount(), 1u);
    EXPECT_EQ(seq.GetLiveCues()[0].State, CueState::Waiting);
    EXPECT_NEAR(seq.GetLiveCues()[0].DelayRemainingSeconds, 0.25f, 1e-5f);

    seq.Step(0.5f); // 0.25s finishes delay, 0.25s runs into duration
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0], "activate:camera");
    EXPECT_EQ(seq.GetLiveCues()[0].State, CueState::Active);
    EXPECT_NEAR(seq.GetLiveCues()[0].ElapsedActiveSeconds, 0.25f, 1e-5f);

    seq.Step(1.0f);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[1], "complete:camera");
    EXPECT_FALSE(seq.HasLiveCues());
    EXPECT_TRUE(seq.IsLineComplete());
    EXPECT_EQ(seq.GetCompletedCount(), 1u);
    EXPECT_EQ(seq.GetCancelledCount(), 0u);
    EXPECT_EQ(seq.GetLastEndReason(), CueLineEndReason::Completed);
}

TEST(CutsceneSequencerTest, MessageGateHoldsCueUntilPostedAndStepped)
{
    CutsceneSequencer seq;
    int activated = 0;
    int completed = 0;
    seq.SetOnActivate([&](const ActiveCueSnapshot&) { ++activated; });
    seq.SetOnComplete([&](const ActiveCueSnapshot&) { ++completed; });

    const std::vector<CueDefinition> cues = {
        CueDefinition{"vfx", "beacon_flash", 0.5f, "gate_open", 0.25f},
    };
    seq.BeginLine(cues);

    seq.Step(0.6f); // Delay elapsed, but message gate still closed
    EXPECT_EQ(activated, 0);
    ASSERT_EQ(seq.GetLiveCueCount(), 1u);
    EXPECT_EQ(seq.GetLiveCues()[0].State, CueState::Waiting);
    EXPECT_FLOAT_EQ(seq.GetLiveCues()[0].DelayRemainingSeconds, 0.0f);

    seq.PostMessage("gate_open");
    EXPECT_EQ(activated, 0); // Applies deterministically on next Step()

    seq.Step(0.0f);
    EXPECT_EQ(activated, 1);
    EXPECT_EQ(completed, 0);

    seq.Step(0.25f);
    EXPECT_EQ(completed, 1);
    EXPECT_FALSE(seq.HasLiveCues());
}

TEST(CutsceneSequencerTest, InstantZeroDurationCueCompletesOnActivationStep)
{
    CutsceneSequencer seq;
    int activated = 0;
    int completed = 0;
    seq.SetOnActivate([&](const ActiveCueSnapshot&) { ++activated; });
    seq.SetOnComplete([&](const ActiveCueSnapshot&) { ++completed; });

    const std::vector<CueDefinition> cues = {
        CueDefinition{"audio", "click", 0.0f, "", 0.0f},
    };
    seq.BeginLine(cues);
    seq.Step(0.016f);

    EXPECT_EQ(activated, 1);
    EXPECT_EQ(completed, 1);
    EXPECT_TRUE(seq.IsLineComplete());
    EXPECT_EQ(seq.GetLiveCueCount(), 0u);
}

TEST(CutsceneSequencerTest, SkipLineCancelsWaitingAndActiveCuesWithoutLeaking)
{
    CutsceneSequencer seq;
    std::vector<CueHandle> cancelledHandles;
    std::vector<CueHandle> completedHandles;
    seq.SetOnComplete([&](const ActiveCueSnapshot& cue) { completedHandles.push_back(cue.Handle); });
    seq.SetOnCancel([&](const ActiveCueSnapshot& cue) { cancelledHandles.push_back(cue.Handle); });

    const std::vector<CueDefinition> cues = {
        CueDefinition{"camera", "hold", 0.0f, "", 2.0f},
        CueDefinition{"audio", "music_swell", 5.0f, "", 1.0f},
    };
    const auto spawned = seq.BeginLine(cues);
    seq.Step(0.5f); // camera active, audio waiting

    ASSERT_EQ(seq.GetLiveCueCount(), 2u);
    seq.SkipLine();

    EXPECT_EQ(seq.GetLiveCueCount(), 0u);
    EXPECT_TRUE(completedHandles.empty());
    ASSERT_EQ(cancelledHandles.size(), 2u);
    EXPECT_EQ(cancelledHandles[0], spawned[0]);
    EXPECT_EQ(cancelledHandles[1], spawned[1]);
    EXPECT_EQ(seq.GetCancelledCount(), 2u);
    EXPECT_EQ(seq.GetSkipCount(), 1u);
    EXPECT_EQ(seq.GetLastEndReason(), CueLineEndReason::Skipped);
}

TEST(CutsceneSequencerTest, BeginLineInterruptsPreviousLineCuesCleanly)
{
    CutsceneSequencer seq;
    int cancelled = 0;
    seq.SetOnCancel([&](const ActiveCueSnapshot&) { ++cancelled; });

    const std::vector<CueDefinition> lineOne = {
        CueDefinition{"camera", "shot_a", 0.0f, "", 3.0f},
    };
    const std::vector<CueDefinition> lineTwo = {
        CueDefinition{"camera", "shot_b", 0.0f, "", 1.0f},
    };

    seq.BeginLine(lineOne);
    seq.Step(0.2f);
    EXPECT_EQ(cancelled, 0);

    seq.BeginLine(lineTwo);
    EXPECT_EQ(cancelled, 1);
    ASSERT_EQ(seq.GetLiveCueCount(), 1u);
    EXPECT_EQ(seq.GetLiveCues()[0].Payload, "shot_b");
}

TEST(CutsceneSequencerTest, ReEntrantSkipInsideActivateCallbackIsSafe)
{
    CutsceneSequencer seq;
    int cancelled = 0;
    seq.SetOnActivate([&](const ActiveCueSnapshot& cue) {
        if (cue.CueType == "abort_trigger")
            seq.SkipLine();
    });
    seq.SetOnCancel([&](const ActiveCueSnapshot&) { ++cancelled; });

    const std::vector<CueDefinition> cues = {
        CueDefinition{"abort_trigger", "stop_now", 0.0f, "", 1.0f},
        CueDefinition{"audio", "never_starts", 0.0f, "", 1.0f},
    };

    seq.BeginLine(cues);
    seq.Step(0.1f);

    EXPECT_EQ(seq.GetLiveCueCount(), 0u);
    EXPECT_EQ(cancelled, 2);
    EXPECT_EQ(seq.GetLastEndReason(), CueLineEndReason::Skipped);
}

// ---------------------------------------------------------------------------
// Salient Content Selection Tests
// ---------------------------------------------------------------------------

TEST(SalientSelectorTest, FiltersFailedAndMalformedConditions)
{
    SalientSelector selector;
    selector.SetCandidates({
        SalientCandidate{"bad_expr", "Broken", "Should never pick.", 10, {"1 = 2"}},
        SalientCandidate{"locked", "Locked", "Needs key.", 8, {"has_key"}},
        SalientCandidate{"open", "Open", "Fallback line.", 1, {}},
    });

    DialogueVariableMap vars;
    vars["has_key"] = DialogueValue::FromBool(false);

    const auto statuses = selector.InspectCandidates(vars);
    ASSERT_EQ(statuses.size(), 3u);
    EXPECT_FALSE(statuses[0].Eligible);
    EXPECT_FALSE(statuses[1].Eligible);
    EXPECT_TRUE(statuses[2].Eligible);

    const SelectionResult pick = selector.Preview(vars);
    ASSERT_TRUE(pick.Found);
    EXPECT_EQ(pick.Id, "open");
}

TEST(SalientSelectorTest, SelectsLeastViewedThenHighestComplexityThenInputOrder)
{
    SalientSelector selector;
    selector.SetTieBreak(SelectionTieBreak::InputOrder);
    selector.SetCandidates({
        SalientCandidate{"simple_a", "Simple A", "A", 1, {}},
        SalientCandidate{"simple_b", "Simple B", "B", 1, {}},
        SalientCandidate{"complex", "Complex", "C", 4, {"ready"}},
        SalientCandidate{"mid", "Mid", "M", 2, {"ready"}},
    });

    DialogueVariableMap vars;
    vars["ready"] = DialogueValue::FromBool(true);

    // Round 1: all 0 views -> highest complexity wins ("complex").
    SelectionResult r1 = selector.Commit(vars);
    ASSERT_TRUE(r1.Found);
    EXPECT_EQ(r1.Id, "complex");
    EXPECT_EQ(r1.ViewCountBefore, 0u);
    EXPECT_TRUE(r1.WasCommitted);

    // Round 2: remaining 0-view candidates -> "mid" (c=2) beats "simple_*" (c=1).
    SelectionResult r2 = selector.Commit(vars);
    EXPECT_EQ(r2.Id, "mid");

    // Round 3: "simple_a" and "simple_b" both have 0 views and c=1 -> input order picks "simple_a".
    SelectionResult r3 = selector.Commit(vars);
    EXPECT_EQ(r3.Id, "simple_a");

    // Round 4: only "simple_b" has 0 views left.
    SelectionResult r4 = selector.Commit(vars);
    EXPECT_EQ(r4.Id, "simple_b");

    // Round 5: all have 1 view -> complexity tie-break picks "complex" again.
    SelectionResult r5 = selector.Commit(vars);
    EXPECT_EQ(r5.Id, "complex");
    EXPECT_EQ(r5.ViewCountBefore, 1u);
    EXPECT_EQ(selector.GetViewCount("complex"), 2u);
}

TEST(SalientSelectorTest, PreviewNeverRecordsViewAndDoesNotPerturbSeededRng)
{
    SalientSelector selector(1337ull);
    selector.SetTieBreak(SelectionTieBreak::SeededRandom);
    selector.SetCandidates({
        SalientCandidate{"c0", "Zero", "0", 2, {}},
        SalientCandidate{"c1", "One", "1", 2, {}},
        SalientCandidate{"c2", "Two", "2", 2, {}},
        SalientCandidate{"c3", "Three", "3", 2, {}},
    });

    DialogueVariableMap vars;
    const SelectionResult firstPreview = selector.Preview(vars);
    ASSERT_TRUE(firstPreview.Found);
    EXPECT_FALSE(firstPreview.WasCommitted);

    for (int i = 0; i < 10; ++i)
    {
        const SelectionResult repeat = selector.Preview(vars);
        EXPECT_EQ(repeat.Id, firstPreview.Id);
        EXPECT_FALSE(repeat.WasCommitted);
    }

    EXPECT_EQ(selector.GetViewCount("c0"), 0u);
    EXPECT_EQ(selector.GetViewCount("c1"), 0u);
    EXPECT_EQ(selector.GetViewCount("c2"), 0u);
    EXPECT_EQ(selector.GetViewCount("c3"), 0u);
    EXPECT_TRUE(selector.GetCommitHistory().empty());

    const SelectionResult committed = selector.Commit(vars);
    EXPECT_EQ(committed.Id, firstPreview.Id);
    EXPECT_TRUE(committed.WasCommitted);
    EXPECT_EQ(selector.GetViewCount(committed.Id), 1u);
    ASSERT_EQ(selector.GetCommitHistory().size(), 1u);
}

TEST(SalientSelectorTest, SeededRandomTieBreakIsDeterministicForSameSeed)
{
    auto makeSelector = [](std::uint64_t seed) {
        SalientSelector selector(seed);
        selector.SetTieBreak(SelectionTieBreak::SeededRandom);
        selector.SetCandidates({
            SalientCandidate{"a", "A", "A", 1, {}},
            SalientCandidate{"b", "B", "B", 1, {}},
            SalientCandidate{"c", "C", "C", 1, {}},
            SalientCandidate{"d", "D", "D", 1, {}},
        });
        return selector;
    };

    SalientSelector s1 = makeSelector(424242ull);
    SalientSelector s2 = makeSelector(424242ull);
    DialogueVariableMap vars;

    for (int i = 0; i < 4; ++i)
    {
        EXPECT_EQ(s1.Commit(vars).Id, s2.Commit(vars).Id);
    }
}

TEST(DialogueSceneBuilderTest, ExportsAssetsSpawnsStageWithOverridesAndAppliesLiveCues)
{
    using GameEngine::GUID;
    namespace Components = GameEngine::Components;
    namespace ECS = GameEngine::ECS;
    namespace TestUtils = GameEngine::TestUtils;
    using namespace GameEngine::DialogueAndCutscenes;

    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("dialogue_stage"));
    ECS::World world;

    const std::string script =
        "=== arrival ===\n"
        "Dispatch: Hello from the stage.\n"
        "end\n";
    const std::vector<CueDefinition> cues = {
        CueDefinition{"camera", "dolly_to_console", 0.0f, "", 1.0f},
        CueDefinition{"vfx", "amber_beacon", 0.0f, "", 0.5f},
    };
    const std::vector<SalientCandidate> salient = {
        SalientCandidate{"greet", "Greeting", "Hello!", 1, {}},
    };

    DialogueStageOverrides overrides;
    const GUID speakerGuid = GUID::Derive(GUID::Null(), "test:speaker-model");
    const GUID matGuid = GUID::Derive(GUID::Null(), "test:stage-mat");
    overrides.SpeakerAsset = speakerGuid;
    overrides.StageMaterialAsset = matGuid;

    const DialogueStageSpawnReport report = SpawnDialogueStageInWorld(
        world, script, "arrival", "Dispatch", cues, salient, overrides, temp.Path(), {}, nullptr);

    ASSERT_TRUE(report.RootEntity.IsValid());
    ASSERT_TRUE(report.SpeakerEntity.IsValid());
    ASSERT_TRUE(report.CameraEntity.IsValid());
    ASSERT_TRUE(report.KeyLightEntity.IsValid());
    EXPECT_TRUE(std::filesystem::exists(report.ScriptPath));
    EXPECT_TRUE(std::filesystem::exists(report.CuesPath));
    EXPECT_TRUE(std::filesystem::exists(report.SalientPath));

    std::string reloaded;
    ASSERT_TRUE(LoadDialogueScriptFromFile(report.ScriptPath, reloaded));
    DialogueVm vm;
    std::vector<DialogueParseError> errors;
    EXPECT_TRUE(vm.LoadScript(reloaded, errors));
    EXPECT_TRUE(errors.empty());

    const auto* actor = world.GetComponent<Components::DialogueActor>(report.SpeakerEntity);
    ASSERT_NE(actor, nullptr);
    EXPECT_EQ(std::string(ReadFixedString(actor->EntryNode, sizeof(actor->EntryNode))), "arrival");

    const auto* speakerMr = world.GetComponent<Components::MeshRenderer>(report.SpeakerEntity);
    ASSERT_NE(speakerMr, nullptr);
    EXPECT_EQ(speakerMr->modelAssetGuid.ToGuid(), speakerGuid);

    EXPECT_TRUE(ApplyDialogueCueToStage(world, report.CameraEntity, report.KeyLightEntity, "camera", "dolly_to_console"));
    const auto* cam = world.GetComponent<Components::Camera>(report.CameraEntity);
    ASSERT_NE(cam, nullptr);
    EXPECT_FLOAT_EQ(cam->FovY, 38.0f);

    EXPECT_TRUE(ApplyDialogueCueToStage(world, report.CameraEntity, report.KeyLightEntity, "vfx", "amber_beacon"));
    const auto* light = world.GetComponent<Components::Light>(report.KeyLightEntity);
    ASSERT_NE(light, nullptr);
    EXPECT_FLOAT_EQ(light->Intensity, 20.0f);
}

TEST(CutscenePlayerSystemTest, SchemaRoundTripAndSystemDrivesCuesAndTransform)
{
    namespace Components = GameEngine::Components;
    namespace ECS = GameEngine::ECS;
    namespace Scene = GameEngine::Scene;

    CutsceneSequencerSystem::ReleaseAll();
    RegisterCutscenePlayerSceneSchemas();
    const Components::CutscenePlayer defaults{};
    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::CutscenePlayer>();
    ECS::ComponentFactory::RegisterDefaultBytes(typeId, &defaults, sizeof(defaults), /*addable=*/true);

    const auto* schema = Scene::SceneSchemaRegistry::Find("CutscenePlayer");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(ECS::ComponentFactory::Create(world, entity, typeId));
    auto* comp = world.GetComponentForWrite<Components::CutscenePlayer>(entity);
    ASSERT_NE(comp, nullptr);
    comp->Playing = true;
    comp->Looping = false;
    comp->CurrentTimeSec = 0.0f;
    comp->DurationSec = 2.0f;
    comp->PlaybackRate = 1.0f;
    CopyFixedString(comp->CutsceneId, "intro.arrival");
    comp->TargetEntityBits = entity.Bits();

    std::vector<std::string> lines;
    schema->Serialize(world, entity, Scene::SceneWriteContext::WithoutWorld(), lines);
    ASSERT_FALSE(lines.empty());

    const ECS::EntityHandle loaded = world.CreateEntity();
    const Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::size_t dot = line.find('.');
        ASSERT_NE(dot, std::string::npos);
        const std::string_view prop = std::string_view(line).substr(dot + 1, eq - (dot + 1));
        const std::string_view val = std::string_view(line).substr(eq + 3);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, loaded, readCtx, prop, val, &err)) << err;
    }

    const auto* loadedComp = world.GetComponent<Components::CutscenePlayer>(loaded);
    ASSERT_NE(loadedComp, nullptr);
    EXPECT_TRUE(loadedComp->Playing);
    EXPECT_FALSE(loadedComp->Looping);
    EXPECT_FLOAT_EQ(loadedComp->DurationSec, 2.0f);
    EXPECT_EQ(ReadFixedString(loadedComp->CutsceneId, sizeof(loadedComp->CutsceneId)), "intro.arrival");
    EXPECT_EQ(loadedComp->TargetEntityBits, entity.Bits());

    // Drive CutsceneSequencerSystem on entity with Transform and timed cues.
    world.RemoveComponentImmediate<Components::CutscenePlayer>(loaded);
    world.AddComponentImmediate(entity, Components::Transform{});
    CutsceneSequencerSystem::SetCues(world, entity, {
        CueDefinition{"camera", "pan", 0.0f, "", 0.5f},
    });

    CutsceneSequencerSystem system;
    system.Update(world, 0.25f);
    EXPECT_EQ(CutsceneSequencerSystem::GetLiveCueCount(world, entity), 1u);
    EXPECT_NEAR(world.GetComponent<Components::CutscenePlayer>(entity)->CurrentTimeSec, 0.25f, 1e-4f);

    const auto* tr = world.GetComponent<Components::Transform>(entity);
    ASSERT_NE(tr, nullptr);
    EXPECT_GT(std::abs(tr->Position.X), 0.01);

    // Completing past duration retires cues and stops non-looping player.
    system.Update(world, 2.0f);
    EXPECT_EQ(CutsceneSequencerSystem::GetCompletedCueCount(world, entity), 1u);
    EXPECT_FALSE(world.GetComponent<Components::CutscenePlayer>(entity)->Playing);

    CutsceneSequencerSystem::ReleaseEntity(world, entity);
    EXPECT_EQ(CutsceneSequencerSystem::GetCompletedCueCount(world, entity), 0u);
    CutsceneSequencerSystem::ReleaseAll();
}
