#include "LucAiGraphNode.h"

#include "Panels/LucAiCanvas/Generation/CanvasImageGenerator.h"
#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "Editor/Assets/EditorAssetActions.h"
#include "Graph/GraphNode/GraphNodeMetrics.h"
#include "Graph/GraphPort/GraphPortDropSlot.h"
#include "Input/KeyCodes.h"
#include "Types/PathUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/TextArea.h"
#include "UI/Layout/ElementOverrideHelpers.h"

#include <utility>

namespace GameEngine::Editor::LucAi
{
namespace
{
constexpr float kPreviewAspect = 16.0f / 9.0f;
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

LucAiGraphNode::LucAiGraphNode(BoardLayout layout, std::filesystem::path projectRoot, NodeEdit editPrompt, NodeEdit selectTake, NodeEdit checkTake,
                               GenerateTake generateTake, TextResize resizeText)
    : m_Layout(layout), m_ProjectRoot(std::move(projectRoot)), m_EditPrompt(std::move(editPrompt)),
      m_SelectTake(std::move(selectTake)), m_CheckTake(std::move(checkTake)), m_GenerateTake(std::move(generateTake)), m_ResizeText(std::move(resizeText))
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
    const float previewHeight = OutputParameter(node).empty() ? 0.0f :
        (GraphNodeMetrics::GetNodeWidth(node) - 2.0f * inset) / kPreviewAspect;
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
    if (textNode)
        slot.RemoveClass("lucai-media-preview");
    else
        slot.AddClass("lucai-media-preview");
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
        auto grip = m_Layout.Create("NodeResize");
        if (!grip)
            return;
        m_ResizeCorner = grip->FindById("ResizeCorner"_sid);
        if (!m_ResizeCorner)
            return;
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
        auto prompt = m_Layout.Create<TextArea>("NodePrompt");
        if (!prompt)
            return;
        prompt->SetOnValueChanged([this](const std::string& value) {
            m_EditPrompt(GetModelNodeId(), value);
        });
        field = BoardLayout::Mount(slot, std::move(prompt));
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
    std::vector<std::string> checked;
    for (const auto& file : takes)
    {
        if (TakeChecked(node, file))
            checked.push_back(file);
    }
    if (node.Id == m_PreviewNodeId && imageParameter == m_PreviewParameter && takes == m_Takes && checked == m_Checked)
        return;

    m_PreviewNodeId = node.Id;
    m_PreviewParameter = imageParameter;
    m_Takes = std::move(takes);
    m_Checked = std::move(checked);
    slot.RemoveAllChildren();
    if (!imageParameter.empty())
    {
        auto preview = m_Layout.Create("NodePicture");
        if (!preview || preview->GetChildren().empty())
            return;
        const float width = GraphNodeMetrics::GetNodeWidth(node) - 2.0f * GraphNodeMetrics::kNodeBlockInsetGraph;
        preview->Style().Set(Style::FlexGrow, width / kPreviewAspect);
        LoadThumbnailOnAttach(*preview->GetChildren().front(), ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(imageParameter)), 256);
        BoardLayout::Mount(slot, std::move(preview));
    }
    if (!IsGenerator(node))
        return;

    UIElement* row = nullptr;
    for (size_t index = 0; index <= m_Takes.size(); ++index)
    {
        if (index % kTakesPerRow == 0)
        {
            row = BoardLayout::Mount(slot, m_Layout.Create("TakeRow"));
            if (!row)
                return;
        }
        if (index == m_Takes.size())
        {
            auto add = m_Layout.Create<Button>("NewTake");
            if (!add)
                return;
            add->SetId("LucAiNewTake:" + node.Id);
            add->SetTooltip("Generate new take");
            add->SetOnClick([this, id = node.Id](UIEvent&) { m_GenerateTake(id); });
            BoardLayout::Mount(*row, std::move(add));
            continue;
        }

        const auto& file = m_Takes[index];
        auto tile = m_Layout.Create<Button>("Take");
        if (!tile)
            return;
        tile->SetId("LucAiNodeTake:" + node.Id + ":" + std::to_string(index + 1));
        if (auto* check = tile->FindById<Button>("Check"_sid).Get())
        {
            check->SetId("LucAiCheckTake:" + node.Id + ":" + std::to_string(index + 1));
            if (TakeChecked(node, file))
            {
                check->SetText("✓");
                check->AddClass("lucai-checked");
            }
            check->SetOnClick([this, id = node.Id, file](UIEvent& event) {
                event.Stop();
                m_CheckTake(id, file);
            });
        }
        tile->SetTooltip("Take " + std::to_string(index + 1));
        if (file == imageParameter)
            tile->AddClass("lucai-result-selected");
        tile->SetOnClick([this, id = node.Id, file](UIEvent&) { m_SelectTake(id, file); });
        LoadThumbnailOnAttach(*tile, ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(file)), 128);
        BoardLayout::Mount(*row, std::move(tile));
    }
}
} // namespace GameEngine::Editor::LucAi
