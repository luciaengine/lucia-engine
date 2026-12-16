#include "Assets/AssetManager.h"
#include "Assets/EditorAssetRegistrations.h"
#include "Core/Engine.h"
#include "Editor/Registries/EditorAssistantBridge.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "PerformanceBudget/PerformanceBudgetModel.h"
#include "PerformanceBudget/PerformanceBudgetPanel.h"
#include "PerformanceBudget/PerformanceBudgetState.h"
#include "PerformanceBudget/ScenePerformanceBudgetWidget.h"
#include "StagedTestPaths.h"
#include "TestTempDir.h"
#include "Types/StringId.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ProgressBar.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextArea.h"
#include "UI/Internal/LayoutAccess.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"
#include "UI/UiDispatcher.h"

#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

namespace GameEngine::Editor
{
namespace
{

void CollectByClass(UIElement& root, const std::string& className, std::vector<UIElement*>& out)
{
    for (const auto& child : root.GetChildren())
    {
        if (!child)
            continue;
        if (child->HasClass(className))
            out.push_back(child.get());
        CollectByClass(*child, className, out);
    }
}

PerformanceBudgetSample MakeHeavySceneSample()
{
    PerformanceBudgetSample sample;
    sample.EntityCount = 3200;
    sample.MeshRendererCount = 1400;
    sample.SkinnedMeshCount = 48;
    sample.ShadowCastingMeshCount = 900;
    sample.ShadowCastingLightCount = 5;
    sample.DirectionalShadowCascades = 4;
    sample.PunctualShadowLightCount = 4;
    sample.ActiveLightCount = 24;
    sample.ReflectionProbeCount = 6;
    sample.PlanarReflectionCount = 2;
    sample.DdgiVolumeCount = 1;
    sample.PostProcessVolumeCount = 3;
    sample.DecalCount = 20;
    sample.ForestStandCount = 2;
    sample.HighPolyMeshesWithoutLodCount = 12;
    sample.EstimatedSceneTriangles = 2400000;
    sample.DrawCalls = 1800;
    sample.RenderPasses = 45;
    sample.RenderBarriers = 90;
    sample.VramTotalBytes = 3600ull * 1024ull * 1024ull;
    sample.PhysicsBodyCount = 450;
    sample.TopHeavyMeshes = {
        {"HeroCathedralMesh", 820000, false},
        {"FoliageCanopyCluster", 410000, true},
    };
    return sample;
}

class PerformanceBudgetUiTests : public ::testing::Test
{
protected:
    std::filesystem::path m_Root;

    void SetUp() override
    {
        PerformanceBudgetState::Get().ResetForTesting();
        m_Root = TestUtils::MakeUniqueTempDirectory("ge_perf_budget_ui");
        const std::filesystem::path editorSourceAssets =
            std::filesystem::path(GE_EDITOR_SOURCE_DIR) / "Assets";
        const std::filesystem::path editorRoot = m_Root / "Editor";
        std::filesystem::create_directories(m_Root / "Project");
        std::filesystem::create_directories(editorRoot / "UI/controls/PerformanceBudget");
        std::filesystem::create_directories(editorRoot / "UI/panels/PerformanceBudget");

        std::filesystem::copy_file(
            editorSourceAssets / "UI/controls/PerformanceBudget/ScenePerformanceBudgetWidget.uxml",
            editorRoot / "UI/controls/PerformanceBudget/ScenePerformanceBudgetWidget.uxml");
        std::filesystem::copy_file(
            editorSourceAssets / "UI/controls/PerformanceBudget/ScenePerformanceBudgetWidget.css",
            editorRoot / "UI/controls/PerformanceBudget/ScenePerformanceBudgetWidget.css");
        std::filesystem::copy_file(
            editorSourceAssets / "UI/panels/PerformanceBudget/PerformanceBudgetPanel.uxml",
            editorRoot / "UI/panels/PerformanceBudget/PerformanceBudgetPanel.uxml");
        std::filesystem::copy_file(
            editorSourceAssets / "UI/panels/PerformanceBudget/PerformanceBudgetPanel.css",
            editorRoot / "UI/panels/PerformanceBudget/PerformanceBudgetPanel.css");

        EngineCore& engine = EngineCore::GetInstance();
        ASSERT_FALSE(engine.IsInitialized());
        ApplicationConfig config{};
        config.AssetDirectory = (m_Root / "Project").string();
        config.WorkspaceDirectory = m_Root.string();
        config.EnableEditor = true;
        ASSERT_TRUE(engine.Initialize(config));
        RegisterEditorAssetTypes(engine.GetAssetManager().GetAssetTypeRegistry());

        AssetSourceDesc editorSource{};
        editorSource.Alias = "editor";
        editorSource.Root = editorRoot;
        ASSERT_TRUE(engine.GetAssetManager().RegisterSource(editorSource));
        engine.GetAssetManager().WaitForStartupScan("editor");
    }

