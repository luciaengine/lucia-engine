#include "Graph/GraphCanvas.h"

#include "Graph/GraphModel.h"
#include "Graph/GraphNode/GraphNodeRegistry.h"
#include "Graph/GraphPortedNode.h"
#include "Input/InputSystem.h"
#include "Mathematics/BezierCurve.h"
#include "Mathematics/Rect.h"
#include "Mathematics/Vector2.h"
#include "UI/Internal/LayoutAccess.h"
#include "UI/ResolvedStyle.h"
#include "UI/StyleProperties.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"
#include "UI/UIPrimitive.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

using namespace GameEngine;

namespace
{
constexpr float kCanvasWidthPx = 1200.0f;
constexpr float kCanvasHeightPx = 800.0f;
// The canvas paints the moving dot of a transition pulse in this color.
constexpr uint32_t kPulseDotColorArgb = 0xFFFFD37Au;

Graph::Port MakePort(const std::string& id, Graph::PortDirection direction)
{
    Graph::Port port;
    port.Id = id;
    port.Direction = direction;
    port.DataType = "float";
    return port;
}

Graph::Node MakeNode(const std::string& id, float x, float y, std::vector<Graph::Port> ports)
{
    Graph::Node node;
    node.Id = id;
    node.TypeId = "CanvasTestNode";
    node.PositionX = x;
    node.PositionY = y;
    node.Ports = std::move(ports);
    return node;
}

Graph::Edge MakeLink(const std::string& id, const std::string& target, const std::string& targetPort)
{
    Graph::Edge link;
    link.Id = id;
    link.SourceNodeId = "a";
    link.SourcePortId = "out";
    link.TargetNodeId = target;
    link.TargetPortId = targetPort;
    return link;
}

// Node "a" feeds "b" through link "ab" and "c" through link "ac".
Graph::Model MakeModel()
{
    Graph::Model model;
    model.Nodes.push_back(MakeNode("a", 0.0f, 0.0f, {MakePort("out", Graph::PortDirection::Out)}));
    model.Nodes.push_back(MakeNode("b", 480.0f, 0.0f,
                                   {MakePort("in1", Graph::PortDirection::In),
                                    MakePort("in2", Graph::PortDirection::In)}));
    model.Nodes.push_back(MakeNode("c", 480.0f, 320.0f, {MakePort("in1", Graph::PortDirection::In)}));
    model.Links.push_back(MakeLink("ab", "b", "in1"));
    model.Links.push_back(MakeLink("ac", "c", "in1"));
    return model;
}

void EraseLink(Graph::Model& model, const std::string& linkId)
{
    std::erase_if(model.Links, [&linkId](const Graph::Edge& link) { return link.Id == linkId; });
}

bool HasNodeWidget(const UIElement& element, const std::string& nodeId)
{
    if (const auto* node = dynamic_cast<const GraphPortedNode*>(&element); node && node->GetModelNodeId() == nodeId)
        return true;
    for (const auto& child : element.GetChildren())
        if (HasNodeWidget(*child, nodeId))
            return true;
    return false;
}

UIElement* NodeLayer(GraphCanvas& canvas)
{
    for (const auto& child : canvas.GetChildren())
        if (child->HasClass("graph-node-layer"))
            return child.get();
    return nullptr;
}

std::vector<UI::UIPrimitive> Draw(GraphCanvas& canvas)
{
    std::vector<UI::UIPrimitive> primitives;
    UI::PrimitiveEmitContext context{primitives, 0, 1.0f};
    const ResolvedStyle style{};
    canvas.OnGeneratePrimitives(context, style, 0.0f, 0.0f, kCanvasWidthPx, kCanvasHeightPx);
    return primitives;
}

bool IsWire(const UI::UIPrimitive& primitive)
{
    const UI::PrimitiveMode mode = UI::GetMode(primitive.ModeAndFlags);
    return mode == UI::PrimitiveMode::Line || mode == UI::PrimitiveMode::Bezier;
}

size_t WireCount(const std::vector<UI::UIPrimitive>& primitives)
{
    return static_cast<size_t>(std::count_if(primitives.begin(), primitives.end(), IsWire));
}

// The two end points of every wire piece, in draw order.
std::vector<Mathematics::Vector2> WireEnds(const std::vector<UI::UIPrimitive>& primitives)
{
    std::vector<Mathematics::Vector2> ends;
    for (const UI::UIPrimitive& primitive : primitives)
    {
        if (!IsWire(primitive))
            continue;
        ends.emplace_back(primitive.UvRect[0], primitive.UvRect[1]);
        ends.emplace_back(primitive.UvRect[2], primitive.UvRect[3]);
    }
    return ends;
}

void SendPointer(GraphCanvas& canvas, EventId id, Mathematics::Vector2 position)
{
    UIEvent event{.Id = id, .X = position.x, .Y = position.y};
    canvas.DispatchEvent(event);
}

void Click(GraphCanvas& canvas, Mathematics::Vector2 position)
{
    SendPointer(canvas, kEventMouseDown, position);
    SendPointer(canvas, kEventMouseUp, position);
}

size_t PulseDotCount(const std::vector<UI::UIPrimitive>& primitives)
{
    const uint32_t color = UI::PackFromARGB(kPulseDotColorArgb);
    return static_cast<size_t>(std::count_if(primitives.begin(), primitives.end(),
        [color](const UI::UIPrimitive& primitive)
        { return UI::GetMode(primitive.ModeAndFlags) == UI::PrimitiveMode::Rect && primitive.FillColor == color; }));
}

class GraphCanvasTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Manager.SetRoot(std::make_unique<UIElement>());
        auto canvas = std::make_unique<GraphCanvas>(&Model);
        Canvas = canvas.get();
        Manager.GetRootElement()->AddChild(std::move(canvas));
    }

    Graph::Model Model = MakeModel();
    UIManager Manager{nullptr};
    GraphCanvas* Canvas = nullptr;
};

