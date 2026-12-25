#include "UI/Accessibility/AccessibilityTypes.h"

#include "Types/FormatNumber.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <unordered_set>

namespace GameEngine::UI
{
namespace
{

constexpr std::size_t kMaxSummaryDepth = 256;

void AppendStateTags(std::string& out, const AccessibilityState& state)
{
    const auto appendFlag = [&out](bool active, const char* label, bool& hasAny)
    {
        if (!active)
            return;
        if (hasAny)
            out += ", ";
        else
            out += " [";
        out += label;
        hasAny = true;
    };

    bool hasAny = false;
    appendFlag(state.Focused, "focused", hasAny);
    appendFlag(state.Disabled, "disabled", hasAny);
    appendFlag(state.Hidden, "hidden", hasAny);
    appendFlag(state.Checked, "checked", hasAny);
    appendFlag(state.Selected, "selected", hasAny);
    appendFlag(state.Expanded, "expanded", hasAny);
    appendFlag(state.ReadOnly, "readonly", hasAny);
    appendFlag(state.Hovered, "hovered", hasAny);
    if (hasAny)
        out.push_back(']');
}

void FormatNodeRecursive(const AccessibilitySnapshot& snapshot,
                         AccessibilityNodeId nodeId,
                         std::size_t depth,
                         std::unordered_set<AccessibilityNodeId>& visited,
                         std::string& out)
{
    if (depth > kMaxSummaryDepth || !visited.insert(nodeId).second)
        return;

    const AccessibilityNode* node = snapshot.Nodes.Find(nodeId);
    if (!node)
        return;

    out.append(depth * 2, ' ');
    out += AccessibilityRoleToString(node->Role);
    out += " #";
    out += std::to_string(node->Id);

    if (!node->Name.empty())
    {
        out += " \"";
        out += node->Name;
        out.push_back('"');
    }

    if (!node->Value.empty())
    {
        out += " value=\"";
        out += node->Value;
        out.push_back('"');
    }

    out += " bounds=(";
    out += FormatFixed(node->Bounds.X, 2);
    out += ", ";
    out += FormatFixed(node->Bounds.Y, 2);
    out += ", ";
    out += FormatFixed(node->Bounds.Width, 2);
    out += ", ";
    out += FormatFixed(node->Bounds.Height, 2);
    out.push_back(')');

    AppendStateTags(out, node->State);
    out.push_back('\n');

    for (const AccessibilityNodeId childId : node->Children)
        FormatNodeRecursive(snapshot, childId, depth + 1, visited, out);
}

} // namespace

bool SupportsAction(const AccessibilityNode& node, AccessibilityAction action) noexcept
{
    return std::find(node.SupportedActions.begin(), node.SupportedActions.end(), action) !=
           node.SupportedActions.end();
}

const char* AccessibilityRoleToString(AccessibilityRole role) noexcept
{
    switch (role)
    {
    case AccessibilityRole::Unknown: return "Unknown";
    case AccessibilityRole::Window: return "Window";
    case AccessibilityRole::Pane: return "Pane";
    case AccessibilityRole::Group: return "Group";
    case AccessibilityRole::Button: return "Button";
    case AccessibilityRole::CheckBox: return "CheckBox";
    case AccessibilityRole::RadioButton: return "RadioButton";
    case AccessibilityRole::TextInput: return "TextInput";
    case AccessibilityRole::Label: return "Label";
    case AccessibilityRole::Heading: return "Heading";
    case AccessibilityRole::Slider: return "Slider";
    case AccessibilityRole::List: return "List";
    case AccessibilityRole::ListItem: return "ListItem";
    case AccessibilityRole::Tree: return "Tree";
    case AccessibilityRole::TreeItem: return "TreeItem";
    case AccessibilityRole::TabList: return "TabList";
    case AccessibilityRole::Tab: return "Tab";
    case AccessibilityRole::Menu: return "Menu";
    case AccessibilityRole::MenuItem: return "MenuItem";
    case AccessibilityRole::ScrollView: return "ScrollView";
    case AccessibilityRole::ProgressBar: return "ProgressBar";
    case AccessibilityRole::Image: return "Image";
    case AccessibilityRole::Toolbar: return "Toolbar";
    case AccessibilityRole::ComboBox: return "ComboBox";
    }
    return "Unknown";
}

const char* AccessibilityActionToString(AccessibilityAction action) noexcept
{
    switch (action)
    {
    case AccessibilityAction::Focus: return "Focus";
    case AccessibilityAction::Click: return "Click";
    case AccessibilityAction::Toggle: return "Toggle";
    case AccessibilityAction::SetValue: return "SetValue";
    case AccessibilityAction::Increment: return "Increment";
    case AccessibilityAction::Decrement: return "Decrement";
    case AccessibilityAction::ScrollIntoView: return "ScrollIntoView";
    case AccessibilityAction::Expand: return "Expand";
    case AccessibilityAction::Collapse: return "Collapse";
    }
    return "Unknown";
}

std::string FormatAccessibilitySummary(const AccessibilitySnapshot& snapshot)
{
    std::string out;
    out += "AccessibilitySnapshot rev=";
    out += std::to_string(snapshot.Revision);
    out += " nodes=";
    out += std::to_string(snapshot.Nodes.Size());
    out += " root=";
    out += std::to_string(snapshot.RootId);
    out += " focus=";
    out += std::to_string(snapshot.FocusId);
    out.push_back('\n');

    if (snapshot.RootId == kInvalidAccessibilityNodeId || snapshot.Nodes.Empty())
        return out;

    std::unordered_set<AccessibilityNodeId> visited;
    visited.reserve(snapshot.Nodes.Size());
    FormatNodeRecursive(snapshot, snapshot.RootId, 0, visited, out);
    return out;
}

} // namespace GameEngine::UI
