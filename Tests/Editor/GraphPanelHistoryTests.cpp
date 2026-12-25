#include "Panels/GraphPanel.h"

#include "Graph/GraphModel.h"
#include "Graph/GraphAsset.h"
#include "Platform/Shell.h"
#include "TestTempDir.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"
#include "UIElementSearch.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>

#include <gtest/gtest.h>

using namespace GameEngine;

namespace
{
std::filesystem::path s_SavePath;
std::uint32_t s_SaveDialogCalls = 0;

Graph::Model MakeModel(const std::string& nodeId, const std::string& value)
{
    Graph::Model model;
    model.KindId = Graph::kKindIdGameLogic;
    Graph::Node node;
    node.Id = nodeId;
    node.TypeId = "HistoryTestNode";
    node.Parameters["value"] = value;
    model.Nodes.push_back(std::move(node));
    Graph::Variable variable;
    variable.Name = "Parameter";
    variable.Type = "float";
    variable.Value = "0";
    model.Variables.push_back(std::move(variable));
    return model;
}

bool BuildHistorySample(Graph::Model& model)
{
    model = MakeModel("sample", "0");
    return true;
}

using EditorTesting::FindLabel;

class HistoryGraphPanel final : public GraphPanel
{
public:
    using GraphPanel::Canvas;
    using GraphPanel::RootModel;
    using GraphPanel::CommitLiveGraphMutation;

    HistoryGraphPanel() : GraphPanel(Graph::kKindIdGameLogic)
    {
        GraphKindHooks hooks;
        hooks.Sample.Label = "History Sample";
        hooks.Sample.Build = BuildHistorySample;
        SetKindHooks(std::move(hooks));
        SetupUI();
        RootModel() = MakeModel("node", "0");
        Canvas()->SetModel(&RootModel());
    }

    std::string Value(const std::string& nodeId = "node") const
    {
        const Graph::Node* node = ActiveGraphModel()->FindNode(nodeId);
        return node ? node->Parameters.GetString("value", "") : "missing";
    }

    void LoadSample()
    {
        Label* label = FindLabel(*this, "History Sample");
        ASSERT_NE(label, nullptr);
        UIElement* parent = label;
        while (parent && !dynamic_cast<Button*>(parent))
            parent = parent->GetParent();
        ASSERT_NE(parent, nullptr);
        UIEvent click{};
        click.Id = kEventButtonClick;
        parent->DispatchEvent(click);
        GetOwnerManager()->DrainDeferredActionsOnce();
    }
};

class GraphPanelHistoryTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        s_SavePath = Directory.Path() / "first.graph";
        s_SaveDialogCalls = 0;
        Manager.SetRoot(std::make_unique<UIElement>());
        auto panel = std::make_unique<HistoryGraphPanel>();
        Panel = panel.get();
        Panel->SetUndoRedoService(&History);
        Manager.GetRootElement()->AddChild(std::move(panel));
    }

    void TearDown() override
    {
        Manager.DrainDeferredActionsOnce();
    }

    TestUtils::ScopedTempDir Directory{TestUtils::MakeUniqueTempDirectory("GraphPanelHistoryTests")};
    Editor::UndoRedoService History;
    UIManager Manager{nullptr};
    HistoryGraphPanel* Panel = nullptr;
};

TEST_F(GraphPanelHistoryTests, DiscreteCommandSurvivesTheFirstSave)
{
    ASSERT_TRUE(Panel->GetCurrentGraphPath().empty());
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "1"));
    ASSERT_TRUE(Panel->SaveGraph());
    ASSERT_FALSE(Panel->GetCurrentGraphPath().empty());
    ASSERT_TRUE(std::filesystem::exists(Panel->GetCurrentGraphPath()));
    EXPECT_EQ(s_SaveDialogCalls, 1u);
    History.Undo();
    EXPECT_EQ(Panel->Value(), "0");
    EXPECT_TRUE(Panel->HasUnsavedChanges());
    History.Redo();
    EXPECT_EQ(Panel->Value(), "1");
    EXPECT_TRUE(Panel->SaveGraph());
    EXPECT_EQ(s_SaveDialogCalls, 1u);
}

TEST_F(GraphPanelHistoryTests, InteractiveParameterSnapshotSurvivesTheFirstSave)
{
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "1", false));
    ASSERT_TRUE(Panel->SaveGraph());
    History.Undo();
    EXPECT_EQ(Panel->Value(), "0");
    History.Redo();
    EXPECT_EQ(Panel->Value(), "1");
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "2", false));
    ASSERT_TRUE(Panel->SaveGraph());
    History.Undo();
    EXPECT_EQ(Panel->Value(), "1");
    History.Undo();
    EXPECT_EQ(Panel->Value(), "0");
}

