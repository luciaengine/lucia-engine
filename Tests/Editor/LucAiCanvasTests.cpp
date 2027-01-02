#include "Panels/LucAiCanvas/BoardAudioMedia.h"
#include "Panels/LucAiCanvas/Generation/CanvasImageGenerator.h"
#include "Panels/LucAiCanvas/CanvasBoard/CanvasBoardMerge.h"
#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "Panels/LucAiCanvas/LucAiCanvasPanel.h"
#include "Panels/LucAiCanvas/LucAiGraphNode.h"
#include "Panels/LucAiCanvas/SubtitleTrack.h"

#include "Panels/LucAiCanvas/CanvasBoard/CanvasBoardTransfer.h"
#include "Panels/LucAiCanvas/CanvasBoard/OhMyGameBoardBridge.h"
#include "Panels/ConfirmActionModal.h"
#include "Panels/VideoPlayerModal.h"
#include "LoopbackServer.h"
#include <nlohmann/json.hpp>
#include "Assets/AssetCreation.h"
#include "Collaboration/SceneCollaborationSession.h"
#include "MediaWorkspaces/MediaWorkspacePanel.h"
#include "Assets/AssetManager.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "Editor/Assets/EditorAssetActions.h"
#include "Editor/EditorPaths.h"
#include "Graph/GraphNode/GraphNodeOverlap.h"
#include "SharedHeadlessDevice.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Internal/LayoutAccess.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"
#include "FileSystem/SharedFileRead.h"
#include "AssetCore/GUID.h"
#include "FileSystem/FileSystem.h"
#include "../TestTempDir.h"

#include <chrono>
#include <fstream>
#include <iterator>
#include <thread>

#include <gtest/gtest.h>

namespace GameEngine::Editor::LucAi
{
namespace
{
constexpr char kPngImage[] = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jRZkAAAAASUVORK5CYII=";

Graph::Node Node(const char* id, const char* type, std::vector<Graph::Port> ports)
{
    return {.Id = id, .TypeId = type, .Ports = std::move(ports)};
}

Graph::Node Generator(const char* id)
{
    return Node(id, kGenerate, {{kPromptPort, Graph::PortDirection::In, "prompt", {}, {}},
                                {kReferencePort, Graph::PortDirection::In, "image", {}, {}},
                                {kImagePort, Graph::PortDirection::Out, "image", {}, {}}});
}

Graph::Model Workflow()
{
    Graph::Model graph;
    graph.KindId = kGraphKind;
    graph.Nodes = {
        Generator("variant-a"),
        Generator("base"),
        Node("prompt-input", kPrompt, {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}}),
        Node("reference-input", kReference, {{kImagePort, Graph::PortDirection::Out, "image", {}, {}}}),
        Generator("variant-b")
    };
    graph.FindNode("prompt-input")->Parameters[kText] = "Paint a weathered metal surface.";
    graph.FindNode("reference-input")->Parameters[kFile] = "Assets/Reference.png";
    graph.FindNode("variant-a")->Parameters[kRatio] = "16:9";
    graph.Links = {
        {"prompt-base", "prompt-input", kPromptPort, "base", kPromptPort, {}},
        {"prompt-first", "prompt-input", kPromptPort, "variant-a", kPromptPort, {}},
        {"prompt-second", "prompt-input", kPromptPort, "variant-b", kPromptPort, {}},
        {"reference-base", "reference-input", kImagePort, "base", kReferencePort, {}},
        {"base-first", "base", kImagePort, "variant-a", kReferencePort, {}},
        {"base-second", "base", kImagePort, "variant-b", kReferencePort, {}}
    };
    return graph;
}
} // namespace

TEST(LucAiCanvasTests, PortableGraphRestoresImagesAndTakeSelectionInAnotherProject)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("portable-board"));
    const auto source = temp.Path() / "source";
    const auto destination = temp.Path() / "destination";
    const auto portable = temp.Path() / "LucAiCanvas.graph";
    std::filesystem::create_directories(source / "Assets");
    std::filesystem::create_directories(destination / "Assets");
    auto board = Workflow();
    const auto png = Base64Decode(kPngImage);
    ASSERT_TRUE(png);
    const std::string bytes(png->begin(), png->end());
    ASSERT_TRUE(FileSystem::ReplaceFileContents(source / "Assets/Reference.png", bytes));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(destination / "Assets/Reference.png", "already here"));
    RecordOutputTake(board.Nodes.front(), "Assets/Reference.png");
    RecordOutputTake(board.Nodes.front(), "Assets/New.png", "Assets/Reference.png");
    board.Nodes.front().Parameters[kActiveTake] = "Assets/Reference.png";
    ToggleTakeCheck(board.Nodes.front(), "Assets/Reference.png");
    EXPECT_FALSE(ExportCanvasBoard(board, source, portable).empty());
    EXPECT_FALSE(std::filesystem::exists(portable));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(source / "Assets/New.png", bytes));
    ASSERT_EQ(ExportCanvasBoard(board, source, portable), "");
    std::filesystem::remove_all(source);
    Graph::Model restored;
    ASSERT_EQ(ImportCanvasBoard(portable, destination, restored), "");
    const auto file = Parameter(*restored.FindNode("reference-input"), kFile);
    EXPECT_NE(file, "Assets/Reference.png");
    std::string actual;
    ASSERT_TRUE(ReadFileTextShared(destination / file, actual));
    EXPECT_EQ(actual, bytes);
    ASSERT_TRUE(ReadFileTextShared(destination / "Assets/Reference.png", actual));
    EXPECT_EQ(actual, "already here");
    EXPECT_EQ(OutputParameter(restored.Nodes.front()), file);
    EXPECT_TRUE(TakeChecked(restored.Nodes.front(), file));
    const auto takes = OutputTakes(restored.Nodes.front());
    ASSERT_EQ(takes.size(), 2u);
    EXPECT_EQ(ComparedTakes(restored.Nodes.front(), takes), (UpscaleComparison{file, takes.back()}));
    EXPECT_EQ(restored.Links.size(), board.Links.size());
    const auto before = Graph::ToJson(restored);
    ASSERT_TRUE(FileSystem::ReplaceFileContents(portable, "{}"));
    EXPECT_FALSE(ImportCanvasBoard(portable, destination, restored).empty());
    EXPECT_EQ(Graph::ToJson(restored), before);
}

TEST(LucAiCanvasTests, PortableGraphKeepsPinnedReferenceSeparateFromItsCurrentVersion)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("portable-reference"));
    const auto source = temp.Path() / "source";
    const auto destination = temp.Path() / "destination";
    const auto portable = temp.Path() / "board.graph";
    auto board = Workflow();
    auto& reference = *board.FindNode("reference-input");
    reference.Parameters[kReferenceVersion] = std::string(64, 'a');
    const auto pinned = source / OutputParameter(reference);
    std::filesystem::create_directories(pinned.parent_path());
    const auto png = Base64Decode(kPngImage);
    ASSERT_TRUE(png);
    const std::string image(png->begin(), png->end());
    ASSERT_TRUE(FileSystem::ReplaceFileContents(source / Parameter(reference, kFile), image + "current"));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(pinned, image + "pinned"));
    ASSERT_EQ(ExportCanvasBoard(board, source, portable), "");

    Graph::Model restored;
    ASSERT_EQ(ImportCanvasBoard(portable, destination, restored), "");
    const auto& moved = *restored.FindNode("reference-input");
    EXPECT_EQ(Parameter(moved, kReferenceVersion), Parameter(reference, kReferenceVersion));
    std::string bytes;
    ASSERT_TRUE(ReadFileTextShared(destination / OutputParameter(moved), bytes));
    EXPECT_EQ(bytes, image + "pinned");
    ASSERT_TRUE(ReadFileTextShared(destination / Parameter(moved, kFile), bytes));
    EXPECT_EQ(bytes, image + "current");
}

TEST(LucAiCanvasTests, BrokenEmbeddedImageRollsBackFilesAndKeepsDestinationBoard)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("portable-rollback"));
    auto board = Workflow();
    RecordOutputTake(board.Nodes.front(), "Assets/Z.png");
    auto& images = board.Extensions["lucAiPortableImagesV1"].AsObject();
    images["Assets/Reference.png"] = kPngImage;
    images["Assets/Z.png"] = "invalid base64";
    const auto file = temp.Path() / "broken.graph";
    ASSERT_TRUE(FileSystem::ReplaceFileContents(file, Graph::ToJson(board)));
    Graph::Model destination;
    const auto original = Graph::ToJson(destination);
    EXPECT_FALSE(ImportCanvasBoard(file, temp.Path(), destination).empty());
    EXPECT_EQ(Graph::ToJson(destination), original);
    for (const auto& entry : std::filesystem::recursive_directory_iterator(temp.Path()))
        EXPECT_TRUE(entry.is_directory() || entry.path() == file);
}

TEST(LucAiCanvasTests, GeneratedVideosAndSharedPreviewsUseTheAiBoardFolder)
{
    const TestUtils::ScopedTempDir project(TestUtils::MakeUniqueTempDirectory("board-video"));
    const auto result = SaveCanvasVideo(std::string_view("\0\0\0\014ftypisom", 12), project.Path());
    ASSERT_TRUE(result.Error.empty()) << result.Error;
    EXPECT_EQ(result.File.parent_path(), "Assets/AIBoard/Videos");
    EXPECT_TRUE(std::filesystem::is_regular_file(project.Path() / result.File));
    const auto preview = std::filesystem::path("Assets/AIBoard/Videos/Shared") / result.File.filename();
    EXPECT_EQ(SharedVideoPreviewPath(result.File), preview);
}

TEST(LucAiCanvasTests, StoppedAndExpiredVideoQueriesEndWithoutAnotherSubmission)
{
    const auto now = std::chrono::steady_clock::now();
    std::atomic<bool> cancel{true};
    const auto stopped = CheckCanvasVideo({"remote-task", now + std::chrono::minutes(1), now}, {}, cancel);
    EXPECT_TRUE(stopped.Pending.Id.empty());
    EXPECT_TRUE(stopped.Error.starts_with("Stopped locally"));

    cancel.store(false);
    const auto expired = CheckCanvasVideo({"remote-task", now, now}, {}, cancel);
    EXPECT_TRUE(expired.Pending.Id.empty());
    EXPECT_NE(expired.Error.find("Timed out"), std::string::npos);
    EXPECT_NE(expired.Error.find("remote-task"), std::string::npos);
}

TEST(LucAiCanvasTests, PlansTheChosenUpscalerOnlyForConfiguredGenerators)
{
    auto graph = Workflow();
    graph.FindNode("base")->Parameters["autoUpscale"] = "AnimeVideo v3 4×";
    const auto run = PlanRun(graph);
    ASSERT_TRUE(run.Error.empty()) << run.Error;
    ASSERT_EQ(run.Tasks.size(), 3u);
    EXPECT_EQ(run.Tasks.front().Upscaler.Scale, 4);
    EXPECT_FALSE(run.Tasks.front().Upscale);
    EXPECT_EQ(run.Tasks.back().Upscaler.Scale, 0);
}

TEST(LucAiCanvasTests, ComparesAnUpscaleWithItsSourceEvenAfterAnotherTake)
{
    auto node = Generator("base");
    RecordOutputTake(node, "a.png");
    RecordOutputTake(node, "b.png");
    RecordOutputTake(node, "a-large.png", "a.png");
    RecordOutputTake(node, "c.png");
    const auto takes = OutputTakes(node);
    EXPECT_EQ(ComparedTakes(node, takes).Before, "a.png");
    EXPECT_EQ(ComparedTakes(node, takes).After, "a-large.png");
    RecordOutputTake(node, "b-large.png", "b.png");
    node.Parameters[kActiveTake] = "a.png";
    EXPECT_EQ(ComparedTakes(node, OutputTakes(node)).After, "a-large.png");
}

TEST(LucAiCanvasTests, RunsEveryBranchAfterItsSharedInputOnce)
{
    Graph::Model saved;
    ASSERT_TRUE(Graph::FromJson(Graph::ToJson(Workflow()), saved));

    const auto run = PlanRun(saved);

    ASSERT_TRUE(run.Error.empty()) << run.Error;
    ASSERT_EQ(run.Tasks.size(), 3u);
    EXPECT_EQ(run.Tasks[0].NodeId, "base");
    EXPECT_EQ(run.Tasks[0].Reference, "Assets/Reference.png");
    EXPECT_EQ(run.Tasks[0].Prompt, "Paint a weathered metal surface.");
    EXPECT_EQ(run.Tasks[1].NodeId, "variant-a");
    EXPECT_EQ(run.Tasks[1].AspectRatio, "16:9");
    EXPECT_EQ(run.Tasks[1].UpstreamImageId, "base");
    EXPECT_EQ(run.Tasks[2].NodeId, "variant-b");
    EXPECT_EQ(run.Tasks[2].AspectRatio, kDefaultRatio);
    EXPECT_EQ(run.Tasks[2].UpstreamImageId, "base");
}

TEST(LucAiCanvasTests, StripAndAutoRestoreManualPositionsAfterReload)
{
    auto graph = Workflow();
    graph.Nodes.front().PositionX = -41.0f;
    for (auto& node : graph.Nodes)
        node.Parameters[kFrame] = "story";
    graph.Extensions[kFrames].AsObject()["story"] = "Story";
    graph.Extensions["frameOrigin:story"].AsObject()["x"] = -100.f;
    graph.Extensions["frameOrigin:story"].AsObject()["y"] = -20.f;
    graph.Extensions["frameWidth:story"] = 600.f;
    graph.Extensions["frameHeight:story"] = 500.f;
    graph.Extensions[kFrames].AsObject()["empty"] = "Spare";
    graph.Extensions["frameOrigin:empty"].AsObject()["x"] = 800.f;
    graph.Extensions["frameOrigin:empty"].AsObject()["y"] = 120.f;
    graph.Extensions["frameWidth:empty"] = 400.f;
    graph.Extensions["frameHeight:empty"] = 300.f;
    const auto measure = [](const Graph::Node&) { return Mathematics::Vector2{300.0f, 190.0f}; };
    ArrangeBoard(graph, "Strip", measure);
    EXPECT_FALSE(graph.Extensions.contains("frameOrigin:story"));
    EXPECT_LT(graph.FindNode("prompt-input")->PositionY, graph.FindNode("base")->PositionY);
    EXPECT_EQ(graph.Nodes.front().PositionY, graph.FindNode("base")->PositionY);
    EXPECT_LT(graph.Nodes.front().PositionX, graph.FindNode("base")->PositionX);
    // A drag in the strip can pin its wider row and fill an empty frame.
    graph.Extensions["frameWidth:story"] = 1200.f;
    graph.FindNode("base")->Parameters[kFrame] = "empty";
    ArrangeBoard(graph, "Auto", measure);
    Graph::Model saved;
    ASSERT_TRUE(Graph::FromJson(Graph::ToJson(graph), saved));
    ArrangeBoard(saved, "Custom", measure);
    EXPECT_EQ(saved.Nodes.front().PositionX, -41.0f);
    EXPECT_EQ(saved.FindNode("base")->PositionY, 0.0f);
    EXPECT_EQ(saved.Extensions["frameOrigin:story"].AsObject().GetFloat("x"), -100.f);
    EXPECT_EQ(saved.Extensions["frameOrigin:story"].AsObject().GetFloat("y"), -20.f);
    EXPECT_EQ(saved.Extensions.GetFloat("frameWidth:story"), 600.f);
    EXPECT_EQ(saved.Extensions["frameOrigin:empty"].AsObject().GetFloat("x"), 800.f);
    EXPECT_EQ(saved.Extensions["frameOrigin:empty"].AsObject().GetFloat("y"), 120.f);
}

TEST(LucAiCanvasTests, CheckedGroupTakesPersistIndependentlyOfPreviewAndOtherGroups)
{
    auto graph = Workflow();
    auto& node = graph.Nodes.front();
    node.Parameters[kFrame] = "story";
    RecordOutputTake(node, "a.mp4");
    ToggleTakeCheck(node, "a.mp4");
    RecordOutputTake(node, "b.mp4");
    auto& other = graph.Nodes.back();
    other.Parameters[kFrame] = "elsewhere";
    RecordOutputTake(other, "c.mp4");
    ToggleTakeCheck(other, "c.mp4");
    Graph::Model saved;
    ASSERT_TRUE(Graph::FromJson(Graph::ToJson(graph), saved));
    EXPECT_EQ(OutputParameter(saved.Nodes.front()), "b.mp4");
    EXPECT_EQ(CheckedGroupTakes(saved, "story"), std::vector<std::string>{"a.mp4"});
    ToggleTakeCheck(saved.Nodes.front(), "a.mp4");
    EXPECT_TRUE(CheckedGroupTakes(saved, "story").empty());
}

TEST(LucAiCanvasTests, StripContinuesAcrossGroupsWithUnequalInputs)
{
    auto graph = Workflow();
    graph.Nodes.front().Parameters[kFrame] = "one";
    graph.Nodes.back().Parameters[kFrame] = "two";
    graph.FindNode("prompt-input")->Parameters[kFrame] = "one";
    graph.Extensions["frameWidth:one"] = 900.0f;
    ArrangeBoard(graph, "Strip", [](const Graph::Node&) { return Mathematics::Vector2{300.0f, 190.0f}; });
    EXPECT_EQ(graph.Nodes.front().PositionY, graph.Nodes.back().PositionY);
    EXPECT_GT(graph.Nodes.back().PositionX, graph.Nodes.front().PositionX + 900.0f);
    EXPECT_LT(graph.FindNode("prompt-input")->PositionY, graph.Nodes.front().PositionY);
}

TEST(LucAiCanvasTests, GroupRenderOnlyQueuesVideosInTheRequestedFrame)
{
    auto graph = Workflow();
    for (const auto* id : {"first", "second", "outside"})
    {
        auto video = Generator(id);
        video.TypeId = kGenerateVideo;
        video.Parameters[kFrame] = std::string_view(id) == "outside" ? "other" : "story";
        graph.Nodes.push_back(std::move(video));
        graph.Links.push_back({std::string("input-") + id, "prompt-input", kPromptPort, id, kPromptPort, {}});
    }
    const auto run = PlanGroupVideos(graph, "story");
    ASSERT_TRUE(run.Error.empty()) << run.Error;
    ASSERT_EQ(run.Tasks.size(), 2u);
    EXPECT_EQ(run.Tasks.front().NodeId, "first");
    EXPECT_EQ(run.Tasks.back().NodeId, "second");
    EXPECT_FALSE(PlanGroupVideos(graph, "missing").Error.empty());
}

TEST(LucAiCanvasTests, PlansMiniMaxVideoAfterTheImageThatSuppliesItsFirstFrame)
{
    auto graph = Workflow();
    auto video = Node("video", kGenerateVideo, {
        {kPromptPort, Graph::PortDirection::In, "prompt", {}, {}},
        {kReferencePort, Graph::PortDirection::In, "image", {}, {}},
        {kVideoPort, Graph::PortDirection::Out, "video", {}, {}}
    });
    video.Parameters[kRatio] = "9:16";
    video.Parameters[kVideoResolution] = "2K";
    video.Parameters[kVideoDuration] = "12";
    graph.Nodes.insert(graph.Nodes.begin(), std::move(video));
    graph.Links.push_back({"prompt-video", "prompt-input", kPromptPort, "video", kPromptPort, {}});
    graph.Links.push_back({"base-video", "base", kImagePort, "video", kReferencePort, {}});
    RecordOutputTake(*graph.FindNode("base"), "Assets/FirstFrame.png");

    Graph::Model saved;
    ASSERT_TRUE(Graph::FromJson(Graph::ToJson(graph), saved));
    const auto run = PlanRun(saved);
    ASSERT_TRUE(run.Error.empty()) << run.Error;
    ASSERT_EQ(run.Tasks.size(), 4u);
    EXPECT_EQ(run.Tasks[0].NodeId, "base");
    EXPECT_FALSE(run.Tasks[0].Video);
    EXPECT_EQ(run.Tasks[1].NodeId, "video");
    EXPECT_TRUE(run.Tasks[1].Video);
    EXPECT_EQ(run.Tasks[1].UpstreamImageId, "base");

    const auto selected = PlanRun(saved, "video");
    ASSERT_TRUE(selected.Error.empty()) << selected.Error;
    ASSERT_EQ(selected.Tasks.size(), 1u);
    EXPECT_TRUE(selected.Tasks[0].Video);
    EXPECT_EQ(selected.Tasks[0].Reference, "Assets/FirstFrame.png");
    EXPECT_EQ(selected.Tasks[0].AspectRatio, "9:16");
    EXPECT_EQ(selected.Tasks[0].Resolution, "2K");
    EXPECT_EQ(selected.Tasks[0].Duration, 12);

    saved.Links.push_back({"video-image", "video", kVideoPort, "base", kReferencePort, {}});
    EXPECT_TRUE(PlanRun(saved).Tasks.empty());
}

