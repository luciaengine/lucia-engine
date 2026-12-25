#include "UI/Accessibility/AccessibilityTreeBuilder.h"
#include "UI/Accessibility/AccessibilityTypes.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ProgressBar.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextArea.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/Internal/AttributeAccess.h"
#include "UI/Internal/LayoutAccess.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include <gtest/gtest.h>

namespace
{

using namespace GameEngine;
using namespace GameEngine::UI;

std::unique_ptr<Button> MakeButton(const std::string& id, const std::string& text)
{
    auto button = std::make_unique<Button>();
    if (!id.empty())
        button->SetId(id);
    button->SetText(text);
    return button;
}

std::unique_ptr<Label> MakeLabel(const std::string& id, const std::string& text)
{
    auto label = std::make_unique<Label>();
    if (!id.empty())
        label->SetId(id);
    label->SetText(text);
    return label;
}

} // namespace

TEST(UIAccessibilityTreeTests, InfersRolesAndNamesAcrossControls)
{
    auto root = std::make_unique<UIElement>("window-root");

    auto heading = MakeLabel("panel-heading", "Audio Settings");
    heading->AddClass("heading");
    auto* headingPtr = heading.get();
    root->AddChild(std::move(heading));

    auto plainLabel = MakeLabel("volume-label", "Master Volume");
    auto* labelPtr = plainLabel.get();
    root->AddChild(std::move(plainLabel));

    auto button = MakeButton("apply-btn", "Apply");
    button->SetTooltip("Applies current audio preferences");
    auto* buttonPtr = button.get();
    root->AddChild(std::move(button));

    auto checkbox = std::make_unique<Checkbox>();
    checkbox->SetId("mute-check");
    checkbox->SetText("Mute Output");
    checkbox->SetChecked(true);
    auto* checkboxPtr = checkbox.get();
    root->AddChild(std::move(checkbox));

    auto radio = std::make_unique<Toggle>();
    radio->SetId("stereo-radio");
    radio->AddClass("radio");
    auto* radioPtr = radio.get();
    root->AddChild(std::move(radio));

    auto textField = std::make_unique<TextField>();
    textField->SetId("profile-name");
    textField->SetPlaceholder("Enter profile name");
    textField->SetValue("Studio");
    auto* textFieldPtr = textField.get();
    root->AddChild(std::move(textField));

    auto passwordField = std::make_unique<TextField>();
    passwordField->SetId("api-key");
    passwordField->SetMasked(true);
    passwordField->SetValue("secret");
    auto* passwordPtr = passwordField.get();
    root->AddChild(std::move(passwordField));

    auto slider = std::make_unique<Slider>();
    slider->SetId("gain-slider");
    slider->SetMin(0.0f);
    slider->SetMax(100.0f);
    slider->SetValue(42.5f);
    auto* sliderPtr = slider.get();
    root->AddChild(std::move(slider));

    auto progress = std::make_unique<ProgressBar>();
    progress->SetId("load-progress");
    progress->SetMax(10.0f);
    progress->SetValue(2.5f);
    auto* progressPtr = progress.get();
    root->AddChild(std::move(progress));

    auto dropdown = std::make_unique<Dropdown>();
    dropdown->SetId("device-dropdown");
    dropdown->SetOptions({{"spk", "Speakers", "", "", "", "", false, false},
                          {"hp", "Headphones", "", "", "", "", false, false}},
                         1);
    UIAttributeAccess::SetAuthoredAttribute(*dropdown, "aria-label", "Output Device");
    auto* dropdownPtr = dropdown.get();
    root->AddChild(std::move(dropdown));

    auto foldout = std::make_unique<Foldout>();
    foldout->SetId("advanced-foldout");
    foldout->SetTitle("Advanced");
    foldout->SetExpanded(false);
    auto* foldoutPtr = foldout.get();
    root->AddChild(std::move(foldout));

    auto scrollView = std::make_unique<ScrollView>();
    scrollView->SetId("settings-scroll");
    auto* scrollPtr = scrollView.get();
    root->AddChild(std::move(scrollView));

    auto customMenu = std::make_unique<UIElement>("custom-menu");
    UIAttributeAccess::SetAuthoredAttribute(*customMenu, "role", "menu");
    UIAttributeAccess::SetAuthoredAttribute(*customMenu, "aria-label", "Context Actions");
    auto* menuPtr = customMenu.get();
    root->AddChild(std::move(customMenu));

    auto leaf = std::make_unique<UIElement>();
    auto* leafPtr = leaf.get();
    root->AddChild(std::move(leaf));

    auto area = std::make_unique<TextArea>();
    area->SetId("notes-area");
    area->SetReadOnly(true);
    area->SetValue("Read only note");
    auto* areaPtr = area.get();
    root->AddChild(std::move(area));

    AccessibilityTreeBuilder builder;
    const AccessibilitySnapshot snapshot = builder.BuildSnapshot(root.get());

    const auto* rootNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*root));
    ASSERT_NE(rootNode, nullptr);
    EXPECT_EQ(rootNode->Role, AccessibilityRole::Window);
    EXPECT_EQ(rootNode->Name, "window-root");
    EXPECT_EQ(snapshot.RootId, rootNode->Id);

    const auto* headingNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*headingPtr));
    ASSERT_NE(headingNode, nullptr);
    EXPECT_EQ(headingNode->Role, AccessibilityRole::Heading);
    EXPECT_EQ(headingNode->Name, "Audio Settings");

    const auto* labelNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*labelPtr));
    ASSERT_NE(labelNode, nullptr);
    EXPECT_EQ(labelNode->Role, AccessibilityRole::Label);
    EXPECT_EQ(labelNode->Name, "Master Volume");
    EXPECT_TRUE(labelNode->State.ReadOnly);

    const auto* buttonNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*buttonPtr));
    ASSERT_NE(buttonNode, nullptr);
    EXPECT_EQ(buttonNode->Role, AccessibilityRole::Button);
    EXPECT_EQ(buttonNode->Name, "Apply");
    EXPECT_EQ(buttonNode->Description, "Applies current audio preferences");
    EXPECT_TRUE(SupportsAction(*buttonNode, AccessibilityAction::Click));

    const auto* checkboxNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*checkboxPtr));
    ASSERT_NE(checkboxNode, nullptr);
    EXPECT_EQ(checkboxNode->Role, AccessibilityRole::CheckBox);
    EXPECT_EQ(checkboxNode->Name, "Mute Output");
    EXPECT_TRUE(checkboxNode->State.Checked);
    EXPECT_EQ(checkboxNode->Value, "true");
    EXPECT_TRUE(SupportsAction(*checkboxNode, AccessibilityAction::Toggle));

    const auto* radioNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*radioPtr));
    ASSERT_NE(radioNode, nullptr);
    EXPECT_EQ(radioNode->Role, AccessibilityRole::RadioButton);
    EXPECT_EQ(radioNode->Name, "stereo-radio");

    const auto* textFieldNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*textFieldPtr));
    ASSERT_NE(textFieldNode, nullptr);
    EXPECT_EQ(textFieldNode->Role, AccessibilityRole::TextInput);
    EXPECT_EQ(textFieldNode->Name, "Enter profile name");
    EXPECT_EQ(textFieldNode->Value, "Studio");
    EXPECT_TRUE(SupportsAction(*textFieldNode, AccessibilityAction::SetValue));

    const auto* passwordNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*passwordPtr));
    ASSERT_NE(passwordNode, nullptr);
    EXPECT_EQ(passwordNode->Role, AccessibilityRole::TextInput);
    EXPECT_NE(passwordNode->Value, "secret");
    EXPECT_EQ(passwordNode->Value, "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2");

    const auto* sliderNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*sliderPtr));
    ASSERT_NE(sliderNode, nullptr);
    EXPECT_EQ(sliderNode->Role, AccessibilityRole::Slider);
    ASSERT_TRUE(sliderNode->NumericValue.has_value());
    EXPECT_DOUBLE_EQ(*sliderNode->NumericValue, 42.5);
    ASSERT_TRUE(sliderNode->MinValue.has_value());
    EXPECT_DOUBLE_EQ(*sliderNode->MinValue, 0.0);
    ASSERT_TRUE(sliderNode->MaxValue.has_value());
    EXPECT_DOUBLE_EQ(*sliderNode->MaxValue, 100.0);
    EXPECT_EQ(sliderNode->Value, "42.5");
    EXPECT_TRUE(SupportsAction(*sliderNode, AccessibilityAction::Increment));
    EXPECT_TRUE(SupportsAction(*sliderNode, AccessibilityAction::Decrement));

    const auto* progressNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*progressPtr));
    ASSERT_NE(progressNode, nullptr);
    EXPECT_EQ(progressNode->Role, AccessibilityRole::ProgressBar);
    ASSERT_TRUE(progressNode->NumericValue.has_value());
    EXPECT_DOUBLE_EQ(*progressNode->NumericValue, 2.5);
    ASSERT_TRUE(progressNode->MaxValue.has_value());
    EXPECT_DOUBLE_EQ(*progressNode->MaxValue, 10.0);
    EXPECT_TRUE(progressNode->State.ReadOnly);

    const auto* dropdownNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*dropdownPtr));
    ASSERT_NE(dropdownNode, nullptr);
    EXPECT_EQ(dropdownNode->Role, AccessibilityRole::ComboBox);
    EXPECT_EQ(dropdownNode->Name, "Output Device");
    EXPECT_EQ(dropdownNode->Value, "Headphones");
    EXPECT_TRUE(SupportsAction(*dropdownNode, AccessibilityAction::Expand));

    const auto* foldoutNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*foldoutPtr));
    ASSERT_NE(foldoutNode, nullptr);
    EXPECT_EQ(foldoutNode->Role, AccessibilityRole::Group);
    EXPECT_EQ(foldoutNode->Name, "Advanced");
    EXPECT_FALSE(foldoutNode->State.Expanded);
    EXPECT_TRUE(SupportsAction(*foldoutNode, AccessibilityAction::Expand));

    const auto* scrollNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*scrollPtr));
    ASSERT_NE(scrollNode, nullptr);
    EXPECT_EQ(scrollNode->Role, AccessibilityRole::ScrollView);

    const auto* menuNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*menuPtr));
    ASSERT_NE(menuNode, nullptr);
    EXPECT_EQ(menuNode->Role, AccessibilityRole::Menu);
    EXPECT_EQ(menuNode->Name, "Context Actions");

    const auto* leafNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*leafPtr));
    ASSERT_NE(leafNode, nullptr);
    EXPECT_EQ(leafNode->Role, AccessibilityRole::Unknown);
    EXPECT_NE(leafNode->Id, kInvalidAccessibilityNodeId);

    const auto* areaNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*areaPtr));
    ASSERT_NE(areaNode, nullptr);
    EXPECT_EQ(areaNode->Role, AccessibilityRole::TextInput);
    EXPECT_TRUE(areaNode->State.ReadOnly);
    EXPECT_FALSE(SupportsAction(*areaNode, AccessibilityAction::SetValue));
}