TEST_F(GraphPanelHistoryTests, InteractiveVariableSnapshotSurvivesTheFirstSave)
{
    ASSERT_TRUE(Panel->EditGraphVariableFromInspector("Parameter", "2", false));
    ASSERT_TRUE(Panel->SaveGraph());
    History.Undo();
    EXPECT_EQ(Panel->ActiveGraphModel()->Variables.front().Value, "0");
    History.Redo();
    EXPECT_EQ(Panel->ActiveGraphModel()->Variables.front().Value, "2");
}

TEST_F(GraphPanelHistoryTests, UnsavedSampleCommandsSurviveTheFirstSave)
{
    Panel->LoadSample();
    ASSERT_TRUE(Panel->GetCurrentGraphPath().empty());
    ASSERT_EQ(Panel->Value("sample"), "0");
    ASSERT_TRUE(Panel->SetNodeParameter("sample", "value", "3"));
    ASSERT_TRUE(Panel->SaveGraph());
    History.Undo();
    EXPECT_EQ(Panel->Value("sample"), "0");
    History.Redo();
    EXPECT_EQ(Panel->Value("sample"), "3");
}

TEST_F(GraphPanelHistoryTests, ReplacingAnUnsavedDocumentPassesOverItsOldCommands)
{
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "1"));
    Panel->LoadSample();
    ASSERT_EQ(Panel->Value("sample"), "0");
    History.Undo();
    EXPECT_EQ(Panel->Value("sample"), "0");
    EXPECT_EQ(Panel->Value(), "missing");
    EXPECT_FALSE(History.CanUndo()) << "the step of the replaced graph writes nothing and moves";
    EXPECT_TRUE(History.GetLastError().empty());
}

TEST_F(GraphPanelHistoryTests, ReloadingTheSamePathPassesOverThePreviousDocumentHistory)
{
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "1"));
    ASSERT_TRUE(Panel->SaveGraph());
    const auto path = Panel->GetCurrentGraphPath();
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "2"));
    ASSERT_TRUE(SaveGraphToPath(MakeModel("node", "9"), path));
    ASSERT_TRUE(Panel->OpenGraph(path));
    History.Undo();
    EXPECT_EQ(Panel->Value(), "9");
    EXPECT_TRUE(History.GetLastError().empty());
}

TEST_F(GraphPanelHistoryTests, FailedOpenKeepsTheCurrentHistoryValid)
{
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "1"));
    EXPECT_FALSE(Panel->OpenGraph(Directory.Path() / "missing.graph"));
    History.Undo();
    EXPECT_EQ(Panel->Value(), "0");
    EXPECT_TRUE(History.GetLastError().empty());
}

TEST_F(GraphPanelHistoryTests, ReplacingAnUnsavedDocumentSettlesAndPassesOverItsInteractiveEdit)
{
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "1", false));
    Panel->LoadSample();
    ASSERT_EQ(Panel->Value("sample"), "0");
    EXPECT_FALSE(History.HasPendingEdit());
    History.Undo();
    EXPECT_EQ(Panel->Value("sample"), "0");
    EXPECT_TRUE(History.GetLastError().empty());
    ASSERT_TRUE(Panel->SetNodeParameter("sample", "value", "2", false));
    ASSERT_TRUE(Panel->SaveGraph());
    History.Undo();
    EXPECT_EQ(Panel->Value("sample"), "0");
    EXPECT_TRUE(History.GetLastError().empty());
}

TEST_F(GraphPanelHistoryTests, CancelingTheFirstSaveKeepsTheCurrentHistoryValid)
{
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "1", false));
    s_SavePath.clear();
    EXPECT_FALSE(Panel->SaveGraph());
    EXPECT_TRUE(Panel->GetCurrentGraphPath().empty());
    EXPECT_EQ(s_SaveDialogCalls, 1u);
    History.Undo();
    EXPECT_EQ(Panel->Value(), "0");
    EXPECT_TRUE(History.GetLastError().empty());
}
TEST_F(GraphPanelHistoryTests, CommittingAnotherParameterSettlesThePreviewBeforeWriting)
{
    Panel->RootModel().FindNode("node")->Parameters["other"] = "0";
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "1", false));
    ASSERT_TRUE(Panel->SetNodeParameter("node", "other", "2", true));
    History.Undo();
    EXPECT_EQ(Panel->Value(), "1");
    EXPECT_EQ(Panel->RootModel().FindNode("node")->Parameters.GetString("other", ""), "0");
    History.Undo();
    EXPECT_EQ(Panel->Value(), "0");
    History.Redo();
    EXPECT_EQ(Panel->Value(), "1");
    EXPECT_EQ(Panel->RootModel().FindNode("node")->Parameters.GetString("other", ""), "0");
    History.Redo();
    EXPECT_EQ(Panel->RootModel().FindNode("node")->Parameters.GetString("other", ""), "2");
}