constexpr auto kWireDropTestKind = "wire_drop_test";

void RegisterWireDropTestNodes()
{
    using Graph::PortDirection;
    auto& registry = GraphNodeRegistry::Get();
    registry.Register(kWireDropTestKind, {.TypeId = "Prompt", .DisplayName = "Prompt", .Category = "Input",
        .Ports = {{.Id = "prompt", .Direction = PortDirection::Out, .DataType = "prompt"}}});
    registry.Register(kWireDropTestKind, {.TypeId = "Reference", .DisplayName = "Reference", .Category = "Input",
        .Ports = {{.Id = "image", .Direction = PortDirection::Out, .DataType = "image"}}});
    registry.Register(kWireDropTestKind, {.TypeId = "Generate", .DisplayName = "Generate", .Category = "Image",
        .Ports = {{.Id = "prompt", .Direction = PortDirection::In, .DataType = "prompt"},
                  {.Id = "reference", .Direction = PortDirection::In, .DataType = "image"},
                  {.Id = "image", .Direction = PortDirection::Out, .DataType = "image"}}});
}

TEST_F(GraphCanvasTests, AWireDropCreatesAndConnectsTheOnlyCompatibleNodeAtTheRelease)
{
    RegisterWireDropTestNodes();
    Model.KindId = kWireDropTestKind;
    Model.Links.clear();
    Model.Nodes = {GraphNodeRegistry::Get().CreateNode(Model.KindId, "Prompt", "prompt", 0.0f, 0.0f)};
    Canvas->RebuildNodeWidgets();
    UILayoutAccess::SetLastLayoutRect(*Canvas, 0.0f, 0.0f, kCanvasWidthPx, kCanvasHeightPx);
    Canvas->SetPanZoom(20.0f, 10.0f, 1.0f);
    const GraphCanvas::WireDrop drop{{620.0f, 340.0f}, "prompt", "prompt", false};

    const auto choices = Canvas->GetWireDropChoices(drop);
    ASSERT_EQ(choices.size(), 1u);
    EXPECT_EQ(choices.front().TypeId, "Generate");
    Canvas->AddNodeFromWireDrop(drop, choices.front());

    ASSERT_EQ(Model.Nodes.size(), 2u);
    ASSERT_EQ(Model.Links.size(), 1u);
    EXPECT_EQ(Model.Links.front().SourceNodeId, "prompt");
    EXPECT_EQ(Model.Links.front().TargetNodeId, Model.Nodes.back().Id);
    EXPECT_EQ(Model.Links.front().TargetPortId, "prompt");
    EXPECT_EQ(Model.Nodes.back().PositionX, 500.0f);
    EXPECT_EQ(Model.Nodes.back().PositionY, 300.0f);
    EXPECT_EQ(Canvas->GetSelectedNodeId(), Model.Nodes.back().Id);
}

TEST_F(GraphCanvasTests, AnInputWireDropOffersBothImageSourcesAndConnectsTheOneChosen)
{
    RegisterWireDropTestNodes();
    Model.KindId = kWireDropTestKind;
    Model.Links.clear();
    Model.Nodes = {GraphNodeRegistry::Get().CreateNode(Model.KindId, "Generate", "output", 500.0f, 300.0f)};
    Canvas->RebuildNodeWidgets();
    UILayoutAccess::SetLastLayoutRect(*Canvas, 0.0f, 0.0f, kCanvasWidthPx, kCanvasHeightPx);
    const GraphCanvas::WireDrop drop{{240.0f, 330.0f}, "output", "reference", true};

    const auto choices = Canvas->GetWireDropChoices(drop);
    ASSERT_EQ(choices.size(), 2u);
    EXPECT_NE(std::ranges::find(choices, "Generate", &GraphCanvas::WireDropChoice::TypeId), choices.end());
    const auto reference = std::ranges::find(choices, "Reference", &GraphCanvas::WireDropChoice::TypeId);
    ASSERT_NE(reference, choices.end());

    Canvas->AddNodeFromWireDrop(drop, *reference);

    ASSERT_EQ(Model.Links.size(), 1u);
    EXPECT_EQ(Model.Links.front().SourceNodeId, Model.Nodes.back().Id);
    EXPECT_EQ(Model.Links.front().SourcePortId, "image");
    EXPECT_EQ(Model.Links.front().TargetNodeId, "output");
    EXPECT_EQ(Model.Links.front().TargetPortId, "reference");
}

