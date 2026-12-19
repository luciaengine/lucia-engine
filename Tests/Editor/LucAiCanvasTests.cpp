#include "Panels/LucAiCanvas/CanvasImageGenerator.h"
#include "Panels/LucAiCanvas/CanvasWorkflow.h"

#include "AssetCore/GUID.h"

#include <gtest/gtest.h>

namespace GameEngine::Editor::LucAi
{
namespace
{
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
    RecordImageTake(*node, "Assets/Second.png");
    RecordImageTake(*node, "");
    RecordImageTake(*node, "Assets/Second.png");
    RecordImageTake(*node, "Assets/Third.png");

    Graph::Model saved;
    ASSERT_TRUE(Graph::FromJson(Graph::ToJson(graph), saved));
    const auto* reloaded = saved.FindNode("variant-a");
    ASSERT_NE(reloaded, nullptr);
    EXPECT_EQ(ImageParameter(*reloaded), "Assets/Third.png");
    EXPECT_EQ(ImageTakes(*reloaded), (std::vector<std::string>{
        "Assets/First.png", "Assets/Second.png", "Assets/Third.png"
    }));
}
} // namespace GameEngine::Editor::LucAi
