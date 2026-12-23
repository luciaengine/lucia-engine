// The Scene View's floating tool strip over the real editor stylesheets: centered on the viewport's
// left edge while it clears the FPS label, moved up to clear it, pinned under the viewport's top
// when it cannot fit, and kept where the user dragged it.

#include <gtest/gtest.h>

#include "InspectorLayoutFixture.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Widgets/SceneView/SceneViewToolOverlay.h"
#include "UI/StyleProperties.h"
#include "UI/UIElement.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>

using GameEngine::SceneViewToolOverlay;
using GameEngine::StyleLength;
using GameEngine::UIElement;
namespace Style = GameEngine::Style;

namespace
{

// A Scene View 742 physical px tall: a maximized 1440 px display at UI scale 2.
constexpr float kViewportPhysicalHeight = 742.0f;
constexpr uint32_t kViewportWidth = 900;
// Shorter than a strip of eight tools.
constexpr uint32_t kShortViewportHeight = 200;
// The inset of the viewport overlays: the strip's left, the FPS label's left and bottom.
constexpr float kViewportInsetPx = 14.0f;
constexpr float kPositionTolerancePx = 0.5f;
// The default project's strip; the tests add one and two registered tools.
constexpr int kDefaultToolCount = 8;
constexpr float kUiScales[] = {1.0f, 1.5f, 2.0f};
constexpr float kOwnerUiScale = 2.0f;
constexpr float kDraggedLeftPx = 120.0f;
constexpr float kDraggedTopPx = 200.0f;
constexpr int kSettleFrames = 3;
constexpr float kFrameSeconds = 1.0f / 60.0f;
constexpr const char* kNoDevice = "no Vulkan device";

// One Scene View viewport holding the tool strip and the FPS label at its default bottom-left
// place, the way SceneViewPanel.uxml and SceneViewPanel declare them.
struct ToolStripScene
{
    InspectorLayoutTesting::InspectorLayoutFixture Fixture;
    UIElement* Viewport = nullptr;
    SceneViewToolOverlay* Strip = nullptr;
    UIElement* FpsLabel = nullptr;

    bool Build(uint32_t viewportHeight, int toolCount, bool fpsLabelVisible)
    {
        Fixture.ViewportW = kViewportWidth;
        Fixture.ViewportH = viewportHeight;
        Fixture.ExtraSheets = {"Assets/UI/theme/scene-view.css", "Assets/UI/theme/views.css",
                               GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/Button.css",
                               "Assets/UI/panels/SceneViewPanel.css"};

        auto panel = std::make_unique<UIElement>();
        panel->AddClass("sceneview-panel");
        auto viewport = std::make_unique<UIElement>();
        viewport->AddClass("scene-viewport");
        auto strip = std::make_unique<SceneViewToolOverlay>();
        strip->AddClass("scene-tool-overlay");
        for (int i = 0; i < toolCount; ++i)
        {
            auto button = std::make_unique<UIElement>();
            button->AddClass("scene-tool-btn");
            strip->AddChild(std::move(button));
        }
        auto fpsLabel = std::make_unique<UIElement>();
        fpsLabel->SetId("SceneViewFpsLabel");
        fpsLabel->AddClass("fps-counter");
        fpsLabel->Style()
            .Set(Style::PositionLeft, StyleLength::Px(kViewportInsetPx))
            .Set(Style::PositionBottom, StyleLength::Px(kViewportInsetPx));
        if (!fpsLabelVisible)
            fpsLabel->Style().Set(Style::Opacity, 0.0f);

        Viewport = viewport.get();
        Strip = strip.get();
        FpsLabel = fpsLabel.get();
        viewport->AddChild(std::move(strip));
        viewport->AddChild(std::move(fpsLabel));
        panel->AddChild(std::move(viewport));
        return Fixture.Build(std::move(panel));
    }

    void Settle()
    {
        for (int i = 0; i < kSettleFrames; ++i)
            Fixture.Ui->Update(kFrameSeconds, /*interactive=*/true);
    }