TEST_F(GraphPanelHistoryTests, LiveMutationSettlesThePreviewBeforeCapturingItsBeforeState)
{
    Panel->RootModel().FindNode("node")->Parameters["other"] = "0";
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "1", false));
    Panel->CommitLiveGraphMutation("Set Other", [panel = Panel]() {
        panel->RootModel().FindNode("node")->Parameters["other"] = "2";
    });
    History.Undo();
    History.Undo();
    EXPECT_EQ(Panel->Value(), "0");
    History.Redo();
    EXPECT_EQ(Panel->Value(), "1");
    EXPECT_EQ(Panel->RootModel().FindNode("node")->Parameters.GetString("other", ""), "0");
    History.Redo();
    EXPECT_EQ(Panel->RootModel().FindNode("node")->Parameters.GetString("other", ""), "2");
}

TEST_F(GraphPanelHistoryTests, AVariableCommitDoesNotEnterThePendingParameterRevision)
{
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "1", false));
    ASSERT_TRUE(Panel->EditGraphVariableFromInspector("Parameter", "2", true));
    History.Undo();
    History.Undo();
    History.Redo();
    EXPECT_EQ(Panel->Value(), "1");
    EXPECT_EQ(Panel->ActiveGraphModel()->Variables.front().Value, "0");
    History.Redo();
    EXPECT_EQ(Panel->ActiveGraphModel()->Variables.front().Value, "2");
}

TEST_F(GraphPanelHistoryTests, CommittingTheSameParameterFinishesOneGesture)
{
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "1", false));
    ASSERT_TRUE(Panel->SetNodeParameter("node", "value", "2", true));
    History.CommitPendingEdit();
    EXPECT_EQ(History.GetUndoCount(), 1u);
    History.Undo();
    EXPECT_EQ(Panel->Value(), "0");
    History.Redo();
    EXPECT_EQ(Panel->Value(), "2");
}

TEST_F(GraphPanelHistoryTests, AutoLayoutButtonArrangesNodesWithUndoAndNoOpGuard)
{
    Graph::Model model;
    model.KindId = Graph::kKindIdGameLogic;
    Graph::Node src;
    src.Id = "src";
    src.TypeId = "HistoryTestNode";
    src.PositionX = 600.0f;
    src.PositionY = 300.0f;
    Graph::Port outPort;
    outPort.Id = "out";
    outPort.Direction = Graph::PortDirection::Out;
    outPort.DataType = "float";
    src.Ports.push_back(outPort);

    Graph::Node dst;
    dst.Id = "dst";
    dst.TypeId = "HistoryTestNode";
    dst.PositionX = 0.0f;
    dst.PositionY = 0.0f;
    Graph::Port inPort;
    inPort.Id = "in";
    inPort.Direction = Graph::PortDirection::In;
    inPort.DataType = "float";
    dst.Ports.push_back(inPort);

    Graph::Edge edge;
    edge.Id = "e1";
    edge.SourceNodeId = "src";
    edge.SourcePortId = "out";
    edge.TargetNodeId = "dst";
    edge.TargetPortId = "in";

    model.Nodes.push_back(src);
    model.Nodes.push_back(dst);
    model.Links.push_back(edge);

    Panel->RootModel() = model;
    Panel->Canvas()->SetModel(&Panel->RootModel());

    UIElement* button = Panel->FindById("NodeGraphAutoLayoutButton"_sid);
    ASSERT_NE(button, nullptr);

    UIEvent click{};
    click.Id = kEventButtonClick;
    button->DispatchEvent(click);

    EXPECT_LT(Panel->RootModel().FindNode("src")->PositionX,
              Panel->RootModel().FindNode("dst")->PositionX);
    EXPECT_EQ(History.GetUndoCount(), 1u);

    const float laidOutSrcX = Panel->RootModel().FindNode("src")->PositionX;
    const float laidOutDstX = Panel->RootModel().FindNode("dst")->PositionX;

    // Clicking again when already laid out must be a no-op with no extra undo entry.
    button->DispatchEvent(click);
    EXPECT_EQ(History.GetUndoCount(), 1u);

    History.Undo();
    EXPECT_FLOAT_EQ(Panel->RootModel().FindNode("src")->PositionX, 600.0f);
    EXPECT_FLOAT_EQ(Panel->RootModel().FindNode("dst")->PositionX, 0.0f);

    History.Redo();
    EXPECT_FLOAT_EQ(Panel->RootModel().FindNode("src")->PositionX, laidOutSrcX);
    EXPECT_FLOAT_EQ(Panel->RootModel().FindNode("dst")->PositionX, laidOutDstX);
}

} // namespace

namespace GameEngine::Platform
{
// The test chooses a destination while GraphPanel performs its normal save and history work.
std::filesystem::path SaveFile(const std::filesystem::path&, const char*, const char*)
{
    ++s_SaveDialogCalls;
    return std::exchange(s_SavePath, {});
}
} // namespace GameEngine::Platform