TEST_F(GraphCanvasTests, RebuildingTheWidgetsDropsOnlyTheWidgetOfANodeThatLeftTheModel)
{
    ASSERT_TRUE(HasNodeWidget(*Canvas, "a"));
    ASSERT_TRUE(HasNodeWidget(*Canvas, "c"));
    EraseLink(Model, "ac");
    std::erase_if(Model.Nodes, [](const Graph::Node& node) { return node.Id == "c"; });

    Canvas->RebuildNodeWidgets();

    EXPECT_FALSE(HasNodeWidget(*Canvas, "c"));
    EXPECT_TRUE(HasNodeWidget(*Canvas, "a"));
    EXPECT_TRUE(HasNodeWidget(*Canvas, "b"));
}

TEST_F(GraphCanvasTests, DeletedNodesStayHiddenUntilTheDeferredDeleteRemovesThem)
{
    Canvas->SetSelectedNodeId("b");
    Canvas->DeleteSelectedNodes();
    Canvas->RebuildNodeWidgets();

    EXPECT_FALSE(HasNodeWidget(*Canvas, "b")) << "a rebuild before the flush must not bring the deleted node back";
    ASSERT_NE(Model.FindNode("b"), nullptr) << "the model changes only at the flush";

    Canvas->FlushDeferredModelMutation(); // the hidden node gets one painted frame first
    Canvas->FlushDeferredModelMutation();

    EXPECT_EQ(Model.FindNode("b"), nullptr);
    ASSERT_EQ(Model.Links.size(), 1u);
    EXPECT_EQ(Model.Links.front().Id, "ac");
    EXPECT_TRUE(HasNodeWidget(*Canvas, "a"));
    EXPECT_TRUE(HasNodeWidget(*Canvas, "c"));
}

TEST_F(GraphCanvasTests, ADeletedLinkIsNotDrawnWhileItsDeleteWaits)
{
    ASSERT_EQ(WireCount(Draw(*Canvas)), 2u);
    Canvas->SetSelectedLinkId("ab");
    Canvas->DeleteSelectedLink();

    EXPECT_EQ(WireCount(Draw(*Canvas)), 1u);
    ASSERT_EQ(Model.Links.size(), 2u) << "the model changes only at the flush";

    Canvas->FlushDeferredModelMutation();
    Canvas->FlushDeferredModelMutation();

    ASSERT_EQ(Model.Links.size(), 1u);
    EXPECT_EQ(Model.Links.front().Id, "ac");
    EXPECT_EQ(WireCount(Draw(*Canvas)), 1u);
}

TEST_F(GraphCanvasTests, ATransitionPulseDrawsItsDotUntilItFades)
{
    ASSERT_EQ(PulseDotCount(Draw(*Canvas)), 0u);
    Canvas->AddRuntimeTransitionPulses({"ab"});
    EXPECT_EQ(PulseDotCount(Draw(*Canvas)), 1u);

    Canvas->TickRuntimeTransitionAnimation(0.5f);
    EXPECT_EQ(PulseDotCount(Draw(*Canvas)), 1u);

    Canvas->TickRuntimeTransitionAnimation(1.0f);
    EXPECT_EQ(PulseDotCount(Draw(*Canvas)), 0u);
}

TEST_F(GraphCanvasTests, AddingARunningPulseAgainDoesNotRestartItsFade)
{
    Canvas->AddRuntimeTransitionPulses({"ab"});
    Canvas->TickRuntimeTransitionAnimation(0.5f);
    Canvas->AddRuntimeTransitionPulses({"ab"});
    Canvas->TickRuntimeTransitionAnimation(1.0f);

    EXPECT_EQ(PulseDotCount(Draw(*Canvas)), 0u) << "the second add must not give the running pulse a new fade";
}

TEST_F(GraphCanvasTests, ReconcilingKeepsTheSelectionAndPulsesOfWhatTheModelStillHas)
{
    Canvas->AddRuntimeTransitionPulses({"ab", "ac"});
    Canvas->SetSelectedNodeId("a");
    const Graph::Edge removed = Model.Links.front();
    EraseLink(Model, removed.Id);

    Canvas->ReconcileStateWithModel();

    EXPECT_TRUE(Canvas->IsNodeSelected("a"));
    Model.Links.push_back(removed);
    EXPECT_EQ(PulseDotCount(Draw(*Canvas)), 1u) << "the pulse of the removed link must not come back with it";
}

