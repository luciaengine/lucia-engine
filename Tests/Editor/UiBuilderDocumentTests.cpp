#include <gtest/gtest.h>

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Panels/UIBuilder/UiBuilderDocument.h"
#include "Panels/UIBuilder/UiBuilderPanel.h"
#include "StagedTestPaths.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextArea.h"
#include "UI/UIManager.h"
#include "UI/Internal/LayoutAccess.h"
#include "UI/UIEvents.h"
#include "UI/UiDispatcher.h"

#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

const UiBuilderLayoutRect* FindLayoutRect(const std::vector<UiBuilderLayoutRect>& rects, uint64_t nodeId)
{
    for (const UiBuilderLayoutRect& rect : rects)
    {
        if (rect.NodeId == nodeId)
            return &rect;
    }
    return nullptr;
}

TEST(UiBuilderDocumentTests, InitializesWithSingleRootContainer)
{
    UiBuilderDocument document;
    const uint64_t rootId = document.GetRootId();
    ASSERT_NE(rootId, 0u);
    EXPECT_EQ(document.GetNodeCount(), 1u);
    EXPECT_FALSE(document.CanUndo());
    EXPECT_FALSE(document.CanRedo());

    const UiBuilderNode* root = document.FindNode(rootId);
    ASSERT_NE(root, nullptr);
    EXPECT_EQ(root->Kind, UiWidgetKind::Container);
    EXPECT_EQ(root->ElementId, "root");
    EXPECT_TRUE(root->ChildIds.empty());
}

TEST(UiBuilderDocumentTests, AddsAllWidgetKindsWithUniqueIdsAndValidXmlTags)
{
    UiBuilderDocument document;
    const uint64_t rootId = document.GetRootId();
    const auto kinds = UiBuilderDocument::AllWidgetKinds();
    ASSERT_EQ(kinds.size(), 10u);

    std::vector<uint64_t> createdIds;
    for (const UiWidgetKind kind : kinds)
    {
        const uint64_t nodeId = document.AddNode(rootId, kind);
        ASSERT_NE(nodeId, 0u);
        createdIds.push_back(nodeId);
        const UiBuilderNode* node = document.FindNode(nodeId);
        ASSERT_NE(node, nullptr);
        EXPECT_EQ(node->Kind, kind);
        EXPECT_EQ(node->ParentId, rootId);
        EXPECT_TRUE(UiBuilderDocument::IsValidElementId(node->ElementId));
    }

    EXPECT_EQ(document.GetNodeCount(), 11u);
    EXPECT_EQ(document.GetChildIds(rootId), createdIds);
    EXPECT_EQ(UiBuilderDocument::WidgetKindXmlTag(UiWidgetKind::TextInput), std::string("TextField"));
    EXPECT_EQ(UiBuilderDocument::WidgetKindXmlTag(UiWidgetKind::ProgressBar), std::string("ProgressBar"));
}

TEST(UiBuilderDocumentTests, RejectsInvalidAndDuplicateElementIdsAndRootRemoval)
{
    UiBuilderDocument document;
    const uint64_t rootId = document.GetRootId();
    const uint64_t firstButton = document.AddNode(rootId, UiWidgetKind::Button, "primary_btn", "OK");
    const uint64_t secondButton = document.AddNode(rootId, UiWidgetKind::Button, "primary_btn", "Cancel");

    ASSERT_NE(firstButton, 0u);
    ASSERT_NE(secondButton, 0u);
    EXPECT_NE(document.FindNode(firstButton)->ElementId, document.FindNode(secondButton)->ElementId);

    const size_t undoBefore = document.GetUndoCount();
    EXPECT_FALSE(document.SetElementId(secondButton, "primary_btn"));
    EXPECT_FALSE(document.SetElementId(secondButton, "123invalid"));
    EXPECT_FALSE(document.SetElementId(secondButton, "bad id"));
    EXPECT_FALSE(document.SetElementId(secondButton, ""));
    EXPECT_FALSE(document.RemoveNode(rootId));
    EXPECT_EQ(document.GetUndoCount(), undoBefore);
}

TEST(UiBuilderDocumentTests, ReparentGuardsAgainstCyclesAndReordersDeterministically)
{
    UiBuilderDocument document;
    const uint64_t rootId = document.GetRootId();
    const uint64_t panelA = document.AddNode(rootId, UiWidgetKind::Panel, "panel_a");
    const uint64_t panelB = document.AddNode(panelA, UiWidgetKind::Panel, "panel_b");
    const uint64_t leafLabel = document.AddNode(panelB, UiWidgetKind::Label, "leaf_label", "Nested");
    const uint64_t sibling = document.AddNode(rootId, UiWidgetKind::Button, "sibling_btn", "Go");

    EXPECT_TRUE(document.IsAncestorOrSelf(panelA, leafLabel));
    EXPECT_TRUE(document.IsAncestorOrSelf(panelB, panelB));
    EXPECT_FALSE(document.IsAncestorOrSelf(leafLabel, panelA));

    const size_t undoBefore = document.GetUndoCount();
    EXPECT_FALSE(document.ReparentNode(panelA, panelA));
    EXPECT_FALSE(document.ReparentNode(panelA, panelB));
    EXPECT_FALSE(document.ReparentNode(panelA, leafLabel));
    EXPECT_FALSE(document.ReparentNode(rootId, sibling));
    EXPECT_FALSE(document.ReparentNode(sibling, 999999u));
    EXPECT_EQ(document.GetUndoCount(), undoBefore);

    ASSERT_TRUE(document.ReparentNode(sibling, rootId, 0));
    EXPECT_EQ(document.GetChildIds(rootId), (std::vector<uint64_t>{sibling, panelA}));
    EXPECT_FALSE(document.ReparentNode(sibling, rootId, 0));

    ASSERT_TRUE(document.ReparentNode(leafLabel, rootId, 1));
    EXPECT_EQ(document.FindNode(leafLabel)->ParentId, rootId);
    EXPECT_EQ(document.GetChildIds(rootId), (std::vector<uint64_t>{sibling, leafLabel, panelA}));
    EXPECT_TRUE(document.GetChildIds(panelB).empty());
}