TEST(LucAiCanvasTests, PlansTextToVideoWithSupportedDefaultsAndPreservesVideoTakes)
{
    auto graph = Workflow();
    auto video = Node("video", kGenerateVideo, {});
    video.Parameters[kRatio] = "2:3";
    video.Parameters[kVideoResolution] = "1080P";
    video.Parameters[kVideoDuration] = "99";
    RecordOutputTake(video, "Assets/First.mp4");
    RecordOutputTake(video, "Assets/Second.mp4");
    video.Parameters[kActiveTake] = "Assets/First.mp4";
    EXPECT_EQ(OutputTakes(video), (std::vector<std::string>{"Assets/First.mp4", "Assets/Second.mp4"}));
    EXPECT_EQ(OutputParameter(video), "Assets/First.mp4");
    graph.Nodes.push_back(std::move(video));
    graph.Links.push_back({"prompt-video", "prompt-input", kPromptPort, "video", kPromptPort, {}});

    const auto run = PlanRun(graph, "video");
    ASSERT_TRUE(run.Error.empty()) << run.Error;
    ASSERT_EQ(run.Tasks.size(), 1u);
    EXPECT_TRUE(run.Tasks[0].Video);
    EXPECT_TRUE(run.Tasks[0].Reference.empty());
    EXPECT_EQ(run.Tasks[0].AspectRatio, "16:9");
    EXPECT_EQ(run.Tasks[0].Resolution, "768P");
    EXPECT_EQ(run.Tasks[0].Duration, 5);
}

TEST(LucAiCanvasTests, RefusesAnImageDependencyCycleWithoutPlanningPartialWork)
{
    auto graph = Workflow();
    graph.Links.erase(graph.Links.begin() + 3);
    graph.Links.push_back({"loop", "variant-a", kImagePort, "base", kReferencePort, {}});

    const auto run = PlanRun(graph);

    EXPECT_TRUE(run.Tasks.empty());
    EXPECT_NE(run.Error.find("loop"), std::string::npos);
}

TEST(LucAiCanvasTests, RefusesAmbiguousOrMistypedConnections)
{
    auto graph = Workflow();
    graph.Links.push_back({"duplicate", "reference-input", kImagePort, "variant-a", kReferencePort, {}});
    EXPECT_TRUE(PlanRun(graph).Tasks.empty());

    graph = Workflow();
    graph.Links.front().SourcePortId = kImagePort;
    EXPECT_TRUE(PlanRun(graph).Tasks.empty());
}

TEST(LucAiCanvasTests, RequiresAWrittenPromptAndAChosenConnectedImage)
{
    auto graph = Workflow();
    graph.FindNode("prompt-input")->Parameters[kText] = " \n  ";
    EXPECT_NE(PlanRun(graph).Error.find("prompt"), std::string::npos);

    graph = Workflow();
    graph.FindNode("reference-input")->Parameters[kFile] = "";
    EXPECT_NE(PlanRun(graph).Error.find("project image"), std::string::npos);
}
TEST(LucAiCanvasTests, ResolvesOnlyPathsInsideProjectAssets)
{
    const auto root = std::filesystem::temp_directory_path() / GUID::Generate().ToCompactString();
    const auto reference = ResolveCanvasAsset(root, "Assets/Reference.png");
    EXPECT_EQ(reference.filename(), "Reference.png");
    EXPECT_TRUE(ResolveCanvasAsset(root, root / "Assets/Reference.png").empty());
    EXPECT_TRUE(ResolveCanvasAsset(root, "Assets/../Private/Reference.png").empty());
    EXPECT_TRUE(ResolveCanvasAsset(root, ".Editor/LucAiCanvas.graph").empty());
}

TEST(LucAiCanvasTests, CancelledUpscaleDoesNotLaunchAnEncoderOrWriteAnOutput)
{
    const TestUtils::ScopedTempDir project(TestUtils::MakeUniqueTempDirectory("cancel-upscale"));
    GenerationTask task;
    task.Upscale = true;
    const auto result = UpscaleCanvasMedia(task, project.Path(), std::atomic<bool>{true});
    EXPECT_TRUE(result.File.empty());
    EXPECT_EQ(result.Error, "Stopped.");
}

TEST(LucAiCanvasTests, OpensAndPlansWithAnImageReceivedFromTheRoom)
{
    const TestUtils::ScopedTempDir project(TestUtils::MakeUniqueTempDirectory("shared-reference"));
    const std::filesystem::path source = "Assets/Reference.png";
    auto board = Workflow();
    const auto run = PlanRun(board);
    ASSERT_TRUE(run.Error.empty()) << run.Error;
    ASSERT_EQ(run.Tasks.front().Reference, source);

    const auto cache = SharedReferencePath(source);
    EXPECT_EQ(cache, SharedReferencePath("Assets/Folders/../Reference.png"));
    EXPECT_NE(cache, SharedReferencePath("Assets/Other/Reference.png"));
    EXPECT_TRUE(SharedReferencePath("Assets/../Private/Reference.png").empty());
    EXPECT_TRUE(SharedReferencePath("Assets/Clip.mp4").empty());
    ASSERT_FALSE(cache.empty());
    const auto cachedFile = project.Path() / cache;
    std::filesystem::create_directories(cachedFile.parent_path());
    ASSERT_TRUE(FileSystem::ReplaceFileContents(cachedFile, "room asset"));
    EXPECT_EQ(ResolveCanvasReference(project.Path(), run.Tasks.front().Reference), cachedFile);
    EXPECT_EQ(ResolveCanvasOutput(project.Path(), source), cachedFile);

    const auto localFile = project.Path() / source;
    ASSERT_TRUE(FileSystem::ReplaceFileContents(localFile, "local asset"));
    EXPECT_EQ(ResolveCanvasReference(project.Path(), source), cachedFile);
    ASSERT_TRUE(std::filesystem::remove(cachedFile));
    EXPECT_EQ(ResolveCanvasReference(project.Path(), source), localFile);
}

TEST(LucAiCanvasTests, SelectedReferenceVersionIsSavedAndUsedForGeneration)
{
    auto graph = Workflow();
    const std::string version(64, 'a');
    const auto source = graph.FindNode("reference-input");
    source->Parameters[kReferenceVersion] = version;
    const auto pinned = SharedReferenceVersionPath("Assets/Reference.png", version);
    ASSERT_FALSE(pinned.empty());
    EXPECT_NE(pinned, SharedReferencePath("Assets/Reference.png"));
    EXPECT_TRUE(SharedReferenceVersionPath("Assets/Reference.png", "../bad").empty());

    Graph::Model saved;
    ASSERT_TRUE(Graph::FromJson(Graph::ToJson(graph), saved));
    const auto run = PlanRun(saved);
    ASSERT_TRUE(run.Error.empty()) << run.Error;
    EXPECT_EQ(run.Tasks.front().Reference, pinned);

    saved.FindNode("reference-input")->Parameters.erase(kReferenceVersion);
    EXPECT_EQ(PlanRun(saved).Tasks.front().Reference, "Assets/Reference.png");
}

TEST(LucAiCanvasTests, RerunsOnlyTheSelectionWithItsSavedUpstreamImage)
{
    auto graph = Workflow();
    graph.FindNode("base")->Parameters[kResult] = "Assets/Generated/Base.png";
    auto unrelated = Generator("unfinished");
    graph.Nodes.push_back(std::move(unrelated));

    const auto run = PlanRun(graph, "variant-a");

    ASSERT_EQ(run.Tasks.size(), 1u) << run.Error;
    EXPECT_EQ(run.Tasks[0].NodeId, "variant-a");
    EXPECT_EQ(run.Tasks[0].AspectRatio, "16:9");
    EXPECT_EQ(run.Tasks[0].Reference, "Assets/Generated/Base.png");
    EXPECT_TRUE(run.Tasks[0].UpstreamImageId.empty());
    EXPECT_FALSE(PlanRun(graph).Error.empty());
}

TEST(LucAiCanvasTests, TextNodeHeightDefaultsClampsAndSurvivesSaving)
{
    auto graph = Workflow();
    auto& prompt = *graph.FindNode("prompt-input");
    EXPECT_FLOAT_EQ(TextAreaHeight(prompt), kDefaultTextHeight);

    prompt.Parameters[kTextHeight] = -100.0;
    EXPECT_FLOAT_EQ(TextAreaHeight(prompt), kMinTextHeight);

    prompt.Parameters[kTextHeight] = 288.0;
    Graph::Model saved;
    ASSERT_TRUE(Graph::FromJson(Graph::ToJson(graph), saved));
    ASSERT_NE(saved.FindNode("prompt-input"), nullptr);
    EXPECT_FLOAT_EQ(TextAreaHeight(*saved.FindNode("prompt-input")), 288.0f);
}

TEST(LucAiCanvasTests, SelectedTakeIsSavedAndUsedWhenRerunningADownstreamTask)
{
    auto graph = Workflow();
    auto& node = *graph.FindNode("base");
    RecordOutputTake(node, "Assets/First.png");
    RecordOutputTake(node, "Assets/Second.png");
    node.Parameters[kActiveTake] = "Assets/First.png";

    Graph::Model saved;
    ASSERT_TRUE(Graph::FromJson(Graph::ToJson(graph), saved));
    auto& source = *saved.FindNode("base");
    const auto run = PlanRun(saved, "variant-a");
    ASSERT_EQ(run.Tasks.size(), 1u) << run.Error;
    EXPECT_EQ(run.Tasks[0].Reference, "Assets/First.png");
    EXPECT_EQ(OutputParameter(source), "Assets/First.png");
    EXPECT_EQ(OutputTakes(source), (std::vector<std::string>{"Assets/First.png", "Assets/Second.png"}));

    RecordOutputTake(source, "Assets/Third.png");
    EXPECT_EQ(OutputParameter(source), "Assets/Third.png");
    EXPECT_EQ(OutputTakes(source), (std::vector<std::string>{"Assets/First.png", "Assets/Second.png", "Assets/Third.png"}));
}

TEST(LucAiCanvasTests, RerunRequiresTheUpstreamResultAndASelectedOutput)
{
    const auto graph = Workflow();

    EXPECT_NE(PlanRun(graph, "variant-a").Error.find("upstream"), std::string::npos);
    EXPECT_NE(PlanRun(graph, "prompt-input").Error.find("Select"), std::string::npos);
}

TEST(LucAiCanvasTests, NewTakesPreserveThePreviousResultInTheSavedWorkflow)
{
    auto graph = Workflow();
    auto* node = graph.FindNode("variant-a");
    node->Parameters[kResult] = "Assets/First.png";
    RecordOutputTake(*node, "Assets/Second.png");
    RecordOutputTake(*node, "");
    RecordOutputTake(*node, "Assets/Second.png");
    RecordOutputTake(*node, "Assets/Third.png");

    Graph::Model saved;
    ASSERT_TRUE(Graph::FromJson(Graph::ToJson(graph), saved));
    const auto* reloaded = saved.FindNode("variant-a");
    ASSERT_NE(reloaded, nullptr);
    EXPECT_EQ(OutputParameter(*reloaded), "Assets/Third.png");
    EXPECT_EQ(OutputTakes(*reloaded), (std::vector<std::string>{
        "Assets/First.png", "Assets/Second.png", "Assets/Third.png"
    }));
}
TEST(LucAiCanvasTests, KeepsBothCollaboratorsTakesAndUndoesOnlyTheLocalTake)
{
    auto base = Workflow();
    RecordOutputTake(*base.FindNode("variant-a"), "Assets/First.png");
    auto local = base;
    auto remote = base;
    RecordOutputTake(*local.FindNode("variant-a"), "Assets/Alice.png");
    RecordOutputTake(*remote.FindNode("variant-a"), "Assets/Bob.png");

    bool conflict = false;
    const auto joined = MergeBoardChanges(base, local, remote, conflict);
    EXPECT_FALSE(conflict);
    EXPECT_EQ(OutputTakes(*joined.FindNode("variant-a")), (std::vector<std::string>{
        "Assets/First.png", "Assets/Alice.png", "Assets/Bob.png"
    }));
    EXPECT_EQ(OutputParameter(*joined.FindNode("variant-a")), "Assets/Bob.png");

    const auto undone = MergeBoardChanges(local, base, joined, conflict);
    EXPECT_FALSE(conflict);
    EXPECT_EQ(OutputTakes(*undone.FindNode("variant-a")), OutputTakes(*remote.FindNode("variant-a")));

    const auto redone = MergeBoardChanges(base, local, undone, conflict);
    EXPECT_FALSE(conflict);
    EXPECT_EQ(OutputTakes(*redone.FindNode("variant-a")), OutputTakes(*joined.FindNode("variant-a")));
}

TEST(LucAiCanvasTests, MergesPeerFieldsAndKeepsThemWhenUndoingALocalEdit)
{
    const auto base = Workflow();
    auto local = base;
    auto remote = base;
    local.FindNode("prompt-input")->Parameters[kText] = "Paint ivory.";
    remote.FindNode("prompt-input")->PositionX = 512.0f;
    remote.FindNode("variant-a")->Parameters[kRatio] = "1:1";
    bool conflict = false;
    auto joined = MergeBoardChanges(base, local, remote, conflict);
    EXPECT_FALSE(conflict);
    EXPECT_EQ(Parameter(*joined.FindNode("prompt-input"), kText), "Paint ivory.");
    EXPECT_EQ(joined.FindNode("prompt-input")->PositionX, 512.0f);
    EXPECT_EQ(Parameter(*joined.FindNode("variant-a"), kRatio), "1:1");

    auto undo = MergeBoardChanges(local, base, joined, conflict);
    EXPECT_FALSE(conflict);
    EXPECT_EQ(Parameter(*undo.FindNode("prompt-input"), kText), Parameter(*base.FindNode("prompt-input"), kText));
    EXPECT_EQ(undo.FindNode("prompt-input")->PositionX, 512.0f);
    EXPECT_EQ(Parameter(*undo.FindNode("variant-a"), kRatio), "1:1");
}

TEST(LucAiCanvasTests, UndoingTheFirstNodeParameterKeepsAPeerParameter)
{
    auto before = Workflow();
    before.Nodes.push_back(Node("note", kNote, {}));
    auto after = before;
    after.FindNode("note")->Parameters["title"] = "Lighting";
    auto shared = after;
    shared.FindNode("note")->Parameters[kText] = "Softer shadows.";

    bool conflict = false;
    const auto undone = MergeBoardChanges(after, before, shared, conflict);
    EXPECT_FALSE(conflict);
    EXPECT_EQ(Parameter(*undone.FindNode("note"), kText), "Softer shadows.");
    EXPECT_TRUE(Parameter(*undone.FindNode("note"), "title").empty());
}

TEST(LucAiCanvasTests, RemoteEmptyingTheFirstNodeParameterKeepsALocalParameter)
{
    auto remote = Workflow();
    remote.Nodes.push_back(Node("note", kNote, {}));
    auto base = remote;
    base.FindNode("note")->Parameters["title"] = "Lighting";
    auto local = base;
    local.FindNode("note")->Parameters[kText] = "Softer shadows.";

    bool conflict = false;
    const auto merged = MergeBoardChanges(base, local, remote, conflict);
    EXPECT_FALSE(conflict);
    EXPECT_EQ(Parameter(*merged.FindNode("note"), kText), "Softer shadows.");
    EXPECT_TRUE(Parameter(*merged.FindNode("note"), "title").empty());

    auto conflictingLocal = base;
    conflictingLocal.FindNode("note")->Parameters["title"] = "Warm";
    bool overlapConflict = false;
    const auto overlapped = MergeBoardChanges(base, conflictingLocal, remote, overlapConflict);
    EXPECT_TRUE(overlapConflict);
    EXPECT_TRUE(Parameter(*overlapped.FindNode("note"), "title").empty());
}

TEST(LucAiCanvasTests, MergesConcurrentNewNodesAndFlagsOverlappingPromptEdits)
{
    const auto base = Workflow();
    auto local = base;
    auto remote = base;
    local.Nodes.push_back(Node("alice-note", kNote, {}));
    remote.Nodes.push_back(Node("bob-note", kNote, {}));
    local.FindNode("prompt-input")->Parameters[kText] = "Paint ivory.";
    remote.FindNode("prompt-input")->Parameters[kText] = "Paint teal.";
    bool conflict = false;
    auto joined = MergeBoardChanges(base, local, remote, conflict);
    EXPECT_TRUE(conflict);
    EXPECT_NE(joined.FindNode("alice-note"), nullptr);
    EXPECT_NE(joined.FindNode("bob-note"), nullptr);
    EXPECT_EQ(Parameter(*joined.FindNode("prompt-input"), kText), "Paint teal.");
}

TEST(LucAiCanvasTests, LocalH3PlansWithoutACloudBackendAndUsesSupportedResolution)
{
    auto graph = Workflow();
    auto local = Node("local-video", kGenerateVideo, {});
    local.Parameters[kVideoBackend] = kLocalVideoBackend;
    local.Parameters[kVideoResolution] = "2K";
    graph.Nodes.push_back(std::move(local));
    graph.Links.push_back({"prompt-video", "prompt-input", kPromptPort, "local-video", kPromptPort, {}});

    const auto run = PlanRun(graph, "local-video");
    ASSERT_TRUE(run.Error.empty()) << run.Error;
    ASSERT_EQ(run.Tasks.size(), 1u);
    EXPECT_TRUE(run.Tasks[0].Video);
    EXPECT_TRUE(run.Tasks[0].LocalVideo);
    EXPECT_EQ(run.Tasks[0].Resolution, "768P");
}

TEST(LucAiCanvasTests, LocalMaxFitsTheRgbBudgetAndUsesTheFrameGrid)
{
    GenerationTask task;
    task.AspectRatio = "16:9";
    task.Resolution = "768P";
    EXPECT_EQ(LocalDurationLimit(task), 10);
    task.Resolution = "Max";
    EXPECT_EQ(LocalDurationLimit(task), 27);
    for (const auto ratio : kVideoRatios)
    {
        task.AspectRatio = ratio;
        for (task.Duration = 4; task.Duration <= LocalDurationLimit(task); ++task.Duration)
        {
            const auto plan = PlanLocalVideoFraming(task);
            EXPECT_EQ(plan.CanvasWidth % 32, 0);
            EXPECT_EQ(plan.CanvasHeight % 32, 0);
            EXPECT_LE(plan.CanvasWidth * plan.CanvasHeight * plan.Frames, 768 * 1024 * 1024 / 3);
            EXPECT_GE(plan.Frames, task.Duration * 24);
        }
    }
}

TEST(LucAiCanvasTests, LocalH3KeepsNativeAspectAcrossTheModelGrid)
{
    GenerationTask task;
    task.Resolution = "480P";
    task.AspectRatio = "16:9";
    const auto landscape = PlanLocalVideoFraming(task, 1920, 1080);
    EXPECT_EQ(landscape.CanvasWidth, 832);
    EXPECT_EQ(landscape.CanvasHeight, 480);
    EXPECT_EQ(landscape.ContentWidth, 832);
    EXPECT_EQ(landscape.ContentHeight, 468);


    const auto portrait = PlanLocalVideoFraming(task, 1080, 1920);
    EXPECT_EQ(portrait.ContentWidth, 468);
    EXPECT_EQ(portrait.ContentHeight, 832);


    const auto requested = PlanLocalVideoFraming(task);
    EXPECT_EQ(requested.ContentWidth * 9, requested.ContentHeight * 16);
}

TEST(LucAiCanvasTests, LocalH3RoundsTheContentWithoutRestoringBlackBars)
{
    GenerationTask task;
    task.Resolution = "480P";
    const auto framing = PlanLocalVideoFraming(task, 1001, 641);

    EXPECT_EQ(framing.CanvasWidth, 832);
    EXPECT_EQ(framing.CanvasHeight, 480);
    EXPECT_EQ(framing.ContentWidth, 750);
    EXPECT_EQ(framing.ContentHeight, 480);
    EXPECT_EQ(framing.Left % 2, 0);
    EXPECT_NEAR(static_cast<double>(framing.ContentWidth) / framing.ContentHeight, 1001.0 / 641.0, 0.005);
}

