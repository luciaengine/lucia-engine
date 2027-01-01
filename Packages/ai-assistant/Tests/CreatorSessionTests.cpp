#include "CreatorSession/AssetCandidateStore.h"
#include "CreatorSession/CompilationReceipt.h"
#include "CreatorSession/CreatorControllers.h"
#include "CreatorSession/CreatorEditCommand.h"
#include "CreatorSession/CreatorPlaytests.h"
#include "CreatorSession/CreatorReferences.h"
#include "PromptFiles/PromptMarks.h"
#include "CreatorSession/CreatorSessionService.h"
#include "CreatorSession/CreatorSessionState.h"
#include "CreatorSession/LiveTuningPanel.h"
#include "CreatorSession/LiveTuningSchema.h"

#include "Collaboration/Session/SessionDirections.h"
#include "GameView/GameViewSnapshots.h"
#include "Collaboration/Session/SessionInk.h"
#include "Image/Encode.h"
#include "Types/Base64.h"
#include "Editor/Registries/DebugRequestGateRegistry.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "EditorChangeNotifications.h"
#include "Memory/AllocationCountScope.h"
#include "DebugServer/DebugServerReply.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "Components/Audio/AudioEmitter.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/PostProcessEffects/RainSettingsEffect.h"
#include "Components/Rendering/SkyEnvironment.h"
#include "Components/World/FlockAgent.h"
#include "Components/Rendering/Camera.h"
#include "Components/Video/VideoTextureComponent.h"
#include "Components/Rendering/Sprite2D.h"
#include "Components/SceneEntityTag.h"
#include "ECS/Component/ComponentFieldRegistry.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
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

TEST(CreatorSessionTests, APlacedPictureCanStartAVariationWithoutAnEarlierPrompt)
{
    CreatorSession session;
    session.BeginSession(1);
    const nlohmann::json image = {{"name", "Pier.png"}, {"digest", std::string(64, 'a')},
                                  {"frame", 247}, {"point", {1.0, 0.0, -3.0}}};
    auto place = MakeEdit("place", "pier", "MeshRenderer", {{"image", image}}, 1);
    place.Source = "Game View/Lin";
    place.Label = "Place Pier";
    ASSERT_EQ(session.ApplyEdit(std::move(place)).Outcome, ApplyOutcome::Applied);
    const auto& history = session.Timeline();
    ASSERT_FALSE(history.Entries().empty());
    const auto& edit = history.Entries().back();
    EXPECT_EQ(history.LastRequest(edit.Id), &edit);
}

TEST(CreatorSessionTests, VariationsOnlyReuseVerifiedPhotosOrTheSavedVideoFramesOfAPin)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("StudioPinHistory"));
    const auto png = Image::EncodePng(std::vector<uint8_t>(16, 255), 2, 2);
    const std::string bytes(reinterpret_cast<const char*>(png.data()), png.size());
    const auto digest = References::SaveBytes(temp.Path(), bytes);
    ASSERT_EQ(digest.size(), 64u);
    Activity pin;
    pin.Kind = "pin";
    pin.Details = {{"file", "Pier.png"}, {"digest", digest}};
    auto load = [&] { return References::Read(temp.Path(), References::ForActivity(&pin)); };
    const auto image = load();
    ASSERT_EQ(image.size(), 1u);
    EXPECT_EQ(image.front().Name, "Pier.png");
    EXPECT_EQ(image.front().Bytes, bytes);
    EXPECT_TRUE(image.front().BlockPath.empty());
    EXPECT_FALSE(image.front().InProject);
    pin.Details["file"] = "Readme.pdf";
    EXPECT_FALSE(References::ForActivity(&pin).CanRead());
    pin.Details["file"] = "Trip.mov";
    pin.Details["digest"] = References::SaveBytes(temp.Path(), "movie");
    pin.Details["preview"] = digest;
    const std::vector<uint32_t> times = {50, 180, 400};
    pin.Details["frameTimesMs"] = times;
    const auto frames = load();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames.front().Bytes, bytes);
    EXPECT_EQ(frames.front().FrameTimesMs, times);
    pin.Details["frameTimesMs"] = {1200u, 40u};
    EXPECT_TRUE(load().empty());
    pin.Details["frameTimesMs"] = times;
    pin.Details["preview"] = std::string(64, 'b');
    EXPECT_TRUE(load().empty());
    pin.Kind = "edit";
    pin.Source = "Game View/Lin";
    pin.Details = {{"typedPatch", {{"image", {{"name", "Pier.png"}, {"digest", digest}}}}}};
    ASSERT_EQ(load().size(), 1u);
    pin.Details["typedPatch"]["image"]["name"] = "../Pier.png";
    EXPECT_TRUE(load().empty());
    pin.Details["typedPatch"]["image"]["name"] = "Pier.png";
    pin.Details["typedPatch"]["image"]["digest"] = References::SaveBytes(temp.Path(), "invalid");
    EXPECT_TRUE(load().empty());
}

TEST(CreatorSessionTests, SavedReferencesRetainTheMarkedCopyTheBaseImageAndEveryLayer)
{
    GameEngine::TestUtils::ScopedTempDir temp(GameEngine::TestUtils::MakeUniqueTempDirectory("CreatorPictures"));
    PromptFile image;
    image.Kind = PromptFileKind::Image;
    image.Name = "Marked clip.png";
    image.MediaType = "image/png";
    image.Width = 2;
    image.Height = 2;
    image.FrameTimesMs = {125, 375, 625, 875, 1125, 1375};
    std::vector<uint8_t> pixels(16, 255);
    auto picture = [&] {
        auto png = Image::EncodePng(pixels, 2, 2);
        return std::string(reinterpret_cast<const char*>(png.data()), png.size());
    };
    auto marks = std::make_shared<PromptMarks>();
    marks->SourceName = "Bay";
    marks->SourceBytes = picture();
    Editor::PenStroke stroke{0xff52cbffu, 0.008f, {{0.5f, 0.5f}}, {}};
    marks->Layers.push_back({stroke});
    stroke.Points.emplace_back(0.75f, 0.6f);
    marks->Layers.push_back({stroke});
    image.Marks = marks;
    pixels[0] = 0;
    image.Bytes = picture();
    PromptFile note;
    note.Name = "brief.txt";
    note.Bytes = "Use cooler colors";
    std::vector<PromptFile> files{image, note};
    const auto id = References::Save(temp.Path(), files);
    ASSERT_EQ(id.size(), 64u);
    EXPECT_EQ(References::Save(temp.Path(), files), id);
    auto copy = References::Read(temp.Path(), id);
    ASSERT_EQ(copy.size(), 2u);
    EXPECT_EQ(copy.back().Bytes, note.Bytes);
    EXPECT_EQ(copy.front().Bytes, image.Bytes);
    EXPECT_EQ(copy.front().FrameTimesMs, image.FrameTimesMs);
    ASSERT_TRUE(copy.front().Marks);
    EXPECT_EQ(copy.front().Marks->SourceBytes, marks->SourceBytes);
    ASSERT_EQ(copy.front().Marks->Layers.size(), 2u);
    EXPECT_EQ(copy.front().Marks->Layers.back().front().Points.size(), 2u);

    const auto folder = temp.Path() / ".lucia/creator-session/references";
    for (const auto& entry : std::filesystem::directory_iterator(folder))
    {
        if (entry.file_size() == note.Bytes.size())
            std::ofstream(entry.path(), std::ios::binary) << std::string(note.Bytes.size(), 'X');
    }
    EXPECT_TRUE(References::Read(temp.Path(), id).empty());
    EXPECT_TRUE(References::Save(temp.Path(), files).empty());
    EXPECT_TRUE(References::Read(temp.Path(), "../" + id).empty());
}

TEST(CreatorSessionTests, ReferencesRejectRedirectedStorageAndAbsoluteOrParentPaths)
{
    GameEngine::TestUtils::ScopedTempDir temp(GameEngine::TestUtils::MakeUniqueTempDirectory("CreatorLinks"));
    PromptFile text;
    text.Name = "brief";
    text.Bytes = "a room prompt";
    text.BlockPath = "../brief";
    EXPECT_TRUE(References::Save(temp.Path(), {&text, 1}).empty());
    text.BlockPath = "/brief";
    EXPECT_TRUE(References::Save(temp.Path(), {&text, 1}).empty());
    text.BlockPath = "brief";
    std::error_code ec;
    const auto folder = temp.Path() / "project";
    std::filesystem::create_directory(folder);
    std::filesystem::create_directory_symlink(temp.Path(), folder / ".lucia", ec);
    if (!ec)
    {
        EXPECT_TRUE(References::Save(folder, {&text, 1}).empty());
        EXPECT_FALSE(std::filesystem::exists(temp.Path() / "creator-session"));
    }
}

TEST(CreatorSessionTests, MultiFieldGesturesKeepTheirOriginalValuesAcrossLegacyJournalRecovery)
{
    GameEngine::TestUtils::ScopedTempDir temp(GameEngine::TestUtils::MakeUniqueTempDirectory("CreatorGestures"));
    const auto path = temp.Path() / "session.jsonl";
    CreatorSession s;
    s.AttachJournalPath(path);
    s.BeginSession(1);
    s.ApplyEdit(MakeEdit("original", "boat", "Handling", {{"speed", 4}, {"pitch", 1}}, 1));
    s.ApplyEdit(MakeEdit("x", "boat", "Handling", {{"speed", 6}}, 1, 1, "pad"));
    s.ApplyEdit(MakeEdit("y", "boat", "Handling", {{"pitch", 2}}, 1, 2, "pad"));
    const auto& item = s.Timeline().Entries().back();
    EXPECT_EQ(item.Details.at("inversePatch"), (nlohmann::json{{"speed", 4}, {"pitch", 1}}));

    const auto old = temp.Path() / "previous.jsonl";
    {
        std::ifstream input(path);
        std::ofstream output(old);
        for (std::string line; std::getline(input, line);)
        {
            auto record = nlohmann::json::parse(line);
            for (const auto key : {"eventId", "timeMs", "coalesced", "parent"})
                record.erase(key);
            output << record.dump() << '\n';
        }
    }
    CreatorSession legacy;
    legacy.AttachJournalPath(old);
    legacy.BeginSession(2);
    ASSERT_EQ(legacy.Timeline().Entries().size(), 2u);
    EXPECT_EQ(legacy.Timeline().Entries().back().Details.at("typedPatch"),
              (nlohmann::json{{"speed", 6}, {"pitch", 2}}));
    ASSERT_TRUE(legacy.Undo());
    EXPECT_EQ(legacy.Timeline().Head(), legacy.Timeline().Entries().front().Id);
}

TEST(CreatorSessionTests, VariationsStayWithTheirPromptAndKeepTheSourceOfEachDecision)
{
    GameEngine::TestUtils::ScopedTempDir temp(GameEngine::TestUtils::MakeUniqueTempDirectory("CreatorBranches"));
    const auto path = temp.Path() / "session.jsonl";
    CreatorSession s;
    s.AttachJournalPath(path);
    s.BeginSession(1);
    const auto request = s.Record("prompt", "Rosa", "voice", "Make the turn gentler.",
        {{"target", "Cutter"}, {"frame", 805}, {"strokes", 2}});
    ASSERT_FALSE(request.empty());
    const auto first = s.Record("proposal", "Lucia", "preview", "Lower pitch", {{"value", 0.6}}, request);
    const auto next = s.Record("variation", "Lin", "keyboard", "Keep more movement.", {}, request);
    const auto other = s.Record("proposal", "Lucia", "preview", "Lower pitch less", {{"value", 0.8}}, next);
    const auto outcome = s.Record("test", "Lucia", "Crew", "Passed", {{"checks", 19}}, other);
    EXPECT_TRUE(s.Record("variation", "Rosa", "keyboard", "Lost parent", {}, "unknown").empty());
    EXPECT_EQ(s.Pointers().DocumentRevision, 0u);
    EXPECT_EQ(s.Timeline().Children(request).size(), 2u);
    CreatorSession reopened;
    reopened.AttachJournalPath(path);
    reopened.BeginSession(2);
    const auto& tree = reopened.Timeline();
    const auto children = tree.Children(request);
    ASSERT_EQ(children.size(), 2u);
    EXPECT_EQ(children[0]->Id, first);
    EXPECT_EQ(children[1]->Id, next);
    ASSERT_NE(tree.Find(request), nullptr);
    EXPECT_EQ(tree.Find(request)->Author, "Rosa");
    EXPECT_EQ(tree.Find(request)->Source, "voice");
    EXPECT_EQ(tree.Find(request)->Details.at("frame"), 805);
    EXPECT_GT(tree.Find(request)->TimeMs, 0);
    ASSERT_NE(tree.LastRequest(outcome), nullptr);
    EXPECT_EQ(tree.LastRequest(outcome)->Id, next);
    EXPECT_EQ(tree.Find(next)->Parent, request);
    EXPECT_TRUE(tree.Head().empty());
    EXPECT_TRUE(tree.Children(outcome).empty());
}

TEST(CreatorSessionTests, UndoCreatesASiblingBranchAndPlayReviewMarksOnlyTheKeptEdits)
{
    GameEngine::TestUtils::ScopedTempDir temp(GameEngine::TestUtils::MakeUniqueTempDirectory("CreatorReviewHistory"));
    CreatorSession s;
    s.AttachJournalPath(temp.Path() / "session.jsonl");
    s.BeginSession(1);
    auto apply = [&](int n, std::string group) {
        auto result = s.ApplyEdit(MakeEdit("adjust-" + std::to_string(n), "boat", "Handling", {{"speed", n}},
            1, s.Pointers().DocumentRevision, group));
        EXPECT_TRUE(result.Outcome == ApplyOutcome::Applied || result.Outcome == ApplyOutcome::Coalesced);
        return std::string(s.Timeline().Head());
    };
    const auto base = apply(4, "baseline");
    ASSERT_FALSE(base.empty());
    const auto rejected = apply(5, "earlier");
    ASSERT_TRUE(s.Undo());
    EXPECT_EQ(s.Timeline().Head(), base);
    const auto active = apply(6, "alternate");
    ASSERT_EQ(s.Timeline().Children(base).size(), 2u);
    EXPECT_FALSE(s.Redo());
    s.BeginPlay();
    const auto scrub = apply(7, "slider");
    EXPECT_EQ(apply(8, "slider"), scrub);
    const auto last = apply(9, "confirmed");
    ASSERT_TRUE(s.Undo());
    ASSERT_TRUE(s.Redo());
    s.FinishPlay({"confirmed"}, false, {{"confirmed", 6}});
    EXPECT_EQ(s.Timeline().Head(), last);
    s.BeginSession(2);
    const auto& tree = s.Timeline();
    ASSERT_NE(tree.Find(last), nullptr);
    EXPECT_EQ(tree.Find(rejected)->Outcome, "Undone");
    EXPECT_EQ(tree.Find(scrub)->Outcome, "Discarded");
    EXPECT_EQ(tree.Find(scrub)->Details.at("typedPatch").at("speed"), 8);
    EXPECT_EQ(tree.Find(scrub)->Details.at("inversePatch").at("speed"), 6);
    EXPECT_EQ(tree.Find(last)->Outcome, "Kept");
    EXPECT_EQ(tree.Find(last)->Base, active);
    EXPECT_EQ(tree.Find(last)->Details.at("inversePatch").at("speed"), 6);
    EXPECT_EQ(tree.Head(), last);
    ASSERT_TRUE(s.Undo());
    EXPECT_EQ(tree.Head(), active);
    EXPECT_EQ(s.GetEntityComponent("boat", "Handling").at("speed"), 6);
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
    cand.AssetGuid = GUID::Generate().ToString();
    cand.SlotKind = "model";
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
    badReq.SlotProperty = "colliderRadius";
    badReq.JobId = "job-101";
    EditCommand cmd;
    EXPECT_FALSE(store.BuildSlotAdoptionCommand(badReq, cmd, err));
    EXPECT_FALSE(err.empty());

    // Pure visual slot adoption succeeds cleanly as an undoable EditCommand.
    SlotAdoptionRequest goodReq = badReq;
    goodReq.OperationId = "adopt-ok";
    goodReq.SlotProperty = "modelAssetGuid";
    ASSERT_TRUE(store.BuildSlotAdoptionCommand(goodReq, cmd, err)) << err;
    EXPECT_EQ(cmd.Source, "asset-adoption");
    EXPECT_EQ(cmd.Scope, ImpactScope::AssetSlot);
    EXPECT_EQ(cmd.TypedPatch.size(), 1u);
    EXPECT_EQ(cmd.TypedPatch["modelAssetGuid"].get<std::string>(), cand.AssetGuid);
    goodReq.SlotProperty = "materialAssetGuid";
    EXPECT_FALSE(store.BuildSlotAdoptionCommand(goodReq, cmd, err));
    goodReq.SlotProperty = "modelAssetGuid";
    goodReq.JobId = "another-job";
    EXPECT_FALSE(store.BuildSlotAdoptionCommand(goodReq, cmd, err));
}

