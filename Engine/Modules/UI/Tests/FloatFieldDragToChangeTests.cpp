#include <gtest/gtest.h>

#include "UI/Controls/FloatField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Vector3Field.h"
#include "UI/UIEvents.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"

using namespace GameEngine;

namespace {

void Send(UIElement& el, EventId id, float x, int button = 0, int mods = 0)
{
    UIEvent e{};
    e.Id = id;
    e.X = x;
    e.Button = button;
    e.Mods = mods;
    e.ButtonDown = id == kEventMouseDown || id == kEventMouseMove;
    e.Target = &el;
    e.CurrentTarget = &el;
    el.DispatchEvent(e);
}

TextInput* FindEditor(FloatField& field)
{
    for (const auto& child : field.GetChildren())
    {
        if (auto* editor = dynamic_cast<TextInput*>(child.get()))
            return editor;
    }
    return nullptr;
}

template <typename T>
T* FindChildByClass(UIElement& root, const char* className)
{
    if (root.HasClass(className))
        return dynamic_cast<T*>(&root);
    for (const auto& child : root.GetChildren())
    {
        if (!child)
            continue;
        if (T* found = FindChildByClass<T>(*child, className))
            return found;
    }
    return nullptr;
}

void Scrub(UIElement& el, float startX, float endX)
{
    Send(el, kEventMouseDown, startX);
    Send(el, kEventMouseMove, endX);
    Send(el, kEventMouseUp, endX);
}

} // namespace

TEST(FloatFieldDragToChangeTests, DisabledByDefault)
{
    FloatField field;
    EXPECT_FALSE(field.IsDragToChangeEnabled());
    EXPECT_FALSE(field.HasClass("float-field-drag-to-change"));

    TextInput* editor = FindEditor(field);
    ASSERT_NE(editor, nullptr);
    field.SetValue(1.0f);
    Scrub(*editor, 100.0f, 140.0f);
    EXPECT_FLOAT_EQ(field.GetValue(), 1.0f);
}

TEST(FloatFieldDragToChangeTests, DragPastThresholdScrubsValue)
{
    FloatField field;
    field.EnableDragToChange();
    field.EnableDragToChange();
    EXPECT_TRUE(field.IsDragToChangeEnabled());
    EXPECT_TRUE(field.HasClass("float-field-drag-to-change"));

    int changing = 0;
    int changed = 0;
    field.SetOnValueChanging([&](const float&) { ++changing; });
    field.SetOnValueChanged([&](const float&) { ++changed; });

    TextInput* editor = FindEditor(field);
    ASSERT_NE(editor, nullptr);
    field.SetValue(1.0f);
    Scrub(*editor, 100.0f, 120.0f);

    EXPECT_FLOAT_EQ(field.GetValue(), 1.6f);
    EXPECT_GE(changing, 1);
    EXPECT_EQ(changed, 1);
}

TEST(FloatFieldDragToChangeTests, ClickWithoutDragDoesNotChangeValue)
{
    FloatField field;
    field.EnableDragToChange();
    field.SetValue(2.5f);

    TextInput* editor = FindEditor(field);
    ASSERT_NE(editor, nullptr);
    Send(*editor, kEventMouseDown, 50.0f);
    Send(*editor, kEventMouseMove, 52.0f);
    Send(*editor, kEventMouseUp, 52.0f);
    EXPECT_FLOAT_EQ(field.GetValue(), 2.5f);
}

TEST(FloatFieldDragToChangeTests, RightMouseDragDoesNotScrubOrCapture)
{
    FloatField field;
    field.EnableDragToChange();
    field.SetValue(1.0f);

    TextInput* editor = FindEditor(field);
    ASSERT_NE(editor, nullptr);

    UIEvent down{};
    down.Id = kEventMouseDown;
    down.X = 100.0f;
    down.Button = Input::kMouseButton_Right;
    down.Target = editor;
    down.CurrentTarget = editor;
    editor->DispatchEvent(down);
    EXPECT_FALSE(down.Handled);
    EXPECT_EQ(down.CaptureRequested, nullptr);

    Send(*editor, kEventMouseMove, 140.0f, Input::kMouseButton_Right);
    Send(*editor, kEventMouseUp, 140.0f, Input::kMouseButton_Right);
    EXPECT_FLOAT_EQ(field.GetValue(), 1.0f);
}