TEST(LucAiCanvasTests, PlansGenerate3DWithPromptOnlyImageOnlyOrUpstreamImageAndDefaults)
{
    auto graph = Workflow();
    auto model = Node("heroine-3d", kGenerate3D, {
        {kPromptPort, Graph::PortDirection::In, "prompt", {}, {}},
        {kReferencePort, Graph::PortDirection::In, "image", {}, {}},
        {kModelPort, Graph::PortDirection::Out, "model", {}, {}}
    });
    model.Parameters["title"] = "Fantasy Heroine";
    model.Parameters[kModelTopology] = "Low-Poly";
    model.Parameters[kModelRigging] = "None";
    model.Parameters[kModelAnimation] = "Walk";
    model.Parameters[kModelFormat] = "FBX";
    graph.Nodes.push_back(std::move(model));

    // No prompt and no reference image is refused.
    EXPECT_FALSE(PlanRun(graph, "heroine-3d").Error.empty());

    // Image-only is valid for Generate3D, and selecting an animation automatically enables Auto-Rig.
    graph.Links.push_back({"ref-3d", "reference-input", kImagePort, "heroine-3d", kReferencePort, {}});
    const auto imageOnly = PlanRun(graph, "heroine-3d");
    ASSERT_TRUE(imageOnly.Error.empty()) << imageOnly.Error;
    ASSERT_EQ(imageOnly.Tasks.size(), 1u);
    EXPECT_TRUE(imageOnly.Tasks[0].Model);
    EXPECT_EQ(imageOnly.Tasks[0].Reference, "Assets/Reference.png");
    EXPECT_EQ(imageOnly.Tasks[0].TaskName, "Fantasy Heroine");
    EXPECT_EQ(imageOnly.Tasks[0].ModelTopology, "Low-Poly");
    EXPECT_EQ(imageOnly.Tasks[0].ModelRigging, "Auto-Rig");
    EXPECT_EQ(imageOnly.Tasks[0].ModelAnimation, "Walk");
    EXPECT_EQ(imageOnly.Tasks[0].ModelFormat, "FBX");

    // Prompt-only is valid for Generate3D and falls back to supported defaults for unknown values.
    graph.Links.pop_back();
    graph.Links.push_back({"prompt-3d", "prompt-input", kPromptPort, "heroine-3d", kPromptPort, {}});
    graph.FindNode("heroine-3d")->Parameters[kModelTopology] = "Invalid";
    graph.FindNode("heroine-3d")->Parameters[kModelRigging] = "Invalid";
    graph.FindNode("heroine-3d")->Parameters[kModelAnimation] = "Invalid";
    graph.FindNode("heroine-3d")->Parameters[kModelFormat] = "OBJ";
    const auto promptOnly = PlanRun(graph, "heroine-3d");
    ASSERT_TRUE(promptOnly.Error.empty()) << promptOnly.Error;
    EXPECT_EQ(promptOnly.Tasks[0].ModelTopology, "Standard");
    EXPECT_EQ(promptOnly.Tasks[0].ModelRigging, "None");
    EXPECT_EQ(promptOnly.Tasks[0].ModelAnimation, "None");
    EXPECT_EQ(promptOnly.Tasks[0].ModelFormat, "GLB");

    // Chained after GenerateImage runs upstream image first.
    graph.Links.push_back({"base-3d", "base", kImagePort, "heroine-3d", kReferencePort, {}});
    const auto fullRun = PlanRun(graph);
    ASSERT_TRUE(fullRun.Error.empty()) << fullRun.Error;
    const auto baseIt = std::ranges::find(fullRun.Tasks, "base", &GenerationTask::NodeId);
    const auto modelIt = std::ranges::find(fullRun.Tasks, "heroine-3d", &GenerationTask::NodeId);
    ASSERT_NE(baseIt, fullRun.Tasks.end());
    ASSERT_NE(modelIt, fullRun.Tasks.end());
    EXPECT_LT(baseIt, modelIt);
    EXPECT_EQ(modelIt->UpstreamImageId, "base");
}

TEST(LucAiCanvasTests, GenerateCanvasModelDispatchesThroughRegisteredProviderAndHandlesCancel)
{
    struct FakeModelProvider final : public IModelGeneratorProvider
    {
        bool Registered = false;
        std::string DisplayName() const override { return "Fake Tripo"; }
        std::string CheckAvailability() const override { return {}; }
        ModelGenerationResult StartGeneration(const ModelGenerationRequest& request, const std::atomic<bool>&) override
        {
            PendingModelGeneration pending;
            pending.TaskId = "fake-task-1";
            pending.Stage = "Generate";
            pending.OutputName = request.OutputName;
            pending.StatusDetail = "Running (50%)…";
            return {.Pending = std::move(pending)};
        }
        ModelGenerationResult PollGeneration(PendingModelGeneration pending, const std::filesystem::path&,
                                             const std::filesystem::path&, const std::atomic<bool>&) override
        {
            EXPECT_EQ(pending.TaskId, "fake-task-1");
            return {.RelativeFile = "Assets/Tripo/Heroine.glb"};
        }
        void RegisterImportedAsset(const std::filesystem::path&) override { Registered = true; }
    };

    auto& registry = EditorModelGeneratorRegistry::Get();
    auto fake = std::make_shared<FakeModelProvider>();
    registry.RegisterProvider(fake);

    EXPECT_TRUE(ModelBackendConfigurationError().empty());
    EXPECT_EQ(ModelBackendDisplayName(), "Fake Tripo");

    GenerationTask task;
    task.Model = true;
    task.Prompt = "Fantasy heroine";
    task.TaskName = "Heroine";
    std::atomic<bool> cancel{false};
    const auto started = GenerateCanvasModel(task, "/tmp/proj", cancel);
    ASSERT_TRUE(started.Error.empty()) << started.Error;
    EXPECT_EQ(started.PendingModel.TaskId, "fake-task-1");

    const auto polled = CheckCanvasModel(started.PendingModel, "/tmp/proj", cancel);
    ASSERT_TRUE(polled.Error.empty()) << polled.Error;
    EXPECT_EQ(polled.File, "Assets/Tripo/Heroine.glb");
    RegisterImportedCanvasModel("/tmp/proj/Assets/Tripo/Heroine.glb");
    EXPECT_TRUE(fake->Registered);

    cancel.store(true);
    const auto stopped = CheckCanvasModel(started.PendingModel, "/tmp/proj", cancel);
    EXPECT_FALSE(stopped.Error.empty());

    registry.UnregisterProvider(fake.get());
    EXPECT_FALSE(ModelBackendConfigurationError().empty());
}

TEST(LucAiCanvasTests, PortableBoardPreservesGenerate3DNodeAndModelPath)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("portable-3d"));
    const auto source = temp.Path() / "source";
    const auto destination = temp.Path() / "destination";
    const auto portable = temp.Path() / "board3d.graph";
    std::filesystem::create_directories(source / "Assets");
    std::filesystem::create_directories(destination / "Assets");

    auto board = Workflow();
    const auto png = Base64Decode(kPngImage);
    ASSERT_TRUE(png);
    ASSERT_TRUE(FileSystem::ReplaceFileContents(source / "Assets/Reference.png",
        std::string(png->begin(), png->end())));
    auto model = Node("heroine-3d", kGenerate3D, {});
    RecordOutputTake(model, "Assets/Tripo/Heroine.glb");
    board.Nodes.push_back(std::move(model));

    ASSERT_EQ(ExportCanvasBoard(board, source, portable), "");
    Graph::Model restored;
    ASSERT_EQ(ImportCanvasBoard(portable, destination, restored), "");
    ASSERT_NE(restored.FindNode("heroine-3d"), nullptr);
    EXPECT_EQ(OutputParameter(*restored.FindNode("heroine-3d")), "Assets/Tripo/Heroine.glb");
}

TEST(LucAiCanvasTests, PooledNodeRefreshesThumbnailWhenMediaAppearsOnDisk)
{
    const TestUtils::ScopedTempDir project(TestUtils::MakeUniqueTempDirectory("pooled-thumb"));
    UIRegistration::RegisterBuiltInControls();
    AssetManager assets;
    ASSERT_TRUE(assets.Initialize(project.Path() / "Assets", nullptr,
                                  project.Path() / "assets.assetdb", project.Path() / "Cache"));
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    ASSERT_TRUE(assets.RegisterSource(editorSource));
    assets.WaitForStartupScan("editor");

    UIManager manager{nullptr, &assets};
    manager.SetRoot(std::make_unique<UIElement>());

    std::vector<std::pair<std::filesystem::path, int>> thumbnailRequests;
    const auto previousActions = GetEditorAssetActions();
    EditorAssetActions testActions;
    testActions.ShowThumbnail = [&thumbnailRequests](UIElement&, const std::filesystem::path& asset, int sizePx) {
        thumbnailRequests.emplace_back(asset, sizePx);
    };
    SetEditorAssetActions(std::move(testActions));

    auto restoreActions = [&previousActions] { SetEditorAssetActions(previousActions); };
    struct Guard { std::function<void()> Fn; ~Guard() { Fn(); } } guard{restoreActions};

    auto widget = std::make_unique<LucAiGraphNode>(
        BoardLayout(&manager), project.Path(),
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&) {},
        [](const std::string&) {},
        [](const std::string&, TextResizePhase, Mathematics::Vector2) { return false; });
    auto* nodeWidget = widget.get();
    manager.GetRootElement()->AddChild(std::move(widget));

    auto node = Generator("gen-1");
    RecordOutputTake(node, "Assets/AIBoard/Generated/collab.png");
    const GraphNodeVisualState visual{};

    // Initial bind before the collaborator's image finishes downloading to disk.
    nodeWidget->BindModel(node, kGraphKind, visual);
    manager.SettleAttachTransitions();
    const size_t initialCalls = thumbnailRequests.size();
    ASSERT_GT(initialCalls, 0u);

    // Media finishes downloading; canvas reuses the pooled widget without calling Reset().
    const auto mediaPath = project.Path() / "Assets/AIBoard/Generated/collab.png";
    std::filesystem::create_directories(mediaPath.parent_path());
    const auto png = Base64Decode(kPngImage);
    ASSERT_TRUE(png);
    ASSERT_TRUE(FileSystem::ReplaceFileContents(mediaPath, std::string(png->begin(), png->end())));

    nodeWidget->BindModel(node, kGraphKind, visual);
    manager.SettleAttachTransitions();
    EXPECT_GT(thumbnailRequests.size(), initialCalls);
    EXPECT_EQ(thumbnailRequests.back().first, mediaPath);

    // A subsequent rebind with unchanged disk state must still hit the early return.
    const size_t afterDownloadCalls = thumbnailRequests.size();
    nodeWidget->BindModel(node, kGraphKind, visual);
    manager.SettleAttachTransitions();
    EXPECT_EQ(thumbnailRequests.size(), afterDownloadCalls);
}

TEST(LucAiCanvasTests, FrameHeaderDragStopsWhenMouseCaptureIsLost)
{
    const TestUtils::ScopedTempDir workspace(TestUtils::MakeUniqueTempDirectory("frame-drag-lost-capture"));
    std::filesystem::create_directories(workspace.Path() / "Assets");
    std::filesystem::create_directories(workspace.Path() / ".Editor");

    auto graph = Workflow();
    auto* prompt = graph.FindNode("prompt-input");
    ASSERT_NE(prompt, nullptr);
    prompt->PositionX = 100.0f;
    prompt->PositionY = 100.0f;
    prompt->Parameters[kFrame] = "frame-1";
    graph.Extensions[kFrames].AsObject()["frame-1"] = "Shot 1";
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workspace.Path() / ".Editor/LucAiCanvas.graph", Graph::ToJson(graph)));

    UIRegistration::RegisterBuiltInControls();
    EngineCore& engine = EngineCore::GetInstance();
    const bool initializedHere = !engine.IsInitialized();
    if (initializedHere)
    {
        ApplicationConfig config{};
        config.AssetDirectory = (workspace.Path() / "Assets").string();
        config.WorkspaceDirectory = workspace.Path().string();
        config.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(config));
    }
    const auto editorRoot = GetCurrentEditorProjectPaths().projectEditorRoot;
    std::filesystem::create_directories(editorRoot);
    const auto workflowPath = editorRoot / "LucAiCanvas.graph";
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workflowPath, Graph::ToJson(graph)));
    struct WorkflowCleanup
    {
        std::filesystem::path Path;
        bool Active;
        ~WorkflowCleanup()
        {
            if (Active)
            {
                std::error_code ec;
                std::filesystem::remove(Path, ec);
            }
        }
    } cleanup{workflowPath, !initializedHere};

    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no headless graphics device";
    AssetManager& assets = engine.GetAssetManager();
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    assets.RegisterSource(editorSource);
    assets.WaitForStartupScan("editor");

    UIManager manager{device, &assets};
    auto ownedPanel = std::make_unique<LucAiCanvasPanel>();
    auto* panel = ownedPanel.get();
    manager.SetRoot(std::move(ownedPanel));
    manager.SetLayoutSizeOverride(1280, 720);
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 1280.0f, 720.0f);
    panel->OnPostLayout();
    for (int i = 0; i < 200 && !panel->FindById("LucAiDragFrame:frame-1"_sid); ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        if (!panel->FindById("LucAiDragFrame:frame-1"_sid))
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    for (int i = 0; i < 6; ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        manager.Update(1.0f / 60.0f, /*interactive=*/true);
    }

    UIElement* dragHandle = panel->FindById("LucAiDragFrame:frame-1"_sid);
    ASSERT_NE(dragHandle, nullptr);
    GraphCanvas* canvas = nullptr;
    for (UIElement* ancestor = dragHandle->GetParent(); ancestor && !canvas; ancestor = ancestor->GetParent())
        canvas = dynamic_cast<GraphCanvas*>(ancestor);
    ASSERT_NE(canvas, nullptr);
    ASSERT_NE(canvas->GetModel(), nullptr);
    const Graph::Node* modelNode = canvas->GetModel()->FindNode("prompt-input");
    ASSERT_NE(modelNode, nullptr);
    const float startX = modelNode->PositionX;
    const float startY = modelNode->PositionY;

    // Begin dragging the frame header.
    UIEvent down{};
    down.Id = kEventMouseDown;
    down.Button = 0;
    down.X = 10.0f;
    down.Y = 10.0f;
    down.Target = dragHandle;
    dragHandle->DispatchEvent(down);

    // Move the frame while dragging.
    UIEvent move1{};
    move1.Id = kEventMouseMove;
    move1.X = 50.0f;
    move1.Y = 30.0f;
    move1.Target = dragHandle;
    dragHandle->DispatchEvent(move1);
    const float movedX = modelNode->PositionX;
    const float movedY = modelNode->PositionY;
    EXPECT_GT(movedX, startX);
    EXPECT_GT(movedY, startY);

    // Lose mouse capture without receiving kEventMouseUp or kEventMouseCancel, then tick Update().
    manager.ReleaseMouseCapture();
    ASSERT_FALSE(manager.IsMouseCaptured());
    panel->Update();

    // A subsequent mouse move over the frame header must not keep dragging the frame.
    UIEvent move2{};
    move2.Id = kEventMouseMove;
    move2.X = 150.0f;
    move2.Y = 130.0f;
    move2.Target = dragHandle;
    dragHandle->DispatchEvent(move2);
    EXPECT_FLOAT_EQ(modelNode->PositionX, movedX);
    EXPECT_FLOAT_EQ(modelNode->PositionY, movedY);
}

TEST(LucAiCanvasTests, FrameHeaderDragCoversFullWidthAndCentersFourGripDots)
{
    const TestUtils::ScopedTempDir workspace(TestUtils::MakeUniqueTempDirectory("frame-drag-full-width"));
    std::filesystem::create_directories(workspace.Path() / "Assets");
    std::filesystem::create_directories(workspace.Path() / ".Editor");

    auto graph = Workflow();
    auto* prompt = graph.FindNode("prompt-input");
    ASSERT_NE(prompt, nullptr);
    prompt->PositionX = 100.0f;
    prompt->PositionY = 100.0f;
    prompt->Parameters[kFrame] = "frame-1";
    graph.Extensions[kFrames].AsObject()["frame-1"] = "Shot 1";
    graph.Extensions["frameWidth:frame-1"] = 520.0f;
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workspace.Path() / ".Editor/LucAiCanvas.graph", Graph::ToJson(graph)));

    UIRegistration::RegisterBuiltInControls();
    EngineCore& engine = EngineCore::GetInstance();
    const bool initializedHere = !engine.IsInitialized();
    if (initializedHere)
    {
        ApplicationConfig config{};
        config.AssetDirectory = (workspace.Path() / "Assets").string();
        config.WorkspaceDirectory = workspace.Path().string();
        config.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(config));
    }
    const auto editorRoot = GetCurrentEditorProjectPaths().projectEditorRoot;
    std::filesystem::create_directories(editorRoot);
    const auto workflowPath = editorRoot / "LucAiCanvas.graph";
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workflowPath, Graph::ToJson(graph)));
    struct WorkflowCleanup
    {
        std::filesystem::path Path;
        bool Active;
        ~WorkflowCleanup()
        {
            if (Active)
            {
                std::error_code ec;
                std::filesystem::remove(Path, ec);
            }
        }
    } cleanup{workflowPath, !initializedHere};

    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no headless graphics device";
    AssetManager& assets = engine.GetAssetManager();
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    assets.RegisterSource(editorSource);
    assets.WaitForStartupScan("editor");

    UIManager manager{device, &assets};
    auto ownedPanel = std::make_unique<LucAiCanvasPanel>();
    auto* panel = ownedPanel.get();
    manager.SetRoot(std::move(ownedPanel));
    manager.SetLayoutSizeOverride(1280, 720);
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 1280.0f, 720.0f);
    panel->OnPostLayout();
    for (int i = 0; i < 200 && !panel->FindById("LucAiDragFrame:frame-1"_sid); ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        if (!panel->FindById("LucAiDragFrame:frame-1"_sid))
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    for (int i = 0; i < 6; ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        manager.Update(1.0f / 60.0f, /*interactive=*/true);
    }

    UIElement* dragHandle = panel->FindById("LucAiDragFrame:frame-1"_sid);
    ASSERT_NE(dragHandle, nullptr);
    UIElement* header = dragHandle->GetParent();
    ASSERT_NE(header, nullptr);
    UIElement* frame = header->GetParent();
    ASSERT_NE(frame, nullptr);

    // Drag handle spans the full header behind the vertically centered controls row.
    ASSERT_GE(header->GetChildren().size(), 2u);
    EXPECT_EQ(header->GetChildren().front().get(), dragHandle);
    UIElement* title = panel->FindById("LucAiFrameTitle:frame-1"_sid);
    ASSERT_NE(title, nullptr);
    EXPECT_TRUE(title->GetResolvedStyle().Visual.PointerEvents);

    EXPECT_NEAR(dragHandle->GetLayoutX(), header->GetLayoutX(), 1.0f);
    EXPECT_NEAR(dragHandle->GetLayoutY(), header->GetLayoutY(), 1.0f);
    EXPECT_NEAR(dragHandle->GetLayoutWidth(), header->GetLayoutWidth(), 1.0f);
    EXPECT_NEAR(dragHandle->GetLayoutHeight(), header->GetLayoutHeight(), 1.0f);
    EXPECT_NEAR(dragHandle->GetLayoutWidth(), frame->GetLayoutWidth() - 2.0f, 2.0f);
    EXPECT_TRUE(dragHandle->GetResolvedStyle().Visual.PointerEvents);
    EXPECT_EQ(dragHandle->GetResolvedStyle().Visual.Cursor, CursorStyle::Grab);

    const float headerCenterY = header->GetLayoutY() + header->GetLayoutHeight() * 0.5f;
    EXPECT_NEAR(title->GetLayoutY() + title->GetLayoutHeight() * 0.5f, headerCenterY, 2.0f);
    for (const char* idPrefix : {"LucAiSelectFrame:frame-1", "LucAiColorFrame:frame-1",
                                 "LucAiSendFrame:frame-1", "LucAiRenderFrame:frame-1",
                                 "LucAiRemoveFrame:frame-1"})
    {
        if (UIElement* btn = panel->FindById(HashStringId(idPrefix)))
            EXPECT_NEAR(btn->GetLayoutY() + btn->GetLayoutHeight() * 0.5f, headerCenterY, 2.0f) << idPrefix;
    }

    const float leftX = dragHandle->GetLayoutX() + 4.0f;
    const float centerX = dragHandle->GetLayoutX() + dragHandle->GetLayoutWidth() * 0.5f;
    const float rightX = dragHandle->GetLayoutX() + dragHandle->GetLayoutWidth() - 4.0f;
    const float probeY = headerCenterY;
    EXPECT_TRUE(dragHandle->ContainsPoint(leftX, probeY));
    EXPECT_TRUE(dragHandle->ContainsPoint(centerX, probeY));
    EXPECT_TRUE(dragHandle->ContainsPoint(rightX, probeY));

    // Verify four centered grip dots inside the draggable header bar.
    UIElement* gripDots = nullptr;
    for (const auto& child : dragHandle->GetChildren())
    {
        if (child && child->HasClass("lucai-frame-grip-dots"))
        {
            gripDots = child.get();
            break;
        }
    }
    ASSERT_NE(gripDots, nullptr);
    std::vector<const UIElement*> dots;
    for (const auto& child : gripDots->GetChildren())
    {
        if (child && child->HasClass("lucai-frame-grip-dot"))
            dots.push_back(child.get());
    }
    ASSERT_EQ(dots.size(), 4u);

    float minDotLeft = dots.front()->GetLayoutX();
    float maxDotRight = dots.front()->GetLayoutX() + dots.front()->GetLayoutWidth();
    const float firstDotCenterY = dots.front()->GetLayoutY() + dots.front()->GetLayoutHeight() * 0.5f;
    for (const UIElement* dot : dots)
    {
        EXPECT_GT(dot->GetLayoutWidth(), 0.0f);
        EXPECT_GT(dot->GetLayoutHeight(), 0.0f);
        minDotLeft = std::min(minDotLeft, dot->GetLayoutX());
        maxDotRight = std::max(maxDotRight, dot->GetLayoutX() + dot->GetLayoutWidth());
        const float dotCenterY = dot->GetLayoutY() + dot->GetLayoutHeight() * 0.5f;
        EXPECT_NEAR(dotCenterY, firstDotCenterY, 1.0f);
    }
    const float dotsCenterX = (minDotLeft + maxDotRight) * 0.5f;
    EXPECT_NEAR(dotsCenterX, centerX, 1.5f);
    EXPECT_NEAR(firstDotCenterY, dragHandle->GetLayoutY() + dragHandle->GetLayoutHeight() * 0.5f, 1.0f);

    // Dragging from left, center, and right of the header moves the grouped node.
    GraphCanvas* canvas = nullptr;
    for (UIElement* ancestor = dragHandle->GetParent(); ancestor && !canvas; ancestor = ancestor->GetParent())
        canvas = dynamic_cast<GraphCanvas*>(ancestor);
    ASSERT_NE(canvas, nullptr);
    ASSERT_NE(canvas->GetModel(), nullptr);
    const Graph::Node* modelNode = canvas->GetModel()->FindNode("prompt-input");
    ASSERT_NE(modelNode, nullptr);

    for (float startX : {leftX, centerX, rightX})
    {
        const float beforeX = modelNode->PositionX;
        UIEvent down{};
        down.Id = kEventMouseDown;
        down.Button = 0;
        down.X = startX;
        down.Y = probeY;
        down.Target = dragHandle;
        dragHandle->DispatchEvent(down);

        UIEvent move{};
        move.Id = kEventMouseMove;
        move.X = startX + 20.0f;
        move.Y = probeY;
        move.Target = dragHandle;
        dragHandle->DispatchEvent(move);

        UIEvent up{};
        up.Id = kEventMouseUp;
        up.Button = 0;
        up.X = startX + 20.0f;
        up.Y = probeY;
        up.Target = dragHandle;
        dragHandle->DispatchEvent(up);

        EXPECT_GT(modelNode->PositionX, beforeX);
    }
}

