// The editor-drawn context menu's submenus, over the editor's real stylesheets and real pointer
// dispatch: a press on a submenu parent opens its submenu and leaves the menu open (only a leaf
// command or a press outside every panel closes it). A submenu opens at its parent row's right
// edge with its first row level with the parent row, or — under the wider placement setting —
// past the parent panel's right edge by a gap; either way it flips left when the right has no
// room. A row that names its key shows it at the row's trailing edge.

#include <gtest/gtest.h>

#include "EditorContextMenu/ContextMenuBackendPolicy.h"
#include "EditorContextMenu/UIContextMenu.h"
#include "InspectorLayoutFixture.h"
#include "Input/KeyCodes.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/ForegroundOverlayBounds.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"

#include <memory>
#include <string>
#include <vector>

using namespace GameEngine;

namespace
{

// The registry keys on the pointer alone; Show() resolves the UIManager from it and never
// dereferences the window.
Platform::Window* FakeWindow()
{
    return reinterpret_cast<Platform::Window*>(0x2);
}

constexpr float kFrameSeconds = 1.0f / 60.0f;
// Hover opens a submenu through a deferred action, and a new panel takes a few layouts to
// measure before it shows; this many frames covers both with room to spare.
constexpr int kSettleFrames = 12;
// Layout rounds to a fraction of a pixel.
constexpr float kTolerance = 0.5f;
// The gap the wider placement leaves between the parent panel and its submenu.
constexpr float kWiderSubmenuGap = 2.0f;

constexpr uint32_t kCmdLeaf = 1;
constexpr uint32_t kCmdChildA = 2;
constexpr uint32_t kCmdChildB = 3;

struct Rect
{
    float X = 0.0f;
    float Y = 0.0f;
    float Width = 0.0f;
    float Height = 0.0f;
    float Right() const { return X + Width; }
    float Bottom() const { return Y + Height; }
};

Rect RectOf(const UIElement& element)
{
    return {element.GetLayoutX(), element.GetLayoutY(), element.GetLayoutWidth(), element.GetLayoutHeight()};
}

bool Intersects(const Rect& a, const Rect& b)
{
    return a.X < b.Right() - kTolerance && b.X < a.Right() - kTolerance && a.Y < b.Bottom() - kTolerance &&
           b.Y < a.Bottom() - kTolerance;
}

void CollectWithClass(UIElement* element, const char* className, std::vector<UIElement*>& out)
{
    if (!element)
        return;
    if (element->HasClass(className))
        out.push_back(element);
    for (const auto& child : element->GetChildren())
        CollectWithClass(child.get(), className, out);
}

std::vector<UIElement*> OpenPanels(UIManager& ui)
{
    std::vector<UIElement*> panels;
    CollectWithClass(ui.GetRootElement(), "context-menu-panel", panels);
    return panels;
}

// The menu row whose label reads `title`.
UIElement* FindRow(UIElement* scope, const std::string& title)
{
    std::vector<UIElement*> rows;
    CollectWithClass(scope, "dropdown-item", rows);
    for (UIElement* row : rows)
    {
        for (const auto& child : row->GetChildren())
        {
            if (const auto* label = dynamic_cast<const Label*>(child.get()); label && label->GetText() == title)
                return row;
        }
    }
    return nullptr;
}

// A menu over the editor's widget sheet, shown at a point, with one submenu parent and a leaf.
class UIContextMenuSubmenuTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_Fixture.ExtraSheets = {"Assets/UI/theme/widgets.css"};
        if (!m_Fixture.Build(std::make_unique<UIElement>()))
            GTEST_SKIP() << m_Fixture.Diagnostic;
        UIContextMenu::Register(FakeWindow(), m_Fixture.Ui.get());
        // The placement setting is process state: every test starts from the default.
        SetContextMenuWiderSubmenus(false);
        m_Menu = std::make_unique<UIContextMenu>();
        const uint32_t create = m_Menu->AddSubMenu(0, "Create");
        m_Menu->AddItem(create, "Child A", kCmdChildA);
        m_Menu->AddItem(create, "Child B", kCmdChildB);
        m_Menu->AddItem(0, "Leaf", kCmdLeaf);
        m_Menu->SetCommandHandler([this](uint32_t id) { m_Commands.push_back(id); });
    }

    void TearDown() override
    {
        m_Menu.reset();
        if (m_Fixture.Ui)
            UIContextMenu::Unregister(FakeWindow());
    }

    UIManager& Ui() { return *m_Fixture.Ui; }

    void Settle()
    {
        for (int i = 0; i < kSettleFrames; ++i)
            Ui().Update(kFrameSeconds, /*interactive=*/true);
    }

    void ShowAt(float x, float y)
    {
        m_Menu->Show(FakeWindow(), static_cast<int>(x), static_cast<int>(y));
        Settle();
    }

    void MoveOver(const UIElement& element)
    {
        Ui().OnMouseMove(element.GetLayoutX() + element.GetLayoutWidth() * 0.5f,
                         element.GetLayoutY() + element.GetLayoutHeight() * 0.5f);
        Settle();
    }

    void MoveTo(float x, float y)
    {
        Ui().OnMouseMove(x, y);
        Settle();
    }

    void Click()
    {
        Ui().OnMouseButton(0, true);
        Ui().Update(kFrameSeconds, /*interactive=*/true);
        Ui().OnMouseButton(0, false);
        Settle();
    }

    // Hovers the Create row and returns {root panel, Create row, submenu panel}; any null means
    // the submenu did not open.
    struct OpenSubmenu
    {
        UIElement* Root = nullptr;
        UIElement* Parent = nullptr;
        UIElement* Submenu = nullptr;
    };
    OpenSubmenu HoverCreate()
    {
        OpenSubmenu result;
        const auto panels = OpenPanels(Ui());
        if (panels.size() != 1)
            return result;
        result.Root = panels[0];
        result.Parent = FindRow(result.Root, "Create");
        if (!result.Parent)
            return result;
        MoveOver(*result.Parent);
        const auto after = OpenPanels(Ui());
        for (UIElement* panel : after)
        {
            if (panel != result.Root)
                result.Submenu = panel;
        }
        return result;
    }

    InspectorLayoutTesting::InspectorLayoutFixture m_Fixture;
    std::unique_ptr<UIContextMenu> m_Menu;
    std::vector<uint32_t> m_Commands;
};

} // namespace