TEST(UiBuilderDocumentTests, RemoveNodeDropsSubtreeAndUndoRedoRestoresExactState)
{
    UiBuilderDocument document;
    const uint64_t rootId = document.GetRootId();
    const uint64_t panelId = document.AddNode(rootId, UiWidgetKind::Panel, "header_panel");
    const uint64_t labelId = document.AddNode(panelId, UiWidgetKind::Label, "header_title", "Title");

    UiBuilderStyle style;
    style.FlexDirection = UiFlexDirection::Row;
    style.Gap = 12.0f;
    style.Padding = UiBoxEdges::Uniform(8.0f);
    style.HasBackgroundColor = true;
    style.BackgroundColorArgb = 0xFF334455u;
    ASSERT_TRUE(document.SetStyle(panelId, style));
    EXPECT_FALSE(document.SetStyle(panelId, style));

    const std::string xmlBeforeRemove = document.ExportXml();
    const std::string cssBeforeRemove = document.ExportCss();

    ASSERT_TRUE(document.RemoveNode(panelId));
    EXPECT_EQ(document.FindNode(panelId), nullptr);
    EXPECT_EQ(document.FindNode(labelId), nullptr);
    EXPECT_EQ(document.GetNodeCount(), 1u);

    ASSERT_TRUE(document.Undo());
    EXPECT_EQ(document.ExportXml(), xmlBeforeRemove);
    EXPECT_EQ(document.ExportCss(), cssBeforeRemove);
    ASSERT_NE(document.FindNode(panelId), nullptr);
    ASSERT_NE(document.FindNode(labelId), nullptr);

    ASSERT_TRUE(document.Redo());
    EXPECT_EQ(document.GetNodeCount(), 1u);

    while (document.CanUndo())
        EXPECT_TRUE(document.Undo());
    EXPECT_EQ(document.GetNodeCount(), 1u);
    EXPECT_FALSE(document.CanUndo());

    while (document.CanRedo())
        EXPECT_TRUE(document.Redo());
    EXPECT_EQ(document.GetNodeCount(), 1u);
    EXPECT_FALSE(document.CanRedo());
}

TEST(UiBuilderDocumentTests, NewMutationClearsRedoStack)
{
    UiBuilderDocument document;
    const uint64_t rootId = document.GetRootId();
    const uint64_t buttonId = document.AddNode(rootId, UiWidgetKind::Button, "action_btn", "Run");
    ASSERT_TRUE(document.SetText(buttonId, "Start"));
    ASSERT_TRUE(document.Undo());
    EXPECT_TRUE(document.CanRedo());

    ASSERT_TRUE(document.SetText(buttonId, "Apply"));
    EXPECT_FALSE(document.CanRedo());
    EXPECT_EQ(document.FindNode(buttonId)->Text, "Apply");
}

