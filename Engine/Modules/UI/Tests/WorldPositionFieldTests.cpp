#include <gtest/gtest.h>

#include "Input/KeyCodes.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/WorldPositionField.h"

#include <string>
#include <vector>

using namespace GameEngine;

namespace {

// A position 300 km out that a 32-bit float cannot hold: the float spacing there is 31 mm.
constexpr Mathematics::WorldPosition kFarPosition{300000.1234, -2.5, 299999.875};

std::vector<DoubleField*> AxisFields(WorldPositionField& field)
{
    std::vector<DoubleField*> axes;
    for (const auto& child : field.GetChildren())
    {
        if (auto* axis = dynamic_cast<DoubleField*>(child.get()))
            axes.push_back(axis);
    }
    return axes;
}

TextInput* FindEditor(UIElement& field)
{
    for (const auto& child : field.GetChildren())
    {
        if (auto* editor = dynamic_cast<TextInput*>(child.get()))
            return editor;
    }
    return nullptr;
}

} // namespace

// Each axis box holds the exact double of its axis.
TEST(WorldPositionFieldTests, EachAxisHoldsTheExactDouble)
{
    WorldPositionField field;
    field.SetValue(kFarPosition);
    const std::vector<DoubleField*> axes = AxisFields(field);
    ASSERT_EQ(axes.size(), 3u);
    EXPECT_EQ(axes[0]->GetValue(), kFarPosition.X);
    EXPECT_EQ(axes[1]->GetValue(), kFarPosition.Y);
    EXPECT_EQ(axes[2]->GetValue(), kFarPosition.Z);
}

// Typing into one axis commits the exact double of that axis and keeps the other axes.
TEST(WorldPositionFieldTests, ATypedAxisCommitsTheExactDoubleAndKeepsTheOtherAxes)
{
    WorldPositionField field;
    field.SetValue(kFarPosition);
    Mathematics::WorldPosition committed{};
    int commits = 0;
    field.SetOnValueChanged([&](const Mathematics::WorldPosition& value) {
        committed = value;
        ++commits;
    });

    DoubleField* y = AxisFields(field)[1];
    y->OnFocusChanged(true);
    TextInput* editor = FindEditor(*y);
    ASSERT_NE(editor, nullptr);
    editor->OnKey(Input::kKeyCode_End, 0, nullptr);
    while (!editor->GetValue().empty())
        editor->OnKey(Input::kKeyCode_Backspace, 0, nullptr);
    for (const char c : std::string("300001.0635854117"))
        editor->OnChar(static_cast<unsigned int>(c));
    y->OnFocusChanged(false);

    const Mathematics::WorldPosition expected{kFarPosition.X, 300001.0635854117, kFarPosition.Z};
    EXPECT_EQ(commits, 1);
    EXPECT_EQ(committed, expected);
    EXPECT_EQ(field.GetValue(), expected);
}
