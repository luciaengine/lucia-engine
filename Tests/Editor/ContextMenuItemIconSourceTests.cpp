// The editor-drawn menu reads an item's icon path as `alias:path` when it names
// a mounted source (`editor:Icons/x.svg`) and as a file otherwise. Panel
// launcher rows hand it absolute files, and on Windows a file starts with a
// drive (`C:\...`): read as alias `C`, it resolved nowhere and every row of the
// Panels menu lost its icon.

#include <gtest/gtest.h>

#include "EditorContextMenu/ContextMenuBackendPolicy.h"
#include "EditorContextMenu/UIContextMenu.h"
#include "InspectorLayoutFixture.h"
#include "Types/StringId.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"
#include "UI/StyleProperties.h"
#include "UI/UIStyle.h"

#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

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

TEST(ContextMenuItemIconSource, ColoredIconsAreEnabledByDefault)
{
    EXPECT_TRUE(GameEngine::GetColoredContextMenuIcons());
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
    const auto& theme = root.GetResolvedStyle();
    const auto coral = theme.GetCustomColor(HashStringId("--menu-icon-coral"));
    const auto gold = theme.GetCustomColor(HashStringId("--menu-icon-gold"));
    const auto blue = theme.GetCustomColor(HashStringId("--menu-icon-blue"));
    const auto teal = theme.GetCustomColor(HashStringId("--menu-icon-teal"));
    const auto violet = theme.GetCustomColor(HashStringId("--menu-icon-violet"));
    const auto orange = theme.GetCustomColor(HashStringId("--menu-icon-orange"));
    const auto green = theme.GetCustomColor(HashStringId("--menu-icon-green"));
    ASSERT_TRUE(coral.has_value());
    ASSERT_TRUE(gold.has_value());
    ASSERT_TRUE(blue.has_value());
    ASSERT_TRUE(teal.has_value());
    ASSERT_TRUE(violet.has_value());
    ASSERT_TRUE(orange.has_value());
    ASSERT_TRUE(green.has_value());
    EXPECT_NE(coral, gold);
    EXPECT_NE(blue, teal);
    EXPECT_NE(blue, violet);

    const struct
    {
        const char* Label;
        const char* Path;
        std::optional<uint32_t> Tint;
        bool Enabled = true;
        uint32_t TintOverride = 0;
        const char* PaletteUrl = nullptr;
    } cases[]{
        {"Delete", "editor:Icons/trash.svg", coral},
        {"Unavailable", "editor:Icons/copy.svg", std::nullopt, false},
        {"Point", "editor:Icons/PointLight.svg", gold},
        {"Ambient", "editor:Icons/AmbientLight.svg", gold},
        {"Scene", "editor:Icons/scene.svg", blue},
        {"C# Script", "editor:Icons/log.svg", teal},
        {"Material", "editor:Icons/material.svg", violet},
        {"Shader Graph", "editor:Icons/node.svg", teal},
        {"Timeline", "editor:Icons/film.svg", gold},
        {"Animation", "editor:Icons/alarm.svg", orange},
        {"Render Graph", "editor:Icons/pie-chart.svg", green},
        {"Panel icon file", "/editor-assets/node.svg", teal, true, 0, "editor:Icons/node.svg"},
        {"AI Assistant", "ai-assistant:Editor/Icons/chatbox.svg", teal},
        {"Localization", "localization:Editor/Icons/localization.svg", green},
        {"Reflection Probe", "editor:Icons/probe.svg", std::nullopt},
        {"Tree Stats", "/editor-assets/leaf.svg", std::nullopt, true, 0, "editor:Icons/leaf.svg"},
        {"Navigation Grid", "editor:Icons/grid.svg", blue},
        {"Empty Entity", "editor:Icons/EmptyEntity.svg", std::nullopt},
        {"Shape", "editor:Icons/Dropdown/shape-box.svg", blue},
        {"Cube", "editor:Icons/Cube.svg", blue},
        {"Sphere", "editor:Icons/Sphere.svg", blue},
        {"Capsule", "editor:Icons/Capsule.svg", blue},
        {"Plane", "editor:Icons/Plane.svg", blue},
        {"Physics", "editor:Icons/PhysicsSettings.svg", blue},
        {"Audio", "editor:Icons/music-note-icon@32px.svg", teal},
        {"Spline", "editor:Icons/spline_curve.svg", orange},
        {"Camera", "editor:Icons/videocam.svg", teal},
        {"Manage Tags", "editor:Icons/SettingsTags.svg", teal},
        {"Scene View", "editor:Icons/sceneicon.svg", blue},
        {"Editroom", "editor:Icons/workspace-editroom.svg", gold},
        {"Compositor", "editor:Icons/workspace-compositor.svg", teal},
        {"OpenPencil", "editor:Icons/workspace-open-pencil.svg", blue},
        {"Assets", "editor:Icons/folder.svg", gold},
        {"Package Artwork", "package:Icons/mixer.svg", std::nullopt},
        {"Bookmarks", "editor:Icons/book.svg", gold},
        {"Edit Tag", "editor:Icons/brush.svg", violet},
        {"Version Control", "editor:Icons/SettingsVersionControl.svg", blue},
        {"Acquire Lock", "editor:Icons/LockClosed.svg", gold},
        {"Release Lock", "editor:Icons/LockOpen.svg", teal},
        {"Terrain", "editor:Icons/terrain.svg", std::nullopt},
        {"Ocean", "editor:Icons/ocean.svg", std::nullopt},
        {"Particle Emitter", "editor:Icons/sparkles.svg", std::nullopt},
        {"New Folder", "editor:Icons/Folder@64px.svg", std::optional<uint32_t>{0xFFAAAAAA}, true, 0xFFAAAAAA},
        {"Smart Folder", "editor:Icons/Folder@64px.svg", std::optional<uint32_t>{0xFF6BA4F8}, true, 0xFF6BA4F8},
        {"Package Action", "package:Icons/trash.svg", std::nullopt},
    };

    const bool saved = GetColoredContextMenuIcons();
    UIContextMenu::Register(FakeWindow(), &manager);
    UIContextMenu menu;
    for (const bool colored : {false, true, false})
    {
        SetColoredContextMenuIcons(colored);
        menu.Clear();
        const auto folder = menu.AddSubMenu(0, "Folder");
        menu.SetSubMenuIcon(folder, "editor:Icons/folder_open.svg");
        uint32_t command = 1;
        for (const auto& test : cases)
        {
            menu.AddItem(0, test.Label, command, test.Enabled ? MenuItemFlag_None : MenuItemFlag_Disabled);
            const uint32_t tint = test.PaletteUrl ? ResolveMenuIconTint(test.PaletteUrl) : test.TintOverride;
            menu.SetItemIcon(command++, test.Path, tint);
        }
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

        EXPECT_EQ(tints.size(), 1 + std::size(cases));
        if (tints.size() != 1 + std::size(cases))
            break;
        EXPECT_EQ(tints.front(), colored ? gold : std::nullopt);
        size_t index = 1;
        for (const auto& test : cases)
            EXPECT_EQ(tints[index++], (colored || test.TintOverride) ? test.Tint : std::nullopt) << test.Label;
    }
    UIContextMenu::Unregister(FakeWindow());
    SetColoredContextMenuIcons(saved);
}