    void TearDown() override
    {
        EditorPanelRegistry::Get().SetPanelOpener({});
        EditorPanelRegistry::Get().SetPanelCloser({});
        EditorAssistantBridge::Get().SetPromptHandler({});
        PerformanceBudgetState::Get().ResetForTesting();
        EngineCore::GetInstance().Shutdown();
        std::error_code error;
        std::filesystem::remove_all(m_Root, error);
    }
};

} // namespace

TEST(PerformanceBudgetModelTests, ProfilesExposeSteamDeckAndSteamMachineWithDistinctBudgets)
{
    const PlatformProfile* deck = FindPlatformProfile(TargetPlatform::SteamDeck);
    const PlatformProfile* machine = FindPlatformProfile(TargetPlatform::SteamMachine);
    ASSERT_NE(deck, nullptr);
    ASSERT_NE(machine, nullptr);
    EXPECT_EQ(deck->DisplayName, "Steam Deck");
    EXPECT_EQ(machine->DisplayName, "Steam Machine");
    EXPECT_GT(machine->TargetVramMiB, deck->TargetVramMiB);
    EXPECT_GT(machine->TrianglesPerMs, deck->TrianglesPerMs);
    EXPECT_GT(machine->DrawCallsPerMs, deck->DrawCallsPerMs);
    EXPECT_EQ(ParsePlatformId(PlatformId(TargetPlatform::SteamDeck)), TargetPlatform::SteamDeck);
    EXPECT_EQ(ParsePlatformId(PlatformId(TargetPlatform::SteamMachine)), TargetPlatform::SteamMachine);
    EXPECT_EQ(ParsePlatformId("unknown"), TargetPlatform::None);
}

TEST(PerformanceBudgetModelTests, EmptySceneFitsBudgetWhileHeavySceneExceedsSteamDeck60Fps)
{
    const PerformanceBudgetSample emptySample;
    const PerformanceBudgetReport emptyDeck =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 60, emptySample);
    EXPECT_FALSE(emptyDeck.IsOverBudget);
    EXPECT_GE(emptyDeck.LikelihoodPercent, 85.0f);
    EXPECT_EQ(emptyDeck.OverallSeverity, BudgetSeverity::Good);

    const PerformanceBudgetSample heavy = MakeHeavySceneSample();
    const PerformanceBudgetReport heavyDeck60 =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 60, heavy);
    EXPECT_TRUE(heavyDeck60.IsOverBudget);
    EXPECT_GT(heavyDeck60.OverBudgetMs, 0.0f);
    EXPECT_LT(heavyDeck60.LikelihoodPercent, 50.0f);
    EXPECT_EQ(heavyDeck60.OverallSeverity, BudgetSeverity::OverBudget);

    const PerformanceBudgetReport heavyDeck30 =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 30, heavy);
    EXPECT_GT(heavyDeck30.LikelihoodPercent, heavyDeck60.LikelihoodPercent);

    const PerformanceBudgetReport heavyMachine60 =
        EvaluatePerformanceBudget(TargetPlatform::SteamMachine, 60, heavy);
    EXPECT_LT(heavyMachine60.EstimatedFrameMs, heavyDeck60.EstimatedFrameMs);
    EXPECT_GT(heavyMachine60.LikelihoodPercent, heavyDeck60.LikelihoodPercent);
}

