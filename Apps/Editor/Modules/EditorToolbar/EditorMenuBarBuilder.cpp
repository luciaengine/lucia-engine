#include "EditorToolbar/EditorMenuBarBuilder.h"

#include "Platform/Toolbar.h"
#include "Types/StringUtils.h"
#include "UI/EditorIcons.h"

#include <string_view>
#include <vector>

namespace GameEngine
{
namespace
{
constexpr std::string_view kWindowMenu = "Window";

const char* MenuCommandIcon(std::string_view path)
{
    if (path == "File/New Scene")
        return EditorIcons::kScene;
    if (path == "File/Open Scene..." || path == "File/Open Project...")
        return EditorIcons::kFolderOpen;
    if (path == "File/Save Scene" || path == "File/Save Scene As...")
        return EditorIcons::kSave;
    if (path == "File/Exit")
        return EditorIcons::kClose;
    if (path == "Tools/Lighting Bake")
        return EditorIcons::kLight;
    if (path == "Tools/Three.js/Run Demo")
        return EditorIcons::kPlay;
    if (path == "Tools/Three.js/Stop Session")
        return "editor:Icons/stop.svg";
    if (path == "Tools/Three.js/Toggle Path Tracing")
        return "editor:Icons/SettingsRendering.svg";
    return EditorIcons::kScript;
}

// The non-empty segments of a menu path: "Tools//Bake" gives "Tools" and "Bake".
std::vector<std::string_view> PathSegments(std::string_view path)
{
    std::vector<std::string_view> segments = Split(path, '/');
    std::erase(segments, std::string_view());
    return segments;
}

bool IsUnderWindowMenu(std::string_view path)
{
    const std::vector<std::string_view> segments = PathSegments(path);
    return !segments.empty() && segments.front() == kWindowMenu;
}
} // namespace

EditorMenuBarBuilder::EditorMenuBarBuilder(INativeToolbar& toolbar, ResolveIconTint resolveIconTint)
    : m_Toolbar(toolbar)
    , m_ResolveIconTint(resolveIconTint)
{
}

void EditorMenuBarBuilder::RegisterPanelIcon(const std::string& title, const std::string& path, std::string_view url)
{
    if (!title.empty() && !path.empty())
        m_PanelIcons.InsertOrAssign(title, PanelIcon{path, m_ResolveIconTint ? m_ResolveIconTint(url) : 0});
}

void EditorMenuBarBuilder::Build(std::span<const EditorMenuPathItem> items, FillEditMenu fillEdit,
                                 FillWindowMenu fillWindow)
{
    m_MenuIds = {};
    m_MenuIds.InsertOrAssign("File", m_Toolbar.AddMenu("File"));
    const uint32_t editMenu = m_Toolbar.AddMenu("Edit");
    m_MenuIds.InsertOrAssign("Edit", editMenu);
    fillEdit(editMenu);

    for (const EditorMenuPathItem& item : items)
    {
        if (!IsUnderWindowMenu(item.Path))
            AddPathItem(item);
    }

    const uint32_t windowMenu = m_Toolbar.AddMenu(std::string(kWindowMenu));
    m_MenuIds.InsertOrAssign(std::string(kWindowMenu), windowMenu);
    m_MenuIds.InsertOrAssign("Window/Layout", fillWindow(windowMenu));
    for (const EditorMenuPathItem& item : items)
    {
        if (IsUnderWindowMenu(item.Path))
            AddPathItem(item);
    }
}

void EditorMenuBarBuilder::AddPathItem(const EditorMenuPathItem& item)
{
    const std::vector<std::string_view> segments = PathSegments(item.Path);
    // An item needs a menu and a title.
    if (segments.size() < 2)
        return;

    std::string prefix;
    uint32_t parentMenuId = 0;
    for (std::size_t i = 0; i + 1 < segments.size(); ++i)
    {
        if (!prefix.empty())
            prefix += '/';
        prefix += segments[i];
        if (const uint32_t* found = m_MenuIds.Find(prefix))
        {
            parentMenuId = *found;
            continue;
        }
        const std::string title(segments[i]);
        if (parentMenuId == 0)
            parentMenuId = m_Toolbar.AddMenu(title);
        else
        {
            parentMenuId = m_Toolbar.AddSubMenu(parentMenuId, title);
            const char* icon = prefix == "Tools/Three.js" ? "editor:Icons/computer.svg" : EditorIcons::kFolder;
            m_Toolbar.SetSubMenuIcon(parentMenuId, icon, m_ResolveIconTint ? m_ResolveIconTint(icon) : 0);
        }
        m_MenuIds.InsertOrAssign(prefix, parentMenuId);
    }

    if (item.SeparatorBefore)
        m_Toolbar.AddSeparator(parentMenuId);
    std::string title(segments.back());
    if (!item.Shortcut.empty())
    {
        title += '\t';
        title += item.Shortcut;
    }
    m_Toolbar.AddItem(parentMenuId, title, item.CommandId);
    if (segments.front() == "Tools" || (segments.size() > 2 && segments[0] == kWindowMenu && segments[1] == "Tools"))
    {
        std::string_view panelTitle = segments.back();
        if (panelTitle.ends_with("..."))
            panelTitle.remove_suffix(3);
        if (const auto* panel = m_PanelIcons.Find(std::string(panelTitle)))
        {
            m_Toolbar.SetItemIcon(item.CommandId, panel->Path, panel->Tint);
            return;
        }
    }
    const char* icon = MenuCommandIcon(item.Path);
    m_Toolbar.SetItemIcon(item.CommandId, icon, m_ResolveIconTint ? m_ResolveIconTint(icon) : 0);
}
} // namespace GameEngine