TEST(UIAccessibilityTreeTests, IncrementalUpdateEmitsMinimalMonotonicDiffs)
{
    auto root = std::make_unique<UIElement>("root");
    auto label = MakeLabel("status-label", "Ready");
    auto* labelPtr = label.get();
    UILayoutAccess::SetLastLayoutRect(*labelPtr, 10.0f, 20.0f, 120.0f, 24.0f);
    root->AddChild(std::move(label));

    auto tempChild = MakeLabel("temp-label", "Transient");
    auto* tempPtr = tempChild.get();
    const AccessibilityNodeId tempId = AccessibilityTreeBuilder::ComputeNodeId(*tempPtr);
    root->AddChild(std::move(tempChild));

    AccessibilityTreeBuilder builder;

    // 1. Initial build emits every node as added.
    const AccessibilityTreeUpdate initial = builder.BuildIncrementalUpdate(root.get());
    EXPECT_EQ(initial.Revision, 1u);
    EXPECT_EQ(initial.AddedNodes.size(), builder.GetLastSnapshot().Nodes.Size());
    EXPECT_TRUE(initial.UpdatedNodes.empty());
    EXPECT_TRUE(initial.RemovedNodeIds.empty());

    // 2. Unchanged tree emits an empty update without bumping revision.
    const AccessibilityTreeUpdate unchanged = builder.BuildIncrementalUpdate(root.get());
    EXPECT_TRUE(unchanged.IsEmpty());
    EXPECT_EQ(unchanged.Revision, 1u);

    // 3. Text and bounds mutation emits only the modified node.
    labelPtr->SetText("Running");
    UILayoutAccess::SetLastLayoutRect(*labelPtr, 14.0f, 20.0f, 150.0f, 24.0f);
    const AccessibilityTreeUpdate updated = builder.BuildIncrementalUpdate(root.get());
    EXPECT_EQ(updated.Revision, 2u);
    EXPECT_TRUE(updated.AddedNodes.empty());
    EXPECT_TRUE(updated.RemovedNodeIds.empty());
    ASSERT_EQ(updated.UpdatedNodes.size(), 1u);
    EXPECT_EQ(updated.UpdatedNodes[0].Id, AccessibilityTreeBuilder::ComputeNodeId(*labelPtr));
    EXPECT_EQ(updated.UpdatedNodes[0].Name, "Running");
    EXPECT_FLOAT_EQ(updated.UpdatedNodes[0].Bounds.X, 14.0f);
    EXPECT_FLOAT_EQ(updated.UpdatedNodes[0].Bounds.Width, 150.0f);

    // 4. Detaching a child reports that child removed and its parent updated.
    root->RemoveChild(tempPtr);
    const AccessibilityTreeUpdate removed = builder.BuildIncrementalUpdate(root.get());
    EXPECT_EQ(removed.Revision, 3u);
    EXPECT_TRUE(removed.AddedNodes.empty());
    ASSERT_EQ(removed.RemovedNodeIds.size(), 1u);
    EXPECT_EQ(removed.RemovedNodeIds[0], tempId);
    ASSERT_EQ(removed.UpdatedNodes.size(), 1u);
    EXPECT_EQ(removed.UpdatedNodes[0].Id, AccessibilityTreeBuilder::ComputeNodeId(*root));

    // 5. Reset clears cached snapshot and revision.
    builder.Reset();
    EXPECT_EQ(builder.GetRevision(), 0u);
    EXPECT_TRUE(builder.GetLastSnapshot().Nodes.Empty());
}

