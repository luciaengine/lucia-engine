#include "Panels/UIBuilder/UiBuilderPanel.h"

#include "Assets/AssetRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/ColorUtils.h"
#include "Types/StringId.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextArea.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/ElementBuilder.h"
#include "UI/StyleProperties.h"
#include "UI/UIEvents.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

constexpr const char* kLayoutAssetPath = "UI/panels/UIBuilder/UiBuilderPanel.uxml";
constexpr const char* kStyleAssetPath = "UI/panels/UIBuilder/UiBuilderPanel.css";
constexpr float kDefaultPreviewWidth = 640.0f;
constexpr float kDefaultPreviewHeight = 360.0f;
constexpr float kMinReadablePreviewFontSize = 12.0f;
constexpr size_t kMaxIndentDepth = 8;

FlexDirection ToEngineFlexDirection(UiFlexDirection direction)
{
    return direction == UiFlexDirection::Row ? FlexDirection::Row : FlexDirection::Column;
}

JustifyContent ToEngineJustifyContent(UiJustifyContent justify)
{
    switch (justify)
    {
    case UiJustifyContent::FlexStart: return JustifyContent::FlexStart;
    case UiJustifyContent::Center: return JustifyContent::Center;
    case UiJustifyContent::FlexEnd: return JustifyContent::FlexEnd;
    case UiJustifyContent::SpaceBetween: return JustifyContent::SpaceBetween;
    case UiJustifyContent::SpaceAround: return JustifyContent::SpaceAround;
    case UiJustifyContent::SpaceEvenly: return JustifyContent::SpaceEvenly;
    }
    return JustifyContent::FlexStart;
}

AlignItems ToEngineAlignItems(UiAlignItems align)
{
    switch (align)
    {
    case UiAlignItems::Stretch: return AlignItems::Stretch;
    case UiAlignItems::FlexStart: return AlignItems::FlexStart;
    case UiAlignItems::Center: return AlignItems::Center;
    case UiAlignItems::FlexEnd: return AlignItems::FlexEnd;
    }
    return AlignItems::Stretch;
}

size_t ComputeNodeDepth(const UiBuilderDocument& document, uint64_t nodeId)
{
    size_t depth = 0;
    uint64_t currentId = nodeId;
    while (currentId != 0 && depth < kMaxIndentDepth)
    {
        const UiBuilderNode* node = document.FindNode(currentId);
        if (!node || node->ParentId == 0)
            break;
        currentId = node->ParentId;
        ++depth;
    }
    return depth;
}

void CollectHierarchyOrder(const UiBuilderDocument& document, uint64_t nodeId, std::vector<uint64_t>& outOrder)
{
    const UiBuilderNode* node = document.FindNode(nodeId);
    if (!node)
        return;
    outOrder.push_back(nodeId);
    for (const uint64_t childId : node->ChildIds)
        CollectHierarchyOrder(document, childId, outOrder);
}

std::string PreviewCaption(const UiBuilderNode& node)
{
    if (!node.Text.empty())
        return node.Text;
    return node.ElementId + " (" + UiBuilderDocument::WidgetKindDisplayName(node.Kind) + ")";
}

void ApplyPreviewNodeStyle(UIElement& element, const UiBuilderNode& node, const UiBuilderLayoutRect& rect)
{
    StyleDeclaration& style = element.Style();
    style.Set(Style::Position, PositionType::Absolute);
    style.Set(Style::PositionLeft, StyleLength::Px(rect.Position.x));
    style.Set(Style::PositionTop, StyleLength::Px(rect.Position.y));
    style.Set(Style::Width, StyleLength::Px(rect.Size.x));
    style.Set(Style::Height, StyleLength::Px(rect.Size.y));
    style.Set(Style::FlexDir, ToEngineFlexDirection(node.Style.FlexDirection));
    style.Set(Style::JustifyContent, ToEngineJustifyContent(node.Style.JustifyContent));
    style.Set(Style::AlignItems, ToEngineAlignItems(node.Style.AlignItems));
    if (node.Style.HasBackgroundColor)
        style.Set(Style::BackgroundColor, node.Style.BackgroundColorArgb);
    if (node.Style.HasBorderRadius)
    {
        const float radius = std::max(0.0f, node.Style.BorderRadius);
        style.Set(Style::BorderRadius, CornerRadiiTLTRBRBL(radius, radius, radius, radius));
    }
}