TEST_F(GraphCanvasTests, StraightAndCurvedWiresSelectOnlyOnTheirPaintedPathAtEachZoom)
{
    EraseLink(Model, "ab");
    ASSERT_EQ(Canvas->GetWireStyle(), GraphCanvas::WireStyle::Curved);
    for (float zoom : {GraphCanvas::kMinZoom, 1.0f, 1.5f})
    {
        SCOPED_TRACE(zoom);
        Canvas->SetPanZoom(34.0f, 12.0f, zoom);
        Canvas->SetWireStyle(GraphCanvas::WireStyle::Curved);
        const auto curved = Draw(*Canvas);
        ASSERT_EQ(WireCount(curved), 1u);
        const auto& curve = *std::ranges::find_if(curved, IsWire);
        ASSERT_EQ(UI::GetMode(curve.ModeAndFlags), UI::PrimitiveMode::Bezier);
        const auto ends = WireEnds(curved);
        // The middle of this link belongs to both paths. A quarter of the way along they separate.
        const auto onCurve = Math::CubicBezier(ends.front(), {curve.BorderWidths[0], curve.BorderWidths[1]},
                                              {curve.BorderWidths[2], curve.BorderWidths[3]}, ends.back(), 0.25f);
        const auto onLine = Mathematics::Lerp(ends.front(), ends.back(), 0.25f);
        Click(*Canvas, onLine);
        EXPECT_TRUE(Canvas->GetSelectedLinkId().empty());
        Click(*Canvas, onCurve);
        ASSERT_EQ(Canvas->GetSelectedLinkId(), "ac");

        Canvas->SetWireStyle(GraphCanvas::WireStyle::Straight);
        EXPECT_EQ(Canvas->GetSelectedLinkId(), "ac");
        const auto straight = Draw(*Canvas);
        ASSERT_EQ(WireEnds(straight), ends);
        EXPECT_EQ(UI::GetMode(std::ranges::find_if(straight, IsWire)->ModeAndFlags), UI::PrimitiveMode::Line);
        Click(*Canvas, onCurve);
        EXPECT_TRUE(Canvas->GetSelectedLinkId().empty());
        Click(*Canvas, onLine);
        EXPECT_EQ(Canvas->GetSelectedLinkId(), "ac");

        Canvas->AddClass("graph-hide-wires");
        EXPECT_EQ(WireCount(Draw(*Canvas)), 0u);
        Click(*Canvas, onLine);
        EXPECT_TRUE(Canvas->GetSelectedLinkId().empty());
        Canvas->RemoveClass("graph-hide-wires");
    }
}

TEST_F(GraphCanvasTests, DraggingFromEitherPortPreviewsTheChosenWireStyle)
{
    EraseLink(Model, "ab");
    UILayoutAccess::SetLastLayoutRect(*Canvas, 0.0f, 0.0f, kCanvasWidthPx, kCanvasHeightPx);
    for (const auto style : {GraphCanvas::WireStyle::Curved, GraphCanvas::WireStyle::Straight})
    {
        Canvas->SetWireStyle(style);
        const auto mode = style == GraphCanvas::WireStyle::Straight ? UI::PrimitiveMode::Line : UI::PrimitiveMode::Bezier;
        for (const bool fromInput : {false, true})
        {
            Canvas->SetPanZoom(20.0f, 16.0f, fromInput ? 0.75f : 1.5f);
            const auto ends = WireEnds(Draw(*Canvas));
            ASSERT_EQ(ends.size(), 2u);
            Model.Links.clear();
            SendPointer(*Canvas, kEventMouseDown, ends[fromInput ? 1 : 0]);
            SendPointer(*Canvas, kEventMouseMove, ends[fromInput ? 0 : 1]);
            const auto preview = Draw(*Canvas);
            ASSERT_EQ(WireEnds(preview), ends);
            EXPECT_EQ(UI::GetMode(std::ranges::find_if(preview, IsWire)->ModeAndFlags), mode);
            SendPointer(*Canvas, kEventMouseUp, ends[fromInput ? 0 : 1]);
            ASSERT_EQ(Model.Links.size(), 1u);
            EXPECT_EQ(WireEnds(Draw(*Canvas)), ends);
        }
    }
}

std::vector<Mathematics::Vector2> DrawOrthogonalWire(GraphCanvas& canvas)
{
    const bool rounded = GraphCanvas::GetConnectionRoundedCorners();
    GraphCanvas::SetConnectionRoundedCorners(false);
    auto ends = WireEnds(Draw(canvas));
    GraphCanvas::SetConnectionRoundedCorners(rounded);
    for (size_t start = 0; start < ends.size(); start += 2)
    {
        const auto delta = ends[start + 1] - ends[start];
        EXPECT_TRUE(delta.x == 0.0f || delta.y == 0.0f);
        if (start > 0)
            EXPECT_EQ(ends[start - 1], ends[start]);
    }
    return ends;
}

TEST_F(GraphCanvasTests, OrthogonalWiresTurnAtRightAnglesWhileDraggingFromEitherPortAndAfterDrop)
{
    EraseLink(Model, "ab");
    UILayoutAccess::SetLastLayoutRect(*Canvas, 0.0f, 0.0f, kCanvasWidthPx, kCanvasHeightPx);
    Canvas->SetWireStyle(GraphCanvas::WireStyle::Orthogonal);
    for (const bool fromInput : {false, true})
    {
        Canvas->SetPanZoom(20.0f, 16.0f, fromInput ? 0.75f : 1.5f);
        const auto route = DrawOrthogonalWire(*Canvas);
        ASSERT_GE(route.size(), 6u);
        Model.Links.clear();
        const auto anchor = fromInput ? route.back() : route.front();
        const auto target = fromInput ? route.front() : route.back();
        SendPointer(*Canvas, kEventMouseDown, anchor);
        SendPointer(*Canvas, kEventMouseMove, target);
        const auto preview = DrawOrthogonalWire(*Canvas);
        ASSERT_GE(preview.size(), 6u);
        EXPECT_EQ(preview.front(), route.front());
        EXPECT_EQ(preview.back(), route.back());
        SendPointer(*Canvas, kEventMouseUp, target);
        ASSERT_EQ(Model.Links.size(), 1u);
        EXPECT_EQ(DrawOrthogonalWire(*Canvas), route);
    }
}

