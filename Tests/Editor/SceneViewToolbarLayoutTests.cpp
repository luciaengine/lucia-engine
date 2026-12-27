// The Scene View toolbar laid out from SceneViewPanel.uxml over the real editor stylesheets:
// controls never overlap horizontally or vertically across narrow widths, stay within the toolbar
// bounds, and keep their single-row order at wide pane widths.

#include "InspectorLayoutFixture.h"
#include "Mathematics/Rect.h"
#include "Types/StringId.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/MaskField.h"
#include "UI/Controls/Mount.h"
#include "UI/Controls/SceneViewToolbar.h"
#include "UI/Parsers/XMLParser.h"
#include "UI/UIElement.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace
{

using GameEngine::Button;
using GameEngine::MaskField;
using GameEngine::MaskOption;
using GameEngine::UIElement;
using GameEngine::operator""_sid;
using GameEngine::Mathematics::Rect;

constexpr uint32_t kPaneHeight = 600u;
constexpr uint32_t kWidePaneWidth = 1000u;
constexpr uint32_t kReportedNarrowWidth = 300u;
constexpr uint32_t kReportedThresholdWidth = 321u;
constexpr std::array<uint32_t, 10> kSweepPaneWidths = {
    220u, 260u, 300u, 321u, 360u, 410u, 480u, 560u, 600u, 1000u};
constexpr float kSingleRowToolbarHeightPx = 36.0f;
constexpr float kTolerancePx = 0.5f;
constexpr int kSettleFrames = 3;
constexpr float kFrameSeconds = 1.0f / 60.0f;
constexpr const char* kNoDevice = "no Vulkan device";
constexpr size_t kMaxBookmarks = 9u;

struct NamedControl
{
    std::string Name;
    const UIElement* Element = nullptr;
};

Rect BoxOf(const UIElement& element)
{
    return Rect{element.GetLayoutX(), element.GetLayoutY(), element.GetLayoutWidth(),
                element.GetLayoutHeight()};
}

std::string FormatRect(const Rect& box)
{
    std::ostringstream out;
    out << "[" << box.X << ", " << box.Y << " -> " << box.Right() << ", " << box.Bottom() << " ("
        << box.Width << "x" << box.Height << ")]";
    return out.str();
}

// Mirrors the DOM built by CameraBookmarksWidget::CameraBookmarksWidget() (host + row) and
// CameraBookmarksWidget::RebuildButtons() (default slot, numbered slots, and trailing "+")
// in Apps/Editor/Source/UI/Controls/Widgets/CameraBookmarksWidget.cpp.
void PopulateCameraBookmarks(UIElement& bookmarksHost, size_t bookmarkCount)
{
    bookmarksHost.AddClass("camera-bookmarks");
    auto row = std::make_unique<UIElement>();
    row->AddClass("camera-bookmarks-row");

    auto defaultSlot = std::make_unique<Button>();
    defaultSlot->SetId("CameraBookmark_Default");
    defaultSlot->AddClass("camera-bookmarks-slot");
    defaultSlot->AddClass("cambookmark-icon");
    row->AddChild(std::move(defaultSlot));

    for (size_t slotIndex = 0; slotIndex < bookmarkCount; ++slotIndex)
    {
        auto slotButton = std::make_unique<Button>();
        slotButton->SetId("CameraBookmark_" + std::to_string(slotIndex + 1u));
        slotButton->AddClass("camera-bookmarks-slot");
        slotButton->SetText(std::to_string(slotIndex + 1u));
        row->AddChild(std::move(slotButton));
    }

    if (bookmarkCount < kMaxBookmarks)
    {
        auto addButton = std::make_unique<Button>();
        addButton->AddClass("icon-button");
        addButton->AddClass("plus-icon");
        row->AddChild(std::move(addButton));
    }

    bookmarksHost.AddChild(std::move(row));
}

// Replaces the placeholder parsed from <SceneViewLayersField> with a real MaskField carrying the
// same id, class, and layer summary ("Everything" by default).
MaskField* ReplaceLayersFilterPlaceholder(UIElement& toolbar, uint32_t layerBits)
{
    UIElement* placeholder = toolbar.FindById("SceneViewLayersFilter"_sid);
    if (!placeholder)
        return nullptr;
    UIElement* parent = placeholder->GetParent();
    if (!parent)
        return nullptr;

    size_t insertIndex = 0u;
    const auto& siblings = parent->GetChildren();
    for (size_t childIndex = 0; childIndex < siblings.size(); ++childIndex)
    {
        if (siblings[childIndex].get() == placeholder)
        {
            insertIndex = childIndex;
            break;
        }
    }

    auto taken = parent->TakeChild(placeholder);
    (void)taken;

    auto field = std::make_unique<MaskField>();
    field->SetId("SceneViewLayersFilter");
    field->AddClass("sceneview-layers-field");
    const std::array<MaskOption, 4> options = {{
        {1u << 0u, "Default"},
        {1u << 1u, "TransparentFX"},
        {1u << 2u, "UI"},
        {1u << 3u, "Foliage"},
    }};
    field->SetOptions(options);
    field->SetSummaryNoun("layers");
    field->SetValueWithoutNotify(layerBits);

    MaskField* rawField = field.get();
    parent->InsertChild(insertIndex, std::move(field));
    return rawField;
}

bool IsVisibleInLayout(const UIElement& element)
{
    return !element.HasClass("hidden");
}

// Collects every visible interactive control inside the toolbar: bookmark buttons, the add button,
// inline tool buttons, the layer filter field, and every right-side toolbar button.
void CollectVisibleToolbarControls(const UIElement& node, std::vector<NamedControl>& outControls)
{
    if (!IsVisibleInLayout(node))
        return;

    const bool isLeafControl =
        dynamic_cast<const Button*>(&node) != nullptr ||
        dynamic_cast<const MaskField*>(&node) != nullptr;
    if (isLeafControl)
    {
        std::string label = node.GetId();
        if (label.empty())
            label = node.HasClass("plus-icon") ? "CameraBookmarks_Add(+)" : "<unnamed>";
        outControls.push_back(NamedControl{std::move(label), &node});
        return;
    }

    for (const auto& child : node.GetChildren())
    {
        if (child)
            CollectVisibleToolbarControls(*child, outControls);
    }
}

struct ToolbarSceneOptions
{
    size_t BookmarkCount = 0u;
    bool ShowInlineToolButtons = false;
    bool HideCameraBookmarks = false;
    uint32_t LayerBits = 0x0Fu; // all four options set -> "Everything"
};

struct ToolbarScene
{
    InspectorLayoutTesting::InspectorLayoutFixture Fixture;
    UIElement* Toolbar = nullptr;
    UIElement* CameraBookmarks = nullptr;
    UIElement* AddBookmarkButton = nullptr;
    MaskField* LayersFilter = nullptr;

    bool Build(uint32_t paneWidth, const ToolbarSceneOptions& options = {})
    {
        Fixture.ViewportW = paneWidth;
        Fixture.ViewportH = kPaneHeight;
        // Sheet order mirrors SceneViewPanel: editor theme sheets first, control sheets at Control
        // origin, theme/scene-view.css, then SceneViewPanel.css last.
        Fixture.ExtraSheets = {
            "Assets/UI/theme/widgets.css",
            "Assets/UI/theme/scene-view.css",
            GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/Button.css",
            GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/Dropdown.css",
            GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/MaskField.css",
            "Assets/UI/panels/SceneViewPanel.css",
        };

        const std::string layoutXml =
            InspectorLayoutTesting::ReadEditorFile("Assets/UI/panels/SceneViewPanel.uxml");
        if (layoutXml.empty())
        {
            Fixture.Diagnostic = "SceneViewPanel.uxml did not read";
            return false;
        }

        std::unique_ptr<UIElement> panelRoot;
        if (!GameEngine::UIParsing::XMLParser::ParseLayoutFromString(layoutXml, panelRoot) ||
            !panelRoot)
        {
            Fixture.Diagnostic = "SceneViewPanel.uxml did not parse";
            return false;
        }

        Toolbar = panelRoot->FindById("SceneViewToolbar"_sid);
        if (!Toolbar)
        {
            Fixture.Diagnostic = "SceneViewToolbar id missing from SceneViewPanel.uxml";
            return false;
        }

        CameraBookmarks = Toolbar->FindById("CameraBookmarks"_sid);
        if (!CameraBookmarks)
        {
            Fixture.Diagnostic = "CameraBookmarks id missing from SceneViewPanel.uxml";
            return false;
        }
        PopulateCameraBookmarks(*CameraBookmarks, options.BookmarkCount);
        AddBookmarkButton = InspectorLayoutTesting::FindByClass(CameraBookmarks, "plus-icon");
        if (options.HideCameraBookmarks)
            CameraBookmarks->AddClass("hidden");

        if (options.ShowInlineToolButtons)
        {
            if (UIElement* inlineTools = Toolbar->FindById("InlineToolButtons"_sid))
                inlineTools->RemoveClass("hidden");
        }

        LayersFilter = ReplaceLayersFilterPlaceholder(*Toolbar, options.LayerBits);
        if (!LayersFilter)
        {
            Fixture.Diagnostic = "SceneViewLayersFilter id missing from SceneViewPanel.uxml";
            return false;
        }

        return Fixture.Build(std::move(panelRoot));
    }

    void ResizeTo(uint32_t paneWidth)
    {
        Fixture.Ui->SetLayoutSizeOverride(paneWidth, kPaneHeight);
        for (int frame = 0; frame < kSettleFrames; ++frame)
            Fixture.Ui->Update(kFrameSeconds, /*interactive=*/true);
    }
};

void ExpectNoToolbarOverlapOrOverflow(const UIElement& toolbar, uint32_t paneWidth,
                                      const char* scenario)
{
    const Rect toolbarBox = BoxOf(toolbar);
    ASSERT_GT(toolbarBox.Width, 0.0f) << scenario << " @ " << paneWidth << "px";
    ASSERT_GT(toolbarBox.Height, 0.0f) << scenario << " @ " << paneWidth << "px";
    EXPECT_LE(toolbarBox.Width, static_cast<float>(paneWidth) + kTolerancePx)
        << scenario << " @ " << paneWidth << "px: toolbar exceeded pane width";

    std::vector<NamedControl> controls;
    CollectVisibleToolbarControls(toolbar, controls);
    ASSERT_FALSE(controls.empty()) << scenario << " @ " << paneWidth << "px";

    for (const NamedControl& control : controls)
    {
        const Rect box = BoxOf(*control.Element);
        EXPECT_GT(box.Width, 0.0f)
            << scenario << " @ " << paneWidth << "px: " << control.Name << " collapsed in width";
        EXPECT_GT(box.Height, 0.0f)
            << scenario << " @ " << paneWidth << "px: " << control.Name << " collapsed in height";
        EXPECT_GE(box.X, toolbarBox.X - kTolerancePx)
            << scenario << " @ " << paneWidth << "px: " << control.Name << " " << FormatRect(box)
            << " clipped left of toolbar " << FormatRect(toolbarBox);
        EXPECT_LE(box.Right(), toolbarBox.Right() + kTolerancePx)
            << scenario << " @ " << paneWidth << "px: " << control.Name << " " << FormatRect(box)
            << " overflowed right of toolbar " << FormatRect(toolbarBox);
        EXPECT_GE(box.Y, toolbarBox.Y - kTolerancePx)
            << scenario << " @ " << paneWidth << "px: " << control.Name << " " << FormatRect(box)
            << " clipped above toolbar " << FormatRect(toolbarBox);
        EXPECT_LE(box.Bottom(), toolbarBox.Bottom() + kTolerancePx)
            << scenario << " @ " << paneWidth << "px: " << control.Name << " " << FormatRect(box)
            << " overflowed below toolbar " << FormatRect(toolbarBox);
    }

    for (size_t firstIndex = 0; firstIndex < controls.size(); ++firstIndex)
    {
        const Rect firstBox = BoxOf(*controls[firstIndex].Element);
        for (size_t secondIndex = firstIndex + 1u; secondIndex < controls.size(); ++secondIndex)
        {
            const Rect secondBox = BoxOf(*controls[secondIndex].Element);
            const Rect overlap = firstBox.Intersection(secondBox);
            const bool overlapsBeyondTolerance =
                overlap.Width > kTolerancePx && overlap.Height > kTolerancePx;
            EXPECT_FALSE(overlapsBeyondTolerance)
                << scenario << " @ " << paneWidth << "px: " << controls[firstIndex].Name << " "
                << FormatRect(firstBox) << " overlaps " << controls[secondIndex].Name << " "
                << FormatRect(secondBox) << " by " << overlap.Width << "x" << overlap.Height;
        }
    }
}

} // namespace

