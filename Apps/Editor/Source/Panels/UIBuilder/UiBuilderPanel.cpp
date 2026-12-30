#include "Panels/UIBuilder/UiBuilderPanel.h"

#include "Assets/AssetRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Input/InputSystem.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Input/KeyCodes.h"
#include "Mathematics/Interpolation.h"
#include "Panels/ColorPickerPopup.h"
#include "Platform/Shell.h"
#include "Types/ColorUtils.h"
#include "Types/FormatNumber.h"
#include "Types/StringId.h"
#include "Types/StringUtils.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextArea.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/StyleProperties.h"
#include "UI/UIEvents.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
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
constexpr const char* kHierarchyRowLayoutPath = "UI/panels/UIBuilder/UiBuilderHierarchyRow.uxml";
constexpr const char* kPreviewNodeLayoutPath = "UI/panels/UIBuilder/UiBuilderPreviewNode.uxml";
constexpr const char* kPreviewProgressLayoutPath = "UI/panels/UIBuilder/UiBuilderPreviewProgressBar.uxml";
constexpr const char* kPreviewSliderLayoutPath = "UI/panels/UIBuilder/UiBuilderPreviewSlider.uxml";
constexpr const char* kPreviewToggleLayoutPath = "UI/panels/UIBuilder/UiBuilderPreviewToggle.uxml";
constexpr const char* kHiddenClass = "ui-builder-hidden";
constexpr const char* kSwatchUnsetClass = "ui-builder-color-swatch-unset";
constexpr float kDefaultPreviewWidth = 640.0f;
constexpr float kDefaultPreviewHeight = 360.0f;
constexpr float kMinReadablePreviewFontSize = 12.0f;
constexpr float kSliderThumbSizePx = 14.0f;
constexpr size_t kMaxIndentDepth = 8;

std::string FormatUiColor(uint32_t argb)
{
    const bool opaque = (argb >> 24) == 0xFFu;
    return ColorUtils::FormatHexColor(argb, opaque ? ColorUtils::HexColorForm::Rgb
                                                   : ColorUtils::HexColorForm::Argb);
}

bool ReadTextFile(const std::filesystem::path& path, std::string& outText)
{
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open())
        return false;
    outText.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return file.good() || file.eof();
}

bool WriteTextFile(const std::filesystem::path& path, const std::string& text)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.is_open())
        return false;
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    return file.good();
}

void UpdateColorSwatch(UIElement* swatch, bool hasColor, uint32_t argb)
{
    if (!swatch)
        return;
    if (hasColor)
    {
        swatch->RemoveClass(kSwatchUnsetClass);
        swatch->Style().Set(Style::BackgroundColor, argb);
    }
    else
    {
        swatch->AddClass(kSwatchUnsetClass);
        swatch->Style().Reset(Style::BackgroundColor);
    }
}

void SetElementHidden(UIElement* element, bool hidden)
{
    if (!element)
        return;
    if (hidden)
        element->AddClass(kHiddenClass);
    else
        element->RemoveClass(kHiddenClass);
}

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

bool ShouldHidePreviewCaption(const UiBuilderNode& node)
{
    return node.Text.empty() && !node.ChildIds.empty();
}

std::string PreviewNumericText(const UiBuilderNode& node)
{
    const float value = node.NumericValue;
    if (value >= 0.0f && value <= 1.0f)
        return std::to_string(static_cast<int>(std::lround(Math::Clamp01(value) * 100.0f))) + "%";
    return FormatFixed(static_cast<double>(value), 2);
}

std::string PreviewCaption(const UiBuilderNode& node)
{
    if (ShouldHidePreviewCaption(node))
        return {};
    if (node.Kind == UiWidgetKind::Toggle)
        return node.Text.empty() ? node.ElementId : node.Text;
    if (!node.Text.empty())
        return node.Text;
    if (node.Kind == UiWidgetKind::TextInput)
        return node.Placeholder.empty() ? node.ElementId : node.Placeholder;
    if (node.Kind == UiWidgetKind::ProgressBar || node.Kind == UiWidgetKind::Slider)
        return PreviewNumericText(node);
    if ((node.Kind == UiWidgetKind::Container && !node.Style.HasBackgroundColor) ||
        node.Kind == UiWidgetKind::Image)
        return node.ElementId;
    return node.ElementId + " (" + UiBuilderDocument::WidgetKindDisplayName(node.Kind) + ")";
}

