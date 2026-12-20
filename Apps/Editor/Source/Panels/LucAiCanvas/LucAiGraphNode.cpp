#include "LucAiGraphNode.h"

#include "CanvasImageGenerator.h"
#include "CanvasWorkflow.h"
#include "Editor/Assets/EditorAssetActions.h"
#include "Graph/GraphNode/GraphNodeMetrics.h"
#include "Graph/GraphPort/GraphPortDropSlot.h"
#include "Input/KeyCodes.h"
#include "Types/PathUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/TextArea.h"
#include "UI/ElementBuilder.h"
#include "UI/Layout/ElementOverrideHelpers.h"

#include <utility>

namespace GameEngine::Editor::LucAi
{
namespace
{
constexpr float kPreviewHeight = 120.0f;
constexpr float kResizeFooterHeight = 16.0f;
constexpr float kTakeRowHeight = 42.0f;
constexpr size_t kTakesPerRow = 4;

float TakeStripHeight(size_t count)
{
    return static_cast<float>((count + kTakesPerRow - 1) / kTakesPerRow) * kTakeRowHeight;
}

void LoadThumbnailOnAttach(UIElement& element, const std::filesystem::path& file, int size)
{
    if (file.empty())
        return;
    element.RegisterEventHandler(kEventAttachedToPanel, [target = &element, file, size](UIEvent&) {
        if (const auto& show = GetEditorAssetActions().ShowThumbnail)
            show(*target, file, size);
    });
}
} // namespace

LucAiGraphNode::LucAiGraphNode(std::filesystem::path projectRoot, NodeEdit editPrompt, NodeEdit selectTake,
                               GenerateTake generateTake, TextResize resizeText)
    : m_ProjectRoot(std::move(projectRoot)), m_EditPrompt(std::move(editPrompt)),
      m_SelectTake(std::move(selectTake)), m_GenerateTake(std::move(generateTake)), m_ResizeText(std::move(resizeText))
{
}

void LucAiGraphNode::Reset()
{
    GraphPortedNode::Reset();
    m_Resizing = false;
    if (m_ResizeGrip)
        UI::Layout::SetElementHidden(*m_ResizeGrip, true);
    m_PreviewNodeId.clear();
}

bool LucAiGraphNode::DrawsInlinePortEditors(const Graph::Node&) const
{
    return false;
}

float LucAiGraphNode::ReservedBlockHeight(const Graph::Node& node, bool) const
{
    const float inset = GraphNodeMetrics::kNodeBlockInsetGraph;
    if (node.TypeId == kPrompt || node.TypeId == kNote)
        return TextAreaHeight(node) + kResizeFooterHeight + 2.0f * inset;
    const float previewHeight = OutputParameter(node).empty() ? 0.0f : kPreviewHeight;
    const float takeHeight = IsGenerator(node) ? TakeStripHeight(OutputTakes(node).size() + 1) : 0.0f;
    const float contentHeight = previewHeight + takeHeight;
    return contentHeight == 0.0f ? 0.0f : contentHeight + 2.0f * inset;
}

void LucAiGraphNode::BindDetailSlot(const Graph::Node& node, GraphPortDropSlot& slot)
{
    const bool note = node.TypeId == kNote;
    const bool textNode = node.TypeId == kPrompt || note;
    BindResizeGrip(node, textNode);
    if (note)
        AddClass("lucai-note");
    else
        RemoveClass("lucai-note");

    const float inset = GraphNodeMetrics::kNodeBlockInsetGraph;
    const float block = ReservedBlockHeight(node, false);
    if (block == 0.0f)
    {
        GraphPortedNode::BindDetailSlot(node, slot);
        return;
    }

    if (textNode)
        BindPrompt(node, slot);
    else
        BindOutput(node, slot);

    slot.AddClass("lucai-node-preview");
    const float height = RectHeightGraph(node);
    const float width = GraphNodeMetrics::GetNodeWidth(node);
    const float top = (note ? GraphNodeMetrics::kNodeTitleRowHeightGraph : DetailBlockTopGraph(node)) + inset;
    const float footer = textNode ? kResizeFooterHeight : 0.0f;
    const float contentHeight = (note ? height - top - inset : block - 2.0f * inset) - footer;
    slot.Style()
        .Set(Style::PositionTop, StyleLength::Percent(top / height * 100.0f))
        .Set(Style::PositionLeft, StyleLength::Percent(inset / width * 100.0f))
        .Set(Style::Width, StyleLength::Percent((width - 2.0f * inset) / width * 100.0f))
        .Set(Style::Height, StyleLength::Percent(contentHeight / height * 100.0f));
    UI::Layout::SetElementHidden(slot, false);
    slot.MarkDirty(StyleDirty | LayoutDirty | VisualDirty);
}

void LucAiGraphNode::BindResizeGrip(const Graph::Node& node, bool visible)
{
    if (!m_ResizeGrip && visible)
    {
        auto grip = UI::Element<UIElement>().Class("lucai-text-resize")
            .Children(UI::Element<UIElement>().Class("lucai-text-resize-mark")).Build();
        auto corner = UI::Element<UIElement>().Class("lucai-text-resize-corner")
            .Children(UI::Element<UIElement>().Class("lucai-text-resize-corner-mark")).Build();
        m_ResizeCorner = corner.get();
        corner->SetTooltip("Drag to resize width and height");
        grip->AddChild(std::move(corner));
        grip->SetTooltip("Drag to resize height");
        grip->RegisterEventHandler(kEventMouseDown, [this](UIEvent& event) {
            if (event.Button != Input::kMouseButton_Left || !m_ResizeText(GetModelNodeId(), TextResizePhase::Begin, {}))
                return;
            m_ResizeStart = {event.X, event.Y};
            m_ResizeWidth = event.Target == m_ResizeCorner;
            m_Resizing = true;
            event.Capture(event.Target);
            event.Stop();
        });
        grip->RegisterEventHandler(kEventMouseMove, [this](UIEvent& event) {
            if (!m_Resizing)
                return;
            const Mathematics::Vector2 delta{m_ResizeWidth ? event.X - m_ResizeStart.x : 0.0f,
                                             event.Y - m_ResizeStart.y};
            m_ResizeText(GetModelNodeId(), TextResizePhase::Preview, delta);
            event.Stop();
        });
        grip->RegisterEventHandler(kEventMouseUp, [this](UIEvent& event) {
            if (!m_Resizing || event.Button != Input::kMouseButton_Left)
                return;
            m_Resizing = false;
            const Mathematics::Vector2 delta{m_ResizeWidth ? event.X - m_ResizeStart.x : 0.0f,
                                             event.Y - m_ResizeStart.y};
            m_ResizeText(GetModelNodeId(), TextResizePhase::Commit, delta);
            event.Stop();
        });
        grip->RegisterEventHandler(kEventMouseCancel, [this](UIEvent&) {
            if (!m_Resizing)
                return;
            m_Resizing = false;
            m_ResizeText(GetModelNodeId(), TextResizePhase::Cancel, {});
        });
        m_ResizeGrip = grip.get();
        InsertBelowChrome(std::move(grip));
    }

    if (m_ResizeGrip)
    {
        if (visible)
        {
            m_ResizeGrip->SetId("LucAiTextResize:" + node.Id);
            m_ResizeCorner->SetId("LucAiTextResizeCorner:" + node.Id);
        }
        UI::Layout::SetElementHidden(*m_ResizeGrip, !visible);
    }
}

void LucAiGraphNode::BindPrompt(const Graph::Node& node, GraphPortDropSlot& slot)
{
    auto* field = slot.GetChildren().empty() ? nullptr : dynamic_cast<TextArea*>(slot.GetChildren().front().get());
    if (!field)
    {
        slot.RemoveAllChildren();
        m_PreviewParameter.clear();
        m_Takes.clear();
        auto prompt = std::make_unique<TextArea>();
        prompt->AddClass("lucai-node-prompt");

        prompt->SetOnValueChanged([this](const std::string& value) {
            m_EditPrompt(GetModelNodeId(), value);
        });
        field = prompt.get();
        slot.AddChild(std::move(prompt));
    }
    const bool note = node.TypeId == kNote;
    field->SetId((note ? "LucAiNote:" : "LucAiNodePrompt:") + node.Id);
    field->SetTooltip(note ? "Edit note" : "Type a prompt");
    field->SetValueWithoutNotify(Parameter(node, kText));
}

void LucAiGraphNode::BindOutput(const Graph::Node& node, GraphPortDropSlot& slot)
{
    const auto imageParameter = OutputParameter(node);
    auto takes = OutputTakes(node);
    if (node.Id == m_PreviewNodeId && imageParameter == m_PreviewParameter && takes == m_Takes)
        return;

    const bool video = node.TypeId == kGenerateVideo;
    m_PreviewNodeId = node.Id;
    m_PreviewParameter = imageParameter;
    m_Takes = std::move(takes);
    slot.RemoveAllChildren();
    if (!imageParameter.empty())
    {
        auto preview = UI::Element<UIElement>().Class("lucai-node-main-picture").Build();
        auto picture = UI::Element<UIElement>().Class("lucai-node-picture").Build();
        if (video)
            preview->AddClass("lucai-video-matte");
        LoadThumbnailOnAttach(*picture, ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(imageParameter)), 256);
        preview->AddChild(std::move(picture));
        slot.AddChild(std::move(preview));
    }
    if (!IsGenerator(node))
        return;

