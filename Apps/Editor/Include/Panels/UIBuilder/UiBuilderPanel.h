#pragma once

#include "Panels/UIBuilder/UiBuilderDocument.h"
#include "UI/AssetBoundDockPanel.h"

#include <cstdint>
#include <functional>
#include <string>

namespace GameEngine
{
class Button;
class Label;
class ScrollView;
class TextArea;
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

    void OnPostLayout() override;

private:
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void BindElements();
    void RebuildAll();
    void RebuildPalette();
    void RebuildHierarchy();
    void RebuildCanvasPreview();
    void RebuildProperties();
    void AddFloatPropertyRow(UIElement* content, uint64_t nodeId, const char* labelText, const char* tooltip,
                             float initialValue, float minimum,
                             std::function<void(UiBuilderStyle&, float)> applyValue);
    void RefreshToolbarAndStatus();
    void ExportToPreviewBox();
    void AddWidgetFromPalette(UiWidgetKind kind);
    void DeleteSelectedNode();
    void MoveSelectedUp();
    void ReparentSelectedToRoot();
    void UndoLastEdit();
    void RedoLastEdit();
    void OnPanelKey(UIEvent& event);
    void SetStatusText(const std::string& message);

    UiBuilderDocument m_Document;
    uint64_t m_SelectedNodeId = 0;
    Mathematics::Vector2 m_LastCanvasSize{640.0f, 360.0f};
    bool m_SyncingProperties = false;

    WeakRef<Button> m_UndoButton;
    WeakRef<Button> m_RedoButton;
    WeakRef<Button> m_ExportButton;
    WeakRef<Button> m_DeleteButton;
    WeakRef<Button> m_MoveUpButton;
    WeakRef<Button> m_ToRootButton;
    WeakRef<Label> m_StatusLabel;
    WeakRef<UIElement> m_PaletteList;
    WeakRef<ScrollView> m_HierarchyScroll;
    WeakRef<UIElement> m_HierarchyContent;
    WeakRef<UIElement> m_CanvasHost;
    WeakRef<ScrollView> m_PropertiesScroll;
    WeakRef<UIElement> m_PropertiesContent;
    WeakRef<TextArea> m_ExportOutput;
};

} // namespace GameEngine::Editor