TEST(UIAccessibilityTreeTests, DuplicateExplicitIdsRemainDistinctInSnapshot)
{
    auto root = std::make_unique<UIElement>("root");
    root->AddChild(MakeLabel("dup-id", "First"));
    root->AddChild(MakeLabel("dup-id", "Second"));

    AccessibilityTreeBuilder builder;
    const AccessibilitySnapshot snapshot = builder.BuildSnapshot(root.get());
    const auto* rootNode = snapshot.Nodes.Find(snapshot.RootId);
    ASSERT_NE(rootNode, nullptr);
    ASSERT_EQ(rootNode->Children.size(), 2u);
    EXPECT_NE(rootNode->Children[0], rootNode->Children[1]);

    const auto* first = snapshot.Nodes.Find(rootNode->Children[0]);
    const auto* second = snapshot.Nodes.Find(rootNode->Children[1]);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(first->Name, "First");
    EXPECT_EQ(second->Name, "Second");
}

TEST(UIAccessibilityTreeTests, TracksFocusChangesAcrossUpdates)
{
    auto root = std::make_unique<UIElement>("root");
    auto first = MakeButton("btn-first", "First");
    auto second = MakeButton("btn-second", "Second");
    const AccessibilityNodeId firstId = AccessibilityTreeBuilder::ComputeNodeId(*first);
    const AccessibilityNodeId secondId = AccessibilityTreeBuilder::ComputeNodeId(*second);
    root->AddChild(std::move(first));
    root->AddChild(std::move(second));

    AccessibilityTreeBuilder builder;
    const AccessibilityTreeUpdate initial = builder.BuildIncrementalUpdate(root.get(), firstId);
    EXPECT_EQ(initial.FocusNodeId, firstId);
    const auto* firstNode = builder.GetLastSnapshot().Nodes.Find(firstId);
    ASSERT_NE(firstNode, nullptr);
    EXPECT_TRUE(firstNode->State.Focused);

    const AccessibilityTreeUpdate moved = builder.BuildIncrementalUpdate(root.get(), secondId);
    EXPECT_EQ(moved.Revision, 2u);
    EXPECT_EQ(moved.FocusNodeId, secondId);
    EXPECT_EQ(moved.UpdatedNodes.size(), 2u);

    const auto* firstAfter = builder.GetLastSnapshot().Nodes.Find(firstId);
    const auto* secondAfter = builder.GetLastSnapshot().Nodes.Find(secondId);
    ASSERT_NE(firstAfter, nullptr);
    ASSERT_NE(secondAfter, nullptr);
    EXPECT_FALSE(firstAfter->State.Focused);
    EXPECT_TRUE(secondAfter->State.Focused);
}

