#include <gtest/gtest.h>

#include "Inspectors/InspectorFocusRestore.h"

#include "UI/Controls/Button.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/Label.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"

#include <memory>
#include <string>

using namespace GameEngine;

namespace
{

UIElement* AddSectionBody(UIElement& root, FloatField*& outFirst, FloatField*& outSecond)
{
    auto body = std::make_unique<UIElement>();
    UIElement* bodyPtr = body.get();

    auto row1 = std::make_unique<UIElement>();
    auto f1 = std::make_unique<FloatField>();
    outFirst = f1.get();
    row1->AddChild(std::move(f1));
    bodyPtr->AddChild(std::move(row1));

    auto row2 = std::make_unique<UIElement>();
    auto f2 = std::make_unique<FloatField>();
    outSecond = f2.get();
    row2->AddChild(std::move(f2));
    bodyPtr->AddChild(std::move(row2));

    root.AddChild(std::move(body));
    return bodyPtr;
}

} // namespace

TEST(InspectorFocusRestoreTests, RestoresAutoIdFocusByChildPathAfterSubtreeRebuild)
{
    UIManager ui(nullptr);
    auto root = std::make_unique<UIElement>();
    UIElement* rootPtr = root.get();
    FloatField* f1 = nullptr;
    FloatField* f2 = nullptr;
    UIElement* body = AddSectionBody(*rootPtr, f1, f2);
    ui.SetRoot(std::move(root));

    ui.FocusElement(f2);
    const std::string beforeId = ui.GetFocusedElementId();
    ASSERT_TRUE(beforeId.starts_with("_auto_"));

    const Editor::SubtreeFocusSnapshot snap = Editor::CaptureSubtreeFocus(&ui, body);
    ASSERT_TRUE(snap.Valid);
    EXPECT_TRUE(snap.ExplicitId.empty());

    body->RemoveAllChildren();
    ui.SetFocusById({});
    ASSERT_TRUE(ui.GetFocusedElementId().empty());

    auto newRow1 = std::make_unique<UIElement>();
    newRow1->AddChild(std::make_unique<FloatField>());
    body->AddChild(std::move(newRow1));

    auto newRow2 = std::make_unique<UIElement>();
    auto newF2 = std::make_unique<FloatField>();
    FloatField* newF2Ptr = newF2.get();
    newRow2->AddChild(std::move(newF2));
    body->AddChild(std::move(newRow2));

    EXPECT_TRUE(Editor::RestoreSubtreeFocus(&ui, snap, body));
    EXPECT_EQ(ui.GetFocusedElementId(), newF2Ptr->GetId());
    EXPECT_NE(ui.GetFocusedElementId(), beforeId);
}

TEST(InspectorFocusRestoreTests, RestoresExplicitIdAcrossSiblingOrderChange)
{
    UIManager ui(nullptr);
    auto root = std::make_unique<UIElement>();
    UIElement* rootPtr = root.get();
    auto body = std::make_unique<UIElement>();
    UIElement* bodyPtr = body.get();
    auto btn = std::make_unique<Button>();
    btn->SetId("custom-action-btn");
    Button* btnPtr = btn.get();
    bodyPtr->AddChild(std::move(btn));
    rootPtr->AddChild(std::move(body));
    ui.SetRoot(std::move(root));

    ui.FocusElement(btnPtr);
    const Editor::SubtreeFocusSnapshot snap = Editor::CaptureSubtreeFocus(&ui, bodyPtr);
    ASSERT_TRUE(snap.Valid);
    EXPECT_EQ(snap.ExplicitId, "custom-action-btn");

    bodyPtr->RemoveAllChildren();
    ui.SetFocusById({});

    // Insert a sibling ahead of the rebuilt button so ChildPath alone would miss it.
    bodyPtr->AddChild(std::make_unique<Label>());
    auto rebuiltBtn = std::make_unique<Button>();
    rebuiltBtn->SetId("custom-action-btn");
    bodyPtr->AddChild(std::move(rebuiltBtn));

    EXPECT_TRUE(Editor::RestoreSubtreeFocus(&ui, snap, bodyPtr));
    EXPECT_EQ(ui.GetFocusedElementId(), "custom-action-btn");
}

TEST(InspectorFocusRestoreTests, LeavesExternalFocusUntouched)
{
    UIManager ui(nullptr);
    auto root = std::make_unique<UIElement>();
    UIElement* rootPtr = root.get();

    auto external = std::make_unique<Button>();
    external->SetId("scene-view-btn");
    Button* externalPtr = external.get();
    rootPtr->AddChild(std::move(external));

    auto inspectorContent = std::make_unique<UIElement>();
    UIElement* contentPtr = inspectorContent.get();
    contentPtr->AddChild(std::make_unique<FloatField>());
    rootPtr->AddChild(std::move(inspectorContent));
    ui.SetRoot(std::move(root));

    ui.FocusElement(externalPtr);
    const Editor::InspectorRootsFocusSnapshot snap =
        Editor::CaptureInspectorRootsFocus(&ui, nullptr, contentPtr, nullptr);
    EXPECT_EQ(snap.Owner, Editor::InspectorRootsFocusSnapshot::RootKind::None);
    EXPECT_FALSE(snap.Focus.Valid);

    EXPECT_FALSE(Editor::RestoreInspectorRootsFocus(&ui, snap, nullptr, contentPtr, nullptr));
    EXPECT_EQ(ui.GetFocusedElementId(), "scene-view-btn");
}

TEST(InspectorFocusRestoreTests, RejectsPathMatchWhenRebuiltElementTypeDiffers)
{
    UIManager ui(nullptr);
    auto root = std::make_unique<UIElement>();
    UIElement* rootPtr = root.get();
    auto body = std::make_unique<UIElement>();
    UIElement* bodyPtr = body.get();
    auto btn = std::make_unique<Button>();
    Button* btnPtr = btn.get();
    bodyPtr->AddChild(std::move(btn));
    rootPtr->AddChild(std::move(body));
    ui.SetRoot(std::move(root));

    ui.FocusElement(btnPtr);
    const Editor::SubtreeFocusSnapshot snap = Editor::CaptureSubtreeFocus(&ui, bodyPtr);
    ASSERT_TRUE(snap.Valid);

    bodyPtr->RemoveAllChildren();
    ui.SetFocusById({});
    bodyPtr->AddChild(std::make_unique<FloatField>());

    EXPECT_FALSE(Editor::RestoreSubtreeFocus(&ui, snap, bodyPtr));
    EXPECT_TRUE(ui.GetFocusedElementId().empty());
}
