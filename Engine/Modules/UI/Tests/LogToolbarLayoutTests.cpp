#include "Core/ApplicationPaths.h"
#include "IsolatedUIFixture.h"

#include "UI/Controls/Button.h"
#include "UI/Controls/SearchFieldWithFilter.h"
#include "UI/Controls/TextField.h"
#include "UI/UIElement.h"

#include <gtest/gtest.h>

#include <cmath>
#include <fstream>
#include <sstream>
#include <string>

namespace
{
std::string ReadLogToolbarAsset(const char* relative)
{
    const auto path = GameEngine::ApplicationPaths::GetExecutableDirectory() / "Assets/UI" / relative;
    std::ifstream input(path, std::ios::binary);
    std::ostringstream text;
    text << input.rdbuf();
    return text.str();
}

std::string ReadLogToolbarSheet(const char* relative)
{
    std::string text = ReadLogToolbarAsset(relative);
    EXPECT_FALSE(text.empty()) << "shipped stylesheet not staged next to the test exe: " << relative;
    return text;
}

std::string ReadLogPanelMarkup()
{
    std::string markup = ReadLogToolbarAsset("panels/LogPanel/LogPanel.uxml");
    EXPECT_FALSE(markup.empty()) << "shipped Log panel markup is not staged next to the test exe";
    return markup;
}

std::string LogToolbarStyle(int panelWidthPx)
{
    std::string css;
    for (const char* sheet : {"theme/tokens.css", "controls/Button.css", "theme/widgets.css", "theme/views.css",
                              "panels/LogPanel/LogPanel.css"})
        css += ReadLogToolbarSheet(sheet) + '\n';
    css += ".log-panel { width: " + std::to_string(panelWidthPx) + "px; height: 240px; }\n";
    return css;
}

GameEngine::SearchFieldWithFilter* AddLogSearch(GameEngine::UITesting::IsolatedUIFixture& fixture)
{
    using namespace GameEngine;
    auto ownedSearch = std::make_unique<SearchFieldWithFilter>();
    auto* search = ownedSearch.get();
    search->SetId("search");
    search->AddClass("panel-search-bar");
    search->AddClass("log-search-bar");
    fixture.Element("LogSearchHost")->AddChild(std::move(ownedSearch));
    search->SetFilterOptions({{"all", "All fields"}, {"message", "Message"}});
    search->AddClass("active");
    search->GetField()->AddClass("panel-search-field");
    search->GetSearchIcon()->AddClass("panel-search-icon");
    search->GetFilter()->AddClass("panel-search-filter");
    search->GetClearButton()->AddClass("panel-search-clear");
    search->GetFilter()->SetId("filter");
    search->GetSearchIcon()->SetId("search-icon");
    return search;
}

GameEngine::UITesting::PhysicalRect RectOf(const GameEngine::UIElement& element)
{
    return {element.GetLayoutX(), element.GetLayoutY(), element.GetLayoutWidth(), element.GetLayoutHeight()};
}

float CenterY(const GameEngine::UITesting::PhysicalRect& rect)
{
    return rect.Y + rect.H * 0.5f;
}

const GameEngine::UIElement* FindActionGlyph(const GameEngine::UIElement& button)
{
    for (const auto& child : button.GetChildren())
    {
        if (child && child->HasClass("button-glyph"))
            return child.get();
    }
    return nullptr;
}
} // namespace

TEST(LogToolbarLayout, NarrowSearchKeepsItsFilterAndSearchIconInsideTheRow)
{
    using namespace GameEngine;
    UITesting::IsolatedUIFixture fixture;
    const std::string markup = ReadLogPanelMarkup();
    ASSERT_FALSE(markup.empty());
    const bool built = fixture.Build(1.0f, markup, LogToolbarStyle(540));
    if (!fixture.DeviceAvailable())
        GTEST_SKIP() << fixture.Diagnostic();
    ASSERT_TRUE(built) << fixture.Diagnostic();
    AddLogSearch(fixture);
    fixture.Settle();

    const UIElement* toolbar = fixture.Element("LogFilterError")->GetParent()->GetParent();
    ASSERT_NE(toolbar, nullptr);
    const auto row = RectOf(*toolbar);
    const auto host = fixture.BorderBox("LogSearchHost");
    const auto field = fixture.BorderBox("search");
    const auto filter = fixture.BorderBox("filter");
    const auto icon = fixture.BorderBox("search-icon");
    EXPECT_GE(field.W, 160.0f);
    EXPECT_LT(field.W, 320.0f) << "the fixture must exercise the narrowed search";
    EXPECT_GE(field.X, host.X - 0.01f);
    EXPECT_LE(field.X + field.W, host.X + host.W + 0.01f);
    EXPECT_LE(field.X + field.W, row.X + row.W + 0.01f);
    EXPECT_GE(filter.X, field.X - 0.01f);
    EXPECT_LE(filter.X + filter.W, field.X + field.W + 0.01f);
    EXPECT_GE(icon.X, filter.X + filter.W);
    EXPECT_LE(icon.X + icon.W, field.X + field.W + 0.01f);
    EXPECT_LE(icon.X + icon.W, row.X + row.W + 0.01f);
}