TEST(UIAccessibilityTreeTests, PropagatesHiddenAndDisabledStatesToDescendants)
{
    auto root = std::make_unique<UIElement>("root");
    auto disabledGroup = std::make_unique<UIElement>("disabled-group");
    auto disabledChild = MakeButton("disabled-child", "Blocked");
    auto* disabledChildPtr = disabledChild.get();
    disabledGroup->AddChild(std::move(disabledChild));
    disabledGroup->SetEnabled(false);
    root->AddChild(std::move(disabledGroup));

    auto hiddenGroup = std::make_unique<UIElement>("hidden-group");
    auto hiddenChild = MakeLabel("hidden-child", "Invisible");
    auto* hiddenChildPtr = hiddenChild.get();
    hiddenGroup->AddChild(std::move(hiddenChild));
    hiddenGroup->GetMutableResolvedStyle().Layout.DisplayMode = DisplayMode::None;
    root->AddChild(std::move(hiddenGroup));

    AccessibilityTreeBuilder builder;
    const AccessibilitySnapshot snapshot = builder.BuildSnapshot(root.get());

    const auto* disabledNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*disabledChildPtr));
    ASSERT_NE(disabledNode, nullptr);
    EXPECT_TRUE(disabledNode->State.Disabled);
    EXPECT_TRUE(disabledNode->SupportedActions.empty());

    const auto* hiddenNode = snapshot.Nodes.Find(AccessibilityTreeBuilder::ComputeNodeId(*hiddenChildPtr));
    ASSERT_NE(hiddenNode, nullptr);
    EXPECT_TRUE(hiddenNode->State.Hidden);
}