namespace
{
UIEvent PressNodeHeader(const GraphCanvas& canvas, const Graph::Node& node)
{
    float panX, panY, zoom;
    canvas.GetPanZoom(panX, panY, zoom);
    return UIEvent{.Id = kEventMouseDown,
                   .X = canvas.GetLayoutX() + panX + (node.PositionX + 60.f) * zoom,
                   .Y = canvas.GetLayoutY() + panY + (node.PositionY + 10.f) * zoom};
}

Mathematics::Rect FirstFrameRect(LucAiCanvasPanel& panel)
{
    Mathematics::Rect rect;
    auto* frame = panel.FindById("one"_sid);
    EXPECT_TRUE(frame && UI::Layout::TryGetAbsolutePosition(*frame, rect));
    return rect;
}

void DragNodeTo(LucAiCanvasPanel& panel, GraphCanvas& canvas, const char* id, float x, float y)
{
    auto& graph = *canvas.GetModel();
    const auto* node = graph.FindNode(id);
    ASSERT_NE(node, nullptr);
    const auto original = FirstFrameRect(panel);
    float panX, panY, zoom;
    canvas.GetPanZoom(panX, panY, zoom);
    auto event = PressNodeHeader(canvas, *node);
    canvas.DispatchEvent(event);
    event.Id = kEventMouseMove;
    event.X += 12.f; // Cross the threshold to start the drag.
    canvas.DispatchEvent(event);
    event.X += (x - node->PositionX) * zoom;
    event.Y += (y - node->PositionY) * zoom;
    canvas.DispatchEvent(event);
    EXPECT_EQ(FirstFrameRect(panel), original);
    event.Id = kEventMouseUp;
    canvas.DispatchEvent(event);
    panel.GetOwnerManager()->DrainDeferredActionsOnce();
    panel.Update();
    EXPECT_EQ(FirstFrameRect(panel), original);
    EXPECT_EQ(graph.Extensions[kFrames].AsObject().GetString("one"), "Shot one");
}
} // namespace

TEST(LucAiCanvasTests, DraggingNodesIntoAndOutOfFramesKeepsTheOriginalFrameEvenWhenEmpty)
{
    const TestUtils::ScopedTempDir workspace(TestUtils::MakeUniqueTempDirectory("lucai-frame-membership"));
    std::filesystem::create_directories(workspace.Path() / "Assets");
    UIRegistration::RegisterBuiltInControls();
    EngineCore& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
    {
        ApplicationConfig config{};
        config.AssetDirectory = (workspace.Path() / "Assets").string();
        config.WorkspaceDirectory = workspace.Path().string();
        config.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(config));
    }
    auto& assets = engine.GetAssetManager();
    AssetSourceDesc source;
    source.Alias = "editor";
    source.Root = ApplicationPaths::GetInstallAssetsRoot();
    assets.RegisterSource(source);
    assets.WaitForStartupScan("editor");

    UndoRedoService undo;
    UIManager manager{nullptr, &assets};
    auto owned = std::make_unique<LucAiCanvasPanel>();
    auto* panel = owned.get();
    panel->SetUndoRedoService(&undo);
    manager.SetRoot(std::move(owned));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.f, 0.f, 1600.f, 900.f);
    panel->OnPostLayout();
    GraphCanvas* canvas = nullptr;
    for (int attempt = 0; attempt < 200 && !canvas; ++attempt)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        if (auto* host = panel->FindById("LucAiGraphHost"_sid))
            for (const auto& child : host->GetChildren())
                if ((canvas = dynamic_cast<GraphCanvas*>(child.get())))
                    break;
        if (!canvas)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ASSERT_NE(canvas, nullptr);
    auto& graph = *canvas->GetModel();
    graph.Nodes = {Generator("first"), Generator("second"), Generator("third")};
    graph.Links.clear();
    graph.Extensions.clear();
    graph.Nodes[0].PositionX = 100.f;
    graph.Nodes[1].PositionX = 800.f;
    graph.Nodes[2].PositionX = 1200.f;
    for (auto& node : graph.Nodes)
        node.PositionY = 100.f;
    graph.Nodes[0].Parameters[kFrame] = "one";
    graph.Nodes[2].Parameters[kFrame] = "two";
    graph.Extensions[kFrames].AsObject()["one"] = "Shot one";
    graph.Extensions[kFrames].AsObject()["two"] = "Shot two";
    graph.Extensions["frameWidth:one"] = 600.f;
    graph.Extensions["frameHeight:one"] = 600.f;
    graph.Extensions["frameHeight:two"] = 600.f;
    canvas->ReconcileStateWithModel();
    UILayoutAccess::SetLastLayoutRect(*canvas, 10.f, 20.f, 1500.f, 800.f);
    canvas->SetPanZoom(32.f, 44.f, 0.75f);
    auto select = PressNodeHeader(*canvas, graph.Nodes.front());
    canvas->DispatchEvent(select);
    select.Id = kEventMouseUp;
    canvas->DispatchEvent(select);
    panel->Update();

    const auto original = FirstFrameRect(*panel);
    ASSERT_FALSE(original.IsEmpty());
    DragNodeTo(*panel, *canvas, "second", 420.f, 420.f);
    ASSERT_EQ(Parameter(*graph.FindNode("second"), kFrame), "one");
    EXPECT_EQ(undo.GetUndoCount(), 1u);
    undo.Undo();
    panel->Update();
    EXPECT_TRUE(Parameter(*graph.FindNode("second"), kFrame).empty());
    EXPECT_EQ(graph.FindNode("second")->PositionX, 800.f);
    undo.Redo();
    panel->Update();
    EXPECT_EQ(Parameter(*graph.FindNode("second"), kFrame), "one");
    EXPECT_EQ(FirstFrameRect(*panel), original);
    DragNodeTo(*panel, *canvas, "first", 800.f, 100.f);
    EXPECT_TRUE(Parameter(*graph.FindNode("first"), kFrame).empty());
    DragNodeTo(*panel, *canvas, "second", 1200.f, 420.f);
    EXPECT_EQ(Parameter(*graph.FindNode("second"), kFrame), "two");
    DragNodeTo(*panel, *canvas, "first", 200.f, 200.f);
    EXPECT_EQ(Parameter(*graph.FindNode("first"), kFrame), "one");
    EXPECT_EQ(undo.GetUndoCount(), 4u);

    canvas->SetSelectedNodeIds({"second", "third"});
    DragNodeTo(*panel, *canvas, "third", 520.f, 100.f);
    EXPECT_EQ(Parameter(*graph.FindNode("second"), kFrame), "one");
    EXPECT_EQ(Parameter(*graph.FindNode("third"), kFrame), "one");
    EXPECT_EQ(FirstFrameRect(*panel), original);
    EXPECT_EQ(undo.GetUndoCount(), 5u);
    undo.Undo();
    EXPECT_EQ(Parameter(*graph.FindNode("second"), kFrame), "two");
    EXPECT_EQ(Parameter(*graph.FindNode("third"), kFrame), "two");
}

TEST(LucAiCanvasTests, LocalQwenImagePlansWithoutACloudBackendAndCarriesStepsAndLora)
{
    auto graph = Workflow();
    auto* defaultNode = graph.FindNode("base");
    ASSERT_NE(defaultNode, nullptr);
    const auto cloudRun = PlanRun(graph, "base");
    ASSERT_TRUE(cloudRun.Error.empty()) << cloudRun.Error;
    ASSERT_EQ(cloudRun.Tasks.size(), 1u);
    EXPECT_FALSE(cloudRun.Tasks[0].LocalImage);

    defaultNode->Parameters[kResult] = "Assets/Generated/Base.png";
    auto* localNode = graph.FindNode("variant-a");
    ASSERT_NE(localNode, nullptr);
    localNode->Parameters[kImageBackend] = kLocalImageBackend;
    localNode->Parameters[kImageSteps] = "16";
    localNode->Parameters[kImageLoraPath] = " /tmp/style.safetensors ";
    localNode->Parameters[kImageLoraScale] = "0.8";
    const auto localRun = PlanRun(graph, "variant-a");
    ASSERT_TRUE(localRun.Error.empty()) << localRun.Error;
    ASSERT_EQ(localRun.Tasks.size(), 1u);
    EXPECT_TRUE(localRun.Tasks[0].LocalImage);
    EXPECT_EQ(localRun.Tasks[0].Reference, "Assets/Generated/Base.png");
    EXPECT_EQ(localRun.Tasks[0].AspectRatio, "16:9");
    EXPECT_EQ(localRun.Tasks[0].Steps, 16);
    EXPECT_EQ(localRun.Tasks[0].LoraPath, "/tmp/style.safetensors");
    EXPECT_FLOAT_EQ(localRun.Tasks[0].LoraScale, 0.8f);

    localNode->Parameters[kImageSteps] = "999";
    localNode->Parameters[kImageLoraScale] = "9.5";
    const auto clampedRun = PlanRun(graph, "variant-a");
    ASSERT_TRUE(clampedRun.Error.empty()) << clampedRun.Error;
    EXPECT_EQ(clampedRun.Tasks[0].Steps, kDefaultLocalImageSteps);
    EXPECT_FLOAT_EQ(clampedRun.Tasks[0].LoraScale, 1.0f);
}

TEST(LucAiCanvasTests, LocalQwenImageSizesMatchAllBoardRatiosOnModelGrid)
{
    for (const char* ratio : {"1:1", "3:2", "2:3", "4:3", "3:4", "16:9", "9:16", "unknown"})
    {
        const auto size = PlanLocalImageSize(ratio);
        EXPECT_GT(size.Width, 0);
        EXPECT_GT(size.Height, 0);
        EXPECT_EQ(size.Width % 32, 0);
        EXPECT_EQ(size.Height % 32, 0);
    }
    const auto wide = PlanLocalImageSize("16:9");
    EXPECT_EQ(wide.Width, 1344);
    EXPECT_EQ(wide.Height, 768);
}

TEST(LucAiCanvasTests, FindLocalImageModelSelectsReadyLocalQwenImageAndHonorsOverride)
{
    constexpr char kModels[] = R"({
      "data": [
        {"id": "remote/Qwen-Image-2.1", "state": "remote", "capabilities": ["image"]},
        {"id": "ddalcu/MiniMax-H3-FL2VA-MLX-Serve-8bit", "state": "ready", "capabilities": ["video"]},
        {"id": "ddalcu/Flux-2-MLX-Serve-8bit", "state": "ready", "capabilities": ["image"]},
        {"id": "ddalcu/Qwen-Image-2.1-MLX-Serve-4bit", "state": "unloaded", "capabilities": ["image"]},
        {"id": "ddalcu/Qwen-Image-2.1-MLX-Serve-8bit", "state": "ready", "capabilities": ["image"]}
      ]
    })";
    EXPECT_EQ(FindLocalImageModel(kModels), "ddalcu/Qwen-Image-2.1-MLX-Serve-8bit");
    EXPECT_EQ(FindLocalImageModel(kModels, "ddalcu/Qwen-Image-2.1-MLX-Serve-4bit"),
              "ddalcu/Qwen-Image-2.1-MLX-Serve-4bit");
    EXPECT_TRUE(FindLocalImageModel(kModels, "ddalcu/Missing-Qwen-Image").empty());
    EXPECT_TRUE(FindLocalImageModel("not json").empty());
}

TEST(LucAiCanvasTests, SaveLocalImageResponseDecodesPngAndRejectsInvalidPayloads)
{
    const TestUtils::ScopedTempDir project(TestUtils::MakeUniqueTempDirectory("local-qwen-save"));
    const std::string valid = std::string(R"({"data":[{"b64_json":")") + kPngImage + R"("}]})";
    const auto saved = SaveLocalImageResponse(valid, project.Path());
    ASSERT_TRUE(saved.Error.empty()) << saved.Error;
    EXPECT_EQ(saved.File.parent_path(), "Assets/LucAI/Generated");
    EXPECT_EQ(saved.File.extension(), ".png");
    const auto expected = Base64Decode(kPngImage);
    ASSERT_TRUE(expected);
    std::string actual;
    ASSERT_TRUE(ReadFileTextShared(project.Path() / saved.File, actual));
    EXPECT_EQ(actual, std::string(expected->begin(), expected->end()));

    EXPECT_FALSE(SaveLocalImageResponse("{}", project.Path()).Error.empty());
    EXPECT_FALSE(SaveLocalImageResponse(R"({"data":[{"b64_json":"not-base64!!!"}]})", project.Path()).Error.empty());
}

TEST(LucAiCanvasTests, LocalQwenImageRefusesMissingLoraAndHonorsCancel)
{
    const TestUtils::ScopedTempDir project(TestUtils::MakeUniqueTempDirectory("local-qwen-cancel"));
    GenerationTask task;
    task.LocalImage = true;
    task.Prompt = "Sunlit mountain trail";
    std::atomic<bool> cancel{true};
    const auto stopped = GenerateLocalCanvasImage(task, project.Path(), cancel);
    EXPECT_EQ(stopped.Error, "Stopped.");

#if defined(__APPLE__) && defined(__aarch64__)
    cancel.store(false);
    task.LoraPath = "/nonexistent/missing-adapter.safetensors";
    const auto missing = GenerateLocalCanvasImage(task, project.Path(), cancel);
    EXPECT_FALSE(missing.Error.empty());
    EXPECT_NE(missing.Error.find(".safetensors"), std::string::npos);

    const auto wrongExt = project.Path() / "adapter.bin";
    ASSERT_TRUE(FileSystem::ReplaceFileContents(wrongExt, "x"));
    task.LoraPath = wrongExt.string();
    const auto badExt = GenerateLocalCanvasImage(task, project.Path(), cancel);
    EXPECT_FALSE(badExt.Error.empty());
    EXPECT_NE(badExt.Error.find(".safetensors"), std::string::npos);
#endif
}

TEST(LucAiCanvasTests, LocalQwenImageResolutionsScaleAllRatiosOnModelGrid)
{
    for (const char* ratio : {"1:1", "3:2", "2:3", "4:3", "3:4", "16:9", "9:16"})
    {
        const auto compact = PlanLocalImageSize(ratio, "Compact");
        const auto standard = PlanLocalImageSize(ratio, "Standard");
        const auto large = PlanLocalImageSize(ratio, "Large");
        const auto twoK = PlanLocalImageSize(ratio, "2K");
        for (const auto& size : {compact, standard, large, twoK})
        {
            EXPECT_EQ(size.Width % 32, 0);
            EXPECT_EQ(size.Height % 32, 0);
        }
        EXPECT_LT(compact.Width * compact.Height, standard.Width * standard.Height);
        EXPECT_LT(standard.Width * standard.Height, large.Width * large.Height);
        EXPECT_LT(large.Width * large.Height, twoK.Width * twoK.Height);
    }

    auto graph = Workflow();
    auto* base = graph.FindNode("base");
    ASSERT_NE(base, nullptr);
    base->Parameters[kResult] = "Assets/Generated/Base.png";
    auto* gen = graph.FindNode("variant-a");
    ASSERT_NE(gen, nullptr);
    gen->Parameters[kImageResolution] = "2K";
    const auto run = PlanRun(graph, "variant-a");
    ASSERT_TRUE(run.Error.empty()) << run.Error;
    ASSERT_EQ(run.Tasks.size(), 1u);
    EXPECT_EQ(run.Tasks[0].Resolution, "2K");
}

TEST(LucAiCanvasTests, ReferenceNodeShowsDropZoneAndOutputNodeShowsResolution)
{
    const TestUtils::ScopedTempDir project(TestUtils::MakeUniqueTempDirectory("lucai-node-ux"));
    UIRegistration::RegisterBuiltInControls();
    AssetManager assets;
    ASSERT_TRUE(assets.Initialize(project.Path() / "Assets", nullptr,
                                  project.Path() / "assets.assetdb", project.Path() / "Cache"));
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    ASSERT_TRUE(assets.RegisterSource(editorSource));
    assets.WaitForStartupScan("editor");

    UIManager manager{nullptr, &assets};
    manager.SetRoot(std::make_unique<UIElement>());

    std::string requested;
    NodeRunState state;
    auto widget = std::make_unique<LucAiGraphNode>(
        BoardLayout(&manager), project.Path(),
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&) {},
        [&requested](const std::string& id) { requested = id; },
        [](const std::string&, TextResizePhase, Mathematics::Vector2) { return false; },
        nullptr, [&state](const std::string&) { return state; });
    auto* nodeWidget = widget.get();
    manager.GetRootElement()->AddChild(std::move(widget));

    const GraphNodeVisualState visual{};
    auto refNode = Node("ref-1", kReference, {{kImagePort, Graph::PortDirection::Out, "image", {}, {}}});
    nodeWidget->BindModel(refNode, kGraphKind, visual);
    EXPECT_NE(nodeWidget->FindById("LucAiReferenceDropZone:ref-1"_sid), nullptr);
    auto* browse = nodeWidget->FindById<Button>("LucAiBrowseReference:ref-1"_sid).Get();
    ASSERT_NE(browse, nullptr);
    EXPECT_EQ(browse->GetText(), "Browse");
    browse->TriggerClick();
    EXPECT_EQ(requested, "ref-1");

    refNode.Id = "ref-2";
    nodeWidget->BindModel(refNode, kGraphKind, visual);
    EXPECT_EQ(nodeWidget->FindById("LucAiBrowseReference:ref-1"_sid), nullptr);
    browse = nodeWidget->FindById<Button>("LucAiBrowseReference:ref-2"_sid).Get();
    ASSERT_NE(browse, nullptr);
    browse->TriggerClick();
    EXPECT_EQ(requested, "ref-2");
    state.AnyRunning = true;
    nodeWidget->BindModel(refNode, kGraphKind, visual);
    browse = nodeWidget->FindById<Button>("LucAiBrowseReference:ref-2"_sid).Get();
    ASSERT_NE(browse, nullptr);
    EXPECT_FALSE(browse->IsEnabled());
    state.AnyRunning = false;
    const std::filesystem::path editorAssets =
        std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
        "Apps/Editor/Assets/UI/panels/LucAiCanvas";
    std::ifstream layoutStream(editorAssets / "LucAiCanvas.uxml");
    ASSERT_TRUE(layoutStream.is_open());
    const std::string layoutXml{std::istreambuf_iterator<char>(layoutStream), std::istreambuf_iterator<char>()};
    std::ifstream styleStream(editorAssets / "LucAiCanvas.css");
    ASSERT_TRUE(styleStream.is_open());
    const std::string styleCss{std::istreambuf_iterator<char>(styleStream), std::istreambuf_iterator<char>()};
    EXPECT_NE(layoutXml.find("id=\"LucAiInspectorReferenceDropZone\""), std::string::npos);
    EXPECT_NE(styleCss.find("--lucai-preview-background: var(--ui_color_bg_field);"), std::string::npos);

    const auto mediaPath = project.Path() / "Assets/LucAI/Generated/sample.png";
    std::filesystem::create_directories(mediaPath.parent_path());
    const auto png = Base64Decode(kPngImage);
    ASSERT_TRUE(png);
    ASSERT_TRUE(FileSystem::ReplaceFileContents(mediaPath, std::string(png->begin(), png->end())));

    refNode.Parameters[kFile] = "Assets/LucAI/Generated/sample.png";
    nodeWidget->BindModel(refNode, kGraphKind, visual);
    EXPECT_EQ(nodeWidget->FindById("LucAiBrowseReference:ref-2"_sid), nullptr);

    auto genNode = Generator("gen-res");
    RecordOutputTake(genNode, "Assets/LucAI/Generated/sample.png");
    nodeWidget->BindModel(genNode, kGraphKind, visual);
    auto* resLabel = nodeWidget->FindById<Label>("Resolution"_sid).Get();
    ASSERT_NE(resLabel, nullptr);
    EXPECT_EQ(resLabel->GetText(), "1 × 1");
    EXPECT_FALSE(resLabel->HasClass("hidden"));
}