TEST(UiBuilderDocumentTests, ExportsAndImportsXmlAndCssRoundTripDeterministically)
{
    UiBuilderDocument source;
    const uint64_t rootId = source.GetRootId();
    UiBuilderStyle rootStyle;
    rootStyle.FlexDirection = UiFlexDirection::Column;
    rootStyle.JustifyContent = UiJustifyContent::SpaceBetween;
    rootStyle.AlignItems = UiAlignItems::Center;
    rootStyle.Gap = 10.0f;
    rootStyle.Padding = UiBoxEdges{4.0f, 8.0f, 12.0f, 16.0f};
    rootStyle.Margin = UiBoxEdges{2.0f, 3.0f, 4.0f, 5.0f};
    rootStyle.Width = UiLength::Px(480.0f);
    rootStyle.Height = UiLength::Px(320.0f);
    rootStyle.HasBackgroundColor = true;
    rootStyle.BackgroundColorArgb = 0xE0202428u;
    rootStyle.HasBorderRadius = true;
    rootStyle.BorderRadius = 6.5f;
    ASSERT_TRUE(source.SetStyle(rootId, rootStyle));

    const uint64_t panelId = source.AddNode(rootId, UiWidgetKind::Panel, "toolbar_panel");
    const uint64_t labelId = source.AddNode(panelId, UiWidgetKind::Label, "title_lbl", "Save & Close <Now> \"1\" '2'");
    UiBuilderStyle labelStyle;
    labelStyle.HasTextColor = true;
    labelStyle.TextColorArgb = 0xFFFFCC00u;
    labelStyle.HasFontSize = true;
    labelStyle.FontSize = 18.0f;
    ASSERT_TRUE(source.SetStyle(labelId, labelStyle));

    const uint64_t buttonId = source.AddNode(panelId, UiWidgetKind::Button, "save_btn", "Save");
    ASSERT_TRUE(source.SetClasses(buttonId, "primary-action compact"));
    const uint64_t inputId = source.AddNode(panelId, UiWidgetKind::TextInput, "name_input");
    ASSERT_TRUE(source.SetPlaceholder(inputId, "Enter name"));
    const uint64_t sliderId = source.AddNode(rootId, UiWidgetKind::Slider, "volume_slider");
    ASSERT_TRUE(source.SetNumericValue(sliderId, 0.75f));
    const uint64_t toggleId = source.AddNode(rootId, UiWidgetKind::Toggle, "mute_toggle");
    ASSERT_TRUE(source.SetChecked(toggleId, true));
    ASSERT_NE(source.AddNode(rootId, UiWidgetKind::Image, "preview_img"), 0u);
    const uint64_t scrollId = source.AddNode(rootId, UiWidgetKind::ScrollView, "items_scroll");
    const uint64_t progressId = source.AddNode(scrollId, UiWidgetKind::ProgressBar, "load_progress");
    ASSERT_TRUE(source.SetNumericValue(progressId, 0.375f));

    const std::string exportedXml = source.ExportXml();
    const std::string exportedCss = source.ExportCss();

    UiBuilderDocument imported;
    std::string error;
    ASSERT_TRUE(imported.ImportXmlAndCss(exportedXml, exportedCss, error)) << error;
    EXPECT_EQ(imported.ExportXml(), exportedXml);
    EXPECT_EQ(imported.ExportCss(), exportedCss);

    const UiBuilderNode* importedLabel = imported.FindNodeByElementId("title_lbl");
    ASSERT_NE(importedLabel, nullptr);
    EXPECT_EQ(importedLabel->Text, "Save & Close <Now> \"1\" '2'");
    EXPECT_EQ(importedLabel->Style, labelStyle);

    const UiBuilderNode* importedRoot = imported.FindNodeByElementId("root");
    ASSERT_NE(importedRoot, nullptr);
    EXPECT_EQ(importedRoot->Style, rootStyle);

    const UiBuilderNode* importedToggle = imported.FindNodeByElementId("mute_toggle");
    ASSERT_NE(importedToggle, nullptr);
    EXPECT_TRUE(importedToggle->Checked);

    const UiBuilderNode* importedProgress = imported.FindNodeByElementId("load_progress");
    ASSERT_NE(importedProgress, nullptr);
    EXPECT_FLOAT_EQ(importedProgress->NumericValue, 0.375f);

    const UiBuilderNode* importedButton = imported.FindNodeByElementId("save_btn");
    ASSERT_NE(importedButton, nullptr);
    EXPECT_EQ(importedButton->Classes, "primary-action compact");
}