TEST(PerformanceBudgetModelTests, CostDriversAreSortedDescendingAndCarrySpecificTips)
{
    const PerformanceBudgetSample heavy = MakeHeavySceneSample();
    const PerformanceBudgetReport report =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 60, heavy);

    ASSERT_EQ(report.Categories.size(), 6u);
    for (std::size_t i = 1; i < report.Categories.size(); ++i)
        EXPECT_GE(report.Categories[i - 1].EstimatedMs, report.Categories[i].EstimatedMs);

    const std::string prompt = BuildPerformanceFixPrompt(report, heavy);
    EXPECT_NE(prompt.find("Steam Deck"), std::string::npos);
    EXPECT_NE(prompt.find("60 FPS"), std::string::npos);
    EXPECT_NE(prompt.find("HeroCathedralMesh"), std::string::npos);
    EXPECT_NE(prompt.find(report.Categories.front().Name), std::string::npos);
}

TEST(PerformanceBudgetModelTests, HigherResolutionIncreasesEstimatedFrameTimeAndAppearsInPrompt)
{
    const PerformanceBudgetSample heavy = MakeHeavySceneSample();

    const PerformanceBudgetReport deckDefault =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 60, heavy, TargetResolution::Native);
    EXPECT_EQ(deckDefault.EffectiveResolution, TargetResolution::P800);
    EXPECT_EQ(deckDefault.ResolutionWidth, 1280u);
    EXPECT_EQ(deckDefault.ResolutionHeight, 800u);

    const PerformanceBudgetReport machineDefault =
        EvaluatePerformanceBudget(TargetPlatform::SteamMachine, 60, heavy, TargetResolution::Native);
    EXPECT_EQ(machineDefault.EffectiveResolution, TargetResolution::P1080);
    EXPECT_EQ(machineDefault.ResolutionWidth, 1920u);
    EXPECT_EQ(machineDefault.ResolutionHeight, 1080u);

    const PerformanceBudgetReport machine4K =
        EvaluatePerformanceBudget(TargetPlatform::SteamMachine, 60, heavy, TargetResolution::P2160);
    EXPECT_GT(machine4K.EstimatedFrameMs, machineDefault.EstimatedFrameMs);
    EXPECT_LT(machine4K.LikelihoodPercent, machineDefault.LikelihoodPercent);

    const PerformanceBudgetReport deck720p =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 60, heavy, TargetResolution::P720);
    const PerformanceBudgetReport deck1440p =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 60, heavy, TargetResolution::P1440);
    EXPECT_LT(deck720p.EstimatedFrameMs, deck1440p.EstimatedFrameMs);

    const std::string prompt4K = BuildPerformanceFixPrompt(machine4K, heavy);
    EXPECT_NE(prompt4K.find("3840x2160"), std::string::npos);
}