void ApplyPreviewLabelStyle(Label& label, const UiBuilderNode& node)
{
    StyleDeclaration& style = label.Style();
    if (node.Style.HasTextColor)
        style.Set(Style::Color, node.Style.TextColorArgb);
    if (node.Style.HasFontSize)
        style.Set(Style::FontSize, StyleLength::Px(std::max(kMinReadablePreviewFontSize, node.Style.FontSize)));
}

std::string BuildExportBundle(const UiBuilderDocument& document)
{
    return "<!-- XML -->\n" + document.ExportXml() + "\n/* CSS */\n" + document.ExportCss();
}

} // namespace

void UiBuilderPanel::Register()
{
    EditorPanelDescriptor descriptor;
    descriptor.PanelId = kUiBuilderPanelId;
    descriptor.Title = "UI Builder";
    descriptor.TabIconClass = "dock-ui-demo-icon";
    descriptor.AssetSourceAlias = std::string(kAssetSourceAliasEditor);
    descriptor.LayoutAssetPath = kLayoutAssetPath;
    descriptor.StyleAssetPath = kStyleAssetPath;
    descriptor.Factory = []() -> std::unique_ptr<UIElement> { return std::make_unique<UiBuilderPanel>(); };
    EditorPanelRegistry::Get().RegisterPanel(std::move(descriptor));
}

UiBuilderPanel::UiBuilderPanel()
    : AssetBoundDockPanel("UI Builder", std::string(kAssetSourceAliasEditor), kLayoutAssetPath, {}),
      m_SelectedNodeId(m_Document.GetRootId()),
      m_LastCanvasSize{kDefaultPreviewWidth, kDefaultPreviewHeight}
{
    AddClass("ui-builder-panel");
    RequestSubtreeStyleAssetPath(kStyleAssetPath, std::string(kAssetSourceAliasEditor));
    RegisterEventHandler(kEventKeyDown, [this](UIEvent& event) { OnPanelKey(event); });
}

void UiBuilderPanel::SelectNode(uint64_t nodeId)
{
    if (!m_Document.FindNode(nodeId))
        return;
    if (m_SelectedNodeId == nodeId)
        return;
    m_SelectedNodeId = nodeId;
    RebuildHierarchy();
    RebuildCanvasPreview();
    RebuildProperties();
    RefreshToolbarAndStatus();
}

void UiBuilderPanel::OnPostLayout()
{
    AssetBoundDockPanel::OnPostLayout();
    const UIElement* canvasHost = m_CanvasHost.Get();
    if (!canvasHost)
        return;
    const float width = canvasHost->GetLayoutWidth();
    const float height = canvasHost->GetLayoutHeight();
    if (width <= 1.0f || height <= 1.0f)
        return;
    const Mathematics::Vector2 currentSize{width, height};
    if (currentSize == m_LastCanvasSize)
        return;
    m_LastCanvasSize = currentSize;
    RebuildCanvasPreview();
}

void UiBuilderPanel::OnLayoutBound()
{
    BindElements();
}

void UiBuilderPanel::OnLayoutReconciled()
{
    BindElements();
}