TEST(LucAiCanvasTests, PromptScrollConsumesWheelBeforeCanvasZoom)
{
    const TestUtils::ScopedTempDir project(TestUtils::MakeUniqueTempDirectory("lucai-prompt-scroll"));
    UIRegistration::RegisterBuiltInControls();
    AssetManager assets;
    ASSERT_TRUE(assets.Initialize(project.Path() / "Assets", nullptr,
                                  project.Path() / "assets.assetdb", project.Path() / "Cache"));
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    ASSERT_TRUE(assets.RegisterSource(editorSource));
    assets.WaitForStartupScan("editor");

    UIManager manager{nullptr, &assets};
    auto canvas = std::make_unique<GraphCanvas>(nullptr);
    auto* canvasPtr = canvas.get();
    manager.SetRoot(std::move(canvas));

    auto widget = std::make_unique<LucAiGraphNode>(
        BoardLayout(&manager), project.Path(),
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&) {},
        [](const std::string&) {},
        [](const std::string&, TextResizePhase, Mathematics::Vector2) { return false; });
    auto* nodeWidget = widget.get();
    canvasPtr->AddChild(std::move(widget));

    auto prompt = Node("prompt-1", kPrompt, {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}});
    nodeWidget->BindModel(prompt, kGraphKind, {});
    auto* scroll = nodeWidget->FindById("LucAiNodePromptScroll:prompt-1"_sid);
    ASSERT_NE(scroll, nullptr);

    float panX = 0.0f, panY = 0.0f, zoomBefore = 1.0f, zoomAfter = 1.0f;
    canvasPtr->GetPanZoom(panX, panY, zoomBefore);
    UIEvent wheel{};
    wheel.Id = kEventScroll;
    wheel.Target = scroll;
    wheel.CurrentTarget = scroll;
    wheel.ScrollY = 1.0f;
    scroll->DispatchEvent(wheel);
    EXPECT_TRUE(wheel.Handled);
    canvasPtr->GetPanZoom(panX, panY, zoomAfter);
    EXPECT_FLOAT_EQ(zoomAfter, zoomBefore);
}

TEST(LucAiCanvasTests, NewNodeGridPlacementKeepsMarginAndNeverOverlaps)
{
    Graph::Model model;
    model.Nodes.push_back({.Id = "a", .TypeId = kGenerate, .PositionX = 0.0f, .PositionY = 0.0f});
    const Graph::Node candidate{.Id = "b", .TypeId = kGenerate};
    auto getW = [](const Graph::Node&) { return 200.0f; };
    auto getH = [](const Graph::Node&) { return 100.0f; };

    Mathematics::Vector2 placed;
    GraphNodeOverlap::FindNearestNonOverlappingPosition(
        model, candidate, Mathematics::Vector2(200.0f, 0.0f), {}, placed, getW, getH, /*requireMargin=*/true);
    EXPECT_FLOAT_EQ(std::fmod(placed.x, GraphNodeMetrics::kGridSizeGraph), 0.0f);
    EXPECT_FLOAT_EQ(std::fmod(placed.y, GraphNodeMetrics::kGridSizeGraph), 0.0f);
    EXPECT_FALSE(GraphNodeOverlap::WouldOverlapAny(
        model, candidate, placed, {}, getW, getH, GraphNodeMetrics::kGridSizeGraph));
}

TEST(LucAiCanvasTests, DiscoverLocalImageLorasFindsQwenAdaptersAndSkipsBaseWeightsAndVideoLoras)
{
    const TestUtils::ScopedTempDir root(TestUtils::MakeUniqueTempDirectory("lucai-lora-discovery"));
    const auto project = root.Path() / "project";
    const auto home = root.Path() / "home";
    const auto custom = root.Path() / "custom";
    const auto projectLoras = project / "Assets" / "LoRAs";
    const auto qwenPackA = home / "Models" / "Packs" / "qwen-image-2.1" / "100" / "200";
    const auto qwenPackB = home / "Models" / "Packs" / "qwen-image-2.1" / "100" / "201";
    const auto h3Pack = home / "Models" / "Packs" / "h3" / "300" / "400";
    std::filesystem::create_directories(projectLoras);
    std::filesystem::create_directories(custom);
    std::filesystem::create_directories(qwenPackA);
    std::filesystem::create_directories(qwenPackB);
    std::filesystem::create_directories(h3Pack);

    ASSERT_TRUE(FileSystem::ReplaceFileContents(projectLoras / "AlphaStyle.safetensors", "x"));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(projectLoras / "transformer.safetensors", "x"));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(custom / "Shared.safetensors", "x"));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(custom / "model-00001.safetensors", "x"));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(custom / "turbo_lora.safetensors", "x"));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(qwenPackA / "Shared.safetensors", "x"));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(qwenPackB / "BetaEdit.safetensors", "x"));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(h3Pack / "VideoOnly.safetensors", "x"));

    const auto found = DiscoverLocalImageLoras(project, custom, home);
    ASSERT_EQ(found.size(), 4u);
    EXPECT_EQ(found[0].Label, "AlphaStyle");
    EXPECT_EQ(found[1].Label, "BetaEdit");
    EXPECT_EQ(found[2].Label, "Shared (200)");
    EXPECT_EQ(found[3].Label, "Shared (custom)");
}

TEST(LucAiCanvasTests, NewBoardStartsAtUnitZoomAndSavesWireStyleSeparatelyFromVisibility)
{
    const TestUtils::ScopedTempDir workspace(TestUtils::MakeUniqueTempDirectory("lucai-default-zoom"));
    std::filesystem::create_directories(workspace.Path() / "Assets");
    std::filesystem::create_directories(workspace.Path() / ".Editor");

    UIRegistration::RegisterBuiltInControls();
    EngineCore& engine = EngineCore::GetInstance();
    const bool initializedHere = !engine.IsInitialized();
    if (initializedHere)
    {
        ApplicationConfig config{};
        config.AssetDirectory = (workspace.Path() / "Assets").string();
        config.WorkspaceDirectory = workspace.Path().string();
        config.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(config));
    }

    const auto editorRoot = GetCurrentEditorProjectPaths().projectEditorRoot;
    std::filesystem::create_directories(editorRoot);
    const auto workflowPath = editorRoot / "LucAiCanvas.graph";

    struct WorkflowRestore
    {
        std::filesystem::path Path;
        bool HadOriginal = false;
        std::string OriginalContent;
        ~WorkflowRestore()
        {
            if (HadOriginal)
                (void)FileSystem::ReplaceFileContents(Path, OriginalContent);
            else
            {
                std::error_code ec;
                std::filesystem::remove(Path, ec);
            }
        }
    } restore{workflowPath};

    std::error_code error;
    if (std::filesystem::exists(workflowPath, error) && !error)
    {
        std::ifstream in(workflowPath, std::ios::binary);
        restore.OriginalContent.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        restore.HadOriginal = true;
        std::filesystem::remove(workflowPath, error);
    }

    AssetManager& assets = engine.GetAssetManager();
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    assets.RegisterSource(editorSource);
    assets.WaitForStartupScan("editor");

    UndoRedoService undo;
    UIManager manager{nullptr, &assets};
    auto ownedPanel = std::make_unique<LucAiCanvasPanel>();
    auto* panel = ownedPanel.get();
    panel->SetUndoRedoService(&undo);
    manager.SetRoot(std::move(ownedPanel));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 1280.0f, 720.0f);
    panel->OnPostLayout();

    auto findCanvas = [panel]() -> GraphCanvas* {
        UIElement* host = panel->FindById("LucAiGraphHost"_sid);
        if (!host)
            return nullptr;
        for (const auto& child : host->GetChildren())
        {
            if (auto* c = dynamic_cast<GraphCanvas*>(child.get()))
                return c;
        }
        return nullptr;
    };

    GraphCanvas* canvas = nullptr;
    for (int i = 0; i < 200 && !(canvas = findCanvas()); ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        if (!findCanvas())
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ASSERT_NE(canvas, nullptr);

    float panX = 0.0f;
    float panY = 0.0f;
    float zoom = 0.0f;
    canvas->GetPanZoom(panX, panY, zoom);
    EXPECT_FLOAT_EQ(zoom, 1.0f);

    auto* style = panel->FindById<Dropdown>("LucAiWireStyle"_sid).Get();
    auto* wires = panel->FindById<Button>("LucAiWires"_sid).Get();
    auto* save = panel->FindById<Button>("LucAiSave"_sid).Get();
    auto* sharedBoard = panel->FindById<Button>("LucAiSharedBoard"_sid).Get();
    auto* privateBoard = panel->FindById<Button>("LucAiPrivateBoard"_sid).Get();
    ASSERT_NE(style, nullptr);
    ASSERT_NE(wires, nullptr);
    ASSERT_NE(save, nullptr);
    ASSERT_NE(sharedBoard, nullptr);
    ASSERT_NE(privateBoard, nullptr);
    ASSERT_EQ(canvas->GetModel()->Links.size(), 1u);
    const auto link = canvas->GetModel()->Links.front().Id;
    canvas->SetSelectedLinkId(link);
    EXPECT_EQ(canvas->GetWireStyle(), GraphCanvas::WireStyle::Curved);
    EXPECT_EQ(style->GetSelectedValue(), "Curved");
    EXPECT_FALSE(undo.CanUndo());

    style->SetSelectedValue("Straight");
    EXPECT_EQ(canvas->GetWireStyle(), GraphCanvas::WireStyle::Straight);
    EXPECT_EQ(canvas->GetSelectedLinkId(), link);
    EXPECT_EQ(undo.GetUndoCount(), 1u);
    undo.Undo();
    EXPECT_EQ(canvas->GetWireStyle(), GraphCanvas::WireStyle::Curved);
    EXPECT_EQ(style->GetSelectedValue(), "Curved");
    undo.Redo();
    EXPECT_EQ(canvas->GetWireStyle(), GraphCanvas::WireStyle::Straight);
    EXPECT_EQ(style->GetSelectedValue(), "Straight");

    wires->TriggerClick();
    manager.DrainDeferredActionsOnce();
    EXPECT_TRUE(canvas->HasClass("graph-hide-wires"));
    EXPECT_TRUE(canvas->GetSelectedLinkId().empty());
    EXPECT_EQ(canvas->GetWireStyle(), GraphCanvas::WireStyle::Straight);
    save->TriggerClick();
    manager.DrainDeferredActionsOnce();
    std::string saved;
    Graph::Model restored;
    ASSERT_TRUE(ReadFileTextShared(workflowPath, saved));
    ASSERT_TRUE(Graph::FromJson(saved, restored));
    EXPECT_EQ(restored.Extensions.GetString("wireStyle"), "Straight");
    EXPECT_TRUE(restored.Extensions.GetBool("hideWires"));
    EXPECT_EQ(restored.Links.size(), 1u);

    sharedBoard->TriggerClick();
    manager.DrainDeferredActionsOnce();
    ASSERT_TRUE(sharedBoard->HasClass("lucai-view-active"));
    restored.Extensions.clear();
    restored.Extensions["straightWires"] = true;
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workflowPath, Graph::ToJson(restored)));
    privateBoard->TriggerClick();
    manager.DrainDeferredActionsOnce();
    EXPECT_EQ(canvas->GetWireStyle(), GraphCanvas::WireStyle::Straight);
    EXPECT_EQ(style->GetSelectedValue(), "Straight");
    EXPECT_FALSE(canvas->HasClass("graph-hide-wires"));

    canvas->SetSelectedLinkId(link);
    const auto edits = undo.GetUndoCount();
    style->SetSelectedValue("Orthogonal");
    EXPECT_EQ(style->GetSelectedLabel(), "Right Angle");
    EXPECT_EQ(canvas->GetWireStyle(), GraphCanvas::WireStyle::Orthogonal);
    EXPECT_EQ(canvas->GetSelectedLinkId(), link);
    style->SetSelectedValue("Orthogonal");
    EXPECT_EQ(undo.GetUndoCount(), edits + 1);
    undo.Undo();
    EXPECT_EQ(canvas->GetWireStyle(), GraphCanvas::WireStyle::Straight);
    EXPECT_EQ(style->GetSelectedValue(), "Straight");
    undo.Redo();
    EXPECT_EQ(canvas->GetWireStyle(), GraphCanvas::WireStyle::Orthogonal);
    EXPECT_EQ(style->GetSelectedValue(), "Orthogonal");

    wires->TriggerClick();
    manager.DrainDeferredActionsOnce();
    save->TriggerClick();
    manager.DrainDeferredActionsOnce();
    ASSERT_TRUE(ReadFileTextShared(workflowPath, saved));
    ASSERT_TRUE(Graph::FromJson(saved, restored));
    EXPECT_EQ(restored.Extensions.GetString("wireStyle"), "Orthogonal");
    EXPECT_FALSE(restored.Extensions.contains("straightWires"));
    EXPECT_TRUE(restored.Extensions.GetBool("hideWires"));
    ASSERT_EQ(restored.Links.size(), 1u);
    EXPECT_EQ(restored.Links.front().Id, link);
    sharedBoard->TriggerClick();
    manager.DrainDeferredActionsOnce();
    ASSERT_TRUE(sharedBoard->HasClass("lucai-view-active"));
    privateBoard->TriggerClick();
    manager.DrainDeferredActionsOnce();
    EXPECT_TRUE(canvas->HasClass("graph-hide-wires"));
    EXPECT_EQ(canvas->GetWireStyle(), GraphCanvas::WireStyle::Orthogonal);
    EXPECT_EQ(style->GetSelectedValue(), "Orthogonal");

    style->SetSelectedValue("Curved");
    EXPECT_TRUE(canvas->HasClass("graph-hide-wires"));
    wires->TriggerClick();
    manager.DrainDeferredActionsOnce();
    EXPECT_FALSE(canvas->HasClass("graph-hide-wires"));
    EXPECT_EQ(canvas->GetWireStyle(), GraphCanvas::WireStyle::Curved);
}

TEST(LucAiCanvasTests, NodeRenderSwitchesToPauseAndStopWhileRunning)
{
    const TestUtils::ScopedTempDir project(TestUtils::MakeUniqueTempDirectory("lucai-node-run-controls"));
    UIRegistration::RegisterBuiltInControls();
    AssetManager assets;
    ASSERT_TRUE(assets.Initialize(project.Path() / "Assets", nullptr,
                                  project.Path() / "assets.assetdb", project.Path() / "Cache"));
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    ASSERT_TRUE(assets.RegisterSource(editorSource));
    assets.WaitForStartupScan("editor");

    UIManager manager{nullptr, &assets};
    NodeRunState state{};
    int pauses = 0;
    int stops = 0;
    auto widget = std::make_unique<LucAiGraphNode>(
        BoardLayout(&manager), project.Path(),
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&) {},
        [](const std::string&) {},
        [](const std::string&, TextResizePhase, Mathematics::Vector2) { return false; },
        nullptr,
        [&state](const std::string&) { return state; },
        [&pauses] { ++pauses; },
        [&stops] { ++stops; });
    auto* nodeWidget = widget.get();
    manager.SetRoot(std::move(widget));

    auto gen = Node("gen-1", kGenerate, {
        {kPromptPort, Graph::PortDirection::In, "prompt", {}, {}},
        {kImagePort, Graph::PortDirection::Out, "image", {}, {}}
    });

    auto click = [](UIElement* element) {
        auto* btn = dynamic_cast<Button*>(element);
        ASSERT_NE(btn, nullptr);
        btn->TriggerClick();
    };

    // Idle: Render visible and enabled; Pause/Stop hidden.
    nodeWidget->BindModel(gen, kGraphKind, {});
    auto* render = nodeWidget->FindById<Button>("LucAiRender:gen-1"_sid).Get();
    auto* pause = nodeWidget->FindById<Button>("LucAiNodePause:gen-1"_sid).Get();
    auto* stop = nodeWidget->FindById<Button>("LucAiNodeStop:gen-1"_sid).Get();
    ASSERT_NE(render, nullptr);
    ASSERT_NE(pause, nullptr);
    ASSERT_NE(stop, nullptr);
    EXPECT_FALSE(render->HasClass("hidden"));
    EXPECT_TRUE(render->IsEnabled());
    EXPECT_TRUE(pause->HasClass("hidden"));
    EXPECT_TRUE(stop->HasClass("hidden"));

    // Active running: Render hidden; Pause and Stop visible and clickable.
    state = {.AnyRunning = true, .NodeActive = true, .Paused = false, .Stopping = false};
    nodeWidget->BindModel(gen, kGraphKind, {});
    render = nodeWidget->FindById<Button>("LucAiRender:gen-1"_sid).Get();
    pause = nodeWidget->FindById<Button>("LucAiNodePause:gen-1"_sid).Get();
    stop = nodeWidget->FindById<Button>("LucAiNodeStop:gen-1"_sid).Get();
    ASSERT_NE(render, nullptr);
    ASSERT_NE(pause, nullptr);
    ASSERT_NE(stop, nullptr);
    EXPECT_TRUE(render->HasClass("hidden"));
    EXPECT_FALSE(pause->HasClass("hidden"));
    EXPECT_EQ(pause->GetText(), "Pause");
    EXPECT_FALSE(stop->HasClass("hidden"));
    EXPECT_EQ(stop->GetText(), "Stop");
    EXPECT_TRUE(stop->IsEnabled());
    click(pause);
    EXPECT_EQ(pauses, 1);

    // Paused: Pause switches to Resume.
    state.Paused = true;
    nodeWidget->BindModel(gen, kGraphKind, {});
    pause = nodeWidget->FindById<Button>("LucAiNodePause:gen-1"_sid).Get();
    ASSERT_NE(pause, nullptr);
    EXPECT_FALSE(pause->HasClass("hidden"));
    EXPECT_EQ(pause->GetText(), "Resume");

    // Stopping: Pause hidden; Stop disabled with "Stopping…".
    state.Stopping = true;
    nodeWidget->BindModel(gen, kGraphKind, {});
    pause = nodeWidget->FindById<Button>("LucAiNodePause:gen-1"_sid).Get();
    stop = nodeWidget->FindById<Button>("LucAiNodeStop:gen-1"_sid).Get();
    ASSERT_NE(pause, nullptr);
    ASSERT_NE(stop, nullptr);
    EXPECT_TRUE(pause->HasClass("hidden"));
    EXPECT_FALSE(stop->HasClass("hidden"));
    EXPECT_EQ(stop->GetText(), "Stopping…");
    EXPECT_FALSE(stop->IsEnabled());

    // Inactive node while another node runs: Render visible but disabled.
    state = {.AnyRunning = true, .NodeActive = false, .Paused = false, .Stopping = false};
    nodeWidget->BindModel(gen, kGraphKind, {});
    render = nodeWidget->FindById<Button>("LucAiRender:gen-1"_sid).Get();
    pause = nodeWidget->FindById<Button>("LucAiNodePause:gen-1"_sid).Get();
    stop = nodeWidget->FindById<Button>("LucAiNodeStop:gen-1"_sid).Get();
    ASSERT_NE(render, nullptr);
    ASSERT_NE(pause, nullptr);
    ASSERT_NE(stop, nullptr);
    EXPECT_FALSE(render->HasClass("hidden"));
    EXPECT_FALSE(render->IsEnabled());
    EXPECT_TRUE(pause->HasClass("hidden"));
    EXPECT_TRUE(stop->HasClass("hidden"));

    // Restore active state to verify Stop click callback fires.
    state = {.AnyRunning = true, .NodeActive = true, .Paused = false, .Stopping = false};
    nodeWidget->BindModel(gen, kGraphKind, {});
    stop = nodeWidget->FindById<Button>("LucAiNodeStop:gen-1"_sid).Get();
    click(stop);
    EXPECT_EQ(stops, 1);

    // Back to idle: Render visible and enabled again.
    state = {};
    nodeWidget->BindModel(gen, kGraphKind, {});
    render = nodeWidget->FindById<Button>("LucAiRender:gen-1"_sid).Get();
    ASSERT_NE(render, nullptr);
    EXPECT_FALSE(render->HasClass("hidden"));
    EXPECT_TRUE(render->IsEnabled());
}

TEST(LucAiCanvasTests, GraphCanvasReadOnlyBlocksMutationWhileAllowingChildButtonClicks)
{
    UIRegistration::RegisterBuiltInControls();
    Graph::Model model;
    model.KindId = kGraphKind;
    model.Nodes.push_back(Node("n1", kGenerate, {{kImagePort, Graph::PortDirection::Out, "image", {}, {}}}));
    model.Nodes.push_back(Node("n2", kGenerate, {{kPromptPort, Graph::PortDirection::In, "prompt", {}, {}}}));
    model.Links.push_back({"l1", "n1", kImagePort, "n2", kPromptPort, {}});

    GraphCanvas canvas(nullptr);
    canvas.SetModel(&model);
    canvas.SetSelectedNodeId("n1");
    canvas.SetSelectedLinkId("l1");
    canvas.SetReadOnly(true);
    EXPECT_TRUE(canvas.IsReadOnly());

    canvas.DeleteSelectedNodes();
    canvas.DeleteSelectedLink();
    canvas.FlushDeferredModelMutation();
    EXPECT_EQ(model.Nodes.size(), 2u);
    EXPECT_EQ(model.Links.size(), 1u);

    auto button = std::make_unique<Button>();
    auto* buttonPtr = button.get();
    bool clicked = false;
    buttonPtr->SetOnClick([&clicked](UIEvent&) { clicked = true; });
    canvas.AddChild(std::move(button));
    EXPECT_TRUE(buttonPtr->IsEnabledInHierarchy());
    buttonPtr->TriggerClick();
    EXPECT_TRUE(clicked);

    canvas.SetReadOnly(false);
    EXPECT_FALSE(canvas.IsReadOnly());
}