TEST(Vector3FieldLabelDragTests, InspectorLabelsScrubByDefault)
{
    Vector3Field field;
    EXPECT_TRUE(field.IsLabelDragEnabled());

    auto* xLabel = FindChildByClass<Label>(field, "vector3-label-x");
    auto* xField = FindChildByClass<FloatField>(field, "vector3-component-x");
    ASSERT_NE(xLabel, nullptr);
    ASSERT_NE(xField, nullptr);
    EXPECT_TRUE(xLabel->HasClass("draggable-label"));
    EXPECT_FALSE(xField->IsDragToChangeEnabled());

    field.SetValue({1.0f, 2.0f, 3.0f});
    Scrub(*xLabel, 10.0f, 30.0f);
    EXPECT_FLOAT_EQ(field.GetValue().x, 3.0f);
    EXPECT_FLOAT_EQ(field.GetValue().y, 2.0f);
}

TEST(Vector3FieldLabelDragTests, ALabelClickThatJittersWithinTheThresholdKeepsTheValueAndCommitsNothing)
{
    Vector3Field field;
    field.SetValue({1.0f, 2.0f, 3.0f});
    int changed = 0;
    field.SetOnValueChanged([&changed](const Rendering::Vector3&) { ++changed; });

    auto* xLabel = FindChildByClass<Label>(field, "vector3-label-x");
    ASSERT_NE(xLabel, nullptr);
    Scrub(*xLabel, 10.0f, 10.0f + Vector3Field::kLabelDragThresholdPx);
    EXPECT_EQ(field.GetValue().x, 1.0f);
    EXPECT_EQ(changed, 0);
}

TEST(Vector3FieldLabelDragTests, GraphModeScrubsBoxesNotLabels)
{
    Vector3Field field;
    field.SetLabelDragEnabled(false);
    field.EnableComponentDragToChange();

    EXPECT_FALSE(field.IsLabelDragEnabled());

    auto* xLabel = FindChildByClass<Label>(field, "vector3-label-x");
    auto* xField = FindChildByClass<FloatField>(field, "vector3-component-x");
    ASSERT_NE(xLabel, nullptr);
    ASSERT_NE(xField, nullptr);
    EXPECT_FALSE(xLabel->HasClass("draggable-label"));
    EXPECT_TRUE(xField->IsDragToChangeEnabled());

    field.SetValue({1.0f, 2.0f, 3.0f});
    Scrub(*xLabel, 10.0f, 40.0f);
    EXPECT_FLOAT_EQ(field.GetValue().x, 1.0f);

    TextInput* editor = FindEditor(*xField);
    ASSERT_NE(editor, nullptr);
    Scrub(*editor, 100.0f, 120.0f);
    EXPECT_FLOAT_EQ(field.GetValue().x, 1.6f);
}

TEST(Vector3FieldLabelDragTests, DoubleClickResetsWhenLabelDragDisabled)
{
    Vector3Field field;
    field.SetLabelDragEnabled(false);
    field.SetDefaultValue({0.0f, 0.0f, 0.0f});
    field.SetValue({4.0f, 5.0f, 6.0f});

    auto* xLabel = FindChildByClass<Label>(field, "vector3-label-x");
    ASSERT_NE(xLabel, nullptr);
    Send(*xLabel, kEventMouseDown, 8.0f);
    Send(*xLabel, kEventMouseUp, 8.0f);
    Send(*xLabel, kEventMouseDown, 8.0f);
    EXPECT_FLOAT_EQ(field.GetValue().x, 0.0f);
    EXPECT_FLOAT_EQ(field.GetValue().y, 5.0f);
}

TEST(Vector3FieldLabelDragTests, DoubleClickOnEachLabelResetsItsOwnAxis)
{
    Vector3Field field;
    field.SetLabelDragEnabled(false);
    field.SetDefaultValue({0.0f, 0.0f, 0.0f});
    field.SetValue({4.0f, 5.0f, 6.0f});

    for (const char* labelClass : {"vector3-label-y", "vector3-label-z"})
    {
        auto* label = FindChildByClass<Label>(field, labelClass);
        ASSERT_NE(label, nullptr);
        Send(*label, kEventMouseDown, 8.0f);
        Send(*label, kEventMouseUp, 8.0f);
        Send(*label, kEventMouseDown, 8.0f);
    }
    EXPECT_FLOAT_EQ(field.GetValue().x, 4.0f);
    EXPECT_FLOAT_EQ(field.GetValue().y, 0.0f);
    EXPECT_FLOAT_EQ(field.GetValue().z, 0.0f);
}