void UiBuilderPanel::BindElements()
{
    m_UndoButton = FindById<Button>("UiBuilderUndo"_sid);
    m_RedoButton = FindById<Button>("UiBuilderRedo"_sid);
    m_ExportButton = FindById<Button>("UiBuilderExport"_sid);
    m_DeleteButton = FindById<Button>("UiBuilderDelete"_sid);
    m_MoveUpButton = FindById<Button>("UiBuilderMoveUp"_sid);
    m_ToRootButton = FindById<Button>("UiBuilderToRoot"_sid);
    m_StatusLabel = FindById<Label>("UiBuilderStatus"_sid);
    m_PaletteList = FindById<UIElement>("UiBuilderPalette"_sid);
    m_HierarchyScroll = FindById<ScrollView>("UiBuilderHierarchy"_sid);
    m_CanvasHost = FindById<UIElement>("UiBuilderCanvas"_sid);
    m_PropertiesScroll = FindById<ScrollView>("UiBuilderProperties"_sid);
    m_ExportOutput = FindById<TextArea>("UiBuilderExportOutput"_sid);

    if (Button* undoButton = m_UndoButton.Get())
        undoButton->SetOnClick([this](UIEvent&) { UndoLastEdit(); });
    if (Button* redoButton = m_RedoButton.Get())
        redoButton->SetOnClick([this](UIEvent&) { RedoLastEdit(); });
    if (Button* exportButton = m_ExportButton.Get())
        exportButton->SetOnClick([this](UIEvent&) { ExportToPreviewBox(); });
    if (Button* deleteButton = m_DeleteButton.Get())
        deleteButton->SetOnClick([this](UIEvent&) { DeleteSelectedNode(); });
    if (Button* moveUpButton = m_MoveUpButton.Get())
        moveUpButton->SetOnClick([this](UIEvent&) { MoveSelectedUp(); });
    if (Button* toRootButton = m_ToRootButton.Get())
        toRootButton->SetOnClick([this](UIEvent&) { ReparentSelectedToRoot(); });
    if (TextArea* exportArea = m_ExportOutput.Get())
        exportArea->SetReadOnly(true);

    if (ScrollView* hierarchyScroll = m_HierarchyScroll.Get(); hierarchyScroll && !m_HierarchyContent.Get())
    {
        auto content = UI::Element<UIElement>().Class("ui-builder-hierarchy-content").Build();
        m_HierarchyContent = MakeWeakRef(content.get());
        hierarchyScroll->AddContent(std::move(content));
    }
    if (ScrollView* propertiesScroll = m_PropertiesScroll.Get(); propertiesScroll && !m_PropertiesContent.Get())
    {
        auto content = UI::Element<UIElement>().Class("ui-builder-properties-content").Build();
        m_PropertiesContent = MakeWeakRef(content.get());
        propertiesScroll->AddContent(std::move(content));
    }

    RebuildPalette();
    RebuildAll();
}

void UiBuilderPanel::RebuildAll()
{
    if (!m_Document.FindNode(m_SelectedNodeId))
        m_SelectedNodeId = m_Document.GetRootId();
    RebuildHierarchy();
    RebuildCanvasPreview();
    RebuildProperties();
    RefreshToolbarAndStatus();
}

void UiBuilderPanel::RebuildPalette()
{
    UIElement* palette = m_PaletteList.Get();
    if (!palette)
        return;
    palette->RemoveAllChildren();
    for (const UiWidgetKind kind : UiBuilderDocument::AllWidgetKinds())
    {
        auto button = std::make_unique<Button>();
        button->AddClass("ui-builder-palette-item");
        button->SetText(UiBuilderDocument::WidgetKindDisplayName(kind));
        button->SetTooltip(std::string("Add ") + UiBuilderDocument::WidgetKindDisplayName(kind) +
                           " widget to the selected container");
        button->SetOnClick([this, kind](UIEvent&) { AddWidgetFromPalette(kind); });
        palette->AddChild(std::move(button));
    }
}

void UiBuilderPanel::RebuildHierarchy()
{
    UIElement* content = m_HierarchyContent.Get();
    if (!content)
        return;
    content->RemoveAllChildren();

    std::vector<uint64_t> order;
    CollectHierarchyOrder(m_Document, m_Document.GetRootId(), order);
    for (const uint64_t nodeId : order)
    {
        const UiBuilderNode* node = m_Document.FindNode(nodeId);
        if (!node)
            continue;
        const size_t depth = ComputeNodeDepth(m_Document, nodeId);
        auto row = std::make_unique<UIElement>();
        row->AddClass("ui-builder-tree-row");
        row->AddClass("ui-builder-depth-" + std::to_string(depth));
        if (nodeId == m_SelectedNodeId)
            row->AddClass("ui-builder-tree-row-selected");

        auto nameLabel = std::make_unique<Label>();
        nameLabel->AddClass("ui-builder-tree-name");
        nameLabel->SetText(node->ElementId);
        row->AddChild(std::move(nameLabel));

        auto kindLabel = std::make_unique<Label>();
        kindLabel->AddClass("ui-builder-tree-kind");
        kindLabel->SetText(UiBuilderDocument::WidgetKindDisplayName(node->Kind));
        row->AddChild(std::move(kindLabel));

        row->RegisterEventHandler(kEventMouseDown, [this, nodeId](UIEvent&) { SelectNode(nodeId); });
        content->AddChild(std::move(row));
    }
}