TEST(UiBuilderDocumentTests, RejectsMalformedXmlAndCssWithoutMutatingDocument)
{
    UiBuilderDocument document;
    const uint64_t buttonId = document.AddNode(document.GetRootId(), UiWidgetKind::Button, "keep_btn", "Keep");
    ASSERT_NE(buttonId, 0u);
    const std::string originalXml = document.ExportXml();
    const size_t originalUndoCount = document.GetUndoCount();

    std::string error;
    EXPECT_FALSE(document.ImportXmlAndCss("", "", error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(document.ImportXmlAndCss("   \n\t  ", "", error));
    EXPECT_FALSE(document.ImportXmlAndCss("<UIElement id=\"broken\"><Label text=\"x\"></UIElement>", "", error));
    EXPECT_FALSE(document.ImportXmlAndCss("not xml at all", "", error));
    EXPECT_FALSE(document.ImportXmlAndCss(
        "<UIElement id=\"dup\"><Label id=\"same\" /><Button id=\"same\" /></UIElement>", "", error));
    EXPECT_FALSE(document.ImportXmlAndCss("<UIElement id=\"root\" />", "#root { color: #FFFFFF;", error));
    EXPECT_FALSE(document.ImportXmlAndCss("<UIElement id=\"root\" />", "#root { invalid_declaration }", error));
    EXPECT_FALSE(document.ImportXmlAndCss("<UIElement id=\"root\" />", "#root { width: notpx; }", error));

    EXPECT_EQ(document.ExportXml(), originalXml);
    EXPECT_EQ(document.GetUndoCount(), originalUndoCount);
}

TEST(UiBuilderDocumentTests, ComputesFlexPreviewLayoutAndHitTestsDeepestWidget)
{
    UiBuilderDocument document;
    const uint64_t rootId = document.GetRootId();
    UiBuilderStyle rootStyle;
    rootStyle.FlexDirection = UiFlexDirection::Row;
    rootStyle.JustifyContent = UiJustifyContent::SpaceBetween;
    rootStyle.AlignItems = UiAlignItems::Center;
    rootStyle.Padding = UiBoxEdges::Uniform(10.0f);
    ASSERT_TRUE(document.SetStyle(rootId, rootStyle));

    const uint64_t leftBtn = document.AddNode(rootId, UiWidgetKind::Button, "left_btn", "Left");
    const uint64_t rightBtn = document.AddNode(rootId, UiWidgetKind::Button, "right_btn", "Right");
    UiBuilderStyle btnStyle;
    btnStyle.Width = UiLength::Px(100.0f);
    btnStyle.Height = UiLength::Px(40.0f);
    ASSERT_TRUE(document.SetStyle(leftBtn, btnStyle));
    ASSERT_TRUE(document.SetStyle(rightBtn, btnStyle));

    const Mathematics::Vector2 viewport{420.0f, 120.0f};
    const std::vector<UiBuilderLayoutRect> rects = document.ComputePreviewLayout(viewport);
    const UiBuilderLayoutRect* leftRect = FindLayoutRect(rects, leftBtn);
    const UiBuilderLayoutRect* rightRect = FindLayoutRect(rects, rightBtn);
    ASSERT_NE(leftRect, nullptr);
    ASSERT_NE(rightRect, nullptr);

    EXPECT_FLOAT_EQ(leftRect->Position.x, 10.0f);
    EXPECT_FLOAT_EQ(leftRect->Position.y, 40.0f);
    EXPECT_FLOAT_EQ(rightRect->Position.x, 310.0f);
    EXPECT_FLOAT_EQ(rightRect->Position.y, 40.0f);

    EXPECT_EQ(document.HitTestPreview({20.0f, 50.0f}, viewport), leftBtn);
    EXPECT_EQ(document.HitTestPreview({350.0f, 55.0f}, viewport), rightBtn);
    EXPECT_EQ(document.HitTestPreview({200.0f, 60.0f}, viewport), rootId);
}

TEST(UiBuilderDocumentTests, LoadDemoLayoutPopulatesBalancedRoundTrippingStarterUi)
{
    UiBuilderDocument demo;
    demo.LoadDemoLayout();

    constexpr const char* kExpectedIds[] = {
        "root",         "header_bar",   "title_label",   "status_badge",
        "stats_panel",  "health_label", "health_bar",    "volume_slider",
        "hints_toggle", "search_input", "actions_row",   "reset_btn",
        "apply_btn",
    };
    EXPECT_EQ(demo.GetNodeCount(), std::size(kExpectedIds));
    EXPECT_FALSE(demo.CanUndo());
    EXPECT_FALSE(demo.CanRedo());
    for (const char* id : kExpectedIds)
        EXPECT_NE(demo.FindNodeByElementId(id), nullptr) << id;

    const std::string xml = demo.ExportXml();
    const std::string css = demo.ExportCss();
    UiBuilderDocument roundTrip;
    std::string error;
    ASSERT_TRUE(roundTrip.ImportXmlAndCss(xml, css, error)) << error;
    EXPECT_EQ(roundTrip.ExportXml(), xml);
    EXPECT_EQ(roundTrip.ExportCss(), css);

    const Mathematics::Vector2 viewport{640.0f, 360.0f};
    const std::vector<UiBuilderLayoutRect> rects = demo.ComputePreviewLayout(viewport);
    ASSERT_EQ(rects.size(), std::size(kExpectedIds));
    for (const UiBuilderLayoutRect& rect : rects)
    {
        EXPECT_GE(rect.Position.x, 0.0f) << rect.NodeId;
        EXPECT_GE(rect.Position.y, 0.0f) << rect.NodeId;
        EXPECT_LE(rect.Position.x + rect.Size.x, viewport.x + 0.5f) << rect.NodeId;
        EXPECT_LE(rect.Position.y + rect.Size.y, viewport.y + 0.5f) << rect.NodeId;
    }
}

TEST(UiBuilderDocumentTests, DuplicateNodeDeepClonesSubtreeWithUniqueIdsAndUndo)
{
    UiBuilderDocument document;
    const uint64_t rootId = document.GetRootId();
    const uint64_t panelId = document.AddNode(rootId, UiWidgetKind::Panel, "card");
    const uint64_t titleId = document.AddNode(panelId, UiWidgetKind::Label, "card_title", "Hello");
    const uint64_t trailingId = document.AddNode(rootId, UiWidgetKind::Button, "after_btn", "After");
    ASSERT_NE(panelId, 0u);
    ASSERT_NE(titleId, 0u);
    ASSERT_NE(trailingId, 0u);

    const size_t undoBeforeRoot = document.GetUndoCount();
    EXPECT_EQ(document.DuplicateNode(rootId), 0u);
    EXPECT_EQ(document.DuplicateNode(999999u), 0u);
    EXPECT_EQ(document.GetUndoCount(), undoBeforeRoot);

    const uint64_t copyId = document.DuplicateNode(panelId);
    ASSERT_NE(copyId, 0u);
    EXPECT_EQ(document.GetChildIds(rootId), (std::vector<uint64_t>{panelId, copyId, trailingId}));

    const UiBuilderNode* copyNode = document.FindNode(copyId);
    ASSERT_NE(copyNode, nullptr);
    EXPECT_NE(copyNode->ElementId, "card");
    ASSERT_EQ(copyNode->ChildIds.size(), 1u);
    const UiBuilderNode* copyChild = document.FindNode(copyNode->ChildIds[0]);
    ASSERT_NE(copyChild, nullptr);
    EXPECT_NE(copyChild->ElementId, "card_title");
    EXPECT_EQ(copyChild->Text, "Hello");

    ASSERT_TRUE(document.Undo());
    EXPECT_EQ(document.GetChildIds(rootId), (std::vector<uint64_t>{panelId, trailingId}));
    EXPECT_EQ(document.FindNode(copyId), nullptr);

    ASSERT_TRUE(document.Redo());
    EXPECT_EQ(document.GetChildIds(rootId), (std::vector<uint64_t>{panelId, copyId, trailingId}));
}

TEST(UiBuilderPanelTests, RegistersDescriptorAndConstructsStandalonePanel)
{
    UiBuilderPanel::Register();
    EditorPanelDescriptor descriptor;
    ASSERT_TRUE(EditorPanelRegistry::Get().TryGetPanel(kUiBuilderPanelId, descriptor));
    EXPECT_EQ(descriptor.Title, "UI Builder");
    ASSERT_TRUE(static_cast<bool>(descriptor.Factory));

    std::unique_ptr<UIElement> panelElement = descriptor.Factory();
    ASSERT_NE(panelElement, nullptr);
    auto* builderPanel = dynamic_cast<UiBuilderPanel*>(panelElement.get());
    ASSERT_NE(builderPanel, nullptr);
    EXPECT_EQ(builderPanel->GetSelectedNodeId(), builderPanel->GetDocument().GetRootId());
}

TEST(UiBuilderPanelTests, StartsWithDefaultDemoUiLayout)
{
    UiBuilderPanel panel;
    EXPECT_EQ(panel.GetDocument().GetNodeCount(), 13u);
    EXPECT_NE(panel.GetDocument().FindNodeByElementId("header_bar"), nullptr);
    EXPECT_FALSE(panel.GetDocument().CanUndo());
    EXPECT_EQ(panel.GetSelectedNodeId(), panel.GetDocument().GetRootId());
}

TEST(UiBuilderPanelTests, FloatPropertyFieldsAndLabelsSupportDragScrubbing)
{
    auto& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
    {
        ApplicationConfig cfg{};
        cfg.AssetDirectory = ".";
        cfg.WorkspaceDirectory = ".";
        cfg.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(cfg));
    }
    AssetManager& assets = engine.GetAssetManager();
    AssetSourceDesc source{};
    source.Alias = std::string(kAssetSourceAliasEditor);
    source.Root = TestPaths::ExecutableDirectory() / "Assets";
    (void)assets.RegisterSource(source);
    assets.WaitForStartupScan(kAssetSourceAliasEditor);

    UIManager ui{nullptr, &assets};
    ui.SetLayoutSizeOverride(1280, 720);
    auto panel = std::make_unique<UiBuilderPanel>();
    UiBuilderPanel* rawPanel = panel.get();
    ui.SetRoot(std::move(panel));
    UILayoutAccess::SetLastLayoutRect(*rawPanel, 0.0f, 0.0f, 1280.0f, 720.0f);
    rawPanel->OnPostLayout();

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!rawPanel->FindById(HashStringId("UiBuilderPropGap")) &&
           std::chrono::steady_clock::now() < deadline)
    {
        if (auto* disp = ui.GetDispatcher())
            disp->Drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    constexpr const char* kFloatIds[] = {
        "UiBuilderPropGap",
        "UiBuilderPropPadding",
        "UiBuilderPropMargin",
        "UiBuilderPropWidth",
        "UiBuilderPropHeight",
        "UiBuilderPropFontSize",
        "UiBuilderPropRadius",
        "UiBuilderPropValue",
    };
    for (const char* id : kFloatIds)
    {
        auto* field = dynamic_cast<FloatField*>(rawPanel->FindById(HashStringId(id)));
        ASSERT_NE(field, nullptr) << id;
        EXPECT_TRUE(field->IsDragToChangeEnabled()) << id;
        UIElement* fieldContainer = field->GetParent();
        ASSERT_NE(fieldContainer, nullptr) << id;
        UIElement* row = fieldContainer->GetParent();
        ASSERT_NE(row, nullptr) << id;
        ASSERT_FALSE(row->GetChildren().empty()) << id;
        UIElement* labelCell = row->GetChildren()[0].get();
        ASSERT_NE(labelCell, nullptr) << id;
        ASSERT_FALSE(labelCell->GetChildren().empty()) << id;
        auto* label = dynamic_cast<Label*>(labelCell->GetChildren()[0].get());
        ASSERT_NE(label, nullptr) << id;
        EXPECT_TRUE(label->HasClass("inspector-label-draggable")) << id;
    }

    // Scrub the Gap label and confirm the document style updates live.
    auto* gapField = dynamic_cast<FloatField*>(rawPanel->FindById(HashStringId("UiBuilderPropGap")));
    ASSERT_NE(gapField, nullptr);
    auto* gapLabel = dynamic_cast<Label*>(gapField->GetParent()->GetParent()->GetChildren()[0]->GetChildren()[0].get());
    ASSERT_NE(gapLabel, nullptr);

    UIEvent down{};
    down.Id = kEventMouseDown;
    down.Button = 0;
    down.ButtonDown = true;
    down.X = 10.0f;
    down.Y = 10.0f;
    ui.OnMouseButton(0, true);
    gapLabel->DispatchEvent(down);

    UIEvent move{};
    move.Id = kEventMouseMove;
    move.Button = 0;
    move.ButtonDown = true;
    move.X = 80.0f;
    move.Y = 10.0f;
    gapLabel->DispatchEvent(move);

    UIEvent up{};
    up.Id = kEventMouseUp;
    up.Button = 0;
    up.ButtonDown = false;
    up.X = 80.0f;
    up.Y = 10.0f;
    gapLabel->DispatchEvent(up);
    ui.OnMouseButton(0, false);

    const UiBuilderNode* root = rawPanel->GetDocument().FindNode(rawPanel->GetDocument().GetRootId());
    ASSERT_NE(root, nullptr);
    EXPECT_GT(root->Style.Gap, 0.0f);
    EXPECT_FLOAT_EQ(root->Style.Gap, std::round(root->Style.Gap));
}

TEST(UiBuilderPanelTests, CanvasPreviewHidesContainerCaptionsAndSyncsTwoWayHover)
{
    auto& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
    {
        ApplicationConfig cfg{};
        cfg.AssetDirectory = ".";
        cfg.WorkspaceDirectory = ".";
        cfg.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(cfg));
    }
    AssetManager& assets = engine.GetAssetManager();
    AssetSourceDesc source{};
    source.Alias = std::string(kAssetSourceAliasEditor);
    source.Root = TestPaths::ExecutableDirectory() / "Assets";
    (void)assets.RegisterSource(source);
    assets.WaitForStartupScan(kAssetSourceAliasEditor);

    UIManager ui{nullptr, &assets};
    ui.SetLayoutSizeOverride(1280, 720);
    auto panel = std::make_unique<UiBuilderPanel>();
    UiBuilderPanel* rawPanel = panel.get();
    ui.SetRoot(std::move(panel));
    UILayoutAccess::SetLastLayoutRect(*rawPanel, 0.0f, 0.0f, 1280.0f, 720.0f);
    rawPanel->OnPostLayout();

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!rawPanel->FindById(HashStringId("UiBuilderCanvas")) &&
           std::chrono::steady_clock::now() < deadline)
    {
        if (auto* disp = ui.GetDispatcher())
            disp->Drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    UIElement* propGap = rawPanel->FindById(HashStringId("UiBuilderPropGap"));
    ASSERT_NE(propGap, nullptr);
    UIElement* propField = propGap->GetParent();
    UIElement* propRow = propField ? propField->GetParent() : nullptr;
    ASSERT_NE(propField, nullptr);
    ASSERT_NE(propRow, nullptr);
    EXPECT_TRUE(propRow->HasClass("inspector-column-row"));
    EXPECT_TRUE(propField->HasClass("inspector-column-field"));
    EXPECT_TRUE(propRow->GetChildren()[0]->HasClass("inspector-column-label-cell"));

    auto* canvasScroll = dynamic_cast<ScrollView*>(rawPanel->FindById(HashStringId("UiBuilderCanvasScroll")));
    UIElement* hierarchyContent = rawPanel->FindById(HashStringId("UiBuilderHierarchyContent"));
    UIElement* canvas = rawPanel->FindById(HashStringId("UiBuilderCanvas"));
    ASSERT_NE(canvasScroll, nullptr);
    ASSERT_NE(hierarchyContent, nullptr);
    ASSERT_NE(canvas, nullptr);
    EXPECT_EQ(canvas->GetParent(), canvasScroll->GetViewport());
    ASSERT_EQ(hierarchyContent->GetChildren().size(), 13u);
    ASSERT_EQ(canvas->GetChildren().size(), 1u);

    auto findPreviewLabel = [&](UIElement* box) -> Label* {
        if (!box)
            return nullptr;
        for (const auto& child : box->GetChildren())
        {
            if (auto* caption = dynamic_cast<Label*>(child.get()))
                return caption;
        }
        return nullptr;
    };

    std::vector<UIElement*> allPreviewNodes;
    auto collectPreviewNodes = [&](auto&& self, UIElement* element) -> void {
        if (!element)
            return;
        if (element->HasClass("ui-builder-preview-node"))
            allPreviewNodes.push_back(element);
        for (const auto& child : element->GetChildren())
            self(self, child.get());
    };
    collectPreviewNodes(collectPreviewNodes, canvas);
    ASSERT_EQ(allPreviewNodes.size(), 13u);

    auto findPreviewElement = [&](const std::string& captionText, bool requireVisible) -> UIElement* {
        for (UIElement* box : allPreviewNodes)
        {
            Label* caption = findPreviewLabel(box);
            if (!caption)
                continue;
            if (requireVisible && caption->HasClass("ui-builder-hidden"))
                continue;
            if (caption->GetText() == captionText)
                return box;
        }
        return nullptr;
    };

    auto findHierarchyRow = [&](const std::string& elementId) -> UIElement* {
        for (const auto& child : hierarchyContent->GetChildren())
        {
            if (child && !child->GetChildren().empty())
            {
                if (auto* nameLabel = dynamic_cast<Label*>(child->GetChildren()[0].get());
                    nameLabel && nameLabel->GetText() == elementId)
                    return child.get();
            }
        }
        return nullptr;
    };

    // Non-empty container captions are hidden.
    ASSERT_FALSE(canvas->GetChildren()[0]->GetChildren().empty());
    EXPECT_TRUE(canvas->GetChildren()[0]->GetChildren()[0]->HasClass("ui-builder-hidden"));
    UIElement* titlePreview = findPreviewElement("Player HUD", true);
    UIElement* badgePreview = findPreviewElement("Level 12", true);
    UIElement* healthPreview = findPreviewElement("78%", true);
    UIElement* volumePreview = findPreviewElement("65%", true);
    UIElement* hintsPreview = findPreviewElement("Show Hints", true);
    UIElement* applyPreview = findPreviewElement("Apply", true);
    ASSERT_NE(titlePreview, nullptr);
    ASSERT_NE(badgePreview, nullptr);
    EXPECT_EQ(findPreviewElement("[x] Show Hints", true), nullptr);
    EXPECT_NE(findPreviewElement("Search inventory...", true), nullptr);
    ASSERT_NE(applyPreview, nullptr);
    ASSERT_NE(healthPreview, nullptr);
    ASSERT_NE(volumePreview, nullptr);
    ASSERT_NE(hintsPreview, nullptr);

    // Children are mounted hierarchically inside their parent preview element so overflow clips cleanly.
    EXPECT_EQ(titlePreview->GetParent(), badgePreview->GetParent());
    EXPECT_NE(titlePreview->GetParent(), canvas);

    // Rich preview templates render real tracks, fills, and thumbs.
    EXPECT_TRUE(healthPreview->HasClass("ui-builder-preview-progress"));
    ASSERT_GE(healthPreview->GetChildren().size(), 2u);
    EXPECT_TRUE(healthPreview->GetChildren()[0]->HasClass("ui-builder-preview-progress-track"));
    ASSERT_FALSE(healthPreview->GetChildren()[0]->GetChildren().empty());
    EXPECT_TRUE(healthPreview->GetChildren()[0]->GetChildren()[0]->HasClass("ui-builder-preview-progress-fill"));

    EXPECT_TRUE(volumePreview->HasClass("ui-builder-preview-slider"));
    ASSERT_GE(volumePreview->GetChildren().size(), 2u);
    EXPECT_TRUE(volumePreview->GetChildren()[0]->HasClass("ui-builder-preview-slider-track"));
    ASSERT_GE(volumePreview->GetChildren()[0]->GetChildren().size(), 2u);
    EXPECT_TRUE(volumePreview->GetChildren()[0]->GetChildren()[1]->HasClass("ui-builder-preview-slider-thumb"));

    EXPECT_TRUE(hintsPreview->HasClass("ui-builder-preview-toggle"));
    ASSERT_GE(hintsPreview->GetChildren().size(), 2u);
    EXPECT_TRUE(hintsPreview->GetChildren()[0]->HasClass("ui-builder-preview-toggle-track-checked"));

    UIElement* applyRow = findHierarchyRow("apply_btn");
    UIElement* healthRow = findHierarchyRow("health_bar");
    ASSERT_NE(applyRow, nullptr);
    ASSERT_NE(healthRow, nullptr);

    const UiBuilderNode* applyNode = rawPanel->GetDocument().FindNodeByElementId("apply_btn");
    const UiBuilderNode* healthNode = rawPanel->GetDocument().FindNodeByElementId("health_bar");
    ASSERT_NE(applyNode, nullptr);
    ASSERT_NE(healthNode, nullptr);

    // Hierarchy -> Canvas hover sync.
    UIEvent enter{};
    enter.Id = kEventMouseEnter;
    UIEvent leave{};
    leave.Id = kEventMouseLeave;

    applyRow->DispatchEvent(enter);
    EXPECT_EQ(rawPanel->GetHoveredNodeId(), applyNode->Id);
    EXPECT_TRUE(applyRow->HasClass("ui-builder-tree-row-hovered"));
    EXPECT_TRUE(applyPreview->HasClass("ui-builder-preview-hovered"));

    applyRow->DispatchEvent(leave);
    EXPECT_EQ(rawPanel->GetHoveredNodeId(), 0u);
    EXPECT_FALSE(applyRow->HasClass("ui-builder-tree-row-hovered"));
    EXPECT_FALSE(applyPreview->HasClass("ui-builder-preview-hovered"));

    // Canvas -> Hierarchy hover sync.
    healthPreview->DispatchEvent(enter);
    EXPECT_EQ(rawPanel->GetHoveredNodeId(), healthNode->Id);
    EXPECT_TRUE(healthPreview->HasClass("ui-builder-preview-hovered"));
    EXPECT_TRUE(healthRow->HasClass("ui-builder-tree-row-hovered"));

    // Selecting a node clears stale hover highlight instead of leaving double outlines.
    rawPanel->SelectNode(applyNode->Id);
    EXPECT_EQ(rawPanel->GetHoveredNodeId(), 0u);

    // Hovering the already-selected node does not apply hover outline on top of selection.
    rawPanel->SetHoveredNode(applyNode->Id);
    EXPECT_EQ(rawPanel->GetHoveredNodeId(), 0u);

    // Canvas mouse-leave clears hover state.
    rawPanel->SetHoveredNode(healthNode->Id);
    EXPECT_EQ(rawPanel->GetHoveredNodeId(), healthNode->Id);
    canvas->DispatchEvent(leave);
    EXPECT_EQ(rawPanel->GetHoveredNodeId(), 0u);

    // Move Up / Move Down buttons reflect sibling bounds and reorder deterministically.
    auto* moveUpBtn = dynamic_cast<Button*>(rawPanel->FindById(HashStringId("UiBuilderMoveUp")));
    auto* moveDownBtn = dynamic_cast<Button*>(rawPanel->FindById(HashStringId("UiBuilderMoveDown")));
    ASSERT_NE(moveUpBtn, nullptr);
    ASSERT_NE(moveDownBtn, nullptr);
    EXPECT_TRUE(moveUpBtn->IsEnabled());
    EXPECT_FALSE(moveDownBtn->IsEnabled());

    const UiBuilderNode* resetNode = rawPanel->GetDocument().FindNodeByElementId("reset_btn");
    ASSERT_NE(resetNode, nullptr);
    rawPanel->SelectNode(resetNode->Id);
    EXPECT_FALSE(moveUpBtn->IsEnabled());
    EXPECT_TRUE(moveDownBtn->IsEnabled());
    UIEvent click{};
    click.Id = kEventButtonClick;
    moveDownBtn->DispatchEvent(click);
    EXPECT_EQ(rawPanel->GetDocument().GetChildIds(resetNode->ParentId),
              (std::vector<uint64_t>{applyNode->Id, resetNode->Id}));

    // Export drawer starts collapsed and toggles open on click.
    UIElement* exportSection = rawPanel->FindById(HashStringId("UiBuilderExportSection"));
    auto* exportBtn = dynamic_cast<Button*>(rawPanel->FindById(HashStringId("UiBuilderExport")));
    ASSERT_NE(exportSection, nullptr);
    ASSERT_NE(exportBtn, nullptr);
    EXPECT_TRUE(exportSection->HasClass("ui-builder-hidden"));
    exportBtn->DispatchEvent(click);
    EXPECT_FALSE(exportSection->HasClass("ui-builder-hidden"));

    // Export preview is read-only, mounted inside its ScrollView content viewport, populated,
    // and keeps its selection on right-click for the clipboard context menu.
    auto* exportScroll = dynamic_cast<ScrollView*>(rawPanel->FindById(HashStringId("UiBuilderExportScroll")));
    auto* exportArea = dynamic_cast<TextArea*>(rawPanel->FindById(HashStringId("UiBuilderExportOutput")));
    ASSERT_NE(exportScroll, nullptr);
    ASSERT_NE(exportArea, nullptr);
    EXPECT_TRUE(exportArea->IsReadOnly());
    EXPECT_EQ(exportArea->GetParent(), exportScroll->GetViewport());
    EXPECT_TRUE(exportArea->GetValue().starts_with("<!-- XML -->"));
    exportArea->SetSelection(0, 12);
    ASSERT_EQ(exportArea->GetSelectedText(), "<!-- XML -->");
    UIEvent rightDown{};
    rightDown.Id = kEventMouseDown;
    rightDown.Button = 1;
    rightDown.X = exportArea->GetLayoutX() + 2.0f;
    rightDown.Y = exportArea->GetLayoutY() + 2.0f;
    rightDown.Target = exportArea;
    exportArea->DispatchEvent(rightDown);
    EXPECT_EQ(exportArea->GetSelectedText(), "<!-- XML -->");
}