TEST(UIAccessibilityTreeTests, ActionQueueIsThreadSafeAndPreservesAllRequests)
{
    AccessibilityTreeBuilder builder;
    constexpr int kThreadCount = 4;
    constexpr int kRequestsPerThread = 100;

    std::vector<std::thread> producers;
    producers.reserve(kThreadCount);
    for (int t = 0; t < kThreadCount; ++t)
    {
        producers.emplace_back([&builder, t]()
        {
            for (int i = 0; i < kRequestsPerThread; ++i)
            {
                AccessibilityActionRequest req{};
                req.TargetId = static_cast<AccessibilityNodeId>(t * 1000 + i + 1);
                req.Action = AccessibilityAction::Click;
                builder.QueueAction(req);
            }
        });
    }

    for (auto& producer : producers)
        producer.join();

    const std::vector<AccessibilityActionRequest> drained = builder.DrainActions();
    EXPECT_EQ(drained.size(), static_cast<std::size_t>(kThreadCount * kRequestsPerThread));

    std::unordered_set<AccessibilityNodeId> seenTargets;
    seenTargets.reserve(drained.size());
    for (const auto& req : drained)
    {
        EXPECT_EQ(req.Action, AccessibilityAction::Click);
        EXPECT_TRUE(seenTargets.insert(req.TargetId).second);
    }

    EXPECT_TRUE(builder.DrainActions().empty());
}

