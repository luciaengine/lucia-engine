#include "UI/Accessibility/AccessibilityTreeBuilder.h"

#include "Types/Fnv1a.h"
#include "Types/FormatNumber.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Accordion.h"
#include "UI/Controls/AccordionItem.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/DockTab.h"
#include "UI/Controls/DockTabBar.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatingPanel.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ListView.h"
#include "UI/Controls/Mount.h"
#include "UI/Controls/ProgressBar.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/SearchFieldWithFilter.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextArea.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/Controls/TreeView.h"
#include "UI/Internal/AttributeAccess.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace GameEngine::UI
{
namespace
{

constexpr std::uint64_t kFallbackNonZeroId = 1;
constexpr float kDefaultSliderStepFraction = 0.05f;
constexpr char kPasswordBulletUtf8[] = "\xE2\x80\xA2"; // U+2022

std::string MaskUtf8Text(std::string_view text)
{
    std::string masked;
    masked.reserve(text.size() * 3);
    for (const char ch : text)
    {
        if ((static_cast<unsigned char>(ch) & 0xC0u) != 0x80u)
            masked.append(kPasswordBulletUtf8, 3);
    }
    return masked;
}

std::string GetElementTagLower(const UIElement& element)
{
    return ToLowerAscii(UIAttributeAccess::GetDebugTypeName(element));
}

const std::string* FindAttr(const UIElement& element, std::string_view name)
{
    return UIAttributeAccess::FindAuthoredAttribute(element, name);
}

bool HasNonEmptyAttr(const UIElement& element, std::string_view name, std::string& out)
{
    const std::string* value = FindAttr(element, name);
    if (!value || value->empty())
        return false;
    out = *value;
    return true;
}

bool IsTruthyAttr(const UIElement& element, std::string_view name)
{
    const std::string* value = FindAttr(element, name);
    if (!value)
        return false;
    const std::string lower = ToLowerAscii(*value);
    return lower.empty() || lower == "true" || lower == "1" || lower == "yes" || lower == "on";
}

bool HasAnyHeadingClass(const UIElement& element)
{
    return element.HasClass("heading") || element.HasClass("title") ||
           element.HasClass("panel-title") || element.HasClass("section-title") ||
           element.HasClass("inspector-section-title") ||
           element.HasClass("h1") || element.HasClass("h2") || element.HasClass("h3") ||
           element.HasClass("h4") || element.HasClass("h5") || element.HasClass("h6");
}

bool HasAnyRadioClass(const UIElement& element)
{
    return element.HasClass("radio") || element.HasClass("radio-button");
}

bool IsHeadingTag(std::string_view tagLower)
{
    return tagLower == "heading" || tagLower == "h1" || tagLower == "h2" ||
           tagLower == "h3" || tagLower == "h4" || tagLower == "h5" || tagLower == "h6";
}

std::optional<AccessibilityRole> ParseRoleName(std::string_view raw)
{
    const std::string lower = ToLowerAscii(raw);
    if (lower == "window" || lower == "dialog")
        return AccessibilityRole::Window;
    if (lower == "pane" || lower == "panel" || lower == "region")
        return AccessibilityRole::Pane;
    if (lower == "group" || lower == "section")
        return AccessibilityRole::Group;
    if (lower == "button")
        return AccessibilityRole::Button;
    if (lower == "checkbox" || lower == "switch")
        return AccessibilityRole::CheckBox;
    if (lower == "radio" || lower == "radiobutton")
        return AccessibilityRole::RadioButton;
    if (lower == "textbox" || lower == "textinput" || lower == "searchbox")
        return AccessibilityRole::TextInput;
    if (lower == "label" || lower == "text")
        return AccessibilityRole::Label;
    if (lower == "heading")
        return AccessibilityRole::Heading;
    if (lower == "slider")
        return AccessibilityRole::Slider;
    if (lower == "list" || lower == "listbox")
        return AccessibilityRole::List;
    if (lower == "listitem" || lower == "option")
        return AccessibilityRole::ListItem;
    if (lower == "tree")
        return AccessibilityRole::Tree;
    if (lower == "treeitem")
        return AccessibilityRole::TreeItem;
    if (lower == "tablist")
        return AccessibilityRole::TabList;
    if (lower == "tab")
        return AccessibilityRole::Tab;
    if (lower == "menu")
        return AccessibilityRole::Menu;
    if (lower == "menuitem")
        return AccessibilityRole::MenuItem;
    if (lower == "scrollview" || lower == "scrollbar")
        return AccessibilityRole::ScrollView;
    if (lower == "progressbar")
        return AccessibilityRole::ProgressBar;
    if (lower == "image" || lower == "img")
        return AccessibilityRole::Image;
    if (lower == "toolbar")
        return AccessibilityRole::Toolbar;
    if (lower == "combobox" || lower == "dropdown")
        return AccessibilityRole::ComboBox;
    return std::nullopt;
}

AccessibilityRole InferRole(const UIElement& element, std::string_view tagLower, bool isRoot)
{
    if (const std::string* roleAttr = FindAttr(element, "role"))
    {
        if (const auto parsed = ParseRoleName(*roleAttr))
            return *parsed;
    }

    if (dynamic_cast<const Button*>(&element))
        return AccessibilityRole::Button;
    if (dynamic_cast<const Checkbox*>(&element))
        return AccessibilityRole::CheckBox;
    if (dynamic_cast<const ToggleBase*>(&element))
        return HasAnyRadioClass(element) ? AccessibilityRole::RadioButton : AccessibilityRole::CheckBox;
    if (dynamic_cast<const Slider*>(&element))
        return AccessibilityRole::Slider;
    if (dynamic_cast<const ProgressBar*>(&element))
        return AccessibilityRole::ProgressBar;
    if (dynamic_cast<const TextInput*>(&element) ||
        dynamic_cast<const TextField*>(&element) ||
        dynamic_cast<const TextArea*>(&element) ||
        dynamic_cast<const SearchFieldWithFilter*>(&element))
        return AccessibilityRole::TextInput;
    if (dynamic_cast<const Dropdown*>(&element))
        return AccessibilityRole::ComboBox;
    if (dynamic_cast<const ScrollView*>(&element))
        return AccessibilityRole::ScrollView;
    if (dynamic_cast<const ListView*>(&element))
        return AccessibilityRole::List;
    if (dynamic_cast<const TreeView*>(&element))
        return AccessibilityRole::Tree;
    if (dynamic_cast<const DockTabBar*>(&element))
        return AccessibilityRole::TabList;
    if (dynamic_cast<const DockTab*>(&element))
        return AccessibilityRole::Tab;
    if (dynamic_cast<const Foldout*>(&element) ||
        dynamic_cast<const Accordion*>(&element) ||
        dynamic_cast<const AccordionItem*>(&element))
        return AccessibilityRole::Group;
    if (dynamic_cast<const FloatingPanel*>(&element))
        return AccessibilityRole::Window;
    if (dynamic_cast<const Label*>(&element))
        return HasAnyHeadingClass(element) ? AccessibilityRole::Heading : AccessibilityRole::Label;

    // Class-based inference for styled generic containers.
    if (element.HasClass("window") || element.HasClass("floating-panel") ||
        element.HasClass("dialog") || element.HasClass("modal"))
        return AccessibilityRole::Window;
    if (element.HasClass("toolbar"))
        return AccessibilityRole::Toolbar;
    if (element.HasClass("tablist") || element.HasClass("tab-bar") || element.HasClass("dock-tab-bar"))
        return AccessibilityRole::TabList;
    if (element.HasClass("tab") || element.HasClass("dock-tab"))
        return AccessibilityRole::Tab;
    if (element.HasClass("menu") || element.HasClass("context-menu") || element.HasClass("dropdown-menu"))
        return AccessibilityRole::Menu;
    if (element.HasClass("menuitem") || element.HasClass("menu-item") || element.HasClass("dropdown-item"))
        return AccessibilityRole::MenuItem;
    if (element.HasClass("combobox") || element.HasClass("dropdown"))
        return AccessibilityRole::ComboBox;
    if (HasAnyRadioClass(element))
        return AccessibilityRole::RadioButton;
    if (element.HasClass("checkbox") || element.HasClass("toggle"))
        return AccessibilityRole::CheckBox;
    if (element.HasClass("button") || element.HasClass("btn"))
        return AccessibilityRole::Button;
    if (element.HasClass("slider"))
        return AccessibilityRole::Slider;
    if (element.HasClass("progress-bar") || element.HasClass("progressbar"))
        return AccessibilityRole::ProgressBar;
    if (element.HasClass("scroll-view") || element.HasClass("scrollview"))
        return AccessibilityRole::ScrollView;
    if (element.HasClass("list") || element.HasClass("list-view") || element.HasClass("listview"))
        return AccessibilityRole::List;
    if (element.HasClass("list-item") || element.HasClass("listitem") || element.HasClass("list-row"))
        return AccessibilityRole::ListItem;
    if (element.HasClass("tree") || element.HasClass("tree-view") || element.HasClass("treeview"))
        return AccessibilityRole::Tree;
    if (element.HasClass("tree-item") || element.HasClass("treeitem") || element.HasClass("tree-row"))
        return AccessibilityRole::TreeItem;
    if (HasAnyHeadingClass(element) || IsHeadingTag(tagLower))
        return AccessibilityRole::Heading;
    if (element.HasClass("image") || element.HasClass("img") || element.HasClass("icon") ||
        element.HasClass("thumbnail") || tagLower == "img" || tagLower == "image")
        return AccessibilityRole::Image;
    if (element.HasClass("group") || element.HasClass("section") ||
        element.HasClass("fieldset") || element.HasClass("inspector-section"))
        return AccessibilityRole::Group;
    if (element.HasClass("pane") || element.HasClass("panel") || element.HasClass("dock-panel"))
        return AccessibilityRole::Pane;

    if (const auto fromTag = ParseRoleName(tagLower))
        return *fromTag;

    if (isRoot)
        return AccessibilityRole::Window;
    if (!element.GetChildren().empty())
        return AccessibilityRole::Group;
    return AccessibilityRole::Unknown;
}

std::string FindPlaceholderChildText(const UIElement& element)
{
    for (const auto& child : element.GetChildren())
    {
        if (!child || !child->HasClass("field-placeholder"))
            continue;
        if (const auto* label = dynamic_cast<const Label*>(child.get()))
        {
            if (!label->GetText().empty())
                return label->GetText();
        }
    }
    return {};
}

std::string FindFirstLabelChildText(const UIElement& element)
{
    for (const auto& child : element.GetChildren())
    {
        if (!child)
            continue;
        if (const auto* label = dynamic_cast<const Label*>(child.get()))
        {
            if (!label->GetText().empty())
                return label->GetText();
        }
    }
    return {};
}

std::string InferName(const UIElement& element)
{
    std::string result;
    if (HasNonEmptyAttr(element, "aria-label", result))
        return result;

    if (const auto* button = dynamic_cast<const Button*>(&element))
    {
        if (!button->GetText().empty())
            return button->GetText();
    }
    else if (const auto* checkbox = dynamic_cast<const Checkbox*>(&element))
    {
        if (!checkbox->GetText().empty())
            return checkbox->GetText();
    }
    else if (const auto* label = dynamic_cast<const Label*>(&element))
    {
        if (!label->GetText().empty())
            return label->GetText();
    }
    else if (const auto* foldout = dynamic_cast<const Foldout*>(&element))
    {
        if (!foldout->GetTitle().empty())
            return foldout->GetTitle();
    }
    else if (const auto* item = dynamic_cast<const AccordionItem*>(&element))
    {
        if (!item->GetTitle().empty())
            return item->GetTitle();
    }
    else if (const auto* tab = dynamic_cast<const DockTab*>(&element))
    {
        std::string tabText = FindFirstLabelChildText(*tab);
        if (!tabText.empty())
            return tabText;
    }
    else if (dynamic_cast<const TextField*>(&element) ||
             dynamic_cast<const TextInput*>(&element) ||
             dynamic_cast<const TextArea*>(&element))
    {
        if (HasNonEmptyAttr(element, "placeholder", result))
            return result;
        std::string placeholder = FindPlaceholderChildText(element);
        if (!placeholder.empty())
            return placeholder;
    }
    else if (const auto* search = dynamic_cast<const SearchFieldWithFilter*>(&element))
    {
        if (HasNonEmptyAttr(element, "placeholder", result))
            return result;
        if (const TextField* field = search->GetField())
        {
            std::string placeholder = FindPlaceholderChildText(*field);
            if (!placeholder.empty())
                return placeholder;
        }
    }
    else if (!dynamic_cast<const Dropdown*>(&element))
    {
        if (!element.GetTextContent().empty())
            return element.GetTextContent();
    }

    if (HasNonEmptyAttr(element, "placeholder", result))
        return result;
    if (HasNonEmptyAttr(element, "title", result))
        return result;
    if (HasNonEmptyAttr(element, "alt", result))
        return result;
    if (HasNonEmptyAttr(element, "label", result))
        return result;

    if (!element.GetId().empty())
        return element.GetId();

    return {};
}

std::string InferDescription(const UIElement& element)
{
    std::string result;
    if (HasNonEmptyAttr(element, "aria-description", result))
        return result;
    return element.GetTooltip();
}

void PopulateValueInfo(const UIElement& element, AccessibilityNode& node)
{
    if (const auto* textInput = dynamic_cast<const TextInput*>(&element))
    {
        // Use GetTextContent() so masked inputs expose bullets instead of plaintext.
        node.Value = textInput->GetTextContent();
        return;
    }
    if (const auto* textField = dynamic_cast<const TextField*>(&element))
    {
        node.Value = textField->IsMasked() ? MaskUtf8Text(textField->GetValue()) : textField->GetValue();
        return;
    }
    if (const auto* textArea = dynamic_cast<const TextArea*>(&element))
    {
        node.Value = textArea->GetValue();
        return;
    }
    if (const auto* search = dynamic_cast<const SearchFieldWithFilter*>(&element))
    {
        node.Value = search->GetValue();
        return;
    }
    if (const auto* dropdown = dynamic_cast<const Dropdown*>(&element))
    {
        const std::string& selectedLabel = dropdown->GetSelectedLabel();
        node.Value = selectedLabel.empty() ? dropdown->GetSelectedValue() : selectedLabel;
        return;
    }
    if (const auto* slider = dynamic_cast<const Slider*>(&element))
    {
        const double value = static_cast<double>(slider->GetValue());
        node.NumericValue = value;
        node.MinValue = static_cast<double>(slider->GetMin());
        node.MaxValue = static_cast<double>(slider->GetMax());
        node.Value = FormatFixed(value, 4);
        return;
    }
    if (const auto* progress = dynamic_cast<const ProgressBar*>(&element))
    {
        node.MinValue = 0.0;
        node.MaxValue = static_cast<double>(progress->GetMax());
        if (progress->IsIndeterminate())
        {
            node.Value = "indeterminate";
        }
        else
        {
            const double value = static_cast<double>(progress->GetValue());
            node.NumericValue = value;
            node.Value = FormatFixed(value, 4);
        }
        return;
    }
    if (const auto* toggle = dynamic_cast<const ToggleBase*>(&element))
    {
        if (toggle->IsMixed())
            node.Value = "mixed";
        else
            node.Value = toggle->IsChecked() ? "true" : "false";
    }
}

AccessibilityState InferState(const UIElement& element,
                              AccessibilityNodeId nodeId,
                              AccessibilityNodeId requestedFocusId,
                              bool inheritedHidden)
{
    AccessibilityState state{};
    state.Focused = (requestedFocusId != kInvalidAccessibilityNodeId)
                        ? (nodeId == requestedFocusId)
                        : element.IsPseudoFocused();
    state.Disabled = !element.IsEnabledInHierarchy();

    const ResolvedStyle& style = element.GetResolvedStyle();
    const bool selfHidden = !style.Visual.Visible ||
                            style.Layout.DisplayMode == DisplayMode::None ||
                            style.Visual.Opacity <= 0.0f ||
                            element.HasClass("hidden");
    state.Hidden = inheritedHidden || selfHidden;

    if (const auto* toggle = dynamic_cast<const ToggleBase*>(&element))
        state.Checked = toggle->IsChecked();
    else
        state.Checked = element.IsPseudoChecked();

    state.Selected = element.HasClass("selected") ||
                     element.HasClass("active") ||
                     element.HasCustomState("selected");

    if (const auto* foldout = dynamic_cast<const Foldout*>(&element))
        state.Expanded = foldout->IsExpanded();
    else if (const auto* item = dynamic_cast<const AccordionItem*>(&element))
        state.Expanded = item->IsExpanded();
    else if (const auto* dropdown = dynamic_cast<const Dropdown*>(&element))
        state.Expanded = dropdown->IsMenuOpen();
    else
        state.Expanded = element.HasClass("expanded") || element.HasCustomState("expanded");

    if (const auto* textArea = dynamic_cast<const TextArea*>(&element))
        state.ReadOnly = textArea->IsReadOnly();
    else if (dynamic_cast<const ProgressBar*>(&element) || dynamic_cast<const Label*>(&element))
        state.ReadOnly = true;
    else
        state.ReadOnly = IsTruthyAttr(element, "readonly");

    const UIManager* owner = element.GetOwnerManager();
    state.Hovered = element.HasClass("hovered") ||
                    element.HasClass("hover") ||
                    (owner && owner->GetHoveredElement() == &element);

    return state;
}

void PopulateSupportedActions(const UIElement& element,
                              AccessibilityNode& node,
                              bool insideScrollView)
{
    if (node.State.Disabled)
        return;

    if (element.IsFocusable())
        node.SupportedActions.push_back(AccessibilityAction::Focus);

    if (node.Role == AccessibilityRole::Button ||
        node.Role == AccessibilityRole::MenuItem ||
        node.Role == AccessibilityRole::Tab)
    {
        node.SupportedActions.push_back(AccessibilityAction::Click);
    }
    else if (node.Role == AccessibilityRole::CheckBox ||
             node.Role == AccessibilityRole::RadioButton)
    {
        node.SupportedActions.push_back(AccessibilityAction::Toggle);
        node.SupportedActions.push_back(AccessibilityAction::Click);
    }
    else if (node.Role == AccessibilityRole::TextInput)
    {
        if (!node.State.ReadOnly)
            node.SupportedActions.push_back(AccessibilityAction::SetValue);
    }
    else if (node.Role == AccessibilityRole::Slider)
    {
        node.SupportedActions.push_back(AccessibilityAction::SetValue);
        node.SupportedActions.push_back(AccessibilityAction::Increment);
        node.SupportedActions.push_back(AccessibilityAction::Decrement);
    }
    else if (node.Role == AccessibilityRole::ComboBox)
    {
        node.SupportedActions.push_back(AccessibilityAction::SetValue);
        node.SupportedActions.push_back(AccessibilityAction::Expand);
        node.SupportedActions.push_back(AccessibilityAction::Collapse);
    }

    if (dynamic_cast<const Foldout*>(&element) || dynamic_cast<const AccordionItem*>(&element))
    {
        node.SupportedActions.push_back(AccessibilityAction::Expand);
        node.SupportedActions.push_back(AccessibilityAction::Collapse);
        node.SupportedActions.push_back(AccessibilityAction::Toggle);
    }

    if (insideScrollView)
        node.SupportedActions.push_back(AccessibilityAction::ScrollIntoView);
}

AccessibilityNodeId HashPathToNodeId(std::string_view pathKey) noexcept
{
    const std::uint64_t hash = Hashing::Fnv1a64(pathKey);
    return (hash == kInvalidAccessibilityNodeId) ? kFallbackNonZeroId : hash;
}

std::string ComputePathKey(const UIElement& element,
                           std::string_view parentPath,
                           std::size_t siblingIndex,
                           std::string_view tagLower)
{
    if (!element.GetId().empty())
    {
        std::string key = "id:";
        key += element.GetId();
        return key;
    }

    std::string key;
    if (parentPath.empty())
        key = "root/";
    else
    {
        key.assign(parentPath);
        key.push_back('/');
    }
    key += std::to_string(siblingIndex);
    key.push_back(':');
    key += tagLower;
    return key;
}

AccessibilityNodeId AllocateUniqueNodeId(std::string_view pathKey,
                                         std::unordered_set<AccessibilityNodeId>& usedIds)
{
    AccessibilityNodeId candidate = HashPathToNodeId(pathKey);
    if (usedIds.insert(candidate).second)
        return candidate;

    for (std::size_t suffix = 1;; ++suffix)
    {
        std::string disambiguated;
        disambiguated.reserve(pathKey.size() + 24);
        disambiguated.assign(pathKey);
        disambiguated.push_back('#');
        disambiguated += std::to_string(suffix);
        candidate = HashPathToNodeId(disambiguated);
        if (usedIds.insert(candidate).second)
            return candidate;
    }
}

std::size_t FindSiblingIndex(const UIElement& parent, const UIElement& child)
{
    const auto& children = parent.GetChildren();
    for (std::size_t i = 0; i < children.size(); ++i)
    {
        if (children[i].get() == &child)
            return i;
    }
    if (parent.Kind() == UIElementKind::Mount)
    {
        const auto* mount = static_cast<const Mount*>(&parent);
        if (mount->GetTarget() == &child)
            return children.size();
    }
    return 0;
}

const UIElement* GetConstMountTarget(const UIElement& element)
{
    if (element.Kind() != UIElementKind::Mount)
        return nullptr;
    return static_cast<const Mount*>(&element)->GetTarget();
}

AccessibilityNodeId BuildNodeWithOutId(const UIElement& element,
                                       AccessibilityNodeId parentId,
                                       std::string_view parentPath,
                                       std::size_t siblingIndex,
                                       bool inheritedHidden,
                                       bool insideScrollView,
                                       AccessibilityNodeId requestedFocusId,
                                       std::unordered_set<AccessibilityNodeId>& usedIds,
                                       AccessibilitySnapshot& snapshot)
{
    const std::string tagLower = GetElementTagLower(element);
    const std::string pathKey = ComputePathKey(element, parentPath, siblingIndex, tagLower);
    const AccessibilityNodeId nodeId = AllocateUniqueNodeId(pathKey, usedIds);
    const bool isRoot = (parentId == kInvalidAccessibilityNodeId);

    AccessibilityNode node{};
    node.Id = nodeId;
    node.ParentId = parentId;
    node.Role = InferRole(element, tagLower, isRoot);
    node.Name = InferName(element);
    node.Description = InferDescription(element);
    node.Bounds = element.GetWindowRect();
    PopulateValueInfo(element, node);
    node.State = InferState(element, nodeId, requestedFocusId, inheritedHidden);
    PopulateSupportedActions(element, node, insideScrollView);

    if (isRoot)
        snapshot.RootId = nodeId;
    if (node.State.Focused)
        snapshot.FocusId = nodeId;

    const bool childInheritedHidden = node.State.Hidden;
    const bool childInsideScrollView = insideScrollView || (dynamic_cast<const ScrollView*>(&element) != nullptr);

    const auto& children = element.GetChildren();
    const UIElement* mountTarget = GetConstMountTarget(element);
    std::vector<AccessibilityNodeId> childIds;
    childIds.reserve(children.size() + (mountTarget ? 1u : 0u));

    for (std::size_t i = 0; i < children.size(); ++i)
    {
        if (!children[i])
            continue;
        childIds.push_back(BuildNodeWithOutId(*children[i], nodeId, pathKey, i,
                                              childInheritedHidden, childInsideScrollView,
                                              requestedFocusId, usedIds, snapshot));
    }
    if (mountTarget)
    {
        childIds.push_back(BuildNodeWithOutId(*mountTarget, nodeId, pathKey, children.size(),
                                              childInheritedHidden, childInsideScrollView,
                                              requestedFocusId, usedIds, snapshot));
    }

    node.Children = std::move(childIds);
    snapshot.Nodes.InsertOrAssign(nodeId, std::move(node));
    return nodeId;
}

UIElement* FindElementByNodeId(UIElement& element,
                               AccessibilityNodeId targetId,
                               std::string_view parentPath,
                               std::size_t siblingIndex,
                               std::unordered_set<AccessibilityNodeId>& usedIds)
{
    const std::string tagLower = GetElementTagLower(element);
    const std::string pathKey = ComputePathKey(element, parentPath, siblingIndex, tagLower);
    const AccessibilityNodeId nodeId = AllocateUniqueNodeId(pathKey, usedIds);
    if (nodeId == targetId)
        return &element;

    auto& children = element.GetMutableChildren();
    for (std::size_t i = 0; i < children.size(); ++i)
    {
        if (!children[i])
            continue;
        if (UIElement* found = FindElementByNodeId(*children[i], targetId, pathKey, i, usedIds))
            return found;
    }

    if (UIElement* mountTarget = element.GetMountTarget())
    {
        if (UIElement* found = FindElementByNodeId(*mountTarget, targetId, pathKey, children.size(), usedIds))
            return found;
    }

    return nullptr;
}

bool ParseToggleTextValue(std::string_view text, bool& outValue)
{
    const std::string lower = ToLowerAscii(text);
    if (lower == "true" || lower == "1" || lower == "on" || lower == "yes")
    {
        outValue = true;
        return true;
    }
    if (lower == "false" || lower == "0" || lower == "off" || lower == "no")
    {
        outValue = false;
        return true;
    }
    return false;
}

ScrollView* FindEnclosingScrollView(UIElement* element)
{
    for (UIElement* cur = element ? element->GetParent() : nullptr; cur; cur = cur->GetParent())
    {
        if (auto* scrollView = dynamic_cast<ScrollView*>(cur))
            return scrollView;
    }
    return nullptr;
}

} // namespace

AccessibilityNodeId AccessibilityTreeBuilder::ComputeNodeId(const UIElement& element)
{
    if (!element.GetId().empty())
    {
        std::string key = "id:";
        key += element.GetId();
        return HashPathToNodeId(key);
    }

    struct PathStep
    {
        const UIElement* Element = nullptr;
        std::size_t SiblingIndex = 0;
    };

    std::vector<PathStep> steps;
    const UIElement* current = &element;
    while (current)
    {
        if (!current->GetId().empty())
            break;

        const UIElement* parent = current->GetParent();
        if (!parent)
            parent = current->GetDfsParent();
        const std::size_t index = parent ? FindSiblingIndex(*parent, *current) : 0;
        steps.push_back(PathStep{current, index});
        current = parent;
    }

    std::string pathKey;
    if (current && !current->GetId().empty())
    {
        pathKey = "id:";
        pathKey += current->GetId();
    }

    for (auto it = steps.rbegin(); it != steps.rend(); ++it)
    {
        const std::string tagLower = GetElementTagLower(*it->Element);
        pathKey = ComputePathKey(*it->Element, pathKey, it->SiblingIndex, tagLower);
    }

    return HashPathToNodeId(pathKey);
}

AccessibilitySnapshot AccessibilityTreeBuilder::BuildSnapshot(const UIElement* root,
                                                              AccessibilityNodeId focusedId) const
{
    AccessibilitySnapshot snapshot{};
    snapshot.Revision = m_Revision;
    if (!root)
        return snapshot;

    std::unordered_set<AccessibilityNodeId> usedIds;
    BuildNodeWithOutId(*root, kInvalidAccessibilityNodeId, {}, 0, false, false, focusedId, usedIds, snapshot);

    if (focusedId != kInvalidAccessibilityNodeId && snapshot.Nodes.Contains(focusedId))
        snapshot.FocusId = focusedId;

    return snapshot;
}

AccessibilityTreeUpdate AccessibilityTreeBuilder::BuildIncrementalUpdate(const UIElement* root,
                                                                         AccessibilityNodeId focusedId)
{
    AccessibilitySnapshot next = BuildSnapshot(root, focusedId);
    AccessibilityTreeUpdate update{};

    // Both FlatMaps are sorted by AccessibilityNodeId, so diffing is a single linear merge scan.
    auto prevIt = m_LastSnapshot.Nodes.begin();
    const auto prevEnd = m_LastSnapshot.Nodes.end();
    auto nextIt = next.Nodes.begin();
    const auto nextEnd = next.Nodes.end();

    while (prevIt != prevEnd && nextIt != nextEnd)
    {
        if (prevIt->first < nextIt->first)
        {
            update.RemovedNodeIds.push_back(prevIt->first);
            ++prevIt;
        }
        else if (nextIt->first < prevIt->first)
        {
            update.AddedNodes.push_back(nextIt->second);
            ++nextIt;
        }
        else
        {
            if (!(prevIt->second == nextIt->second))
                update.UpdatedNodes.push_back(nextIt->second);
            ++prevIt;
            ++nextIt;
        }
    }

    while (prevIt != prevEnd)
    {
        update.RemovedNodeIds.push_back(prevIt->first);
        ++prevIt;
    }

    while (nextIt != nextEnd)
    {
        update.AddedNodes.push_back(nextIt->second);
        ++nextIt;
    }

    const bool hasChanges = !m_HasSnapshot ||
                            !update.AddedNodes.empty() ||
                            !update.UpdatedNodes.empty() ||
                            !update.RemovedNodeIds.empty() ||
                            m_LastSnapshot.FocusId != next.FocusId ||
                            m_LastSnapshot.RootId != next.RootId;
    if (hasChanges)
        ++m_Revision;

    next.Revision = m_Revision;
    update.Revision = m_Revision;
    update.RootNodeId = next.RootId;
    update.FocusNodeId = next.FocusId;

    m_LastSnapshot = std::move(next);
    m_HasSnapshot = true;
    return update;
}

void AccessibilityTreeBuilder::Reset()
{
    m_LastSnapshot = AccessibilitySnapshot{};
    m_Revision = 0;
    m_HasSnapshot = false;
}

void AccessibilityTreeBuilder::QueueAction(const AccessibilityActionRequest& request)
{
    std::lock_guard<std::mutex> lock(m_ActionMutex);
    m_PendingActions.push_back(request);
}

std::vector<AccessibilityActionRequest> AccessibilityTreeBuilder::DrainActions()
{
    std::vector<AccessibilityActionRequest> drained;
    {
        std::lock_guard<std::mutex> lock(m_ActionMutex);
        drained.swap(m_PendingActions);
    }
    return drained;
}

bool AccessibilityTreeBuilder::DispatchAction(UIElement* root, const AccessibilityActionRequest& request)
{
    if (!root || request.TargetId == kInvalidAccessibilityNodeId)
        return false;

    std::unordered_set<AccessibilityNodeId> usedIds;
    UIElement* target = FindElementByNodeId(*root, request.TargetId, {}, 0, usedIds);
    if (!target || !target->IsEnabledInHierarchy())
        return false;

    switch (request.Action)
    {
    case AccessibilityAction::Focus:
        if (!target->IsFocusable())
            return false;
        if (UIManager* owner = target->GetOwnerManager())
        {
            owner->FocusElement(target);
            return true;
        }
        {
            UIEvent focusEvent{};
            focusEvent.Id = kEventFocusIn;
            focusEvent.Target = target;
            focusEvent.CurrentTarget = target;
            target->DispatchEvent(focusEvent);
        }
        return true;

    case AccessibilityAction::Click:
        if (auto* button = dynamic_cast<Button*>(target))
        {
            button->TriggerClick();
            return true;
        }
        if (auto* toggle = dynamic_cast<ToggleBase*>(target))
        {
            toggle->SetChecked(!toggle->IsChecked());
            return true;
        }
        if (auto* foldout = dynamic_cast<Foldout*>(target))
        {
            foldout->Toggle();
            return true;
        }
        if (auto* dropdown = dynamic_cast<Dropdown*>(target))
        {
            if (dropdown->IsMenuOpen())
                dropdown->CloseMenuUi();
            else
                dropdown->OpenMenuUi();
            return true;
        }
        {
            const Mathematics::Rect rect = target->GetWindowRect();
            const float centerX = rect.X + rect.Width * 0.5f;
            const float centerY = rect.Y + rect.Height * 0.5f;

            UIEvent downEvent{};
            downEvent.Id = kEventMouseDown;
            downEvent.Button = 0;
            downEvent.X = centerX;
            downEvent.Y = centerY;
            downEvent.Target = target;
            downEvent.CurrentTarget = target;
            target->DispatchEvent(downEvent);

            UIEvent upEvent{};
            upEvent.Id = kEventMouseUp;
            upEvent.Button = 0;
            upEvent.X = centerX;
            upEvent.Y = centerY;
            upEvent.Target = target;
            upEvent.CurrentTarget = target;
            target->DispatchEvent(upEvent);
        }
        return true;

    case AccessibilityAction::Toggle:
        if (auto* toggle = dynamic_cast<ToggleBase*>(target))
        {
            toggle->SetChecked(!toggle->IsChecked());
            return true;
        }
        if (auto* foldout = dynamic_cast<Foldout*>(target))
        {
            foldout->Toggle();
            return true;
        }
        if (auto* item = dynamic_cast<AccordionItem*>(target))
        {
            item->SetExpanded(!item->IsExpanded());
            return true;
        }
        return false;

    case AccessibilityAction::SetValue:
        if (auto* textInput = dynamic_cast<TextInput*>(target))
        {
            textInput->SetValue(request.TextValue);
            return true;
        }
        if (auto* textField = dynamic_cast<TextField*>(target))
        {
            textField->SetValue(request.TextValue);
            return true;
        }
        if (auto* textArea = dynamic_cast<TextArea*>(target))
        {
            if (textArea->IsReadOnly())
                return false;
            textArea->SetValue(request.TextValue);
            return true;
        }
        if (auto* search = dynamic_cast<SearchFieldWithFilter*>(target))
        {
            search->SetValue(request.TextValue);
            return true;
        }
        if (auto* slider = dynamic_cast<Slider*>(target))
        {
            slider->SetValue(static_cast<float>(request.NumericValue));
            return true;
        }
        if (auto* dropdown = dynamic_cast<Dropdown*>(target))
        {
            dropdown->SetSelectedValue(request.TextValue);
            return true;
        }
        if (auto* toggle = dynamic_cast<ToggleBase*>(target))
        {
            bool checked = false;
            if (!request.TextValue.empty())
            {
                if (!ParseToggleTextValue(request.TextValue, checked))
                    return false;
            }
            else
            {
                checked = (request.NumericValue != 0.0);
            }
            toggle->SetChecked(checked);
            return true;
        }
        return false;

    case AccessibilityAction::Increment:
    case AccessibilityAction::Decrement:
        if (auto* slider = dynamic_cast<Slider*>(target))
        {
            float step = slider->GetStep();
            if (step <= 0.0f)
                step = (slider->GetMax() - slider->GetMin()) * kDefaultSliderStepFraction;
            if (step <= 0.0f)
                step = 1.0f;
            const float delta = (request.Action == AccessibilityAction::Increment) ? step : -step;
            slider->SetValue(slider->GetValue() + delta);
            return true;
        }
        return false;

    case AccessibilityAction::Expand:
    case AccessibilityAction::Collapse:
    {
        const bool expand = (request.Action == AccessibilityAction::Expand);
        if (auto* foldout = dynamic_cast<Foldout*>(target))
        {
            foldout->SetExpanded(expand);
            return true;
        }
        if (auto* item = dynamic_cast<AccordionItem*>(target))
        {
            item->SetExpanded(expand);
            return true;
        }
        if (auto* dropdown = dynamic_cast<Dropdown*>(target))
        {
            if (expand)
                dropdown->OpenMenuUi();
            else
                dropdown->CloseMenuUi();
            return true;
        }
        return false;
    }

    case AccessibilityAction::ScrollIntoView:
        if (ScrollView* scrollView = FindEnclosingScrollView(target))
        {
            const UIElement* viewport = scrollView->GetClipViewport() ? scrollView->GetClipViewport() : scrollView;
            const float viewLeft = viewport->GetLayoutX();
            const float viewTop = viewport->GetLayoutY();
            const float viewWidth = scrollView->GetViewportWidth();
            const float viewHeight = scrollView->GetViewportHeight();

            const float contentLeft = target->GetLayoutX() + scrollView->GetScrollX();
            const float contentRight = contentLeft + target->GetLayoutWidth();
            const float contentTop = target->GetLayoutY() + scrollView->GetScrollY();
            const float contentBottom = contentTop + target->GetLayoutHeight();

            scrollView->EnsureXVisible(contentRight, viewLeft, viewWidth);
            scrollView->EnsureXVisible(contentLeft, viewLeft, viewWidth);
            scrollView->EnsureYVisible(contentBottom, viewTop, viewHeight);
            scrollView->EnsureYVisible(contentTop, viewTop, viewHeight);
            return true;
        }
        return false;
    }

    return false;
}

} // namespace GameEngine::UI