TEST(UiBuilderDocumentTests, AutoHeightContainerWrapsChildrenAndExpandsRootPreview)
{
    UiBuilderDocument document;
    const uint64_t rootId = document.GetRootId();
    const uint64_t scrollId = document.AddNode(rootId, UiWidgetKind::ScrollView, "items_scroll");
    UiBuilderStyle scrollStyle;
    scrollStyle.Gap = 8.0f;
    scrollStyle.Padding = UiBoxEdges::Uniform(6.0f);
    ASSERT_TRUE(document.SetStyle(scrollId, scrollStyle));

    for (int i = 0; i < 6; ++i)
        ASSERT_NE(document.AddNode(scrollId, UiWidgetKind::Button, "item_" + std::to_string(i)), 0u);

    const std::vector<UiBuilderLayoutRect> rects = document.ComputePreviewLayout({400.0f, 120.0f});
    const UiBuilderLayoutRect* scrollRect = FindLayoutRect(rects, scrollId);
    const UiBuilderLayoutRect* rootRect = FindLayoutRect(rects, rootId);
    ASSERT_NE(scrollRect, nullptr);
    ASSERT_NE(rootRect, nullptr);

    // 6 buttons x 32px + 5 gaps x 8px + 12px padding = 244px
    EXPECT_FLOAT_EQ(scrollRect->Size.y, 244.0f);
    EXPECT_GE(rootRect->Size.y, 244.0f);
}