void ApplyPreviewNodeStyle(UIElement& element, const UiBuilderNode& node, const UiBuilderLayoutRect& rect,
                           bool applyBackgroundAndRadius = true)
{
    StyleDeclaration& style = element.Style();
    style.Set(Style::Position, PositionType::Absolute);
    style.Set(Style::PositionLeft, StyleLength::Px(rect.Position.x));
    style.Set(Style::PositionTop, StyleLength::Px(rect.Position.y));
    style.Set(Style::Width, StyleLength::Px(rect.Size.x));
    style.Set(Style::Height, StyleLength::Px(rect.Size.y));
    if (UiBuilderDocument::CanAcceptChildren(node.Kind))
    {
        style.Set(Style::FlexDir, ToEngineFlexDirection(node.Style.FlexDirection));
        style.Set(Style::JustifyContent, ToEngineJustifyContent(node.Style.JustifyContent));
        style.Set(Style::AlignItems, ToEngineAlignItems(node.Style.AlignItems));
    }
    if (applyBackgroundAndRadius && node.Style.HasBackgroundColor)
        style.Set(Style::BackgroundColor, node.Style.BackgroundColorArgb);
    if (applyBackgroundAndRadius && node.Style.HasBorderRadius)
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

Label* FindRowLabelForField(UIElement* field)
{
    if (!field)
        return nullptr;
    UIElement* fieldContainer = field->GetParent();
    UIElement* row = fieldContainer ? fieldContainer->GetParent() : nullptr;
    if (!row || row->GetChildren().empty())
        return nullptr;
    UIElement* labelCell = row->GetChildren()[0].get();
    if (!labelCell)
        return nullptr;
    if (auto* direct = dynamic_cast<Label*>(labelCell))
        return direct;
    if (!labelCell->GetChildren().empty())
        return dynamic_cast<Label*>(labelCell->GetChildren()[0].get());
    return nullptr;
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
      m_SelectedNodeId(0),
      m_LastCanvasSize{kDefaultPreviewWidth, kDefaultPreviewHeight}
{
    m_Document.LoadDemoLayout();
    m_SelectedNodeId = m_Document.GetRootId();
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
    m_HoveredNodeId = 0;
    RebuildHierarchy();
    RebuildCanvasPreview();
    RebuildProperties();
    RefreshToolbarAndStatus();
}

void UiBuilderPanel::SetHoveredNode(uint64_t nodeId)
{
    if (nodeId != 0 && (!m_Document.FindNode(nodeId) || nodeId == m_SelectedNodeId))
        nodeId = 0;
    if (m_HoveredNodeId == nodeId)
        return;
    ApplyHoverClasses(m_HoveredNodeId, false);
    m_HoveredNodeId = nodeId;
    ApplyHoverClasses(m_HoveredNodeId, true);
}

void UiBuilderPanel::ClearHoveredNode(uint64_t nodeId)
{
    if (m_HoveredNodeId == nodeId)
        SetHoveredNode(0);
}

void UiBuilderPanel::ApplyHoverClasses(uint64_t nodeId, bool hovered)
{
    if (nodeId == 0 || (hovered && nodeId == m_SelectedNodeId))
        return;
    if (const auto* rowRef = m_HierarchyRowElements.Find(nodeId))
    {
        if (UIElement* row = rowRef->Get())
        {
            if (hovered)
                row->AddClass("ui-builder-tree-row-hovered");
            else
                row->RemoveClass("ui-builder-tree-row-hovered");
        }
    }
    if (const auto* previewRef = m_PreviewNodeElements.Find(nodeId))
    {
        if (UIElement* preview = previewRef->Get())
        {
            if (hovered)
                preview->AddClass("ui-builder-preview-hovered");
            else
                preview->RemoveClass("ui-builder-preview-hovered");
        }
    }
}

void UiBuilderPanel::OnPostLayout()
{
    AssetBoundDockPanel::OnPostLayout();
    const UIElement* sizeHost = m_CanvasScroll.Get();
    if (!sizeHost)
        sizeHost = m_CanvasHost.Get();
    if (!sizeHost)
        return;
    const float width = sizeHost->GetLayoutWidth();
    const float height = sizeHost->GetLayoutHeight();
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

void UiBuilderPanel::BindPaletteButton(const char* id, UiWidgetKind kind)
{
    if (Button* button = FindById<Button>(HashStringId(id)).Get())
        button->SetOnClick([this, kind](UIEvent&) { AddWidgetFromPalette(kind); });
}

void UiBuilderPanel::BindFloatPropertyField(WeakRef<FloatField>& outField, const char* id,
                                            std::function<void(UiBuilderStyle&, float)> applyValue)
{
    outField = FindById<FloatField>(HashStringId(id));
    FloatField* field = outField.Get();
    if (!field)
        return;
    field->SetValueRange(0.0f, 4096.0f);
    field->EnableDragToChange();
    if (Label* label = FindRowLabelForField(field))
        InspectorDrag::SetupLabelDragFloat(label, field,
                                           [field]() { field->NotifyValueChanged(); },
                                           [field]() { field->NotifyValueChanged(); },
                                           0.0f, 0.0f, 4096.0f);
    field->SetOnValueChanged([this, applyValue = std::move(applyValue)](const float& value) {
        if (m_SyncingProperties)
            return;
        const uint64_t nodeId = m_SelectedNodeId;
        const UiBuilderNode* current = m_Document.FindNode(nodeId);
        if (!current)
            return;
        UiBuilderStyle updated = current->Style;
        applyValue(updated, std::round(value));
        if (m_Document.SetStyle(nodeId, updated))
            RebuildAll();
    });
}

void UiBuilderPanel::BindColorPropertyField(WeakRef<TextField>& outField, const char* id, bool isBackground,
                                            const char* invalidMessage)
{
    outField = FindById<TextField>(HashStringId(id));
    TextField* field = outField.Get();
    if (!field)
        return;
    field->SetOnValueChanged([this, isBackground, invalidMessage](const std::string& value) {
        if (m_SyncingProperties)
            return;
        const uint64_t nodeId = m_SelectedNodeId;
        const UiBuilderNode* current = m_Document.FindNode(nodeId);
        if (!current)
            return;
        UiBuilderStyle updated = current->Style;
        const std::string_view trimmed = TrimWhitespaceView(value);
        if (trimmed.empty())
        {
            if (isBackground)
                updated.HasBackgroundColor = false;
            else
                updated.HasTextColor = false;
        }
        else if (const std::optional<uint32_t> parsed =
                     ColorUtils::ParseHexColor(trimmed, ColorUtils::HexColorForm::Argb))
        {
            if (isBackground)
            {
                updated.HasBackgroundColor = true;
                updated.BackgroundColorArgb = *parsed;
            }
            else
            {
                updated.HasTextColor = true;
                updated.TextColorArgb = *parsed;
            }
        }
        else
        {
            SetStatusText(invalidMessage);
            return;
        }
        if (m_Document.SetStyle(nodeId, updated))
            RebuildAll();
    });
}

void UiBuilderPanel::BindElements()
{
    m_NewButton = FindById<Button>("UiBuilderNew"_sid);
    m_OpenButton = FindById<Button>("UiBuilderOpen"_sid);
    m_SaveButton = FindById<Button>("UiBuilderSave"_sid);
    m_UndoButton = FindById<Button>("UiBuilderUndo"_sid);
    m_RedoButton = FindById<Button>("UiBuilderRedo"_sid);
    m_ExportButton = FindById<Button>("UiBuilderExport"_sid);
    m_DeleteButton = FindById<Button>("UiBuilderDelete"_sid);
    m_DuplicateButton = FindById<Button>("UiBuilderDuplicate"_sid);
    m_MoveUpButton = FindById<Button>("UiBuilderMoveUp"_sid);
    m_MoveDownButton = FindById<Button>("UiBuilderMoveDown"_sid);
    m_ToRootButton = FindById<Button>("UiBuilderToRoot"_sid);
    m_StatusLabel = FindById<Label>("UiBuilderStatus"_sid);
    m_HierarchyScroll = FindById<ScrollView>("UiBuilderHierarchy"_sid);
    m_HierarchyContent = FindById<UIElement>("UiBuilderHierarchyContent"_sid);
    m_CanvasScroll = FindById<ScrollView>("UiBuilderCanvasScroll"_sid);
    m_CanvasHost = FindById<UIElement>("UiBuilderCanvas"_sid);
    m_PropertiesScroll = FindById<ScrollView>("UiBuilderProperties"_sid);
    m_PropertiesContent = FindById<UIElement>("UiBuilderPropertiesContent"_sid);
    m_ExportSection = FindById<UIElement>("UiBuilderExportSection"_sid);
    m_ExportScroll = FindById<ScrollView>("UiBuilderExportScroll"_sid);
    m_ExportOutput = FindById<TextArea>("UiBuilderExportOutput"_sid);

    if (Button* newButton = m_NewButton.Get())
        newButton->SetOnClick([this](UIEvent&) { NewDocument(); });
    if (Button* openButton = m_OpenButton.Get())
        openButton->SetOnClick([this](UIEvent&) { OpenDocument(); });
    if (Button* saveButton = m_SaveButton.Get())
        saveButton->SetOnClick([this](UIEvent&) { SaveDocument(); });
    if (Button* undoButton = m_UndoButton.Get())
        undoButton->SetOnClick([this](UIEvent&) { UndoLastEdit(); });
    if (Button* redoButton = m_RedoButton.Get())
        redoButton->SetOnClick([this](UIEvent&) { RedoLastEdit(); });
    if (Button* exportButton = m_ExportButton.Get())
        exportButton->SetOnClick([this](UIEvent&) { ToggleExportDrawer(); });
    if (Button* deleteButton = m_DeleteButton.Get())
        deleteButton->SetOnClick([this](UIEvent&) { DeleteSelectedNode(); });
    if (Button* duplicateButton = m_DuplicateButton.Get())
        duplicateButton->SetOnClick([this](UIEvent&) { DuplicateSelectedNode(); });
    if (Button* moveUpButton = m_MoveUpButton.Get())
        moveUpButton->SetOnClick([this](UIEvent&) { MoveSelectedUp(); });
    if (Button* moveDownButton = m_MoveDownButton.Get())
        moveDownButton->SetOnClick([this](UIEvent&) { MoveSelectedDown(); });
    if (Button* toRootButton = m_ToRootButton.Get())
        toRootButton->SetOnClick([this](UIEvent&) { ReparentSelectedToRoot(); });
    if (ScrollView* canvasScroll = m_CanvasScroll.Get())
    {
        canvasScroll->RegisterEventHandler(kEventMouseLeave, [this](UIEvent&) { SetHoveredNode(0); });
        if (UIElement* canvasHost = m_CanvasHost.Get(); canvasHost && canvasHost->GetParent() == canvasScroll)
            canvasScroll->AddContent(canvasScroll->TakeChild(canvasHost));
    }
    if (UIElement* canvasHost = m_CanvasHost.Get())
        canvasHost->RegisterEventHandler(kEventMouseLeave, [this](UIEvent&) { SetHoveredNode(0); });
    if (ScrollView* hierarchyScroll = m_HierarchyScroll.Get())
        hierarchyScroll->RegisterEventHandler(kEventMouseLeave, [this](UIEvent&) { SetHoveredNode(0); });
    SetElementHidden(m_ExportSection.Get(), !m_ExportVisible);
    if (TextArea* exportArea = m_ExportOutput.Get())
    {
        exportArea->SetReadOnly(true);
        if (m_ContextMenuExportOutput.Get() != exportArea)
        {
            exportArea->EnableClipboardContextMenu();
            m_ContextMenuExportOutput = UIElement::MakeWeakRef(exportArea);
        }
        if (ScrollView* exportScroll = m_ExportScroll.Get(); exportScroll && exportArea->GetParent() == exportScroll)
            exportScroll->AddContent(exportScroll->TakeChild(exportArea));
    }

    if (ScrollView* hierarchyScroll = m_HierarchyScroll.Get())
    {
        if (UIElement* content = m_HierarchyContent.Get(); content && content->GetParent() == hierarchyScroll)
            hierarchyScroll->AddContent(hierarchyScroll->TakeChild(content));
    }
    if (ScrollView* propertiesScroll = m_PropertiesScroll.Get())
    {
        if (UIElement* horizontalBar = propertiesScroll->GetHorizontalScrollbar())
            horizontalBar->AddClass("inspector-scroll-horizontal-bar");
        if (UIElement* content = m_PropertiesContent.Get(); content && content->GetParent() == propertiesScroll)
            propertiesScroll->AddContent(propertiesScroll->TakeChild(content));
    }

    BindPaletteButton("UiBuilderPaletteContainer", UiWidgetKind::Container);
    BindPaletteButton("UiBuilderPalettePanel", UiWidgetKind::Panel);
    BindPaletteButton("UiBuilderPaletteLabel", UiWidgetKind::Label);
    BindPaletteButton("UiBuilderPaletteButton", UiWidgetKind::Button);
    BindPaletteButton("UiBuilderPaletteTextInput", UiWidgetKind::TextInput);
    BindPaletteButton("UiBuilderPaletteSlider", UiWidgetKind::Slider);
    BindPaletteButton("UiBuilderPaletteToggle", UiWidgetKind::Toggle);
    BindPaletteButton("UiBuilderPaletteImage", UiWidgetKind::Image);
    BindPaletteButton("UiBuilderPaletteScrollView", UiWidgetKind::ScrollView);
    BindPaletteButton("UiBuilderPaletteProgressBar", UiWidgetKind::ProgressBar);

    m_SyncingProperties = true;

    m_IdField = FindById<TextField>("UiBuilderPropId"_sid);
    if (TextField* idField = m_IdField.Get())
    {
        idField->SetOnValueChanged([this](const std::string& value) {
            if (m_SyncingProperties)
                return;
            if (m_Document.SetElementId(m_SelectedNodeId, value))
            {
                SetStatusText("Renamed element ID to " + value);
                RebuildAll();
            }
            else
            {
                SetStatusText("Element ID must be unique and start with a letter or underscore.");
            }
        });
    }

    m_TextField = FindById<TextField>("UiBuilderPropText"_sid);
    if (TextField* textField = m_TextField.Get())
    {
        textField->SetOnValueChanged([this](const std::string& value) {
            if (m_SyncingProperties)
                return;
            if (m_Document.SetText(m_SelectedNodeId, value))
                RebuildAll();
        });
    }

    m_RowPlaceholder = FindById<UIElement>("UiBuilderRowPlaceholder"_sid);
    m_PlaceholderField = FindById<TextField>("UiBuilderPropPlaceholder"_sid);
    if (TextField* placeholderField = m_PlaceholderField.Get())
    {
        placeholderField->SetOnValueChanged([this](const std::string& value) {
            if (m_SyncingProperties)
                return;
            if (m_Document.SetPlaceholder(m_SelectedNodeId, value))
                RebuildAll();
        });
    }

    m_ClassesField = FindById<TextField>("UiBuilderPropClasses"_sid);
    if (TextField* classesField = m_ClassesField.Get())
    {
        classesField->SetOnValueChanged([this](const std::string& value) {
            if (m_SyncingProperties)
                return;
            if (m_Document.SetClasses(m_SelectedNodeId, value))
                RebuildAll();
        });
    }

    const std::vector<std::string> flexDirectionOptions = {"Column", "Row"};
    const std::vector<std::string> justifyOptions = {
        "Flex Start", "Center", "Flex End", "Space Between", "Space Around", "Space Evenly",
    };
    const std::vector<std::string> alignOptions = {"Stretch", "Flex Start", "Center", "Flex End"};

    m_DirectionDropdown = FindById<Dropdown>("UiBuilderPropDirection"_sid);
    if (Dropdown* dirDropdown = m_DirectionDropdown.Get())
    {
        dirDropdown->SetOptionsFromLabels(flexDirectionOptions, 0);
        dirDropdown->SetOnValueChanged([this](const std::string& selected) {
            if (m_SyncingProperties)
                return;
            const uint64_t nodeId = m_SelectedNodeId;
            const UiBuilderNode* current = m_Document.FindNode(nodeId);
            if (!current)
                return;
            UiBuilderStyle updated = current->Style;
            updated.FlexDirection = selected == "Row" ? UiFlexDirection::Row : UiFlexDirection::Column;
            if (m_Document.SetStyle(nodeId, updated))
                RebuildAll();
        });
    }

    m_JustifyDropdown = FindById<Dropdown>("UiBuilderPropJustify"_sid);
    if (Dropdown* justifyDropdown = m_JustifyDropdown.Get())
    {
        justifyDropdown->SetOptionsFromLabels(justifyOptions, 0);
        justifyDropdown->SetOnValueChanged([this](const std::string& selected) {
            if (m_SyncingProperties)
                return;
            const uint64_t nodeId = m_SelectedNodeId;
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
    }

    m_AlignDropdown = FindById<Dropdown>("UiBuilderPropAlign"_sid);
    if (Dropdown* alignDropdown = m_AlignDropdown.Get())
    {
        alignDropdown->SetOptionsFromLabels(alignOptions, 0);
        alignDropdown->SetOnValueChanged([this](const std::string& selected) {
            if (m_SyncingProperties)
                return;
            const uint64_t nodeId = m_SelectedNodeId;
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
    }

    BindFloatPropertyField(m_GapField, "UiBuilderPropGap",
                           [](UiBuilderStyle& style, float value) { style.Gap = value; });
    BindFloatPropertyField(m_PaddingField, "UiBuilderPropPadding",
                           [](UiBuilderStyle& style, float value) { style.Padding = UiBoxEdges::Uniform(value); });
    BindFloatPropertyField(m_MarginField, "UiBuilderPropMargin",
                           [](UiBuilderStyle& style, float value) { style.Margin = UiBoxEdges::Uniform(value); });
    BindFloatPropertyField(m_WidthField, "UiBuilderPropWidth",
                           [](UiBuilderStyle& style, float value) {
                               style.Width = value > 0.0f ? UiLength::Px(value) : UiLength::Auto();
                           });
    BindFloatPropertyField(m_HeightField, "UiBuilderPropHeight",
                           [](UiBuilderStyle& style, float value) {
                               style.Height = value > 0.0f ? UiLength::Px(value) : UiLength::Auto();
                           });
    BindFloatPropertyField(m_FontSizeField, "UiBuilderPropFontSize",
                           [](UiBuilderStyle& style, float value) {
                               style.HasFontSize = value > 0.0f;
                               style.FontSize = value > 0.0f ? value : 14.0f;
                           });
    BindFloatPropertyField(m_RadiusField, "UiBuilderPropRadius",
                           [](UiBuilderStyle& style, float value) {
                               style.HasBorderRadius = value > 0.0f;
                               style.BorderRadius = value;
                           });

    m_TextColorSwatch = FindById<UIElement>("UiBuilderPropTextColorSwatch"_sid);
    if (UIElement* textSwatch = m_TextColorSwatch.Get())
    {
        textSwatch->RegisterEventHandler(kEventMouseDown, [this](UIEvent& event) {
            if (event.Button != 0)
                return;
            OpenColorPicker(false, event.X, event.Y);
            event.Stop();
        });
    }
    BindColorPropertyField(m_TextColorField, "UiBuilderPropTextColor", false,
                           "Use #RRGGBB or #AARRGGBB for Text Color.");

    m_BgColorSwatch = FindById<UIElement>("UiBuilderPropBackgroundSwatch"_sid);
    if (UIElement* bgSwatch = m_BgColorSwatch.Get())
    {
        bgSwatch->RegisterEventHandler(kEventMouseDown, [this](UIEvent& event) {
            if (event.Button != 0)
                return;
            OpenColorPicker(true, event.X, event.Y);
            event.Stop();
        });
    }
    BindColorPropertyField(m_BgColorField, "UiBuilderPropBackground", true,
                           "Use #RRGGBB or #AARRGGBB for Background.");

    m_RowChecked = FindById<UIElement>("UiBuilderRowChecked"_sid);
    m_CheckedToggle = FindById<Toggle>("UiBuilderPropChecked"_sid);
    if (Toggle* toggle = m_CheckedToggle.Get())
    {
        toggle->SetOnValueChanged([this](const bool& checked) {
            if (m_SyncingProperties)
                return;
            if (m_Document.SetChecked(m_SelectedNodeId, checked))
                RebuildAll();
        });
    }

    m_RowValue = FindById<UIElement>("UiBuilderRowValue"_sid);
    m_ValueField = FindById<FloatField>("UiBuilderPropValue"_sid);
    if (FloatField* valueField = m_ValueField.Get())
    {
        valueField->EnableDragToChange();
        if (Label* label = FindRowLabelForField(valueField))
            InspectorDrag::SetupLabelDragFloat(label, valueField,
                                               [valueField]() { valueField->NotifyValueChanged(); },
                                               [valueField]() { valueField->NotifyValueChanged(); },
                                               0.0f);
        valueField->SetOnValueChanged([this](const float& value) {
            if (m_SyncingProperties)
                return;
            if (m_Document.SetNumericValue(m_SelectedNodeId, value))
                RebuildAll();
        });
    }

    m_SyncingProperties = false;
    RebuildAll();
    if (TextArea* exportOutput = m_ExportOutput.Get())
        exportOutput->SetValueWithoutNotify(BuildExportBundle(m_Document));
}

void UiBuilderPanel::RebuildAll()
{
    if (!m_Document.FindNode(m_SelectedNodeId))
        m_SelectedNodeId = m_Document.GetRootId();
    m_HoveredNodeId = 0;
    RebuildHierarchy();
    RebuildCanvasPreview();
    RebuildProperties();
    RefreshToolbarAndStatus();
    if (m_ExportVisible)
    {
        if (TextArea* exportOutput = m_ExportOutput.Get())
            exportOutput->SetValueWithoutNotify(BuildExportBundle(m_Document));
    }
}

void UiBuilderPanel::RebuildHierarchy()
{
    UIElement* content = m_HierarchyContent.Get();
    if (!content)
        return;
    m_HierarchyRowElements.Clear();
    content->RemoveAllChildren();

    std::vector<uint64_t> order;
    CollectHierarchyOrder(m_Document, m_Document.GetRootId(), order);
    for (const uint64_t nodeId : order)
    {
        const UiBuilderNode* node = m_Document.FindNode(nodeId);
        if (!node)
            continue;
        UIElement* row = ControlLayoutLoader::Mount(*content, kHierarchyRowLayoutPath);
        if (!row)
            continue;
        m_HierarchyRowElements.InsertOrAssign(nodeId, UIElement::MakeWeakRef(row));
        const size_t depth = ComputeNodeDepth(m_Document, nodeId);
        row->AddClass("ui-builder-depth-" + std::to_string(depth));
        if (nodeId == m_HoveredNodeId && nodeId != m_SelectedNodeId)
            row->AddClass("ui-builder-tree-row-hovered");
        if (nodeId == m_SelectedNodeId)
            row->AddClass("ui-builder-tree-row-selected");

        const auto& children = row->GetChildren();
        if (children.size() >= 1)
        {
            if (auto* nameLabel = dynamic_cast<Label*>(children[0].get()))
                nameLabel->SetText(node->ElementId);
        }
        if (children.size() >= 2)
        {
            if (auto* kindLabel = dynamic_cast<Label*>(children[1].get()))
                kindLabel->SetText(UiBuilderDocument::WidgetKindDisplayName(node->Kind));
        }

        row->RegisterEventHandler(kEventMouseEnter, [this, nodeId](UIEvent&) { SetHoveredNode(nodeId); });
        row->RegisterEventHandler(kEventMouseLeave, [this, nodeId](UIEvent&) { ClearHoveredNode(nodeId); });
        row->RegisterEventHandler(kEventMouseDown, [this, nodeId](UIEvent&) { SelectNode(nodeId); });
    }
}

void UiBuilderPanel::RebuildCanvasPreview()
{
    UIElement* canvas = m_CanvasHost.Get();
    if (!canvas)
        return;
    m_PreviewNodeElements.Clear();
    canvas->RemoveAllChildren();

    const std::vector<UiBuilderLayoutRect> rects = m_Document.ComputePreviewLayout(m_LastCanvasSize);
    FlatMap<uint64_t, UiBuilderLayoutRect> rectById;
    float requiredHeight = m_LastCanvasSize.y;
    for (const UiBuilderLayoutRect& rect : rects)
    {
        rectById.InsertOrAssign(rect.NodeId, rect);
        requiredHeight = std::max(requiredHeight, rect.Position.y + rect.Size.y);
    }
    canvas->Style().Set(Style::Height, StyleLength::Px(requiredHeight));

    for (const UiBuilderLayoutRect& rect : rects)
    {
        const UiBuilderNode* node = m_Document.FindNode(rect.NodeId);
        if (!node)
            continue;
        const bool isProgress = node->Kind == UiWidgetKind::ProgressBar;
        const bool isSlider = node->Kind == UiWidgetKind::Slider;
        const bool isToggle = node->Kind == UiWidgetKind::Toggle;
        const char* templatePath = kPreviewNodeLayoutPath;
        if (isProgress)
            templatePath = kPreviewProgressLayoutPath;
        else if (isSlider)
            templatePath = kPreviewSliderLayoutPath;
        else if (isToggle)
            templatePath = kPreviewToggleLayoutPath;

        UIElement* mountParent = canvas;
        UiBuilderLayoutRect localRect = rect;
        if (node->ParentId != 0)
        {
            if (const auto* parentElementRef = m_PreviewNodeElements.Find(node->ParentId))
            {
                if (UIElement* parentElement = parentElementRef->Get())
                {
                    mountParent = parentElement;
                    if (const UiBuilderLayoutRect* parentRect = rectById.Find(node->ParentId))
                        localRect.Position = rect.Position - parentRect->Position;
                }
            }
        }

        UIElement* previewBox = ControlLayoutLoader::Mount(*mountParent, templatePath);
        if (!previewBox)
            continue;
        const uint64_t clickedId = rect.NodeId;
        m_PreviewNodeElements.InsertOrAssign(clickedId, UIElement::MakeWeakRef(previewBox));
        if (node->Kind == UiWidgetKind::Panel)
            previewBox->AddClass("ui-builder-preview-panel");
        else if (node->Kind == UiWidgetKind::Container && !node->Style.HasBackgroundColor)
            previewBox->AddClass(node->ChildIds.empty() ? "ui-builder-preview-empty-container"
                                                        : "ui-builder-preview-container-transparent");
        else if (node->Kind == UiWidgetKind::Button)
            previewBox->AddClass("ui-builder-preview-button");
        else if (node->Kind == UiWidgetKind::TextInput)
            previewBox->AddClass("ui-builder-preview-input");
        else if (node->Kind == UiWidgetKind::Image)
            previewBox->AddClass("ui-builder-preview-image");
        else if (node->Kind == UiWidgetKind::ScrollView)
            previewBox->AddClass("ui-builder-preview-scrollview");
        else if (node->Kind == UiWidgetKind::Label)
            previewBox->AddClass(node->Style.HasBackgroundColor ? "ui-builder-preview-badge"
                                                                : "ui-builder-preview-label");
        else if (!isProgress && !isSlider && !isToggle && !UiBuilderDocument::CanAcceptChildren(node->Kind))
            previewBox->AddClass("ui-builder-preview-leaf");

        if (clickedId == m_HoveredNodeId && clickedId != m_SelectedNodeId)
            previewBox->AddClass("ui-builder-preview-hovered");
        if (clickedId == m_SelectedNodeId)
            previewBox->AddClass("ui-builder-preview-selected");
        ApplyPreviewNodeStyle(*previewBox, *node, localRect, !isProgress && !isSlider && !isToggle);

        const auto& children = previewBox->GetChildren();
        if (isProgress && children.size() >= 2)
        {
            const std::string captionText = PreviewNumericText(*node);
            const float labelWidth =
                std::min(48.0f, std::max(30.0f, static_cast<float>(captionText.size()) * 7.5f + 4.0f));
            const float trackWidth = std::max(0.0f, rect.Size.x - labelWidth - 8.0f);
            UIElement* track = children[0].get();
            if (track)
            {
                if (node->Style.HasBorderRadius)
                {
                    const float radius = std::max(0.0f, node->Style.BorderRadius);
                    track->Style().Set(Style::BorderRadius, CornerRadiiTLTRBRBL(radius, radius, radius, radius));
                }
                if (!track->GetChildren().empty() && track->GetChildren()[0])
                {
                    StyleDeclaration& fillStyle = track->GetChildren()[0]->Style();
                    fillStyle.Set(Style::Width,
                                  StyleLength::Px(trackWidth * Math::Clamp01(node->NumericValue)));
                    if (node->Style.HasBackgroundColor)
                        fillStyle.Set(Style::BackgroundColor, node->Style.BackgroundColorArgb);
                    if (node->Style.HasBorderRadius)
                    {
                        const float radius = std::max(0.0f, node->Style.BorderRadius);
                        fillStyle.Set(Style::BorderRadius, CornerRadiiTLTRBRBL(radius, radius, radius, radius));
                    }
                }
            }
            if (auto* valueLabel = dynamic_cast<Label*>(children[1].get()))
            {
                valueLabel->SetText(captionText);
                ApplyPreviewLabelStyle(*valueLabel, *node);
            }
        }
        else if (isSlider && children.size() >= 2)
        {
            const std::string captionText = PreviewNumericText(*node);
            const float labelWidth =
                std::min(48.0f, std::max(30.0f, static_cast<float>(captionText.size()) * 7.5f + 4.0f));
            const float trackWidth = std::max(0.0f, rect.Size.x - labelWidth - 12.0f);
            const float frac = (node->NumericValue >= 0.0f && node->NumericValue <= 1.0f)
                                   ? Math::Clamp01(node->NumericValue)
                                   : 0.5f;
            if (UIElement* track = children[0].get(); track && track->GetChildren().size() >= 2)
            {
                if (UIElement* fill = track->GetChildren()[0].get())
                    fill->Style().Set(Style::Width, StyleLength::Px(trackWidth * frac));
                if (UIElement* thumb = track->GetChildren()[1].get())
                {
                    const float thumbLeft = std::clamp(trackWidth * frac - kSliderThumbSizePx * 0.5f, 0.0f,
                                                       std::max(0.0f, trackWidth - kSliderThumbSizePx));
                    thumb->Style().Set(Style::PositionLeft, StyleLength::Px(thumbLeft));
                }
            }
            if (auto* valueLabel = dynamic_cast<Label*>(children[1].get()))
            {
                valueLabel->SetText(captionText);
                ApplyPreviewLabelStyle(*valueLabel, *node);
            }
        }
        else if (isToggle && children.size() >= 2)
        {
            if (UIElement* track = children[0].get(); track && node->Checked)
                track->AddClass("ui-builder-preview-toggle-track-checked");
            if (auto* caption = dynamic_cast<Label*>(children[1].get()))
            {
                caption->SetText(PreviewCaption(*node));
                ApplyPreviewLabelStyle(*caption, *node);
            }
        }
        else if (!children.empty())
        {
            if (auto* caption = dynamic_cast<Label*>(children[0].get()))
            {
                const bool hideCaption = ShouldHidePreviewCaption(*node);
                SetElementHidden(caption, hideCaption);
                if (!hideCaption)
                {
                    caption->SetText(PreviewCaption(*node));
                    const bool isPlaceholderCaption =
                        (node->Kind == UiWidgetKind::TextInput && node->Text.empty()) ||
                        (node->Kind == UiWidgetKind::Container && node->Text.empty() &&
                         !node->Style.HasBackgroundColor) ||
                        (node->Kind == UiWidgetKind::Image && node->Text.empty());
                    if (isPlaceholderCaption)
                        caption->AddClass("ui-builder-preview-caption-placeholder");
                    ApplyPreviewLabelStyle(*caption, *node);
                }
            }
        }

        previewBox->RegisterEventHandler(kEventMouseEnter, [this, clickedId](UIEvent& event) {
            SetHoveredNode(clickedId);
            event.Stop();
        });
        previewBox->RegisterEventHandler(kEventMouseLeave, [this, clickedId](UIEvent&) {
            ClearHoveredNode(clickedId);
        });
        previewBox->RegisterEventHandler(kEventMouseDown, [this, clickedId](UIEvent& event) {
            SelectNode(clickedId);
            event.Stop();
        });
    }
}

void UiBuilderPanel::RebuildProperties()
{
    const UiBuilderNode* node = m_Document.FindNode(m_SelectedNodeId);
    if (!node)
        return;

    m_SyncingProperties = true;
    const UiBuilderStyle& style = node->Style;

    if (TextField* idField = m_IdField.Get())
        idField->SetValueWithoutNotify(node->ElementId);
    if (TextField* textField = m_TextField.Get())
        textField->SetValueWithoutNotify(node->Text);
    const bool showPlaceholder = node->Kind == UiWidgetKind::TextInput;
    SetElementHidden(m_RowPlaceholder.Get(), !showPlaceholder);
    if (showPlaceholder)
    {
        if (TextField* placeholderField = m_PlaceholderField.Get())
            placeholderField->SetValueWithoutNotify(node->Placeholder);
    }
    if (TextField* classesField = m_ClassesField.Get())
        classesField->SetValueWithoutNotify(node->Classes);

    if (Dropdown* dirDropdown = m_DirectionDropdown.Get())
        dirDropdown->SetSelectedIndexWithoutNotify(style.FlexDirection == UiFlexDirection::Row ? 1 : 0);
    if (Dropdown* justifyDropdown = m_JustifyDropdown.Get())
        justifyDropdown->SetSelectedIndexWithoutNotify(static_cast<int>(style.JustifyContent));
    if (Dropdown* alignDropdown = m_AlignDropdown.Get())
        alignDropdown->SetSelectedIndexWithoutNotify(static_cast<int>(style.AlignItems));

    if (FloatField* gapField = m_GapField.Get())
        gapField->SetValueWithoutNotify(style.Gap);
    if (FloatField* paddingField = m_PaddingField.Get())
        paddingField->SetValueWithoutNotify(style.Padding.Top);
    if (FloatField* marginField = m_MarginField.Get())
        marginField->SetValueWithoutNotify(style.Margin.Top);
    if (FloatField* widthField = m_WidthField.Get())
        widthField->SetValueWithoutNotify(style.Width.IsAuto ? 0.0f : style.Width.Value);
    if (FloatField* heightField = m_HeightField.Get())
        heightField->SetValueWithoutNotify(style.Height.IsAuto ? 0.0f : style.Height.Value);
    if (FloatField* fontSizeField = m_FontSizeField.Get())
        fontSizeField->SetValueWithoutNotify(style.HasFontSize ? style.FontSize : 0.0f);
    if (FloatField* radiusField = m_RadiusField.Get())
        radiusField->SetValueWithoutNotify(style.HasBorderRadius ? style.BorderRadius : 0.0f);

    UpdateColorSwatch(m_TextColorSwatch.Get(), style.HasTextColor, style.TextColorArgb);
    if (TextField* textColorField = m_TextColorField.Get())
    {
        textColorField->SetValueWithoutNotify(style.HasTextColor ? FormatUiColor(style.TextColorArgb)
                                                                 : std::string());
    }
    UpdateColorSwatch(m_BgColorSwatch.Get(), style.HasBackgroundColor, style.BackgroundColorArgb);
    if (TextField* bgColorField = m_BgColorField.Get())
    {
        bgColorField->SetValueWithoutNotify(style.HasBackgroundColor ? FormatUiColor(style.BackgroundColorArgb)
                                                                       : std::string());
    }

    const bool showChecked = node->Kind == UiWidgetKind::Toggle;
    const bool showValue = node->Kind == UiWidgetKind::Slider || node->Kind == UiWidgetKind::ProgressBar;
    SetElementHidden(m_RowChecked.Get(), !showChecked);
    SetElementHidden(m_RowValue.Get(), !showValue);

    if (showChecked)
    {
        if (Toggle* toggle = m_CheckedToggle.Get())
            toggle->SetValueWithoutNotify(node->Checked);
    }
    if (showValue)
    {
        if (FloatField* valueField = m_ValueField.Get())
            valueField->SetValueWithoutNotify(node->NumericValue);
    }

    m_SyncingProperties = false;
}

void UiBuilderPanel::RefreshToolbarAndStatus()
{
    if (Button* undoButton = m_UndoButton.Get())
        undoButton->SetEnabled(m_Document.CanUndo());
    if (Button* redoButton = m_RedoButton.Get())
        redoButton->SetEnabled(m_Document.CanRedo());

    const UiBuilderNode* selected = m_Document.FindNode(m_SelectedNodeId);
    const bool canModifySelected = selected && selected->Id != m_Document.GetRootId();
    bool canMoveUp = false;
    bool canMoveDown = false;
    if (canModifySelected)
    {
        if (const UiBuilderNode* parent = m_Document.FindNode(selected->ParentId))
        {
            const auto it = std::find(parent->ChildIds.begin(), parent->ChildIds.end(), selected->Id);
            if (it != parent->ChildIds.end())
            {
                const size_t idx = static_cast<size_t>(std::distance(parent->ChildIds.begin(), it));
                canMoveUp = idx > 0;
                canMoveDown = idx + 1 < parent->ChildIds.size();
            }
        }
    }
    if (Button* deleteButton = m_DeleteButton.Get())
        deleteButton->SetEnabled(canModifySelected);
    if (Button* duplicateButton = m_DuplicateButton.Get())
        duplicateButton->SetEnabled(canModifySelected);
    if (Button* moveUpButton = m_MoveUpButton.Get())
        moveUpButton->SetEnabled(canMoveUp);
    if (Button* moveDownButton = m_MoveDownButton.Get())
        moveDownButton->SetEnabled(canMoveDown);
    if (Button* toRootButton = m_ToRootButton.Get())
        toRootButton->SetEnabled(canModifySelected && selected->ParentId != m_Document.GetRootId());
}

void UiBuilderPanel::ToggleExportDrawer()
{
    m_ExportVisible = !m_ExportVisible;
    SetElementHidden(m_ExportSection.Get(), !m_ExportVisible);
    if (m_ExportVisible)
    {
        if (TextArea* exportOutput = m_ExportOutput.Get())
            exportOutput->SetValueWithoutNotify(BuildExportBundle(m_Document));
        SetStatusText("Showing XML and CSS for " + FormatCount(m_Document.GetNodeCount(), "node", "nodes") + ".");
    }
    else
    {
        SetStatusText("Hid XML / CSS preview.");
    }
}

void UiBuilderPanel::NewDocument()
{
    m_Document.Reset();
    m_CurrentFilePath.clear();
    m_SelectedNodeId = m_Document.GetRootId();
    SetStatusText("Created new UI layout.");
    RebuildAll();
}

void UiBuilderPanel::OpenDocument()
{
    const std::filesystem::path initialDir =
        m_CurrentFilePath.empty() ? std::filesystem::path{} : m_CurrentFilePath.parent_path();
    const std::filesystem::path path = Platform::SelectFile(initialDir, "Lucia UI Layout", "*.uxml;*.xml");
    if (path.empty())
        return;

    std::string xmlText;
    if (!ReadTextFile(path, xmlText))
    {
        SetStatusText("Failed to read " + path.filename().string() + ".");
        return;
    }

    std::string cssText;
    std::filesystem::path cssPath = path;
    cssPath.replace_extension(".css");
    if (std::filesystem::exists(cssPath))
        (void)ReadTextFile(cssPath, cssText);

    std::string error;
    if (!m_Document.ImportXmlAndCss(xmlText, cssText, error))
    {
        SetStatusText("Open failed: " + error);
        return;
    }
    m_CurrentFilePath = path;
    m_SelectedNodeId = m_Document.GetRootId();
    SetStatusText("Opened " + path.filename().string() + ".");
    RebuildAll();
}

void UiBuilderPanel::SaveDocument()
{
    std::filesystem::path path = m_CurrentFilePath;
    if (path.empty())
    {
        path = Platform::SaveFile({}, "Lucia UI Layout", "*.uxml");
        if (path.empty())
            return;
        if (!path.has_extension())
            path.replace_extension(".uxml");
    }

    std::filesystem::path cssPath = path;
    cssPath.replace_extension(".css");
    if (!WriteTextFile(path, m_Document.ExportXml()) || !WriteTextFile(cssPath, m_Document.ExportCss()))
    {
        SetStatusText("Failed to save " + path.filename().string() + ".");
        return;
    }
    m_CurrentFilePath = path;
    SetStatusText("Saved " + path.filename().string() + " and " + cssPath.filename().string() + ".");
}

void UiBuilderPanel::OpenColorPicker(bool isBackground, float cursorX, float cursorY)
{
    const uint64_t nodeId = m_SelectedNodeId;
    const UiBuilderNode* node = m_Document.FindNode(nodeId);
    if (!node)
        return;

    ColorPickerPopup* popup = m_ColorPickerPopup.Get();
    if (!popup)
    {
        auto created = std::make_unique<ColorPickerPopup>();
        popup = created.get();
        m_ColorPickerPopup = MakeWeakRef(popup);
        AddChild(std::move(created));
    }

    const bool hadColor = isBackground ? node->Style.HasBackgroundColor : node->Style.HasTextColor;
    const uint32_t initialArgb =
        isBackground ? node->Style.BackgroundColorArgb : node->Style.TextColorArgb;
    WeakRef<UIElement> swatchRef = isBackground ? m_BgColorSwatch : m_TextColorSwatch;

    popup->SetOnValueChanging([swatchRef](const ColorPickerValue& value) {
        UpdateColorSwatch(swatchRef.Get(), true, ColorPickerValueToArgb(value));
    });
    popup->SetOnApply([this, nodeId, isBackground](const ColorPickerValue& value) {
        const UiBuilderNode* current = m_Document.FindNode(nodeId);
        if (!current)
            return;
        UiBuilderStyle updated = current->Style;
        const uint32_t argb = ColorPickerValueToArgb(value);
        if (isBackground)
        {
            updated.HasBackgroundColor = true;
            updated.BackgroundColorArgb = argb;
        }
        else
        {
            updated.HasTextColor = true;
            updated.TextColorArgb = argb;
        }
        if (m_Document.SetStyle(nodeId, updated))
            RebuildAll();
    });
    popup->SetOnCancel([swatchRef, hadColor, initialArgb]() {
        UpdateColorSwatch(swatchRef.Get(), hadColor, initialArgb);
    });
    popup->ShowAt(ColorPickerValueFromArgb(initialArgb), cursorX, cursorY);
}

void UiBuilderPanel::DuplicateSelectedNode()
{
    const uint64_t clonedId = m_Document.DuplicateNode(m_SelectedNodeId);
    if (clonedId == 0)
        return;
    m_SelectedNodeId = clonedId;
    SetStatusText("Duplicated widget.");
    RebuildAll();
}

void UiBuilderPanel::MoveSelectedDown()
{
    const UiBuilderNode* selected = m_Document.FindNode(m_SelectedNodeId);
    if (!selected || selected->Id == m_Document.GetRootId())
        return;
    const UiBuilderNode* parent = m_Document.FindNode(selected->ParentId);
    if (!parent)
        return;
    const auto foundIt = std::find(parent->ChildIds.begin(), parent->ChildIds.end(), selected->Id);
    if (foundIt == parent->ChildIds.end())
        return;
    const size_t currentIndex = static_cast<size_t>(std::distance(parent->ChildIds.begin(), foundIt));
    if (currentIndex + 1 >= parent->ChildIds.size())
        return;
    // ReparentNode decrements targetIndex when moving forward within the same parent.
    if (m_Document.ReparentNode(selected->Id, parent->Id, currentIndex + 2))
    {
        SetStatusText("Moved widget down.");
        RebuildAll();
    }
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
        if (event.Key == Input::kKeyCode_D && !shiftHeld)
        {
            DuplicateSelectedNode();
            event.Stop();
            return;
        }
        if (event.Key == Input::kKeyCode_S && !shiftHeld)
        {
            SaveDocument();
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