TEST_F(PerformanceBudgetUiTests, ToolbarWidgetControlsPlatformSliderBarAndWarningButton)
{
    std::string openedPanelId;
    EditorPanelRegistry::Get().SetPanelOpener(
        [&openedPanelId](const std::string& panelId) { openedPanelId = panelId; });

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};
    auto widgetOwned = std::make_unique<ScenePerformanceBudgetWidget>();
    ScenePerformanceBudgetWidget* widget = widgetOwned.get();
    manager.SetRoot(std::move(widgetOwned));

    auto* dropdown = dynamic_cast<Dropdown*>(widget->FindById("PerfBudgetPlatformDropdown"_sid));
    auto* slider = dynamic_cast<Slider*>(widget->FindById("PerfBudgetFpsSlider"_sid));
    auto* fpsLabel = dynamic_cast<Label*>(widget->FindById("PerfBudgetFpsLabel"_sid));
    UIElement* estimateGroup = widget->FindById("PerfBudgetEstimateGroup"_sid);
    auto* likelihoodBar = dynamic_cast<ProgressBar*>(widget->FindById("PerfBudgetLikelihoodBar"_sid));
    auto* likelihoodLabel = dynamic_cast<Label*>(widget->FindById("PerfBudgetLikelihoodLabel"_sid));
    auto* warningBtn = dynamic_cast<Button*>(widget->FindById("PerfBudgetWarningBtn"_sid));

    ASSERT_NE(dropdown, nullptr);
    ASSERT_NE(slider, nullptr);
    ASSERT_NE(fpsLabel, nullptr);
    ASSERT_NE(estimateGroup, nullptr);
    ASSERT_NE(likelihoodBar, nullptr);
    ASSERT_NE(likelihoodLabel, nullptr);
    ASSERT_NE(warningBtn, nullptr);

    // Initially no platform selected: likelihood bar and warning icon are hidden.
    EXPECT_TRUE(estimateGroup->HasClass("hidden"));
    EXPECT_TRUE(warningBtn->HasClass("hidden"));
    EXPECT_EQ(fpsLabel->GetText(), "60 fps");

    // Select Steam Deck with light scene: progress bar appears, warning stays hidden.
    dropdown->SetSelectedValue("steam_deck");
    EXPECT_FALSE(estimateGroup->HasClass("hidden"));
    EXPECT_TRUE(warningBtn->HasClass("hidden"));
    EXPECT_GT(likelihoodBar->GetValue(), 80.0f);

    // Inject heavy scene over budget: yellow warning button becomes visible.
    PerformanceBudgetState::Get().SetSampleForTesting(MakeHeavySceneSample());
    EXPECT_FALSE(warningBtn->HasClass("hidden"));
    EXPECT_LT(likelihoodBar->GetValue(), 50.0f);
    EXPECT_TRUE(likelihoodBar->HasClass("perf-budget-bar-over"));

    // Clicking the warning button opens the overview panel.
    warningBtn->TriggerClick();
    EXPECT_EQ(openedPanelId, kPerformanceBudgetPanelId);

    // Changing FPS budget slider updates readout and recalculates likelihood.
    const float prevLikelihood = likelihoodBar->GetValue();
    slider->SetValue(30.0f);
    EXPECT_EQ(fpsLabel->GetText(), "30 fps");
    EXPECT_GT(likelihoodBar->GetValue(), prevLikelihood);

    // Switching to Steam Machine increases likelihood for the same scene.
    const float deckLikelihood = likelihoodBar->GetValue();
    dropdown->SetSelectedValue("steam_machine");
    EXPECT_GT(likelihoodBar->GetValue(), deckLikelihood);
}

