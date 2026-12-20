#include "InspectorLayoutFixture.h"

#include "UI/Parsers/XMLParser.h"
#include "UI/Registration/ElementRegistration.h"

#include <gtest/gtest.h>

TEST(TopToolbarColors, AccentModeLeavesRecordArtworkUntouched)
{
    using namespace GameEngine;

    UIRegistration::RegisterBuiltInControls();
    const auto layout = InspectorLayoutTesting::ReadEditorFile("Assets/UI/controls/EditorTopToolbar.uxml");
    std::unique_ptr<UIElement> toolbar;
    ASSERT_TRUE(UIParsing::XMLParser::ParseLayoutFromString(layout, toolbar, "EditorTopToolbar.uxml"));
    ASSERT_NE(toolbar, nullptr);
    auto* toolbarElement = toolbar.get();
    toolbarElement->AddClass("editor-top-toolbar");
    auto* save = toolbarElement->FindById("TopToolbarLeft1"_sid);
    auto* record = toolbarElement->FindById("TopToolbarRecord"_sid);
    auto* board = toolbarElement->FindById("TopToolbarPanel.LucAiCanvas"_sid);
    ASSERT_NE(board, nullptr);
    ASSERT_NE(save, nullptr);
    ASSERT_NE(record, nullptr);

    InspectorLayoutTesting::InspectorLayoutFixture fixture;
    fixture.ExtraSheets = {"Assets/UI/controls/EditorTopToolbar.css"};
    ASSERT_TRUE(fixture.Build(std::move(toolbar))) << fixture.Diagnostic;
    EXPECT_FLOAT_EQ(board->GetResolvedStyle().Visual.BackgroundImage.Saturation, 0);
    const auto defaultSave = save->GetResolvedStyle().Visual.BackgroundImage;
    const auto defaultRecord = record->GetResolvedStyle().Visual.BackgroundImage;

    toolbarElement->AddClass("toolbar-colored-icons");
    fixture.Ui->Update(1.0f / 60.0f, true);
    EXPECT_FLOAT_EQ(board->GetResolvedStyle().Visual.BackgroundImage.Saturation, 1);
    const auto& accentedSave = save->GetResolvedStyle().Visual.BackgroundImage;
    const auto& accentedRecord = record->GetResolvedStyle().Visual.BackgroundImage;
    const auto blue = toolbarElement->GetResolvedStyle().GetCustomColor("--menu-icon-blue"_sid);
    ASSERT_TRUE(blue.has_value());
    EXPECT_NE(defaultSave.Tint, *blue);
    EXPECT_EQ(accentedSave.Tint, *blue);
    EXPECT_EQ(accentedRecord.HasTint, defaultRecord.HasTint);
    EXPECT_EQ(accentedRecord.Tint, defaultRecord.Tint);
}
