#pragma once

#include "Panels/UIBuilder/UiBuilderDocument.h"
#include "Types/FlatMap.h"
#include "UI/AssetBoundDockPanel.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace GameEngine
{
class Button;
class ColorPickerPopup;
class Dropdown;
class FloatField;
class Label;
class ScrollView;
class TextArea;
class TextField;
class Toggle;
struct UIEvent;
} // namespace GameEngine

namespace GameEngine::Editor
{

inline constexpr const char* kUiBuilderPanelId = "UiBuilder";

/// Standalone Visual UI Builder panel for authoring Lucia XML/CSS UI layouts.
/// Provides a widget palette, hierarchy tree, interactive canvas layout preview,
/// property editor, undo/redo history, and deterministic XML/CSS export.
/// Intentionally decoupled from inspector linking and cross-panel bindings.
class UiBuilderPanel final : public AssetBoundDockPanel
{
public:
    /// Registers the panel descriptor with EditorPanelRegistry.
    static void Register();

    UiBuilderPanel();
    ~UiBuilderPanel() override = default;

    std::string_view DeclaredTabIconClass() const override { return "dock-ui-demo-icon"; }

    UiBuilderDocument& GetDocument() { return m_Document; }
    const UiBuilderDocument& GetDocument() const { return m_Document; }
    uint64_t GetSelectedNodeId() const { return m_SelectedNodeId; }
    void SelectNode(uint64_t nodeId);
    uint64_t GetHoveredNodeId() const { return m_HoveredNodeId; }
    void SetHoveredNode(uint64_t nodeId);

    void OnPostLayout() override;

private:
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void BindElements();
    void BindPaletteButton(const char* id, UiWidgetKind kind);
    void BindFloatPropertyField(WeakRef<FloatField>& outField, const char* id,
                                std::function<void(UiBuilderStyle&, float)> applyValue);
    void BindColorPropertyField(WeakRef<TextField>& outField, const char* id, bool isBackground,
                                const char* invalidMessage);
    void RebuildAll();
    void RebuildHierarchy();
    void RebuildCanvasPreview();
    void RebuildProperties();
    void RefreshToolbarAndStatus();
    void ToggleExportDrawer();
    void NewDocument();
    void OpenDocument();
    void SaveDocument();
    void OpenColorPicker(bool isBackground, float cursorX, float cursorY);
    void AddWidgetFromPalette(UiWidgetKind kind);
    void DeleteSelectedNode();
    void DuplicateSelectedNode();
    void MoveSelectedUp();
    void MoveSelectedDown();
    void ReparentSelectedToRoot();
    void UndoLastEdit();
    void RedoLastEdit();
    void OnPanelKey(UIEvent& event);
    void ClearHoveredNode(uint64_t nodeId);
    void ApplyHoverClasses(uint64_t nodeId, bool hovered);
    void SetStatusText(const std::string& message);

    UiBuilderDocument m_Document;
    std::filesystem::path m_CurrentFilePath;
    uint64_t m_SelectedNodeId = 0;
    uint64_t m_HoveredNodeId = 0;
    Mathematics::Vector2 m_LastCanvasSize{640.0f, 360.0f};
    bool m_SyncingProperties = false;
    bool m_ExportVisible = false;
    FlatMap<uint64_t, WeakRef<UIElement>> m_HierarchyRowElements;
    FlatMap<uint64_t, WeakRef<UIElement>> m_PreviewNodeElements;

    WeakRef<Button> m_NewButton;
    WeakRef<Button> m_OpenButton;
    WeakRef<Button> m_SaveButton;
    WeakRef<Button> m_UndoButton;
    WeakRef<Button> m_RedoButton;
    WeakRef<Button> m_ExportButton;
    WeakRef<Button> m_DeleteButton;
    WeakRef<Button> m_DuplicateButton;
    WeakRef<Button> m_MoveUpButton;
    WeakRef<Button> m_MoveDownButton;
    WeakRef<Button> m_ToRootButton;
    WeakRef<Label> m_StatusLabel;
    WeakRef<ScrollView> m_HierarchyScroll;
    WeakRef<UIElement> m_HierarchyContent;
    WeakRef<ScrollView> m_CanvasScroll;
    WeakRef<UIElement> m_CanvasHost;
    WeakRef<ScrollView> m_PropertiesScroll;
    WeakRef<UIElement> m_PropertiesContent;
    WeakRef<UIElement> m_ExportSection;
    WeakRef<ScrollView> m_ExportScroll;
    WeakRef<TextArea> m_ExportOutput;
    WeakRef<TextArea> m_ContextMenuExportOutput;
    WeakRef<ColorPickerPopup> m_ColorPickerPopup;

    WeakRef<TextField> m_IdField;
    WeakRef<TextField> m_TextField;
    WeakRef<UIElement> m_RowPlaceholder;
    WeakRef<TextField> m_PlaceholderField;
    WeakRef<TextField> m_ClassesField;
    WeakRef<Dropdown> m_DirectionDropdown;
    WeakRef<Dropdown> m_JustifyDropdown;
    WeakRef<Dropdown> m_AlignDropdown;
    WeakRef<FloatField> m_GapField;
    WeakRef<FloatField> m_PaddingField;
    WeakRef<FloatField> m_MarginField;
    WeakRef<FloatField> m_WidthField;
    WeakRef<FloatField> m_HeightField;
    WeakRef<FloatField> m_FontSizeField;
    WeakRef<FloatField> m_RadiusField;
    WeakRef<UIElement> m_TextColorSwatch;
    WeakRef<TextField> m_TextColorField;
    WeakRef<UIElement> m_BgColorSwatch;
    WeakRef<TextField> m_BgColorField;
    WeakRef<UIElement> m_RowChecked;
    WeakRef<Toggle> m_CheckedToggle;
    WeakRef<UIElement> m_RowValue;
    WeakRef<FloatField> m_ValueField;
};

} // namespace GameEngine::Editor