TEST(UIAccessibilityTreeTests, DispatchActionInvokesControlHandlersAndRespectsDisabledAndReadOnly)
{
    auto root = std::make_unique<UIElement>("root");

    auto button = MakeButton("confirm-btn", "Confirm");
    int clickCount = 0;
    button->SetOnClick([&clickCount](UIEvent&) { ++clickCount; });
    auto* buttonPtr = button.get();
    root->AddChild(std::move(button));

    auto disabledButton = MakeButton("disabled-btn", "Nope");
    int disabledClickCount = 0;
    disabledButton->SetOnClick([&disabledClickCount](UIEvent&) { ++disabledClickCount; });
    disabledButton->SetEnabled(false);
    auto* disabledButtonPtr = disabledButton.get();
    root->AddChild(std::move(disabledButton));

    auto checkbox = std::make_unique<Checkbox>();
    checkbox->SetId("agree-check");
    auto* checkboxPtr = checkbox.get();
    root->AddChild(std::move(checkbox));

    auto slider = std::make_unique<Slider>();
    slider->SetId("volume-slider");
    slider->SetMin(0.0f);
    slider->SetMax(10.0f);
    slider->SetStep(2.0f);
    slider->SetValue(4.0f);
    auto* sliderPtr = slider.get();
    root->AddChild(std::move(slider));

    auto textField = std::make_unique<TextField>();
    textField->SetId("name-field");
    auto* textFieldPtr = textField.get();
    root->AddChild(std::move(textField));

    auto readOnlyArea = std::make_unique<TextArea>();
    readOnlyArea->SetId("readonly-area");
    readOnlyArea->SetReadOnly(true);
    readOnlyArea->SetValue("locked");
    auto* readOnlyAreaPtr = readOnlyArea.get();
    root->AddChild(std::move(readOnlyArea));

    auto foldout = std::make_unique<Foldout>();
    foldout->SetId("details-foldout");
    foldout->SetExpanded(false);
    auto* foldoutPtr = foldout.get();
    root->AddChild(std::move(foldout));

    // Button click
    EXPECT_TRUE(AccessibilityTreeBuilder::DispatchAction(
        root.get(), {AccessibilityTreeBuilder::ComputeNodeId(*buttonPtr), AccessibilityAction::Click, {}, 0.0}));
    EXPECT_EQ(clickCount, 1);

    // Disabled button refuses click
    EXPECT_FALSE(AccessibilityTreeBuilder::DispatchAction(
        root.get(),
        {AccessibilityTreeBuilder::ComputeNodeId(*disabledButtonPtr), AccessibilityAction::Click, {}, 0.0}));
    EXPECT_EQ(disabledClickCount, 0);

    // Checkbox toggle
    EXPECT_TRUE(AccessibilityTreeBuilder::DispatchAction(
        root.get(), {AccessibilityTreeBuilder::ComputeNodeId(*checkboxPtr), AccessibilityAction::Toggle, {}, 0.0}));
    EXPECT_TRUE(checkboxPtr->IsChecked());

    // Slider set / increment / decrement
    const AccessibilityNodeId sliderId = AccessibilityTreeBuilder::ComputeNodeId(*sliderPtr);
    EXPECT_TRUE(AccessibilityTreeBuilder::DispatchAction(
        root.get(), {sliderId, AccessibilityAction::Increment, {}, 0.0}));
    EXPECT_FLOAT_EQ(sliderPtr->GetValue(), 6.0f);
    EXPECT_TRUE(AccessibilityTreeBuilder::DispatchAction(
        root.get(), {sliderId, AccessibilityAction::Decrement, {}, 0.0}));
    EXPECT_FLOAT_EQ(sliderPtr->GetValue(), 4.0f);
    EXPECT_TRUE(AccessibilityTreeBuilder::DispatchAction(
        root.get(), {sliderId, AccessibilityAction::SetValue, {}, 8.0}));
    EXPECT_FLOAT_EQ(sliderPtr->GetValue(), 8.0f);

    // TextField SetValue
    EXPECT_TRUE(AccessibilityTreeBuilder::DispatchAction(
        root.get(),
        {AccessibilityTreeBuilder::ComputeNodeId(*textFieldPtr), AccessibilityAction::SetValue, "Lucia", 0.0}));
    EXPECT_EQ(textFieldPtr->GetValue(), "Lucia");

    // Read-only TextArea refuses SetValue
    EXPECT_FALSE(AccessibilityTreeBuilder::DispatchAction(
        root.get(),
        {AccessibilityTreeBuilder::ComputeNodeId(*readOnlyAreaPtr), AccessibilityAction::SetValue, "mutated", 0.0}));
    EXPECT_EQ(readOnlyAreaPtr->GetValue(), "locked");

    // Foldout expand / collapse
    const AccessibilityNodeId foldoutId = AccessibilityTreeBuilder::ComputeNodeId(*foldoutPtr);
    EXPECT_TRUE(AccessibilityTreeBuilder::DispatchAction(
        root.get(), {foldoutId, AccessibilityAction::Expand, {}, 0.0}));
    EXPECT_TRUE(foldoutPtr->IsExpanded());
    EXPECT_TRUE(AccessibilityTreeBuilder::DispatchAction(
        root.get(), {foldoutId, AccessibilityAction::Collapse, {}, 0.0}));
    EXPECT_FALSE(foldoutPtr->IsExpanded());

    // Unknown ID returns false
    EXPECT_FALSE(AccessibilityTreeBuilder::DispatchAction(
        root.get(), {999999999999ull, AccessibilityAction::Click, {}, 0.0}));
}