void UiBuilderPanel::RebuildCanvasPreview()
{
    UIElement* canvas = m_CanvasHost.Get();
    if (!canvas)
        return;
    canvas->RemoveAllChildren();

    const std::vector<UiBuilderLayoutRect> rects = m_Document.ComputePreviewLayout(m_LastCanvasSize);
    for (const UiBuilderLayoutRect& rect : rects)
    {
        const UiBuilderNode* node = m_Document.FindNode(rect.NodeId);
        if (!node)
            continue;
        auto previewBox = std::make_unique<UIElement>();
        previewBox->AddClass("ui-builder-preview-node");
        if (rect.NodeId == m_SelectedNodeId)
            previewBox->AddClass("ui-builder-preview-selected");
        if (node->Kind == UiWidgetKind::Panel)
            previewBox->AddClass("ui-builder-preview-panel");
        ApplyPreviewNodeStyle(*previewBox, *node, rect);

        auto caption = std::make_unique<Label>();
        caption->AddClass("ui-builder-preview-caption");
        caption->SetText(PreviewCaption(*node));
        ApplyPreviewLabelStyle(*caption, *node);
        previewBox->AddChild(std::move(caption));

        const uint64_t clickedId = rect.NodeId;
        previewBox->RegisterEventHandler(kEventMouseDown, [this, clickedId](UIEvent& event) {
            SelectNode(clickedId);
            event.Stop();
        });
        canvas->AddChild(std::move(previewBox));
    }
}