TEST_F(PerformanceBudgetUiTests, OverviewPanelShowsDriversAskAiAndCancelActions)
{
    std::string sentPrompt;
    EditorAssistantBridge::Get().SetPromptHandler(
        [&sentPrompt](std::string prompt) { sentPrompt = std::move(prompt); });

    std::string closedPanelId;
    EditorPanelRegistry::Get().SetPanelCloser(
        [&closedPanelId](const std::string& panelId) { closedPanelId = panelId; });

    PerformanceBudgetState::Get().SetPlatform(TargetPlatform::SteamDeck);
    PerformanceBudgetState::Get().CommitTargetFps(60);
    PerformanceBudgetState::Get().SetSampleForTesting(MakeHeavySceneSample());

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};
    auto panelOwned = std::make_unique<PerformanceBudgetPanel>();
    PerformanceBudgetPanel* panel = panelOwned.get();
    manager.SetRoot(std::move(panelOwned));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 480.0f, 700.0f);
    panel->OnPostLayout();

    Label* headline = nullptr;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        manager.GetDispatcher()->Drain();
        headline = dynamic_cast<Label*>(panel->FindById("PerfBudgetStatusHeadline"_sid));
        if (headline && headline->GetText().find("Over budget") != std::string::npos)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    ASSERT_NE(headline, nullptr) << "PerformanceBudgetPanel layout did not bind";
    EXPECT_NE(headline->GetText().find("Steam Deck"), std::string::npos);

    auto* askAiBtn = dynamic_cast<Button*>(panel->FindById("PerfBudgetAskAiBtn"_sid));
    auto* cancelBtn = dynamic_cast<Button*>(panel->FindById("PerfBudgetCancelBtn"_sid));
    auto* feedback = dynamic_cast<Label*>(panel->FindById("PerfBudgetActionFeedback"_sid));
    ASSERT_NE(askAiBtn, nullptr);
    ASSERT_NE(cancelBtn, nullptr);
    ASSERT_NE(feedback, nullptr);

    std::vector<UIElement*> driverCards;
    CollectByClass(*panel, "perf-budget-driver-card", driverCards);
    EXPECT_EQ(driverCards.size(), 6u);

    std::vector<UIElement*> heavyRows;
    CollectByClass(*panel, "perf-budget-heavy-row", heavyRows);
    EXPECT_EQ(heavyRows.size(), 2u);

    askAiBtn->TriggerClick();
    EXPECT_NE(sentPrompt.find("Steam Deck"), std::string::npos);
    EXPECT_NE(sentPrompt.find("HeroCathedralMesh"), std::string::npos);
    EXPECT_FALSE(feedback->HasClass("hidden"));

    cancelBtn->TriggerClick();
    EXPECT_EQ(closedPanelId, kPerformanceBudgetPanelId);
}

TEST(PerformanceBudgetModelTests, UnsupportedFeaturesWarnOnSteamDeckAndClearOnSteamMachine)
{
    PerformanceBudgetSample sample;
    sample.UsesPathTracing = true;
    sample.UsesRayTracedShadows = true;
    sample.UsesRayTracedReflections = true;
    sample.UsesRayTracedAO = true;
    sample.ProjectMsaaSamples = 8;

    const PerformanceBudgetReport deck =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 60, sample);
    EXPECT_FALSE(deck.IsOverBudget);
    EXPECT_TRUE(deck.HasWarnings());
    EXPECT_EQ(deck.OverallSeverity, BudgetSeverity::Tight);
    ASSERT_EQ(deck.UnsupportedFeatures.size(), 5u);

    const std::string prompt = BuildPerformanceFixPrompt(deck, sample);
    EXPECT_NE(prompt.find("Unsupported features on Steam Deck"), std::string::npos);
    EXPECT_NE(prompt.find("Path Tracing"), std::string::npos);
    EXPECT_NE(prompt.find("8x MSAA"), std::string::npos);

    const PerformanceBudgetReport machine =
        EvaluatePerformanceBudget(TargetPlatform::SteamMachine, 60, sample);
    EXPECT_FALSE(machine.HasWarnings());
    EXPECT_TRUE(machine.UnsupportedFeatures.empty());
    EXPECT_EQ(machine.OverallSeverity, BudgetSeverity::Good);
}