TEST_F(UIContextMenuSubmenuTests, APressOnASubmenuParentLeavesTheMenuOpenWithItsSubmenu)
{
    ShowAt(100.0f, 100.0f);
    const OpenSubmenu open = HoverCreate();
    ASSERT_NE(open.Root, nullptr) << "the menu did not open";
    ASSERT_NE(open.Parent, nullptr) << "the menu has no Create row";
    ASSERT_NE(open.Submenu, nullptr) << "hovering Create did not open its submenu; the test is vacuous";

    Click();

    const auto panels = OpenPanels(Ui());
    EXPECT_EQ(panels.size(), 2u)
        << "a press on a submenu parent closed the menu; it must open or keep its submenu and leave "
           "the menu open, as every desktop menu does";
    EXPECT_NE(FindRow(Ui().GetRootElement(), "Child A"), nullptr) << "the submenu is no longer open";
    EXPECT_TRUE(m_Commands.empty()) << "a submenu parent ran a command";
}

TEST_F(UIContextMenuSubmenuTests, APressOnALeafRunsItsCommandAndClosesTheMenu)
{
    ShowAt(100.0f, 100.0f);
    const auto panels = OpenPanels(Ui());
    ASSERT_EQ(panels.size(), 1u) << "the menu did not open";
    UIElement* leaf = FindRow(panels[0], "Leaf");
    ASSERT_NE(leaf, nullptr);

    MoveOver(*leaf);
    Click();

    EXPECT_EQ(m_Commands, std::vector<uint32_t>{kCmdLeaf});
    EXPECT_TRUE(OpenPanels(Ui()).empty()) << "a leaf command left the menu open";
}

TEST_F(UIContextMenuSubmenuTests, APressOutsideEveryPanelClosesTheMenu)
{
    ShowAt(100.0f, 100.0f);
    ASSERT_NE(HoverCreate().Submenu, nullptr) << "the submenu did not open; the test is vacuous";

    MoveTo(700.0f, 550.0f);
    Click();

    EXPECT_TRUE(OpenPanels(Ui()).empty()) << "a press outside the menu left it open";
    EXPECT_TRUE(m_Commands.empty());
}