    float StripTop() const { return Strip->GetLayoutY() - Viewport->GetLayoutY(); }
    float StripBottom() const { return StripTop() + Strip->GetLayoutHeight(); }
    float LabelTop() const { return FpsLabel->GetLayoutY() - Viewport->GetLayoutY(); }
};

uint32_t ViewportHeightAt(float uiScale)
{
    return static_cast<uint32_t>(kViewportPhysicalHeight / uiScale);
}

// Centered while the centered strip ends one inset above the FPS label; else ending one inset
// above the label while it fits under the top inset; else pinned at the top inset.
void ExpectClearOfTheFpsLabel(int toolCount)
{
    for (const float uiScale : kUiScales)
    {
        SCOPED_TRACE(testing::Message() << "UI scale " << uiScale << ", " << toolCount << " tools");
        ToolStripScene scene;
        if (!scene.Build(ViewportHeightAt(uiScale), toolCount, /*fpsLabelVisible=*/true))
        {
            if (scene.Fixture.Diagnostic == kNoDevice)
                GTEST_SKIP() << kNoDevice;
            FAIL() << scene.Fixture.Diagnostic;
        }

        const float viewportHeight = scene.Viewport->GetLayoutHeight();
        const float height = scene.Strip->GetLayoutHeight();
        ASSERT_FLOAT_EQ(viewportHeight, static_cast<float>(ViewportHeightAt(uiScale)))
            << "the viewport did not fill the panel; this test is vacuous";
        ASSERT_GT(height, 0.0f) << "the strip did not lay out; this test is vacuous";
        ASSERT_FLOAT_EQ(scene.LabelTop() + scene.FpsLabel->GetLayoutHeight(), viewportHeight - kViewportInsetPx)
            << "the FPS label left its bottom-left place; this test is vacuous";
        EXPECT_FLOAT_EQ(scene.Strip->GetLayoutX() - scene.Viewport->GetLayoutX(), kViewportInsetPx)
            << "the strip left the viewport's left inset";

        const float lowestBottom = scene.LabelTop() - kViewportInsetPx;
        const float gapAbove = scene.StripTop();
        const float gapBelow = viewportHeight - scene.StripBottom();
        if ((viewportHeight + height) * 0.5f <= lowestBottom)
            EXPECT_NEAR(gapAbove, gapBelow, kPositionTolerancePx) << "the strip is not centered on the viewport's height";
        else if (height <= lowestBottom - kViewportInsetPx)
            EXPECT_NEAR(scene.StripBottom(), lowestBottom, kPositionTolerancePx)
                << "the strip does not end one inset above the FPS label";
        else
            EXPECT_NEAR(gapAbove, kViewportInsetPx, kPositionTolerancePx) << "the strip does not pin at the top inset";
    }
}

} // namespace

TEST(SceneViewToolOverlayPlacement, ClearOfTheFpsLabelWithEightTools)
{
    ExpectClearOfTheFpsLabel(kDefaultToolCount);
}

TEST(SceneViewToolOverlayPlacement, ClearOfTheFpsLabelWithNineTools)
{
    ExpectClearOfTheFpsLabel(kDefaultToolCount + 1);
}

TEST(SceneViewToolOverlayPlacement, ClearOfTheFpsLabelWithTenTools)
{
    ExpectClearOfTheFpsLabel(kDefaultToolCount + 2);
}