TEST(FloatFieldDragToChangeTests, DragClampsToValueRange)
{
    FloatField field;
    field.EnableDragToChange();
    field.SetValueRange(0.0f, 1.0f);
    field.SetValue(0.9f);

    TextInput* editor = FindEditor(field);
    ASSERT_NE(editor, nullptr);
    Scrub(*editor, 100.0f, 200.0f);
    EXPECT_FLOAT_EQ(field.GetValue(), 1.0f);

    field.ClearValueRange();
    field.SetValue(0.9f);
    Scrub(*editor, 100.0f, 200.0f);
    EXPECT_GT(field.GetValue(), 1.0f);
}

TEST(FloatFieldDragToChangeTests, TypedInputClampsToValueRange)
{
    FloatField field;
    field.SetValueRange(0.0f, 1.0f);
    field.SetValue(0.5f);

    TextInput* editor = FindEditor(field);
    ASSERT_NE(editor, nullptr);
    editor->SetValue("");
    editor->OnChar('5');
    EXPECT_FLOAT_EQ(field.GetValue(), 1.0f);
    editor->OnKey(Input::kKeyCode_Enter, 0, nullptr);
    EXPECT_FLOAT_EQ(field.GetValue(), 1.0f);

    editor->SetValue("");
    editor->OnChar('-');
    editor->OnChar('3');
    EXPECT_FLOAT_EQ(field.GetValue(), 0.0f);
    editor->OnKey(Input::kKeyCode_Enter, 0, nullptr);
    EXPECT_FLOAT_EQ(field.GetValue(), 0.0f);
}

// A host that installs its own parse function keeps the field's value range on typed input.
TEST(FloatFieldDragToChangeTests, TypedInputClampsToValueRangeUnderAHostParse)
{
    FloatField field;
    field.SetValueRange(0.0f, 1.0f);
    field.SetValue(0.5f);
    field.SetParseFunction([](const std::string& text, float& out, bool) { return FloatField::TryParseFloat(text, out); });

    TextInput* editor = FindEditor(field);
    ASSERT_NE(editor, nullptr);
    editor->SetValue("");
    editor->OnChar('5');
    editor->OnKey(Input::kKeyCode_Enter, 0, nullptr);
    EXPECT_FLOAT_EQ(field.GetValue(), 1.0f);
}

// A focused field shows the exact stored value as a person types it: plain digits, with an exponent
// only for magnitudes no one types digit by digit.
TEST(FloatFieldFocusedTextTests, ShowsThePlainDigitsOfTheStoredValue)
{
    FloatField field;
    field.OnFocusChanged(true);
    TextInput* editor = FindEditor(field);
    ASSERT_NE(editor, nullptr);

    field.SetValue(1e9f);
    EXPECT_EQ(editor->GetValue(), "1000000000");
    field.SetValue(0.0005f);
    EXPECT_EQ(editor->GetValue(), "0.0005");
    field.SetValue(-2.5f);
    EXPECT_EQ(editor->GetValue(), "-2.5");
    field.SetValue(3e20f);
    EXPECT_EQ(editor->GetValue(), "3e+20");
}

TEST(FloatFieldDragToChangeTests, ShiftSlowsAndControlAcceleratesFloatAndVectorDragsWithoutMidDragJump)
{
    FloatField field;
    field.EnableDragToChange();
    field.SetValue(10.0f);
    TextInput* editor = FindEditor(field);
    ASSERT_NE(editor, nullptr);

    // 1) Start normal drag: +20 px -> +0.6 (10.6)
    Send(*editor, kEventMouseDown, 100.0f);
    Send(*editor, kEventMouseMove, 120.0f, 0, 0);
    EXPECT_FLOAT_EQ(field.GetValue(), 10.6f);

    // 2) Hold Shift mid-drag: next +100 px -> +0.3 instead of jumping to 0.1x of totalDelta
    Send(*editor, kEventMouseMove, 220.0f, 0, Input::kModShift);
    EXPECT_NEAR(field.GetValue(), 10.9f, 1e-4f);

    // 3) Switch to Control mid-drag: next +10 px -> +3.0 (10x of 0.3)
    Send(*editor, kEventMouseMove, 230.0f, 0, Input::kModControl);
    EXPECT_NEAR(field.GetValue(), 13.9f, 1e-4f);
    Send(*editor, kEventMouseUp, 230.0f, 0, Input::kModControl);

    // Vector3Field axis label drag respects Shift (0.1x) and Control (10x)
    Vector3Field vec;
    vec.SetValue({1.0f, 2.0f, 3.0f});
    auto* xLabel = FindChildByClass<Label>(vec, "vector3-label-x");
    ASSERT_NE(xLabel, nullptr);

    Send(*xLabel, kEventMouseDown, 0.0f);
    Send(*xLabel, kEventMouseMove, 10.0f, 0, Input::kModShift);
    EXPECT_NEAR(vec.GetValue().x, 1.1f, 1e-4f);
    Send(*xLabel, kEventMouseMove, 20.0f, 0, Input::kModControl);
    EXPECT_NEAR(vec.GetValue().x, 11.1f, 1e-4f);
    Send(*xLabel, kEventMouseUp, 20.0f, 0, Input::kModControl);
}