TEST_F(UIContextMenuSubmenuTests, ASubmenuOpensAtTheParentRowRightEdgeLevelWithTheParentRow)
{
    ShowAt(100.0f, 100.0f);
    const OpenSubmenu open = HoverCreate();
    ASSERT_NE(open.Submenu, nullptr) << "the submenu did not open; the test is vacuous";
    UIElement* firstChild = FindRow(open.Submenu, "Child A");
    ASSERT_NE(firstChild, nullptr);

    const Rect submenu = RectOf(*open.Submenu);
    const Rect parentRow = RectOf(*open.Parent);
    const Rect childRow = RectOf(*firstChild);
    ASSERT_GT(submenu.Width, 0.0f);

    EXPECT_NEAR(submenu.X, parentRow.Right(), kTolerance)
        << "the submenu does not open at its parent row's right edge";
    EXPECT_NEAR(childRow.Y, parentRow.Y, kTolerance) << "the submenu's first row is not level with its parent row";
    EXPECT_FALSE(Intersects(parentRow, submenu)) << "the submenu covers the parent row";
}

TEST_F(UIContextMenuSubmenuTests, ASubmenuFlipsToTheLeftWhenTheRightSideHasNoRoom)
{
    // The fixture viewport is 800 px wide: a menu opened this far right leaves no room beside it.
    ShowAt(560.0f, 100.0f);
    const OpenSubmenu open = HoverCreate();
    ASSERT_NE(open.Submenu, nullptr) << "the submenu did not open; the test is vacuous";

    const Rect parentRow = RectOf(*open.Parent);
    const Rect submenu = RectOf(*open.Submenu);
    ASSERT_GT(parentRow.Right() + submenu.Width, 800.0f)
        << "the menu opened with room on its right; move it further right for this test to mean anything";

    EXPECT_NEAR(submenu.Right(), parentRow.X, kTolerance)
        << "the flipped submenu does not end at its parent row's left edge";
    EXPECT_GE(submenu.X, 0.0f) << "the flipped submenu left the window";
}

TEST_F(UIContextMenuSubmenuTests, ASubmenuOpensPastTheParentPanelByTheGapWhenWiderPlacementIsOn)
{
    SetContextMenuWiderSubmenus(true);
    ShowAt(100.0f, 100.0f);
    const OpenSubmenu open = HoverCreate();
    ASSERT_NE(open.Submenu, nullptr) << "the submenu did not open; the test is vacuous";
    UIElement* firstChild = FindRow(open.Submenu, "Child A");
    ASSERT_NE(firstChild, nullptr);

    const Rect parentPanel = RectOf(*open.Root);
    const Rect parentRow = RectOf(*open.Parent);
    const Rect submenu = RectOf(*open.Submenu);
    const Rect childRow = RectOf(*firstChild);
    ASSERT_GT(submenu.Width, 0.0f);

    EXPECT_NEAR(submenu.X, parentPanel.Right() + kWiderSubmenuGap, kTolerance)
        << "the wider placement does not open the submenu past its parent panel by the gap";
    EXPECT_NEAR(childRow.Y, parentRow.Y, kTolerance)
        << "the wider placement unlevels the submenu's first row";
    EXPECT_FALSE(Intersects(parentPanel, submenu)) << "the wider submenu covers part of its parent panel";
}

// A disabled row keeps its tooltip, where it says why it is off.
TEST_F(UIContextMenuSubmenuTests, ADisabledRowShowsItsTooltip)
{
    m_Menu->SetItemTooltip(kCmdLeaf, "Leaf is off. Select a root to turn it on.");
    m_Menu->SetItemEnabled(kCmdLeaf, false);
    ShowAt(100.0f, 100.0f);
    const auto panels = OpenPanels(Ui());
    ASSERT_EQ(panels.size(), 1u) << "the menu did not open";
    UIElement* leaf = FindRow(panels[0], "Leaf");
    ASSERT_NE(leaf, nullptr);
    EXPECT_TRUE(leaf->HasClass("disabled"));
    EXPECT_EQ(leaf->GetTooltip(), "Leaf is off. Select a root to turn it on.");
}

