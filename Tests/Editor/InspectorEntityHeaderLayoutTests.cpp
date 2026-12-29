#include "InspectorLayoutFixture.h"
#include "Inspectors/InspectorUIHelpers.h"

#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Parsers/XMLParser.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/StyleProperties.h"
#include "UI/UIElement.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

TEST(InspectorEntityHeaderLayout, HistoryButtonsShareOneRowAndKeepTheHeaderCompact)
{
    auto root = std::make_unique<GameEngine::UIElement>();
    root->AddClass("inspector-top");
    auto header = std::make_unique<GameEngine::UIElement>();
    header->AddClass("inspector-header-container");
    header->AddClass("inspector-entity-header");
    GameEngine::UIElement* headerView = header.get();

    auto icon = std::make_unique<GameEngine::UIElement>();
    icon->AddClass("inspector-hierarchy-entity-icon");
    header->AddChild(std::move(icon));
    auto name = std::make_unique<GameEngine::Label>();
    name->AddClass("inspector-header");
    name->AddClass("inspector-entity-title");
    name->SetText("Directional Light");
    auto* nameView = name.get();
    header->AddChild(std::move(name));

    GameEngine::UIRegistration::RegisterBuiltInControls();
    const std::string layout = InspectorLayoutTesting::ReadEditorFile(
        "Assets/UI/inspectors/EntityHeader/EntityHeader.uxml");
    ASSERT_FALSE(layout.empty());
    std::unique_ptr<GameEngine::UIElement> trailing;
    ASSERT_TRUE(GameEngine::UIParsing::XMLParser::ParseLayoutFromString(layout, trailing, "EntityHeader.uxml"));
    ASSERT_NE(trailing, nullptr);
    auto* back = dynamic_cast<GameEngine::Button*>(trailing->FindById(GameEngine::HashStringId("inspector-history-back")));
    auto* forward = dynamic_cast<GameEngine::Button*>(trailing->FindById(GameEngine::HashStringId("inspector-history-forward")));
    ASSERT_NE(back, nullptr);
    ASSERT_NE(forward, nullptr);
    auto toggle = std::make_unique<GameEngine::UIElement>();
    toggle->AddClass("inspector-header-toggle-placeholder");
    auto* toggleView = toggle.get();
    trailing->AddChild(std::move(toggle));
    header->AddChild(std::move(trailing));
    root->AddChild(std::move(header));

    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    fixture.ExtraSheets.push_back(GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/Button.css");
    if (!fixture.Build(std::move(root)))
        GTEST_SKIP() << fixture.Diagnostic;

    constexpr float kMinimumButtonHeight = 26.0f;
    constexpr float kMaximumHeaderHeight = 48.0f;
    constexpr float kLayoutTolerance = 1.0f / 64.0f;
    ASSERT_GE(back->GetLayoutHeight(), kMinimumButtonHeight);
    ASSERT_GE(forward->GetLayoutHeight(), kMinimumButtonHeight);
    EXPECT_NEAR(back->GetLayoutY(), forward->GetLayoutY(), kLayoutTolerance);
    EXPECT_GE(forward->GetLayoutX(), back->GetLayoutX() + back->GetLayoutWidth() - kLayoutTolerance);
    EXPECT_LE(headerView->GetLayoutHeight(), kMaximumHeaderHeight);

    fixture.SolveAtWidth(247);
    EXPECT_GE(nameView->GetLayoutWidth(), 120.0f);
    EXPECT_GE(back->GetLayoutY(), nameView->GetLayoutY() + nameView->GetLayoutHeight());
    EXPECT_NEAR(back->GetLayoutY(), forward->GetLayoutY(), kLayoutTolerance);
    EXPECT_GE(toggleView->GetLayoutX(), forward->GetLayoutX() + forward->GetLayoutWidth());
    EXPECT_LE(toggleView->GetLayoutX() + toggleView->GetLayoutWidth(), fixture.ViewportW);
    EXPECT_LE(toggleView->GetLayoutY() + toggleView->GetLayoutHeight(),
              headerView->GetLayoutY() + headerView->GetLayoutHeight());

    fixture.SolveAtWidth(800);
    EXPECT_LE(headerView->GetLayoutHeight(), kMaximumHeaderHeight);
}

TEST(InspectorEntityHeaderLayout, TagLabelsShareTheEntityNameInsetInANarrowInspector)
{
    GameEngine::UIRegistration::RegisterBuiltInControls();
    auto root = std::make_unique<GameEngine::UIElement>();
    auto header = std::make_unique<GameEngine::UIElement>();
    header->AddClass("inspector-header-container");
    auto icon = std::make_unique<GameEngine::UIElement>();
    icon->Style().Set(GameEngine::Style::Width, GameEngine::StyleLength::Px(32));
    header->AddChild(std::move(icon));
    auto name = std::make_unique<GameEngine::Label>();
    name->AddClass("inspector-header");
    auto* nameView = name.get();
    header->AddChild(std::move(name));
    root->AddChild(std::move(header));
    const auto layout = InspectorLayoutTesting::ReadEditorFile("Assets/UI/inspectors/EntityHeader/EntityTagsRow.uxml");
    std::unique_ptr<GameEngine::UIElement> row;
    ASSERT_TRUE(GameEngine::UIParsing::XMLParser::ParseLayoutFromString(layout, row, "EntityTagsRow.uxml"));
    ASSERT_NE(row, nullptr);
    auto tag = std::make_unique<GameEngine::Label>();
    tag->AddClass("gameplay-tag-pill");
    tag->SetText("Environment.Outdoor");
    auto* tagView = tag.get();
    row->AddChild(std::move(tag));
    root->AddChild(std::move(row));
    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    fixture.ViewportW = 260;
    if (!fixture.Build(std::move(root)))
        GTEST_SKIP() << fixture.Diagnostic;
    EXPECT_FLOAT_EQ(nameView->GetLayoutX(), tagView->GetLayoutX());
    EXPECT_GT(tagView->GetLayoutWidth(), 0.0f);
    EXPECT_LE(tagView->GetLayoutX() + tagView->GetLayoutWidth(), fixture.ViewportW);
}

TEST(InspectorEntityHeaderLayout, EmptyMessageCentersInTheRemainingSpaceBelowTags)
{
    auto scroll = std::make_unique<GameEngine::ScrollView>();
    scroll->AddClass("inspector-scrollview");
    scroll->Style().Set(GameEngine::Style::Height, GameEngine::StyleLength::Px(260));
    auto* viewport = scroll->GetClipViewport();
    auto* content = scroll->GetViewport();
    content->AddClass("inspector-scroll-content");
    content->Style().Set(GameEngine::Style::FlexGrow, 1.0f);
    auto tags = std::make_unique<GameEngine::Label>();
    tags->SetText("+ Tag");
    auto* tagView = tags.get();
    content->AddChild(std::move(tags));
    auto hint = std::make_unique<GameEngine::Label>();
    hint->AddClass("inspector-empty-components-message");
    hint->SetText("(No visible components)");
    auto* message = hint.get();
    content->AddChild(std::move(hint));
    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    if (!fixture.Build(std::move(scroll)))
        GTEST_SKIP() << fixture.Diagnostic;
    const float top = tagView->GetLayoutY() + tagView->GetLayoutHeight();
    const float bottom = viewport->GetLayoutY() + viewport->GetLayoutHeight() - 8.0f;
    ASSERT_GT(bottom - top, message->GetLayoutHeight());
    EXPECT_NEAR(message->GetLayoutY() + message->GetLayoutHeight() / 2, (top + bottom) / 2, 1.0f);
    EXPECT_NEAR(message->GetLayoutX() + message->GetLayoutWidth() / 2,
                viewport->GetLayoutX() + viewport->GetLayoutWidth() / 2, 1.0f);
}

TEST(InspectorEntityHeaderLayout, ActionButtonRowWrapsInANarrowInspector)
{
    GameEngine::UIRegistration::RegisterBuiltInControls();
    auto root = std::make_unique<GameEngine::UIElement>();
    auto section = std::make_unique<GameEngine::UIElement>();
    section->AddClass("inspector-section");
    auto body = std::make_unique<GameEngine::UIElement>();
    body->AddClass("inspector-section-body");
    auto* bodyView = body.get();
    section->AddChild(std::move(body));
    root->AddChild(std::move(section));

    GameEngine::UIElement* buttonRow = GameEngine::InspectorUI::AddActionButtonRow(
        bodyView, "Generate Spectrum",
        {
            {"Pierson-Moskowitz", "", {}},
            {"JONSWAP", "", {}},
            {"Phillips", "", {}},
            {"Reset", "", {}},
        });
    ASSERT_NE(buttonRow, nullptr);

    std::vector<GameEngine::Button*> buttons;
    for (const auto& child : buttonRow->GetChildren())
    {
        if (auto* btn = dynamic_cast<GameEngine::Button*>(child.get()))
            buttons.push_back(btn);
    }
    ASSERT_EQ(buttons.size(), 4u);

    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    fixture.ViewportW = 260;
    fixture.ExtraSheets.push_back(GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/Button.css");
    if (!fixture.Build(std::move(root)))
        GTEST_SKIP() << fixture.Diagnostic;

    float minY = std::numeric_limits<float>::max();
    float maxY = std::numeric_limits<float>::lowest();
    for (GameEngine::Button* btn : buttons)
    {
        EXPECT_LE(btn->GetLayoutX() + btn->GetLayoutWidth(), fixture.ViewportW + 0.5f)
            << "button '" << btn->GetText() << "' overflowed the narrow inspector";
        minY = std::min(minY, btn->GetLayoutY());
        maxY = std::max(maxY, btn->GetLayoutY());
    }
    EXPECT_GT(maxY - minY, 10.0f) << "the four Generate Spectrum buttons did not wrap onto multiple rows";
}