TEST(UiBuilderPanelTests, EmptyTextInputDisplaysElementIdAsPlaceholderCaption)
{
    auto& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
    {
        ApplicationConfig cfg{};
        cfg.AssetDirectory = ".";
        cfg.WorkspaceDirectory = ".";
        cfg.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(cfg));
    }
    AssetManager& assets = engine.GetAssetManager();
    AssetSourceDesc source{};
    source.Alias = std::string(kAssetSourceAliasEditor);
    source.Root = TestPaths::ExecutableDirectory() / "Assets";
    (void)assets.RegisterSource(source);
    assets.WaitForStartupScan(kAssetSourceAliasEditor);

    UIManager ui{nullptr, &assets};
    ui.SetLayoutSizeOverride(1280, 720);
    auto panel = std::make_unique<UiBuilderPanel>();
    UiBuilderPanel* rawPanel = panel.get();
    ui.SetRoot(std::move(panel));
    UILayoutAccess::SetLastLayoutRect(*rawPanel, 0.0f, 0.0f, 1280.0f, 720.0f);
    rawPanel->OnPostLayout();

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!rawPanel->FindById(HashStringId("UiBuilderCanvas")) &&
           std::chrono::steady_clock::now() < deadline)
    {
        if (auto* disp = ui.GetDispatcher())
            disp->Drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    const uint64_t inputId =
        rawPanel->GetDocument().AddNode(rawPanel->GetDocument().GetRootId(), UiWidgetKind::TextInput, "name_field");
    ASSERT_NE(inputId, 0u);
    rawPanel->SelectNode(inputId);

    UIElement* canvas = rawPanel->FindById(HashStringId("UiBuilderCanvas"));
    ASSERT_NE(canvas, nullptr);

    Label* foundCaption = nullptr;
    auto findCaption = [&](auto&& self, UIElement* element) -> void {
        if (!element || foundCaption)
            return;
        if (auto* label = dynamic_cast<Label*>(element); label && label->GetText() == "name_field")
        {
            foundCaption = label;
            return;
        }
        for (const auto& child : element->GetChildren())
            self(self, child.get());
    };
    findCaption(findCaption, canvas);
    ASSERT_NE(foundCaption, nullptr);
    EXPECT_TRUE(foundCaption->HasClass("ui-builder-preview-caption-placeholder"));
}

} // namespace
} // namespace GameEngine::Editor
