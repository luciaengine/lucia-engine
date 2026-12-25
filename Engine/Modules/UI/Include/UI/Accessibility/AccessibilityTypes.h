#pragma once

#include "Mathematics/Rect.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine::UI
{

// Clean-room accessibility tree types inspired by the AccessKit tree-update and
// action-request architecture (MIT/Apache-2.0, https://github.com/AccessKit/accesskit).

/// Stable deterministic identifier for an accessibility node within a UI tree.
/// Derived by hashing the element's explicit ID or structural path; never a pointer.
using AccessibilityNodeId = std::uint64_t;

/// Sentinel value indicating no accessibility node.
inline constexpr AccessibilityNodeId kInvalidAccessibilityNodeId = 0;

/// Semantic role exposed to assistive technologies and platform accessibility bridges.
enum class AccessibilityRole : std::uint8_t
{
    Unknown = 0,
    Window,
    Pane,
    Group,
    Button,
    CheckBox,
    RadioButton,
    TextInput,
    Label,
    Heading,
    Slider,
    List,
    ListItem,
    Tree,
    TreeItem,
    TabList,
    Tab,
    Menu,
    MenuItem,
    ScrollView,
    ProgressBar,
    Image,
    Toolbar,
    ComboBox
};

/// Action that an assistive technology or accessibility bridge may request on a node.
enum class AccessibilityAction : std::uint8_t
{
    Focus = 0,
    Click,
    Toggle,
    SetValue,
    Increment,
    Decrement,
    ScrollIntoView,
    Expand,
    Collapse
};

/// Dynamic state flags projected for an accessibility node.
struct AccessibilityState
{
    bool Focused = false;
    bool Disabled = false;
    bool Hidden = false;
    bool Checked = false;
    bool Selected = false;
    bool Expanded = false;
    bool ReadOnly = false;
    bool Hovered = false;

    bool operator==(const AccessibilityState&) const = default;
};

/// Flattened snapshot of a single UI element projected into the accessibility tree.
struct AccessibilityNode
{
    AccessibilityNodeId Id = kInvalidAccessibilityNodeId;
    AccessibilityNodeId ParentId = kInvalidAccessibilityNodeId;
    AccessibilityRole Role = AccessibilityRole::Unknown;
    std::string Name;
    std::string Value;
    std::string Description;
    Mathematics::Rect Bounds{};
    AccessibilityState State{};
    std::vector<AccessibilityAction> SupportedActions;
    std::optional<double> NumericValue;
    std::optional<double> MinValue;
    std::optional<double> MaxValue;
    std::vector<AccessibilityNodeId> Children;

    bool operator==(const AccessibilityNode&) const = default;
};

/// Incremental delta produced by comparing two accessibility snapshots.
struct AccessibilityTreeUpdate
{
    std::vector<AccessibilityNode> AddedNodes;
    std::vector<AccessibilityNode> UpdatedNodes;
    std::vector<AccessibilityNodeId> RemovedNodeIds;
    AccessibilityNodeId FocusNodeId = kInvalidAccessibilityNodeId;
    AccessibilityNodeId RootNodeId = kInvalidAccessibilityNodeId;
    std::uint64_t Revision = 0;

    bool IsEmpty() const noexcept
    {
        return AddedNodes.empty() && UpdatedNodes.empty() && RemovedNodeIds.empty();
    }
};

/// Action request enqueued by an accessibility bridge for main-thread dispatch.
struct AccessibilityActionRequest
{
    AccessibilityNodeId TargetId = kInvalidAccessibilityNodeId;
    AccessibilityAction Action = AccessibilityAction::Focus;
    std::string TextValue;
    double NumericValue = 0.0;
};

/// Full point-in-time accessibility tree snapshot indexed by node ID.
struct AccessibilitySnapshot
{
    AccessibilityNodeId RootId = kInvalidAccessibilityNodeId;
    AccessibilityNodeId FocusId = kInvalidAccessibilityNodeId;
    std::uint64_t Revision = 0;
    FlatMap<AccessibilityNodeId, AccessibilityNode> Nodes;
};

/// True when `node` advertises `action` in its `SupportedActions` list.
bool SupportsAction(const AccessibilityNode& node, AccessibilityAction action) noexcept;

/// Human-readable name for an accessibility role.
const char* AccessibilityRoleToString(AccessibilityRole role) noexcept;

/// Human-readable name for an accessibility action.
const char* AccessibilityActionToString(AccessibilityAction action) noexcept;

/// Formats a deterministic, indented diagnostic summary of `snapshot`.
std::string FormatAccessibilitySummary(const AccessibilitySnapshot& snapshot);

} // namespace GameEngine::UI
