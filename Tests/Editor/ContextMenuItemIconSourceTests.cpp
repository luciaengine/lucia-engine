// The editor-drawn menu reads an item's icon path as `alias:path` when it names
// a mounted source (`editor:Icons/x.svg`) and as a file otherwise. Panel
// launcher rows hand it absolute files, and on Windows a file starts with a
// drive (`C:\...`): read as alias `C`, it resolved nowhere and every row of the
// Panels menu lost its icon.

#include <gtest/gtest.h>

#include "EditorContextMenu/UIContextMenu.h"
#include "InspectorLayoutFixture.h"
#include "Types/StringId.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"
#include "UI/StyleProperties.h"
#include "UI/UIStyle.h"

#include <memory>
#include <string>

using namespace GameEngine;

namespace
{

// The registry keys on the pointer alone; Show() resolves the UIManager from it
// and never dereferences the window.
Platform::Window* FakeWindow()
{
    return reinterpret_cast<Platform::Window*>(0x1);
}

const UIElement* FindFirstWithClass(const UIElement& element, const char* className)
{
    if (element.HasClass(className))
        return &element;
    for (const auto& child : element.GetChildren())
    {
        if (const UIElement* found = FindFirstWithClass(*child, className))
            return found;
    }
    return nullptr;
}

// Shows a one-item menu whose icon is `iconPath` and returns the image source
// its icon element carries.
BackgroundImageSource ShownIconSource(const std::string& iconPath)
{
    UIManager manager{nullptr};
    manager.SetRoot(std::make_unique<UIElement>());
    UIContextMenu::Register(FakeWindow(), &manager);
    BackgroundImageSource source{};
    {
        UIContextMenu menu;
        menu.AddItem(0, "Item", 1);
        menu.SetItemIcon(1, iconPath);
        menu.Show(FakeWindow(), 10, 10);
        const UIElement* icon = FindFirstWithClass(*manager.GetRootElement(), "context-menu-item-icon");
        if (icon)
        {
            if (const auto image = icon->Style().Get(Style::BackgroundImage))
                source = *image;
        }
    }
    UIContextMenu::Unregister(FakeWindow());
    return source;
}

} // namespace

TEST(ContextMenuItemIconSource, AWindowsDrivePathIsAFileNotAnAlias)
{
    const std::string file = R"(C:\Editor\Packages\ai-assistant\Assets\Editor\Icons\chatbox.svg)";
    const BackgroundImageSource source = ShownIconSource(file);
    EXPECT_EQ(source.Kind, BackgroundImageSource::SourceKind::Path);
    EXPECT_TRUE(source.SourceAlias.empty()) << "the drive letter was read as alias '" << source.SourceAlias << "'";
    EXPECT_EQ(source.Value, file);
}

TEST(ContextMenuItemIconSource, AnAliasPathNamesItsSource)
{
    const BackgroundImageSource source = ShownIconSource("editor:Icons/menulist.svg");
    EXPECT_EQ(source.Kind, BackgroundImageSource::SourceKind::Path);
    EXPECT_EQ(source.SourceAlias, "editor");
    EXPECT_EQ(source.Value, "Icons/menulist.svg");
}

TEST(ContextMenuItemIconSource, ColoredStyleTintsMonochromeCommandsAndPreservesAuthoredColors)
{
    UIManager manager{nullptr};
    manager.SetRoot(std::make_unique<UIElement>());
    Stylesheet sheet{};
    ASSERT_TRUE(UIParsing::CSSParser::ParseStylesFromString(
        InspectorLayoutTesting::ReadEditorFile("Assets/UI/theme/tokens.css"), sheet));
    auto& root = *manager.GetRootElement();
    root.GetMutableResolvedStyle() = UIParsing::CSSParser::ComputeStyleFor(root, sheet, {});
    const auto coral = manager.GetRootElement()->GetResolvedStyle().GetCustomColor(HashStringId("--menu-icon-coral"));
    const auto gold = manager.GetRootElement()->GetResolvedStyle().GetCustomColor(HashStringId("--menu-icon-gold"));
    ASSERT_TRUE(coral.has_value());
    ASSERT_TRUE(gold.has_value());
    EXPECT_NE(coral, gold);

    const bool saved = GetColoredContextMenuIcons();
    UIContextMenu::Register(FakeWindow(), &manager);
    UIContextMenu menu;
    for (const bool colored : {false, true, false})
    {
        SetColoredContextMenuIcons(colored);
        menu.Clear();
        const auto folder = menu.AddSubMenu(0, "Folder");
        menu.SetSubMenuIcon(folder, "editor:Icons/folder_open.svg");
        menu.AddItem(0, "Delete", 7);
        menu.SetItemIcon(7, "editor:Icons/trash.svg");
        menu.AddItem(0, "Unavailable", 8, MenuItemFlag_Disabled);
        menu.SetItemIcon(8, "editor:Icons/copy.svg");
        menu.AddItem(0, "Point", 9);
        menu.SetItemIcon(9, "editor:Icons/PointLight.svg");
        menu.AddItem(0, "Ambient", 10);
        menu.SetItemIcon(10, "editor:Icons/AmbientLight.svg");
        menu.AddItem(0, "Terrain", 11);
        menu.SetItemIcon(11, "editor:Icons/terrain.svg");
        menu.AddItem(0, "Package Action", 12);
        menu.SetItemIcon(12, "package:Icons/trash.svg");
        menu.Show(FakeWindow(), 10, 10);
        const auto* rows = FindFirstWithClass(*manager.GetRootElement(), "context-menu-rows");
        EXPECT_NE(rows, nullptr);
        if (!rows)
            break;

        std::vector<std::optional<uint32_t>> tints;
        for (const auto& row : rows->GetChildren())
        {
            if (const auto* icon = FindFirstWithClass(*row, "context-menu-item-icon"))
                tints.push_back(icon->Style().Get(Style::BackgroundTint));
        }
        const std::vector<std::optional<uint32_t>> expected{
            colored ? gold : std::nullopt, colored ? coral : std::nullopt, std::nullopt,
            colored ? gold : std::nullopt, colored ? gold : std::nullopt, std::nullopt, std::nullopt};
        EXPECT_EQ(tints, expected);
    }
    UIContextMenu::Unregister(FakeWindow());
    SetColoredContextMenuIcons(saved);
}