TEST_F(PerformanceBudgetUiTests, ToolbarAndPanelWarnOnUnsupportedPlatformFeatures)
{
    std::string sentPrompt;
    EditorAssistantBridge::Get().SetPromptHandler(
        [&sentPrompt](std::string prompt) { sentPrompt = std::move(prompt); });

    PerformanceBudgetSample lightUnsupported;
    lightUnsupported.UsesPathTracing = true;
    lightUnsupported.UsesRayTracedShadows = true;

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};

    auto widgetOwned = std::make_unique<ScenePerformanceBudgetWidget>();
    ScenePerformanceBudgetWidget* widget = widgetOwned.get();
    auto panelOwned = std::make_unique<PerformanceBudgetPanel>();
    PerformanceBudgetPanel* panel = panelOwned.get();

    auto rootOwned = std::make_unique<UIElement>();
    UIElement* root = rootOwned.get();
    root->AddChild(std::move(widgetOwned));
    root->AddChild(std::move(panelOwned));
    manager.SetRoot(std::move(rootOwned));

    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 480.0f, 700.0f);
    panel->OnPostLayout();

    PerformanceBudgetState::Get().SetPlatform(TargetPlatform::SteamDeck);
    PerformanceBudgetState::Get().CommitTargetFps(60);
    PerformanceBudgetState::Get().SetSampleForTesting(lightUnsupported);

    auto* warningBtn = dynamic_cast<Button*>(widget->FindById("PerfBudgetWarningBtn"_sid));
    ASSERT_NE(warningBtn, nullptr);
    EXPECT_FALSE(warningBtn->HasClass("hidden"));

    Label* headline = nullptr;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        manager.GetDispatcher()->Drain();
        headline = dynamic_cast<Label*>(panel->FindById("PerfBudgetStatusHeadline"_sid));
        if (headline && headline->GetText().find("unavailable") != std::string::npos)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    ASSERT_NE(headline, nullptr);
    EXPECT_NE(headline->GetText().find("2 feature(s) unavailable on Steam Deck"), std::string::npos);

    std::vector<UIElement*> unsupportedCards;
    CollectByClass(*panel, "perf-budget-unsupported-card", unsupportedCards);
    EXPECT_EQ(unsupportedCards.size(), 2u);

    auto* askAiBtn = dynamic_cast<Button*>(panel->FindById("PerfBudgetAskAiBtn"_sid));
    ASSERT_NE(askAiBtn, nullptr);
    askAiBtn->TriggerClick();
    EXPECT_NE(sentPrompt.find("Path Tracing"), std::string::npos);
    EXPECT_NE(sentPrompt.find("Ray-Traced Directional Shadows"), std::string::npos);

    // Switching to Steam Machine clears the unsupported feature warnings.
    auto* dropdown = dynamic_cast<Dropdown*>(widget->FindById("PerfBudgetPlatformDropdown"_sid));
    ASSERT_NE(dropdown, nullptr);
    dropdown->SetSelectedValue("steam_machine");
    EXPECT_TRUE(warningBtn->HasClass("hidden"));

    unsupportedCards.clear();
    CollectByClass(*panel, "perf-budget-unsupported-card", unsupportedCards);
    EXPECT_TRUE(unsupportedCards.empty());
}