TEST_F(GraphCanvasTests, RetargetingALinkRedrawsItsOrthogonalWireAtTheNewPort)
{
    Canvas->SetWireStyle(GraphCanvas::WireStyle::Orthogonal);
    const std::vector<Mathematics::Vector2> before = WireEnds(Draw(*Canvas));
    ASSERT_FALSE(before.empty());

    Model.Links.front().TargetPortId = "in2";

    EXPECT_NE(WireEnds(Draw(*Canvas)), before) << "only the link's port id changed, and the wire must follow it";
}

TEST_F(GraphCanvasTests, ANodeTitleAlignmentReachesEveryOpenCanvas)
{
    const std::string original = GraphCanvas::GetNodeHeaderAlignment();
    const std::string other = original == "center" ? "right" : "center";
    auto second = std::make_unique<GraphCanvas>(&Model);

    GraphCanvas::SetNodeHeaderAlignment(other);

    EXPECT_TRUE(NodeLayer(*Canvas)->HasClass("gn-title-align--" + other));
    EXPECT_TRUE(NodeLayer(*second)->HasClass("gn-title-align--" + other));

    second.reset();
    GraphCanvas::SetNodeHeaderAlignment(original);
    EXPECT_TRUE(NodeLayer(*Canvas)->HasClass("gn-title-align--" + original));
}

TEST_F(GraphCanvasTests, DuplicateDisconnectAndCopyPastePreserveLinksAndSupportUndo)
{
    ASSERT_EQ(Model.Nodes.size(), 3u);
    ASSERT_EQ(Model.Links.size(), 2u);
    EXPECT_FALSE(Canvas->HasClipboardNodes());

    // Duplicate selected pair {a, b} preserves internal link (a->b) without touching clipboard.
    Canvas->SetSelectedNodeIds({"a", "b"});
    EXPECT_TRUE(Canvas->SelectedNodesHaveLinks());
    ASSERT_TRUE(Canvas->DuplicateSelectedNodes());
    EXPECT_FALSE(Canvas->HasClipboardNodes());
    EXPECT_EQ(Model.Nodes.size(), 5u);
    EXPECT_EQ(Model.Links.size(), 3u);
    EXPECT_EQ(Canvas->GetSelectedNodeIds().size(), 2u);
    EXPECT_FALSE(Canvas->IsNodeSelected("a"));
    EXPECT_FALSE(Canvas->IsNodeSelected("b"));
    for (const auto& id : Canvas->GetSelectedNodeIds())
    {
        const Graph::Node* dup = Model.FindNode(id);
        ASSERT_NE(dup, nullptr);
        EXPECT_TRUE(dup->PositionX != 0.0f || dup->PositionY != 0.0f);
    }

    // Disconnect removes links touching selected duplicates and leaves original links intact.
    ASSERT_TRUE(Canvas->DisconnectSelectedNodes());
    EXPECT_EQ(Model.Links.size(), 2u);
    EXPECT_FALSE(Canvas->SelectedNodesHaveLinks());

    // Copy + Paste {a, c} populates clipboard and clones the internal link (a->c).
    Canvas->SetSelectedNodeIds({"a", "c"});
    ASSERT_TRUE(Canvas->CopySelectedNodes());
    EXPECT_TRUE(Canvas->HasClipboardNodes());
    ASSERT_TRUE(Canvas->PasteClipboardNodes());
    EXPECT_EQ(Model.Nodes.size(), 7u);
    EXPECT_EQ(Model.Links.size(), 3u);
}