void UiBuilderPanel::RebuildProperties()
{
    UIElement* content = m_PropertiesContent.Get();
    if (!content)
        return;
    content->RemoveAllChildren();

    const UiBuilderNode* node = m_Document.FindNode(m_SelectedNodeId);
    if (!node)
        return;

    m_SyncingProperties = true;
    const uint64_t nodeId = node->Id;
    const UiBuilderStyle currentStyle = node->Style;

    UIElement* idRow = InspectorUI::AddRow(content);
    InspectorUI::AddLabel(idRow, "Element ID", "Unique XML id and CSS selector name");
    UIElement* idCell = InspectorUI::AddFieldContainer(idRow);
    auto idField = std::make_unique<TextField>();
    idField->SetValueWithoutNotify(node->ElementId);
    idField->SetOnValueChanged([this, nodeId](const std::string& value) {
        if (m_SyncingProperties)
            return;
        if (m_Document.SetElementId(nodeId, value))
        {
            SetStatusText("Renamed element ID to " + value);
            RebuildAll();
        }
        else
        {
            SetStatusText("Element ID must be unique and start with a letter or underscore.");
        }
    });
    idCell->AddChild(std::move(idField));

    UIElement* textRow = InspectorUI::AddRow(content);
    InspectorUI::AddLabel(textRow, "Text", "Display text exported to the XML text attribute");
    UIElement* textCell = InspectorUI::AddFieldContainer(textRow);
    auto textField = std::make_unique<TextField>();
    textField->SetValueWithoutNotify(node->Text);
    textField->SetOnValueChanged([this, nodeId](const std::string& value) {
        if (m_SyncingProperties)
            return;
        if (m_Document.SetText(nodeId, value))
            RebuildAll();
    });
    textCell->AddChild(std::move(textField));

    UIElement* classesRow = InspectorUI::AddRow(content);
    InspectorUI::AddLabel(classesRow, "Classes", "Space-separated CSS class names");
    UIElement* classesCell = InspectorUI::AddFieldContainer(classesRow);
    auto classesField = std::make_unique<TextField>();
    classesField->SetValueWithoutNotify(node->Classes);
    classesField->SetOnValueChanged([this, nodeId](const std::string& value) {
        if (m_SyncingProperties)
            return;
        if (m_Document.SetClasses(nodeId, value))
            RebuildAll();
    });
    classesCell->AddChild(std::move(classesField));

    const std::vector<std::string> flexDirectionOptions = {"Column", "Row"};
    const std::vector<std::string> justifyOptions = {
        "Flex Start", "Center", "Flex End", "Space Between", "Space Around", "Space Evenly",
    };
    const std::vector<std::string> alignOptions = {"Stretch", "Flex Start", "Center", "Flex End"};

    UIElement* dirRow = InspectorUI::AddRow(content);
    InspectorUI::AddLabel(dirRow, "Direction", "CSS flex-direction");
    UIElement* dirCell = InspectorUI::AddFieldContainer(dirRow);
    auto dirDropdown = std::make_unique<Dropdown>();
    dirDropdown->SetOptionsFromLabels(flexDirectionOptions,
                                      currentStyle.FlexDirection == UiFlexDirection::Row ? 1 : 0);
    dirDropdown->SetOnValueChanged([this, nodeId](const std::string& selected) {
        if (m_SyncingProperties)
            return;
        const UiBuilderNode* current = m_Document.FindNode(nodeId);
        if (!current)
            return;
        UiBuilderStyle updated = current->Style;
        updated.FlexDirection = selected == "Row" ? UiFlexDirection::Row : UiFlexDirection::Column;
        if (m_Document.SetStyle(nodeId, updated))
            RebuildAll();
    });
    dirCell->AddChild(std::move(dirDropdown));

    UIElement* justifyRow = InspectorUI::AddRow(content);
    InspectorUI::AddLabel(justifyRow, "Justify", "CSS justify-content");
    UIElement* justifyCell = InspectorUI::AddFieldContainer(justifyRow);
    auto justifyDropdown = std::make_unique<Dropdown>();
    justifyDropdown->SetOptionsFromLabels(justifyOptions, static_cast<int>(currentStyle.JustifyContent));
    justifyDropdown->SetOnValueChanged([this, nodeId](const std::string& selected) {
        if (m_SyncingProperties)
            return;
        const UiBuilderNode* current = m_Document.FindNode(nodeId);
        if (!current)
            return;
        UiBuilderStyle updated = current->Style;
        if (selected == "Center")
            updated.JustifyContent = UiJustifyContent::Center;
        else if (selected == "Flex End")
            updated.JustifyContent = UiJustifyContent::FlexEnd;
        else if (selected == "Space Between")
            updated.JustifyContent = UiJustifyContent::SpaceBetween;
        else if (selected == "Space Around")
            updated.JustifyContent = UiJustifyContent::SpaceAround;
        else if (selected == "Space Evenly")
            updated.JustifyContent = UiJustifyContent::SpaceEvenly;
        else
            updated.JustifyContent = UiJustifyContent::FlexStart;
        if (m_Document.SetStyle(nodeId, updated))
            RebuildAll();
    });
    justifyCell->AddChild(std::move(justifyDropdown));

    UIElement* alignRow = InspectorUI::AddRow(content);
    InspectorUI::AddLabel(alignRow, "Align", "CSS align-items");
    UIElement* alignCell = InspectorUI::AddFieldContainer(alignRow);
    auto alignDropdown = std::make_unique<Dropdown>();
    alignDropdown->SetOptionsFromLabels(alignOptions, static_cast<int>(currentStyle.AlignItems));
    alignDropdown->SetOnValueChanged([this, nodeId](const std::string& selected) {
        if (m_SyncingProperties)
            return;
        const UiBuilderNode* current = m_Document.FindNode(nodeId);
        if (!current)
            return;
        UiBuilderStyle updated = current->Style;
        if (selected == "Flex Start")
            updated.AlignItems = UiAlignItems::FlexStart;
        else if (selected == "Center")
            updated.AlignItems = UiAlignItems::Center;
        else if (selected == "Flex End")
            updated.AlignItems = UiAlignItems::FlexEnd;
        else
            updated.AlignItems = UiAlignItems::Stretch;
        if (m_Document.SetStyle(nodeId, updated))
            RebuildAll();
    });
    alignCell->AddChild(std::move(alignDropdown));

    AddFloatPropertyRow(content, nodeId, "Gap", "Spacing between child widgets in pixels", currentStyle.Gap, 0.0f,
                        [](UiBuilderStyle& style, float value) { style.Gap = value; });
    AddFloatPropertyRow(content, nodeId, "Padding", "Uniform inner padding in pixels", currentStyle.Padding.Top, 0.0f,
                        [](UiBuilderStyle& style, float value) { style.Padding = UiBoxEdges::Uniform(value); });
    AddFloatPropertyRow(content, nodeId, "Margin", "Uniform outer margin in pixels", currentStyle.Margin.Top, 0.0f,
                        [](UiBuilderStyle& style, float value) { style.Margin = UiBoxEdges::Uniform(value); });
    AddFloatPropertyRow(content, nodeId, "Width", "Explicit width in pixels (0 keeps Auto)",
                        currentStyle.Width.IsAuto ? 0.0f : currentStyle.Width.Value, 0.0f,
                        [](UiBuilderStyle& style, float value) {
                            style.Width = value > 0.0f ? UiLength::Px(value) : UiLength::Auto();
                        });
    AddFloatPropertyRow(content, nodeId, "Height", "Explicit height in pixels (0 keeps Auto)",
                        currentStyle.Height.IsAuto ? 0.0f : currentStyle.Height.Value, 0.0f,
                        [](UiBuilderStyle& style, float value) {
                            style.Height = value > 0.0f ? UiLength::Px(value) : UiLength::Auto();
                        });
    AddFloatPropertyRow(content, nodeId, "Font Size", "Text size in pixels (0 keeps default)",
                        currentStyle.HasFontSize ? currentStyle.FontSize : 0.0f, 0.0f,
                        [](UiBuilderStyle& style, float value) {
                            style.HasFontSize = value > 0.0f;
                            style.FontSize = value > 0.0f ? value : 14.0f;
                        });
    AddFloatPropertyRow(content, nodeId, "Radius", "Corner border radius in pixels",
                        currentStyle.HasBorderRadius ? currentStyle.BorderRadius : 0.0f, 0.0f,
                        [](UiBuilderStyle& style, float value) {
                            style.HasBorderRadius = value > 0.0f;
                            style.BorderRadius = value;
                        });

    UIElement* textColorRow = InspectorUI::AddRow(content);
    InspectorUI::AddLabel(textColorRow, "Text Color", "Hex color (#RRGGBB or #AARRGGBB)");
    UIElement* textColorCell = InspectorUI::AddFieldContainer(textColorRow);
    auto textColorField = std::make_unique<TextField>();
    textColorField->SetValueWithoutNotify(
        currentStyle.HasTextColor ? ColorUtils::FormatHexColor(currentStyle.TextColorArgb, ColorUtils::HexColorForm::Argb)
                                  : std::string());
    textColorField->SetOnValueChanged([this, nodeId](const std::string& value) {
        if (m_SyncingProperties)
            return;
        const UiBuilderNode* current = m_Document.FindNode(nodeId);
        if (!current)
            return;
        UiBuilderStyle updated = current->Style;
        const std::string_view trimmed = TrimWhitespaceView(value);
        if (trimmed.empty())
        {
            updated.HasTextColor = false;
        }
        else if (const std::optional<uint32_t> parsed =
                     ColorUtils::ParseHexColor(trimmed, ColorUtils::HexColorForm::Argb))
        {
            updated.HasTextColor = true;
            updated.TextColorArgb = *parsed;
        }
        else
        {
            SetStatusText("Use #RRGGBB or #AARRGGBB for Text Color.");
            return;
        }
        if (m_Document.SetStyle(nodeId, updated))
            RebuildAll();
    });
    textColorCell->AddChild(std::move(textColorField));

    UIElement* bgColorRow = InspectorUI::AddRow(content);
    InspectorUI::AddLabel(bgColorRow, "Background", "Hex background color (#RRGGBB or #AARRGGBB)");
    UIElement* bgColorCell = InspectorUI::AddFieldContainer(bgColorRow);
    auto bgColorField = std::make_unique<TextField>();
    bgColorField->SetValueWithoutNotify(
        currentStyle.HasBackgroundColor
            ? ColorUtils::FormatHexColor(currentStyle.BackgroundColorArgb, ColorUtils::HexColorForm::Argb)
            : std::string());
    bgColorField->SetOnValueChanged([this, nodeId](const std::string& value) {
        if (m_SyncingProperties)
            return;
        const UiBuilderNode* current = m_Document.FindNode(nodeId);
        if (!current)
            return;
        UiBuilderStyle updated = current->Style;
        const std::string_view trimmed = TrimWhitespaceView(value);
        if (trimmed.empty())
        {
            updated.HasBackgroundColor = false;
        }
        else if (const std::optional<uint32_t> parsed =
                     ColorUtils::ParseHexColor(trimmed, ColorUtils::HexColorForm::Argb))
        {
            updated.HasBackgroundColor = true;
            updated.BackgroundColorArgb = *parsed;
        }
        else
        {
            SetStatusText("Use #RRGGBB or #AARRGGBB for Background.");
            return;
        }
        if (m_Document.SetStyle(nodeId, updated))
            RebuildAll();
    });
    bgColorCell->AddChild(std::move(bgColorField));

    if (node->Kind == UiWidgetKind::Toggle)
    {
        UIElement* checkedRow = InspectorUI::AddRow(content);
        InspectorUI::AddLabel(checkedRow, "Checked", "Initial toggle state");
        UIElement* checkedCell = InspectorUI::AddFieldContainer(checkedRow);
        auto toggle = std::make_unique<Toggle>();
        toggle->SetValueWithoutNotify(node->Checked);
        toggle->SetOnValueChanged([this, nodeId](const bool& checked) {
            if (m_SyncingProperties)
                return;
            if (m_Document.SetChecked(nodeId, checked))
                RebuildAll();
        });
        checkedCell->AddChild(std::move(toggle));
    }
    else if (node->Kind == UiWidgetKind::Slider || node->Kind == UiWidgetKind::ProgressBar)
    {
        UIElement* valueRow = InspectorUI::AddRow(content);
        InspectorUI::AddLabel(valueRow, "Value", "Initial numeric value");
        UIElement* valueCell = InspectorUI::AddFieldContainer(valueRow);
        auto valueField = std::make_unique<FloatField>();
        valueField->SetValueWithoutNotify(node->NumericValue);
        valueField->SetOnValueChanged([this, nodeId](const float& value) {
            if (m_SyncingProperties)
                return;
            if (m_Document.SetNumericValue(nodeId, value))
                RebuildAll();
        });
        valueCell->AddChild(std::move(valueField));
    }

    m_SyncingProperties = false;
}