TEST(SceneViewToolbarLayoutTests, PackageToolHostsStartHiddenAndReadyToMount)
{
    const auto layout = InspectorLayoutTesting::ReadEditorFile("Assets/UI/panels/SceneViewPanel.uxml");
    std::unique_ptr<UIElement> panel;
    ASSERT_TRUE(GameEngine::UIParsing::XMLParser::ParseLayoutFromString(layout, panel));
    ASSERT_NE(panel, nullptr);
    for (auto id : {"SceneExtensionOverlay"_sid, "SceneExtensionToolbar"_sid})
    {
        auto* slot = panel->FindById(id);
        ASSERT_NE(slot, nullptr);
        EXPECT_TRUE(slot->HasClass("hidden"));
        ASSERT_EQ(slot->GetChildren().size(), 1u);
        EXPECT_NE(dynamic_cast<GameEngine::Mount*>(slot->GetChildren().front().get()), nullptr);
    }
}

TEST(SceneViewToolbarLayoutTests, NarrowPaneDoesNotOverlapAddButtonAndLayersFilter)
{
    ToolbarScene scene;
    if (!scene.Build(kReportedNarrowWidth))
    {
        if (scene.Fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << kNoDevice;
        FAIL() << scene.Fixture.Diagnostic;
    }

    ASSERT_NE(scene.AddBookmarkButton, nullptr);
    ASSERT_NE(scene.LayersFilter, nullptr);

    for (const uint32_t paneWidth : {kReportedNarrowWidth, kReportedThresholdWidth})
    {
        scene.ResizeTo(paneWidth);
        const Rect addBox = BoxOf(*scene.AddBookmarkButton);
        const Rect filterBox = BoxOf(*scene.LayersFilter);
        const bool sameRow =
            addBox.Y < filterBox.Bottom() - kTolerancePx &&
            filterBox.Y < addBox.Bottom() - kTolerancePx;
        if (sameRow)
        {
            EXPECT_GE(filterBox.X, addBox.Right() - kTolerancePx)
                << paneWidth << "px: SceneViewLayersFilter " << FormatRect(filterBox)
                << " overlaps CameraBookmarks '+' " << FormatRect(addBox);
        }
        ExpectNoToolbarOverlapOrOverflow(*scene.Toolbar, paneWidth, "narrow default");
    }

    for (const uint32_t paneWidth : kSweepPaneWidths)
    {
        scene.ResizeTo(paneWidth);
        ExpectNoToolbarOverlapOrOverflow(*scene.Toolbar, paneWidth, "width sweep");
    }
}

TEST(SceneViewToolbarLayoutTests, WidePaneKeepsSingleRowAndLeftToRightOrder)
{
    ToolbarScene scene;
    if (!scene.Build(kWidePaneWidth))
    {
        if (scene.Fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << kNoDevice;
        FAIL() << scene.Fixture.Diagnostic;
    }

    ExpectNoToolbarOverlapOrOverflow(*scene.Toolbar, kWidePaneWidth, "wide default");
    EXPECT_NEAR(scene.Toolbar->GetLayoutHeight(), kSingleRowToolbarHeightPx, kTolerancePx);

    std::vector<NamedControl> controls;
    CollectVisibleToolbarControls(*scene.Toolbar, controls);
    ASSERT_GE(controls.size(), 16u);

    const float firstCenterY =
        controls.front().Element->GetLayoutY() + controls.front().Element->GetLayoutHeight() * 0.5f;
    for (size_t controlIndex = 0; controlIndex < controls.size(); ++controlIndex)
    {
        const Rect currentBox = BoxOf(*controls[controlIndex].Element);
        const float centerY = currentBox.Y + currentBox.Height * 0.5f;
        EXPECT_NEAR(centerY, firstCenterY, 2.0f)
            << controls[controlIndex].Name << " left the single toolbar row at wide width";
        if (controlIndex > 0u)
        {
            const Rect previousBox = BoxOf(*controls[controlIndex - 1u].Element);
            EXPECT_GE(currentBox.X, previousBox.Right() - kTolerancePx)
                << controls[controlIndex].Name << " is not strictly right of "
                << controls[controlIndex - 1u].Name;
        }
    }
}

TEST(SceneViewToolbarLayoutTests, MultipleBookmarksDoNotOverlapAtNarrowWidths)
{
    for (const size_t bookmarkCount : {size_t{4u}, kMaxBookmarks})
    {
        ToolbarSceneOptions options;
        options.BookmarkCount = bookmarkCount;
        // Clear one layer so the filter renders a longer "All but <name>" label.
        options.LayerBits = 0x0Du;

        ToolbarScene scene;
        if (!scene.Build(kReportedNarrowWidth, options))
        {
            if (scene.Fixture.Diagnostic == kNoDevice)
                GTEST_SKIP() << kNoDevice;
            FAIL() << scene.Fixture.Diagnostic;
        }

        const std::string scenario = "bookmarks=" + std::to_string(bookmarkCount);
        for (const uint32_t paneWidth : {240u, kReportedNarrowWidth, kReportedThresholdWidth, kWidePaneWidth})
        {
            scene.ResizeTo(paneWidth);
            ExpectNoToolbarOverlapOrOverflow(*scene.Toolbar, paneWidth, scenario.c_str());
        }
    }
}

TEST(SceneViewToolbarLayoutTests, InlineToolButtonsDoNotOverlapAtNarrowWidths)
{
    ToolbarSceneOptions options;
    options.ShowInlineToolButtons = true;

    ToolbarScene scene;
    if (!scene.Build(kReportedNarrowWidth, options))
    {
        if (scene.Fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << kNoDevice;
        FAIL() << scene.Fixture.Diagnostic;
    }

    for (const uint32_t paneWidth : {240u, kReportedNarrowWidth, kReportedThresholdWidth, kWidePaneWidth})
    {
        scene.ResizeTo(paneWidth);
        ExpectNoToolbarOverlapOrOverflow(*scene.Toolbar, paneWidth, "inline tools visible");
    }
}

TEST(SceneViewToolbarLayoutTests, HiddenCameraBookmarksKeepsControlsInsideToolbar)
{
    ToolbarSceneOptions options;
    options.HideCameraBookmarks = true;

    ToolbarScene scene;
    if (!scene.Build(kReportedNarrowWidth, options))
    {
        if (scene.Fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << kNoDevice;
        FAIL() << scene.Fixture.Diagnostic;
    }

    for (const uint32_t paneWidth : {240u, kReportedNarrowWidth, kReportedThresholdWidth, kWidePaneWidth})
    {
        scene.ResizeTo(paneWidth);
        ExpectNoToolbarOverlapOrOverflow(*scene.Toolbar, paneWidth, "bookmarks hidden");
    }
    EXPECT_NEAR(scene.Toolbar->GetLayoutHeight(), kSingleRowToolbarHeightPx, kTolerancePx);
}

TEST(SceneViewToolbarLayoutTests, MossBrushBottomToolbarHasADraggableRadiusTrack)
{
    const auto panelXml = InspectorLayoutTesting::ReadEditorFile("Assets/UI/panels/SceneViewPanel.uxml");
    const auto brushXml = InspectorLayoutTesting::ReadEditorFile("Assets/UI/controls/MossBrush/MossBrush.uxml");
    std::unique_ptr<UIElement> panel;
    std::unique_ptr<UIElement> brush;
    ASSERT_TRUE(GameEngine::UIParsing::XMLParser::ParseLayoutFromString(panelXml, panel));
    ASSERT_TRUE(GameEngine::UIParsing::XMLParser::ParseLayoutFromString(brushXml, brush));
    ASSERT_TRUE(panel && brush);
    auto* toolbar = panel->FindById("MossBrushToolbar"_sid);
    auto* viewport = panel->FindById("SceneViewViewportHost"_sid);
    auto* top = panel->FindById("SceneViewToolbar"_sid);
    ASSERT_TRUE(toolbar && viewport && top);
    auto* pinned = top->FindById("PinnedSceneTools"_sid);
    ASSERT_NE(pinned, nullptr);
    EXPECT_TRUE(pinned->HasClass("sceneview-toolbar-right"));
    ASSERT_NE(top->FindById("GridToggle"_sid), nullptr);
    EXPECT_EQ(top->FindById("GridToggle"_sid)->GetParent(), pinned);
    EXPECT_TRUE(toolbar->HasClass("hidden"));
    auto* slider = brush->FindById("MossBrushRadius"_sid);
    ASSERT_NE(slider, nullptr);
    toolbar->AddChild(std::move(brush));
    toolbar->RemoveClass("hidden");

    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    fixture.ExtraSheets = {"Assets/UI/theme/scene-view.css", "Assets/UI/panels/SceneViewPanel.css"};
    if (!fixture.Build(std::move(panel)))
    {
        if (fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << fixture.Diagnostic;
        FAIL() << fixture.Diagnostic;
    }
    EXPECT_GE(slider->GetLayoutHeight(), 20.0f);
    EXPECT_GE(slider->GetLayoutWidth(), 80.0f);
    EXPECT_GE(slider->GetLayoutY(), viewport->GetLayoutY() + viewport->GetLayoutHeight() - kTolerancePx);
}

TEST(SceneViewToolbarLayoutTests, MossBrushBottomToolbarHasDensitySliderAndMossOnlyCheckbox)
{
    const auto panelXml = InspectorLayoutTesting::ReadEditorFile("Assets/UI/panels/SceneViewPanel.uxml");
    const auto brushXml = InspectorLayoutTesting::ReadEditorFile("Assets/UI/controls/MossBrush/MossBrush.uxml");
    std::unique_ptr<UIElement> panel;
    std::unique_ptr<UIElement> brush;
    ASSERT_TRUE(GameEngine::UIParsing::XMLParser::ParseLayoutFromString(panelXml, panel));
    ASSERT_TRUE(GameEngine::UIParsing::XMLParser::ParseLayoutFromString(brushXml, brush));
    ASSERT_TRUE(panel && brush);
    auto* toolbar = panel->FindById("MossBrushToolbar"_sid);
    auto* viewport = panel->FindById("SceneViewViewportHost"_sid);
    ASSERT_TRUE(toolbar && viewport);
    auto* density = brush->FindById("MossBrushDensity"_sid);
    auto* densityValue = brush->FindById("MossBrushDensityValue"_sid);
    auto* mossOnly = dynamic_cast<GameEngine::Checkbox*>(brush->FindById("MossBrushMossOnly"_sid));
    ASSERT_NE(density, nullptr);
    ASSERT_NE(densityValue, nullptr);
    ASSERT_NE(mossOnly, nullptr);
    EXPECT_EQ(mossOnly->GetText(), "Moss only");
    EXPECT_FALSE(mossOnly->IsChecked());

    toolbar->AddChild(std::move(brush));
    toolbar->RemoveClass("hidden");

    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    fixture.ExtraSheets = {"Assets/UI/theme/scene-view.css", "Assets/UI/panels/SceneViewPanel.css"};
    if (!fixture.Build(std::move(panel)))
    {
        if (fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << fixture.Diagnostic;
        FAIL() << fixture.Diagnostic;
    }
    EXPECT_GE(density->GetLayoutHeight(), 20.0f);
    EXPECT_GE(density->GetLayoutWidth(), 80.0f);
    EXPECT_GE(density->GetLayoutY(), viewport->GetLayoutY() + viewport->GetLayoutHeight() - kTolerancePx);
    EXPECT_GE(mossOnly->GetLayoutWidth(), 60.0f);
    EXPECT_GE(mossOnly->GetLayoutHeight(), 18.0f);
    EXPECT_GE(mossOnly->GetLayoutY(), viewport->GetLayoutY() + viewport->GetLayoutHeight() - kTolerancePx);
}

TEST(SceneViewToolbarLayoutTests, MossToolToggleRendersDesaturatedGray)
{
    auto root = std::make_unique<UIElement>();
    auto toggle = std::make_unique<Button>();
    toggle->AddClass("moss-tool-toggle");
    toggle->AddClass("moss-gold");
    UIElement* togglePtr = toggle.get();
    root->AddChild(std::move(toggle));

    auto swatch = std::make_unique<UIElement>();
    swatch->AddClass("moss-gold");
    UIElement* swatchPtr = swatch.get();
    root->AddChild(std::move(swatch));

    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    fixture.ExtraSheets = {"Assets/UI/panels/SceneViewPanel.css"};
    if (!fixture.Build(std::move(root)))
    {
        if (fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << fixture.Diagnostic;
        FAIL() << fixture.Diagnostic;
    }

    EXPECT_FLOAT_EQ(togglePtr->GetResolvedStyle().Visual.BackgroundImage.Saturation, 0.0f);
    EXPECT_FLOAT_EQ(swatchPtr->GetResolvedStyle().Visual.BackgroundImage.Saturation, 1.0f);
}

TEST(SceneViewToolbarLayoutTests, SurfaceToolIconsUseWhiteArtworkAndSharedIconButtonStyle)
{
    for (const char* iconPath : {"Assets/Icons/surface-blend.svg", "Assets/Icons/surface-aging.svg"})
    {
        const std::string svg = InspectorLayoutTesting::ReadEditorFile(iconPath);
        ASSERT_FALSE(svg.empty()) << iconPath;
        EXPECT_NE(svg.find("width=\"24\""), std::string::npos) << iconPath;
        EXPECT_NE(svg.find("height=\"24\""), std::string::npos) << iconPath;
        EXPECT_NE(svg.find("white"), std::string::npos) << iconPath;
        EXPECT_EQ(svg.find("currentColor"), std::string::npos) << iconPath;
    }

    auto root = std::make_unique<UIElement>();
    auto toolbar = std::make_unique<UIElement>();
    toolbar->AddClass("sceneview-toolbar");
    auto pinned = std::make_unique<Button>();
    pinned->AddClass("small");
    pinned->AddClass("secondary");
    pinned->AddClass("icon-button");
    UIElement* pinnedPtr = pinned.get();
    toolbar->AddChild(std::move(pinned));
    root->AddChild(std::move(toolbar));

    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    fixture.ExtraSheets = {
        "Assets/UI/theme/tokens.css",
        GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/Button.css",
        "Assets/UI/panels/SceneViewPanel.css",
    };
    if (!fixture.Build(std::move(root)))
    {
        if (fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << fixture.Diagnostic;
        FAIL() << fixture.Diagnostic;
    }

    EXPECT_FLOAT_EQ(pinnedPtr->GetLayoutWidth(), 24.0f);
    EXPECT_FLOAT_EQ(pinnedPtr->GetLayoutHeight(), 24.0f);
    const auto& style = pinnedPtr->GetResolvedStyle();
    EXPECT_FLOAT_EQ(style.Visual.Opacity, 1.0f);
    EXPECT_EQ(style.Visual.BackgroundColor, 0x00000000u);
    const auto standardTint = pinnedPtr->GetResolvedStyle().GetCustomColor("--ui_icon_tint_standard"_sid);
    ASSERT_TRUE(standardTint.has_value());
    EXPECT_TRUE(style.Visual.BackgroundImage.HasTint);
    EXPECT_EQ(style.Visual.BackgroundImage.Tint, *standardTint);
}

TEST(SceneViewToolbarLayoutTests, CustomizationMenuCoversEveryUxmlControlWithRealIcons)
{
    const std::string layoutXml =
        InspectorLayoutTesting::ReadEditorFile("Assets/UI/panels/SceneViewPanel.uxml");
    ASSERT_FALSE(layoutXml.empty());

    std::unique_ptr<UIElement> panelRoot;
    ASSERT_TRUE(GameEngine::UIParsing::XMLParser::ParseLayoutFromString(layoutXml, panelRoot));
    ASSERT_NE(panelRoot, nullptr);

    UIElement* toolbar = panelRoot->FindById("SceneViewToolbar"_sid);
    ASSERT_NE(toolbar, nullptr);

    std::set<std::string> toggleIds;
    for (const auto& toggle : GameEngine::GetSceneViewToolbarIconToggles())
    {
        toggleIds.insert(toggle.Id);
        const std::string_view iconPath(toggle.IconPath);
        ASSERT_TRUE(iconPath.starts_with("editor:")) << toggle.Id << " -> " << toggle.IconPath;
        const std::string assetRel = std::string("Assets/") + std::string(iconPath.substr(7));
        EXPECT_FALSE(InspectorLayoutTesting::ReadEditorFile(assetRel).empty())
            << "Missing icon asset for " << toggle.Id << ": " << assetRel;
    }

    for (const char* directId : {"CameraBookmarks", "SceneViewLayersFilter"})
    {
        ASSERT_NE(toolbar->FindById(GameEngine::HashStringId(directId)), nullptr) << directId;
        EXPECT_TRUE(toggleIds.contains(directId))
            << "Direct SceneViewToolbar control missing from customization menu: " << directId;
    }

    UIElement* pinnedTools = toolbar->FindById("PinnedSceneTools"_sid);
    ASSERT_NE(pinnedTools, nullptr);
    for (const auto& child : pinnedTools->GetChildren())
    {
        ASSERT_NE(child, nullptr);
        const std::string& id = child->GetId();
        ASSERT_FALSE(id.empty());
        EXPECT_TRUE(toggleIds.contains(id))
            << "PinnedSceneTools control missing from customization menu: " << id;
    }
}