TEST(FloatFieldDragToChangeTests, ValueDragScrubVelocityCurveIsLinearSlowAndAcceleratesFast)
{
    // Slow drag (~100 px/s < 180 px/s): strictly 1x linear.
    UI::ValueDragScrub slow;
    slow.Reset(0.0f, 0.0);
    ASSERT_TRUE(slow.Advance(10.0f, 4.0f, 0, 1.0, /*allowVelocityAccel=*/true, UI::kDragScrubFastScale, 0.016f));
    for (int step = 1; step <= 5; ++step)
    {
        ASSERT_TRUE(slow.Advance(10.0f + static_cast<float>(step) * 1.6f, 4.0f, 0, 1.0,
                                 /*allowVelocityAccel=*/true, UI::kDragScrubFastScale, 0.016f));
    }
    EXPECT_NEAR(slow.CurrentValue, 18.0, 1e-4);

    // Fast sweep (~1250 px/s): accelerates smoothly (> 2x) while staying capped at <= 6x.
    UI::ValueDragScrub fast;
    fast.Reset(0.0f, 0.0);
    ASSERT_TRUE(fast.Advance(10.0f, 4.0f, 0, 1.0, /*allowVelocityAccel=*/true, UI::kDragScrubFastScale, 0.016f));
    for (int step = 1; step <= 5; ++step)
    {
        ASSERT_TRUE(fast.Advance(10.0f + static_cast<float>(step) * 20.0f, 4.0f, 0, 1.0,
                                 /*allowVelocityAccel=*/true, UI::kDragScrubFastScale, 0.016f));
    }
    EXPECT_GT(fast.CurrentValue, 10.0 + 100.0 * 2.0);
    EXPECT_LE(fast.CurrentValue, 10.0 + 100.0 * UI::kDragScrubVelocityMaxScale + 1e-4);

    // Shift disables velocity acceleration so fine mode stays strictly 0.1x linear even on fast sweeps.
    UI::ValueDragScrub fineFast;
    fineFast.Reset(0.0f, 0.0);
    ASSERT_TRUE(fineFast.Advance(10.0f, 4.0f, Input::kModShift, 1.0,
                                 /*allowVelocityAccel=*/true, UI::kDragScrubFastScale, 0.016f));
    for (int step = 1; step <= 5; ++step)
    {
        ASSERT_TRUE(fineFast.Advance(10.0f + static_cast<float>(step) * 20.0f, 4.0f, Input::kModShift, 1.0,
                                     /*allowVelocityAccel=*/true, UI::kDragScrubFastScale, 0.016f));
    }
    EXPECT_NEAR(fineFast.CurrentValue, 11.0, 1e-4);
}

TEST(FloatFieldDragToChangeTests, ClampedFieldReversesImmediatelyAtBound)
{
    FloatField field;
    field.EnableDragToChange();
    field.SetValueRange(0.0f, 1.0f);
    field.SetValue(0.9f);
    TextInput* editor = FindEditor(field);
    ASSERT_NE(editor, nullptr);

    Send(*editor, kEventMouseDown, 100.0f);
    Send(*editor, kEventMouseMove, 200.0f, 0, 0);
    ASSERT_FLOAT_EQ(field.GetValue(), 1.0f);

    // Dragging back left immediately decreases from 1.0 without dead travel.
    Send(*editor, kEventMouseMove, 190.0f, 0, 0);
    EXPECT_NEAR(field.GetValue(), 0.7f, 1e-4f);
    Send(*editor, kEventMouseUp, 190.0f, 0, 0);
}