void UiBuilderPanel::AddFloatPropertyRow(UIElement* content, uint64_t nodeId, const char* labelText,
                                         const char* tooltip, float initialValue, float minimum,
                                         std::function<void(UiBuilderStyle&, float)> applyValue)
{
    UIElement* row = InspectorUI::AddRow(content);
    InspectorUI::AddLabel(row, labelText, tooltip);
    UIElement* cell = InspectorUI::AddFieldContainer(row);
    auto field = std::make_unique<FloatField>();
    field->SetValueRange(minimum, 4096.0f);
    field->SetValueWithoutNotify(initialValue);
    field->SetOnValueChanged([this, nodeId, applyValue = std::move(applyValue)](const float& value) {
        if (m_SyncingProperties)
            return;
        const UiBuilderNode* current = m_Document.FindNode(nodeId);
        if (!current)
            return;
        UiBuilderStyle updated = current->Style;
        applyValue(updated, value);
        if (m_Document.SetStyle(nodeId, updated))
            RebuildAll();
    });
    cell->AddChild(std::move(field));
}

void UiBuilderPanel::RefreshToolbarAndStatus()
{
    if (Button* undoButton = m_UndoButton.Get())
        undoButton->SetEnabled(m_Document.CanUndo());
    if (Button* redoButton = m_RedoButton.Get())
        redoButton->SetEnabled(m_Document.CanRedo());

    const UiBuilderNode* selected = m_Document.FindNode(m_SelectedNodeId);
    const bool canModifySelected = selected && selected->Id != m_Document.GetRootId();
    if (Button* deleteButton = m_DeleteButton.Get())
        deleteButton->SetEnabled(canModifySelected);
    if (Button* moveUpButton = m_MoveUpButton.Get())
        moveUpButton->SetEnabled(canModifySelected);
    if (Button* toRootButton = m_ToRootButton.Get())
        toRootButton->SetEnabled(canModifySelected && selected->ParentId != m_Document.GetRootId());
}