TEST_F(GraphCanvasTests, AutoLayoutPlacesDagLeftToRightWithoutOverlapsAndIsIdempotent)
{
    Graph::Model dag;
    dag.Nodes.push_back(MakeNode("sink", 0.0f, 0.0f,
                                 {MakePort("in1", Graph::PortDirection::In),
                                  MakePort("in2", Graph::PortDirection::In)}));
    dag.Nodes.push_back(MakeNode("mid_low", 20.0f, 10.0f,
                                 {MakePort("in1", Graph::PortDirection::In),
                                  MakePort("out", Graph::PortDirection::Out)}));
    dag.Nodes.push_back(MakeNode("mid_high", 40.0f, 20.0f,
                                 {MakePort("in1", Graph::PortDirection::In),
                                  MakePort("out", Graph::PortDirection::Out)}));
    dag.Nodes.push_back(MakeNode("src", 800.0f, 400.0f,
                                 {MakePort("out", Graph::PortDirection::Out)}));
    auto link = [](const char* id, const char* src, const char* sp, const char* dst, const char* dp) {
        Graph::Edge e;
        e.Id = id;
        e.SourceNodeId = src;
        e.SourcePortId = sp;
        e.TargetNodeId = dst;
        e.TargetPortId = dp;
        return e;
    };
    dag.Links.push_back(link("l1", "src", "out", "mid_high", "in1"));
    dag.Links.push_back(link("l2", "src", "out", "mid_low", "in1"));
    dag.Links.push_back(link("l3", "mid_high", "out", "sink", "in1"));
    dag.Links.push_back(link("l4", "mid_low", "out", "sink", "in2"));

    Canvas->SetModel(&dag);
    int undoCalls = 0;
    Canvas->SetUndoScope([&](const std::string&, std::function<void()> mutate) {
        ++undoCalls;
        mutate();
    });

    EXPECT_TRUE(Canvas->AutoLayoutNodes());
    EXPECT_EQ(undoCalls, 1);

    const Graph::Node* src = dag.FindNode("src");
    const Graph::Node* midHigh = dag.FindNode("mid_high");
    const Graph::Node* midLow = dag.FindNode("mid_low");
    const Graph::Node* sink = dag.FindNode("sink");
    ASSERT_NE(src, nullptr);
    ASSERT_NE(midHigh, nullptr);
    ASSERT_NE(midLow, nullptr);
    ASSERT_NE(sink, nullptr);

    EXPECT_LT(src->PositionX, midHigh->PositionX);
    EXPECT_FLOAT_EQ(midHigh->PositionX, midLow->PositionX);
    EXPECT_LT(midHigh->PositionX, sink->PositionX);
    EXPECT_LT(midHigh->PositionY, midLow->PositionY);

    for (size_t i = 0; i < dag.Nodes.size(); ++i)
    {
        for (size_t j = i + 1; j < dag.Nodes.size(); ++j)
        {
            const auto& a = dag.Nodes[i];
            const auto& b = dag.Nodes[j];
            const Mathematics::Rect ra{a.PositionX, a.PositionY, GraphCanvas::GetNodeWidth(a), Canvas->GetNodeRectHeight(a)};
            const Mathematics::Rect rb{b.PositionX, b.PositionY, GraphCanvas::GetNodeWidth(b), Canvas->GetNodeRectHeight(b)};
            EXPECT_FALSE(ra.Overlaps(rb)) << a.Id << " overlaps " << b.Id;
        }
    }

    EXPECT_FALSE(Canvas->AutoLayoutNodes());
    EXPECT_EQ(undoCalls, 1);
}

TEST_F(GraphCanvasTests, ShowGridIsEnabledByDefault)
{
    EXPECT_TRUE(Canvas->GetShowGrid());
}

TEST_F(GraphCanvasTests, AutoLayoutWrapsLongLinearChainsIntoGridAlignedRowsWithoutOverlap)
{
    Graph::Model chain;
    auto link = [](const char* id, const char* src, const char* dst) {
        Graph::Edge e;
        e.Id = id;
        e.SourceNodeId = src;
        e.SourcePortId = "out";
        e.TargetNodeId = dst;
        e.TargetPortId = "in";
        return e;
    };

    constexpr int kCount = 8;
    for (int i = 0; i < kCount; ++i)
    {
        chain.Nodes.push_back(MakeNode("n" + std::to_string(i), static_cast<float>(i * 150), 120.0f,
                                       {MakePort("in", Graph::PortDirection::In),
                                        MakePort("out", Graph::PortDirection::Out)}));
        if (i > 0)
            chain.Links.push_back(link(("l" + std::to_string(i)).c_str(),
                                       ("n" + std::to_string(i - 1)).c_str(),
                                       ("n" + std::to_string(i)).c_str()));
    }

    Canvas->SetModel(&chain);
    ASSERT_TRUE(Canvas->AutoLayoutNodes());

    const float grid = GraphNodeMetrics::kGridSizeGraph;
    for (const auto& node : chain.Nodes)
    {
        EXPECT_NEAR(std::fmod(std::abs(node.PositionX), grid), 0.0f, 1e-3f) << node.Id << " X not on grid";
        EXPECT_NEAR(std::fmod(std::abs(node.PositionY), grid), 0.0f, 1e-3f) << node.Id << " Y not on grid";
    }

    EXPECT_FLOAT_EQ(chain.Nodes[0].PositionY, chain.Nodes[3].PositionY);
    EXPECT_FLOAT_EQ(chain.Nodes[4].PositionY, chain.Nodes[7].PositionY);
    EXPECT_GT(chain.Nodes[4].PositionY, chain.Nodes[0].PositionY);
    EXPECT_FLOAT_EQ(chain.Nodes[0].PositionX, chain.Nodes[4].PositionX);

    for (int i = 0; i < 3; ++i)
    {
        const float gapTop = chain.Nodes[i + 1].PositionX - (chain.Nodes[i].PositionX + GraphCanvas::GetNodeWidth(chain.Nodes[i]));
        const float gapBot = chain.Nodes[i + 5].PositionX - (chain.Nodes[i + 4].PositionX + GraphCanvas::GetNodeWidth(chain.Nodes[i + 4]));
        EXPECT_GE(gapTop, 80.0f - 1e-3f);
        EXPECT_GE(gapBot, 80.0f - 1e-3f);
    }

    for (size_t i = 0; i < chain.Nodes.size(); ++i)
    {
        for (size_t j = i + 1; j < chain.Nodes.size(); ++j)
        {
            const auto& a = chain.Nodes[i];
            const auto& b = chain.Nodes[j];
            const Mathematics::Rect ra{a.PositionX, a.PositionY, GraphCanvas::GetNodeWidth(a), Canvas->GetNodeRectHeight(a)};
            const Mathematics::Rect rb{b.PositionX, b.PositionY, GraphCanvas::GetNodeWidth(b), Canvas->GetNodeRectHeight(b)};
            EXPECT_FALSE(ra.Overlaps(rb)) << a.Id << " overlaps " << b.Id;
        }
    }

    EXPECT_FALSE(Canvas->AutoLayoutNodes());
}

