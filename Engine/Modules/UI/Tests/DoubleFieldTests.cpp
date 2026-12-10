#include <gtest/gtest.h>

#include "Input/KeyCodes.h"
#include "UI/Controls/DoubleField.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/TextField.h"

#include <string>

using namespace GameEngine;

namespace {

// A world position 300 km out that a 32-bit float cannot hold: the float spacing there is 31 mm.
constexpr double kFarPosition = 300000.1234;

TextInput* FindEditor(UIElement& field)
{
    for (const auto& child : field.GetChildren())
    {
        if (auto* editor = dynamic_cast<TextInput*>(child.get()))
            return editor;
    }
    return nullptr;
}

std::string ShownText(UIElement& field)
{
    TextInput* editor = FindEditor(field);
    return editor ? editor->GetValue() : std::string();
}

} // namespace

TEST(DoubleFieldTests, EditingShowsTheExactDouble)
{
    DoubleField field;
    field.SetValueWithoutNotify(kFarPosition);
    field.OnFocusChanged(true);
    EXPECT_EQ(ShownText(field), "300000.1234");
    field.OnFocusChanged(false);
    EXPECT_EQ(field.GetValue(), kFarPosition);
}

TEST(DoubleFieldTests, TypedTextCommitsWithoutRoundingToFloat)
{
    DoubleField field;
    field.OnFocusChanged(true);
    TextInput* editor = FindEditor(field);
    ASSERT_NE(editor, nullptr);
    editor->OnKey(Input::kKeyCode_End, 0, nullptr);
    while (!editor->GetValue().empty())
        editor->OnKey(Input::kKeyCode_Backspace, 0, nullptr);
    for (const char c : std::string("300000.1234"))
        editor->OnChar(static_cast<unsigned int>(c));
    field.OnFocusChanged(false);
    EXPECT_EQ(field.GetValue(), kFarPosition);
    EXPECT_NE(static_cast<double>(static_cast<float>(kFarPosition)), kFarPosition);
}

TEST(DoubleFieldTests, ParsingKeepsTheDouble)
{
    double parsed = 0.0;
    ASSERT_TRUE(DoubleField::TryParseFloat("300000.1234", parsed));
    EXPECT_EQ(parsed, kFarPosition);
    ASSERT_TRUE(DoubleField::TryParseFloat("300.0001234k", parsed));
    EXPECT_NEAR(parsed, kFarPosition, 1e-6);
}

// The display form shows the significant digits of the field's type: 15 for a double, 7 for a float.
TEST(DoubleFieldTests, DisplayShowsFifteenSignificantDigits)
{
    EXPECT_EQ(FormatFixedAdaptive(kFarPosition), "300000.1234");
    EXPECT_EQ(FormatFixedAdaptive(static_cast<float>(kFarPosition)), "300000.1");
    EXPECT_EQ(FormatFixedAdaptive(static_cast<double>(0.1f)), "0.1");
}

// The inspector and settings value-box rules select this class, so a double row looks like a float row.
TEST(DoubleFieldTests, TheEditorHasTheValueBoxClass)
{
    DoubleField field;
    TextInput* editor = FindEditor(field);
    ASSERT_NE(editor, nullptr);
    EXPECT_TRUE(editor->HasClass("float-field-input"));
}