void UiBuilderPanel::ExportToPreviewBox()
{
    if (TextArea* exportOutput = m_ExportOutput.Get())
        exportOutput->SetValueWithoutNotify(BuildExportBundle(m_Document));
    SetStatusText("Exported XML and CSS for " + FormatCount(m_Document.GetNodeCount(), "node", "nodes") + ".");
}

void UiBuilderPanel::AddWidgetFromPalette(UiWidgetKind kind)
{
    const UiBuilderNode* selected = m_Document.FindNode(m_SelectedNodeId);
    uint64_t parentId = m_Document.GetRootId();
    if (selected)
        parentId = UiBuilderDocument::CanAcceptChildren(selected->Kind) ? selected->Id : selected->ParentId;
    if (parentId == 0)
        parentId = m_Document.GetRootId();

    const uint64_t addedId = m_Document.AddNode(parentId, kind);
    if (addedId == 0)
        return;
    m_SelectedNodeId = addedId;
    SetStatusText(std::string("Added ") + UiBuilderDocument::WidgetKindDisplayName(kind) + ".");
    RebuildAll();
}

void UiBuilderPanel::DeleteSelectedNode()
{
    const UiBuilderNode* selected = m_Document.FindNode(m_SelectedNodeId);
    if (!selected || selected->Id == m_Document.GetRootId())
        return;
    const uint64_t fallbackParent = selected->ParentId;
    if (!m_Document.RemoveNode(selected->Id))
        return;
    m_SelectedNodeId = fallbackParent != 0 ? fallbackParent : m_Document.GetRootId();
    SetStatusText("Removed widget.");
    RebuildAll();
}