TEST_F(UIContextMenuSubmenuTests, ARowShowsItsKeyAfterItsTitle)
{
    m_Menu->SetItemShortcut(kCmdLeaf, "F2");
    ShowAt(100.0f, 100.0f);
    const auto panels = OpenPanels(Ui());
    ASSERT_EQ(panels.size(), 1u) << "the menu did not open";
    UIElement* leaf = FindRow(panels[0], "Leaf");
    ASSERT_NE(leaf, nullptr);

    const Label* title = nullptr;
    const Label* key = nullptr;
    for (const auto& child : leaf->GetChildren())
    {
        if (const auto* label = dynamic_cast<const Label*>(child.get()))
            (label->GetText() == "Leaf" ? title : key) = label;
    }
    ASSERT_NE(title, nullptr);
    ASSERT_NE(key, nullptr) << "the row shows no key";
    EXPECT_EQ(key->GetText(), "F2");
    EXPECT_GE(key->GetLayoutX(), title->GetLayoutX() + title->GetLayoutWidth() - kTolerance)
        << "the key overlaps the title";
    // Right-aligned: the key ends where a parent row's chevron does, near the panel's edge.
    const float keyRight = key->GetLayoutX() + key->GetLayoutWidth();
    const float panelRight = RectOf(*panels[0]).Right();
    EXPECT_LE(keyRight, panelRight + kTolerance) << "the key runs past the menu's edge";
    EXPECT_GE(keyRight, panelRight - 24.0f) << "the key is not at the row's trailing edge";
}

TEST_F(UIContextMenuSubmenuTests, OnlyVisibleMenuPanelsCoverNativeContent)
{
    ShowAt(100.0f, 100.0f);
    const auto open = HoverCreate();
    ASSERT_NE(open.Root, nullptr);
    ASSERT_NE(open.Submenu, nullptr);

    auto* root = Ui().GetRootElement();
    std::vector<Mathematics::Rect> foreground;
    std::vector<Mathematics::Rect> foregroundInput;
    UI::CollectForegroundOverlayBounds(root, *root, foreground, &foregroundInput);
    EXPECT_EQ(foreground, (std::vector{open.Root->GetWindowRect(), open.Submenu->GetWindowRect()}));
    EXPECT_EQ(foregroundInput, (std::vector{root->GetWindowRect()}));

    MoveTo(700.0f, 550.0f);
    Click();
    ASSERT_TRUE(OpenPanels(Ui()).empty());
    foreground.clear();
    foregroundInput.clear();
    UI::CollectForegroundOverlayBounds(root, *root, foreground, &foregroundInput);
    EXPECT_TRUE(foreground.empty());
    EXPECT_TRUE(foregroundInput.empty());
}