TEST_F(GraphCanvasTests, FrameNodesToFitCentersInsideSafeInsets)
{
    Graph::Model model;
    for (int i = 0; i < 4; ++i)
    {
        model.Nodes.push_back(MakeNode("r" + std::to_string(i), static_cast<float>(i * 340), 0.0f,
                                       {MakePort("in", Graph::PortDirection::In),
                                        MakePort("out", Graph::PortDirection::Out)}));
    }

    UILayoutAccess::SetLastLayoutRect(*Canvas, 0.0f, 0.0f, 1400.0f, 800.0f);
    Canvas->SetFrameSafeInsets(240.0f, 0.0f, 0.0f, 0.0f);
    Canvas->SetModel(&model);
    Canvas->FrameNodesToFit();

    float panX = 0.0f, panY = 0.0f, zoom = 1.0f;
    Canvas->GetPanZoom(panX, panY, zoom);
    const float leftScreen = panX + model.Nodes.front().PositionX * zoom;
    const float rightScreen = panX + (model.Nodes.back().PositionX + GraphCanvas::GetNodeWidth(model.Nodes.back())) * zoom;
    EXPECT_GE(leftScreen, 240.0f - 1e-2f);
    EXPECT_LE(rightScreen, 1400.0f + 1e-2f);
}

TEST_F(GraphCanvasTests, AutoLayoutHandlesCyclesAndDisconnectedComponentsWithoutOverlap)
{
    Graph::Model graph;
    graph.Nodes.push_back(MakeNode("c1", 0.0f, 0.0f,
                                   {MakePort("in", Graph::PortDirection::In),
                                    MakePort("out", Graph::PortDirection::Out)}));
    graph.Nodes.push_back(MakeNode("c2", 0.0f, 0.0f,
                                   {MakePort("in", Graph::PortDirection::In),
                                    MakePort("out", Graph::PortDirection::Out)}));
    graph.Nodes.push_back(MakeNode("c3", 0.0f, 0.0f,
                                   {MakePort("in", Graph::PortDirection::In),
                                    MakePort("out", Graph::PortDirection::Out)}));
    graph.Nodes.push_back(MakeNode("iso", 0.0f, 0.0f, {MakePort("out", Graph::PortDirection::Out)}));
    auto link = [](const char* id, const char* src, const char* dst) {
        Graph::Edge e;
        e.Id = id;
        e.SourceNodeId = src;
        e.SourcePortId = "out";
        e.TargetNodeId = dst;
        e.TargetPortId = "in";
        return e;
    };
    graph.Links.push_back(link("ab", "c1", "c2"));
    graph.Links.push_back(link("bc", "c2", "c3"));
    graph.Links.push_back(link("ca", "c3", "c1"));

    Canvas->SetModel(&graph);
    EXPECT_TRUE(Canvas->AutoLayoutNodes());
    for (size_t i = 0; i < graph.Nodes.size(); ++i)
    {
        for (size_t j = i + 1; j < graph.Nodes.size(); ++j)
        {
            const auto& a = graph.Nodes[i];
            const auto& b = graph.Nodes[j];
            const Mathematics::Rect ra{a.PositionX, a.PositionY, GraphCanvas::GetNodeWidth(a), Canvas->GetNodeRectHeight(a)};
            const Mathematics::Rect rb{b.PositionX, b.PositionY, GraphCanvas::GetNodeWidth(b), Canvas->GetNodeRectHeight(b)};
            EXPECT_FALSE(ra.Overlaps(rb)) << a.Id << " overlaps " << b.Id;
        }
    }
}

TEST_F(GraphCanvasTests, LargeGraphVirtualizesOffscreenWidgetsAndMountsOnPan)
{
    Graph::Model graph;
    constexpr int kNodeCount = 300;
    for (int i = 0; i < kNodeCount; ++i)
    {
        graph.Nodes.push_back(MakeNode("n" + std::to_string(i), static_cast<float>(i) * 500.0f, 0.0f,
                                       {MakePort("out", Graph::PortDirection::Out)}));
    }

    Canvas->SetModel(&graph);
    Canvas->SetPanZoom(0.0f, 0.0f, 1.0f);
    Canvas->SetSelectedNodeId("n250");
    Canvas->RebuildNodeWidgets();

    auto countVisibleSlots = [&]() {
        int visible = 0;
        for (const auto& child : Canvas->GetChildren())
        {
            if (!child->HasClass("graph-node-layer"))
                continue;
            for (const auto& slot : child->GetChildren())
            {
                if (slot->Style().Get(Style::Display).value_or(DisplayMode::Flex) != DisplayMode::None)
                    ++visible;
            }
        }
        return visible;
    };

    const int initialVisible = countVisibleSlots();
    EXPECT_GT(initialVisible, 0);
    EXPECT_LT(initialVisible, 40) << "expected off-screen nodes to be culled";

    // Pan directly to node 150 and verify it mounts while early nodes recycle.
    Canvas->SetPanZoom(-150.0f * 500.0f, 0.0f, 1.0f);
    const int pannedVisible = countVisibleSlots();
    EXPECT_GT(pannedVisible, 0);
    EXPECT_LT(pannedVisible, 40);
}

