#include "CreatorSession/AssetCandidateStore.h"
#include "CreatorSession/CompilationReceipt.h"
#include "CreatorSession/CreatorEditCommand.h"
#include "CreatorSession/CreatorSessionService.h"
#include "CreatorSession/CreatorSessionState.h"
#include "CreatorSession/LiveTuningPanel.h"
#include "CreatorSession/LiveTuningSchema.h"

#include "Editor/Registries/EditorSceneCommands.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace GameEngine::CreatorSession
{
namespace
{

EditCommand MakeEdit(std::string opId,
                     std::string entityId,
                     std::string component,
                     nlohmann::json patch,
                     uint64_t epoch = 0,
                     uint64_t expectedRev = 0,
                     std::string gestureId = {},
                     ImpactScope scope = ImpactScope::VisualTuning)
{
    EditCommand cmd;
    cmd.OperationId = std::move(opId);
    cmd.ProjectSessionEpoch = epoch;
    cmd.ExpectedDocumentRevision = expectedRev;
    cmd.GestureId = std::move(gestureId);
    cmd.TargetEntityId = std::move(entityId);
    cmd.ComponentName = std::move(component);
    cmd.TypedPatch = std::move(patch);
    cmd.Scope = scope;
    cmd.Source = "unit-test";
    return cmd;
}

TEST(CreatorSessionTests, EditCommandValidationAndJsonRoundTrip)
{
    EditCommand invalid;
    std::string err;
    EXPECT_FALSE(ValidateEditCommand(invalid, err));
    EXPECT_FALSE(err.empty());

    EditCommand valid = MakeEdit("op-1", "hero", "Transform", {{"x", 3.5}}, 2, 1, "drag-1", ImpactScope::Layout);
    valid.Policy = ApplyPolicy::DeferUntilNextPlay;
    valid.Label = "Move hero";
    ASSERT_TRUE(ValidateEditCommand(valid, err)) << err;

    const nlohmann::json encoded = ToJson(valid);
    EditCommand decoded;
    ASSERT_TRUE(FromJson(encoded, decoded, err)) << err;
    EXPECT_EQ(decoded.OperationId, "op-1");
    EXPECT_EQ(decoded.ProjectSessionEpoch, 2u);
    EXPECT_EQ(decoded.ExpectedDocumentRevision, 1u);
    EXPECT_EQ(decoded.GestureId, "drag-1");
    EXPECT_EQ(decoded.Policy, ApplyPolicy::DeferUntilNextPlay);
    EXPECT_EQ(decoded.Scope, ImpactScope::Layout);
    EXPECT_DOUBLE_EQ(decoded.TypedPatch["x"].get<double>(), 3.5);
}

TEST(CreatorSessionTests, SliderGestureCoalescesIntoSingleUndoStepAndPreservesInitialInverse)
{
    CreatorSession session;
    session.BeginSession(1);

    // Seed initial value.
    auto seed = session.ApplyEdit(MakeEdit("seed", "cam", "Camera", {{"fov", 60.0}}, 1));
    ASSERT_EQ(seed.Outcome, ApplyOutcome::Applied);
    ASSERT_EQ(session.UndoDepth(), 1u);

    // Simulate a live slider drag across 3 frames with the same gestureId.
    auto d1 = session.ApplyEdit(MakeEdit("drag-a", "cam", "Camera", {{"fov", 65.0}}, 1, 0, "fov-drag"));
    auto d2 = session.ApplyEdit(MakeEdit("drag-b", "cam", "Camera", {{"fov", 72.0}}, 1, 0, "fov-drag"));
    auto d3 = session.ApplyEdit(MakeEdit("drag-c", "cam", "Camera", {{"fov", 80.0}}, 1, 0, "fov-drag"));

    EXPECT_EQ(d1.Outcome, ApplyOutcome::Applied);
    EXPECT_EQ(d2.Outcome, ApplyOutcome::Coalesced);
    EXPECT_EQ(d3.Outcome, ApplyOutcome::Coalesced);
    EXPECT_EQ(session.UndoDepth(), 2u);
    EXPECT_DOUBLE_EQ(session.GetEntityComponent("cam", "Camera")["fov"].get<double>(), 80.0);

    // One Undo reverts the entire drag back to 60.0, while advancing DocumentRevision monotonically.
    const uint64_t revBeforeUndo = session.Pointers().DocumentRevision;
    ASSERT_TRUE(session.Undo());
    EXPECT_GT(session.Pointers().DocumentRevision, revBeforeUndo);
    EXPECT_DOUBLE_EQ(session.GetEntityComponent("cam", "Camera")["fov"].get<double>(), 60.0);

    ASSERT_TRUE(session.Redo());
    EXPECT_DOUBLE_EQ(session.GetEntityComponent("cam", "Camera")["fov"].get<double>(), 80.0);
}

TEST(CreatorSessionTests, FourPointerSeparationEpochGuardAndOptimisticRebase)
{
    CreatorSession session;
    session.BeginSession(5);
    EXPECT_EQ(session.Phase(), SessionPhase::Ready);

    // Stale epoch is rejected without mutating state.
    auto stale = session.ApplyEdit(MakeEdit("old", "sun", "Light", {{"intensity", 1.0}}, 4));
    EXPECT_EQ(stale.Outcome, ApplyOutcome::StaleEpochRejected);
    EXPECT_EQ(session.Pointers().DocumentRevision, 0u);

    auto r1 = session.ApplyEdit(MakeEdit("op-1", "sun", "Light", {{"intensity", 2.0}}, 5));
    ASSERT_EQ(r1.Outcome, ApplyOutcome::Applied);
    EXPECT_TRUE(r1.RuntimeAckPending);
    EXPECT_FALSE(session.IsRuntimeInSync());

    // Idempotent duplicate operationId is a no-op.
    auto dup = session.ApplyEdit(MakeEdit("op-1", "sun", "Light", {{"intensity", 9.0}}, 5));
    EXPECT_EQ(dup.Outcome, ApplyOutcome::DuplicateNoOp);
    EXPECT_DOUBLE_EQ(session.GetEntityComponent("sun", "Light")["intensity"].get<double>(), 2.0);

    // Authoritative edit on property `intensity` advances rev 1 -> 2.
    auto r2 = session.ApplyEdit(MakeEdit("op-2", "sun", "Light", {{"intensity", 3.5}}, 5, 1));
    EXPECT_EQ(r2.Outcome, ApplyOutcome::Applied);
    EXPECT_EQ(session.Pointers().DocumentRevision, 2u);

    // Non-overlapping stale-revision edit (`color`) auto-rebases cleanly.
    auto nonOverlap = session.ApplyEdit(MakeEdit("op-3", "sun", "Light", {{"color", "#ffd2a1"}}, 5, 1));
    EXPECT_EQ(nonOverlap.Outcome, ApplyOutcome::RebasedAndApplied);
    EXPECT_EQ(session.GetEntityComponent("sun", "Light")["color"].get<std::string>(), "#ffd2a1");
    EXPECT_DOUBLE_EQ(session.GetEntityComponent("sun", "Light")["intensity"].get<double>(), 3.5);

    // Overlapping stale-revision edit (`intensity`) does NOT clobber authoritative state.
    auto overlap = session.ApplyEdit(MakeEdit("op-4", "sun", "Light", {{"intensity", 99.0}}, 5, 1));
    EXPECT_EQ(overlap.Outcome, ApplyOutcome::ConflictNeedsCandidate);
    EXPECT_FALSE(overlap.ConflictCandidateId.empty());
    EXPECT_DOUBLE_EQ(session.GetEntityComponent("sun", "Light")["intensity"].get<double>(), 3.5);
    EXPECT_EQ(session.ConflictCandidates().size(), 1u);

    // Runtime ACK validation: reject wrong epoch, reject ahead-of-doc, accept exact, reject backwards.
    EXPECT_FALSE(session.AckRuntimeRevision(4, 3, "digest-a"));
    EXPECT_FALSE(session.AckRuntimeRevision(5, 99, "digest-a"));
    EXPECT_TRUE(session.AckRuntimeRevision(5, 3, "digest-a"));
    EXPECT_TRUE(session.IsRuntimeInSync());
    EXPECT_EQ(session.Pointers().ActiveArtifactDigest, "digest-a");
    EXPECT_FALSE(session.AckRuntimeRevision(5, 2, "digest-old"));

    // Checkpoint & Intent survive independently of edits.
    IntentRecord intent;
    intent.IntentId = "goal-1";
    intent.Summary = "Keep sunset contrast readable";
    intent.AcceptanceCriteria = {"Horizon stays warm", "Road markings legible"};
    ASSERT_TRUE(session.PinIntent(intent));

    CheckpointRecord cp = session.CreateCheckpoint("golden-sunset", "digest-a", true);
    EXPECT_EQ(session.Pointers().ActiveCheckpointId, cp.CheckpointId);

    session.ApplyEdit(MakeEdit("op-5", "sun", "Light", {{"intensity", 0.1}}, 5));
    ASSERT_TRUE(session.RestoreCheckpoint(cp.CheckpointId));
    EXPECT_DOUBLE_EQ(session.GetEntityComponent("sun", "Light")["intensity"].get<double>(), 3.5);
    EXPECT_EQ(session.Intents().size(), 1u);
}

TEST(CreatorSessionTests, DurableJournalRecoversAndToleratesTruncatedTail)
{
    GameEngine::TestUtils::ScopedTempDir temp(
        GameEngine::TestUtils::MakeUniqueTempDirectory("CreatorSessionJournal"));
    const std::filesystem::path journal = temp.Path() / "session.jsonl";

    {
        CreatorSession s;
        s.AttachJournalPath(journal);
        s.BeginSession(1);
        ASSERT_EQ(s.ApplyEdit(MakeEdit("j-1", "player", "Motor", {{"maxSpeed", 18.0}}, 1)).Outcome,
                  ApplyOutcome::Applied);
        s.AckRuntimeRevision(1, 1, "art-1");
        IntentRecord intent;
        intent.IntentId = "i-1";
        intent.Summary = "Responsive turn-in";
        s.PinIntent(intent);
        s.CreateCheckpoint("after-j1", "art-1", true);
    }

    // Append a torn/truncated JSON line simulating a process crash mid-write.
    {
        std::ofstream out(journal, std::ios::app);
        out << "{\"type\":\"edit\",\"command\":{\"operationId\":\"torn\n";
    }

    CreatorSession recovered;
    recovered.AttachJournalPath(journal);
    recovered.BeginSession(2);
    EXPECT_EQ(recovered.Phase(), SessionPhase::Ready);
    EXPECT_DOUBLE_EQ(recovered.GetEntityComponent("player", "Motor")["maxSpeed"].get<double>(), 18.0);
    EXPECT_EQ(recovered.Pointers().ActiveRuntimeRevision, 1u);
    EXPECT_EQ(recovered.Pointers().ActiveArtifactDigest, "art-1");
    EXPECT_EQ(recovered.Pointers().ActiveCheckpointId, "cp-1");
    EXPECT_EQ(recovered.Intents().size(), 1u);
}

TEST(CreatorSessionTests, AssetJobsSurviveTurnEndAndProtectPhysicsProperties)
{
    AssetCandidateStore store;
    std::string err;

    AssetJobRecord job;
    job.JobId = "job-101";
    job.OriginTurnId = "turn-7";
    job.Provider = "tripo-studio";
    job.TargetSlot = "meshAsset";
    ASSERT_TRUE(store.EnqueueJob(job, err)) << err;
    ASSERT_TRUE(store.MarkJobRunning("job-101"));

    // Ending the originating chat turn MUST NOT cancel the project-level job.
    EXPECT_EQ(store.NotifyChatTurnEnded("turn-7"), 1u);
    ASSERT_NE(store.FindJob("job-101"), nullptr);
    EXPECT_EQ(store.FindJob("job-101")->Status, AssetJobStatus::Running);

    AssetCandidate cand;
    cand.CandidateId = "cand-1";
    cand.ContentDigest = "sha256-deadbeef";
    cand.AssetPath = "Assets/Generated/crate_v1.glb";
    cand.SlotKind = "mesh";
    cand.Provider = "tripo-studio";
    cand.License = "user-generated";
    const std::string cid = store.CompleteJobWithCandidate("job-101", cand, err);
    EXPECT_EQ(cid, "cand-1");
    EXPECT_EQ(store.FindJob("job-101")->Status, AssetJobStatus::Succeeded);

    // Content-digest deduplication returns the existing immutable candidate id.
    AssetJobRecord job2;
    job2.JobId = "job-102";
    ASSERT_TRUE(store.EnqueueJob(job2, err));
    AssetCandidate dupCand = cand;
    dupCand.CandidateId = "cand-2-dup";
    EXPECT_EQ(store.CompleteJobWithCandidate("job-102", dupCand, err), "cand-1");
    EXPECT_EQ(store.Candidates().size(), 1u);

    // Refuses silently mutating collider/physics properties.
    SlotAdoptionRequest badReq;
    badReq.OperationId = "adopt-bad";
    badReq.CandidateId = "cand-1";
    badReq.TargetEntityId = "crate";
    badReq.ComponentName = "MeshRenderer";
    badReq.SlotProperty = "meshAsset";
    badReq.ExtraOverrides = {{"colliderRadius", 2.0}};
    EditCommand cmd;
    EXPECT_FALSE(store.BuildSlotAdoptionCommand(badReq, cmd, err));
    EXPECT_NE(err.find("colliderRadius"), std::string::npos);

    // Pure visual slot adoption succeeds cleanly as an undoable EditCommand.
    SlotAdoptionRequest goodReq = badReq;
    goodReq.OperationId = "adopt-ok";
    goodReq.ExtraOverrides = {{"castShadows", true}};
    ASSERT_TRUE(store.BuildSlotAdoptionCommand(goodReq, cmd, err)) << err;
    EXPECT_EQ(cmd.Source, "asset-adoption");
    EXPECT_EQ(cmd.Scope, ImpactScope::AssetSlot);
    EXPECT_EQ(cmd.TypedPatch["meshAsset"].get<std::string>(), "Assets/Generated/crate_v1.glb");
}

TEST(CreatorSessionTests, CompilationReceiptReusesCodeWithoutRelabelingEvidence)
{
    CompilationReceiptStore store;
    std::string err;

    CompilationInputIdentity base;
    base.DocumentHash = "doc-v1";
    base.CodeHash = "code-v1";
    base.RuntimePackVersion = "rt-1";
    base.AssetSetHash = "assets-v1";
    base.CompilerVersion = "clang-17";
    base.ToolchainOptionsHash = "rel-arm64";

    const ImpactScope fullScopes[] = {ImpactScope::ScriptLogic};
    CompilationReceipt r1 = store.PlanBuild(base, fullScopes, "compiled-bin-v1");
    EXPECT_FALSE(r1.ReusedCompiledCode);
    EXPECT_EQ(r1.RequiredVerification, VerificationTier::FullSuite);

    // Attach mismatched evidence -> refused.
    VerificationEvidence wrongEv;
    wrongEv.Tier = VerificationTier::FullSuite;
    wrongEv.Passed = true;
    wrongEv.VerifiedForFullIdentityKey = "wrong-key";
    EXPECT_FALSE(store.AttachEvidence(r1.ReceiptId, wrongEv, err));

    // Attach matching evidence -> accepted.
    VerificationEvidence okEv;
    okEv.Tier = VerificationTier::FullSuite;
    okEv.Passed = true;
    okEv.VerifiedForDocumentRevision = 1;
    okEv.VerifiedForFullIdentityKey = base.FullIdentityKey();
    ASSERT_TRUE(store.AttachEvidence(r1.ReceiptId, okEv, err)) << err;

    // Exact cache hit returns receipt WITH its valid evidence.
    CompilationReceipt hit = store.PlanBuild(base, fullScopes);
    EXPECT_EQ(hit.ReceiptId, r1.ReceiptId);
    ASSERT_TRUE(hit.Evidence.has_value());
    EXPECT_TRUE(hit.Evidence->Passed);

    // Pure document/parameter edit reuses compiled code, emits NEW receipt, clears stale Evidence.
    CompilationInputIdentity docEdit = base;
    docEdit.DocumentHash = "doc-v2";
    const ImpactScope visualOnly[] = {ImpactScope::VisualTuning};
    CompilationReceipt r2 = store.PlanBuild(docEdit, visualOnly);
    EXPECT_NE(r2.ReceiptId, r1.ReceiptId);
    EXPECT_TRUE(r2.ReusedCompiledCode);
    EXPECT_EQ(r2.CompiledCodeArtifactDigest, "compiled-bin-v1");
    EXPECT_EQ(r2.RequiredVerification, VerificationTier::SmokeOnly);
    EXPECT_FALSE(r2.Evidence.has_value());

    // Fail-closed widening on empty/unknown or OpaqueCode scope.
    EXPECT_EQ(RequiredVerificationForScopes({}), VerificationTier::FullSuite);
    const ImpactScope opaque[] = {ImpactScope::VisualTuning, ImpactScope::OpaqueCode};
    EXPECT_EQ(RequiredVerificationForScopes(opaque), VerificationTier::FullSuite);
}

TEST(CreatorSessionTests, LiveTuningClampingFeedbackAndServiceCommands)
{
    CreatorSessionService service;
    service.Session().BeginSession(10);

    std::string err;
    TuningKeyDescriptor key;
    key.KeyId = "player.move_speed";
    key.Label = "Move Speed";
    key.Category = "movement";
    key.TargetEntityId = "player";
    key.ComponentName = "Motor";
    key.PropertyPath = "moveSpeed";
    key.MinValue = 1.0;
    key.MaxValue = 10.0;
    key.Step = 0.5;
    key.DefaultValue = 5.0;
    key.Unit = "m/s";
    ASSERT_TRUE(service.Tuning().RegisterKey(key, err)) << err;

    EditCommand clampedCmd;
    ASSERT_TRUE(service.Tuning().BuildSliderEditCommand(
        "player.move_speed", 42.0, "tune-1", "drag-speed", 10, 0, clampedCmd, err)) << err;
    EXPECT_DOUBLE_EQ(clampedCmd.TypedPatch["moveSpeed"].get<double>(), 10.0);

    // Feedback without checkpoint/artifact binding is rejected.
    PlaytestFeedbackEnvelope unbound;
    unbound.Note = "Feels floaty";
    EXPECT_FALSE(service.Feedback().SubmitFeedback(unbound, err));

    // Exercise all 8 JSON-RPC creator_* commands through CreatorSessionService.
    nlohmann::json res;
    ASSERT_TRUE(service.HandleCommand("creator_session_status", nlohmann::json::object(), res));
    EXPECT_EQ(res["epoch"].get<uint64_t>(), 10u);

    ASSERT_TRUE(service.HandleCommand("creator_list_tuning_keys", {{"category", "movement"}}, res));
    ASSERT_EQ(res["keys"].size(), 1u);

    ASSERT_TRUE(service.HandleCommand("creator_apply_edit_command", {
        {"operationId", "svc-edit-1"},
        {"projectSessionEpoch", 10},
        {"targetEntityId", "player"},
        {"componentName", "Motor"},
        {"typedPatch", {{"moveSpeed", 7.5}}},
    }, res));
    EXPECT_EQ(res["outcome"].get<std::string>(), "applied");

    ASSERT_TRUE(service.HandleCommand("creator_ack_runtime_revision", {
        {"epoch", 10},
        {"appliedRevision", 1},
        {"artifactDigest", "art-v1"},
    }, res));
    EXPECT_TRUE(res["runtimeInSync"].get<bool>());

    ASSERT_TRUE(service.HandleCommand("creator_create_checkpoint", {
        {"label", "playtest-cp"},
        {"artifactDigest", "art-v1"},
        {"verified", true},
    }, res));
    EXPECT_EQ(res["checkpointId"].get<std::string>(), "cp-1");

    ASSERT_TRUE(service.HandleCommand("creator_register_asset_job", {
        {"jobId", "svc-job-1"},
        {"originTurnId", "turn-99"},
        {"provider", "tripo-studio"},
        {"targetSlot", "meshAsset"},
    }, res));
    EXPECT_EQ(res["status"].get<std::string>(), "queued");

    AssetCandidate svcCand;
    svcCand.CandidateId = "svc-cand-1";
    svcCand.ContentDigest = "sha256-svc";
    svcCand.AssetPath = "Assets/Generated/prop.glb";
    service.AssetJobs().CompleteJobWithCandidate("svc-job-1", svcCand, err);

    ASSERT_TRUE(service.HandleCommand("creator_adopt_asset_candidate", {
        {"operationId", "svc-adopt-1"},
        {"candidateId", "svc-cand-1"},
        {"targetEntityId", "prop"},
        {"componentName", "MeshRenderer"},
        {"slotProperty", "meshAsset"},
    }, res));
    EXPECT_EQ(res["outcome"].get<std::string>(), "applied");

    ASSERT_TRUE(service.HandleCommand("creator_submit_playtest_feedback", {
        {"note", "Turn speed feels crisp now"},
        {"severity", "feel"},
        {"author", "playtester-1"},
        {"bookmarkId", "b-01"},
        {"tags", {"movement", "feel"}},
    }, res));
    EXPECT_EQ(res["checkpointId"].get<std::string>(), "cp-1");
    EXPECT_EQ(res["artifactDigest"].get<std::string>(), "art-v1");
}

TEST(CreatorSessionTests, LiveEcsBridgePlayModeAckAndAssetJobEventForwarding)
{
    std::string lastEntity;
    std::string lastComponent;
    std::string lastPatch;
    Editor::EditorSceneCommands::Get().SetApplyComponentPatchHandler(
        [&](std::string_view entityId, std::string_view comp, const std::string& patch, std::string& outErr) {
            lastEntity = std::string(entityId);
            lastComponent = std::string(comp);
            lastPatch = patch;
            outErr.clear();
            return true;
        });

    auto& service = CreatorSessionService::Get();
    service.Session().BeginSession(20);

    nlohmann::json res;
    ASSERT_TRUE(service.HandleCommand("creator_apply_edit_command", {
        {"operationId", "bridge-edit-1"},
        {"projectSessionEpoch", 20},
        {"targetEntityId", "42:1"},
        {"componentName", "Light"},
        {"typedPatch", {{"intensity", 4.25}}},
        {"applyPolicy", "immediate_live"},
    }, res));
    EXPECT_TRUE(res["liveApplied"].get<bool>());
    EXPECT_EQ(lastEntity, "42:1");
    EXPECT_EQ(lastComponent, "Light");
    EXPECT_NE(lastPatch.find("4.25"), std::string::npos);

    // Entering Play mode automatically ACKs the current document revision.
    EXPECT_FALSE(service.Session().IsRuntimeInSync());
    CreatorSessionEditorPlugin plugin;
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::Play);
    EXPECT_TRUE(service.Session().IsRuntimeInSync());

    // LiveTuningPanel coalesces a slider drag into 1 undo step and pins state-bound feedback.
    std::string err;
    TuningKeyDescriptor knob;
    knob.KeyId = "cam.fov";
    knob.Label = "Camera FOV";
    knob.Category = "camera";
    knob.TargetEntityId = "42:1";
    knob.ComponentName = "Camera";
    knob.PropertyPath = "fov";
    knob.MinValue = 40.0;
    knob.MaxValue = 110.0;
    knob.Step = 1.0;
    knob.DefaultValue = 60.0;
    knob.Unit = "deg";
    ASSERT_TRUE(service.Tuning().RegisterKey(knob, err)) << err;

    const size_t undoBefore = service.Session().UndoDepth();
    const size_t fbBefore = service.Feedback().All().size();
    LiveTuningPanel panel;
    ASSERT_TRUE(panel.TriggerSliderDrag("cam.fov", {62.0, 68.0, 75.0}));
    EXPECT_EQ(service.Session().UndoDepth(), undoBefore + 1u);
    EXPECT_DOUBLE_EQ(service.Session().GetEntityComponent("42:1", "Camera")["fov"].get<double>(), 75.0);
    EXPECT_EQ(lastComponent, "Camera");

    ASSERT_TRUE(panel.SubmitFeedbackNote("Feels responsive on wide FOV", "feel"));
    EXPECT_EQ(service.Feedback().All().size(), fbBefore + 1u);
    EXPECT_FALSE(service.Feedback().All().back().CheckpointId.empty());
    EXPECT_FALSE(service.Feedback().All().back().ArtifactDigest.empty());

    // Cross-package AssetJobEvent bridge forwards enqueued + completed candidates cleanly.
    Editor::EditorSceneCommands::Get().SetAssetJobEventHandler(
        [&](const Editor::AssetJobEvent& ev) {
            std::string jobErr;
            if (ev.EventKind == Editor::AssetJobEvent::Kind::Enqueued)
            {
                AssetJobRecord job;
                job.JobId = ev.JobId;
                job.Provider = ev.Provider;
                job.TargetSlot = ev.TargetSlot;
                service.AssetJobs().EnqueueJob(std::move(job), jobErr);
            }
            else if (ev.EventKind == Editor::AssetJobEvent::Kind::Completed)
            {
                AssetCandidate cand;
                cand.CandidateId = ev.CandidateId;
                cand.ContentDigest = ev.ContentDigest;
                cand.AssetPath = ev.AssetPath;
                cand.SlotKind = ev.SlotKind;
                cand.Provider = ev.Provider;
                cand.License = ev.License;
                service.AssetJobs().CompleteJobWithCandidate(ev.JobId, std::move(cand), jobErr);
            }
        });

    Editor::AssetJobEvent enq;
    enq.EventKind = Editor::AssetJobEvent::Kind::Enqueued;
    enq.JobId = "bridge-tripo-1";
    enq.Provider = "tripo-studio";
    enq.TargetSlot = "meshAsset";
    Editor::EditorSceneCommands::Get().PublishAssetJobEvent(enq);

    Editor::AssetJobEvent done;
    done.EventKind = Editor::AssetJobEvent::Kind::Completed;
    done.JobId = "bridge-tripo-1";
    done.CandidateId = "bridge-cand-1";
    done.ContentDigest = "digest-tripo-001";
    done.AssetPath = "Assets/Tripo/BridgeProp.glb";
    done.SlotKind = "mesh";
    done.Provider = "tripo-studio";
    done.License = "tripo-studio";
    Editor::EditorSceneCommands::Get().PublishAssetJobEvent(done);

    ASSERT_NE(service.AssetJobs().FindJob("bridge-tripo-1"), nullptr);
    EXPECT_EQ(service.AssetJobs().FindJob("bridge-tripo-1")->Status, AssetJobStatus::Succeeded);
    ASSERT_NE(service.AssetJobs().FindCandidate("bridge-cand-1"), nullptr);

    // Clean up global callbacks installed by this test.
    Editor::EditorSceneCommands::Get().SetApplyComponentPatchHandler({});
    Editor::EditorSceneCommands::Get().SetAssetJobEventHandler({});
}

TEST(CreatorSessionTests, BindProjectRootPersistsAndRecoversJournalAndStores)
{
    GameEngine::TestUtils::ScopedTempDir temp(
        GameEngine::TestUtils::MakeUniqueTempDirectory("CreatorSessionProjectRoot"));
    const std::filesystem::path projectRoot = temp.Path();

    {
        CreatorSessionService service;
        service.BindProjectRoot(projectRoot);
        EXPECT_EQ(service.BoundProjectRoot(), projectRoot);

        nlohmann::json res;
        ASSERT_TRUE(service.HandleCommand("creator_apply_edit_command", {
            {"operationId", "proj-op-1"},
            {"targetEntityId", "hero"},
            {"componentName", "Transform"},
            {"typedPatch", {{"y", 2.5}}},
        }, res));
        ASSERT_TRUE(service.HandleCommand("creator_create_checkpoint", {
            {"label", "cp-proj"},
            {"artifactDigest", "art-proj-1"},
            {"verified", true},
        }, res));
        ASSERT_TRUE(service.HandleCommand("creator_register_asset_job", {
            {"jobId", "proj-job-1"},
            {"provider", "tripo-studio"},
            {"targetSlot", "meshAsset"},
        }, res));
        ASSERT_TRUE(service.HandleCommand("creator_submit_playtest_feedback", {
            {"note", "Spawn height looks right"},
            {"severity", "info"},
        }, res));
        service.SaveProjectStores();
    }

    const std::filesystem::path storeDir = projectRoot / ".lucia" / "creator-session";
    EXPECT_TRUE(std::filesystem::exists(storeDir / "session.jsonl"));
    EXPECT_TRUE(std::filesystem::exists(storeDir / "asset_jobs.json"));
    EXPECT_TRUE(std::filesystem::exists(storeDir / "feedback.json"));

    CreatorSessionService recovered;
    recovered.BindProjectRoot(projectRoot);
    EXPECT_DOUBLE_EQ(recovered.Session().GetEntityComponent("hero", "Transform")["y"].get<double>(), 2.5);
    EXPECT_EQ(recovered.Session().Pointers().ActiveCheckpointId, "cp-1");
    ASSERT_NE(recovered.AssetJobs().FindJob("proj-job-1"), nullptr);
    ASSERT_EQ(recovered.Feedback().All().size(), 1u);
    EXPECT_EQ(recovered.Feedback().All().front().Note, "Spawn height looks right");

    nlohmann::json status;
    ASSERT_TRUE(recovered.HandleCommand("creator_session_status", nlohmann::json::object(), status));
    EXPECT_EQ(status["boundProjectRoot"].get<std::string>(), projectRoot.generic_string());
}

} // namespace
} // namespace GameEngine::CreatorSession