TEST_F(UIContextMenuSubmenuTests, SetItemCheckedUpdatesOpenRowsAcrossRootAndSubmenu)
{
    const bool previousKeepOpen = GetContextMenuKeepOpenOnToggle();
    SetContextMenuKeepOpenOnToggle(true);
    struct KeepOpenGuard
    {
        bool Previous;
        ~KeepOpenGuard() { SetContextMenuKeepOpenOnToggle(Previous); }
    } guard{previousKeepOpen};

    constexpr uint32_t kCmdRoot = 10;
    constexpr uint32_t kCmdSubA = 11;
    constexpr uint32_t kCmdSubB = 12;

    m_Menu->Clear();
    m_Menu->AddItem(0, "Root Choice", kCmdRoot, MenuItemFlag_Radio | MenuItemFlag_Checked);
    m_Menu->AddSeparator(0);
    const uint32_t groupId = m_Menu->AddSubMenu(0, "Create");
    m_Menu->AddItem(groupId, "Sub Choice A", kCmdSubA, MenuItemFlag_Radio);
    m_Menu->AddSeparator(groupId);
    m_Menu->AddItem(groupId, "Sub Choice B", kCmdSubB, MenuItemFlag_Radio);

    UIContextMenu* menuRaw = m_Menu.get();
    m_Menu->SetCommandHandler([this, menuRaw](uint32_t id)
    {
        m_Commands.push_back(id);
        for (uint32_t other : {kCmdRoot, kCmdSubA, kCmdSubB})
            menuRaw->SetItemChecked(other, other == id);
    });

    auto hasCheckChild = [](const UIElement& row, const char* checkClass) -> bool
    {
        for (const auto& child : row.GetChildren())
        {
            if (child && child->HasClass(checkClass))
                return true;
        }
        return false;
    };

    ShowAt(100.0f, 100.0f);
    const OpenSubmenu open = HoverCreate();
    ASSERT_NE(open.Root, nullptr);
    ASSERT_NE(open.Submenu, nullptr);

    UIElement* rootRow = FindRow(open.Root, "Root Choice");
    UIElement* subRowA = FindRow(open.Submenu, "Sub Choice A");
    UIElement* subRowB = FindRow(open.Submenu, "Sub Choice B");
    ASSERT_NE(rootRow, nullptr);
    ASSERT_NE(subRowA, nullptr);
    ASSERT_NE(subRowB, nullptr);

    EXPECT_TRUE(rootRow->HasClass("row-selected"));
    EXPECT_TRUE(hasCheckChild(*rootRow, "dropdown-item-check"));

    MoveOver(*subRowA);
    Click();

    EXPECT_EQ(OpenPanels(Ui()).size(), 2u);
    EXPECT_TRUE(subRowA->HasClass("row-selected"));
    EXPECT_TRUE(hasCheckChild(*subRowA, "dropdown-item-check"));
    EXPECT_FALSE(hasCheckChild(*subRowA, "dropdown-item-check-slot"));
    EXPECT_FALSE(rootRow->HasClass("row-selected"));
    EXPECT_TRUE(rootRow->HasClass("dim-unselected"));
    EXPECT_FALSE(hasCheckChild(*rootRow, "dropdown-item-check"));
    EXPECT_TRUE(hasCheckChild(*rootRow, "dropdown-item-check-slot"));

    MoveOver(*subRowB);
    Click();

    EXPECT_EQ(OpenPanels(Ui()).size(), 2u);
    EXPECT_TRUE(subRowB->HasClass("row-selected"));
    EXPECT_TRUE(hasCheckChild(*subRowB, "dropdown-item-check"));
    EXPECT_FALSE(subRowA->HasClass("row-selected"));
    EXPECT_TRUE(subRowA->HasClass("dim-unselected"));
    EXPECT_FALSE(hasCheckChild(*subRowA, "dropdown-item-check"));
    EXPECT_TRUE(hasCheckChild(*subRowA, "dropdown-item-check-slot"));
    EXPECT_FALSE(rootRow->HasClass("row-selected"));
    EXPECT_FALSE(hasCheckChild(*rootRow, "dropdown-item-check"));
}

TEST_F(UIContextMenuSubmenuTests, SearchRanksTitleMatchesFirstAndEnterRunsKeyboardSelectedCommand)
{
    constexpr uint32_t kCmdPlaySound = 20;
    constexpr uint32_t kCmdDisplayTitle = 21;
    constexpr uint32_t kCmdBranch = 22;

    m_Menu->Clear();
    const uint32_t world = m_Menu->AddSubMenu(0, "World");
    m_Menu->AddItem(world, "DisplayTitle", kCmdDisplayTitle);
    const uint32_t audio = m_Menu->AddSubMenu(0, "Audio");
    m_Menu->AddItem(audio, "PlaySound", kCmdPlaySound);
    const uint32_t flow = m_Menu->AddSubMenu(0, "Flow");
    m_Menu->AddItem(flow, "Branch", kCmdBranch);
    ASSERT_TRUE(m_Menu->AddSearchField(0, "Search nodes…", "", {}));
    m_Menu->AddSeparator(0);
    m_Menu->SetCommandHandler([this](uint32_t id) { m_Commands.push_back(id); });

    ShowAt(100.0f, 100.0f);
    auto panels = OpenPanels(Ui());
    ASSERT_EQ(panels.size(), 1u);
    auto* input = dynamic_cast<TextField*>(Ui().GetRootElement()->FindById("context-menu-search-field"_sid));
    ASSERT_NE(input, nullptr);

    // Filter with "play": prefix match PlaySound must rank before substring match DisplayTitle.
    TextInput* editor = nullptr;
    for (const auto& child : input->GetChildren())
    {
        if (auto* textInput = child ? child->GetAsTextInput() : nullptr)
        {
            editor = textInput;
            break;
        }
    }
    ASSERT_NE(editor, nullptr);
    for (char ch : std::string("play"))
        ASSERT_TRUE(editor->OnChar(static_cast<unsigned int>(ch)));
    Settle();

    panels = OpenPanels(Ui());
    ASSERT_EQ(panels.size(), 1u);
    std::vector<UIElement*> rows;
    CollectWithClass(panels[0], "dropdown-item", rows);
    ASSERT_EQ(rows.size(), 2u);
    UIElement* playRow = FindRow(panels[0], "PlaySound");
    UIElement* displayRow = FindRow(panels[0], "DisplayTitle");
    ASSERT_NE(playRow, nullptr);
    ASSERT_NE(displayRow, nullptr);
    EXPECT_EQ(rows[0], playRow);
    EXPECT_EQ(rows[1], displayRow);
    EXPECT_TRUE(rows[0]->HasClass("keyboard-selected"));
    EXPECT_FALSE(rows[1]->HasClass("keyboard-selected"));

    // Move selection down to DisplayTitle and activate with Enter.
    UIEvent down{};
    down.Id = kEventKeyDown;
    down.Target = input;
    down.Key = Input::kKeyCode_Down;
    input->DispatchEvent(down);
    EXPECT_FALSE(rows[0]->HasClass("keyboard-selected"));
    EXPECT_TRUE(rows[1]->HasClass("keyboard-selected"));

    UIEvent enter{};
    enter.Id = kEventKeyDown;
    enter.Target = input;
    enter.Key = Input::kKeyCode_Enter;
    input->DispatchEvent(enter);
    Settle();

    ASSERT_EQ(m_Commands.size(), 1u);
    EXPECT_EQ(m_Commands[0], kCmdDisplayTitle);
    EXPECT_TRUE(OpenPanels(Ui()).empty());
}