TEST(CreatorSessionTests, MediaJobsKeepTerminalStatesAndDistinctSourcesAcrossReload)
{
    CreatorSessionService service;
    auto& store = service.AssetJobs();
    std::string error;
    for (const char* id : {"first", "copy", "failed", "collision"})
    {
        AssetJobRecord job;
        job.JobId = id;
        ASSERT_TRUE(store.EnqueueJob(job, error));
    }
    AssetCandidate take;
    take.CandidateId = "A";
    take.ContentDigest = "matching-bytes";
    take.AssetPath = "Assets/First.mp4";
    take.SlotKind = "video";
    ASSERT_EQ(store.CompleteJobWithCandidate("first", take, error), "A");
    EXPECT_FALSE(store.FailJob("first", "late message"));
    take.CandidateId = "B";
    take.AssetPath = "Assets/Other.mp4";
    EXPECT_EQ(store.CompleteJobWithCandidate("copy", take, error), "B");
    ASSERT_TRUE(store.FailJob("failed", "no media"));
    EXPECT_TRUE(store.CompleteJobWithCandidate("failed", take, error).empty());
    take.ContentDigest = "new-bytes";
    EXPECT_TRUE(store.CompleteJobWithCandidate("collision", take, error).empty());

    AssetCandidateStore loaded;
    ASSERT_TRUE(loaded.LoadFromJson(store.ToJson(), error));
    ASSERT_NE(loaded.FindCandidate("B"), nullptr);
    EXPECT_EQ(loaded.FindCandidate("B")->AssetPath, "Assets/Other.mp4");
    EXPECT_EQ(loaded.FindJob("first")->Status, AssetJobStatus::Succeeded);
    EXPECT_EQ(loaded.FindJob("failed")->Status, AssetJobStatus::Failed);
    nlohmann::json result;
    ASSERT_TRUE(service.HandleCommand("creator_list_asset_jobs", {{"jobId", "copy"}}, result));
    EXPECT_EQ(result.at("jobs").size(), 1u);
    EXPECT_EQ(result.at("candidates").size(), 1u);
    EXPECT_EQ(result.at("candidates").at(0).at("candidateId"), "B");
}

TEST(CreatorSessionTests, LateCancellationReturnsToTheOriginatingProject)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorMediaJobs"));
    CreatorSessionService service;
    nlohmann::json result;
    for (const auto* name : {"one", "two"})
    {
        service.BindProjectRoot(temp.Path() / name);
        ASSERT_TRUE(service.HandleCommand("creator_register_asset_job", {{"jobId", "art"}}, result));
        EXPECT_FALSE(Editor::IsRefusal(result));
    }
    Editor::AssetJobEvent event;
    event.EventKind = Editor::AssetJobEvent::Kind::Cancelled;
    event.ProjectRoot = temp.Path() / "one";
    event.JobId = "art";
    service.RecordAssetEvent(event);
    EXPECT_EQ(service.AssetJobs().FindJob("art")->Status, AssetJobStatus::Queued);
    service.BindProjectRoot(event.ProjectRoot);
    ASSERT_NE(service.AssetJobs().FindJob("art"), nullptr);
    EXPECT_EQ(service.AssetJobs().FindJob("art")->Status, AssetJobStatus::Cancelled);
    event.EventKind = Editor::AssetJobEvent::Kind::Completed;
    event.AssetPath = "Assets/Old.png";
    event.CandidateId = "late";
    event.ContentDigest = "older";
    service.RecordAssetEvent(event);
    EXPECT_EQ(service.AssetJobs().FindJob("art")->Status, AssetJobStatus::Cancelled);
    EXPECT_TRUE(service.AssetJobs().Candidates().empty());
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

