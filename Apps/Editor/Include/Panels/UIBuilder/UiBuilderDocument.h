#pragma once

#include "Mathematics/Vector2.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor
{

/// Widget kinds supported by the Visual UI Builder.
/// Each kind exports to a canonical Lucia UI XML tag.
enum class UiWidgetKind : uint8_t
{
    Container,
    Panel,
    Label,
    Button,
    TextInput,
    Slider,
    Toggle,
    Image,
    ScrollView,
    ProgressBar,
};

enum class UiFlexDirection : uint8_t
{
    Row,
    Column,
};

enum class UiJustifyContent : uint8_t
{
    FlexStart,
    Center,
    FlexEnd,
    SpaceBetween,
    SpaceAround,
    SpaceEvenly,
};

enum class UiAlignItems : uint8_t
{
    Stretch,
    FlexStart,
    Center,
    FlexEnd,
};

/// Pixel or auto dimension authored on a UI Builder node.
struct UiLength
{
    bool IsAuto = true;
    float Value = 0.0f;

    static constexpr UiLength Auto() { return UiLength{true, 0.0f}; }
    static constexpr UiLength Px(float pixels) { return UiLength{false, pixels}; }

    bool operator==(const UiLength&) const = default;
};

/// Four-sided box spacing in logical pixels (top, right, bottom, left).
struct UiBoxEdges
{
    float Top = 0.0f;
    float Right = 0.0f;
    float Bottom = 0.0f;
    float Left = 0.0f;

    static constexpr UiBoxEdges Uniform(float pixels) { return UiBoxEdges{pixels, pixels, pixels, pixels}; }

    bool operator==(const UiBoxEdges&) const = default;
};

/// Layout and visual style properties authored per node and exported to CSS.
struct UiBuilderStyle
{
    UiFlexDirection FlexDirection = UiFlexDirection::Column;
    UiJustifyContent JustifyContent = UiJustifyContent::FlexStart;
    UiAlignItems AlignItems = UiAlignItems::Stretch;
    float Gap = 0.0f;
    UiBoxEdges Padding{};
    UiBoxEdges Margin{};
    UiLength Width{};
    UiLength Height{};
    bool HasTextColor = false;
    uint32_t TextColorArgb = 0xFFE5E5E5u;
    bool HasBackgroundColor = false;
    uint32_t BackgroundColorArgb = 0xFF272727u;
    bool HasFontSize = false;
    float FontSize = 14.0f;
    bool HasBorderRadius = false;
    float BorderRadius = 0.0f;

    bool operator==(const UiBuilderStyle&) const = default;
};

/// One node in a Visual UI Builder widget tree.
struct UiBuilderNode
{
    uint64_t Id = 0;
    uint64_t ParentId = 0;
    std::vector<uint64_t> ChildIds;
    UiWidgetKind Kind = UiWidgetKind::Container;
    std::string ElementId;
    std::string Classes;
    std::string Text;
    std::string Placeholder;
    float NumericValue = 0.0f;
    bool Checked = false;
    UiBuilderStyle Style{};

    bool operator==(const UiBuilderNode&) const = default;
};

/// Preview rectangle computed for a node within a canvas viewport.
struct UiBuilderLayoutRect
{
    uint64_t NodeId = 0;
    Mathematics::Vector2 Position{};
    Mathematics::Vector2 Size{};
};

/// Pure, undoable document model for authoring Lucia XML/CSS UI layouts.
/// Maintains stable monotonic node IDs, rejects reparent cycles, records one
/// deterministic undo step per logical edit, and round-trips XML + CSS cleanly.
/// Main thread only.
class UiBuilderDocument
{
public:
    static constexpr size_t kAppendIndex = std::numeric_limits<size_t>::max();
    static constexpr size_t kMaxHistoryDepth = 256;

    UiBuilderDocument();

    /// Resets the document to a single default root container and clears history.
    void Reset();
    /// Resets the document and populates a starter demo UI layout with clean undo history.
    void LoadDemoLayout();

    uint64_t GetRootId() const { return m_RootId; }
    size_t GetNodeCount() const { return m_Nodes.size(); }
    uint64_t GetVersion() const { return m_Version; }

    const UiBuilderNode* FindNode(uint64_t nodeId) const;
    const UiBuilderNode* FindNodeByElementId(std::string_view elementId) const;
    std::vector<uint64_t> GetChildIds(uint64_t parentId) const;
    /// Returns true when candidateAncestorId equals nodeId or is one of its ancestors.
    bool IsAncestorOrSelf(uint64_t candidateAncestorId, uint64_t nodeId) const;
    /// Returns true for widget kinds that can hold child widgets in the hierarchy.
    static bool CanAcceptChildren(UiWidgetKind kind);

    /// Adds a widget under parentId. Returns the new stable node ID, or 0 if parentId is invalid.
    uint64_t AddNode(uint64_t parentId, UiWidgetKind kind, std::string elementId = {}, std::string text = {});
    /// Removes nodeId and its entire subtree. Refuses removing the root or missing nodes.
    bool RemoveNode(uint64_t nodeId);
    /// Deep-clones nodeId and its subtree immediately after nodeId under the same parent.
    /// Returns the new root clone ID, or 0 if nodeId is the root or missing.
    uint64_t DuplicateNode(uint64_t nodeId);
    /// Moves nodeId under newParentId at insertIndex. Rejects cycles, root moves, and invalid targets.
    bool ReparentNode(uint64_t nodeId, uint64_t newParentId, size_t insertIndex = kAppendIndex);

    /// Renames a node's XML/CSS element ID. Rejects empty, malformed, or duplicate IDs.
    bool SetElementId(uint64_t nodeId, std::string newElementId);
    bool SetText(uint64_t nodeId, std::string text);
    bool SetPlaceholder(uint64_t nodeId, std::string placeholder);
    bool SetClasses(uint64_t nodeId, std::string classes);
    bool SetStyle(uint64_t nodeId, const UiBuilderStyle& style);
    bool SetNumericValue(uint64_t nodeId, float value);
    bool SetChecked(uint64_t nodeId, bool checked);

    bool CanUndo() const { return !m_UndoStack.empty(); }
    bool CanRedo() const { return !m_RedoStack.empty(); }
    size_t GetUndoCount() const { return m_UndoStack.size(); }
    size_t GetRedoCount() const { return m_RedoStack.size(); }
    std::string_view GetNextUndoLabel() const;
    std::string_view GetNextRedoLabel() const;
    bool Undo();
    bool Redo();
    void ClearHistory();

    /// Exports deterministic Lucia UI XML using canonical element tags.
    std::string ExportXml() const;
    /// Exports deterministic single-selector CSS rules keyed by each node's element ID.
    std::string ExportCss() const;
    /// Parses XML + CSS and replaces the document as one undo step. On failure, leaves
    /// the document and history untouched and writes a diagnostic message to outError.
    bool ImportXmlAndCss(std::string_view xmlText, std::string_view cssText, std::string& outError);

    /// Computes deterministic flex preview rectangles in canvas-local pixels.
    std::vector<UiBuilderLayoutRect> ComputePreviewLayout(Mathematics::Vector2 viewportSize) const;
    /// Returns the deepest node whose preview rect contains point, or 0 if none match.
    uint64_t HitTestPreview(Mathematics::Vector2 point, Mathematics::Vector2 viewportSize) const;

    static const char* WidgetKindDisplayName(UiWidgetKind kind);
    static const char* WidgetKindXmlTag(UiWidgetKind kind);
    static std::span<const UiWidgetKind> AllWidgetKinds();
    static bool IsValidElementId(std::string_view elementId);

private:
    struct Snapshot
    {
        std::vector<UiBuilderNode> Nodes;
        uint64_t RootId = 0;
    };

    struct HistoryEntry
    {
        std::string Label;
        Snapshot Before;
        Snapshot After;
    };

    UiBuilderNode* FindMutableNode(uint64_t nodeId);
    Snapshot CaptureSnapshot() const;
    void RestoreSnapshot(const Snapshot& snapshot);
    void RecordHistory(std::string label, Snapshot before);
    std::string MakeUniqueElementId(UiWidgetKind kind, std::string_view requested);
    void CollectSubtreeIds(uint64_t nodeId, std::vector<uint64_t>& outIds) const;
    void AppendXmlNode(std::string& outXml, const UiBuilderNode& node, size_t depth) const;
    void AppendCssNode(std::string& outCss, const UiBuilderNode& node) const;
    void LayoutSubtree(const UiBuilderNode& node, Mathematics::Vector2 origin, Mathematics::Vector2 size,
                       std::vector<UiBuilderLayoutRect>& outRects) const;

    std::vector<UiBuilderNode> m_Nodes;
    uint64_t m_RootId = 0;
    uint64_t m_NextNodeId = 1;
    uint64_t m_Version = 1;
    std::vector<HistoryEntry> m_UndoStack;
    std::vector<HistoryEntry> m_RedoStack;
};

} // namespace GameEngine::Editor