// Moving from a nested submenu parent (Shape) up to the sibling leaf above it
// (As Empty Parent) closes the submenu via RemoveChild inside event dispatch.
// That tree mutation clears and re-derives m_Hovered during the rebuild; the
// leaf under the pointer must keep its :hover background rather than staying
// unlit until the cursor leaves and re-enters.
TEST_F(UIContextMenuSubmenuTests, MovingFromNestedSubmenuParentToSiblingLeafKeepsHoverHighlight)
{
    constexpr uint32_t kCmdEmpty = 30;
    constexpr uint32_t kCmdParent = 31;
    constexpr uint32_t kCmdCube = 32;

    m_Menu->Clear();
    const uint32_t create = m_Menu->AddSubMenu(0, "Create");
    m_Menu->AddItem(create, "Empty Entity", kCmdEmpty);
    m_Menu->AddItem(create, "As Empty Parent", kCmdParent);
    const uint32_t shape = m_Menu->AddSubMenu(create, "Shape");
    m_Menu->AddItem(shape, "Cube", kCmdCube);

    ShowAt(100.0f, 100.0f);
    const OpenSubmenu open = HoverCreate();
    ASSERT_NE(open.Root, nullptr);
    ASSERT_NE(open.Submenu, nullptr);

    UIElement* shapeRow = FindRow(open.Submenu, "Shape");
    UIElement* prevRow = FindRow(open.Submenu, "As Empty Parent");
    ASSERT_NE(shapeRow, nullptr);
    ASSERT_NE(prevRow, nullptr);
    const uint32_t unhoveredBg = prevRow->GetResolvedStyle().Visual.BackgroundColor;

    // Hover Shape so its nested submenu opens (3 panels total).
    MoveOver(*shapeRow);
    ASSERT_EQ(OpenPanels(Ui()).size(), 3u) << "hovering Shape did not open its nested submenu";
    ASSERT_TRUE(shapeRow->HasClass("submenu-open"));
    const uint32_t hoveredBg = shapeRow->GetResolvedStyle().Visual.BackgroundColor;
    ASSERT_NE(hoveredBg, unhoveredBg) << "hovered/open row background matches resting background";

    // Force the heavy path on the move frame (matching live editor frames where
    // unrelated paint/layout work declines TryPointerOnlyFrame), so closing
    // Shape's submenu executes inside DispatchEvents and triggers the
    // post-event rebuild at UIManager_Update.cpp.
    Ui().GetRootElement()->MarkDirty(UIElement::LayoutDirty);
    MoveOver(*prevRow);
    EXPECT_EQ(OpenPanels(Ui()).size(), 2u) << "moving off Shape did not close its nested submenu";
    EXPECT_FALSE(shapeRow->HasClass("submenu-open"));
    EXPECT_EQ(Ui().GetHoveredElement(), prevRow);
    EXPECT_EQ(prevRow->GetResolvedStyle().Visual.BackgroundColor, hoveredBg)
        << "As Empty Parent lost its :hover highlight after closing Shape's submenu";
}