TEST(LucAiCanvasTests, SingleTaskRunShowsPauseAndStopInToolbarRunStripAndNode)
{
    struct GatedModelProvider final : public IModelGeneratorProvider
    {
        std::atomic<bool> Started{false};
        std::atomic<bool> SawCancel{false};
        std::string DisplayName() const override { return "Gated Mock"; }
        std::string CheckAvailability() const override { return {}; }
        ModelGenerationResult StartGeneration(const ModelGenerationRequest&, const std::atomic<bool>& cancel) override
        {
            Started.store(true);
            while (!cancel.load())
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            SawCancel.store(true);
            return {.Error = "Stopped."};
        }
        ModelGenerationResult PollGeneration(PendingModelGeneration, const std::filesystem::path&,
                                             const std::filesystem::path&, const std::atomic<bool>&) override
        {
            return {.Error = "Stopped."};
        }
        void RegisterImportedAsset(const std::filesystem::path&) override {}
    };

    const TestUtils::ScopedTempDir workspace(TestUtils::MakeUniqueTempDirectory("lucai-single-run-stop-pause"));
    std::filesystem::create_directories(workspace.Path() / "Assets");
    std::filesystem::create_directories(workspace.Path() / ".Editor");

    Graph::Model graph;
    graph.KindId = kGraphKind;
    auto prompt = Node("p1", kPrompt, {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}});
    prompt.Parameters[kText] = "Stone lantern";
    auto modelNode = Node("m1", kGenerate3D, {
        {kPromptPort, Graph::PortDirection::In, "prompt", {}, {}},
        {kReferencePort, Graph::PortDirection::In, "image", {}, {}},
        {kModelPort, Graph::PortDirection::Out, "model", {}, {}}
    });
    modelNode.PositionX = 280.0f;
    graph.Nodes.push_back(std::move(prompt));
    graph.Nodes.push_back(std::move(modelNode));
    graph.Links.push_back({"link-1", "p1", kPromptPort, "m1", kPromptPort, {}});

    UIRegistration::RegisterBuiltInControls();
    EngineCore& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
    {
        ApplicationConfig config{};
        config.AssetDirectory = (workspace.Path() / "Assets").string();
        config.WorkspaceDirectory = workspace.Path().string();
        config.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(config));
    }

    const auto editorRoot = GetCurrentEditorProjectPaths().projectEditorRoot;
    std::filesystem::create_directories(editorRoot);
    const auto workflowPath = editorRoot / "LucAiCanvas.graph";
    struct WorkflowRestore
    {
        std::filesystem::path Path;
        bool HadOriginal = false;
        std::string OriginalContent;
        ~WorkflowRestore()
        {
            if (HadOriginal)
                (void)FileSystem::ReplaceFileContents(Path, OriginalContent);
            else
            {
                std::error_code ec;
                std::filesystem::remove(Path, ec);
            }
        }
    } restore{workflowPath};
    std::error_code error;
    if (std::filesystem::exists(workflowPath, error) && !error)
    {
        std::ifstream in(workflowPath, std::ios::binary);
        restore.OriginalContent.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        restore.HadOriginal = true;
    }
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workflowPath, Graph::ToJson(graph)));

    auto& registry = EditorModelGeneratorRegistry::Get();
    auto fake = std::make_shared<GatedModelProvider>();
    registry.RegisterProvider(fake);
    struct ProviderGuard
    {
        EditorModelGeneratorRegistry* Registry;
        IModelGeneratorProvider* Provider;
        ~ProviderGuard() { Registry->UnregisterProvider(Provider); }
    } providerGuard{&registry, fake.get()};

    AssetManager& assets = engine.GetAssetManager();
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    assets.RegisterSource(editorSource);
    assets.WaitForStartupScan("editor");

    UIManager manager{nullptr, &assets};
    auto ownedPanel = std::make_unique<LucAiCanvasPanel>();
    auto* panel = ownedPanel.get();
    manager.SetRoot(std::move(ownedPanel));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 1280.0f, 720.0f);
    panel->OnPostLayout();

    auto pump = [&](int count = 4) {
        for (int i = 0; i < count; ++i)
        {
            assets.Update();
            manager.DrainDeferredActionsOnce();
            panel->Update();
        }
    };
    auto click = [](UIElement* element) {
        auto* btn = dynamic_cast<Button*>(element);
        ASSERT_NE(btn, nullptr);
        btn->TriggerClick();
    };

    for (int i = 0; i < 200 && !panel->FindById("LucAiRender:m1"_sid); ++i)
    {
        pump(1);
        if (!panel->FindById("LucAiRender:m1"_sid))
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ASSERT_NE(panel->FindById("LucAiRender:m1"_sid), nullptr);

    // Start single-node generation.
    click(panel->FindById("LucAiRender:m1"_sid));
    for (int i = 0; i < 200 && !fake->Started.load(); ++i)
    {
        pump(1);
        if (!fake->Started.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ASSERT_TRUE(fake->Started.load());
    pump(4);

    auto* toolbarPause = panel->FindById<Button>("LucAiPause"_sid).Get();
    auto* toolbarStop = panel->FindById<Button>("LucAiStop"_sid).Get();
    auto* stripPause = panel->FindById<Button>("LucAiStripPause"_sid).Get();
    auto* stripStop = panel->FindById<Button>("LucAiStripStop"_sid).Get();
    auto* nodePause = panel->FindById<Button>("LucAiNodePause:m1"_sid).Get();
    auto* nodeStop = panel->FindById<Button>("LucAiNodeStop:m1"_sid).Get();
    ASSERT_NE(toolbarPause, nullptr);
    ASSERT_NE(toolbarStop, nullptr);
    ASSERT_NE(stripPause, nullptr);
    ASSERT_NE(stripStop, nullptr);
    ASSERT_NE(nodePause, nullptr);
    ASSERT_NE(nodeStop, nullptr);

    EXPECT_FALSE(toolbarPause->HasClass("hidden"));
    EXPECT_FALSE(toolbarStop->HasClass("hidden"));
    EXPECT_FALSE(stripPause->HasClass("hidden"));
    EXPECT_FALSE(stripStop->HasClass("hidden"));
    EXPECT_FALSE(nodePause->HasClass("hidden"));
    EXPECT_FALSE(nodeStop->HasClass("hidden"));
    EXPECT_TRUE(nodePause->IsEnabledInHierarchy());
    EXPECT_TRUE(nodeStop->IsEnabledInHierarchy());

    // Pause from node button -> all three switch to Resume.
    click(nodePause);
    pump(4);
    EXPECT_EQ(panel->FindById<Button>("LucAiPause"_sid).Get()->GetText(), "Resume");
    EXPECT_EQ(panel->FindById<Button>("LucAiStripPause"_sid).Get()->GetText(), "Resume");
    EXPECT_EQ(panel->FindById<Button>("LucAiNodePause:m1"_sid).Get()->GetText(), "Resume");

    // Stop from node button -> cancels the job and restores Render this.
    click(panel->FindById("LucAiNodeStop:m1"_sid));
    pump(2);
    EXPECT_EQ(panel->FindById<Button>("LucAiStop"_sid).Get()->GetText(), "Stopping…");
    for (int i = 0; i < 200 && !fake->SawCancel.load(); ++i)
    {
        pump(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ASSERT_TRUE(fake->SawCancel.load());
    for (int i = 0; i < 200 && panel->FindById("LucAiRender:m1"_sid)->HasClass("hidden"); ++i)
    {
        pump(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_FALSE(panel->FindById("LucAiRender:m1"_sid)->HasClass("hidden"));
    EXPECT_TRUE(panel->FindById("LucAiPause"_sid)->HasClass("hidden"));
    EXPECT_TRUE(panel->FindById("LucAiStop"_sid)->HasClass("hidden"));
    EXPECT_TRUE(panel->FindById("LucAiStripPause"_sid)->HasClass("hidden"));
    EXPECT_TRUE(panel->FindById("LucAiStripStop"_sid)->HasClass("hidden"));
}

TEST(LucAiCanvasTests, PlansOhMyGameImageVideoAnd3DTasksWithoutCloudCredentials)
{
    Graph::Model graph;
    graph.KindId = kGraphKind;
    auto prompt = Node("p1", kPrompt, {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}});
    prompt.Parameters[kText] = "Mossy temple courtyard";

    auto img = Node("img1", kGenerate, {
        {kPromptPort, Graph::PortDirection::In, "prompt", {}, {}},
        {kReferencePort, Graph::PortDirection::In, "image", {}, {}},
        {kImagePort, Graph::PortDirection::Out, "image", {}, {}}
    });
    img.Parameters[kImageBackend] = kOhMyGameImageBackend;

    auto vid = Node("vid1", kGenerateVideo, {
        {kPromptPort, Graph::PortDirection::In, "prompt", {}, {}},
        {kReferencePort, Graph::PortDirection::In, "image", {}, {}},
        {kVideoPort, Graph::PortDirection::Out, "video", {}, {}}
    });
    vid.Parameters[kVideoBackend] = kOhMyGameVideoBackend;

    auto mdl = Node("mdl1", kGenerate3D, {
        {kPromptPort, Graph::PortDirection::In, "prompt", {}, {}},
        {kReferencePort, Graph::PortDirection::In, "image", {}, {}},
        {kModelPort, Graph::PortDirection::Out, "model", {}, {}}
    });
    mdl.Parameters[kModelBackend] = kOhMyGameModelBackend;

    graph.Nodes.push_back(std::move(prompt));
    graph.Nodes.push_back(std::move(img));
    graph.Nodes.push_back(std::move(vid));
    graph.Nodes.push_back(std::move(mdl));
    graph.Links.push_back({"l1", "p1", kPromptPort, "img1", kPromptPort, {}});
    graph.Links.push_back({"l2", "p1", kPromptPort, "vid1", kPromptPort, {}});
    graph.Links.push_back({"l3", "p1", kPromptPort, "mdl1", kPromptPort, {}});

    const CanvasRun run = PlanRun(graph);
    ASSERT_TRUE(run.Error.empty()) << run.Error;
    ASSERT_EQ(run.Tasks.size(), 3u);
    for (const auto& task : run.Tasks)
        EXPECT_TRUE(task.OhMyGame) << task.NodeId;
}

TEST(LucAiCanvasTests, ImportsAndExportsOhMyGameBoardJson)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("lucai-omg-board"));
    const std::filesystem::path omgMedia = temp.Path() / ".ohmygame" / "media";
    std::filesystem::create_directories(omgMedia);
    const std::filesystem::path assetFile = omgMedia / "hero.png";
    {
        std::ofstream out(assetFile, std::ios::binary);
        out << "fake-png-bytes";
    }

    const nlohmann::json boardJson = {
        {"board", {
            {"id", "board-1"},
            {"name", "Hero Concept"},
            {"nodes", nlohmann::json::array({
                {
                    {"id", "n-text"},
                    {"type", "text"},
                    {"position", {{"x", 10}, {"y", 20}}},
                    {"data", {{"text", "Cyberpunk courier"}}}
                },
                {
                    {"id", "n-img"},
                    {"type", "image"},
                    {"position", {{"x", 320}, {"y", 20}}},
                    {"data", {{"assetId", "asset-hero"}, {"prompt", "Cyberpunk courier"}, {"aspectRatio", "16:9"}}}
                },
                {
                    {"id", "n-vid"},
                    {"type", "video"},
                    {"position", {{"x", 640}, {"y", 20}}},
                    {"data", {{"prompt", "Slow camera push"}, {"aspectRatio", "16:9"}}}
                },
                {
                    {"id", "n-3d"},
                    {"type", "model-3d"},
                    {"position", {{"x", 960}, {"y", 20}}},
                    {"data", {{"prompt", "Stylized drone"}}}
                }
            })},
            {"edges", nlohmann::json::array({
                {{"id", "e1"}, {"source", "n-text"}, {"target", "n-img"}}
            })}
        }},
        {"assets", {
            {"asset-hero", {{"path", ".ohmygame/media/hero.png"}, {"name", "hero.png"}}}
        }}
    };

    Graph::Model imported;
    const OhMyGameBoardSyncResult sync = ImportOhMyGameBoardJson(boardJson.dump(), temp.Path(), imported);
    ASSERT_TRUE(sync.Error.empty()) << sync.Error;
    EXPECT_EQ(sync.BoardId, "board-1");
    EXPECT_EQ(sync.BoardName, "Hero Concept");
    ASSERT_NE(imported.FindNode("n-text"), nullptr);
    ASSERT_NE(imported.FindNode("n-img"), nullptr);
    ASSERT_NE(imported.FindNode("n-vid"), nullptr);
    ASSERT_NE(imported.FindNode("n-3d"), nullptr);
    EXPECT_EQ(imported.FindNode("n-img")->Parameters[kImageBackend], kOhMyGameImageBackend);
    EXPECT_EQ(imported.FindNode("n-vid")->Parameters[kVideoBackend], kOhMyGameVideoBackend);
    EXPECT_EQ(imported.FindNode("n-3d")->Parameters[kModelBackend], kOhMyGameModelBackend);
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "Assets" / "AIBoard" / "OhMyGame" / "asset-hero.png"));
    // Synthesized prompt nodes for video and 3D inline prompts:
    EXPECT_NE(imported.FindNode("n-vid_prompt"), nullptr);
    EXPECT_NE(imported.FindNode("n-3d_prompt"), nullptr);

    const std::string editsStr = BuildOhMyGameBoardEditsJson(imported, temp.Path());
    const nlohmann::json edits = nlohmann::json::parse(editsStr, nullptr, false);
    ASSERT_TRUE(edits.is_array());
    bool sawAdd = false;
    bool sawConnect = false;
    for (const auto& op : edits)
    {
        if (op["op"] == "add") sawAdd = true;
        if (op["op"] == "connect") sawConnect = true;
    }
    EXPECT_TRUE(sawAdd);
    EXPECT_TRUE(sawConnect);
}

TEST(LucAiCanvasTests, GenerateOhMyGameCanvasMediaHandlesSyncAsyncAndCancel)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("lucai-omg-gen"));
    std::filesystem::create_directories(temp.Path() / "Assets");
    const std::filesystem::path produced = temp.Path() / "produced.png";
    {
        std::ofstream out(produced, std::ios::binary);
        out << "png-output";
    }

    std::atomic<int> mode{0}; // 0=sync, 1=async, 2=cancel
    std::atomic<int> polls{0};
    std::atomic<bool> cancelPosted{false};
    std::atomic<bool> sawYesParam{false};
    LoopbackServer server([&](LoopbackServer& srv, SocketHandle client) {
        const std::string req = srv.LastRequest();
        auto send = [&](const char* status, const std::string& body) {
            const std::string resp = std::string("HTTP/1.1 ") + status +
                                     "\r\nContent-Type: application/json\r\nContent-Length: " +
                                     std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            LoopbackServer::Send(client, resp);
        };
        if (req.find("POST /v1/call/gen_image") != std::string::npos)
        {
            if (req.find("yes=1") != std::string::npos)
                sawYesParam.store(true);
            if (mode.load() == 0)
            {
                const nlohmann::json body = {{"ok", true}, {"result", {{"text", "done"}, {"files", {produced.string()}}}}};
                send("200 OK", body.dump());
            }
            else
            {
                send("202 Accepted", R"({"ok":true,"job":{"id":"j1","status":"running"}})");
            }
            return;
        }
        if (req.find("POST /v1/jobs/j1/cancel") != std::string::npos)
        {
            cancelPosted.store(true);
            send("200 OK", R"({"ok":true})");
            return;
        }
        if (req.find("GET /v1/jobs/j1") != std::string::npos)
        {
            if (mode.load() == 1 && ++polls >= 1)
            {
                const nlohmann::json body = {
                    {"ok", true},
                    {"job", {{"id", "j1"}, {"status", "succeeded"}, {"result", {{"files", {produced.string()}}}}}}
                };
                send("200 OK", body.dump());
                return;
            }
            send("200 OK", R"({"ok":true,"job":{"id":"j1","status":"running"}})");
            return;
        }
        send("404 Not Found", R"({"ok":false})");
    });

    Editor::OhMyGame::Endpoint endpoint{1, server.Url(), "tok", 1, ""};
    GenerationTask task;
    task.NodeId = "img1";
    task.Prompt = "Stone arch";
    task.AspectRatio = "16:9";
    task.OhMyGame = true;

    std::atomic<bool> cancel{false};
    const GenerationResult syncRes = GenerateOhMyGameCanvasMedia(task, temp.Path(), cancel, &endpoint);
    ASSERT_TRUE(syncRes.Error.empty()) << syncRes.Error;
    EXPECT_TRUE(sawYesParam.load());
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / syncRes.File));
    EXPECT_TRUE(syncRes.File.generic_string().starts_with("Assets/AIBoard/OhMyGame/"));

    mode.store(1);
    const GenerationResult asyncRes = GenerateOhMyGameCanvasMedia(task, temp.Path(), cancel, &endpoint);
    ASSERT_TRUE(asyncRes.Error.empty()) << asyncRes.Error;
    EXPECT_GE(polls.load(), 1);
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / asyncRes.File));

    mode.store(2);
    std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        cancel.store(true);
    });
    const GenerationResult cancelRes = GenerateOhMyGameCanvasMedia(task, temp.Path(), cancel, &endpoint);
    canceller.join();
    EXPECT_EQ(cancelRes.Error, "Cancelled.");
    EXPECT_TRUE(cancelPosted.load());
}

TEST(LucAiCanvasTests, GraphCanvasPanToolPansViewportOnLeftDragWithoutSelectingNodes)
{
    Graph::Model graph;
    graph.KindId = kGraphKind;
    auto node = Node("n1", kPrompt, {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}});
    node.PositionX = 100.0f;
    node.PositionY = 100.0f;
    graph.Nodes.push_back(std::move(node));

    GraphCanvas canvas(&graph);
    canvas.SetPanZoom(0.0f, 0.0f, 1.0f);
    canvas.SetPanToolActive(true);
    EXPECT_TRUE(canvas.IsPanToolActive());

    UIEvent down{};
    down.Id = kEventMouseDown;
    down.Button = 0;
    down.X = 120.0f;
    down.Y = 120.0f;
    canvas.DispatchEvent(down);

    UIEvent move{};
    move.Id = kEventMouseMove;
    move.X = 180.0f;
    move.Y = 150.0f;
    canvas.DispatchEvent(move);

    UIEvent up{};
    up.Id = kEventMouseUp;
    up.Button = 0;
    up.X = 180.0f;
    up.Y = 150.0f;
    canvas.DispatchEvent(up);

    float panX = 0.0f, panY = 0.0f, zoom = 0.0f;
    canvas.GetPanZoom(panX, panY, zoom);
    EXPECT_NEAR(panX, 60.0f, 1.0f);
    EXPECT_NEAR(panY, 30.0f, 1.0f);
    EXPECT_TRUE(canvas.GetSelectedNodeIds().empty());
    EXPECT_NEAR(graph.Nodes.front().PositionX, 100.0f, 0.1f);
    EXPECT_NEAR(graph.Nodes.front().PositionY, 100.0f, 0.1f);

    canvas.SetPanToolActive(false);
    EXPECT_FALSE(canvas.IsPanToolActive());
}

TEST(LucAiCanvasTests, TaskListCancelButtonOpensConfirmModalAndRemovesTaskOnConfirm)
{
    const TestUtils::ScopedTempDir workspace(TestUtils::MakeUniqueTempDirectory("lucai-task-cancel-confirm"));
    std::filesystem::create_directories(workspace.Path() / "Assets");
    std::filesystem::create_directories(workspace.Path() / ".Editor");

    Graph::Model graph;
    graph.KindId = kGraphKind;
    auto prompt = Node("p1", kPrompt, {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}});
    prompt.Parameters[kText] = "Glowing crystal";
    auto gen = Node("g1", kGenerate, {
        {kPromptPort, Graph::PortDirection::In, "prompt", {}, {}},
        {kReferencePort, Graph::PortDirection::In, "image", {}, {}},
        {kImagePort, Graph::PortDirection::Out, "image", {}, {}}
    });
    gen.PositionX = 280.0f;
    graph.Nodes.push_back(std::move(prompt));
    graph.Nodes.push_back(std::move(gen));
    graph.Links.push_back({"link-1", "p1", kPromptPort, "g1", kPromptPort, {}});

    UIRegistration::RegisterBuiltInControls();
    EngineCore& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
    {
        ApplicationConfig config{};
        config.AssetDirectory = (workspace.Path() / "Assets").string();
        config.WorkspaceDirectory = workspace.Path().string();
        config.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(config));
    }

    const auto editorRoot = GetCurrentEditorProjectPaths().projectEditorRoot;
    std::filesystem::create_directories(editorRoot);
    const auto workflowPath = editorRoot / "LucAiCanvas.graph";
    struct WorkflowRestore
    {
        std::filesystem::path Path;
        bool HadOriginal = false;
        std::string OriginalContent;
        ~WorkflowRestore()
        {
            if (HadOriginal)
                (void)FileSystem::ReplaceFileContents(Path, OriginalContent);
            else
            {
                std::error_code ec;
                std::filesystem::remove(Path, ec);
            }
        }
    } restore{workflowPath};
    std::error_code ec;
    if (std::filesystem::exists(workflowPath, ec))
    {
        restore.HadOriginal = true;
        (void)ReadFileTextShared(workflowPath, restore.OriginalContent);
    }
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workflowPath, Graph::ToJson(graph)));

    AssetManager& assets = engine.GetAssetManager();
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    assets.RegisterSource(editorSource);
    assets.WaitForStartupScan("editor");

    UIManager manager{nullptr, &assets};
    UndoRedoService undo;
    auto ownedPanel = std::make_unique<LucAiCanvasPanel>();
    auto* panel = ownedPanel.get();
    panel->SetUndoRedoService(&undo);
    manager.SetRoot(std::move(ownedPanel));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 1280.0f, 720.0f);
    panel->OnPostLayout();

    auto pump = [&](int times) {
        for (int i = 0; i < times; ++i)
        {
            assets.Update();
            manager.DrainDeferredActionsOnce();
            panel->Update();
        }
    };
    auto click = [](UIElement* el) {
        auto* btn = dynamic_cast<Button*>(el);
        ASSERT_NE(btn, nullptr);
        btn->TriggerClick();
    };

    for (int i = 0; i < 200 && !panel->FindById("LucAiTaskCancel:g1"_sid); ++i)
    {
        pump(1);
        if (!panel->FindById("LucAiTaskCancel:g1"_sid))
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    UIElement* cancelBtn = panel->FindById("LucAiTaskCancel:g1"_sid);
    ASSERT_NE(cancelBtn, nullptr);

    GraphCanvas* canvas = nullptr;
    if (UIElement* host = panel->FindById("LucAiGraphHost"_sid))
    {
        for (const auto& child : host->GetChildren())
            if ((canvas = dynamic_cast<GraphCanvas*>(child.get())))
                break;
    }
    ASSERT_NE(canvas, nullptr);
    ASSERT_NE(canvas->GetModel(), nullptr);

    // Click cancel -> confirmation modal opens.
    click(cancelBtn);
    pump(3);
    auto* modal = dynamic_cast<ConfirmActionModal*>(panel->FindById("LucAiTaskCancelConfirm"_sid));
    ASSERT_NE(modal, nullptr);
    EXPECT_TRUE(modal->IsVisible());

    // Dismiss modal -> task remains.
    modal->ChooseCancel();
    pump(3);
    EXPECT_FALSE(modal->IsVisible());
    EXPECT_NE(canvas->GetModel()->FindNode("g1"), nullptr);
    EXPECT_NE(panel->FindById("LucAiTask:g1"_sid), nullptr);

    // Click cancel again and confirm -> task is removed.
    click(panel->FindById("LucAiTaskCancel:g1"_sid));
    pump(3);
    ASSERT_TRUE(modal->IsVisible());
    modal->ChooseConfirm();
    pump(4);
    EXPECT_FALSE(modal->IsVisible());
    EXPECT_EQ(canvas->GetModel()->FindNode("g1"), nullptr);
    EXPECT_EQ(panel->FindById("LucAiTask:g1"_sid), nullptr);
}