TEST(UIAccessibilityTreeTests, FormatAccessibilitySummaryProducesDeterministicOutput)
{
    auto root = std::make_unique<UIElement>("main-window");
    auto button = MakeButton("save-btn", "Save");
    UILayoutAccess::SetLastLayoutRect(*button, 8.0f, 12.0f, 80.0f, 28.0f);
    const AccessibilityNodeId buttonId = AccessibilityTreeBuilder::ComputeNodeId(*button);
    root->AddChild(std::move(button));

    AccessibilityTreeBuilder builder;
    builder.BuildIncrementalUpdate(root.get(), buttonId);
    const std::string summary = FormatAccessibilitySummary(builder.GetLastSnapshot());

    EXPECT_NE(summary.find("AccessibilitySnapshot rev=1"), std::string::npos);
    EXPECT_NE(summary.find("Window #"), std::string::npos);
    EXPECT_NE(summary.find("\"main-window\""), std::string::npos);
    EXPECT_NE(summary.find("Button #"), std::string::npos);
    EXPECT_NE(summary.find("\"Save\""), std::string::npos);
    EXPECT_NE(summary.find("bounds=(8, 12, 80, 28)"), std::string::npos);
    EXPECT_NE(summary.find("[focused]"), std::string::npos);

    AccessibilitySnapshot empty{};
    const std::string emptySummary = FormatAccessibilitySummary(empty);
    EXPECT_NE(emptySummary.find("nodes=0"), std::string::npos);
}