TEST(LogToolbarLayout, ActionGlyphsAreCenteredAndFollowTheToolbarOrder)
{
    using namespace GameEngine;
    UITesting::IsolatedUIFixture fixture;
    const std::string markup = ReadLogPanelMarkup();
    ASSERT_FALSE(markup.empty());
    const bool built = fixture.Build(1.0f, markup, LogToolbarStyle(1400));
    if (!fixture.DeviceAvailable())
        GTEST_SKIP() << fixture.Diagnostic();
    ASSERT_TRUE(built) << fixture.Diagnostic();

    struct ActionExpectation
    {
        const char* ButtonId;
        const char* GlyphClass;
    };
    constexpr ActionExpectation actions[] = {
        {"LogClear", "button-glyph-clear"},
        {"LogPause", "button-glyph-pause"},
        {"LogCopyAll", "button-glyph-copy"},
    };
    float rowCenterY = 0.0f;
    bool firstAction = true;
    UITesting::PhysicalRect previous{};
    for (const ActionExpectation& expected : actions)
    {
        UIElement* button = fixture.Element(expected.ButtonId);
        ASSERT_NE(button, nullptr) << expected.ButtonId;
        const auto buttonRect = RectOf(*button);
        const GameEngine::UITesting::PhysicalRect current{buttonRect.X, buttonRect.Y, buttonRect.W, buttonRect.H};
        if (firstAction)
        {
            rowCenterY = CenterY(current);
            firstAction = false;
        }
        else
            EXPECT_LE(previous.X + previous.W, current.X + 0.01f) << expected.ButtonId << " overlaps its neighbour";
        previous = current;
        EXPECT_NEAR(CenterY(current), rowCenterY, 0.5f);

        const UIElement* glyph = FindActionGlyph(*button);
        ASSERT_NE(glyph, nullptr) << expected.ButtonId << " has no action glyph";
        EXPECT_TRUE(glyph->HasClass(expected.GlyphClass)) << expected.ButtonId << " carries the wrong action glyph";
        const auto glyphRect = RectOf(*glyph);
        EXPECT_FLOAT_EQ(glyphRect.W, 14.0f);
        EXPECT_FLOAT_EQ(glyphRect.H, 14.0f);
        EXPECT_NEAR(CenterY(glyphRect), CenterY(current), 0.05f)
            << expected.ButtonId << " glyph is not centered on its button";
        EXPECT_GE(glyphRect.X, current.X);
        EXPECT_LE(glyphRect.X + glyphRect.W, current.X + current.W + 0.01f);
    }
}

TEST(LogToolbarLayout, MinimumSearchWidthLeavesSpaceForTheTextCaret)
{
    using namespace GameEngine;
    UITesting::IsolatedUIFixture fixture;
    const std::string markup = ReadLogPanelMarkup();
    ASSERT_FALSE(markup.empty());
    const bool built = fixture.Build(1.0f, markup, LogToolbarStyle(700) + R"(
.log-search-host { flex-grow: 0; flex-basis: 160px; width: 160px; }
)");
    if (!fixture.DeviceAvailable())
        GTEST_SKIP() << fixture.Diagnostic();
    ASSERT_TRUE(built) << fixture.Diagnostic();
    auto* search = AddLogSearch(fixture);
    fixture.Settle();

    TextInput* input = nullptr;
    for (const auto& child : search->GetField()->GetChildren())
    {
        if (auto* textInput = dynamic_cast<TextInput*>(child.get()))
        {
            input = textInput;
            break;
        }
    }
    ASSERT_NE(input, nullptr);
    const auto& padding = input->GetResolvedStyle().Layout.Padding;
    const auto field = fixture.BorderBox("search");
    EXPECT_NEAR(field.W, 160.0f, 0.05f) << "the fixture pins the search host to the control's minimum width";
    EXPECT_GE(input->GetLayoutWidth() - padding.Left - padding.Right, 1.0f)
        << "The text caret needs content space after both input and trailing-control padding";
    const auto filter = fixture.BorderBox("filter");
    const auto icon = fixture.BorderBox("search-icon");
    EXPECT_GE(filter.X, field.X - 0.01f);
    EXPECT_LE(filter.X + filter.W, field.X + field.W + 0.01f);
    EXPECT_GE(icon.X, filter.X + filter.W);
    EXPECT_LE(icon.X + icon.W, field.X + field.W + 0.01f);
}