TEST(LucAiCanvasTests, SubtitleParsingAndSidecarDiscoverySupportSrtVttAndLanguages)
{
    const auto srt = ParseSubtitleText(
        "1\r\n00:00:01,250 --> 00:00:03,500\r\n<i>Hello</i> <b>world</b>\r\n\r\n"
        "2\r\n00:00:05,000 --> 00:00:06,000\r\nSecond line\r\n");
    ASSERT_EQ(srt.size(), 2u);
    EXPECT_NEAR(srt[0].StartSeconds, 1.25f, 0.001f);
    EXPECT_NEAR(srt[0].EndSeconds, 3.50f, 0.001f);
    EXPECT_EQ(srt[0].Text, "Hello world");
    EXPECT_EQ(srt[1].Text, "Second line");

    const auto vtt = ParseSubtitleText(
        "WEBVTT\n\n00:02.000 --> 00:04.500 align:middle\nWebVTT cue\n");
    ASSERT_EQ(vtt.size(), 1u);
    EXPECT_NEAR(vtt[0].StartSeconds, 2.0f, 0.001f);
    EXPECT_EQ(vtt[0].Text, "WebVTT cue");

    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("lucai-subs"));
    const auto mp4 = temp.Path() / "clip.mp4";
    { std::ofstream(mp4, std::ios::binary) << "stub"; }
    { std::ofstream(temp.Path() / "clip.en.srt") << "1\n00:00:00,000 --> 00:00:02,000\nEnglish line\n"; }
    { std::ofstream(temp.Path() / "clip.es.vtt") << "WEBVTT\n\n00:00:00.000 --> 00:00:02.000\nLinea\n"; }

    const SubtitleTrackSet tracks = LoadSubtitlesForMedia(mp4, /*includeEmbedded=*/false);
    ASSERT_EQ(tracks.Tracks.size(), 2u);
    EXPECT_EQ(tracks.ActiveText("en", 1.0f), "English line");
    EXPECT_EQ(tracks.ActiveText("es", 1.0f), "Linea");
    EXPECT_TRUE(tracks.ActiveText("off", 1.0f).empty());
    EXPECT_TRUE(tracks.ActiveText("en", 3.0f).empty());
}

TEST(LucAiCanvasTests, AudioWaveformExtractionReadsPcmWavPeaks)
{
    EXPECT_TRUE(IsAudioFile("Assets/music.wav"));
    EXPECT_TRUE(IsAudioFile("Assets/vo.MP3"));
    EXPECT_TRUE(IsAudioFile("Assets/amb.flac"));
    EXPECT_FALSE(IsAudioFile("Assets/video.mp4"));
    EXPECT_EQ(FormatMediaTime(65.0f), "1:05");

    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("lucai-wav"));
    const auto wav = temp.Path() / "tone.wav";
    constexpr uint32_t kRate = 8000;
    constexpr uint32_t kSamples = 4000; // 0.5 s
    std::vector<int16_t> pcm(kSamples, 0);
    for (uint32_t i = kSamples / 2; i < kSamples; ++i)
        pcm[i] = static_cast<int16_t>((i % 20 < 10) ? 20000 : -20000);
    const uint32_t dataBytes = kSamples * sizeof(int16_t);
    const uint32_t riffSize = 36 + dataBytes;
    std::ofstream out(wav, std::ios::binary);
    out.write("RIFF", 4);
    out.write(reinterpret_cast<const char*>(&riffSize), 4);
    out.write("WAVEfmt ", 8);
    constexpr uint32_t kFmtSize = 16;
    constexpr uint16_t kPcm = 1, kCh = 1, kAlign = 2, kBits = 16;
    constexpr uint32_t kByteRate = kRate * kAlign;
    out.write(reinterpret_cast<const char*>(&kFmtSize), 4);
    out.write(reinterpret_cast<const char*>(&kPcm), 2);
    out.write(reinterpret_cast<const char*>(&kCh), 2);
    out.write(reinterpret_cast<const char*>(&kRate), 4);
    out.write(reinterpret_cast<const char*>(&kByteRate), 4);
    out.write(reinterpret_cast<const char*>(&kAlign), 2);
    out.write(reinterpret_cast<const char*>(&kBits), 2);
    out.write("data", 4);
    out.write(reinterpret_cast<const char*>(&dataBytes), 4);
    out.write(reinterpret_cast<const char*>(pcm.data()), dataBytes);
    out.close();

    std::vector<float> peaks;
    float duration = 0.0f;
    ASSERT_TRUE(BoardAudioWaveformCache::ExtractPeaksSync(wav, 32, peaks, duration));
    ASSERT_EQ(peaks.size(), 32u);
    EXPECT_NEAR(duration, 0.5f, 0.05f);
    EXPECT_LT(peaks[2], 0.05f);
    EXPECT_GT(peaks[24], 0.8f);
    BoardAudioWaveformCache::Get().Shutdown();
    BoardAudioWaveformCache::Get().Shutdown();
}

TEST(LucAiCanvasTests, BoardAudioScrubExtractsMonoPcmAndTriggersGrain)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("lucai-scrub-audio"));
    const auto wav = temp.Path() / "tone.wav";
    constexpr uint32_t kRate = 16000;
    constexpr uint32_t kSamples = kRate / 2;
    std::vector<int16_t> pcm(kSamples, 0);
    for (uint32_t i = kSamples / 2; i < kSamples; ++i)
        pcm[i] = static_cast<int16_t>((i % 20 < 10) ? 20000 : -20000);
    const uint32_t dataBytes = kSamples * sizeof(int16_t);
    const uint32_t riffSize = 36 + dataBytes;
    std::ofstream out(wav, std::ios::binary);
    out.write("RIFF", 4);
    out.write(reinterpret_cast<const char*>(&riffSize), 4);
    out.write("WAVEfmt ", 8);
    constexpr uint32_t kFmtSize = 16;
    constexpr uint16_t kPcm = 1, kCh = 1, kAlign = 2, kBits = 16;
    constexpr uint32_t kByteRate = kRate * kAlign;
    out.write(reinterpret_cast<const char*>(&kFmtSize), 4);
    out.write(reinterpret_cast<const char*>(&kPcm), 2);
    out.write(reinterpret_cast<const char*>(&kCh), 2);
    out.write(reinterpret_cast<const char*>(&kRate), 4);
    out.write(reinterpret_cast<const char*>(&kByteRate), 4);
    out.write(reinterpret_cast<const char*>(&kAlign), 2);
    out.write(reinterpret_cast<const char*>(&kBits), 2);
    out.write("data", 4);
    out.write(reinterpret_cast<const char*>(&dataBytes), 4);
    out.write(reinterpret_cast<const char*>(pcm.data()), dataBytes);
    out.close();

    std::vector<float> samples;
    float duration = 0.0f;
    ASSERT_TRUE(BoardAudioPreviewPlayer::ExtractMonoPcmSync(wav, 24000, 30.0f, samples, duration));
    EXPECT_NEAR(duration, 0.5f, 0.05f);
    EXPECT_NEAR(static_cast<double>(samples.size()), 12000.0, 200.0);

    float earlyPeak = 0.0f;
    for (size_t i = 0; i < 1000 && i < samples.size(); ++i)
        earlyPeak = std::max(earlyPeak, std::abs(samples[i]));
    float latePeak = 0.0f;
    for (size_t i = 8000; i < samples.size(); ++i)
        latePeak = std::max(latePeak, std::abs(samples[i]));
    EXPECT_LT(earlyPeak, 0.05f);
    EXPECT_GT(latePeak, 0.5f);

    auto& player = BoardAudioPreviewPlayer::Get();
    player.ScrubAudio(wav, 0.35f);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!player.IsScrubGrainActive() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    EXPECT_TRUE(player.IsScrubGrainActive());
    player.StopScrubAudio();
    EXPECT_FALSE(player.IsScrubGrainActive());
    player.Stop();
}

TEST(LucAiCanvasTests, VerticalStripArrangesPromptsLeftAssetsMiddleAndVideosRight)
{
    Graph::Model graph;
    graph.KindId = kGraphKind;
    auto p1 = Node("p1", kPrompt, {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}});
    auto i1 = Node("i1", kGenerate, {{kImagePort, Graph::PortDirection::Out, "image", {}, {}}});
    auto v1 = Node("v1", kGenerateVideo, {{kVideoPort, Graph::PortDirection::Out, "video", {}, {}}});
    auto p2 = Node("p2", kPrompt, {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}});
    p1.PositionY = 0.0f;
    p2.PositionY = 50.0f;
    graph.Nodes = {p1, i1, v1, p2};
    graph.Links = {
        {"l1", "p1", kPromptPort, "i1", kPromptPort, {}},
        {"l2", "i1", kImagePort, "v1", kReferencePort, {}}
    };

    ArrangeBoard(graph, "Vertical Strip", [](const Graph::Node&) {
        return Mathematics::Vector2{240.0f, 160.0f};
    });

    const auto* rp1 = graph.FindNode("p1");
    const auto* ri1 = graph.FindNode("i1");
    const auto* rv1 = graph.FindNode("v1");
    const auto* rp2 = graph.FindNode("p2");
    ASSERT_NE(rp1, nullptr);
    ASSERT_NE(ri1, nullptr);
    ASSERT_NE(rv1, nullptr);
    ASSERT_NE(rp2, nullptr);
    EXPECT_LT(rp1->PositionX, ri1->PositionX);
    EXPECT_LT(ri1->PositionX, rv1->PositionX);
    EXPECT_FLOAT_EQ(rp1->PositionY, ri1->PositionY);
    EXPECT_FLOAT_EQ(ri1->PositionY, rv1->PositionY);
    EXPECT_FLOAT_EQ(rp1->PositionX, rp2->PositionX);
    EXPECT_GT(rp2->PositionY, rp1->PositionY);
}

TEST(LucAiCanvasTests, FrameDragSnapsToGridAndListHeaderSeparatesLargeBoardCount)
{
    const TestUtils::ScopedTempDir workspace(TestUtils::MakeUniqueTempDirectory("lucai-ux3-snap-header"));
    std::filesystem::create_directories(workspace.Path() / "Assets");
    std::filesystem::create_directories(workspace.Path() / ".Editor");

    Graph::Model graph;
    graph.KindId = kGraphKind;
    for (int i = 0; i < 205; ++i)
    {
        const std::string nodeId = "p-" + std::to_string(i);
        auto n = Node(nodeId.c_str(), kPrompt,
                      {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}});
        n.PositionX = 100.0f + static_cast<float>((i % 15) * 320);
        n.PositionY = 100.0f + static_cast<float>((i / 15) * 260);
        if (i == 0)
        {
            n.Parameters[kFrame] = "frame-1";
            graph.Extensions[kFrames].AsObject()["frame-1"] = "Shot 1";
        }
        graph.Nodes.push_back(std::move(n));
    }
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workspace.Path() / ".Editor/LucAiCanvas.graph", Graph::ToJson(graph)));

    UIRegistration::RegisterBuiltInControls();
    EngineCore& engine = EngineCore::GetInstance();
    const bool initializedHere = !engine.IsInitialized();
    if (initializedHere)
    {
        ApplicationConfig config{};
        config.AssetDirectory = (workspace.Path() / "Assets").string();
        config.WorkspaceDirectory = workspace.Path().string();
        config.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(config));
    }
    const auto editorRoot = GetCurrentEditorProjectPaths().projectEditorRoot;
    std::filesystem::create_directories(editorRoot);
    const auto workflowPath = editorRoot / "LucAiCanvas.graph";
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workflowPath, Graph::ToJson(graph)));
    struct WorkflowCleanup
    {
        std::filesystem::path Path;
        bool Active;
        ~WorkflowCleanup()
        {
            if (Active)
            {
                std::error_code ec;
                std::filesystem::remove(Path, ec);
            }
        }
    } cleanup{workflowPath, !initializedHere};

    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no headless graphics device";
    AssetManager& assets = engine.GetAssetManager();
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    assets.RegisterSource(editorSource);
    assets.WaitForStartupScan("editor");

    UIManager manager{device, &assets};
    auto ownedPanel = std::make_unique<LucAiCanvasPanel>();
    auto* panel = ownedPanel.get();
    manager.SetRoot(std::move(ownedPanel));
    manager.SetLayoutSizeOverride(1280, 720);
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 1280.0f, 720.0f);
    panel->OnPostLayout();
    for (int i = 0; i < 200 && !panel->FindById("LucAiDragFrame:frame-1"_sid); ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        if (!panel->FindById("LucAiDragFrame:frame-1"_sid))
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    for (int i = 0; i < 6; ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        manager.Update(1.0f / 60.0f, /*interactive=*/true);
    }

    auto* heading = panel->FindById<Label>("LucAiListHeading"_sid).Get();
    auto* count = panel->FindById<Label>("LucAiListCount"_sid).Get();
    auto* subtitle = panel->FindById<Label>("LucAiListSubtitle"_sid).Get();
    ASSERT_NE(heading, nullptr);
    ASSERT_NE(count, nullptr);
    ASSERT_NE(subtitle, nullptr);
    EXPECT_EQ(heading->GetText(), "All tasks");
    EXPECT_EQ(count->GetText(), "205");
    EXPECT_EQ(subtitle->GetText(), "Showing 200 of 205");
    EXPECT_FALSE(subtitle->HasClass("hidden"));

    UIElement* splitter = panel->FindById("LucAiListResize"_sid);
    ASSERT_NE(splitter, nullptr);
    EXPECT_EQ(splitter->GetResolvedStyle().Visual.Cursor, CursorStyle::ColResize);

    UIElement* dragHandle = panel->FindById("LucAiDragFrame:frame-1"_sid);
    ASSERT_NE(dragHandle, nullptr);
    GraphCanvas* canvas = nullptr;
    for (UIElement* ancestor = dragHandle->GetParent(); ancestor && !canvas; ancestor = ancestor->GetParent())
        canvas = dynamic_cast<GraphCanvas*>(ancestor);
    ASSERT_NE(canvas, nullptr);
    EXPECT_TRUE(canvas->GetSnapToGrid());
    const Graph::Node* modelNode = canvas->GetModel()->FindNode("p-0");
    ASSERT_NE(modelNode, nullptr);
    const float startX = modelNode->PositionX;
    const float startY = modelNode->PositionY;

    UIEvent down{};
    down.Id = kEventMouseDown;
    down.Button = 0;
    down.X = 10.0f;
    down.Y = 10.0f;
    down.Target = dragHandle;
    dragHandle->DispatchEvent(down);

    UIEvent move{};
    move.Id = kEventMouseMove;
    move.X = 37.0f; // +27px -> snaps to +20px (or +40px depending on zoom, check grid multiple!)
    move.Y = 23.0f;
    move.Target = dragHandle;
    dragHandle->DispatchEvent(move);

    float panX = 0.0f, panY = 0.0f, zoom = 1.0f;
    canvas->GetPanZoom(panX, panY, zoom);
    EXPECT_FLOAT_EQ(modelNode->PositionX, startX + GraphCanvas::SnapGraphCoordinate(27.0f / zoom));
    EXPECT_FLOAT_EQ(modelNode->PositionY, startY + GraphCanvas::SnapGraphCoordinate(13.0f / zoom));

    UIEvent up{};
    up.Id = kEventMouseUp;
    up.Button = 0;
    up.X = move.X;
    up.Y = move.Y;
    up.Target = dragHandle;
    dragHandle->DispatchEvent(up);
}

TEST(LucAiCanvasTests, SidebarSplitterHasNoBlueAccentHoverRule)
{
    const auto cssPath = ApplicationPaths::GetInstallAssetsRoot() / "UI/panels/LucAiCanvas/LucAiCanvas.css";
    std::string css;
    ASSERT_TRUE(ReadFileTextShared(cssPath, css));
    EXPECT_EQ(css.find(".lucai-sidebar-splitter:hover"), std::string::npos);
    EXPECT_NE(css.find("cursor: col-resize;"), std::string::npos);
    EXPECT_NE(css.find("background-color: transparent;"), std::string::npos);
}

TEST(LucAiCanvasTests, VideoReviewDataRoundTripsRatingStrokesAndMarkers)
{
    const TestUtils::ScopedTempDir dir(TestUtils::MakeUniqueTempDirectory("lucai-video-review"));
    const auto videoPath = dir.Path() / "take1.mp4";
    VideoPlayerModal::ReviewData data;
    data.Rating = "good";
    data.ShotStrokes.push_back({{{0.1f, 0.2f}, {0.4f, 0.5f}}});
    data.FrameStrokes.InsertOrAssign(42, std::vector<VideoPlayerModal::ReviewStroke>{{{{0.25f, 0.75f}, {0.5f, 0.8f}}}});
    data.Markers.push_back({1.5f, "Check lighting"});
    ASSERT_TRUE(VideoPlayerModal::SaveReviewData(videoPath, data));

    const auto loaded = VideoPlayerModal::LoadReviewData(videoPath);
    EXPECT_EQ(loaded.Rating, "good");
    ASSERT_EQ(loaded.ShotStrokes.size(), 1u);
    ASSERT_EQ(loaded.ShotStrokes.front().Points.size(), 2u);
    EXPECT_NEAR(loaded.ShotStrokes.front().Points[1].x, 0.4f, 1e-4f);
    const auto* frame42 = loaded.FrameStrokes.Find(42);
    ASSERT_NE(frame42, nullptr);
    ASSERT_EQ(frame42->size(), 1u);
    ASSERT_EQ(loaded.Markers.size(), 1u);
    EXPECT_NEAR(loaded.Markers[0].Time, 1.5f, 1e-4f);
    EXPECT_EQ(loaded.Markers[0].Comment, "Check lighting");
}