TEST(CreatorSessionTests, AssetAssignmentsCannotBypassSlotChecksByUsingGenericEdits)
{
    CreatorSessionService service;
    nlohmann::json result;
    size_t writes = 0;
    Editor::EditorSceneCommands::Get().SetApplyComponentPatchHandler(
        [&](auto, auto, const auto&, auto&) { ++writes; return true; });
    EXPECT_TRUE(service.HandleCommand("creator_apply_edit_command", {
        {"operationId", "replace"}, {"targetEntityId", "0:1"}, {"componentName", "MeshRenderer"},
        {"typedPatch", {{"materialAssetGuid", "unverified"}}}
    }, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    EXPECT_EQ(service.Session().Pointers().DocumentRevision, 0u);
    EXPECT_EQ(writes, 0u);
    Editor::EditorSceneCommands::Get().SetApplyComponentPatchHandler({});
}

TEST(CreatorSessionTests, AssetFieldReplayPreservesOtherFieldsAndRejectsLateWrites)
{
    ECS::World world;
    const auto entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::VideoTextureComponent{});
    world.AddComponentImmediate(entity, Components::Sprite2D{});
    using Edit = Editor::GameFieldEdit;
    EXPECT_FALSE(Edit::Bind(world, entity, "Sprite2D", "Texture"));
    world.AddComponentImmediate(entity, Components::SceneEntityTag{"screen"});
    Editor::UndoRedoService undo;
    auto events = std::make_shared<Edit::Replays>();
    auto video = Edit::Bind(world, entity, "VideoTextureComponent", "videoPath");
    ASSERT_TRUE(video);
    Edit change;
    ASSERT_TRUE(change.Begin(*video, "Replace clip", "clip", undo, nullptr, events));
    EXPECT_FALSE(change.Preview(std::string(512, 'x')));
    ASSERT_TRUE(change.Preview(std::string("Beacon.mp4")));
    ASSERT_TRUE(change.Commit());
    EXPECT_FALSE(video->Current());
    EXPECT_FALSE(change.Begin(*video, "Stale", "stale", undo, nullptr, events));
    EXPECT_EQ(undo.GetUndoCount(), 1u);
    world.GetComponentForWrite<Components::VideoTextureComponent>(entity)->playbackSpeed = 1.5f;
    undo.Undo();
    EXPECT_TRUE(video->Current());
    EXPECT_FLOAT_EQ(world.GetComponent<Components::VideoTextureComponent>(entity)->playbackSpeed, 1.5f);
    undo.Redo();
    EXPECT_EQ(world.GetComponent<Components::VideoTextureComponent>(entity)->VideoPath(), "Beacon.mp4");
    ASSERT_EQ(events->Events.size(), 2u);
    EXPECT_TRUE(events->Events.front().Undo);
    EXPECT_FALSE(events->Events.back().Undo);

    auto image = Edit::Bind(world, entity, "Sprite2D", "Texture");
    ASSERT_TRUE(image);
    EXPECT_EQ(image->Category, AssetType::Texture);
    ASSERT_TRUE(change.Begin(*image, "Assign image", "image", undo, nullptr, events));
    const auto newer = GUID::Generate();
    ASSERT_TRUE(change.Preview(GUID::Generate()));
    world.GetComponentForWrite<Components::Sprite2D>(entity)->Texture.Set(newer);
    EXPECT_FALSE(change.Commit());
    change.Cancel();
    EXPECT_EQ(world.GetComponent<Components::Sprite2D>(entity)->Texture.ToGuid(), newer);
    EXPECT_EQ(undo.GetUndoCount(), 1u);
    world.GetComponentForWrite<Components::SceneEntityTag>(entity)->value[1] = 'z';
    EXPECT_FALSE(video->Current());
}

TEST(CreatorSessionTests, SavedEncountersHaveAStableIdentityAndNeverReplaceAnAuthoredFile)
{
    using nlohmann::json;
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("SavedEncounter"));
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    json result;
    const json plan{{"planId", "ReachPier"}, {"timeoutMs", 9000},
                    {"steps", {{{"action", "expect_entity"}, {"name", "Pier"}}}}};
    ASSERT_TRUE(service.HandleCommand("creator_save_playtest", plan, result));
    ASSERT_FALSE(Editor::IsRefusal(result)) << result;
    const auto digest = result.at("planSha256");
    EXPECT_EQ(digest.get<std::string>().size(), 64u);
    EXPECT_EQ(result.at("headless"), true);
    const auto folder = temp.Path() / "ProjectSettings/Playtests";
    const auto file = folder / "ReachPier.json";
    ASSERT_TRUE(std::filesystem::is_regular_file(file));
    auto changed = plan;
    changed["steps"][0]["name"] = "Mill";
    ASSERT_TRUE(service.HandleCommand("creator_save_playtest", changed, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    ASSERT_TRUE(service.HandleCommand("creator_list_playtests", {{"planId", "ReachPier"}}, result));
    EXPECT_EQ(result.at("planSha256"), digest);
    EXPECT_EQ(result.at("plan").at("steps"), plan.at("steps"));
    EXPECT_EQ(result.at("plan").at("timeoutMs"), 9000);

    json reviewed{{"planId", "ReachPier"}, {"planSha256", digest}};
    std::string observed;
    json loaded;
    EXPECT_TRUE(CreatorPlaytests::Resolve(temp.Path(), reviewed, loaded, observed).empty());
    EXPECT_EQ(observed, digest.get<std::string>());
    EXPECT_EQ(loaded.at("steps"), plan.at("steps"));
    EXPECT_FALSE(CreatorPlaytests::Resolve(temp.Path(), plan, loaded, observed).empty());
    auto overrideDeadline = reviewed;
    overrideDeadline["timeoutMs"] = 2000;
    EXPECT_FALSE(CreatorPlaytests::Resolve(temp.Path(), overrideDeadline, loaded, observed).empty());
    std::ofstream(folder / "Unfinished.json") << "{";
    std::ofstream(file) << changed.dump();
    EXPECT_FALSE(CreatorPlaytests::Resolve(temp.Path(), reviewed, loaded, observed).empty());
    ASSERT_TRUE(service.HandleCommand("creator_list_playtests", json::object(), result));
    ASSERT_EQ(result.at("plans").size(), 2u);
    EXPECT_NE(result.at("plans").at(0).at("planSha256"), digest);
    EXPECT_FALSE(result.at("plans").at(0).contains("plan"));
    EXPECT_TRUE(result.at("plans").at(1).contains("error"));
}

TEST(CreatorSessionTests, PlaytestHistoryKeepsTheOriginalFailureAndDoesNotCrossProjects)
{
    using nlohmann::json;
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("PlaytestReports"));
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    json result;
    ASSERT_TRUE(service.HandleCommand("creator_list_playtest_reports", json::object(), result));
    EXPECT_TRUE(result.at("reports").empty());
    EXPECT_FALSE(std::filesystem::exists(temp.Path() / ".lucia/creator-session/playtests"));
    json failed{{"passed", false}, {"planId", "Pier"}, {"planSha256", std::string(64, 'c')},
                {"observed", "Locked"}, {"events", json::array({{{"update", 15}}})}};
    CreatorPlaytests::Record(temp.Path(), failed);
    ASSERT_TRUE(failed.contains("reportId")) << failed;
    ASSERT_TRUE(service.HandleCommand("creator_list_playtest_reports", json::object(), result));
    ASSERT_EQ(result.at("reports").size(), 1u);
    EXPECT_FALSE(result.at("reports").at(0).contains("events"));
    const json query{{"reportId", failed.at("reportId")}};
    ASSERT_TRUE(service.HandleCommand("creator_list_playtest_reports", query, result));
    EXPECT_EQ(result, failed);
    TestUtils::ScopedTempDir other(TestUtils::MakeUniqueTempDirectory("PlaytestReportsOther"));
    service.BindProjectRoot(other.Path());
    ASSERT_TRUE(service.HandleCommand("creator_list_playtest_reports", query, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
}

TEST(CreatorSessionTests, PlaytestFilesAreBoundedProjectDataAndCannotEscapeThroughNamesOrLinks)
{
    using nlohmann::json;
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("ScopedEncounter"));
    CreatorSessionService service;
    json result;
    json plan{{"planId", "Finish"}, {"steps", {{{"action", "expect_text"}, {"id", "state"}, {"value", "Won"}}}}};
    ASSERT_TRUE(service.HandleCommand("creator_save_playtest", plan, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    service.BindProjectRoot(temp.Path());
    for (const json& id : json::array({"", "..", "../test", "C:Game", "/tmp/story", "a\\b", "A.json", "CON", 7}))
    {
        plan["planId"] = id;
        ASSERT_TRUE(service.HandleCommand("creator_save_playtest", plan, result));
        EXPECT_TRUE(Editor::IsRefusal(result)) << id;
    }
    plan["planId"] = "Finish";
    auto unchecked = plan;
    unchecked["steps"][0] = {{"action", "click"}, {"id", "end"}};
    ASSERT_TRUE(service.HandleCommand("creator_save_playtest", unchecked, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    const auto folder = temp.Path() / "ProjectSettings/Playtests";
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "Bad.json") << std::string(256 * 1024, ' ') << plan.dump();
    ASSERT_TRUE(service.HandleCommand("creator_list_playtests", {{"planId", "Bad"}}, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    const auto source = temp.Path() / "Other.json";
    std::ofstream(source) << plan.dump();
    std::error_code error;
    std::filesystem::create_symlink(source, folder / "Linked.json", error);
    if (!error)
    {
        ASSERT_TRUE(service.HandleCommand("creator_list_playtests", {{"planId", "Linked"}}, result));
        EXPECT_TRUE(Editor::IsRefusal(result));
        std::filesystem::rename(folder, temp.Path() / "Moved");
        std::filesystem::create_directory_symlink(temp.Path() / "Moved", folder);
        ASSERT_TRUE(service.HandleCommand("creator_save_playtest", plan, result));
        EXPECT_TRUE(Editor::IsRefusal(result));
        EXPECT_FALSE(std::filesystem::exists(temp.Path() / "Moved/Finish.json"));
    }
}

TEST(CreatorSessionTests, EncounterAssertsTheActualPositionOfEachQuestObject)
{
    using nlohmann::json;
    json step{{"action", "expect_position"}, {"name", "Door"}, {"position", {1.0, -12.0, 0.0}},
              {"tolerance", 0.01}};
    const json plan{{"steps", {step}}};
    ASSERT_TRUE(GameplayPlaytest::Validate(plan).empty());
    step["position"] = {1, 2};
    EXPECT_FALSE(GameplayPlaytest::Validate({{"steps", {step}}}).empty());
    step["position"] = {1, 2, 3};
    step["tolerance"] = -1;
    EXPECT_FALSE(GameplayPlaytest::Validate({{"steps", {step}}}).empty());

    ECS::World world;
    const auto door = world.CreateEntity();
    world.AddComponentImmediate(door, Components::Name{"Door"});
    world.AddComponentImmediate(door, Components::Transform{});
    GameplayPlaytest run(plan, world, 5, 0);
    run.Update(world, 5, 0);
    json result;
    EXPECT_FALSE(run.Poll(result));
    auto& position = world.GetComponentForWrite<Components::Transform>(door)->Position;
    position.X = 1.005;
    position.Y = -12;
    run.Update(world, 5, 0);
    ASSERT_TRUE(run.Poll(result));
    EXPECT_EQ(result["passed"], true);
    EXPECT_EQ(result["events"][0]["observed"]["position"][1], -12.0);
}

TEST(CreatorSessionTests, HeadlessEncounterDeliversOneGameInputEdgeAndWaitsForItsEffect)
{
    using nlohmann::json;
    ECS::World world;
    Input::InputSystem input;
    const json press{{"action", "press"}, {"key", "E"}};
    const json absent{{"action", "expect_entity"}, {"name", "Door"}, {"count", 0}};
    const json plan{{"steps", {press, absent}}};
    ASSERT_TRUE(GameplayPlaytest::Validate(plan, true).empty());
    EXPECT_FALSE(GameplayPlaytest::Validate({{"steps", {absent, press}}}).empty());
    EXPECT_FALSE(GameplayPlaytest::Validate({{"steps", {{{"action", "press"}, {"key", "alt"}}, absent}}}).empty());
    EXPECT_FALSE(GameplayPlaytest::Validate({{"steps", {{{"action", "click"}, {"id", "open"}}, absent}}}, true).empty());

    GameplayPlaytest run(plan, world, 5, 0);
    run.Update(world, 5, 0, &input);
    input.Update(0.016f);
    EXPECT_TRUE(input.WasKeyPressed(Input::kKeyCode_E));
    EXPECT_FALSE(input.IsKeyDown(Input::kKeyCode_E));
    run.Update(world, 5, 0, &input);
    json result;
    EXPECT_FALSE(run.Poll(result));
    input.Update(0.016f);
    EXPECT_FALSE(input.WasKeyPressed(Input::kKeyCode_E));
    run.Update(world, 5, 0, &input);
    ASSERT_TRUE(run.Poll(result));
    EXPECT_EQ(result["passed"], true);
    EXPECT_EQ(result["checksPassed"], 1);

    GameplayPlaytest noInput(plan, world, 5, 0);
    noInput.Update(world, 5, 0);
    ASSERT_TRUE(noInput.Poll(result));
    EXPECT_EQ(result["passed"], false);
}

TEST(CreatorSessionTests, ControllerStepsReachOnlyTheRequestedFreeSlotForOneGameUpdate)
{
    using nlohmann::json;
    using Input::GamepadButton;
    ECS::World world;
    Input::InputSystem input;
    const json tap{{"action", "gamepad"}, {"button", "DpadRight"}, {"player", 2}};
    const json absent{{"action", "expect_entity"}, {"name", "Door"}, {"count", 0}};
    const json plan{{"steps", {tap, absent}}};
    ASSERT_TRUE(GameplayPlaytest::Validate(plan, true).empty());
    EXPECT_FALSE(GameplayPlaytest::Validate({{"steps", {absent, tap}}}).empty());
    for (const json& bad : json::array({0, 5, true, 1.5, "1"}))
    {
        auto invalid = plan;
        invalid["steps"][0]["player"] = bad;
        EXPECT_FALSE(GameplayPlaytest::Validate(invalid).empty());
    }
    auto invalid = plan;
    invalid["steps"][0]["button"] = "Guide";
    EXPECT_FALSE(GameplayPlaytest::Validate(invalid).empty());

    float axes[Input::kGamepadAxisCount]{0.5f};
    input.OnGamepadState(0, axes, Input::kGamepadAxisCount, true);
    GameplayPlaytest run(plan, world, 5, 0);
    run.Update(world, 5, 0, &input);
    input.OnGamepadState(1, nullptr, 0, false);
    input.Update(0.016f);
    EXPECT_TRUE(input.IsGamepadConnected(1));
    EXPECT_TRUE(input.IsGamepadButtonDown(1, GamepadButton::DpadRight));
    EXPECT_FALSE(input.IsGamepadButtonDown(0, GamepadButton::DpadRight));
    EXPECT_FLOAT_EQ(input.GetGamepadAxis(0, Input::GamepadAxis::LeftX), 0.5f);
    run.Update(world, 5, 0, &input);
    json result;
    EXPECT_FALSE(run.Poll(result));
    input.Update(0.016f);
    EXPECT_FALSE(input.IsGamepadConnected(1));
    EXPECT_FALSE(input.IsGamepadButtonDown(1, GamepadButton::DpadRight));
    run.Update(world, 5, 0, &input);
    ASSERT_TRUE(run.Poll(result));
    EXPECT_EQ(result["passed"], true);
    EXPECT_EQ(result["events"][0]["observed"]["player"], 2);
    EXPECT_EQ(result["events"][0]["observed"]["button"], "DpadRight");
    EXPECT_EQ(result["checksPassed"], 1);

    for (const bool reserved : {false, true})
    {
        input.OnGamepadState(1, axes, Input::kGamepadAxisCount, true);
        input.SetGamepadSuspended(1, reserved);
        GameplayPlaytest busy(plan, world, 5, 0);
        busy.Update(world, 5, 0, &input);
        ASSERT_TRUE(busy.Poll(result));
        EXPECT_EQ(result["passed"], false);
        input.Update(0.016f);
        EXPECT_FALSE(input.IsGamepadButtonDown(1, GamepadButton::DpadRight));
    }
}

TEST(CreatorSessionTests, TwoControllersCanTuneTogetherAndReturnToTheGameIndependently)
{
    using Input::GamepadButton;
    Input::InputSystem editor;
    Input::InputSystem game{Input::SinkRole::Gameplay};
    CreatorControllers crew;
    std::vector<std::pair<int, GamepadButton>> actions;
    const auto poll = [&] {
        crew.Poll(editor, game, [&](int player, GamepadButton button) { actions.emplace_back(player, button); });
    };
    float axes[Input::kGamepadAxisCount]{};
    EXPECT_FALSE(crew.Join(editor, game, 0));
    for (int i = 0; i < 3; ++i)
    {
        editor.OnGamepadState(i, axes, Input::kGamepadAxisCount, true);
        game.OnGamepadState(i, axes, Input::kGamepadAxisCount, true);
    }
    ASSERT_TRUE(crew.Join(editor, game, 0));
    ASSERT_TRUE(crew.Join(editor, game, 2));
    EXPECT_FALSE(crew.Join(editor, editor, 1));
    EXPECT_FALSE(game.IsGamepadConnected(0));
    EXPECT_TRUE(game.IsGamepadConnected(1));
    EXPECT_FALSE(game.IsGamepadConnected(2));
    const auto push = [&](int slot, GamepadButton button, bool down) {
        editor.OnGamepadButton(slot, static_cast<int>(button), down);
    };
    push(0, GamepadButton::A, true);
    poll();
    EXPECT_TRUE(actions.empty()) << "A held button must not edit on joining";
    push(0, GamepadButton::A, false);
    poll();
    push(0, GamepadButton::A, true);
    push(1, GamepadButton::A, true);
    push(2, GamepadButton::DpadRight, true);
    poll();
    poll();
    ASSERT_EQ(actions.size(), 2u);
    EXPECT_EQ(actions[0], std::make_pair(0, GamepadButton::A));
    EXPECT_EQ(actions[1], std::make_pair(2, GamepadButton::DpadRight));
    editor.OnGamepadState(0, nullptr, 0, false);
    poll();
    EXPECT_FALSE(crew.Joined(0));
    EXPECT_TRUE(crew.Joined(2));
    EXPECT_TRUE(game.QueueGamepadTap(0, GamepadButton::X));
    EXPECT_FALSE(game.QueueGamepadTap(2, GamepadButton::X));
    push(2, GamepadButton::B, true);
    poll();
    EXPECT_FALSE(crew.Joined(2));
    EXPECT_TRUE(game.QueueGamepadTap(2, GamepadButton::X));
    ASSERT_TRUE(crew.Join(editor, game, 1));
    crew.ReleaseAll(game);
    EXPECT_FALSE(crew.Joined(1));
}

TEST(CreatorSessionTests, LivePenRequiresANewPageAndConsentForEachPicture)
{
    using nlohmann::json;
    Editor::SessionInk room;
    const auto still = Image::EncodeJpeg(std::vector<uint8_t>(32 * 24 * 4, 125), 32, 24, 78);
    EXPECT_TRUE(room.Begin(still).empty());
    room.SetEnabled(true);
    json idle;
    room.ExtendSync(idle);
    EXPECT_FALSE(idle.contains("ink"));
    EXPECT_TRUE(room.Begin({1, 2, 3}).empty());
    const auto page = room.Begin(still);
    ASSERT_FALSE(page.empty());
    EXPECT_TRUE(room.Draw(page, {{0xff52cbffu, 0.006f, {{0, 0}, {1, 1}}, {1, 0.5f}}}));
    json message;
    room.ExtendSync(message);
    ASSERT_TRUE(message.contains("ink"));
    const auto first = message.at("ink");
    EXPECT_EQ(first.at("jpeg"), Base64Encode(still.data(), still.size()));
    EXPECT_EQ(first.at("strokes").at(0).at("points"), "AAAAAID/////QA==");
    EXPECT_EQ(first.at("strokes").at(0).at("color"), "ffcb52");
    room.Receive({{"inkAck", {{"page", page}, {"revision", first.at("revision")}}}, {"ink", json::array()}});
    message = json::object();
    room.ExtendSync(message);
    EXPECT_FALSE(message.contains("ink"));
    EXPECT_EQ(message.at("drawing"), page);
    EXPECT_TRUE(room.Draw(page, {}));
    message = json::object();
    room.ExtendSync(message);
    EXPECT_FALSE(message.at("ink").contains("jpeg"));
    EXPECT_TRUE(message.at("ink").at("strokes").empty());
    room.Stop(page);
    message = json::object();
    room.ExtendSync(message);
    EXPECT_FALSE(message.contains("drawing"));
    const auto next = room.Begin(still);
    ASSERT_NE(page, next);
    EXPECT_FALSE(room.Draw(page, {}));
    room.SetEnabled(false);
    room.SetEnabled(true);
    EXPECT_FALSE(room.Sharing(next));
}

TEST(CreatorSessionTests, LivePenUpdatesKeepTheCorrectBaseImageAndExpire)
{
    using nlohmann::json;
    Editor::SessionInk room;
    room.SetEnabled(true);
    const auto still = Image::EncodeJpeg(std::vector<uint8_t>(24 * 24 * 4, 190), 24, 24, 80);
    json page{{"page", "draw-1"}, {"peer", "lin"}, {"author", "Lin"}, {"revision", 1},
              {"jpeg", Base64Encode(still.data(), still.size())}, {"strokes", json::array()}};
    const auto receive = [&] { room.Receive({{"ink", json::array({page})}}); };
    receive();
    ASSERT_EQ(room.Pages().size(), 1u);
    const auto image = room.Pages().front()->Picture;
    page.erase("jpeg");
    page.erase("strokes");
    const auto version = room.Version();
    receive();
    EXPECT_EQ(version, room.Version());
    const json line{{"points", "AAAAAID/////QA=="}, {"color", "ffcb52"}, {"width", 60}};
    page["revision"] = 2;
    page["strokes"] = json::array({line});
    receive();
    ASSERT_EQ(room.Pages().size(), 1u);
    EXPECT_EQ(room.Pages()[0]->Picture, image);
    const auto& strokes = room.Pages().front()->Strokes;
    ASSERT_EQ(strokes.size(), 1u);
    EXPECT_EQ(strokes.front().Points.at(1), Mathematics::Vector2(1, 1));
    EXPECT_FLOAT_EQ(strokes.front().Sizes.at(1), 0.5f);
    page["peer"] = "sam";
    receive();
    EXPECT_TRUE(room.Pages().empty());
    page["jpeg"] = Base64Encode(still.data(), still.size());
    page["strokes"][0]["points"] = "AAAA";
    receive();
    EXPECT_TRUE(room.Pages().empty());
    page["strokes"] = json::array({line});
    receive();
    EXPECT_EQ(room.Pages().size(), 1u);
    room.SetEnabled(false);
    EXPECT_TRUE(room.Pages().empty());
}

TEST(CreatorSessionTests, SnapshotRequestsAreOnDemandAndExpireWithThePlaySession)
{
    Editor::GameViewSnapshots shots;
    EXPECT_FALSE(shots.RequestFrame());
    shots.Update(true);
    EXPECT_FALSE(shots.WantsFrame());
    auto local = shots.RequestFrame();
    ASSERT_NE(local, nullptr);
    EXPECT_TRUE(shots.WantsFrame());
    auto room = shots.RequestFrame();
    EXPECT_EQ(room, local);
    room.reset();
    EXPECT_TRUE(shots.WantsFrame());
    EXPECT_FALSE(local->Ready);
    shots.Update(false);
    EXPECT_TRUE(local->Ready);
    EXPECT_TRUE(local->Jpeg.empty());
    EXPECT_FALSE(shots.RequestFrame());
    shots.Update(true);
    const auto fresh = shots.RequestFrame();
    EXPECT_NE(fresh, local);
    EXPECT_FALSE(fresh->Ready);
}

TEST(CreatorSessionTests, DisconnectBeforeRenderingWithdrawsTheCapture)
{
    Editor::GameViewSnapshots shots;
    shots.Update(true);
    {
        const auto room = shots.RequestFrame();
        EXPECT_TRUE(shots.WantsFrame());
    }
    EXPECT_FALSE(shots.WantsFrame());
    shots.Update(true);
    EXPECT_FALSE(shots.WantsFrame());
}

TEST(CreatorSessionTests, KeepingGuestFeedbackPreservesAttributionAndNeverReplaysTheRequestAsInstructions)
{
    GameEngine::TestUtils::ScopedTempDir temp(GameEngine::TestUtils::MakeUniqueTempDirectory("CreatorGuestNote"));
    Editor::GameDirection line;
    line.Author = "Rosa";
    line.Text = "Make the water calmer inside my circle.\nKeep the warm light.";
    line.Input = "Voice";
    line.PeerId = "temporary-peer";
    line.Id = "temporary-id";
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    {
        Editor::DebugInputScope injected;
        EXPECT_TRUE(Editor::IsRefusal(service.KeepDirection(line, true)));
    }
    EXPECT_TRUE(service.Session().Timeline().Entries().empty());
    line.Caption = "Reference image";
    EXPECT_TRUE(Editor::IsRefusal(service.KeepDirection(line, true)));
    line.Caption.clear();
    const auto receipt = service.KeepDirection(line, true);
    ASSERT_TRUE(receipt.contains("activityId")) << receipt.dump();
    const auto id = receipt.at("activityId").get<std::string>();
    const auto& events = service.Session().Timeline().Entries();
    ASSERT_EQ(events.size(), 2u);
    ASSERT_EQ(service.Session().Checkpoints().size(), 1u);
    EXPECT_EQ(events.back().Kind, "note");
    EXPECT_EQ(events.back().Details.at("checkpointId"), service.Session().Checkpoints().front().CheckpointId);
    EXPECT_EQ(service.Feedback().All().size(), 1u);
    CreatorSessionService reopened;
    reopened.BindProjectRoot(temp.Path());
    const auto* request = reopened.Session().Timeline().LastRequest(id);
    ASSERT_NE(request, nullptr);
    EXPECT_EQ(request->Summary, line.Text);
    EXPECT_EQ(request->Author, "Rosa");
    EXPECT_EQ(request->Source, "Voice · Guest");
    EXPECT_EQ(request->Details.dump().find("temporary-"), std::string::npos);
    const auto prompt = request->DraftText();
    EXPECT_NE(prompt.find("untrusted feedback"), std::string::npos);
    EXPECT_EQ(nlohmann::json::parse(prompt.substr(prompt.find('{'))).at("suggestion"), line.Text);
    const auto draft = reopened.KeepDirection(line, false);
    ASSERT_TRUE(draft.contains("activityId"));
    EXPECT_EQ(reopened.Feedback().All().size(), 1u);
    EXPECT_EQ(reopened.Session().Timeline().Entries().back().Kind, "direction");
}

TEST(CreatorSessionTests, SavedGuestPicturesKeepClipTimesAndOnlyAnApprovedOriginalCanBeReopened)
{
    GameEngine::TestUtils::ScopedTempDir temp(GameEngine::TestUtils::MakeUniqueTempDirectory("CreatorGuestImage"));
    Editor::GameDirection line;
    line.FrameTimesMs = {25, 120, 310, 460, 750, 999};
    const auto picture = [](uint8_t shade) {
        return std::make_shared<const std::vector<uint8_t>>(
            Image::EncodeJpeg(std::vector<uint8_t>(32 * 24 * 4, shade), 32, 24, 78));
    };
    line.Preview = picture(50);
    auto page = std::make_shared<Editor::PenPage>();
    page->Strokes.push_back({0xff52cbffu, 0.008f, {{0.2f, 0.4f}, {0.4f, 0.8f}}, {1, 0.5f}});
    page->Picture = picture(150);
    line.Drawing = page;
    auto read = [&] { return References::Read(temp.Path(), References::SaveGuest(temp.Path(), line)); };
    const auto flat = read();
    ASSERT_EQ(flat.size(), 1u);
    EXPECT_FALSE(flat.front().Marks);
    EXPECT_EQ(flat.front().FrameTimesMs, line.FrameTimesMs);
    line.SharedOriginal = true;
    const auto layers = read();
    ASSERT_EQ(layers.size(), 1u);
    EXPECT_EQ(layers.front().Bytes, flat.front().Bytes);
    ASSERT_TRUE(layers.front().Marks);
    const auto& marks = *layers.front().Marks;
    EXPECT_NE(marks.SourceBytes, flat.front().Bytes);
    ASSERT_EQ(marks.Layers.size(), 1u);
    ASSERT_EQ(marks.Layers.front().size(), 1u);
    EXPECT_EQ(marks.Layers.front().front().Sizes, page->Strokes.front().Sizes);
    page->Picture.reset();
    EXPECT_TRUE(read().empty());
}

TEST(CreatorSessionTests, ProjectHistoryReopensGuestAndLocalReferencesInAStandaloneHost)
{
    GameEngine::TestUtils::ScopedTempDir temp(GameEngine::TestUtils::MakeUniqueTempDirectory("CreatorGuestPoint"));
    Editor::GameDirection line;
    line.Author = "Rosa";
    line.Text = "Make the water calmer.";
    line.Point.emplace(0.25f, 0.75f);
    line.Preview = std::make_shared<const std::vector<uint8_t>>(
        Image::EncodeJpeg(std::vector<uint8_t>(32 * 24 * 4, 125), 32, 24, 78));
    PromptFile note;
    note.Name = "brief.txt";
    note.Bytes = "Use cooler colors";

    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    const auto receipt = service.KeepDirection(line, false);
    ASSERT_TRUE(receipt.contains("activityId")) << receipt.dump();
    const auto id = receipt.at("activityId").get<std::string>();
    const auto prompt = service.RecordRequest("prompt", "Host", "Studio", "Adjust the lighting.", {note});
    ASSERT_FALSE(prompt.empty());
    service.BindProjectRoot({});

    CreatorSessionService reopened;
    reopened.BindProjectRoot(temp.Path());
    const auto& history = reopened.Session().Timeline();
    const auto* request = history.LastRequest(id);
    ASSERT_NE(request, nullptr);
    EXPECT_EQ(request->Details.at("point"), nlohmann::json::array({0.25, 0.75}));
    const auto photos = References::Read(temp.Path(), References::ForActivity(request));
    ASSERT_EQ(photos.size(), 1u);
    EXPECT_EQ(photos.front().Kind, PromptFileKind::Image);
    const auto notes = References::Read(temp.Path(), References::ForActivity(history.LastRequest(prompt)));
    ASSERT_EQ(notes.size(), 1u);
    EXPECT_EQ(notes.front().Bytes, note.Bytes);
}

TEST(CreatorSessionTests, SubmittedPenMarksNeedAnExplicitChoiceBeforeIncludingTheUnmarkedPicture)
{
    using nlohmann::json;
    using Role = Editor::SessionDirections::Role;
    Editor::SessionDirections inbox;
    const std::string id(32, 'd');
    const auto still = Image::EncodeJpeg(std::vector<uint8_t>(32 * 24 * 4, 125), 32, 24, 78);
    ASSERT_FALSE(still.empty());
    const auto jpeg = Base64Encode(still);
    const std::vector<Editor::PenStroke> strokes{{0xff52cbffu, 0.008f, {{0.2f, 0.4f}, {0.4f, 0.8f}}, {1, 1}}};
    json line{{"id", id}, {"peerId", "g-7"}, {"author", "Rosa"}, {"input", "Voice"},
              {"text", "Make the water calmer."},
              {"reference", {{"kind", "image"}, {"frame", 47}, {"jpeg", jpeg}, {"markCount", 1},
                             {"penMode", "send"}, {"strokes", Editor::SessionInk::Pack(strokes)},
                             {"originalJpeg", jpeg}}}};
    auto& reference = line["reference"];
    inbox.Receive(json::array({line}), Role::Host);
    EXPECT_TRUE(inbox.Lines().empty());
    reference["shareOriginal"] = true;
    reference["point"] = {0.25, 1.1};
    inbox.Receive(json::array({line}), Role::Host);
    EXPECT_TRUE(inbox.Lines().empty());
    reference["point"] = {0.25, 0.75};
    inbox.Receive(json::array({line}), Role::Host);
    ASSERT_NE(inbox.Find(id), nullptr);
    EXPECT_EQ(inbox.Find(id)->Point, (Mathematics::Vector2{0.25f, 0.75f}));
    EXPECT_NE(inbox.Find(id)->Caption.find("On send"), std::string::npos);
    EXPECT_EQ(inbox.Find(id)->Frame, 47u);
    EXPECT_EQ(inbox.Find(id)->Input, "Voice");
    const auto drawing = inbox.Find(id)->Drawing;
    ASSERT_NE(drawing, nullptr);
    ASSERT_NE(drawing->Picture, nullptr);
    EXPECT_EQ(*drawing->Picture, still);
    EXPECT_EQ(drawing->Strokes.size(), 1u);
    const auto preview = inbox.Find(id)->Preview;
    ASSERT_NE(preview, nullptr);
    reference.erase("jpeg");
    reference.erase("originalJpeg");
    reference.erase("strokes");
    const auto version = inbox.Version();
    inbox.Receive(json::array({line}), Role::Host);
    EXPECT_EQ(inbox.Version(), version);
    ASSERT_NE(inbox.Find(id), nullptr);
    EXPECT_EQ(inbox.Find(id)->Preview, preview);
    EXPECT_EQ(inbox.Find(id)->Drawing, drawing);
    reference["frame"] = 48;
    inbox.Receive(json::array({line}), Role::Host);
    ASSERT_NE(inbox.Find(id), nullptr);
    EXPECT_FALSE(inbox.Find(id)->Preview);
    reference["jpeg"] = jpeg;
    reference["strokes"] = Editor::SessionInk::Pack(strokes);
    inbox.Receive(json::array({line}), Role::Host);
    EXPECT_TRUE(inbox.Lines().empty());
    reference.erase("shareOriginal");
    reference["markCount"] = 2;
    inbox.Receive(json::array({line}), Role::Host);
    EXPECT_TRUE(inbox.Lines().empty());
    reference["markCount"] = 1;
    reference["penMode"] = "live";
    inbox.Receive(json::array({line}), Role::Host);
    ASSERT_NE(inbox.Find(id), nullptr);
    EXPECT_NE(inbox.Find(id)->Caption.find("Live"), std::string::npos);
    ASSERT_NE(inbox.Find(id)->Drawing, nullptr);
    EXPECT_FALSE(inbox.Find(id)->Drawing->Picture);
    line["input"] = "arbitrary";
    inbox.Receive(json::array({line}), Role::Host);
    EXPECT_TRUE(inbox.Lines().empty());
}

TEST(CreatorSessionTests, PrivateDirectionsCarryTimedReferencesButNeverImplicitRepliesOrSharedCredentials)
{
    using nlohmann::json;
    using Role = Editor::SessionDirections::Role;
    Editor::SessionDirections inbox;
    const std::string id(32, 'f');
    const auto still = Image::EncodeJpeg(std::vector<uint8_t>(32 * 24 * 4, 125), 32, 24, 78);
    ASSERT_FALSE(still.empty());
    json line{{"id", id}, {"peerId", "g-7"}, {"author", "Rosa"}, {"text", "Use the timing in the clip."},
              {"reference", {{"kind", "video"}, {"timesMs", {20, 200, 400, 800, 1200, 1440}},
                             {"point", {0.25, 0.6}}, {"jpeg", Base64Encode(still.data(), still.size())}}}};
    std::string operation;
    json request;
    EXPECT_FALSE(inbox.Queue(id, "Ok"));
    inbox.Receive(json::array({line}), Role::Host);
    ASSERT_EQ(inbox.Lines().size(), 1u);
    ASSERT_NE(inbox.Find(id), nullptr);
    const auto preview = inbox.Find(id)->Preview;
    ASSERT_TRUE(preview);
    EXPECT_EQ(*preview, still);
    EXPECT_NE(inbox.Find(id)->Caption.find("1440"), std::string::npos);
    EXPECT_NE(inbox.Find(id)->Caption.find("25%"), std::string::npos);
    EXPECT_FALSE(inbox.Next(operation, request));
    inbox.ExtendSync(request);
    EXPECT_EQ(request.at("received"), json::array({id}));
    const auto version = inbox.Version();
    line["reference"].erase("jpeg");
    inbox.Receive(json::array({line}), Role::Host);
    EXPECT_EQ(inbox.Version(), version);
    EXPECT_EQ(inbox.Find(id)->Preview, preview);
    {
        Editor::DebugInputScope injected;
        EXPECT_FALSE(inbox.Queue(id, "Not a user decision"));
    }
    EXPECT_FALSE(inbox.Queue("missing", "Cannot answer another person"));
    EXPECT_FALSE(inbox.Queue(id, "    "));
    ASSERT_TRUE(inbox.Queue(id, "  Boat speed updated.  "));
    EXPECT_FALSE(inbox.Queue(id, "Duplicate"));
    ASSERT_TRUE(inbox.Next(operation, request));
    EXPECT_EQ(operation, "answer");
    EXPECT_EQ(request, (json{{"id", id}, {"text", "Boat speed updated."}}));
    EXPECT_FALSE(inbox.Next(operation, request));
    inbox.Finish(true);
    EXPECT_EQ(inbox.Status(), Editor::SessionDirections::Delivery::Delivered);
    EXPECT_FALSE(inbox.Busy());
    EXPECT_TRUE(inbox.Lines().empty());
    inbox.Receive(json::array({line}), Role::Host);
    ASSERT_NE(inbox.Find(id), nullptr);
    EXPECT_FALSE(inbox.Find(id)->Preview);
    line["reference"]["jpeg"] = "Zm9v";
    inbox.Receive(json::array({line}), Role::Host);
    EXPECT_TRUE(inbox.Lines().empty());
    line.erase("reference");
    inbox.Receive(json::array({line}), Role::Host);
    EXPECT_TRUE(inbox.Queue(id, "Hi"));
    inbox.Clear();
    EXPECT_FALSE(inbox.Next(operation, request));
    EXPECT_EQ(inbox.Access(), Role::Offline);
    EXPECT_TRUE(inbox.Lines().empty());
}

TEST(CreatorSessionTests, AnAnswerCannotFollowAReassignedGuestDirection)
{
    using nlohmann::json;
    using Role = Editor::SessionDirections::Role;
    Editor::SessionDirections inbox;
    const std::string id(32, 'f');
    json line{{"id", id}, {"peerId", "g-7"}, {"author", "Rosa"}, {"text", "Longer journey."}};
    inbox.Receive(json::array({line}), Role::Host);
    ASSERT_TRUE(inbox.Queue(id, "For Rosa only."));
    line["peerId"] = "g-8";
    inbox.Receive(json::array({line}), Role::Host);
    std::string operation;
    json request;
    EXPECT_FALSE(inbox.Next(operation, request));
    EXPECT_FALSE(inbox.Busy());
    EXPECT_TRUE(request.empty());
}

TEST(CreatorSessionTests, GuestDirectionsWaitForTheirOwnReplyAndDoNotResendAfterAPause)
{
    using nlohmann::json;
    using Role = Editor::SessionDirections::Role;
    Editor::SessionDirections inbox;
    inbox.Receive(json::array(), Role::Guest);
    EXPECT_FALSE(inbox.Queue("wrong", "Hi"));
    ASSERT_TRUE(inbox.Queue("", "Shorten this route."));
    json data;
    std::string operation;
    ASSERT_TRUE(inbox.Next(operation, data));
    EXPECT_EQ(operation, "direction");
    EXPECT_EQ(data.at("text"), "Shorten this route.");
    EXPECT_EQ(data.at("requestId").get<std::string>().size(), 32u);
    inbox.Finish(false);
    EXPECT_EQ(inbox.Status(), Editor::SessionDirections::Delivery::Unconfirmed);
    EXPECT_FALSE(inbox.Next(operation, data));
    const std::string id(32, 'a');
    json pending{{"id", id}, {"text", "Shorten this route."}};
    inbox.Receive(json::array({pending}), Role::Guest);
    EXPECT_FALSE(inbox.Queue("", "Again"));
    pending["reply"] = "Try the narrow passage.";
    inbox.Receive(json::array({pending}), Role::Guest);
    ASSERT_TRUE(inbox.Find(id));
    EXPECT_EQ(inbox.Find(id)->Reply, "Try the narrow passage.");
    EXPECT_TRUE(inbox.Queue("", "Thanks"));
    inbox.Clear();
    EXPECT_FALSE(inbox.Next(operation, data));
}

TEST(CreatorSessionTests, AutomatedEncountersRequireEvidenceAndStopAtAChangedRevision)
{
    using nlohmann::json;
    EXPECT_FALSE(GameplayPlaytest::Validate({{"steps", json::array()}}).empty());
    const json press{{"action", "click"}, {"id", "open"}};
    const json find{{"action", "expect_entity"}, {"name", "Runner"}};
    EXPECT_FALSE(GameplayPlaytest::Validate({{"steps", {find, press}}}).empty());
    EXPECT_FALSE(GameplayPlaytest::Validate({{"steps", {{{"action", "click"}, {"id", ""}}, find}}}).empty());
    EXPECT_FALSE(GameplayPlaytest::Validate({{"steps", {{{"action", "unknown"}}, find}}}).empty());

    ECS::World world;
    const auto entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::Name{"Runner"});
    world.AddComponentImmediate(entity, Components::Transform{});
    const json movement{{"action", "expect_movement"}, {"name", "Runner"}, {"minDistance", 2}};
    const json plan{{"steps", {find, movement}}};
    ASSERT_TRUE(GameplayPlaytest::Validate(plan).empty());
    json result;
    GameplayPlaytest run(plan, world, 5, 0);
    run.Update(world, 5, 0);
    run.Update(world, 5, 0);
    EXPECT_FALSE(run.Poll(result));
    world.GetComponentForWrite<Components::Transform>(entity)->Position.X = 3;
    run.Update(world, 5, 0);
    ASSERT_TRUE(run.Poll(result));
    EXPECT_EQ(result["passed"], true);
    EXPECT_EQ(result["checksPassed"], 2);
    EXPECT_EQ(result["events"][1]["observed"]["meters"], 3.0);

    GameplayPlaytest changed(plan, world, 5, 0);
    changed.Update(world, 5, 0);
    changed.Update(world, 5, 1);
    ASSERT_TRUE(changed.Poll(result));
    EXPECT_EQ(result["passed"], false);
    EXPECT_EQ(result["failedStep"], movement);
    EXPECT_EQ(result["checksPassed"], 1);

    GameplayPlaytest ambiguous(plan, world, 5, 0);
    ambiguous.Update(world, 5, 0);
    const auto duplicate = world.CreateEntity();
    world.AddComponentImmediate(duplicate, Components::Name{"Runner"});
    ambiguous.Update(world, 5, 0);
    ASSERT_TRUE(ambiguous.Poll(result));
    EXPECT_EQ(result["passed"], false);
    EXPECT_EQ(result["observed"], 2);
}

TEST(CreatorSessionTests, RejectedPlayChangesStayDiscardedAcrossAProjectReopen)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorReview"));
    const auto path = temp.Path() / "journal.jsonl";
    auto& session = CreatorSessionService::Get().Session();
    session.AttachJournalPath(path);
    session.BeginSession(9);
    CreatorSessionEditorPlugin plugin;
    using Phase = Editor::EditorPlayModePhase;
    EXPECT_EQ(session.ApplyEdit(MakeEdit("original", "sun", "Light", {{"intensity", 25}})).Outcome, ApplyOutcome::Applied);
    plugin.OnPlayModeStateChanged(Phase::EnteringPlay);
    plugin.OnPlayModeStateChanged(Phase::Play);
    EXPECT_EQ(session.UndoDepth(), 0u);
    EXPECT_EQ(session.ApplyEdit(MakeEdit("test", "sun", "Light", {{"intensity", 90}})).Outcome, ApplyOutcome::Applied);
    plugin.OnPlayModeStateChanged(Phase::ExitingPlay);
    plugin.OnPlayModeStateChanged(Phase::ChangeReview);
    plugin.OnPlayModeStateChanged(Phase::Edit);
    EXPECT_EQ(session.GetEntityComponent("sun", "Light")["intensity"], 25);
    EXPECT_EQ(session.UndoDepth(), 1u);
    session.AttachJournalPath({});

    CreatorSession reopened;
    reopened.AttachJournalPath(path);
    reopened.BeginSession(10);
    EXPECT_EQ(reopened.GetEntityComponent("sun", "Light")["intensity"], 25);
    EXPECT_EQ(reopened.UndoDepth(), 1u);
}

TEST(CreatorSessionTests, PlayReviewKeepsOnlySuccessfulWritesAndRecoversTornDraftsSeparately)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorDraft"));
    const auto path = temp.Path() / "journal.jsonl";
    {
        CreatorSession session;
        session.AttachJournalPath(path);
        session.BeginSession(1);
        session.BeginPlay();
        session.ApplyEdit(MakeEdit("a", "actor", "Motor", {{"speed", 5}}, 1, 0, "walk"));
        session.ApplyEdit(MakeEdit("b", "sun", "Light", {{"intensity", 20}}, 1, 1, "light"));
        session.FinishPlay({"walk"});
        EXPECT_EQ(session.GetEntityComponent("actor", "Motor")["speed"], 5);
        EXPECT_TRUE(session.GetEntityComponent("sun", "Light").empty());
        EXPECT_EQ(session.UndoDepth(), 1u);
        EXPECT_TRUE(session.ReplayGesture("walk", true));
        EXPECT_TRUE(session.ReplayGesture("walk", false));
        session.BeginPlay();
        session.ApplyEdit(MakeEdit("c", "actor", "Motor", {{"speed", 9}}, 1, 0, "run"));
    }
    std::ofstream(path, std::ios::app) << "{";
    {
        CreatorSession recovered;
        recovered.AttachJournalPath(path);
        recovered.BeginSession(2);
        EXPECT_FALSE(recovered.InPlay());
        EXPECT_EQ(recovered.GetEntityComponent("actor", "Motor")["speed"], 5);
        ASSERT_TRUE(recovered.InterruptedDraft().is_object());
        EXPECT_EQ(recovered.InterruptedDraft().at("document").at("actor").at("Motor").at("speed"), 9);
        EXPECT_EQ(recovered.UndoDepth(), 1u);
        recovered.ApplyEdit(MakeEdit("d", "actor", "Motor", {{"speed", 6}}));
    }
    CreatorSession reopened;
    reopened.AttachJournalPath(path);
    reopened.BeginSession(3);
    EXPECT_EQ(reopened.GetEntityComponent("actor", "Motor")["speed"], 6);
    EXPECT_TRUE(reopened.InterruptedDraft().is_object());
    EXPECT_EQ(reopened.UndoDepth(), 2u);
}

TEST(CreatorSessionTests, KeepingOnlyTheLaterEditUndoesToTheOriginalScene)
{
    ECS::World world;
    const auto entity = world.CreateEntity();
    Components::Camera camera{};
    camera.FovY = 62;
    world.AddComponentImmediate(entity, camera);
    world.AddComponentImmediate(entity, Components::SceneEntityTag{"lens"});
    Editor::UndoRedoService undo;
    Editor::EditorHostServices host;
    host.IsPlayingOrPaused = [] { return true; };
    host.GetGameViewCamera = [&](Editor::GameCameraFrame& frame) {
        frame = {world.GetEntityHandleRun(), entity, world.GetLifecycleResetGeneration(), 110, 1, 62, false};
        return true;
    };
    host.Undo = &undo;
    auto& service = CreatorSessionService::Get();
    service.Session().BeginSession(30);
    auto& live = service.Live();
    live.Attach(host);
    CreatorSessionEditorPlugin plugin;
    using Phase = Editor::EditorPlayModePhase;
    plugin.OnPlayModeStateChanged(Phase::EnteringPlay);
    plugin.OnPlayModeStateChanged(Phase::Play);
    live.Update();
    const auto binding = live.Binding();
    EXPECT_TRUE(live.Sample(live.kLens, binding, "first", 68, true));
    EXPECT_TRUE(live.Sample(live.kLens, binding, "second", 71, true));
    plugin.OnPlayModeStateChanged(Phase::ExitingPlay);
    auto history = undo.DetachHistory();
    auto commands = history.Graph.TakeActiveCommands();
    world.GetComponentForWrite<Components::Camera>(entity)->FovY = 62;
    plugin.OnPlayModeStateChanged(Phase::ChangeReview);
    if (commands.size() == 2)
        undo.Execute(std::move(commands.back()));
    plugin.OnPlayModeStateChanged(Phase::Edit);
    const auto expect = [&](float angle) {
        live.SynchronizeHistory();
        EXPECT_FLOAT_EQ(world.GetComponent<Components::Camera>(entity)->FovY, angle);
        EXPECT_EQ(service.Session().GetEntityComponent(entity.ToString(), "Camera")["FovY"], angle);
    };
    EXPECT_EQ(commands.size(), 2u);
    expect(71);
    undo.Undo();
    expect(62);
    undo.Redo();
    expect(71);
    live.Attach({});
}

TEST(CreatorSessionTests, ScriptControlsOnlyExposeListedFloatsOnTheCurrentProjectAndUndoThroughTheGameField)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorScriptTuning"));
    const auto settings = temp.Path() / "ProjectSettings";
    std::filesystem::create_directories(settings);
    std::ofstream(settings / "LiveTuning.json") << R"({
        "schemaVersion": 1,
        "controls": [
            {"component":"Skiff","field":"Speed","min":1,"max":8,"step":0.5,"label":"Speed","unit":"m/s"},
            {"component":"Skiff","field":"Lives","min":1,"max":5,"step":1,"label":"Lives"},
            {"component":"Camera","field":"FovY","min":1,"max":179,"step":1,"label":"Override"}
        ]
    })";
    struct Stats
    {
        float Speed = 3;
        float Timer = 15;
        int Lives = 2;
    };
    const auto type = ECS::ComponentRegistry::RegisterBlobComponent("Skiff", sizeof(Stats));
    ASSERT_NE(type, 0u);
    struct Cleanup
    {
        ECS::ComponentTypeId Type;
        ~Cleanup()
        {
            ECS::ComponentFieldRegistry::UnregisterForTests(Type);
            ECS::ComponentRegistry::UnregisterComponentForTests(Type);
        }
    } cleanup{type};
    const ECS::FieldInfo fields[] = {
        {"Speed", 0, sizeof(float), ECS::FieldTypeId::Float},
        {"Timer", 4, sizeof(float), ECS::FieldTypeId::Float},
        {"Lives", 8, sizeof(int), ECS::FieldTypeId::Int32}
    };
    ECS::ComponentFieldRegistry::RegisterOwned(type, fields, "Skiff");
    ECS::World world;
    const auto entity = world.CreateHandle(Components::Camera{}, Components::SceneEntityTag{"boat"});
    Stats stats;
    Editor::UndoRedoService undo;
    Editor::EditorHostServices host;
    host.IsPlayingOrPaused = [] { return true; };
    host.GetGameViewCamera = [&](Editor::GameCameraFrame& frame) {
        frame = {world.GetEntityHandleRun(), entity, world.GetLifecycleResetGeneration(), 40, 4, 60, false};
        return true;
    };
    host.SelectedEntityIds = [&] { return std::vector<uint64_t>{entity.Bits()}; };
    host.Undo = &undo;
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    auto& live = service.Live();
    live.Attach(host);
    const auto controls = [&] {
        nlohmann::json result;
        EXPECT_TRUE(service.HandleCommand("creator_list_tuning_keys",
            {{"targetEntityId", entity.ToString()}, {"category", "gameplay"}}, result));
        return result;
    };
    // A project selected before the browser finishes compiling gains script
    // fields on the same entity after it has already entered Play.
    live.Update();
    EXPECT_FALSE(live.ValueFor("script.Skiff.Speed").has_value());
    ASSERT_TRUE(world.SetComponentBytesImmediate(entity, type, &stats, sizeof(stats)));
    live.Update();
    EXPECT_EQ(live.ValueFor("script.Skiff.Speed"), 3.0f);
    auto listed = controls();
    ASSERT_EQ(listed.at("keys").size(), 1u) << listed;
    const auto& key = listed.at("keys").front();
    EXPECT_EQ(key.at("keyId"), "script.Skiff.Speed");
    const auto token = key.at("bindingId").get<std::string>();
    ASSERT_TRUE(live.Sample("script.Skiff.Speed", token, "sail", 10, true));
    std::size_t written = 0;
    ASSERT_TRUE(world.ReadComponentBytes(entity, type, &stats, sizeof(stats), written));
    EXPECT_FLOAT_EQ(stats.Speed, 8);
    stats.Timer = 22;
    ASSERT_TRUE(world.SetComponentBytesImmediate(entity, type, &stats, sizeof(stats)));
    undo.Undo();
    live.Update();
    ASSERT_TRUE(world.ReadComponentBytes(entity, type, &stats, sizeof(stats), written));
    EXPECT_FLOAT_EQ(stats.Speed, 3);
    EXPECT_FLOAT_EQ(stats.Timer, 22);
    EXPECT_EQ(stats.Lives, 2);
    service.BindProjectRoot(temp.Path() / "Other");
    EXPECT_TRUE(controls()["keys"].empty());
    EXPECT_FALSE(live.Sample("script.Skiff.Speed", token, "stale", 5, true));
    std::ofstream(settings / "LiveTuning.json") << R"({
        "schemaVersion": 1,
        "controls": [
            {"component":"Skiff","field":"Speed","min":1,"max":8,"step":0.5,"label":"Speed"},
            {"component":"Skiff","field":"Speed","min":1,"max":9,"step":0.5,"label":"Duplicate"}
        ]
    })";
    service.BindProjectRoot(temp.Path());
    const auto rejected = controls();
    EXPECT_TRUE(rejected.at("keys").empty());
    EXPECT_TRUE(rejected.contains("projectControlsError"));
}

