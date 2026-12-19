#include "LucAiGraphNode.h"

#include "CanvasImageGenerator.h"
#include "CanvasWorkflow.h"
#include "Editor/Assets/EditorAssetActions.h"
#include "Graph/GraphNode/GraphNodeMetrics.h"
#include "Graph/GraphPort/GraphPortDropSlot.h"
#include "Types/PathUtils.h"
#include "UI/ElementBuilder.h"
#include "UI/Layout/ElementOverrideHelpers.h"

#include <utility>

namespace GameEngine::Editor::LucAi
{
namespace
{
constexpr float kPreviewHeight = 120.0f;

void AddPicture(GraphPortDropSlot& slot, const std::filesystem::path& file)
{
    auto picture = UI::Element<UIElement>().Class("lucai-node-picture").Build();
    if (!picture)
        return;

    auto* target = picture.get();
    target->RegisterEventHandler(kEventAttachedToPanel, [target, file](UIEvent&) {
        if (const auto& show = GetEditorAssetActions().ShowThumbnail)
            show(*target, file, 256);
    });
    slot.AddChild(std::move(picture));
}
} // namespace

LucAiGraphNode::LucAiGraphNode(std::filesystem::path projectRoot)
    : m_ProjectRoot(std::move(projectRoot))
{
}

bool LucAiGraphNode::DrawsInlinePortEditors(const Graph::Node&) const
{
    return false;
}

float LucAiGraphNode::ReservedBlockHeight(const Graph::Node& node, bool) const
{
    return ImageParameter(node).empty() ? 0.0f : kPreviewHeight + 2.0f * GraphNodeMetrics::kNodeBlockInsetGraph;
}

void LucAiGraphNode::BindDetailSlot(const Graph::Node& node, GraphPortDropSlot& slot)
{
    const auto imageParameter = ImageParameter(node);
    if (imageParameter != m_PreviewParameter)
    {
        m_PreviewParameter = imageParameter;
        slot.RemoveAllChildren();
        const auto file = ResolveCanvasAsset(m_ProjectRoot, PathFromUtf8(imageParameter));
        if (!file.empty())
            AddPicture(slot, file);
    }
    if (imageParameter.empty())
    {
        GraphPortedNode::BindDetailSlot(node, slot);
        return;
    }

    slot.AddClass("lucai-node-preview");
    const float height = RectHeightGraph(node);
    const float width = GraphNodeMetrics::GetNodeWidth(node);
    const float inset = GraphNodeMetrics::kNodeBlockInsetGraph;
    slot.Style()
        .Set(Style::PositionTop, StyleLength::Percent((DetailBlockTopGraph(node) + inset) / height * 100.0f))
        .Set(Style::PositionLeft, StyleLength::Percent(inset / width * 100.0f))
        .Set(Style::Width, StyleLength::Percent((width - 2.0f * inset) / width * 100.0f))
        .Set(Style::Height, StyleLength::Percent(kPreviewHeight / height * 100.0f));
    UI::Layout::SetElementHidden(slot, false);
    slot.MarkDirty(StyleDirty | LayoutDirty | VisualDirty);
}
} // namespace GameEngine::Editor::LucAi