TEST(SceneViewToolOverlayPlacement, PinsAtTheTopInsetInAViewportShorterThanTheStrip)
{
    ToolStripScene scene;
    if (!scene.Build(kShortViewportHeight, kDefaultToolCount, /*fpsLabelVisible=*/true))
    {
        if (scene.Fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << kNoDevice;
        FAIL() << scene.Fixture.Diagnostic;
    }
    ASSERT_GT(scene.Strip->GetLayoutHeight(), scene.Viewport->GetLayoutHeight())
        << "the strip fits the viewport; this test is vacuous";
    EXPECT_NEAR(scene.StripTop(), kViewportInsetPx, kPositionTolerancePx)
        << "the strip's first tools leave the viewport at the top";
}

TEST(SceneViewToolOverlayPlacement, CenteredWhenTheFpsLabelIsHidden)
{
    ToolStripScene scene;
    if (!scene.Build(ViewportHeightAt(kOwnerUiScale), kDefaultToolCount + 1, /*fpsLabelVisible=*/false))
    {
        if (scene.Fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << kNoDevice;
        FAIL() << scene.Fixture.Diagnostic;
    }
    const float viewportHeight = scene.Viewport->GetLayoutHeight();
    ASSERT_GT(scene.StripBottom(), scene.LabelTop() - kViewportInsetPx)
        << "the centered strip clears the label's place; this test is vacuous";
    EXPECT_NEAR(scene.StripTop(), viewportHeight - scene.StripBottom(), kPositionTolerancePx)
        << "the strip avoids a hidden FPS label";
}

TEST(SceneViewToolOverlayPlacement, KeepsTheDraggedPlace)
{
    ToolStripScene scene;
    if (!scene.Build(ViewportHeightAt(kOwnerUiScale), kDefaultToolCount + 2, /*fpsLabelVisible=*/true))
    {
        if (scene.Fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << kNoDevice;
        FAIL() << scene.Fixture.Diagnostic;
    }
    // The drag in SceneViewPanel sets left and top together.
    scene.Strip->Style()
        .Set(Style::PositionLeft, StyleLength::Px(kDraggedLeftPx))
        .Set(Style::PositionTop, StyleLength::Px(kDraggedTopPx));
    scene.Settle();
    EXPECT_FLOAT_EQ(scene.Strip->GetLayoutX() - scene.Viewport->GetLayoutX(), kDraggedLeftPx);
    EXPECT_FLOAT_EQ(scene.StripTop(), kDraggedTopPx) << "the strip left the place the user dragged it to";
}

TEST(SceneViewToolOverlayPlacementTests, ViewportOverlayClassHidesSceneOnlyToolbarsAndKeepsExtensionToolbar)
{
    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    fixture.ViewportW = kViewportWidth;
    fixture.ViewportH = ViewportHeightAt(kOwnerUiScale);
    fixture.ExtraSheets = {"Assets/UI/theme/scene-view.css", "Assets/UI/theme/views.css",
                           GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/Button.css",
                           "Assets/UI/panels/SceneViewPanel.css"};

    auto panel = std::make_unique<UIElement>();
    panel->AddClass("sceneview-panel");

    auto topToolbar = std::make_unique<UIElement>();
    topToolbar->SetId("SceneViewToolbar");
    topToolbar->AddClass("sceneview-toolbar");
    topToolbar->AddClass("sceneview-scene-only");
    auto topBtn = std::make_unique<UIElement>();
    topBtn->AddClass("scene-tool-btn");
    topToolbar->AddChild(std::move(topBtn));

    auto viewport = std::make_unique<UIElement>();
    viewport->AddClass("scene-viewport");
    auto* viewportRaw = viewport.get();
    auto strip = std::make_unique<SceneViewToolOverlay>();
    strip->SetId("SceneToolOverlay");
    strip->AddClass("scene-tool-overlay");
    strip->AddClass("sceneview-scene-only");
    auto stripBtn = std::make_unique<UIElement>();
    stripBtn->AddClass("scene-tool-btn");
    strip->AddChild(std::move(stripBtn));
    auto* stripRaw = strip.get();
    viewport->AddChild(std::move(strip));

    auto perfToolbar = std::make_unique<UIElement>();
    perfToolbar->SetId("ScenePerformanceBudgetToolbar");
    perfToolbar->AddClass("sceneview-toolbar");
    perfToolbar->AddClass("sceneview-bottom-toolbar");
    perfToolbar->AddClass("sceneview-scene-only");
    auto perfChild = std::make_unique<UIElement>();
    perfChild->Style().Set(Style::Height, StyleLength::Px(24.0f));
    perfToolbar->AddChild(std::move(perfChild));

    auto extToolbar = std::make_unique<UIElement>();
    extToolbar->SetId("SceneExtensionToolbar");
    extToolbar->AddClass("sceneview-toolbar");
    extToolbar->AddClass("sceneview-bottom-toolbar");
    auto extChild = std::make_unique<UIElement>();
    extChild->Style().Set(Style::Height, StyleLength::Px(24.0f));
    extToolbar->AddChild(std::move(extChild));

    auto* panelRaw = panel.get();
    auto* topRaw = topToolbar.get();
    auto* perfRaw = perfToolbar.get();
    auto* extRaw = extToolbar.get();

    panel->AddChild(std::move(topToolbar));
    panel->AddChild(std::move(viewport));
    panel->AddChild(std::move(perfToolbar));
    panel->AddChild(std::move(extToolbar));

    if (!fixture.Build(std::move(panel)))
    {
        if (fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << kNoDevice;
        FAIL() << fixture.Diagnostic;
    }
    auto settle = [&]() {
        for (int i = 0; i < kSettleFrames; ++i)
            fixture.Ui->Update(kFrameSeconds, /*interactive=*/true);
    };

    settle();
    const float initialViewportHeight = viewportRaw->GetLayoutHeight();
    ASSERT_GT(initialViewportHeight, 0.0f);
    EXPECT_NE(topRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_NE(stripRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_NE(perfRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_NE(extRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_GT(topRaw->GetLayoutHeight(), 0.0f);
    EXPECT_GT(stripRaw->GetLayoutHeight(), 0.0f);
    EXPECT_GT(perfRaw->GetLayoutHeight(), 0.0f);
    EXPECT_GT(extRaw->GetLayoutHeight(), 0.0f);

    panelRaw->AddClass("scene-extension-overlay-active");
    settle();
    EXPECT_EQ(topRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_EQ(stripRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_EQ(perfRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_NE(extRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_GT(extRaw->GetLayoutHeight(), 0.0f);
    EXPECT_GT(viewportRaw->GetLayoutHeight(), initialViewportHeight);

    panelRaw->RemoveClass("scene-extension-overlay-active");
    settle();
    EXPECT_NE(topRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_NE(stripRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_NE(perfRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_NE(extRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_GT(topRaw->GetLayoutHeight(), 0.0f);
    EXPECT_GT(stripRaw->GetLayoutHeight(), 0.0f);
    EXPECT_GT(perfRaw->GetLayoutHeight(), 0.0f);
    EXPECT_GT(extRaw->GetLayoutHeight(), 0.0f);
    EXPECT_FLOAT_EQ(viewportRaw->GetLayoutHeight(), initialViewportHeight);
}

TEST(SceneViewToolOverlayPlacementTests, HumanoidFloatingNavOverlayHidesSidebarExpandsImageAndFlipsHorizontal)
{
    const std::string humanoidIconsCss =
        (std::filesystem::path(GE_EDITOR_SOURCE_DIR).parent_path().parent_path() /
         "Packages/humanoid/Assets/Editor/UI/HumanoidIcons.css")
            .string();

    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    fixture.ViewportW = kViewportWidth;
    fixture.ViewportH = ViewportHeightAt(kOwnerUiScale);
    fixture.ExtraSheets = {"Assets/UI/theme/scene-view.css", "Assets/UI/theme/views.css",
                           GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/Button.css",
                           "Assets/UI/panels/SceneViewPanel.css", humanoidIconsCss};

    auto stage = std::make_unique<UIElement>();
    stage->SetId("HumanoidStage");
    stage->AddClass("humanoid-stage");
    stage->Style().Set(Style::Width, StyleLength::Percent(100.0f)).Set(Style::Height, StyleLength::Percent(100.0f));

    auto viewRow = std::make_unique<UIElement>();
    viewRow->AddClass("humanoid-view-row");

    auto sidebar = std::make_unique<UIElement>();
    sidebar->SetId("HumanoidSidebar");
    sidebar->AddClass("humanoid-sidebar");

    auto nav = std::make_unique<UIElement>();
    nav->SetId("HumanoidNavigation");
    nav->AddClass("humanoid-navigation");
    for (int i = 0; i < 12; ++i)
    {
        auto btn = std::make_unique<UIElement>();
        btn->AddClass("button");
        btn->AddClass("humanoid-page");
        nav->AddChild(std::move(btn));
    }

    auto image = std::make_unique<UIElement>();
    image->SetId("HImage");
    image->AddClass("humanoid-image");

    auto overlay = std::make_unique<SceneViewToolOverlay>();
    overlay->SetId("HumanoidNavOverlay");
    overlay->AddClass("scene-tool-overlay");
    overlay->AddClass("humanoid-nav-overlay");
    overlay->AddClass("hidden");

    auto* stageRaw = stage.get();
    auto* sidebarRaw = sidebar.get();
    auto* navRaw = nav.get();
    auto* imageRaw = image.get();
    auto* overlayRaw = overlay.get();

    sidebar->AddChild(std::move(nav));
    image->AddChild(std::move(overlay));
    viewRow->AddChild(std::move(sidebar));
    viewRow->AddChild(std::move(image));
    stage->AddChild(std::move(viewRow));

    if (!fixture.Build(std::move(stage)))
    {
        if (fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << kNoDevice;
        FAIL() << fixture.Diagnostic;
    }
    auto settle = [&]() {
        for (int i = 0; i < kSettleFrames; ++i)
            fixture.Ui->Update(kFrameSeconds, /*interactive=*/true);
    };

    settle();
    const float stageWidth = stageRaw->GetLayoutWidth();
    const float initialImageWidth = imageRaw->GetLayoutWidth();
    ASSERT_GT(stageWidth, 0.0f);
    ASSERT_GT(initialImageWidth, 0.0f);
    EXPECT_NE(sidebarRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_GT(sidebarRaw->GetLayoutWidth(), 0.0f);
    EXPECT_EQ(overlayRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_LT(initialImageWidth, stageWidth);

    // Switch to floating overlay mode
    sidebarRaw->AddClass("hidden");
    overlayRaw->RemoveClass("hidden");
    auto ownedNav = sidebarRaw->TakeChild(navRaw);
    overlayRaw->AddChild(std::move(ownedNav));
    settle();

    EXPECT_EQ(sidebarRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_NE(overlayRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_NEAR(overlayRaw->GetLayoutX() - imageRaw->GetLayoutX(), kViewportInsetPx, kPositionTolerancePx);
    EXPECT_GT(overlayRaw->GetLayoutHeight(), overlayRaw->GetLayoutWidth());
    EXPECT_GT(imageRaw->GetLayoutWidth(), initialImageWidth);

    // Flip to horizontal layout
    overlayRaw->AddClass("horizontal");
    settle();
    EXPECT_GT(overlayRaw->GetLayoutWidth(), overlayRaw->GetLayoutHeight());
}

TEST(SceneViewToolOverlayPlacementTests, HumanoidInspectorScrollsAndCentersActionButtons)
{
    const auto humanoidUiDir = std::filesystem::path(GE_EDITOR_SOURCE_DIR).parent_path().parent_path() /
                               "Packages/humanoid/Assets/Editor/UI";
    const auto humanoidUxml = humanoidUiDir / "Humanoid.uxml";
    const auto humanoidCss = (humanoidUiDir / "Humanoid.css").string();

    std::ifstream uxmlStream(humanoidUxml);
    ASSERT_TRUE(uxmlStream.is_open()) << humanoidUxml.string();
    std::ostringstream uxmlBuffer;
    uxmlBuffer << uxmlStream.rdbuf();
    const std::string uxml = uxmlBuffer.str();
    EXPECT_NE(uxml.find("<ScrollView id=\"HumanoidScroll\" class=\"inspector-scrollview\">"), std::string::npos);
    EXPECT_NE(uxml.find("<ScrollView id=\"HumanoidSidebarScroll\" class=\"inspector-scrollview\">"), std::string::npos);

    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    fixture.ViewportW = 420;
    fixture.ViewportH = 360;
    fixture.ExtraSheets = {"Assets/UI/theme/inspector.css",
                           GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/ScrollView.css",
                           GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/Button.css", humanoidCss};

    auto root = std::make_unique<UIElement>();
    root->AddClass("humanoid-root");
    root->Style().Set(Style::Width, StyleLength::Percent(100.0f)).Set(Style::Height, StyleLength::Percent(100.0f));

    auto workspace = std::make_unique<UIElement>();
    workspace->AddClass("humanoid-workspace");

    auto scrollWrap = std::make_unique<UIElement>();
    scrollWrap->AddClass("humanoid-scroll");

    auto scroll = std::make_unique<GameEngine::ScrollView>();
    scroll->SetId("HumanoidScroll");
    scroll->AddClass("inspector-scrollview");
    if (auto* hbar = scroll->GetHorizontalScrollbar())
        hbar->AddClass("inspector-scroll-horizontal-bar");

    auto fields = std::make_unique<UIElement>();
    fields->SetId("CharacterFields");
    fields->AddClass("humanoid-fields");
    fields->AddClass("inspector-panel");

    auto section = std::make_unique<UIElement>();
    section->AddClass("inspector-section");
    auto body = std::make_unique<UIElement>();
    body->AddClass("inspector-section-body");

    auto actionRow = std::make_unique<UIElement>();
    actionRow->AddClass("inspector-row");
    actionRow->AddClass("humanoid-template");

    auto labelCell = std::make_unique<UIElement>();
    labelCell->AddClass("inspector-label-cell");
    auto field = std::make_unique<UIElement>();
    field->AddClass("inspector-field");
    auto button = std::make_unique<GameEngine::Button>();
    button->AddClass("small");
    button->AddClass("secondary");
    button->SetText("Bind last sculpt to pose");

    auto* scrollRaw = scroll.get();
    auto* fieldsRaw = fields.get();
    auto* actionRowRaw = actionRow.get();
    auto* labelCellRaw = labelCell.get();
    auto* buttonRaw = button.get();

    field->AddChild(std::move(button));
    actionRow->AddChild(std::move(labelCell));
    actionRow->AddChild(std::move(field));
    body->AddChild(std::move(actionRow));

    for (int i = 0; i < 24; ++i)
    {
        auto spacer = std::make_unique<UIElement>();
        spacer->Style().Set(Style::Height, StyleLength::Px(32.0f)).Set(Style::FlexShrink, 0.0f);
        body->AddChild(std::move(spacer));
    }

    section->AddChild(std::move(body));
    fields->AddChild(std::move(section));
    scroll->AddContent(std::move(fields));
    scrollWrap->AddChild(std::move(scroll));
    workspace->AddChild(std::move(scrollWrap));
    root->AddChild(std::move(workspace));

    if (!fixture.Build(std::move(root)))
    {
        if (fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << kNoDevice;
        FAIL() << fixture.Diagnostic;
    }
    for (int i = 0; i < kSettleFrames; ++i)
        fixture.Ui->Update(kFrameSeconds, /*interactive=*/true);

    // Content is mounted inside ScrollView's inner viewport and scrolls vertically.
    EXPECT_EQ(fieldsRaw->GetParent(), scrollRaw->GetViewport());
    EXPECT_GT(scrollRaw->GetViewportHeight(), 0.0f);
    EXPECT_GT(scrollRaw->GetContentHeight(), scrollRaw->GetViewportHeight());
    scrollRaw->SetScrollY(200.0f);
    EXPECT_GT(scrollRaw->GetScrollY(), 0.0f);

    // Action row hides the empty label column and centers the full-width button.
    EXPECT_EQ(labelCellRaw->GetResolvedStyle().Layout.DisplayMode, GameEngine::DisplayMode::None);
    EXPECT_GT(buttonRaw->GetLayoutWidth(), actionRowRaw->GetLayoutWidth() * 0.9f);
    const float rowCenterX = actionRowRaw->GetLayoutX() + actionRowRaw->GetLayoutWidth() * 0.5f;
    const float buttonCenterX = buttonRaw->GetLayoutX() + buttonRaw->GetLayoutWidth() * 0.5f;
    EXPECT_NEAR(buttonCenterX, rowCenterX, kPositionTolerancePx);
}

TEST(SceneViewToolOverlayPlacementTests, HumanoidFaceSubtabsAreCompactTwoByFourWithIcons)
{
    const std::string humanoidIconsCss =
        (std::filesystem::path(GE_EDITOR_SOURCE_DIR).parent_path().parent_path() /
         "Packages/humanoid/Assets/Editor/UI/HumanoidIcons.css")
            .string();

    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    fixture.ViewportW = 400;
    fixture.ViewportH = 240;
    fixture.ExtraSheets = {GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/Button.css", humanoidIconsCss};

    auto grid = std::make_unique<UIElement>();
    grid->AddClass("humanoid-subtab-grid");
    grid->Style().Set(Style::Width, StyleLength::Px(400.0f));

    static constexpr const char* kTabs[] = {
        "Shape", "Precision", "Transform", "Sculpt", "Blend", "Features", "Expression", "Measure"};
    static constexpr const char* kIcons[] = {
        "humanoid-icon-tab-shape", "humanoid-icon-tab-precision", "humanoid-icon-tab-transform",
        "humanoid-icon-tab-sculpt", "humanoid-icon-tab-blend", "humanoid-icon-tab-features",
        "humanoid-icon-tab-expression", "humanoid-icon-tab-measure"};

    std::vector<GameEngine::Button*> buttons;
    std::vector<UIElement*> icons;
    for (int i = 0; i < 8; ++i)
    {
        auto btn = std::make_unique<GameEngine::Button>();
        btn->AddClass("segmented-button");
        btn->AddClass("humanoid-subtab-btn");
        btn->AddClass("humanoid-option-with-icon");
        if (i == 0)
            btn->AddClass("segmented-button-selected");
        auto icon = std::make_unique<UIElement>();
        icon->AddClass("humanoid-option-icon");
        icon->AddClass(kIcons[i]);
        icons.push_back(icon.get());
        btn->InsertChild(0, std::move(icon));
        btn->SetText(kTabs[i]);
        buttons.push_back(btn.get());
        grid->AddChild(std::move(btn));
    }

    if (!fixture.Build(std::move(grid)))
    {
        if (fixture.Diagnostic == kNoDevice)
            GTEST_SKIP() << kNoDevice;
        FAIL() << fixture.Diagnostic;
    }
    for (int i = 0; i < kSettleFrames; ++i)
        fixture.Ui->Update(kFrameSeconds, /*interactive=*/true);

    const float row0Y = buttons[0]->GetLayoutY();
    const float row1Y = buttons[4]->GetLayoutY();
    EXPECT_GT(row1Y, row0Y);
    for (int i = 0; i < 8; ++i)
    {
        EXPECT_NEAR(buttons[i]->GetLayoutHeight(), 22.0f, 1.0f);
        EXPECT_NEAR(buttons[i]->GetLayoutY(), i < 4 ? row0Y : row1Y, kPositionTolerancePx);
        EXPECT_NEAR(icons[i]->GetLayoutWidth(), 12.0f, 0.5f);
        EXPECT_NEAR(icons[i]->GetLayoutHeight(), 12.0f, 0.5f);
    }
}