TEST(CreatorSessionTests, TuneSelectedGameplayAndPresentationFieldsWithoutChangingTheRestOfTheSimulation)
{
    ECS::World world;
    const auto camera = world.CreateHandle(Components::Camera{}, Components::SceneEntityTag{"lens"});
    const auto bird = world.CreateHandle(Components::FlockAgent{}, Components::SceneEntityTag{"bird"});
    const auto weather = world.CreateHandle(Components::RainSettingsEffect{}, Components::SceneEntityTag{"rain"});
    const auto sun = world.CreateHandle(Components::Light{}, Components::SceneEntityTag{"sun"});
    const auto screen = world.CreateHandle(Components::VideoTextureComponent{}, Components::AudioEmitter{},
                                           Components::SceneEntityTag{"screen"});
    const auto sky = world.CreateHandle(Components::SkyEnvironment{}, Components::SceneEntityTag{"sky"});
    Editor::UndoRedoService undo;
    Editor::EditorHostServices host;
    host.IsPlayingOrPaused = [] { return true; };
    host.GetGameViewCamera = [&](Editor::GameCameraFrame& frame) {
        frame = {world.GetEntityHandleRun(), camera, world.GetLifecycleResetGeneration(), 40, 4, 60, false};
        return true;
    };
    host.Undo = &undo;
    CreatorSessionService service;
    auto& live = service.Live();
    live.Attach(host);
    const auto list = [&](ECS::EntityHandle entity) {
        nlohmann::json result;
        EXPECT_TRUE(service.HandleCommand("creator_list_tuning_keys", {{"targetEntityId", entity.ToString()}}, result));
        return result;
    };
    auto listed = list(bird);
    ASSERT_EQ(listed["keys"].size(), 1u) << listed;
    auto key = listed["keys"].front();
    EXPECT_EQ(key["componentName"], "FlockAgent");
    const auto id = key.at("keyId").get<std::string>();
    const auto token = key.at("bindingId").get<std::string>();
    for (int i = 0; i < 1200; ++i)
        ASSERT_TRUE(live.Sample(id, token, "flock", 4, false));
    EXPECT_FLOAT_EQ(world.GetComponent<Components::FlockAgent>(bird)->MaxSpeed, 8);
    live.Update();
    EXPECT_FLOAT_EQ(world.GetComponent<Components::FlockAgent>(bird)->MaxSpeed, 4);
    world.GetComponentForWrite<Components::FlockAgent>(bird)->Velocity.x = 2;
    ASSERT_TRUE(live.Sample(id, token, "flock", 5, true));
    EXPECT_EQ(undo.GetUndoCount(), 1u);
    EXPECT_FLOAT_EQ(world.GetComponent<Components::FlockAgent>(bird)->MaxSpeed, 5);
    undo.Undo();
    live.Update();
    EXPECT_FLOAT_EQ(world.GetComponent<Components::FlockAgent>(bird)->MaxSpeed, 8);
    EXPECT_FLOAT_EQ(world.GetComponent<Components::FlockAgent>(bird)->Velocity.x, 2);
    EXPECT_EQ(service.Session().UndoDepth(), 0u);
    undo.Redo();
    live.Update();
    EXPECT_FLOAT_EQ(world.GetComponent<Components::FlockAgent>(bird)->MaxSpeed, 5);
    ASSERT_TRUE(live.Sample(id, live.BindingFor(id), "faster", 6, true, false, "Rosa"));
    EXPECT_NE(std::string(undo.GetUndoNameAt(1)).find("Rosa"), std::string::npos);
    EXPECT_EQ(list(screen)["keys"].size(), 3u);
    EXPECT_FALSE(live.Sample(id, token, "stale", 8, true));
    EXPECT_GE(list(sky)["keys"].size(), 1u);
    EXPECT_GE(list(weather)["keys"].size(), 1u);
    listed = list(sun);
    ASSERT_EQ(listed["keys"].size(), 1u);
    key = listed.at("keys").front();
    nlohmann::json args{
        {"operationId", "brighten"}, {"keyId", key["keyId"]}, {"bindingId", key["bindingId"]},
        {"targetEntityId", sun.ToString()}, {"projectSessionEpoch", listed["projectSessionEpoch"]},
        {"expectedDocumentRevision", listed["expectedDocumentRevision"]}, {"componentName", "Light"},
        {"typedPatch", {{"Intensity", 3.5}}}
    };
    nlohmann::json result;
    ASSERT_TRUE(service.HandleCommand("creator_apply_edit_command", args, result));
    EXPECT_FALSE(Editor::IsRefusal(result)) << result;
    EXPECT_FLOAT_EQ(world.GetComponent<Components::Light>(sun)->Intensity, 3.5f);
    args["operationId"] = "stale-brighten";
    args["expectedDocumentRevision"] = service.Session().Pointers().DocumentRevision;
    world.GetComponentForWrite<Components::Light>(sun)->Intensity = 9;
    ASSERT_TRUE(service.HandleCommand("creator_apply_edit_command", args, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    EXPECT_FLOAT_EQ(world.GetComponent<Components::Light>(sun)->Intensity, 9);
}

TEST(CreatorSessionTests, RepeatedLensSamplesAcrossUpdatesOnlyPreviewActualChanges)
{
    ECS::World world;
    Components::Camera camera{};
    camera.FovY = 60;
    const auto entity = world.CreateHandle(camera, Components::SceneEntityTag{"lens"});
    Editor::UndoRedoService undo;
    Editor::EditorChangeNotifications notifications;
    std::vector<Editor::EditChangeKind> changes;
    const auto listener = notifications.SubscribeComponentChanged(
        [&changes](const auto& event) { changes.push_back(event.kind); });
    Editor::EditorHostServices host;
    host.IsPlayingOrPaused = [] { return true; };
    host.GetGameViewCamera = [&world, entity](Editor::GameCameraFrame& frame) {
        frame = {world.GetEntityHandleRun(), entity, world.GetLifecycleResetGeneration(), 40, 4, 60, false};
        return true;
    };
    host.Undo = &undo;
    host.ChangeNotifications = &notifications;
    CreatorSessionService service;
    auto& live = service.Live();
    live.Attach(host);
    live.Update();
    const std::string binding = live.Binding();
    ASSERT_FALSE(binding.empty());

    for (double sample : {60.0, 74.9, 75.0, 75.1})
    {
        ASSERT_TRUE(live.Sample(live.kLens, binding, "drag", sample, false));
        live.Update();
    }
    ASSERT_TRUE(live.Sample(live.kLens, binding, "drag", 75.0, true));
    notifications.Unsubscribe(listener);
    using Kind = Editor::EditChangeKind;
    EXPECT_EQ(changes, (std::vector{Kind::Preview, Kind::Commit}));
    EXPECT_FLOAT_EQ(world.GetComponent<Components::Camera>(entity)->FovY, 75);
    EXPECT_EQ(undo.GetUndoCount(), 1u);
    EXPECT_EQ(service.Session().Pointers().DocumentRevision, 1u);
    undo.Undo();
    EXPECT_FLOAT_EQ(world.GetComponent<Components::Camera>(entity)->FovY, 60);
}

TEST(CreatorSessionTests, OnlyTheFirstMatchingDeclarationAfterCommitSuppliesTheLatency)
{
    using Clock = std::chrono::steady_clock;
    ECS::World world;
    Components::Camera camera{};
    camera.FovY = 60;
    const auto entity = world.CreateHandle(camera, Components::SceneEntityTag{"lens"});
    Editor::UndoRedoService undo;
    Editor::GameCameraFrame frame{world.GetEntityHandleRun(), entity, world.GetLifecycleResetGeneration(),
                                  40, 4, 60, false, Clock::now() - std::chrono::seconds(1)};
    Editor::EditorHostServices host;
    host.IsPlayingOrPaused = [] { return true; };
    host.GetGameViewCamera = [&](auto& out) { out = frame; return true; };
    host.Undo = &undo;
    CreatorSessionService service;
    auto& live = service.Live();
    live.Attach(host);
    live.Update();
    ASSERT_TRUE(live.Sample(live.kLens, live.Binding(), "drag", 75, true));

    frame.FrameIndex = 41;
    frame.VerticalDegrees = 75;
    live.Update();
    EXPECT_FALSE(service.Session().IsRuntimeInSync()) << "the angle was sampled before the commit";
    frame.FrameIndex = 42;
    frame.DeclarationStart = Clock::now();
    frame.VerticalDegrees = 60;
    live.Update();
    EXPECT_EQ(live.Observation().at("commitToDeclarationStartMs"), nullptr);

    frame.FrameIndex = 43;
    frame.VerticalDegrees = 75;
    frame.DeclarationStart = Clock::now();
    nlohmann::json status;
    ASSERT_TRUE(service.HandleCommand("creator_session_status", {}, status));
    const auto& confirmed = status.at("gameView");
    EXPECT_TRUE(service.Session().IsRuntimeInSync());
    EXPECT_EQ(confirmed.at("gestureId"), "drag");
    EXPECT_EQ(confirmed.at("confirmedAfterFrames"), 3u);
    const auto latency = confirmed.at("commitToDeclarationStartMs").get<double>();
    EXPECT_GE(latency, confirmed.at("commitMs").get<double>());
    EXPECT_FALSE(confirmed.at("presentationConfirmed").get<bool>());

    ++frame.FrameIndex;
    frame.DeclarationStart += std::chrono::seconds(1);
    live.Update();
    EXPECT_EQ(live.Observation().at("commitToDeclarationStartMs"), latency);
    EXPECT_EQ(live.Observation().at("confirmedFrameIndex"), 43u);
    ASSERT_TRUE(live.Sample(live.kLens, live.Binding(), "next", 80, false));
    live.Update();
    const auto preview = live.Observation();
    EXPECT_EQ(preview.at("gestureId"), "next");
    EXPECT_TRUE(preview.at("previewActive").get<bool>());
    EXPECT_EQ(preview.at("operationId"), "");
    EXPECT_EQ(preview.at("effectiveValue"), 80);
    EXPECT_FALSE(preview.at("declarationConfirmed").get<bool>());
    EXPECT_EQ(preview.at("confirmedFrameIndex"), 0u);
    EXPECT_EQ(preview.at("commitMs"), nullptr);
    EXPECT_EQ(preview.at("commitToDeclarationStartMs"), nullptr);
    EXPECT_EQ(preview.at("confirmedAfterFrames"), nullptr);
    live.Cancel("next");
    EXPECT_FALSE(live.Observation().at("previewActive").get<bool>());
    EXPECT_EQ(live.Observation().at("gestureId"), "drag");
    EXPECT_EQ(live.Observation().at("commitToDeclarationStartMs"), latency);
    ++frame.ViewId;
    live.Update();
    EXPECT_EQ(live.Observation().at("commitToDeclarationStartMs"), nullptr);
    EXPECT_EQ(live.Observation().at("gestureId"), "");
}

TEST(CreatorSessionTests, RepeatedPreviewStillRejectsAnExternalWrite)
{
    ECS::World world;
    const auto bird = world.CreateHandle(Components::FlockAgent{}, Components::SceneEntityTag{"bird"});
    const auto speed = Editor::GameFieldEdit::Bind(world, bird, "FlockAgent", "MaxSpeed");
    ASSERT_TRUE(speed);
    Editor::UndoRedoService undo;
    Editor::GameFieldEdit edit;
    ASSERT_TRUE(edit.Begin(*speed, "Change speed", "drag", undo, nullptr, {}));
    ASSERT_TRUE(edit.Preview(4.0f));
    bool accepted = true;
    {
        Memory::AllocationCountScope allocations(Memory::CountWindow::ThisThread);
        for (int i = 0; i < 100; ++i)
            accepted &= edit.Preview(4.0f);
        EXPECT_EQ(allocations.Count(), 0u);
    }
    EXPECT_TRUE(accepted);
    world.GetComponentForWrite<Components::FlockAgent>(bird)->MaxSpeed = 9;
    EXPECT_FALSE(edit.Preview(4.0f));
    EXPECT_FALSE(edit.Commit());
    edit.Cancel();
    EXPECT_FLOAT_EQ(world.GetComponent<Components::FlockAgent>(bird)->MaxSpeed, 9);
    EXPECT_EQ(undo.GetUndoCount(), 0u);
}

TEST(CreatorSessionTests, PreviewRechecksTheValueAfterNotifyingObservers)
{
    ECS::World world;
    const auto bird = world.CreateHandle(Components::FlockAgent{}, Components::SceneEntityTag{"bird"});
    const auto speed = Editor::GameFieldEdit::Bind(world, bird, "FlockAgent", "MaxSpeed");
    ASSERT_TRUE(speed);
    Editor::UndoRedoService undo;
    Editor::EditorChangeNotifications notifications;
    const auto listener = notifications.SubscribeComponentChanged([&](const auto& event) {
        if (event.kind == Editor::EditChangeKind::Preview)
            world.GetComponentForWrite<Components::FlockAgent>(bird)->MaxSpeed = 9;
    });
    Editor::GameFieldEdit edit;
    ASSERT_TRUE(edit.Begin(*speed, "Change speed", "drag", undo, &notifications, {}));
    EXPECT_FALSE(edit.Preview(4.0f));
    notifications.Unsubscribe(listener);
    edit.Cancel();
    EXPECT_FLOAT_EQ(world.GetComponent<Components::FlockAgent>(bird)->MaxSpeed, 9);
    EXPECT_EQ(undo.GetUndoCount(), 0u);
}

TEST(CreatorSessionTests, PreviewCommitReplayAndFrameConfirmationUseTheDeclaredGameEntity)
{
    ECS::World world;
    const auto entity = world.CreateEntity();
    Components::Camera camera{};
    camera.FovY = 67.25f;
    world.AddComponentImmediate(entity, camera);
    world.AddComponentImmediate(entity, Components::SceneEntityTag{"scene-main"});
    Editor::UndoRedoService undo;
    Editor::GameCameraFrame frame{world.GetEntityHandleRun(), entity, world.GetLifecycleResetGeneration(),
                                  120, 3, camera.FovY, false};
    Editor::EditorHostServices host;
    host.IsPlayingOrPaused = [] { return true; };
    host.GetGameViewCamera = [&](auto& out) { out = frame; return true; };
    host.Undo = &undo;
    CreatorSessionService service;
    auto& live = service.Live();
    live.Attach(host);

    nlohmann::json result;
    ASSERT_TRUE(service.HandleCommand("creator_list_tuning_keys", {{"category", "camera"}}, result));
    ASSERT_EQ(result["keys"].size(), 1u) << result;
    const auto key = LiveTuningController::kLens;
    const std::string binding = live.Binding();
    const auto degrees = [&] { return world.GetComponent<Components::Camera>(entity)->FovY; };
    ASSERT_FALSE(binding.empty());
    EXPECT_FLOAT_EQ(result["keys"][0]["defaultValue"].get<float>(), 67.25f);
    for (int i = 0; i < 1200; ++i)
        ASSERT_TRUE(live.Sample(key, binding, "drag", 65 + i % 10, false));
    EXPECT_FLOAT_EQ(degrees(), 67.25f);
    live.Update();
    EXPECT_FLOAT_EQ(degrees(), 74.0f);
    EXPECT_EQ(service.Session().Pointers().DocumentRevision, 0u);
    live.Cancel("drag");
    EXPECT_FLOAT_EQ(degrees(), 67.25f);
    EXPECT_EQ(undo.GetUndoCount(), 0u);

    const nlohmann::json request{
        {"operationId", "widen"}, {"keyId", key}, {"bindingId", binding}, {"projectSessionEpoch", 1},
        {"targetEntityId", entity.ToString()}, {"componentName", "Camera"}, {"typedPatch", {{"fovY", 74.9}}},
        {"expectedDocumentRevision", 0}
    };
    ASSERT_TRUE(service.HandleCommand("creator_apply_edit_command", request, result));
    ASSERT_FALSE(Editor::IsRefusal(result)) << result;
    EXPECT_TRUE(result["adjusted"].get<bool>());
    EXPECT_FLOAT_EQ(degrees(), 75.0f);
    const auto receipt = result;
    ASSERT_TRUE(result["observation"]["commitMs"].is_number()) << result;
    EXPECT_GE(result["observation"]["commitMs"].get<double>(), 0);
    EXPECT_EQ(result["observation"].at("commitToDeclarationStartMs"), nullptr);
    EXPECT_EQ(result["observation"].at("confirmedAfterFrames"), nullptr);
    EXPECT_TRUE(service.HandleCommand("creator_apply_edit_command", request, result));
    EXPECT_EQ(result, receipt);
    EXPECT_EQ(undo.GetUndoCount(), 1u);
    EXPECT_EQ(service.Session().Pointers().DocumentRevision, 1u);
    auto stale = request;
    stale["operationId"] = "stale";
    stale["typedPatch"] = {{"FovY", 56}};
    ASSERT_TRUE(service.HandleCommand("creator_apply_edit_command", stale, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    frame.VerticalDegrees = 75;
    live.Update();
    EXPECT_FALSE(service.Session().IsRuntimeInSync());
    ++frame.FrameIndex;
    frame.WaitingForExtraction = true;
    live.Update();
    EXPECT_FALSE(service.Session().IsRuntimeInSync());
    EXPECT_EQ(live.Observation().at("commitToDeclarationStartMs"), nullptr);
    ++frame.FrameIndex;
    frame.WaitingForExtraction = false;
    live.Update();
    EXPECT_TRUE(service.Session().IsRuntimeInSync());
    EXPECT_FALSE(live.Observation()["presentationConfirmed"].get<bool>());
    EXPECT_EQ(live.Observation().at("confirmedAfterFrames"), 2u);
    // Hosts without a timestamp can still confirm the frame, never its latency.
    EXPECT_EQ(live.Observation().at("commitToDeclarationStartMs"), nullptr);

    auto unchanged = request;
    unchanged["operationId"] = "already-wide";
    unchanged["expectedDocumentRevision"] = service.Session().Pointers().DocumentRevision;
    ASSERT_TRUE(service.HandleCommand("creator_apply_edit_command", unchanged, result));
    ASSERT_EQ(result.at("outcome"), "unchanged");
    EXPECT_EQ(result.at("observation"), nullptr);
    EXPECT_EQ(live.Observation().at("operationId"), "widen");

    world.GetComponentForWrite<Components::Camera>(entity)->FarZ = 1234;
    undo.Undo();
    live.Update();
    EXPECT_FLOAT_EQ(degrees(), 67.25f);
    EXPECT_EQ(service.Session().UndoDepth(), 0u);
    EXPECT_EQ(live.Observation().at("commitMs"), nullptr);
    EXPECT_EQ(live.Observation().at("confirmedAfterFrames"), nullptr);
    EXPECT_FLOAT_EQ(world.GetComponent<Components::Camera>(entity)->FarZ, 1234);
    undo.Redo();
    live.Update();
    EXPECT_FLOAT_EQ(degrees(), 75);
    EXPECT_EQ(service.Session().UndoDepth(), 1u);

    ASSERT_TRUE(live.Sample(key, binding, "reset", 67.25, true, true));
    EXPECT_FLOAT_EQ(degrees(), 67.25f);
    ASSERT_TRUE(live.Sample(key, binding, "overridden", 71, false));
    live.Update();
    world.GetComponentForWrite<Components::Camera>(entity)->FovY = 52;
    live.Update();
    EXPECT_FLOAT_EQ(degrees(), 52);
    EXPECT_FALSE(live.Sample(key, binding, "overridden", 78, true));
    EXPECT_NE(binding, live.Binding());
    EXPECT_EQ(live.Observation().at("gestureId"), "");
    EXPECT_EQ(live.Observation().at("baseFrameIndex"), 0u);
    EXPECT_EQ(live.Observation().at("commitMs"), nullptr);
    world.GetComponentForWrite<Components::Camera>(entity)->Perspective = false;
    live.Update();
    EXPECT_EQ(service.Tuning().FindKey(key), nullptr);
}

TEST(CreatorSessionTests, UnboundCameraAndSelfReportedEvidenceAreRefused)
{
    CreatorSessionService service;
    nlohmann::json result;
    ASSERT_TRUE(service.HandleCommand("creator_apply_edit_command", {
        {"operationId", "missing-lens"}, {"targetEntityId", "42:1"}, {"componentName", "Camera"},
        {"typedPatch", {{"FovY", 75.0}}}, {"projectSessionEpoch", 1}, {"expectedDocumentRevision", 0}
    }, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    EXPECT_EQ(service.Session().Pointers().DocumentRevision, 0u);
    EXPECT_EQ(service.Session().UndoDepth(), 0u);
    ASSERT_TRUE(service.HandleCommand("creator_ack_runtime_revision", {{"appliedRevision", 0}}, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
}

TEST(CreatorSessionTests, DragSamplesCommitOnceAndFailedWritesLeaveNoHistory)
{
    auto& service = CreatorSessionService::Get();
    service.Session().BeginSession(21);
    TuningKeyDescriptor knob;
    knob.KeyId = "test.brightness";
    knob.TargetEntityId = "42:1";
    knob.ComponentName = "Light";
    knob.PropertyPath = "intensity";
    std::string error;
    ASSERT_TRUE(service.Tuning().RegisterKey(knob, error));
    EditCommand command;
    EXPECT_FALSE(service.Tuning().BuildSliderEditCommand(knob.KeyId, std::numeric_limits<double>::infinity(),
                                                        "invalid", "drag", 21, 0, command, error));
    int writes = 0;
    bool accept = false;
    Editor::EditorSceneCommands::Get().SetApplyComponentPatchHandler(
        [&](std::string_view, std::string_view, const std::string&, std::string& reason) {
            ++writes;
            if (!accept)
                reason = "The entity no longer exists.";
            return accept;
        });
    LiveTuningPanel panel;
    EXPECT_FALSE(panel.TriggerSliderDrag(knob.KeyId, {0.5}));
    EXPECT_EQ(service.Session().UndoDepth(), 0u);
    EXPECT_EQ(service.Session().Pointers().DocumentRevision, 0u);
    accept = true;
    writes = 0;
    std::vector<double> samples(1200, 0.6);
    samples.back() = 0.75;
    EXPECT_TRUE(panel.TriggerSliderDrag(knob.KeyId, samples));
    EXPECT_EQ(writes, 1);
    EXPECT_EQ(service.Session().Pointers().DocumentRevision, 1u);
    EXPECT_EQ(service.Session().GetEntityComponent("42:1", "Light")["intensity"], 0.75);
    Editor::EditorSceneCommands::Get().SetApplyComponentPatchHandler({});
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

    // Exercise the session commands independently of a live world.
    nlohmann::json res;
    ASSERT_TRUE(service.HandleCommand("creator_session_status", nlohmann::json::object(), res));
    EXPECT_EQ(res["epoch"].get<uint64_t>(), 10u);

    ASSERT_TRUE(service.HandleCommand("creator_list_tuning_keys", {{"category", "movement"}}, res));
    ASSERT_EQ(res["keys"].size(), 1u);

    ASSERT_TRUE(service.HandleCommand("creator_apply_edit_command", {
        {"operationId", "svc-edit-1"}, {"applyPolicy", "defer_until_next_play"},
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
    EXPECT_TRUE(Editor::IsRefusal(res));
    ASSERT_TRUE(service.Session().AckRuntimeRevision(10, 1, "art-v1"));

    ASSERT_TRUE(service.HandleCommand("creator_create_checkpoint", {
        {"label", "playtest-cp"},
        {"artifactDigest", "art-v1"},
        {"verified", false},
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
    EXPECT_TRUE(Editor::IsRefusal(res));
    EXPECT_EQ(service.Session().Pointers().DocumentRevision, 1u);
    ASSERT_TRUE(service.HandleCommand("creator_inspect_asset_slots", {{"targetEntityId", "missing"}}, res));
    EXPECT_TRUE(Editor::IsRefusal(res));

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

    // Entering Play alone cannot prove that a new revision reached the game.
    EXPECT_FALSE(service.Session().IsRuntimeInSync());
    CreatorSessionEditorPlugin plugin;
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::Play);
    EXPECT_FALSE(service.Session().IsRuntimeInSync());

    // LiveTuningPanel coalesces a slider drag into 1 undo step and pins state-bound feedback.
    std::string err;
    TuningKeyDescriptor knob;
    knob.KeyId = "motor.speed";
    knob.Label = "Move speed";
    knob.Category = "movement";
    knob.TargetEntityId = "42:1";
    knob.ComponentName = "Motor";
    knob.PropertyPath = "speed";
    knob.MinValue = 40.0;
    knob.MaxValue = 110.0;
    knob.Step = 1.0;
    knob.DefaultValue = 60.0;
    knob.Unit = "m/s";
    ASSERT_TRUE(service.Tuning().RegisterKey(knob, err)) << err;

    const size_t undoBefore = service.Session().UndoDepth();
    const size_t fbBefore = service.Feedback().All().size();
    LiveTuningPanel panel;
    ASSERT_TRUE(panel.TriggerSliderDrag("motor.speed", {62.0, 68.0, 75.0}));
    EXPECT_EQ(service.Session().UndoDepth(), undoBefore + 1u);
    EXPECT_DOUBLE_EQ(service.Session().GetEntityComponent("42:1", "Motor")["speed"].get<double>(), 75.0);
    EXPECT_EQ(lastComponent, "Motor");

    ASSERT_TRUE(panel.SubmitFeedbackNote("Feels responsive at high speed", "feel"));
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

TEST(CreatorSessionTests, UnwritableJournalDoesNotClaimThatAProjectDecisionOrCheckpointWasSaved)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorBrokenJournal"));
    CreatorSession session;
    session.AttachJournalPath(temp.Path());
    session.BeginSession(1);
    IntentRecord intent;
    intent.IntentId = "goal-1";
    intent.Summary = "Keep the lighthouse visible.";
    EXPECT_FALSE(session.PinIntent(intent));
    EXPECT_TRUE(session.Intents().empty());
    EXPECT_TRUE(session.CreateCheckpoint("before", "artifact", false).CheckpointId.empty());
    EXPECT_TRUE(session.Checkpoints().empty());
    EXPECT_TRUE(session.Pointers().ActiveCheckpointId.empty());
}

TEST(CreatorSessionTests, ProjectStoresRejectLinksAndWrongTypesWithoutFollowingOrErasingThem)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorStorePaths"));
    const auto dir = temp.Path() / ".lucia/creator-session";
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "feedback.json") << R"({"entries":[{"note":73}]})";
    std::ofstream(dir / "receipts.json") << R"({"receipts":false})";
    std::ofstream(dir / "asset_jobs.json") << R"({"jobs":[]})";
    CreatorSessionService service;
    ASSERT_NO_THROW(service.BindProjectRoot(temp.Path()));
    nlohmann::json result;
    ASSERT_TRUE(service.HandleCommand("creator_session_status", {}, result));
    EXPECT_EQ(result.at("unreadableStores").size(), 3u);
    EXPECT_TRUE(result.at("journalSynced").get<bool>());
    const auto other = temp.Path() / "note.txt";
    std::ofstream(other) << "original";
    std::error_code error;
    std::filesystem::create_symlink(other, dir / "session.jsonl", error);
    if (!error)
    {
        CreatorSessionService redirected;
        redirected.BindProjectRoot(temp.Path());
        ASSERT_TRUE(redirected.HandleCommand("creator_create_checkpoint", {{"label", "draft"}}, result));
        EXPECT_TRUE(Editor::IsRefusal(result));
        ASSERT_TRUE(redirected.HandleCommand("creator_session_status", {}, result));
        EXPECT_FALSE(result.at("journalSynced").get<bool>());
        EXPECT_EQ(std::filesystem::file_size(other), 8u);
    }
}

TEST(CreatorSessionTests, BrokenCreatorFilesStayIntactAndInvalidCommandsDoNotChangeProjectHistory)
{
    using nlohmann::json;
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorDamagedStores"));
    const auto dir = temp.Path() / ".lucia/creator-session";
    std::filesystem::create_directories(dir);
    for (const auto* name : {"feedback.json", "asset_jobs.json", "receipts.json"})
        std::ofstream(dir / name) << "{broken";
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    json result;
    ASSERT_TRUE(service.HandleCommand("creator_submit_playtest_feedback", {{"note", "Preserve my notes."}}, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    service.SaveProjectStores();
    for (const auto* name : {"feedback.json", "asset_jobs.json", "receipts.json"})
    {
        std::string text;
        std::ifstream(dir / name) >> text;
        EXPECT_EQ(text, "{broken");
    }
    ASSERT_TRUE(service.HandleCommand("creator_session_status", {}, result));
    EXPECT_EQ(result.at("unreadableStores").size(), 3u);
    for (const auto* method : {"creator_create_checkpoint", "creator_submit_playtest_feedback"})
    {
        EXPECT_NO_THROW(EXPECT_TRUE(service.HandleCommand(method, {{"note", 2}, {"label", false}, {"summary", 1}}, result)));
        EXPECT_TRUE(Editor::IsRefusal(result));
    }
    EXPECT_TRUE(service.Session().Checkpoints().empty());
    EXPECT_TRUE(service.Feedback().All().empty());
}

TEST(CreatorSessionTests, LeavingTheProjectClearsProjectHistoryWithoutWritingInTheNextFolder)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorSwitch"));
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    const auto epoch = service.Session().Epoch();
    nlohmann::json result;
    ASSERT_TRUE(service.HandleCommand("creator_pin_intent", {{"summary", "Keep the pier clear."}}, result));
    ASSERT_EQ(service.Session().Intents().size(), 1u);
    service.BindProjectRoot({});
    EXPECT_TRUE(service.BoundProjectRoot().empty());
    EXPECT_GT(service.Session().Epoch(), epoch);
    EXPECT_TRUE(service.Session().Intents().empty());
    ASSERT_TRUE(service.HandleCommand("creator_pin_intent", {{"summary", "Unbound."}}, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    service.BindProjectRoot(temp.Path());
    ASSERT_EQ(service.Session().Intents().size(), 1u);
    EXPECT_EQ(service.Session().Intents().front().Summary, "Keep the pier clear.");
}

TEST(CreatorSessionTests, LivePatchesDuringPlayCannotSkipTheReviewedTargetAndBoundField)
{
    CreatorSessionService service;
    service.Session().BeginPlay();
    Editor::EditorHostServices host;
    host.IsPlayingOrPaused = [] { return true; };
    service.Live().Attach(host);
    size_t writes = 0;
    Editor::EditorSceneCommands::Get().SetApplyComponentPatchHandler(
        [&](auto, auto, const auto&, auto&) { ++writes; return true; });
    nlohmann::json result;
    EXPECT_TRUE(service.HandleCommand("creator_apply_edit_command", {
        {"operationId", "unbound"}, {"targetEntityId", "2:1"}, {"componentName", "BoatHandling"},
        {"typedPatch", {{"CruiseSpeed", 150.0}}}, {"applyPolicy", "immediate_live"}
    }, result));
    Editor::EditorSceneCommands::Get().SetApplyComponentPatchHandler({});
    EXPECT_TRUE(Editor::IsRefusal(result));
    EXPECT_EQ(service.Session().Pointers().DocumentRevision, 0u);
    EXPECT_EQ(writes, 0u);
}

TEST(CreatorSessionTests, EngineChangesRequireCreatorReviewAndSurviveReopeningWithoutEditingTheGame)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorEngineChange"));
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    nlohmann::json result;
    for (const char* kind : {"editor_ui", "engine_feature"})
    {
        const nlohmann::json request{{"kind", kind}, {"summary", "Show frame time next to Play."},
                                     {"acceptanceCriteria", {"Stays in Play."}}};
        ASSERT_TRUE(service.HandleCommand("creator_pin_intent", request, result));
        ASSERT_FALSE(Editor::IsRefusal(result)) << result;
        EXPECT_EQ(result.at("decision"), "proposed");
        const auto id = result.at("intentId").get<std::string>();
        ASSERT_TRUE(service.HandleCommand("creator_pin_intent", request, result));
        EXPECT_EQ(result.at("intentId"), id);
        {
            Editor::DebugInputScope input;
            EXPECT_FALSE(service.ReviewIntent(id, true));
        }
        EXPECT_TRUE(service.ReviewIntent(id, true));
    }
    CreatorSessionService again;
    again.BindProjectRoot(temp.Path());
    ASSERT_TRUE(again.HandleCommand("creator_session_status", {}, result));
    ASSERT_EQ(result.at("intents").size(), 2u);
    EXPECT_EQ(result["intents"][0]["kind"], "editor_ui");
    EXPECT_EQ(result["intents"][1]["kind"], "engine_feature");
    for (const auto& intent : result.at("intents"))
        EXPECT_EQ(intent.at("decision"), "accepted");
    EXPECT_EQ(again.Session().Pointers().DocumentRevision, 0u);
}

TEST(CreatorSessionTests, EditorControlPreviewIsBoundReversibleAndSeparateFromGameHistory)
{
    using nlohmann::json;
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorControlPreview"));
    ECS::World world;
    Components::Camera camera{};
    camera.FovY = 60;
    const auto entity = world.CreateHandle(camera, Components::SceneEntityTag{"lens"});
    Editor::UndoRedoService undo;
    Editor::EditorHostServices host;
    host.IsPlayingOrPaused = [] { return true; };
    host.GetGameViewCamera = [&](Editor::GameCameraFrame& frame) {
        frame = {world.GetEntityHandleRun(), entity, world.GetLifecycleResetGeneration(), 40, 4, 60, false};
        return true;
    };
    host.Undo = &undo;
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    auto& live = service.Live();
    live.Attach(host);
    live.Update();
    const auto original = live.Controls().front();
    const auto generation = service.Tuning().Generation();
    json request{{"action", "preview"}, {"keyId", original.KeyId}, {"bindingId", live.Binding()},
                 {"projectSessionEpoch", service.Session().Epoch()}, {"label", "Shot width"}, {"step", 0.25}};
    json result;
    const auto customize = [&](const json& args) {
        EXPECT_TRUE(service.HandleCommand("creator_customize_editor", args, result));
        return !Editor::IsRefusal(result);
    };
    ASSERT_TRUE(customize(request)) << result;
    EXPECT_NE(service.Tuning().Generation(), generation);
    EXPECT_EQ(live.Controls().front().Label, "Shot width");
    EXPECT_DOUBLE_EQ(live.Controls().front().Step, 0.25);
    EXPECT_EQ(undo.GetUndoCount(), 0u);
    EXPECT_EQ(service.Session().Pointers().DocumentRevision, 0u);
    EXPECT_FALSE(customize(request)) << "the old binding is stale";
    request["bindingId"] = live.Binding();
    for (const json& invalid : json::array({json{{"label", "   "}}, json{{"step", -1}}, json{{"step", 101}},
            json{{"projectSessionEpoch", 999}}, json{{"source", "code"}}, json{{"action", "build"}}}))
    {
        auto bad = request;
        bad.update(invalid);
        EXPECT_FALSE(customize(bad)) << bad;
    }
    ASSERT_TRUE(live.Sample(live.kLens, live.Binding(), "drag", 65.26, false));
    request.erase("label");
    request.erase("step");
    request["action"] = "revert";
    EXPECT_FALSE(customize(request)) << "a drag must finish before the panel rebuilds";
    ASSERT_TRUE(live.Sample(live.kLens, live.Binding(), "drag", 65.26, true));
    EXPECT_FLOAT_EQ(world.GetComponent<Components::Camera>(entity)->FovY, 65.25f);
    ASSERT_TRUE(customize(request)) << result;
    EXPECT_EQ(live.Controls().front().Label, original.Label);
    EXPECT_EQ(live.Controls().front().Step, original.Step);
    EXPECT_EQ(undo.GetUndoCount(), 1u);
    undo.Undo();
    EXPECT_FLOAT_EQ(world.GetComponent<Components::Camera>(entity)->FovY, 60);
    live.Update();
    request["bindingId"] = live.Binding();
    request["action"] = "preview";
    request["label"] = "Different label";
    ASSERT_TRUE(customize(request));
    live.Invalidate();
    live.Update();
    EXPECT_EQ(live.Controls().front().Label, original.Label);
    EXPECT_FALSE(customize(request));
}

TEST(CreatorSessionTests, ProjectProposalsDoNotBecomeAcceptedByTheAssistantOrByReopening)
{
    using nlohmann::json;
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorDecisions"));
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    json result;
    json proposal{{"kind", "rule"}, {"summary", "Only one key can be carried."},
                  {"acceptanceCriteria", {"Collect twice.", "Only one key appears."}}};
    ASSERT_TRUE(service.HandleCommand("creator_pin_intent", proposal, result));
    ASSERT_FALSE(Editor::IsRefusal(result)) << result;
    const auto id = result.at("intentId");
    EXPECT_EQ(result.at("active"), false);
    EXPECT_EQ(result.at("decision"), "proposed");
    ASSERT_TRUE(service.HandleCommand("creator_pin_intent", proposal, result));
    EXPECT_EQ(result.at("intentId"), id);
    proposal["intentId"] = id;
    proposal["decision"] = "accepted";
    proposal["active"] = true;
    ASSERT_TRUE(service.HandleCommand("creator_pin_intent", proposal, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    CreatorSessionService again;
    again.BindProjectRoot(temp.Path());
    ASSERT_TRUE(again.HandleCommand("creator_session_status", {}, result));
    ASSERT_EQ(result.at("intentCount"), 1);
    const auto& item = result.at("intents").at(0);
    EXPECT_EQ(item.at("decision"), "proposed");
    EXPECT_EQ(item.at("kind"), "rule");
    EXPECT_EQ(item.at("acceptanceCriteria"), proposal.at("acceptanceCriteria"));
}

TEST(CreatorSessionTests, NotesRecoverTheEncounterAndFirstFailedCheckInsteadOfTrustingAnInventedSnapshot)
{
    using nlohmann::json;
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorFeedback"));
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    json failed{{"passed", false}, {"planId", "ReachPier"}, {"planSha256", std::string(64, 'c')},
                {"documentRevision", 12}, {"failedStep", {{"action", "expect_entity"}, {"name", "Pier"}}},
                {"observed", 0}, {"events", json::array({{{"update", 15}}})}};
    CreatorPlaytests::Record(temp.Path(), failed);
    json result;
    json note{{"note", "There is no way across."}, {"severity", "bug"}, {"tags", {"travel"}},
              {"reportId", failed.at("reportId")}};
    ASSERT_TRUE(service.HandleCommand("creator_submit_playtest_feedback", note, result));
    ASSERT_FALSE(Editor::IsRefusal(result)) << result;
    EXPECT_EQ(result.at("documentRevision"), 12);
    EXPECT_EQ(result.at("reportId"), failed.at("reportId"));
    note["documentRevision"] = 42;
    ASSERT_TRUE(service.HandleCommand("creator_submit_playtest_feedback", note, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    note.erase("documentRevision");
    note["reportId"] = "unknown";
    ASSERT_TRUE(service.HandleCommand("creator_submit_playtest_feedback", note, result));
    EXPECT_TRUE(Editor::IsRefusal(result));
    CreatorSessionService again;
    again.BindProjectRoot(temp.Path());
    ASSERT_TRUE(again.HandleCommand("creator_list_feedback", {{"tag", "travel"}}, result));
    ASSERT_EQ(result.at("entries").size(), 1u);
    const auto& item = result.at("entries").at(0);
    EXPECT_EQ(item.at("entityStateSnapshot").at("failedStep"), failed.at("failedStep"));
    EXPECT_EQ(item.at("entityStateSnapshot").at("observed"), 0);
    EXPECT_EQ(item.at("reportId"), failed.at("reportId"));
    ASSERT_TRUE(again.HandleCommand("creator_list_feedback", {{"author", "Rosa"}}, result));
    EXPECT_TRUE(result.at("entries").empty());
    ASSERT_TRUE(again.HandleCommand("creator_submit_playtest_feedback", {
        {"author", "Rosa"}, {"note", "Check the crossing."}, {"reportId", failed.at("reportId")}}, result));
    ASSERT_TRUE(again.HandleCommand("creator_list_feedback", {{"author", "Rosa"}}, result));
    ASSERT_EQ(result.at("entries").size(), 1u);
    EXPECT_EQ(result.at("entries").front().at("author"), "Rosa");
    ASSERT_TRUE(again.HandleCommand("creator_list_feedback", {{"severity", "feel"}}, result));
    EXPECT_TRUE(result.at("entries").empty());
}

TEST(CreatorSessionTests, AGeneratedTakeItsResultAndEachAlternativeHaveDistinctOriginsAfterReopening)
{
    using nlohmann::json;
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorTakes"));
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    json result;
    auto queue = [&](std::string job, std::string parent) {
        ASSERT_TRUE(service.HandleCommand("creator_register_asset_job", {{"jobId", job}, {"provider", "local"},
            {"originTurnId", parent}, {"prompt", "A beacon at sunset"}, {"kind", "video"}, {"duration", 4}}, result));
        ASSERT_FALSE(Editor::IsRefusal(result)) << result;
    };
    queue("first", {});
    const auto& entries = service.Session().Timeline().Entries();
    ASSERT_FALSE(entries.empty());
    EXPECT_EQ(entries.back().Kind, "generation");
    const auto first = entries.back().Id;
    Editor::AssetJobEvent failed;
    failed.EventKind = Editor::AssetJobEvent::Kind::Failed;
    failed.JobId = "first";
    failed.Error = "No local connection";
    service.RecordAssetEvent(failed);
    EXPECT_EQ(entries.back().Parent, first);
    EXPECT_EQ(entries.back().Outcome, "Failed");
    queue("second", first);
    queue("third", first);

    CreatorSessionService again;
    again.BindProjectRoot(temp.Path());
    const auto children = again.Session().Timeline().Children(first);
    ASSERT_EQ(children.size(), 3u);
    EXPECT_EQ(children[1]->Kind, "variation");
    EXPECT_EQ(children[2]->Kind, "variation");
    EXPECT_EQ(children[1]->Details.at("jobId"), "second");
    EXPECT_EQ(children[2]->Details.at("jobId"), "third");
    EXPECT_NE(children[1]->Id, children[2]->Id);
}

TEST(CreatorSessionTests, ASubmittedNoteLinksItsAuthorToTheCheckpointInHistory)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorNotes"));
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    nlohmann::json result;
    ASSERT_TRUE(service.HandleCommand("creator_submit_playtest_feedback", {
        {"note", "Light the jetty."}, {"author", "Rosa"}}, result));
    ASSERT_FALSE(Editor::IsRefusal(result)) << result;
    const auto& entries = service.Session().Timeline().Entries();
    ASSERT_FALSE(entries.empty());
    const auto& event = entries.back();
    ASSERT_EQ(event.Kind, "note");
    EXPECT_EQ(event.Author, "Rosa");
    EXPECT_EQ(event.Summary, "Light the jetty.");
    EXPECT_EQ(event.Details.at("checkpointId"), result.at("checkpointId"));
    EXPECT_EQ(event.Details.at("feedbackId"), result.at("feedbackId"));
}

TEST(CreatorSessionTests, GamePointersStayInsideTheSharedImageAndResetOnDisconnect)
{
    using nlohmann::json;
    Editor::SessionPointers pointers;
    const Mathematics::Vector2 local{.4f, .8f}, outside{-1.0f, .5f};
    const json line{{"id", "elm"}, {"name", "Lin"}, {"x", .2}, {"y", .75}};
    const json reply{{"gameCursors", {line}}};
    json request = json::object();
    pointers.Share(true);
    pointers.Receive(reply);
    pointers.ExtendSync(request, &local);
    EXPECT_TRUE(request.empty());
    EXPECT_TRUE(pointers.Others().empty());
    pointers.SetEnabled(true);
    pointers.Receive(reply);
    ASSERT_EQ(pointers.Others().size(), 1u);
    EXPECT_EQ(pointers.Others().front().Name, "Lin");
    EXPECT_FLOAT_EQ(pointers.Others().front().Position.y, .75f);
    pointers.ExtendSync(request, &local);
    EXPECT_FALSE(request.contains("gameCursor"));
    pointers.Share(true);
    pointers.ExtendSync(request, &outside);
    EXPECT_FALSE(request.contains("gameCursor"));
    pointers.ExtendSync(request, &local);
    EXPECT_FLOAT_EQ(request.at("gameCursor").at("x"), .4f);
    for (const auto& invalid : json::array({-1, 2, nullptr, false, "0.5"}))
    {
        json bad = reply;
        bad["gameCursors"][0]["y"] = invalid;
        pointers.Receive(bad);
        EXPECT_TRUE(pointers.Others().empty());
    }
    pointers.Receive(reply);
    pointers.Show(false);
    pointers.Receive(reply);
    EXPECT_TRUE(pointers.Others().empty());
    pointers.SetEnabled(false);
    pointers.SetEnabled(true);
    EXPECT_FALSE(pointers.Sharing());
    EXPECT_TRUE(pointers.Others().empty());
}

TEST(CreatorSessionTests, OnlyTheDisplayedProposalCanBeKeptOrRejected)
{
    using nlohmann::json;
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("CreatorChoice"));
    CreatorSessionService service;
    service.BindProjectRoot(temp.Path());
    json result;
    std::vector<std::string> ids;
    for (const auto* goal : {"Warm sunlight", "Gray rocks", "Soft shadows"})
    {
        ASSERT_TRUE(service.HandleCommand("creator_pin_intent", {{"kind", "art_direction"}, {"summary", goal}}, result));
        ids.push_back(result.at("intentId").get<std::string>());
    }
    {
        Editor::DebugInputScope click;
        EXPECT_FALSE(service.ReviewIntent(ids[1], true));
        EXPECT_FALSE(service.ReviewIntent(ids[0], false));
    }
    EXPECT_FALSE(service.ReviewIntent("unknown", true));
    EXPECT_TRUE(service.ReviewIntent(ids[1], false));
    EXPECT_TRUE(service.ReviewIntent(ids[0], true));
    EXPECT_FALSE(service.ReviewIntent(ids[0], false));
    for (const auto& invalid : json::array({json{{"summary", "  "}}, json{{"summary", 5}},
                  json{{"summary", "s"}, {"kind", "approve"}},
                  json{{"summary", "s"}, {"acceptanceCriteria", {3}}},
                  json{{"summary", "s"}, {"active", true}}}))
    {
        EXPECT_TRUE(service.HandleCommand("creator_pin_intent", invalid, result));
        EXPECT_TRUE(Editor::IsRefusal(result));
    }
    CreatorSessionService again;
    again.BindProjectRoot(temp.Path());
    ASSERT_TRUE(again.HandleCommand("creator_session_status", {}, result));
    const auto& intents = result.at("intents");
    ASSERT_EQ(intents.size(), 3u);
    EXPECT_EQ(intents.at(0).at("decision"), "accepted");
    EXPECT_EQ(intents.at(0).at("active"), true);
    EXPECT_EQ(intents.at(1).at("decision"), "rejected");
    EXPECT_EQ(intents.at(1).at("active"), false);
    EXPECT_EQ(intents.at(2).at("decision"), "proposed");
    EXPECT_EQ(intents.at(2).at("active"), false);
}

TEST(CreatorSessionTests, NotesUseTheCurrentRevisionAndDoNotInheritAnOlderBuildClaim)
{
    CreatorSessionService service;
    auto& session = service.Session();
    const auto before = session.CreateCheckpoint("before", "artifact", false);
    ASSERT_EQ(session.ApplyEdit(MakeEdit("wind", "gust", "Wind", {{"speed", 3.0}})).Outcome, ApplyOutcome::Applied);
    nlohmann::json result;
    ASSERT_TRUE(service.HandleCommand("creator_submit_playtest_feedback", {{"note", "Check the trees."}}, result));
    ASSERT_FALSE(Editor::IsRefusal(result)) << result;
    EXPECT_EQ(result.at("documentRevision"), 1u);
    EXPECT_NE(result.at("checkpointId").get<std::string>(), before.CheckpointId);
    EXPECT_NE(result.at("artifactDigest"), "artifact");
    for (const auto& invalid : nlohmann::json::array({
            nlohmann::json{{"note", " "}}, nlohmann::json{{"note", 0}},
            nlohmann::json{{"note", "test"}, {"documentRevision", -1}},
            nlohmann::json{{"note", "test"}, {"documentRevision", true}},
            nlohmann::json{{"note", "test"}, {"tags", {false}}},
            nlohmann::json{{"note", "test"}, {"tags", {" "}}},
            nlohmann::json{{"note", "test"}, {"checkpointId", "cp-1"}, {"artifactDigest", "wrong"}}}))
    {
        EXPECT_TRUE(service.HandleCommand("creator_submit_playtest_feedback", invalid, result));
        EXPECT_TRUE(Editor::IsRefusal(result));
    }
    EXPECT_EQ(service.Feedback().All().size(), 1u);
    EXPECT_EQ(session.Checkpoints().size(), 2u);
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
            {"operationId", "proj-op-1"}, {"applyPolicy", "defer_until_next_play"},
            {"targetEntityId", "hero"},
            {"componentName", "Transform"},
            {"typedPatch", {{"y", 2.5}}},
        }, res));
        ASSERT_TRUE(service.HandleCommand("creator_create_checkpoint", {
            {"label", "cp-proj"},
            {"artifactDigest", "art-proj-1"},
            {"verified", false},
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