void UiBuilderPanel::MoveSelectedUp()
{
    const UiBuilderNode* selected = m_Document.FindNode(m_SelectedNodeId);
    if (!selected || selected->Id == m_Document.GetRootId())
        return;
    const UiBuilderNode* parent = m_Document.FindNode(selected->ParentId);
    if (!parent)
        return;
    const auto foundIt = std::find(parent->ChildIds.begin(), parent->ChildIds.end(), selected->Id);
    if (foundIt == parent->ChildIds.end() || foundIt == parent->ChildIds.begin())
        return;
    const size_t newIndex = static_cast<size_t>(std::distance(parent->ChildIds.begin(), foundIt)) - 1;
    if (m_Document.ReparentNode(selected->Id, parent->Id, newIndex))
    {
        SetStatusText("Moved widget up.");
        RebuildAll();
    }
}

void UiBuilderPanel::ReparentSelectedToRoot()
{
    if (m_Document.ReparentNode(m_SelectedNodeId, m_Document.GetRootId()))
    {
        SetStatusText("Reparented widget under root.");
        RebuildAll();
    }
}

void UiBuilderPanel::UndoLastEdit()
{
    if (!m_Document.Undo())
        return;
    SetStatusText("Undid edit.");
    RebuildAll();
}

void UiBuilderPanel::RedoLastEdit()
{
    if (!m_Document.Redo())
        return;
    SetStatusText("Redid edit.");
    RebuildAll();
}

void UiBuilderPanel::OnPanelKey(UIEvent& event)
{
    if (Input::IsPrimaryShortcutModifier(event.Mods))
    {
        const bool shiftHeld = (event.Mods & Input::kModShift) != 0;
        if (event.Key == Input::kKeyCode_Z && !shiftHeld)
        {
            UndoLastEdit();
            event.Stop();
            return;
        }
        if ((event.Key == Input::kKeyCode_Z && shiftHeld) || event.Key == Input::kKeyCode_Y)
        {
            RedoLastEdit();
            event.Stop();
            return;
        }
    }
    if (event.Key == Input::kKeyCode_Delete && event.Target == this)
    {
        DeleteSelectedNode();
        event.Stop();
    }
}

void UiBuilderPanel::SetStatusText(const std::string& message)
{
    if (Label* status = m_StatusLabel.Get())
        status->SetText(message);
}

} // namespace GameEngine::Editor