TEST_F(PerformanceBudgetUiTests, OverviewPanelSupportsCopyPromptAndSendToBuiltInAssistant)
{
    std::string sentPrompt;
    EditorAssistantBridge::Get().SetPromptHandler(
        [&sentPrompt](std::string prompt) { sentPrompt = std::move(prompt); });

    PerformanceBudgetState::Get().SetPlatform(TargetPlatform::SteamDeck);
    PerformanceBudgetState::Get().CommitTargetFps(60);
    PerformanceBudgetState::Get().SetSampleForTesting(MakeHeavySceneSample());

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};
    auto panelOwned = std::make_unique<PerformanceBudgetPanel>();
    PerformanceBudgetPanel* panel = panelOwned.get();

    std::string copiedPrompt;
    panel->SetClipboardWriterForTesting([&copiedPrompt](const std::string& text) {
        copiedPrompt = text;
    });

    manager.SetRoot(std::move(panelOwned));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 480.0f, 700.0f);
    panel->OnPostLayout();

    Foldout* foldout = nullptr;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        manager.GetDispatcher()->Drain();
        foldout = dynamic_cast<Foldout*>(panel->FindById("PerfBudgetPromptFoldout"_sid));
        if (foldout)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    ASSERT_NE(foldout, nullptr) << "PerformanceBudgetPanel layout did not bind";
    EXPECT_FALSE(foldout->IsExpanded());

    auto* promptText = dynamic_cast<TextArea*>(panel->FindById("PerfBudgetPromptText"_sid));
    auto* copyBtn = dynamic_cast<Button*>(panel->FindById("PerfBudgetCopyPromptBtn"_sid));
    auto* askAiBtn = dynamic_cast<Button*>(panel->FindById("PerfBudgetAskAiBtn"_sid));
    auto* feedback = dynamic_cast<Label*>(panel->FindById("PerfBudgetActionFeedback"_sid));
    ASSERT_NE(promptText, nullptr);
    ASSERT_NE(copyBtn, nullptr);
    ASSERT_NE(askAiBtn, nullptr);
    ASSERT_NE(feedback, nullptr);

    foldout->Expand();
    EXPECT_TRUE(foldout->IsExpanded());
    EXPECT_NE(promptText->GetValue().find("Steam Deck"), std::string::npos);
    EXPECT_NE(promptText->GetValue().find("HeroCathedralMesh"), std::string::npos);

    copyBtn->TriggerClick();
    EXPECT_EQ(copiedPrompt, promptText->GetValue());
    EXPECT_FALSE(feedback->HasClass("hidden"));
    EXPECT_NE(feedback->GetText().find("copied to clipboard"), std::string::npos);

    const std::string customPrompt = promptText->GetValue() + "\nKeep shadows soft on hero props.";
    promptText->SetValue(customPrompt);

    copiedPrompt.clear();
    copyBtn->TriggerClick();
    EXPECT_EQ(copiedPrompt, customPrompt);

    askAiBtn->TriggerClick();
    EXPECT_EQ(sentPrompt, customPrompt);
    EXPECT_NE(feedback->GetText().find("AI Assistant"), std::string::npos);
}

TEST_F(PerformanceBudgetUiTests, OverviewPanelResolutionDropdownUpdatesBudgetEstimate)
{
    PerformanceBudgetState::Get().SetPlatform(TargetPlatform::SteamDeck);
    PerformanceBudgetState::Get().CommitTargetFps(60);
    PerformanceBudgetState::Get().SetSampleForTesting(MakeHeavySceneSample());

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};
    auto panelOwned = std::make_unique<PerformanceBudgetPanel>();
    PerformanceBudgetPanel* panel = panelOwned.get();
    manager.SetRoot(std::move(panelOwned));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 480.0f, 700.0f);
    panel->OnPostLayout();

    Dropdown* resolutionDropdown = nullptr;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        manager.GetDispatcher()->Drain();
        resolutionDropdown = dynamic_cast<Dropdown*>(panel->FindById("PerfBudgetResolutionDropdown"_sid));
        if (resolutionDropdown)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    ASSERT_NE(resolutionDropdown, nullptr) << "PerformanceBudgetPanel resolution dropdown did not bind";
    auto* timingSummary = dynamic_cast<Label*>(panel->FindById("PerfBudgetTimingSummary"_sid));
    ASSERT_NE(timingSummary, nullptr);

    const float initialEstimateMs = PerformanceBudgetState::Get().GetReport().EstimatedFrameMs;

    resolutionDropdown->SetSelectedIndex(5);
    EXPECT_EQ(PerformanceBudgetState::Get().GetResolution(), TargetResolution::P2160);
    EXPECT_GT(PerformanceBudgetState::Get().GetReport().EstimatedFrameMs, initialEstimateMs);
    EXPECT_NE(timingSummary->GetText().find("3840x2160"), std::string::npos);
}

} // namespace GameEngine::Editor