TEST(LogToolbarLayout, CompactRowWrapsSearchInsteadOfClippingItsControls)
{
    using namespace GameEngine;
    UITesting::IsolatedUIFixture fixture;
    const std::string markup = ReadLogPanelMarkup();
    ASSERT_FALSE(markup.empty());
    const bool built = fixture.Build(1.0f, markup, LogToolbarStyle(520));
    if (!fixture.DeviceAvailable())
        GTEST_SKIP() << fixture.Diagnostic();
    ASSERT_TRUE(built) << fixture.Diagnostic();
    AddLogSearch(fixture);
    fixture.Settle();

    UIElement* filters = fixture.Element("LogFilterError")->GetParent();
    UIElement* toolbar = filters->GetParent();
    UIElement* actions = fixture.Element("LogClear")->GetParent();
    UIElement* toolbarEnd = actions->GetParent();
    ASSERT_NE(toolbarEnd, nullptr);
    const auto row = RectOf(*toolbar);
    const auto filtersRect = RectOf(*filters);
    const auto endRect = RectOf(*toolbarEnd);
    const auto search = fixture.BorderBox("search");
    const auto clear = fixture.BorderBox("LogClear");
    const auto filter = fixture.BorderBox("filter");
    const auto icon = fixture.BorderBox("search-icon");
    EXPECT_GE(endRect.Y, filtersRect.Y + filtersRect.H)
        << "the compact toolbar wraps its actions and search below the filters";
    EXPECT_GE(search.Y, filtersRect.Y + filtersRect.H);
    EXPECT_NEAR(CenterY(search), CenterY(clear), 0.5f) << "the actions and search wrap together";
    EXPECT_GE(search.X, row.X - 0.01f);
    EXPECT_LE(search.X + search.W, row.X + row.W + 0.01f);
    EXPECT_GE(filter.X, search.X - 0.01f);
    EXPECT_LE(filter.X + filter.W, search.X + search.W + 0.01f);
    EXPECT_GE(icon.X, filter.X + filter.W);
    EXPECT_LE(icon.X + icon.W, search.X + search.W + 0.01f);
}

TEST(LogToolbarLayout, MediumCompactRowShrinksSearchBeforeWrapping)
{
    using namespace GameEngine;
    UITesting::IsolatedUIFixture fixture;
    const std::string markup = ReadLogPanelMarkup();
    ASSERT_FALSE(markup.empty());
    const bool built = fixture.Build(1.0f, markup, LogToolbarStyle(548));
    if (!fixture.DeviceAvailable())
        GTEST_SKIP() << fixture.Diagnostic();
    ASSERT_TRUE(built) << fixture.Diagnostic();
    AddLogSearch(fixture);
    fixture.Settle();

    const UIElement* filters = fixture.Element("LogFilterError")->GetParent();
    const UIElement* actions = fixture.Element("LogClear")->GetParent();
    const auto filtersRect = RectOf(*filters);
    const auto endRect = RectOf(*actions->GetParent());
    const auto search = fixture.BorderBox("search");
    const auto clear = fixture.BorderBox("LogClear");
    EXPECT_GE(endRect.Y, filtersRect.Y + filtersRect.H)
        << "the toolbar has wrapped its actions and search onto the second row";
    EXPECT_NEAR(CenterY(search), CenterY(clear), 0.5f)
        << "the search shrinks on the actions' row before it wraps onto a row of its own";
    EXPECT_GE(search.W, 160.0f);
    EXPECT_LT(search.W, 320.0f) << "the search is below its maximum width and still beside the actions";
}

TEST(LogToolbarLayout, WideToolbarKeepsEveryControlOnOneRow)
{
    using namespace GameEngine;
    UITesting::IsolatedUIFixture fixture;
    const std::string markup = ReadLogPanelMarkup();
    ASSERT_FALSE(markup.empty());
    const bool built = fixture.Build(1.0f, markup, LogToolbarStyle(1400));
    if (!fixture.DeviceAvailable())
        GTEST_SKIP() << fixture.Diagnostic();
    ASSERT_TRUE(built) << fixture.Diagnostic();
    AddLogSearch(fixture);
    fixture.Settle();

    const UIElement* toolbar = fixture.Element("LogFilterError")->GetParent()->GetParent();
    ASSERT_NE(toolbar, nullptr);
    const auto row = RectOf(*toolbar);
    const auto clear = fixture.BorderBox("LogClear");
    EXPECT_GE(row.H, 32.0f);
    EXPECT_LT(row.H, 50.0f) << "a wide toolbar is one control row; every wrapped toolbar is at least two rows";
    for (const char* id : {"LogFilterError", "LogFilterWarning", "LogFilterInfo", "LogFilterDebug", "LogChannels",
                           "LogClear", "LogPause", "LogCopyAll"})
    {
        const auto rect = fixture.BorderBox(id);
        EXPECT_GT(rect.W, 0.0f) << id;
        EXPECT_NEAR(CenterY(rect), CenterY(clear), 0.5f) << id << " does not share the toolbar row";
        EXPECT_GE(rect.X, row.X - 0.01f) << id;
        EXPECT_LE(rect.X + rect.W, row.X + row.W + 0.01f) << id;
    }
    const auto search = fixture.BorderBox("search");
    EXPECT_NEAR(CenterY(search), CenterY(clear), 0.5f) << "the search shares the toolbar row";
    EXPECT_GE(search.X, row.X - 0.01f);
    EXPECT_LE(search.X + search.W, row.X + row.W + 0.01f);
    EXPECT_NEAR(search.W, 320.0f, 0.05f) << "a wide toolbar lets the search grow to its maximum width";
}