TEST_F(GraphCanvasTests, WheelScrollsVerticallyAndCtrlWheelZoomsWhenEnabled)
{
    Graph::Model graph;
    graph.Nodes.push_back(MakeNode("n1", 0.0f, 0.0f, {MakePort("out", Graph::PortDirection::Out)}));
    Canvas->SetModel(&graph);
    Canvas->SetPanZoom(10.0f, 20.0f, 1.0f);
    Canvas->SetWheelScrollsVertically(true);
    EXPECT_TRUE(Canvas->GetWheelScrollsVertically());

    UIEvent scroll{};
    scroll.Id = kEventScroll;
    scroll.X = 100.0f;
    scroll.Y = 100.0f;
    scroll.ScrollY = -2.0f;
    Canvas->DispatchEvent(scroll);

    float panX = 0.0f, panY = 0.0f, zoom = 0.0f;
    Canvas->GetPanZoom(panX, panY, zoom);
    EXPECT_FLOAT_EQ(zoom, 1.0f);
    EXPECT_FLOAT_EQ(panY, -100.0f);

    UIEvent zoomWheel{};
    zoomWheel.Id = kEventScroll;
    zoomWheel.X = 100.0f;
    zoomWheel.Y = 100.0f;
    zoomWheel.ScrollY = -1.0f;
    zoomWheel.Mods = Input::kModControl;
    Canvas->DispatchEvent(zoomWheel);

    Canvas->GetPanZoom(panX, panY, zoom);
    EXPECT_GT(zoom, 1.0f);
}

TEST_F(GraphCanvasTests, NodeDragSnapsLiveWhenEnabledAndMovesFreelyWhenDisabled)
{
    Graph::Model graph;
    graph.Nodes.push_back(MakeNode("n1", 0.0f, 0.0f, {MakePort("out", Graph::PortDirection::Out)}));
    Canvas->SetModel(&graph);
    Canvas->SetPanZoom(0.0f, 0.0f, 1.0f);
    EXPECT_TRUE(Canvas->GetSnapToGrid());

    const float startX = Canvas->GetLayoutX() + 60.0f;
    const float startY = Canvas->GetLayoutY() + 10.0f;
    SendPointer(*Canvas, kEventMouseDown, {startX, startY});
    SendPointer(*Canvas, kEventMouseMove, {startX + 10.0f, startY + 5.0f});
    SendPointer(*Canvas, kEventMouseMove, {startX + 37.0f, startY + 18.0f});

    const auto* node = graph.FindNode("n1");
    ASSERT_NE(node, nullptr);
    EXPECT_FLOAT_EQ(node->PositionX, 20.0f);
    EXPECT_FLOAT_EQ(node->PositionY, 20.0f);

    SendPointer(*Canvas, kEventMouseUp, {startX + 37.0f, startY + 18.0f});

    Canvas->SetSnapToGrid(false);
    EXPECT_FALSE(Canvas->GetSnapToGrid());
    const float s2x = Canvas->GetLayoutX() + 80.0f;
    const float s2y = Canvas->GetLayoutY() + 30.0f;
    SendPointer(*Canvas, kEventMouseDown, {s2x, s2y});
    SendPointer(*Canvas, kEventMouseMove, {s2x + 10.0f, s2y + 5.0f});
    SendPointer(*Canvas, kEventMouseMove, {s2x + 23.0f, s2y + 12.0f});
    EXPECT_FLOAT_EQ(node->PositionX, 33.0f);
    EXPECT_FLOAT_EQ(node->PositionY, 27.0f);
    SendPointer(*Canvas, kEventMouseUp, {s2x + 23.0f, s2y + 12.0f});
    EXPECT_FLOAT_EQ(node->PositionX, 33.0f);
    EXPECT_FLOAT_EQ(node->PositionY, 27.0f);
}

TEST_F(GraphCanvasTests, StepZoomDropsOneBigStepPastMinZoomAndReturns)
{
    EXPECT_FLOAT_EQ(GraphCanvas::StepZoom(GraphCanvas::kMinZoom + 0.05f, 0.9f), GraphCanvas::kMinZoom);
    EXPECT_FLOAT_EQ(GraphCanvas::StepZoom(GraphCanvas::kMinZoom, 0.9f), GraphCanvas::kOverviewZoom);
    EXPECT_FLOAT_EQ(GraphCanvas::StepZoom(GraphCanvas::kOverviewZoom, 0.9f), GraphCanvas::kOverviewZoom);
    EXPECT_FLOAT_EQ(GraphCanvas::StepZoom(GraphCanvas::kOverviewZoom, 1.1f), GraphCanvas::kMinZoom);
}

} // namespace