    UIElement* row = nullptr;
    for (size_t index = 0; index <= m_Takes.size(); ++index)
    {
        if (index % kTakesPerRow == 0)
        {
            auto next = UI::Element<UIElement>().Class("lucai-node-take-row").Build();
            row = next.get();
            slot.AddChild(std::move(next));
        }
        if (index == m_Takes.size())
        {
            auto add = UI::Element<Button>().Id("LucAiNewTake:" + node.Id)
                .Class("lucai-node-take", "lucai-new-take")
                .Children(UI::Element<UIElement>().Class("lucai-icon", "lucai-icon-new-take")).Build();
            add->SetTooltip("Generate new take");
            add->SetOnClick([this, id = node.Id](UIEvent&) { m_GenerateTake(id); });
            row->AddChild(std::move(add));
            continue;
        }

        const auto& file = m_Takes[index];
        auto tile = UI::Element<Button>().Class("lucai-node-take").Build();
        if (video)
            tile->AddClass("lucai-video-matte");
        tile->SetId("LucAiNodeTake:" + node.Id + ":" + std::to_string(index + 1));
        tile->SetTooltip("Take " + std::to_string(index + 1));
        if (file == imageParameter)
            tile->AddClass("lucai-result-selected");
        tile->SetOnClick([this, id = node.Id, file](UIEvent&) { m_SelectTake(id, file); });
        LoadThumbnailOnAttach(*tile, ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(file)), 128);
        row->AddChild(std::move(tile));
    }
}
} // namespace GameEngine::Editor::LucAi
