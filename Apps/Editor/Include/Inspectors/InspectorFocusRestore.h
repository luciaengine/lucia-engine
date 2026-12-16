#pragma once

#include "Types/StringId.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <typeindex>
#include <typeinfo>
#include <vector>

namespace GameEngine::Editor
{

/// Structural snapshot of UI keyboard focus inside a subtree so an in-place
/// rebuild (e.g. Undo/Redo or InspectorRebuild) can restore focus to the
/// corresponding control without disturbing focus when focus lives elsewhere.
struct SubtreeFocusSnapshot
{
    bool Valid = false;
    std::string ExplicitId;
    std::vector<size_t> ChildPath;
    std::optional<std::type_index> Type;
};

inline SubtreeFocusSnapshot CaptureSubtreeFocus(const UIManager* ui, UIElement* root)
{
    SubtreeFocusSnapshot snap{};
    if (!ui || !root)
        return snap;

    const std::string& focusId = ui->GetFocusedElementId();
    if (focusId.empty())
        return snap;

    UIElement* focused = root->FindById(HashStringId(focusId));
    if (!focused)
        return snap;

    std::vector<size_t> reversedPath;
    for (UIElement* cur = focused; cur != root;)
    {
        UIElement* parent = cur->GetParent();
        if (!parent)
            return snap;

        const auto& children = parent->GetChildren();
        size_t foundIndex = children.size();
        for (size_t i = 0; i < children.size(); ++i)
        {
            if (children[i].get() == cur)
            {
                foundIndex = i;
                break;
            }
        }
        if (foundIndex >= children.size())
            return snap;

        reversedPath.push_back(foundIndex);
        cur = parent;
    }

    std::reverse(reversedPath.begin(), reversedPath.end());
    snap.ChildPath = std::move(reversedPath);
    if (!focusId.starts_with("_auto_"))
        snap.ExplicitId = focusId;
    snap.Type = std::type_index(typeid(*focused));
    snap.Valid = true;
    return snap;
}

inline bool RestoreSubtreeFocus(UIManager* ui, const SubtreeFocusSnapshot& snap, UIElement* root)
{
    if (!ui || !root || !snap.Valid)
        return false;

    UIElement* candidate = nullptr;
    if (!snap.ExplicitId.empty())
        candidate = root->FindById(HashStringId(snap.ExplicitId));

    if (!candidate && snap.Type.has_value())
    {
        UIElement* cur = root;
        for (size_t idx : snap.ChildPath)
        {
            const auto& children = cur->GetChildren();
            if (idx >= children.size() || !children[idx])
            {
                cur = nullptr;
                break;
            }
            cur = children[idx].get();
        }
        if (cur && std::type_index(typeid(*cur)) == *snap.Type)
            candidate = cur;
    }

    if (!candidate || !candidate->IsFocusable() || candidate->HasClass("hidden"))
        return false;

    ui->FocusElement(candidate);
    return true;
}

struct InspectorRootsFocusSnapshot
{
    enum class RootKind : uint8_t
    {
        None = 0,
        Top,
        Content,
        Bottom,
    };

    RootKind Owner = RootKind::None;
    SubtreeFocusSnapshot Focus;
};

inline InspectorRootsFocusSnapshot CaptureInspectorRootsFocus(const UIManager* ui,
                                                            UIElement* topRoot,
                                                            UIElement* contentRoot,
                                                            UIElement* bottomRoot)
{
    InspectorRootsFocusSnapshot out{};
    if (SubtreeFocusSnapshot s = CaptureSubtreeFocus(ui, topRoot); s.Valid)
    {
        out.Owner = InspectorRootsFocusSnapshot::RootKind::Top;
        out.Focus = std::move(s);
        return out;
    }
    if (SubtreeFocusSnapshot s = CaptureSubtreeFocus(ui, contentRoot); s.Valid)
    {
        out.Owner = InspectorRootsFocusSnapshot::RootKind::Content;
        out.Focus = std::move(s);
        return out;
    }
    if (SubtreeFocusSnapshot s = CaptureSubtreeFocus(ui, bottomRoot); s.Valid)
    {
        out.Owner = InspectorRootsFocusSnapshot::RootKind::Bottom;
        out.Focus = std::move(s);
        return out;
    }
    return out;
}

inline bool RestoreInspectorRootsFocus(UIManager* ui,
                                       const InspectorRootsFocusSnapshot& snap,
                                       UIElement* topRoot,
                                       UIElement* contentRoot,
                                       UIElement* bottomRoot)
{
    switch (snap.Owner)
    {
    case InspectorRootsFocusSnapshot::RootKind::Top:
        return RestoreSubtreeFocus(ui, snap.Focus, topRoot);
    case InspectorRootsFocusSnapshot::RootKind::Content:
        return RestoreSubtreeFocus(ui, snap.Focus, contentRoot);
    case InspectorRootsFocusSnapshot::RootKind::Bottom:
        return RestoreSubtreeFocus(ui, snap.Focus, bottomRoot);
    case InspectorRootsFocusSnapshot::RootKind::None:
    default:
        return false;
    }
}

} // namespace GameEngine::Editor