TEST(LucAiCanvasTests, AudioNodeWaveformBarHasNonZeroHeight)
{
    const TestUtils::ScopedTempDir project(TestUtils::MakeUniqueTempDirectory("lucai-audio-waveform-height"));
    const auto audioDir = project.Path() / "Assets";
    std::filesystem::create_directories(audioDir);
    const auto wav = audioDir / "sample.wav";
    std::ofstream out(wav, std::ios::binary);
    out.write("RIFF", 4);
    out.close();

    UIRegistration::RegisterBuiltInControls();
    EngineCore& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
    {
        ApplicationConfig config{};
        config.AssetDirectory = audioDir.string();
        config.WorkspaceDirectory = project.Path().string();
        config.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(config));
    }
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no headless graphics device";
    AssetManager& assets = engine.GetAssetManager();
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    assets.RegisterSource(editorSource);
    assets.WaitForStartupScan("editor");

    UIManager manager{device, &assets};
    auto root = std::make_unique<UIElement>();
    root->AddClass("lucai-workspace");
    root->RequestSubtreeStyleAssetPath("UI/panels/LucAiCanvas/LucAiCanvas.css", "editor");
    auto* rootPtr = root.get();
    auto widget = std::make_unique<LucAiGraphNode>(
        BoardLayout(&manager), project.Path(),
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&, const std::string&) {},
        [](const std::string&) {},
        [](const std::string&) {},
        [](const std::string&, TextResizePhase, Mathematics::Vector2) { return false; });
    auto* nodeWidget = widget.get();
    rootPtr->AddChild(std::move(widget));
    manager.SetRoot(std::move(root));
    manager.SetLayoutSizeOverride(1280, 720);
    UILayoutAccess::SetLastLayoutRect(*rootPtr, 0.0f, 0.0f, 1280.0f, 720.0f);

    auto audioNode = Node("audio-1", kAsset, {{"audio", Graph::PortDirection::Out, "audio", {}, {}}});
    audioNode.Parameters[kFile] = "Assets/sample.wav";
    nodeWidget->BindModel(audioNode, kGraphKind, {});
    const float nodeW = GraphNodeMetrics::GetNodeWidth(audioNode);
    const float nodeH = nodeWidget->ReservedBlockHeight(audioNode, false) + GraphNodeMetrics::kNodeTitleRowHeightGraph;
    ASSERT_TRUE(nodeWidget->SetGraphRect({0.0f, 0.0f, nodeW, nodeH}));
    for (int i = 0; i < 8; ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        manager.Update(1.0f / 60.0f, /*interactive=*/true);
    }

    std::function<AudioWaveformBar*(UIElement*)> findWave = [&](UIElement* el) -> AudioWaveformBar* {
        if (!el)
            return nullptr;
        if (auto* bar = dynamic_cast<AudioWaveformBar*>(el))
            return bar;
        for (const auto& child : el->GetChildren())
        {
            if (auto* found = findWave(child.get()))
                return found;
        }
        return nullptr;
    };
    auto* waveBar = findWave(nodeWidget);
    ASSERT_NE(waveBar, nullptr);
    auto* host = waveBar->GetParent();
    auto* card = host ? host->GetParent() : nullptr;
    auto* slot = card ? card->GetParent() : nullptr;
    EXPECT_GT(waveBar->GetLayoutWidth(), 20.0f)
        << "host=" << (host ? host->GetLayoutWidth() : -1.0f)
        << " card=" << (card ? card->GetLayoutWidth() : -1.0f)
        << " slot=" << (slot ? slot->GetLayoutWidth() : -1.0f)
        << " node=" << nodeWidget->GetLayoutWidth();
    EXPECT_GT(waveBar->GetLayoutHeight(), 10.0f)
        << "host=" << (host ? host->GetLayoutHeight() : -1.0f)
        << " card=" << (card ? card->GetLayoutHeight() : -1.0f)
        << " slot=" << (slot ? slot->GetLayoutHeight() : -1.0f)
        << " node=" << nodeWidget->GetLayoutHeight();

    const auto cssPath = ApplicationPaths::GetInstallAssetsRoot() / "UI/panels/LucAiCanvas/LucAiCanvas.css";
    std::string css;
    ASSERT_TRUE(ReadFileTextShared(cssPath, css));
    EXPECT_NE(css.find("height: calc(44px * var(--length-scale, 1));"), std::string::npos);
    EXPECT_NE(css.find(".lucai-run-strip"), std::string::npos);
}

TEST(LucAiCanvasTests, AudioWaveformBarScrubReportsMoveOnlyOnPointerMotionAndEndsDrag)
{
    UIRegistration::RegisterBuiltInControls();
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no headless graphics device";
    EngineCore& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
    {
        const TestUtils::ScopedTempDir project(TestUtils::MakeUniqueTempDirectory("lucai-wave-scrub"));
        ApplicationConfig config{};
        config.AssetDirectory = project.Path().string();
        config.WorkspaceDirectory = project.Path().string();
        config.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(config));
    }

    UIManager manager{device, &engine.GetAssetManager()};
    std::vector<std::pair<float, bool>> events;
    int dragEnds = 0;
    auto bar = std::make_unique<AudioWaveformBar>([&events](float ratio, bool isMove) {
        events.emplace_back(ratio, isMove);
    });
    bar->SetOnDragEnd([&dragEnds]() { ++dragEnds; });
    auto* barPtr = bar.get();
    barPtr->Style().Set(Style::Width, StyleLength::Px(200.0f));
    barPtr->Style().Set(Style::Height, StyleLength::Px(40.0f));
    manager.SetRoot(std::move(bar));
    manager.SetLayoutSizeOverride(200, 40);
    UILayoutAccess::SetLastLayoutRect(*barPtr, 0.0f, 0.0f, 200.0f, 40.0f);
    for (int i = 0; i < 4; ++i)
        manager.Update(1.0f / 60.0f, /*interactive=*/true);

    manager.OnMouseMove(50.0f, 20.0f);
    manager.Update(1.0f / 60.0f, /*interactive=*/true);
    manager.OnMouseButton(0, true);
    manager.Update(1.0f / 60.0f, /*interactive=*/true);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_NEAR(events[0].first, 0.25f, 1e-3f);
    EXPECT_FALSE(events[0].second);
    EXPECT_EQ(dragEnds, 0);

    // Holding stationary must not emit a move scrub event.
    manager.OnMouseMove(50.0f, 20.0f);
    manager.Update(1.0f / 60.0f, /*interactive=*/true);
    EXPECT_EQ(events.size(), 1u);

    // Moving the pointer emits isMove = true.
    manager.OnMouseMove(120.0f, 20.0f);
    manager.Update(1.0f / 60.0f, /*interactive=*/true);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_NEAR(events[1].first, 0.6f, 1e-3f);
    EXPECT_TRUE(events[1].second);

    // Releasing ends the drag so scrub audio stops cleanly.
    manager.OnMouseButton(0, false);
    manager.Update(1.0f / 60.0f, /*interactive=*/true);
    EXPECT_EQ(dragEnds, 1);

    // Bottom run strip matches top toolbar background.
    const auto cssPath = ApplicationPaths::GetInstallAssetsRoot() / "UI/panels/LucAiCanvas/LucAiCanvas.css";
    std::string css;
    ASSERT_TRUE(ReadFileTextShared(cssPath, css));
    const size_t stripPos = css.find(".lucai-run-strip");
    ASSERT_NE(stripPos, std::string::npos);
    const size_t blockEnd = css.find('}', stripPos);
    ASSERT_NE(blockEnd, std::string::npos);
    EXPECT_NE(css.substr(stripPos, blockEnd - stripPos).find("background-color: var(--lucai-background);"),
              std::string::npos);
}

TEST(LucAiCanvasTests, MinimapDragSupportsSubPixelPanAndToolbarAnchorsInspectorToggle)
{
    const TestUtils::ScopedTempDir workspace(TestUtils::MakeUniqueTempDirectory("lucai-minimap-toolbar"));
    std::filesystem::create_directories(workspace.Path() / "Assets");
    std::filesystem::create_directories(workspace.Path() / ".Editor");

    Graph::Model graph;
    graph.KindId = kGraphKind;
    auto a = Node("p-0", kPrompt, {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}});
    a.PositionX = 0.0f;
    a.PositionY = 0.0f;
    graph.Nodes.push_back(std::move(a));
    auto b = Node("p-1", kPrompt, {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}});
    b.PositionX = 10000.0f;
    b.PositionY = 6000.0f;
    graph.Nodes.push_back(std::move(b));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workspace.Path() / ".Editor/LucAiCanvas.graph", Graph::ToJson(graph)));

    UIRegistration::RegisterBuiltInControls();
    EngineCore& engine = EngineCore::GetInstance();
    const bool initializedHere = !engine.IsInitialized();
    if (initializedHere)
    {
        ApplicationConfig config{};
        config.AssetDirectory = (workspace.Path() / "Assets").string();
        config.WorkspaceDirectory = workspace.Path().string();
        config.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(config));
    }
    const auto editorRoot = GetCurrentEditorProjectPaths().projectEditorRoot;
    std::filesystem::create_directories(editorRoot);
    const auto workflowPath = editorRoot / "LucAiCanvas.graph";
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workflowPath, Graph::ToJson(graph)));
    struct WorkflowCleanup
    {
        std::filesystem::path Path;
        bool Active;
        ~WorkflowCleanup()
        {
            if (Active)
            {
                std::error_code ec;
                std::filesystem::remove(Path, ec);
            }
        }
    } cleanup{workflowPath, !initializedHere};

    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no headless graphics device";
    AssetManager& assets = engine.GetAssetManager();
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    assets.RegisterSource(editorSource);
    assets.WaitForStartupScan("editor");

    UIManager manager{device, &assets};
    auto ownedPanel = std::make_unique<LucAiCanvasPanel>();
    auto* panel = ownedPanel.get();
    manager.SetRoot(std::move(ownedPanel));
    manager.SetLayoutSizeOverride(640, 720);
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 640.0f, 720.0f);
    panel->OnPostLayout();
    for (int i = 0; i < 200 && !panel->FindById("LucAiToggleInspector"_sid); ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    for (int i = 0; i < 8; ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        manager.Update(1.0f / 60.0f, /*interactive=*/true);
    }

    UIElement* toggle = panel->FindById("LucAiToggleInspector"_sid);
    ASSERT_NE(toggle, nullptr);
    UIElement* toolbarEnd = toggle->GetParent();
    ASSERT_NE(toolbarEnd, nullptr);
    UIElement* toolbar = toolbarEnd->GetParent();
    ASSERT_NE(toolbar, nullptr);
    EXPECT_TRUE(toolbarEnd->HasClass("lucai-toolbar-end"));
    EXPECT_TRUE(toolbar->HasClass("lucai-toolbar"));
    const float toolbarRight = toolbar->GetLayoutX() + toolbar->GetLayoutWidth();
    const float toggleRight = toggle->GetLayoutX() + toggle->GetLayoutWidth();
    EXPECT_GE(toggleRight, toolbarRight - 16.0f);
    EXPECT_LE(toggle->GetLayoutY(), toolbar->GetLayoutY() + 12.0f);

    // Widen so the minimap overlay is well-sized and test sub-pixel viewport dragging.
    manager.SetLayoutSizeOverride(1280, 720);
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 1280.0f, 720.0f);
    for (int i = 0; i < 8; ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        manager.Update(1.0f / 60.0f, /*interactive=*/true);
    }

    GraphCanvas* canvas = nullptr;
    if (auto* host = panel->FindById("LucAiGraphHost"_sid))
        for (const auto& child : host->GetChildren())
            if ((canvas = dynamic_cast<GraphCanvas*>(child.get())))
                break;
    ASSERT_NE(canvas, nullptr);
    UIElement* mapHost = panel->FindById("LucAiMinimapHost"_sid);
    ASSERT_NE(mapHost, nullptr);
    ASSERT_FALSE(mapHost->GetChildren().empty());
    UIElement* minimap = mapHost->GetChildren().front().get();
    ASSERT_NE(minimap, nullptr);

    const float cw = canvas->GetLayoutWidth();
    const float ch = canvas->GetLayoutHeight();
    ASSERT_GT(cw, 1.0f);
    ASSERT_GT(ch, 1.0f);
    const float mw = minimap->GetLayoutWidth();
    const float mh = minimap->GetLayoutHeight();
    ASSERT_GT(mw, 16.0f);
    ASSERT_GT(mh, 16.0f);

    constexpr float kPad = 8.0f;
    const float bw = 10000.0f + GraphCanvas::GetNodeWidth(graph.Nodes.back());
    const float bh = 6000.0f + 240.0f;
    const float scale = std::min((mw - kPad * 2.0f) / bw, (mh - kPad * 2.0f) / bh);
    ASSERT_GT(scale, 0.0f);
    const float ox = minimap->GetLayoutX() + (mw - bw * scale) * 0.5f;
    const float oy = minimap->GetLayoutY() + (mh - bh * scale) * 0.5f;

    // Center the viewport on (5000, 3000) so the viewport box is squarely inside the minimap.
    const float startPanX = cw * 0.5f - 5000.0f;
    const float startPanY = ch * 0.5f - 3000.0f;
    canvas->SetPanZoom(startPanX, startPanY, 1.0f);
    float panX0 = 0.0f, panY0 = 0.0f, zoom0 = 1.0f;
    canvas->GetPanZoom(panX0, panY0, zoom0);

    const float pressX = ox + 5000.0f * scale;
    const float pressY = oy + 3000.0f * scale;
    manager.OnMouseMove(pressX, pressY);
    manager.OnMouseButton(0, true);
    manager.Update(1.0f / 60.0f, /*interactive=*/true);

    // Pressing inside the viewport rect preserves grab offset and does not snap.
    EXPECT_TRUE(canvas->IsFastPanning());
    float panXAfterPress = 0.0f, panYAfterPress = 0.0f, zoomAfterPress = 1.0f;
    canvas->GetPanZoom(panXAfterPress, panYAfterPress, zoomAfterPress);
    EXPECT_NEAR(panXAfterPress, panX0, 1e-2f);
    EXPECT_NEAR(panYAfterPress, panY0, 1e-2f);

    // A 0.5px move (previously dropped by the 0.75px deadzone) must pan smoothly.
    manager.OnMouseMove(pressX + 0.5f, pressY);
    manager.Update(1.0f / 60.0f, /*interactive=*/true);
    panel->Update();
    float panXAfterMove = 0.0f, panYAfterMove = 0.0f, zoomAfterMove = 1.0f;
    canvas->GetPanZoom(panXAfterMove, panYAfterMove, zoomAfterMove);
    EXPECT_LT(panXAfterMove, panX0 - 1.0f);

    manager.OnMouseButton(0, false);
    manager.Update(1.0f / 60.0f, /*interactive=*/true);
    EXPECT_FALSE(canvas->IsFastPanning());
}

TEST(LucAiCanvasTests, FastPanningQueriesPreviewProviderOnlyForVisibleCulledNodes)
{
    Graph::Model model;
    model.Viewport.Zoom = 1.0f;
    for (int i = 0; i < 80; ++i)
    {
        Graph::Node node;
        node.Id = "n-" + std::to_string(i);
        node.TypeId = kGenerate;
        node.PositionX = static_cast<float>(i * 400);
        node.PositionY = 0.0f;
        model.Nodes.push_back(std::move(node));
    }

    UIManager manager(nullptr, nullptr);
    manager.SetRoot(std::make_unique<UIElement>());
    auto canvasOwned = std::make_unique<GraphCanvas>(nullptr);
    GraphCanvas* canvas = canvasOwned.get();
    canvas->Style().Set(Style::Width, StyleLength::Px(800.0f));
    canvas->Style().Set(Style::Height, StyleLength::Px(600.0f));
    manager.GetRootElement()->AddChild(std::move(canvasOwned));
    canvas->SetModel(&model);
    canvas->SetPanZoom(-1.0f, 0.0f, 1.0f);
    canvas->SetPanZoom(0.0f, 0.0f, 1.0f);
    manager.Update(1.0f / 60.0f, /*interactive=*/false);

    std::vector<std::string> queried;
    canvas->SetFastPanPreviewProvider([&](const Graph::Node& node) -> std::string {
        queried.push_back(node.Id);
        return {};
    });

    std::vector<UI::UIPrimitive> prims;
    UI::PrimitiveEmitContext ctx{prims, 0u, 1.0f, nullptr, &manager};
    ResolvedStyle style;

    // Not fast-panning: provider must not be queried.
    canvas->OnGeneratePrimitives(ctx, style, 0.0f, 0.0f, 800.0f, 600.0f);
    EXPECT_TRUE(queried.empty());

    // Fast-panning with >64 nodes after jumping away from realized nodes:
    // only newly visible culled placeholder nodes (around x=8000) are queried.
    canvas->SetFastPanning(true);
    canvas->SetPanZoom(-8000.0f, 0.0f, 1.0f);
    canvas->OnGeneratePrimitives(ctx, style, 0.0f, 0.0f, 800.0f, 600.0f);
    EXPECT_FALSE(queried.empty());
    EXPECT_LT(queried.size(), 10u);
    EXPECT_EQ(std::find(queried.begin(), queried.end(), "n-0"), queried.end());
    EXPECT_EQ(std::find(queried.begin(), queried.end(), "n-79"), queried.end());
    canvas->SetFastPanning(false);
}

TEST(LucAiCanvasTests, MinimapSelectedDotTracksNodeSelectionChanges)
{
    const TestUtils::ScopedTempDir workspace(TestUtils::MakeUniqueTempDirectory("lucai-minimap-sel"));
    std::filesystem::create_directories(workspace.Path() / "Assets");
    std::filesystem::create_directories(workspace.Path() / ".Editor");

    Graph::Model graph;
    graph.KindId = kGraphKind;
    auto a = Node("p-0", kPrompt, {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}});
    a.PositionX = 0.0f;
    a.PositionY = 0.0f;
    graph.Nodes.push_back(std::move(a));
    auto b = Node("p-1", kPrompt, {{kPromptPort, Graph::PortDirection::Out, "prompt", {}, {}}});
    b.PositionX = 10000.0f;
    b.PositionY = 6000.0f;
    graph.Nodes.push_back(std::move(b));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workspace.Path() / ".Editor/LucAiCanvas.graph", Graph::ToJson(graph)));

    UIRegistration::RegisterBuiltInControls();
    EngineCore& engine = EngineCore::GetInstance();
    const bool initializedHere = !engine.IsInitialized();
    if (initializedHere)
    {
        ApplicationConfig config{};
        config.AssetDirectory = (workspace.Path() / "Assets").string();
        config.WorkspaceDirectory = workspace.Path().string();
        config.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(config));
    }
    const auto editorRoot = GetCurrentEditorProjectPaths().projectEditorRoot;
    std::filesystem::create_directories(editorRoot);
    const auto workflowPath = editorRoot / "LucAiCanvas.graph";
    ASSERT_TRUE(FileSystem::ReplaceFileContents(workflowPath, Graph::ToJson(graph)));
    struct WorkflowCleanup
    {
        std::filesystem::path Path;
        bool Active;
        ~WorkflowCleanup()
        {
            if (Active)
            {
                std::error_code ec;
                std::filesystem::remove(Path, ec);
            }
        }
    } cleanup{workflowPath, !initializedHere};

    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no headless graphics device";
    AssetManager& assets = engine.GetAssetManager();
    AssetSourceDesc editorSource;
    editorSource.Alias = "editor";
    editorSource.Root = ApplicationPaths::GetInstallAssetsRoot();
    assets.RegisterSource(editorSource);
    assets.WaitForStartupScan("editor");

    UIManager manager{device, &assets};
    auto ownedPanel = std::make_unique<LucAiCanvasPanel>();
    auto* panel = ownedPanel.get();
    manager.SetRoot(std::move(ownedPanel));
    manager.SetLayoutSizeOverride(1280, 720);
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 1280.0f, 720.0f);
    panel->OnPostLayout();
    for (int i = 0; i < 200 && !panel->FindById("LucAiMinimapHost"_sid); ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    for (int i = 0; i < 8; ++i)
    {
        assets.Update();
        manager.DrainDeferredActionsOnce();
        manager.Update(1.0f / 60.0f, /*interactive=*/true);
    }

    GraphCanvas* canvas = nullptr;
    if (auto* host = panel->FindById("LucAiGraphHost"_sid))
        for (const auto& child : host->GetChildren())
            if ((canvas = dynamic_cast<GraphCanvas*>(child.get())))
                break;
    ASSERT_NE(canvas, nullptr);
    UIElement* mapHost = panel->FindById("LucAiMinimapHost"_sid);
    ASSERT_NE(mapHost, nullptr);
    ASSERT_FALSE(mapHost->GetChildren().empty());
    UIElement* minimap = mapHost->GetChildren().front().get();
    ASSERT_NE(minimap, nullptr);

    auto findSelectedDot = [&]() -> std::optional<Mathematics::Vector2> {
        std::vector<UI::UIPrimitive> prims;
        UI::PrimitiveEmitContext ctx{prims, 0u, 1.0f, nullptr, &manager};
        ResolvedStyle style;
        minimap->OnGeneratePrimitives(ctx, style, 0.0f, 0.0f, 204.0f, 132.0f);
        for (const auto& p : prims)
        {
            if (std::fabs(p.W - 6.0f) < 0.25f && std::fabs(p.H - 6.0f) < 0.25f && p.Radii[0] > 2.5f)
                return Mathematics::Vector2{p.X, p.Y};
        }
        return std::nullopt;
    };

    canvas->SetSelectedNodeId("p-0");
    for (int i = 0; i < 4; ++i)
    {
        panel->Update();
        manager.Update(1.0f / 60.0f, /*interactive=*/true);
    }
    const auto dotA = findSelectedDot();
    ASSERT_TRUE(dotA.has_value());

    canvas->SetSelectedNodeId("p-1");
    for (int i = 0; i < 4; ++i)
    {
        panel->Update();
        manager.Update(1.0f / 60.0f, /*interactive=*/true);
    }
    const auto dotB = findSelectedDot();
    ASSERT_TRUE(dotB.has_value());
    EXPECT_GT(dotB->x, dotA->x + 40.0f);
    EXPECT_GT(dotB->y, dotA->y + 20.0f);

    canvas->SetSelectedNodeId("");
    for (int i = 0; i < 4; ++i)
    {
        panel->Update();
        manager.Update(1.0f / 60.0f, /*interactive=*/true);
    }
    EXPECT_FALSE(findSelectedDot().has_value());
}

} // namespace GameEngine::Editor::LucAi

namespace GameEngine::Editor
{
std::filesystem::path MakeNumberedFilePath(const std::filesystem::path& dir, const std::filesystem::path& fileName,
                                           std::span<const std::filesystem::path>)
{
    return dir / fileName;
}
bool SceneCollaborationSession::IsStarted() const { return false; }
std::optional<SceneCollaborationSession::BoardConnection> SceneCollaborationSession::GetBoardConnection(
    const std::filesystem::path&) const
{
    return std::nullopt;
}
#if !defined(__EMSCRIPTEN__)
void MediaWorkspacePanel::OpenInEditroom(const std::vector<std::filesystem::path>&) {}
#endif
} // namespace GameEngine::Editor
