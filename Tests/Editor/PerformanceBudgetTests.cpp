#include "Assets/AssetManager.h"
#include "Assets/EditorAssetRegistrations.h"
#include "Components/Name.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "Components/Transform.h"
#include "Core/DebugMetrics.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Editor/Registries/EditorAssistantBridge.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "GaussianSplatting/SplatCloud.h"
#include "PerformanceBudget/PerformanceBudgetModel.h"
#include "PerformanceBudget/PerformanceBudgetPanel.h"
#include "PerformanceBudget/PerformanceBudgetSampler.h"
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
#include "UI/Controls/Toggle.h"
#include "UI/Internal/LayoutAccess.h"
#include "UI/Parsers/CSSParser.h"
#include "UI/ResolvedStyle.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"
#include "UI/UIStyle.h"
#include "UI/UiDispatcher.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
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
            editorSourceAssets / "UI/controls/PerformanceBudget/PerformanceBudgetWarningCard.uxml",
            editorRoot / "UI/controls/PerformanceBudget/PerformanceBudgetWarningCard.uxml");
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
        Debug::DebugMetrics::Get().ClearAll();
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

    // Default platform is Steam Deck: progress bar appears, warning stays hidden on light scene.
    EXPECT_EQ(PerformanceBudgetState::Get().GetPlatform(), TargetPlatform::SteamDeck);
    EXPECT_EQ(dropdown->GetSelectedValue(), "steam_deck");
    EXPECT_FALSE(estimateGroup->HasClass("hidden"));
    EXPECT_TRUE(warningBtn->HasClass("hidden"));
    EXPECT_EQ(fpsLabel->GetText(), "60 fps");
    EXPECT_GT(likelihoodBar->GetValue(), 80.0f);

    // Selecting No Target hides likelihood bar and warning icon; Steam Deck restores them.
    dropdown->SetSelectedValue("none");
    EXPECT_TRUE(estimateGroup->HasClass("hidden"));
    EXPECT_TRUE(warningBtn->HasClass("hidden"));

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
    slider->SetValue(0.0f);
    EXPECT_EQ(fpsLabel->GetText(), "30 fps");
    EXPECT_GT(likelihoodBar->GetValue(), prevLikelihood);

    // Toolbar FPS slider only exposes the discrete stops: 30, 45, 60, 90, 120.
    EXPECT_FLOAT_EQ(slider->GetMin(), 0.0f);
    EXPECT_FLOAT_EQ(slider->GetMax(), 4.0f);
    EXPECT_FLOAT_EQ(slider->GetStep(), 1.0f);
    const char* const kExpectedLabels[5] = {"30 fps", "45 fps", "60 fps", "90 fps", "120 fps"};
    for (int i = 0; i < 5; ++i)
    {
        slider->SetValue(static_cast<float>(i));
        EXPECT_EQ(fpsLabel->GetText(), kExpectedLabels[i]);
    }
    PerformanceBudgetState::Get().CommitTargetFps(35);
    EXPECT_EQ(fpsLabel->GetText(), "30 fps");
    PerformanceBudgetState::Get().CommitTargetFps(40);
    EXPECT_EQ(fpsLabel->GetText(), "45 fps");
    PerformanceBudgetState::Get().CommitTargetFps(65);
    EXPECT_EQ(fpsLabel->GetText(), "60 fps");
    PerformanceBudgetState::Get().CommitTargetFps(80);
    EXPECT_EQ(fpsLabel->GetText(), "90 fps");
    PerformanceBudgetState::Get().CommitTargetFps(85);
    EXPECT_EQ(fpsLabel->GetText(), "90 fps");
    PerformanceBudgetState::Get().CommitTargetFps(95);
    EXPECT_EQ(fpsLabel->GetText(), "90 fps");
    PerformanceBudgetState::Get().CommitTargetFps(105);
    EXPECT_EQ(fpsLabel->GetText(), "120 fps");
    PerformanceBudgetState::Get().CommitTargetFps(110);
    EXPECT_EQ(fpsLabel->GetText(), "120 fps");
    PerformanceBudgetState::Get().CommitTargetFps(115);
    EXPECT_EQ(fpsLabel->GetText(), "120 fps");
    PerformanceBudgetState::Get().CommitTargetFps(60);
    EXPECT_EQ(fpsLabel->GetText(), "60 fps");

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

TEST(PerformanceBudgetModelTests, NewPlatformPresetsRoundTripAndWarnOnDdgi)
{
    const TargetPlatform newPlatforms[] = {
        TargetPlatform::IOS,
        TargetPlatform::Android,
        TargetPlatform::Web,
        TargetPlatform::AppleSilicon,
        TargetPlatform::DesktopMid,
    };
    for (TargetPlatform platform : newPlatforms)
    {
        const PlatformProfile* profile = FindPlatformProfile(platform);
        ASSERT_NE(profile, nullptr);
        EXPECT_EQ(ParsePlatformId(PlatformId(platform)), platform);
    }

    const PerformanceBudgetSample heavy = MakeHeavySceneSample();
    const PerformanceBudgetReport machine =
        EvaluatePerformanceBudget(TargetPlatform::SteamMachine, 60, heavy);
    const PerformanceBudgetReport apple =
        EvaluatePerformanceBudget(TargetPlatform::AppleSilicon, 60, heavy);
    const PerformanceBudgetReport ios =
        EvaluatePerformanceBudget(TargetPlatform::IOS, 60, heavy);
    const PerformanceBudgetReport android =
        EvaluatePerformanceBudget(TargetPlatform::Android, 60, heavy);
    const PerformanceBudgetReport web =
        EvaluatePerformanceBudget(TargetPlatform::Web, 60, heavy);

    EXPECT_LT(machine.EstimatedFrameMs, apple.EstimatedFrameMs);
    EXPECT_LT(apple.EstimatedFrameMs, ios.EstimatedFrameMs);
    EXPECT_LT(ios.EstimatedFrameMs, android.EstimatedFrameMs);
    EXPECT_LT(android.EstimatedFrameMs, web.EstimatedFrameMs);

    EXPECT_TRUE(machine.UnsupportedFeatures.empty());
    bool foundDdgiOnIos = false;
    for (const UnsupportedFeatureWarning& w : ios.UnsupportedFeatures)
    {
        if (w.FeatureName.find("DDGI") != std::string::npos)
            foundDdgiOnIos = true;
    }
    EXPECT_TRUE(foundDdgiOnIos);
}

TEST(PerformanceBudgetModelTests, UpscalingScalesInternalResolutionAndCutsFrameTime)
{
    const PerformanceBudgetSample heavy = MakeHeavySceneSample();
    const PerformanceBudgetReport native1440 = EvaluatePerformanceBudget(
        TargetPlatform::Android, 60, heavy, TargetResolution::P1440, TargetUpscaling::Native);
    const PerformanceBudgetReport perf1440 = EvaluatePerformanceBudget(
        TargetPlatform::Android, 60, heavy, TargetResolution::P1440, TargetUpscaling::Performance);

    EXPECT_EQ(perf1440.ResolutionWidth, 2560u);
    EXPECT_EQ(perf1440.ResolutionHeight, 1440u);
    EXPECT_EQ(perf1440.InternalWidth, 1280u);
    EXPECT_EQ(perf1440.InternalHeight, 720u);
    EXPECT_NEAR(perf1440.RenderScale, 0.50f, 0.01f);
    EXPECT_LT(perf1440.EstimatedFrameMs, native1440.EstimatedFrameMs);

    const std::string prompt = BuildPerformanceFixPrompt(perf1440, heavy);
    EXPECT_NE(prompt.find("1280x720 internal"), std::string::npos);
}

TEST(PerformanceBudgetModelTests, LiveGpuPassTimingsBlendAndScaleByTarget)
{
    PerformanceBudgetSample sample = MakeHeavySceneSample();
    const PerformanceBudgetReport staticIos =
        EvaluatePerformanceBudget(TargetPlatform::IOS, 60, sample);
    EXPECT_FALSE(staticIos.UsedLiveGpuTimings);

    sample.LiveGpu.HasValidTimings = true;
    sample.LiveGpu.TotalGpuMs = 18.0f;
    sample.LiveGpu.GeometryMs = 6.0f;
    sample.LiveGpu.ShadowsLightingMs = 7.0f;
    sample.LiveGpu.DrawPassesMs = 3.0f;
    sample.LiveGpu.PostReflectionsMs = 2.0f;

    const PerformanceBudgetReport blendedIos =
        EvaluatePerformanceBudget(TargetPlatform::IOS, 60, sample);
    const PerformanceBudgetReport blendedMachine =
        EvaluatePerformanceBudget(TargetPlatform::SteamMachine, 60, sample);

    EXPECT_TRUE(blendedIos.UsedLiveGpuTimings);
    EXPECT_TRUE(blendedMachine.UsedLiveGpuTimings);
    EXPECT_NE(blendedIos.EstimatedFrameMs, staticIos.EstimatedFrameMs);
    EXPECT_GT(blendedIos.EstimatedFrameMs, blendedMachine.EstimatedFrameMs);
}

TEST_F(PerformanceBudgetUiTests, OverviewPanelUpscalingClickableRowsAndOneClickFix)
{
    ECS::EntityHandle selectedEntity{};
    ECS::EntityHandle editedEntity{};
    std::string editedLabel;

    PerformanceBudgetHostServices services;
    services.SelectEntity = [&selectedEntity](ECS::EntityHandle entity) { selectedEntity = entity; };
    services.CommitEntityEdit = [&editedEntity, &editedLabel](ECS::EntityHandle entity,
                                                              const std::string& label,
                                                              const std::function<bool(ECS::World&)>&) -> bool {
        editedEntity = entity;
        editedLabel = label;
        return true;
    };
    PerformanceBudgetState::Get().SetHostServices(std::move(services));

    PerformanceBudgetSample sample = MakeHeavySceneSample();
    sample.UsesRayTracedShadows = true;
    sample.RayTracedShadowsEntity = ECS::EntityHandle{77, 1};
    sample.TopHeavyMeshes[0].Entity = ECS::EntityHandle{42, 1};
    sample.LiveGpu.HasValidTimings = true;
    sample.LiveGpu.TotalGpuMs = 12.5f;

    PerformanceBudgetState::Get().SetPlatform(TargetPlatform::IOS);
    PerformanceBudgetState::Get().CommitTargetFps(60);
    PerformanceBudgetState::Get().SetSampleForTesting(sample);

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};
    auto panelOwned = std::make_unique<PerformanceBudgetPanel>();
    PerformanceBudgetPanel* panel = panelOwned.get();
    manager.SetRoot(std::move(panelOwned));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 480.0f, 700.0f);
    panel->OnPostLayout();

    Dropdown* upscalingDropdown = nullptr;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        manager.GetDispatcher()->Drain();
        upscalingDropdown = dynamic_cast<Dropdown*>(panel->FindById("PerfBudgetUpscalingDropdown"_sid));
        if (upscalingDropdown)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_NE(upscalingDropdown, nullptr);

    auto* disclaimer = dynamic_cast<Label*>(panel->FindById("PerfBudgetDisclaimer"_sid));
    ASSERT_NE(disclaimer, nullptr);
    EXPECT_NE(disclaimer->GetText().find("live GPU pass timings"), std::string::npos);

    upscalingDropdown->SetSelectedIndex(4);
    EXPECT_EQ(PerformanceBudgetState::Get().GetUpscaling(), TargetUpscaling::Performance);
    auto* timingSummary = dynamic_cast<Label*>(panel->FindById("PerfBudgetTimingSummary"_sid));
    ASSERT_NE(timingSummary, nullptr);
    EXPECT_NE(timingSummary->GetText().find("->"), std::string::npos);

    std::vector<UIElement*> heavyRows;
    CollectByClass(*panel, "perf-budget-heavy-row", heavyRows);
    ASSERT_FALSE(heavyRows.empty());
    EXPECT_TRUE(heavyRows[0]->HasClass("perf-budget-clickable-row"));
    UIEvent downEvent;
    downEvent.Id = kEventMouseDown;
    heavyRows[0]->DispatchEvent(downEvent);
    EXPECT_EQ(selectedEntity, (ECS::EntityHandle{42, 1}));

    std::vector<UIElement*> warningCards;
    CollectByClass(*panel, "perf-budget-unsupported-card", warningCards);
    ASSERT_GE(warningCards.size(), 2u);
    warningCards[0]->DispatchEvent(downEvent);
    EXPECT_EQ(selectedEntity, (ECS::EntityHandle{77, 1}));

    auto* fixBtn = dynamic_cast<Button*>(warningCards[0]->FindById("PerfBudgetWarningFixBtn"_sid));
    ASSERT_NE(fixBtn, nullptr);
    EXPECT_FALSE(fixBtn->HasClass("hidden"));
    fixBtn->TriggerClick();

    EXPECT_EQ(editedEntity, (ECS::EntityHandle{77, 1}));
    EXPECT_FALSE(editedLabel.empty());
    EXPECT_FALSE(PerformanceBudgetState::Get().GetSample().UsesRayTracedShadows);

    auto* feedback = dynamic_cast<Label*>(panel->FindById("PerfBudgetActionFeedback"_sid));
    ASSERT_NE(feedback, nullptr);
    EXPECT_FALSE(feedback->HasClass("hidden"));
    EXPECT_NE(feedback->GetText().find("Undo supported"), std::string::npos);
}

TEST(PerformanceBudgetModelTests, GameViewScopeAppliesCameraRenderScaleStereoAndPrompt)
{
    EXPECT_EQ(ParseBudgetScopeId(BudgetScopeId(BudgetScope::WholeScene)), BudgetScope::WholeScene);
    EXPECT_EQ(ParseBudgetScopeId(BudgetScopeId(BudgetScope::GameView)), BudgetScope::GameView);

    PerformanceBudgetSample sample = MakeHeavySceneSample();
    sample.Scope = BudgetScope::GameView;
    sample.HasActiveGameCamera = true;
    sample.GameCameraName = "MainGameCam";
    sample.GameCameraRenderScale = 0.5f;
    sample.GameCameraStereo = false;
    sample.LiveGpu.HasValidTimings = true;
    sample.LiveGpu.FilteredToGameView = true;
    sample.LiveGpu.TotalGpuMs = 9.0f;

    const PerformanceBudgetReport fullCam = EvaluatePerformanceBudget(
        TargetPlatform::SteamDeck, 60, sample, TargetResolution::P1080, TargetUpscaling::Native, BudgetScope::GameView);
    sample.GameCameraRenderScale = 1.0f;
    const PerformanceBudgetReport unscaledCam = EvaluatePerformanceBudget(
        TargetPlatform::SteamDeck, 60, sample, TargetResolution::P1080, TargetUpscaling::Native, BudgetScope::GameView);

    EXPECT_TRUE(fullCam.UsedGameCamera);
    EXPECT_TRUE(fullCam.UsedGameViewGpuTimings);
    EXPECT_EQ(fullCam.GameCameraName, "MainGameCam");
    EXPECT_EQ(fullCam.InternalWidth, 960u);
    EXPECT_EQ(fullCam.InternalHeight, 540u);
    EXPECT_LT(fullCam.EstimatedFrameMs, unscaledCam.EstimatedFrameMs);

    sample.GameCameraStereo = true;
    const PerformanceBudgetReport stereoCam = EvaluatePerformanceBudget(
        TargetPlatform::SteamDeck, 60, sample, TargetResolution::P1080, TargetUpscaling::Native, BudgetScope::GameView);
    EXPECT_GT(stereoCam.EstimatedFrameMs, unscaledCam.EstimatedFrameMs);

    const std::string prompt = BuildPerformanceFixPrompt(stereoCam, sample);
    EXPECT_NE(prompt.find("MainGameCam"), std::string::npos);
    EXPECT_NE(prompt.find("stereo"), std::string::npos);
}

TEST_F(PerformanceBudgetUiTests, GameViewSamplerFiltersByCameraLayersAndMsaaOverride)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    ASSERT_NE(world, nullptr);

    ECS::Entity cam = world->Create();
    Components::Camera cameraParams;
    cameraParams.VisibleLayers = Rendering::RenderLayerMask::FromLayer(0);
    cameraParams.AntiAliasing = 2u; // MSAA
    cameraParams.MSAASamples = 8u;
    cam.Set(Components::Transform{});
    cam.Set(Components::WorldTransform{});
    cam.Set(cameraParams);
    cam.Set(Components::MakeName("PlayerCamera"));

    ECS::Entity visibleMesh = world->Create();
    Components::MeshRenderer meshLayer0;
    meshLayer0.RenderLayers = Rendering::RenderLayerMask::FromLayer(0);
    visibleMesh.Set(meshLayer0);

    ECS::Entity editorOnlyMesh = world->Create();
    Components::MeshRenderer meshLayer2;
    meshLayer2.RenderLayers = Rendering::RenderLayerMask::FromLayer(2);
    editorOnlyMesh.Set(meshLayer2);

    world->ProcessCommands();

    const PerformanceBudgetSample wholeSample =
        PerformanceBudgetSampler::CaptureLiveSample(BudgetScope::WholeScene);
    const PerformanceBudgetSample gameSample =
        PerformanceBudgetSampler::CaptureLiveSample(BudgetScope::GameView);

    EXPECT_EQ(wholeSample.MeshRendererCount, 2u);
    EXPECT_TRUE(gameSample.HasActiveGameCamera);
    EXPECT_EQ(gameSample.GameCameraName, "PlayerCamera");
    EXPECT_EQ(gameSample.MeshRendererCount, 1u);
    EXPECT_EQ(gameSample.ProjectMsaaSamples, 8);
}

TEST_F(PerformanceBudgetUiTests, OverviewPanelSourceDropdownSwitchesToGameViewAndUpdatesDisclaimer)
{
    BudgetScope requestedScope = BudgetScope::WholeScene;
    PerformanceBudgetHostServices services;
    services.ReadLiveGpuPassTimings = [&requestedScope](BudgetScope scope, LiveGpuPassTimings& outTimings) {
        requestedScope = scope;
        if (scope == BudgetScope::GameView)
        {
            outTimings.HasValidTimings = true;
            outTimings.FilteredToGameView = true;
            outTimings.TotalGpuMs = 7.25f;
        }
    };
    PerformanceBudgetState::Get().SetHostServices(std::move(services));

    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    ASSERT_NE(world, nullptr);
    ECS::Entity cam = world->Create();
    cam.Set(Components::Transform{});
    cam.Set(Components::WorldTransform{});
    cam.Set(Components::Camera{});
    cam.Set(Components::MakeName("GameplayCam"));
    world->ProcessCommands();

    PerformanceBudgetState::Get().SetPlatform(TargetPlatform::IOS);
    PerformanceBudgetState::Get().CommitTargetFps(60);

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};
    auto panelOwned = std::make_unique<PerformanceBudgetPanel>();
    PerformanceBudgetPanel* panel = panelOwned.get();
    manager.SetRoot(std::move(panelOwned));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 480.0f, 700.0f);
    panel->OnPostLayout();

    Dropdown* scopeDropdown = nullptr;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        manager.GetDispatcher()->Drain();
        scopeDropdown = dynamic_cast<Dropdown*>(panel->FindById("PerfBudgetScopeDropdown"_sid));
        if (scopeDropdown)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_NE(scopeDropdown, nullptr);

    scopeDropdown->SetSelectedIndex(1);
    EXPECT_EQ(requestedScope, BudgetScope::GameView);
    EXPECT_EQ(PerformanceBudgetState::Get().GetScope(), BudgetScope::GameView);
    EXPECT_TRUE(PerformanceBudgetState::Get().GetReport().UsedGameViewGpuTimings);

    auto* disclaimer = dynamic_cast<Label*>(panel->FindById("PerfBudgetDisclaimer"_sid));
    ASSERT_NE(disclaimer, nullptr);
    EXPECT_NE(disclaimer->GetText().find("Game View camera 'GameplayCam'"), std::string::npos);
}

TEST(PerformanceBudgetModelTests, IphoneGenerationsOrderMonotonicallyAndRoundTrip)
{
    const TargetPlatform iphones[] = {
        TargetPlatform::IOS_iPhone18Pro,
        TargetPlatform::IOS_iPhone17Pro,
        TargetPlatform::IOS_iPhone16Pro,
        TargetPlatform::IOS,
        TargetPlatform::IOS_iPhone14,
        TargetPlatform::IOS_iPhone13,
        TargetPlatform::IOS_iPhone12,
    };

    const PerformanceBudgetSample heavy = MakeHeavySceneSample();
    float previousFrameMs = 0.0f;
    for (TargetPlatform iphone : iphones)
    {
        const PlatformProfile* profile = FindPlatformProfile(iphone);
        ASSERT_NE(profile, nullptr);
        EXPECT_EQ(ParsePlatformId(PlatformId(iphone)), iphone);
        const PerformanceBudgetReport report =
            EvaluatePerformanceBudget(iphone, 60, heavy);
        EXPECT_GT(report.EstimatedFrameMs, previousFrameMs);
        previousFrameMs = report.EstimatedFrameMs;
        EXPECT_FALSE(report.UnsupportedFeatures.empty());
    }
}

TEST_F(PerformanceBudgetUiTests, ToolbarOpenPanelButtonAndPlatformSubmenuServiceWork)
{
    std::string openedPanelId;
    EditorPanelRegistry::Get().SetPanelOpener(
        [&openedPanelId](const std::string& panelId) { openedPanelId = panelId; });

    bool menuRequested = false;
    PerformanceBudgetHostServices services;
    services.ShowPlatformMenu = [&menuRequested](int,
                                                 int,
                                                 TargetPlatform,
                                                 const std::function<void(TargetPlatform)>& onSelected) -> bool {
        menuRequested = true;
        if (onSelected)
            onSelected(TargetPlatform::IOS_iPhone16Pro);
        return true;
    };
    PerformanceBudgetState::Get().SetHostServices(std::move(services));

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};
    auto widgetOwned = std::make_unique<ScenePerformanceBudgetWidget>();
    ScenePerformanceBudgetWidget* widget = widgetOwned.get();
    manager.SetRoot(std::move(widgetOwned));

    auto* openPanelBtn = dynamic_cast<Button*>(widget->FindById("PerfBudgetOpenPanelBtn"_sid));
    ASSERT_NE(openPanelBtn, nullptr);
    EXPECT_FALSE(openPanelBtn->HasClass("hidden"));
    openPanelBtn->TriggerClick();
    EXPECT_EQ(openedPanelId, kPerformanceBudgetPanelId);

    auto* dropdown = dynamic_cast<Dropdown*>(widget->FindById("PerfBudgetPlatformDropdown"_sid));
    ASSERT_NE(dropdown, nullptr);
    dropdown->OpenMenuNative();
    EXPECT_TRUE(menuRequested);
    EXPECT_EQ(PerformanceBudgetState::Get().GetPlatform(), TargetPlatform::IOS_iPhone16Pro);
    EXPECT_EQ(dropdown->GetSelectedValue(), "ios_iphone_16_pro");

    services = {};
    services.ShowPlatformMenu = [](int,
                                 int,
                                 TargetPlatform,
                                 const std::function<void(TargetPlatform)>& onSelected) -> bool {
        if (onSelected)
            onSelected(TargetPlatform::AppleSilicon_M4);
        return true;
    };
    PerformanceBudgetState::Get().SetHostServices(std::move(services));
    dropdown->OpenMenuNative();
    EXPECT_EQ(PerformanceBudgetState::Get().GetPlatform(), TargetPlatform::AppleSilicon_M4);
    EXPECT_EQ(dropdown->GetSelectedValue(), "apple_silicon_m4");

    services = {};
    services.ShowPlatformMenu = [](int,
                                 int,
                                 TargetPlatform,
                                 const std::function<void(TargetPlatform)>& onSelected) -> bool {
        if (onSelected)
            onSelected(TargetPlatform::Android_AynThor);
        return true;
    };
    PerformanceBudgetState::Get().SetHostServices(std::move(services));
    dropdown->OpenMenuNative();
    EXPECT_EQ(PerformanceBudgetState::Get().GetPlatform(), TargetPlatform::Android_AynThor);
    EXPECT_EQ(dropdown->GetSelectedValue(), "android_ayn_thor");

    services = {};
    services.ShowPlatformMenu = [](int,
                                 int,
                                 TargetPlatform,
                                 const std::function<void(TargetPlatform)>& onSelected) -> bool {
        if (onSelected)
            onSelected(TargetPlatform::Desktop_AmdRx9070Xt);
        return true;
    };
    PerformanceBudgetState::Get().SetHostServices(std::move(services));
    dropdown->OpenMenuNative();
    EXPECT_EQ(PerformanceBudgetState::Get().GetPlatform(), TargetPlatform::Desktop_AmdRx9070Xt);
    EXPECT_EQ(dropdown->GetSelectedValue(), "desktop_amd_rx_9070_xt");
}

TEST(PerformanceBudgetModelTests, AndroidDevicesAndHandheldsOrderMonotonicallyAndRoundTrip)
{
    const TargetPlatform androids[] = {
        TargetPlatform::Android_AynOdin3,
        TargetPlatform::Android_GalaxyS25Ultra,
        TargetPlatform::Android_GalaxyS24Ultra,
        TargetPlatform::Android_AynOdin2,
        TargetPlatform::Android_AynThor,
        TargetPlatform::Android,
        TargetPlatform::Android_Pixel9Pro,
        TargetPlatform::Android_Pixel8,
        TargetPlatform::Android_GalaxyA55,
    };

    const PerformanceBudgetSample heavy = MakeHeavySceneSample();
    float previousFrameMs = 0.0f;
    for (TargetPlatform device : androids)
    {
        const PlatformProfile* profile = FindPlatformProfile(device);
        ASSERT_NE(profile, nullptr);
        EXPECT_EQ(ParsePlatformId(PlatformId(device)), device);
        const PerformanceBudgetReport report =
            EvaluatePerformanceBudget(device, 60, heavy);
        EXPECT_GT(report.EstimatedFrameMs, previousFrameMs);
        previousFrameMs = report.EstimatedFrameMs;
        EXPECT_FALSE(report.UnsupportedFeatures.empty());
    }
}

TEST(PerformanceBudgetModelTests, AppleSiliconGenerationsOrderMonotonicallyAndRayTracingSplit)
{
    const TargetPlatform macs[] = {
        TargetPlatform::AppleSilicon_M5,
        TargetPlatform::AppleSilicon_M4,
        TargetPlatform::AppleSilicon,
        TargetPlatform::AppleSilicon_M2,
        TargetPlatform::AppleSilicon_M1,
    };

    PerformanceBudgetSample heavy = MakeHeavySceneSample();
    heavy.UsesRayTracedShadows = true;
    float previousFrameMs = 0.0f;
    for (TargetPlatform mac : macs)
    {
        const PlatformProfile* profile = FindPlatformProfile(mac);
        ASSERT_NE(profile, nullptr);
        EXPECT_EQ(ParsePlatformId(PlatformId(mac)), mac);
        const PerformanceBudgetReport report =
            EvaluatePerformanceBudget(mac, 60, heavy);
        EXPECT_GT(report.EstimatedFrameMs, previousFrameMs);
        previousFrameMs = report.EstimatedFrameMs;

        bool hasRtShadowWarning = false;
        for (const UnsupportedFeatureWarning& w : report.UnsupportedFeatures)
        {
            if (w.FeatureName.find("Ray-Traced Directional Shadows") != std::string::npos)
                hasRtShadowWarning = true;
        }
        const bool expectRtWarning =
            (mac == TargetPlatform::AppleSilicon_M1 || mac == TargetPlatform::AppleSilicon_M2);
        EXPECT_EQ(hasRtShadowWarning, expectRtWarning);
    }
}

TEST_F(PerformanceBudgetUiTests, OverviewPanelHoverPreviewsEntitiesAndClearsOnLeaveAndRemoval)
{
    const ECS::EntityHandle warningEntity{77, 1};
    const ECS::EntityHandle meshEntity{42, 1};

    std::vector<ECS::EntityHandle> hoverLog;
    PerformanceBudgetHostServices services;
    services.HoverEntity = [&hoverLog](ECS::EntityHandle entity) { hoverLog.push_back(entity); };
    PerformanceBudgetState::Get().SetHostServices(std::move(services));

    PerformanceBudgetSample sample = MakeHeavySceneSample();
    sample.UsesRayTracedShadows = true;
    sample.RayTracedShadowsEntity = warningEntity;
    sample.TopHeavyMeshes = {
        {"HeroCathedralMesh", 820000, false, meshEntity},
    };

    PerformanceBudgetState::Get().SetPlatform(TargetPlatform::SteamDeck);
    PerformanceBudgetState::Get().CommitTargetFps(60);
    PerformanceBudgetState::Get().SetSampleForTesting(sample);

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};
    auto panelOwned = std::make_unique<PerformanceBudgetPanel>();
    PerformanceBudgetPanel* panel = panelOwned.get();
    manager.SetRoot(std::move(panelOwned));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 480.0f, 700.0f);
    panel->OnPostLayout();

    std::vector<UIElement*> warningCards;
    std::vector<UIElement*> heavyRows;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        manager.GetDispatcher()->Drain();
        warningCards.clear();
        heavyRows.clear();
        CollectByClass(*panel, "perf-budget-unsupported-card", warningCards);
        CollectByClass(*panel, "perf-budget-heavy-row", heavyRows);
        if (!warningCards.empty() && !heavyRows.empty())
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_EQ(warningCards.size(), 1u);
    ASSERT_EQ(heavyRows.size(), 1u);

    UIEvent enterHeavy{kEventMouseEnter};
    heavyRows[0]->DispatchEvent(enterHeavy);
    ASSERT_FALSE(hoverLog.empty());
    EXPECT_EQ(hoverLog.back(), meshEntity);

    UIEvent enterWarning{kEventMouseEnter};
    warningCards[0]->DispatchEvent(enterWarning);
    EXPECT_EQ(hoverLog.back(), warningEntity);

    // Leaving the previously hovered row after moving onto another item must not clear active hover.
    const size_t countBeforeStaleLeave = hoverLog.size();
    UIEvent leaveHeavy{kEventMouseLeave};
    heavyRows[0]->DispatchEvent(leaveHeavy);
    EXPECT_EQ(hoverLog.size(), countBeforeStaleLeave);

    UIEvent leaveWarning{kEventMouseLeave};
    warningCards[0]->DispatchEvent(leaveWarning);
    EXPECT_EQ(hoverLog.size(), countBeforeStaleLeave + 1);
    EXPECT_FALSE(hoverLog.back().IsValid());

    // Hovering an entity and then removing it from the sample clears the stale preview automatically.
    UIEvent reenterHeavy{kEventMouseEnter};
    heavyRows[0]->DispatchEvent(reenterHeavy);
    EXPECT_EQ(hoverLog.back(), meshEntity);

    const size_t countBeforeRemoval = hoverLog.size();
    PerformanceBudgetState::Get().SetSampleForTesting(PerformanceBudgetSample{});
    const auto clearDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < clearDeadline)
    {
        manager.GetDispatcher()->Drain();
        if (hoverLog.size() > countBeforeRemoval && !hoverLog.back().IsValid())
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_GT(hoverLog.size(), countBeforeRemoval);
    EXPECT_FALSE(hoverLog.back().IsValid());

    // Destroying the panel while a warning card is still hovered clears the preview cleanly.
    PerformanceBudgetState::Get().SetSampleForTesting(sample);
    const auto rehydrateDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < rehydrateDeadline)
    {
        manager.GetDispatcher()->Drain();
        warningCards.clear();
        CollectByClass(*panel, "perf-budget-unsupported-card", warningCards);
        if (!warningCards.empty())
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_FALSE(warningCards.empty());
    UIEvent enterBeforeClose{kEventMouseEnter};
    warningCards[0]->DispatchEvent(enterBeforeClose);
    EXPECT_EQ(hoverLog.back(), warningEntity);

    manager.SetRoot(nullptr);
    EXPECT_FALSE(hoverLog.back().IsValid());
}

TEST(PerformanceBudgetModelTests, DesktopTiersNvidiaAndAmdConfigsOrderMonotonicallyAndRoundTrip)
{
    EXPECT_EQ(DefaultResolutionForPlatform(TargetPlatform::DesktopHigh), TargetResolution::P1440);
    EXPECT_EQ(DefaultResolutionForPlatform(TargetPlatform::DesktopMid), TargetResolution::P1080);
    EXPECT_EQ(DefaultResolutionForPlatform(TargetPlatform::DesktopLow), TargetResolution::P1080);
    EXPECT_EQ(DefaultResolutionForPlatform(TargetPlatform::Desktop_NvidiaRtx5090), TargetResolution::P2160);
    EXPECT_EQ(DefaultResolutionForPlatform(TargetPlatform::Desktop_NvidiaRtx5070Ti), TargetResolution::P1440);
    EXPECT_EQ(DefaultResolutionForPlatform(TargetPlatform::Desktop_NvidiaRtx4070), TargetResolution::P1440);
    EXPECT_EQ(DefaultResolutionForPlatform(TargetPlatform::Desktop_NvidiaRtx3060), TargetResolution::P1080);
    EXPECT_EQ(DefaultResolutionForPlatform(TargetPlatform::Desktop_AmdRx7900Xtx), TargetResolution::P2160);
    EXPECT_EQ(DefaultResolutionForPlatform(TargetPlatform::Desktop_AmdRx9070Xt), TargetResolution::P1440);
    EXPECT_EQ(DefaultResolutionForPlatform(TargetPlatform::Desktop_AmdRx7800Xt), TargetResolution::P1440);
    EXPECT_EQ(DefaultResolutionForPlatform(TargetPlatform::Desktop_AmdRx6600), TargetResolution::P1080);

    PerformanceBudgetSample heavy = MakeHeavySceneSample();
    heavy.UsesPathTracing = true;
    heavy.UsesRayTracedShadows = true;

    const auto hasWarning = [](const PerformanceBudgetReport& report, std::string_view needle) {
        for (const UnsupportedFeatureWarning& warning : report.UnsupportedFeatures)
        {
            if (warning.FeatureName.find(needle) != std::string::npos)
                return true;
        }
        return false;
    };

    const TargetPlatform tiers[] = {
        TargetPlatform::DesktopHigh,
        TargetPlatform::DesktopMid,
        TargetPlatform::DesktopLow,
    };
    float previousTierMs = 0.0f;
    for (TargetPlatform tier : tiers)
    {
        ASSERT_NE(FindPlatformProfile(tier), nullptr);
        EXPECT_EQ(ParsePlatformId(PlatformId(tier)), tier);
        const PerformanceBudgetReport report =
            EvaluatePerformanceBudget(tier, 60, heavy, TargetResolution::P1440);
        EXPECT_GT(report.EstimatedFrameMs, previousTierMs);
        previousTierMs = report.EstimatedFrameMs;
        EXPECT_EQ(hasWarning(report, "Path Tracing"), tier != TargetPlatform::DesktopHigh);
        EXPECT_EQ(hasWarning(report, "Ray-Traced Directional Shadows"), tier == TargetPlatform::DesktopLow);
    }

    const TargetPlatform nvidiaGpus[] = {
        TargetPlatform::Desktop_NvidiaRtx5090,
        TargetPlatform::Desktop_NvidiaRtx5070Ti,
        TargetPlatform::Desktop_NvidiaRtx4070,
        TargetPlatform::Desktop_NvidiaRtx3060,
    };
    float previousNvidiaMs = 0.0f;
    for (TargetPlatform gpu : nvidiaGpus)
    {
        ASSERT_NE(FindPlatformProfile(gpu), nullptr);
        EXPECT_EQ(ParsePlatformId(PlatformId(gpu)), gpu);
        const PerformanceBudgetReport report =
            EvaluatePerformanceBudget(gpu, 60, heavy, TargetResolution::P1440);
        EXPECT_GT(report.EstimatedFrameMs, previousNvidiaMs);
        previousNvidiaMs = report.EstimatedFrameMs;
        EXPECT_EQ(hasWarning(report, "Path Tracing"), gpu == TargetPlatform::Desktop_NvidiaRtx3060);
        EXPECT_FALSE(hasWarning(report, "Ray-Traced Directional Shadows"));
    }

    const TargetPlatform amdGpus[] = {
        TargetPlatform::Desktop_AmdRx7900Xtx,
        TargetPlatform::Desktop_AmdRx9070Xt,
        TargetPlatform::Desktop_AmdRx7800Xt,
        TargetPlatform::Desktop_AmdRx6600,
    };
    float previousAmdMs = 0.0f;
    for (TargetPlatform gpu : amdGpus)
    {
        ASSERT_NE(FindPlatformProfile(gpu), nullptr);
        EXPECT_EQ(ParsePlatformId(PlatformId(gpu)), gpu);
        const PerformanceBudgetReport report =
            EvaluatePerformanceBudget(gpu, 60, heavy, TargetResolution::P1440);
        EXPECT_GT(report.EstimatedFrameMs, previousAmdMs);
        previousAmdMs = report.EstimatedFrameMs;
        EXPECT_EQ(hasWarning(report, "Path Tracing"), gpu == TargetPlatform::Desktop_AmdRx6600);
        EXPECT_FALSE(hasWarning(report, "Ray-Traced Directional Shadows"));
    }
}

TEST(PerformanceBudgetModelTests, EditorOverheadPassFilterExcludesEditorAndOtherViews)
{
    const char* excludedEditorPasses[] = {
        "EditorUI.Render",
        "UI.Composite",
        "SV.Gizmos_Overlay",
        "SV.Gizmos_Composite",
        "SV.MarkupGlow",
        "Editor.ExternalSceneOverlayDepthClear",
        "Thumbnail.Asset",
        "Preview.Material",
        "FinalComposite",
        "GameView.NoCameraClearRG",
        "ViewPresentationSnapshot.Scene",
        "SceneGrid.Draw",
    };
    for (const char* passName : excludedEditorPasses)
    {
        EXPECT_TRUE(IsEditorOverheadRenderPass(passName)) << passName;
        EXPECT_FALSE(IsPassForTargetWorldView(passName, 1u, true)) << passName;
        EXPECT_FALSE(IsPassForTargetWorldView(passName, 1u, false)) << passName;
    }

    // Real world passes (including LightGrid / ClusterGrid) must never be excluded.
    const char* includedWorldPasses[] = {
        "ShadowMap.Cascade0",
        "GBuffer [#1]",
        "PathTracing.RayGen.View1",
        "Lighting.Deferred",
        "LightGrid.Build",
        "ClusterGrid.Cull",
        "PostProcess.Bloom",
    };
    for (const char* passName : includedWorldPasses)
    {
        EXPECT_FALSE(IsEditorOverheadRenderPass(passName)) << passName;
        EXPECT_TRUE(IsPassForTargetWorldView(passName, 1u, true)) << passName;
        EXPECT_TRUE(IsPassForTargetWorldView(passName, 1u, false)) << passName;
    }

    // View-tag and view-name isolation.
    EXPECT_FALSE(IsPassForTargetWorldView("GBuffer [#2]", 1u, true));
    EXPECT_FALSE(IsPassForTargetWorldView("PathTracing.RayGen.View2", 1u, true));
    EXPECT_TRUE(IsPassForTargetWorldView("GBuffer [#2]", 2u, true));
    EXPECT_FALSE(IsPassForTargetWorldView("Scene View.Opaque", 1u, true));
    EXPECT_TRUE(IsPassForTargetWorldView("Scene View.Opaque", 1u, false));
    EXPECT_FALSE(IsPassForTargetWorldView("Game View.Opaque", 1u, false));
    EXPECT_TRUE(IsPassForTargetWorldView("Game View.Opaque", 1u, true));
}

TEST(PerformanceBudgetModelTests, HostGpuNormalizationAndViewportScalingAcrossAllDevices)
{
    EXPECT_FLOAT_EQ(EstimateHostRelativeGpuThroughput(""), 1.0f);
    EXPECT_FLOAT_EQ(EstimateHostRelativeGpuThroughput("Unknown Virtual Adapter"), 1.0f);
    EXPECT_FLOAT_EQ(EstimateHostRelativeGpuThroughput("AMD Custom GPU 0405 (VanGogh)"), 1.0f);

    // Apple Silicon M1–M5 base/Pro/Max/Ultra monotonicity.
    EXPECT_LT(EstimateHostRelativeGpuThroughput("Apple M1"), EstimateHostRelativeGpuThroughput("Apple M2"));
    EXPECT_LT(EstimateHostRelativeGpuThroughput("Apple M2"), EstimateHostRelativeGpuThroughput("Apple M3"));
    EXPECT_LT(EstimateHostRelativeGpuThroughput("Apple M3"), EstimateHostRelativeGpuThroughput("Apple M4"));
    EXPECT_LT(EstimateHostRelativeGpuThroughput("Apple M4"), EstimateHostRelativeGpuThroughput("Apple M5"));
    EXPECT_LT(EstimateHostRelativeGpuThroughput("Apple M4"), EstimateHostRelativeGpuThroughput("Apple M4 Pro"));
    EXPECT_LT(EstimateHostRelativeGpuThroughput("Apple M4 Pro"), EstimateHostRelativeGpuThroughput("Apple M4 Max"));
    EXPECT_LT(EstimateHostRelativeGpuThroughput("Apple M4 Max"), EstimateHostRelativeGpuThroughput("Apple M4 Ultra"));

    // Calibrated against Release 1080p Forest/OpenWorld runs (M5 Ultra vs Steam Machine RADV: 2.21x-2.65x).
    const PlatformProfile* steamMachine = FindPlatformProfile(TargetPlatform::SteamMachine);
    ASSERT_NE(steamMachine, nullptr);
    const float m5UltraToSteamMachine =
        EstimateHostRelativeGpuThroughput("Apple M5 Ultra") / steamMachine->RelativeGpuThroughput;
    EXPECT_GE(m5UltraToSteamMachine, 2.1f);
    EXPECT_LE(m5UltraToSteamMachine, 2.8f);

    // NVIDIA RTX monotonicity (including RTX 5090 above the old 8.0 clamp).
    EXPECT_LT(EstimateHostRelativeGpuThroughput("NVIDIA GeForce RTX 3060"),
              EstimateHostRelativeGpuThroughput("NVIDIA GeForce RTX 4070"));
    EXPECT_LT(EstimateHostRelativeGpuThroughput("NVIDIA GeForce RTX 4070"),
              EstimateHostRelativeGpuThroughput("NVIDIA GeForce RTX 5070 Ti"));
    EXPECT_LT(EstimateHostRelativeGpuThroughput("NVIDIA GeForce RTX 5070 Ti"),
              EstimateHostRelativeGpuThroughput("NVIDIA GeForce RTX 5090"));

    // AMD RX monotonicity.
    EXPECT_LT(EstimateHostRelativeGpuThroughput("AMD Radeon RX 6600"),
              EstimateHostRelativeGpuThroughput("AMD Radeon RX 7800 XT"));
    EXPECT_LT(EstimateHostRelativeGpuThroughput("AMD Radeon RX 7800 XT"),
              EstimateHostRelativeGpuThroughput("AMD Radeon RX 9070 XT"));
    EXPECT_LT(EstimateHostRelativeGpuThroughput("AMD Radeon RX 9070 XT"),
              EstimateHostRelativeGpuThroughput("AMD Radeon RX 7900 XTX"));

    // Live GPU timing scales by host throughput and host-vs-target viewport pixel ratio.
    PerformanceBudgetSample lightLive;
    lightLive.MeshRendererCount = 3;
    lightLive.ShadowCastingMeshCount = 3;
    lightLive.ActiveLightCount = 1;
    lightLive.DirectionalShadowCascades = 4;
    lightLive.PostProcessVolumeCount = 1;
    lightLive.VramTotalBytes = EstimatePlayerRenderTargetVramBytes(lightLive);
    lightLive.LiveGpu.HasValidTimings = true;
    lightLive.LiveGpu.HostRelativeGpuThroughput = 4.5f;
    lightLive.LiveGpu.HostViewportWidth = 2800;
    lightLive.LiveGpu.HostViewportHeight = 1600;
    lightLive.LiveGpu.TotalGpuMs = 1.2f;
    lightLive.LiveGpu.GeometryMs = 0.3f;
    lightLive.LiveGpu.ShadowsLightingMs = 0.4f;
    lightLive.LiveGpu.DrawPassesMs = 0.25f;
    lightLive.LiveGpu.PostReflectionsMs = 0.25f;

    const PerformanceBudgetReport deck800p = EvaluatePerformanceBudget(
        TargetPlatform::SteamDeck, 60, lightLive, TargetResolution::P800);
    const PerformanceBudgetReport deck4k = EvaluatePerformanceBudget(
        TargetPlatform::SteamDeck, 60, lightLive, TargetResolution::P2160);
    EXPECT_LT(deck800p.EstimatedFrameMs, deck4k.EstimatedFrameMs);

    const PerformanceBudgetReport rtx5070Ti = EvaluatePerformanceBudget(
        TargetPlatform::Desktop_NvidiaRtx5070Ti, 60, lightLive, TargetResolution::P2160);
    const PerformanceBudgetReport rtx5090 = EvaluatePerformanceBudget(
        TargetPlatform::Desktop_NvidiaRtx5090, 60, lightLive, TargetResolution::P2160);
    EXPECT_LT(rtx5090.EstimatedFrameMs, rtx5070Ti.EstimatedFrameMs);

    // Faster host GPU means a given 1.2 ms host measurement projects to a higher target time.
    PerformanceBudgetSample slowHost = lightLive;
    slowHost.LiveGpu.HostRelativeGpuThroughput = 1.0f;
    const PerformanceBudgetReport deckFromSlowHost = EvaluatePerformanceBudget(
        TargetPlatform::SteamDeck, 60, slowHost, TargetResolution::P800);
    EXPECT_GT(deck800p.EstimatedFrameMs, deckFromSlowHost.EstimatedFrameMs);

    // Empty scene and default new scene must fit under 60 FPS across all 35 target platforms.
    PerformanceBudgetSample emptyScene;
    emptyScene.VramTotalBytes = EstimatePlayerRenderTargetVramBytes(emptyScene);

    PerformanceBudgetSample defaultScene;
    defaultScene.MeshRendererCount = 3;
    defaultScene.ShadowCastingMeshCount = 3;
    defaultScene.ActiveLightCount = 1;
    defaultScene.ShadowCastingLightCount = 1;
    defaultScene.DirectionalShadowCascades = 4;
    defaultScene.PostProcessVolumeCount = 1;
    defaultScene.VramTotalBytes = EstimatePlayerRenderTargetVramBytes(defaultScene);

    for (int id = 1; id <= static_cast<int>(TargetPlatform::Desktop_AmdRx7900Xtx); ++id)
    {
        const auto platform = static_cast<TargetPlatform>(id);
        const PlatformProfile* profile = FindPlatformProfile(platform);
        ASSERT_NE(profile, nullptr) << "Missing profile for enum value " << id;

        const PerformanceBudgetReport emptyReport = EvaluatePerformanceBudget(platform, 60, emptyScene);
        EXPECT_FALSE(emptyReport.IsOverBudget)
            << "Empty scene over budget on " << profile->DisplayName
            << ": " << emptyReport.EstimatedFrameMs << " ms vs " << emptyReport.BudgetMs << " ms";

        const PerformanceBudgetReport defaultReport = EvaluatePerformanceBudget(platform, 60, defaultScene);
        EXPECT_FALSE(defaultReport.IsOverBudget)
            << "Default scene over budget on " << profile->DisplayName
            << ": " << defaultReport.EstimatedFrameMs << " ms vs " << defaultReport.BudgetMs << " ms";
    }
}

TEST_F(PerformanceBudgetUiTests, LiveCaptureIgnoresWholeEditorDebugMetricsAcrossAllDevices)
{
    auto& metrics = Debug::DebugMetrics::Get();
    metrics.ClearAll();
    constexpr float kFiveGiB = static_cast<float>(5ull * 1024ull * 1024ull * 1024ull);
    constexpr float kThreeGiB = static_cast<float>(3ull * 1024ull * 1024ull * 1024ull);
    constexpr float kTwoGiB = static_cast<float>(2ull * 1024ull * 1024ull * 1024ull);
    metrics.PushSample("Memory/VRAM", kFiveGiB);
    metrics.PushSample("Memory/VRAM/Textures", kThreeGiB);
    metrics.PushSample("Memory/VRAM/Buffers", kTwoGiB);
    metrics.PushSample("Render/Passes", 140.0f);
    metrics.PushSample("Render/Barriers", 360.0f);
    metrics.PushSample("Render/DrawCalls", 450.0f);
    metrics.PushSample("Time/GpuMs", 24.0f);

    const PerformanceBudgetSample directSample =
        PerformanceBudgetSampler::CaptureLiveSample(BudgetScope::WholeScene);
    EXPECT_LT(directSample.VramTotalBytes, 256ull * 1024ull * 1024ull);
    EXPECT_EQ(directSample.RenderPasses, 0u);
    EXPECT_EQ(directSample.RenderBarriers, 0u);
    EXPECT_EQ(directSample.DrawCalls, 0u);
    EXPECT_FALSE(directSample.LiveGpu.HasValidTimings);

    PerformanceBudgetHostServices services;
    services.ReadLiveGpuPassTimings = [](BudgetScope, LiveGpuPassTimings& outTimings) {
        outTimings = {};
        outTimings.HasFilteredGraphStats = true;
        outTimings.FilteredRenderPasses = 14u;
        outTimings.FilteredRenderBarriers = 24u;
        outTimings.HasValidTimings = true;
        outTimings.HostRelativeGpuThroughput = 4.5f;
        outTimings.HostViewportWidth = 2560u;
        outTimings.HostViewportHeight = 1440u;
        outTimings.TotalGpuMs = 1.0f;
        outTimings.GeometryMs = 0.25f;
        outTimings.ShadowsLightingMs = 0.35f;
        outTimings.DrawPassesMs = 0.20f;
        outTimings.PostReflectionsMs = 0.20f;
    };
    PerformanceBudgetState::Get().SetHostServices(std::move(services));
    PerformanceBudgetState::Get().RefreshFromEngine();

    const PerformanceBudgetSample sample = PerformanceBudgetState::Get().GetSample();
    EXPECT_LT(sample.VramTotalBytes, 256ull * 1024ull * 1024ull);
    EXPECT_EQ(sample.RenderPasses, 14u);
    EXPECT_EQ(sample.RenderBarriers, 24u);

    for (int id = 1; id <= static_cast<int>(TargetPlatform::Desktop_AmdRx7900Xtx); ++id)
    {
        const auto platform = static_cast<TargetPlatform>(id);
        const PlatformProfile* profile = FindPlatformProfile(platform);
        ASSERT_NE(profile, nullptr) << "Missing profile for enum value " << id;
        const PerformanceBudgetReport report = EvaluatePerformanceBudget(platform, 60, sample);
        EXPECT_FALSE(report.IsOverBudget)
            << "Empty scene over budget on " << profile->DisplayName
            << ": " << report.EstimatedFrameMs << " ms vs " << report.BudgetMs << " ms";
    }
}

TEST(PerformanceBudgetModelTests, ArchitectureSpecificResolutionScalingDifferentiatesDesktopFromAppleTbdr)
{
    EXPECT_EQ(PlatformGpuArchitecture(TargetPlatform::SteamDeck), GpuArchitectureClass::HandheldImmediate);
    EXPECT_EQ(PlatformGpuArchitecture(TargetPlatform::SteamMachine), GpuArchitectureClass::DesktopImmediate);
    EXPECT_EQ(PlatformGpuArchitecture(TargetPlatform::Desktop_NvidiaRtx4070), GpuArchitectureClass::DesktopImmediate);
    EXPECT_EQ(PlatformGpuArchitecture(TargetPlatform::Desktop_AmdRx7800Xt), GpuArchitectureClass::DesktopImmediate);
    EXPECT_EQ(PlatformGpuArchitecture(TargetPlatform::AppleSilicon_M5), GpuArchitectureClass::AppleTbdr);
    EXPECT_EQ(PlatformGpuArchitecture(TargetPlatform::IOS), GpuArchitectureClass::MobileTbdr);
    EXPECT_EQ(PlatformGpuArchitecture(TargetPlatform::Android), GpuArchitectureClass::MobileTbdr);
    EXPECT_EQ(PlatformGpuArchitecture(TargetPlatform::Web), GpuArchitectureClass::WebGpu);

    const ResolutionScalingSlopes appleSlopes = ResolutionSlopesForArchitecture(GpuArchitectureClass::AppleTbdr);
    const ResolutionScalingSlopes desktopSlopes = ResolutionSlopesForArchitecture(GpuArchitectureClass::DesktopImmediate);
    const ResolutionScalingSlopes deckSlopes = ResolutionSlopesForArchitecture(GpuArchitectureClass::HandheldImmediate);
    EXPECT_LT(appleSlopes.PixelBoundSlope, desktopSlopes.PixelBoundSlope);
    EXPECT_LT(desktopSlopes.PixelBoundSlope, deckSlopes.PixelBoundSlope);

    // Compare two 1080p-native profiles (AppleTbdr vs DesktopImmediate) across the exact same 1080p -> 4K jump.
    const PerformanceBudgetSample heavy = MakeHeavySceneSample();
    const PerformanceBudgetReport apple1080 =
        EvaluatePerformanceBudget(TargetPlatform::AppleSilicon_M5, 60, heavy, TargetResolution::P1080);
    const PerformanceBudgetReport apple4k =
        EvaluatePerformanceBudget(TargetPlatform::AppleSilicon_M5, 60, heavy, TargetResolution::P2160);
    const PerformanceBudgetReport desktop1080 =
        EvaluatePerformanceBudget(TargetPlatform::DesktopMid, 60, heavy, TargetResolution::P1080);
    const PerformanceBudgetReport desktop4k =
        EvaluatePerformanceBudget(TargetPlatform::DesktopMid, 60, heavy, TargetResolution::P2160);

    const float appleRatio = apple4k.EstimatedFrameMs / apple1080.EstimatedFrameMs;
    const float desktopRatio = desktop4k.EstimatedFrameMs / desktop1080.EstimatedFrameMs;
    EXPECT_GT(desktopRatio, appleRatio);
}

TEST(PerformanceBudgetModelTests, PerBucketThroughputsAndAdaptiveBlendWeightHandleDiverseDesktopHosts)
{
    const GpuBucketThroughputs m5Ultra = EstimateHostGpuThroughputs("Apple M5 Ultra");
    EXPECT_EQ(EstimateHostGpuArchitecture("Apple M5 Ultra"), GpuArchitectureClass::AppleTbdr);
    EXPECT_GT(m5Ultra.ShadowsLighting, m5Ultra.DrawPasses);
    EXPECT_GT(m5Ultra.Geometry, m5Ultra.DrawPasses);

    const GpuBucketThroughputs rx7900Xtx = EstimateHostGpuThroughputs("AMD Radeon RX 7900 XTX");
    const GpuBucketThroughputs rx6600 = EstimateHostGpuThroughputs("AMD Radeon RX 6600");
    EXPECT_GT(rx7900Xtx.PostReflections / EstimateHostRelativeGpuThroughput("AMD Radeon RX 7900 XTX"),
              rx6600.PostReflections / EstimateHostRelativeGpuThroughput("AMD Radeon RX 6600"));

    const GpuBucketThroughputs rtx3060 = EstimateHostGpuThroughputs("NVIDIA GeForce RTX 3060");
    const GpuBucketThroughputs rtx4070 = EstimateHostGpuThroughputs("NVIDIA GeForce RTX 4070");
    const GpuBucketThroughputs rtx5070Ti = EstimateHostGpuThroughputs("NVIDIA GeForce RTX 5070 Ti");
    const GpuBucketThroughputs rtx5090 = EstimateHostGpuThroughputs("NVIDIA GeForce RTX 5090");
    EXPECT_LT(rtx3060.Geometry, rtx4070.Geometry);
    EXPECT_LT(rtx4070.Geometry, rtx5070Ti.Geometry);
    EXPECT_LT(rtx5070Ti.Geometry, rtx5090.Geometry);
    EXPECT_LT(rtx3060.PostReflections, rtx4070.PostReflections);
    EXPECT_LT(rtx4070.PostReflections, rtx5070Ti.PostReflections);
    EXPECT_LT(rtx5070Ti.PostReflections, rtx5090.PostReflections);

    // Same-architecture close-tier desktop pair gets higher live-timing weight than distant cross-architecture pair.
    const float closeDesktopWeight = ComputeLiveGpuBlendWeight(
        GpuArchitectureClass::DesktopImmediate, 5.40f, GpuArchitectureClass::DesktopImmediate, 7.20f);
    const float crossArchDeckWeight = ComputeLiveGpuBlendWeight(
        GpuArchitectureClass::AppleTbdr, 8.50f, GpuArchitectureClass::HandheldImmediate, 1.00f);
    const float crossArchMobileWeight = ComputeLiveGpuBlendWeight(
        GpuArchitectureClass::AppleTbdr, 8.50f, GpuArchitectureClass::MobileTbdr, 0.38f);
    EXPECT_GT(closeDesktopWeight, crossArchDeckWeight);
    EXPECT_GE(crossArchDeckWeight, crossArchMobileWeight);
    EXPECT_NEAR(crossArchMobileWeight, 0.20f, 0.01f);

    const char* hosts[] = {
        "Apple M5 Ultra",
        "NVIDIA GeForce RTX 4070",
        "NVIDIA GeForce RTX 5090",
        "AMD Radeon RX 7800 XT",
        "AMD Radeon RX 6600",
        "AMD Custom GPU 0405 (VanGogh)",
    };
    for (const char* host : hosts)
    {
        SCOPED_TRACE(host);
        PerformanceBudgetSample defaultScene;
        defaultScene.MeshRendererCount = 3;
        defaultScene.ShadowCastingMeshCount = 3;
        defaultScene.ActiveLightCount = 1;
        defaultScene.ShadowCastingLightCount = 1;
        defaultScene.DirectionalShadowCascades = 4;
        defaultScene.PostProcessVolumeCount = 1;
        defaultScene.VramTotalBytes = EstimatePlayerRenderTargetVramBytes(defaultScene);
        defaultScene.LiveGpu.HasValidTimings = true;
        defaultScene.LiveGpu.HasHostHardwareProfile = true;
        defaultScene.LiveGpu.HostArchitecture = EstimateHostGpuArchitecture(host);
        defaultScene.LiveGpu.HostRelativeGpuThroughput = EstimateHostRelativeGpuThroughput(host);
        defaultScene.LiveGpu.HostBucketThroughputs = EstimateHostGpuThroughputs(host);
        defaultScene.LiveGpu.HostViewportWidth = 1920u;
        defaultScene.LiveGpu.HostViewportHeight = 1080u;
        // Scale light default-scene timings inversely to host speed so each host represents the same scene.
        const float hostSpeed = defaultScene.LiveGpu.HostRelativeGpuThroughput;
        defaultScene.LiveGpu.GeometryMs = 0.8f / hostSpeed;
        defaultScene.LiveGpu.ShadowsLightingMs = 2.0f / hostSpeed;
        defaultScene.LiveGpu.DrawPassesMs = 1.0f / hostSpeed;
        defaultScene.LiveGpu.PostReflectionsMs = 0.8f / hostSpeed;
        defaultScene.LiveGpu.TotalGpuMs = 4.6f / hostSpeed;

        for (int id = 1; id <= static_cast<int>(TargetPlatform::Desktop_AmdRx7900Xtx); ++id)
        {
            const auto platform = static_cast<TargetPlatform>(id);
            const PlatformProfile* profile = FindPlatformProfile(platform);
            ASSERT_NE(profile, nullptr);
            const PerformanceBudgetReport report = EvaluatePerformanceBudget(platform, 60, defaultScene);
            EXPECT_FALSE(report.IsOverBudget)
                << "Default scene over budget on " << profile->DisplayName
                << " from host " << host
                << ": " << report.EstimatedFrameMs << " ms vs " << report.BudgetMs << " ms";
        }
    }
}

TEST_F(PerformanceBudgetUiTests, OverviewPanelDisclaimerShowsAdaptiveLiveBlendPercentage)
{
    PerformanceBudgetHostServices services;
    services.ReadLiveGpuPassTimings = [](BudgetScope, LiveGpuPassTimings& outTimings) {
        outTimings.HasValidTimings = true;
        outTimings.HasHostHardwareProfile = true;
        outTimings.HostArchitecture = GpuArchitectureClass::AppleTbdr;
        outTimings.HostRelativeGpuThroughput = 8.50f;
        outTimings.HostBucketThroughputs = EstimateHostGpuThroughputs("Apple M5 Ultra");
        outTimings.TotalGpuMs = 2.0f;
        outTimings.GeometryMs = 0.8f;
        outTimings.DrawPassesMs = 0.6f;
        outTimings.PostReflectionsMs = 0.6f;
    };
    PerformanceBudgetState::Get().SetHostServices(std::move(services));

    PerformanceBudgetState::Get().SetPlatform(TargetPlatform::None);
    PerformanceBudgetState::Get().SetPlatform(TargetPlatform::SteamDeck);
    PerformanceBudgetState::Get().CommitTargetFps(60);

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};
    auto panelOwned = std::make_unique<PerformanceBudgetPanel>();
    PerformanceBudgetPanel* panel = panelOwned.get();
    manager.SetRoot(std::move(panelOwned));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 480.0f, 700.0f);
    panel->OnPostLayout();

    Label* disclaimer = nullptr;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        manager.GetDispatcher()->Drain();
        disclaimer = dynamic_cast<Label*>(panel->FindById("PerfBudgetDisclaimer"_sid));
        if (disclaimer && disclaimer->GetText().find("Blended") != std::string::npos)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_NE(disclaimer, nullptr);
    const std::string deckText = disclaimer->GetText();
    EXPECT_NE(deckText.find("Blended 20/80"), std::string::npos) << deckText;
    EXPECT_EQ(deckText.find("50/50"), std::string::npos) << deckText;
    EXPECT_NE(deckText.find("live GPU pass timings"), std::string::npos) << deckText;

    PerformanceBudgetState::Get().SetPlatform(TargetPlatform::AppleSilicon_M5);
    manager.GetDispatcher()->Drain();
    const PerformanceBudgetReport m5Report = PerformanceBudgetState::Get().GetReport();
    EXPECT_GT(m5Report.LiveGpuBlendWeight, 0.35f);
    const int expectedLivePct = static_cast<int>(std::lround(m5Report.LiveGpuBlendWeight * 100.0f));
    const std::string expectedToken =
        std::format("Blended {}/{}", expectedLivePct, 100 - expectedLivePct);
    const std::string m5Text = disclaimer->GetText();
    EXPECT_NE(m5Text.find(expectedToken), std::string::npos) << m5Text;
}

TEST(PerformanceBudgetModelTests, HostCpuNormalizationScalesPhysicsFromFastHostToSlowerTargets)
{
    const float m5Cpu = EstimateHostRelativeCpuThroughput("Apple M5 Ultra");
    const float machineCpu = EstimateHostRelativeCpuThroughput("AMD Custom CPU 1772");
    const float deckCpu = EstimateHostRelativeCpuThroughput("AMD Custom APU 0932");
    EXPECT_GT(m5Cpu, machineCpu);
    EXPECT_GT(machineCpu, deckCpu);
    EXPECT_FLOAT_EQ(deckCpu, 1.0f);

    EXPECT_GT(TargetPlatformRelativeCpuThroughput(TargetPlatform::SteamMachine),
              TargetPlatformRelativeCpuThroughput(TargetPlatform::SteamDeck));
    EXPECT_GT(TargetPlatformRelativeCpuThroughput(TargetPlatform::SteamDeck),
              TargetPlatformRelativeCpuThroughput(TargetPlatform::Web));

    EXPECT_EQ(EstimateHostGpuArchitecture("AMD Custom GPU 0932 (RADV VANGOGH)"),
              GpuArchitectureClass::HandheldImmediate);
    EXPECT_FLOAT_EQ(EstimateHostRelativeGpuThroughput("AMD Custom GPU 0932"), 1.0f);

    const auto findSimMs = [](const PerformanceBudgetReport& report) -> float {
        for (const CostCategoryBreakdown& cat : report.Categories)
        {
            if (cat.Name == "Simulation & Physics")
                return cat.EstimatedMs;
        }
        return -1.0f;
    };

    PerformanceBudgetSample sample;
    sample.HostPhysicsMs = 2.0f;
    sample.HostRelativeCpuThroughput = 1.0f;
    const float deckUnnormalized =
        findSimMs(EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 60, sample));

    sample.HostRelativeCpuThroughput = m5Cpu;
    const float deckFromM5 =
        findSimMs(EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 60, sample));
    const float webFromM5 =
        findSimMs(EvaluatePerformanceBudget(TargetPlatform::Web, 60, sample));
    const float machineFromM5 =
        findSimMs(EvaluatePerformanceBudget(TargetPlatform::SteamMachine, 60, sample));

    EXPECT_GT(deckFromM5, deckUnnormalized);
    EXPECT_GT(webFromM5, deckFromM5);
    EXPECT_GT(deckFromM5, machineFromM5);
}

TEST_F(PerformanceBudgetUiTests, SamplerAccountsForSkinnedMeshAndGaussianSplatGpuBuffers)
{
    EXPECT_EQ(EstimateGaussianSplatGpuBufferBytes(100000u, 0u), 12800000ull);
    EXPECT_EQ(EstimateGaussianSplatGpuBufferBytes(100000u, 3u), 30800000ull);

    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    ASSERT_NE(world, nullptr);

    const PerformanceBudgetSample baseline =
        PerformanceBudgetSampler::CaptureLiveSample(BudgetScope::WholeScene);

    ECS::Entity skinned = world->Create();
    skinned.Set(Components::SkinnedMeshRenderer{});
    world->ProcessCommands();

    const PerformanceBudgetSample withSkinned =
        PerformanceBudgetSampler::CaptureLiveSample(BudgetScope::WholeScene);
    EXPECT_EQ(withSkinned.SkinnedMeshCount, baseline.SkinnedMeshCount + 1u);
    EXPECT_GT(withSkinned.VramBufferBytes, baseline.VramBufferBytes);

    if (auto* renderServices = EngineCore::GetInstance().GetRenderServices())
    {
        auto cloud = std::make_shared<GaussianSplatting::SplatCloud>();
        cloud->ShDegree = 3u;
        cloud->Splats.resize(10000u);
        Engine::Renderer::GaussianSplatSubmission sub{};
        sub.Cloud = cloud;
        sub.MaxShDegree = 3u;
        const std::uint64_t expectedSplatBytes = EstimateGaussianSplatGpuBufferBytes(10000u, 3u);

        renderServices->SubmitGaussianSplats(world->GetWorldId(), std::move(sub));
        const PerformanceBudgetSample withSplat =
            PerformanceBudgetSampler::CaptureLiveSample(BudgetScope::WholeScene);
        EXPECT_GE(withSplat.VramBufferBytes, withSkinned.VramBufferBytes + expectedSplatBytes);
        renderServices->BeginWorldDrawFrame();
    }
}

TEST(PerformanceBudgetModelTests, DeviceTierAndPerformancePreferenceMappingsCoverAllTargetCategories)
{
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::None), std::nullopt);

    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::IOS), Settings::DeviceTier::Mobile);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::IOS_iPhone12), Settings::DeviceTier::Mobile);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::IOS_iPhone18Pro), Settings::DeviceTier::Mobile);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Android), Settings::DeviceTier::Mobile);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Android_GalaxyA55), Settings::DeviceTier::Mobile);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Android_GalaxyS25Ultra), Settings::DeviceTier::Mobile);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Android_Pixel8), Settings::DeviceTier::Mobile);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Android_Pixel9Pro), Settings::DeviceTier::Mobile);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Web), Settings::DeviceTier::Mobile);

    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Android_AynThor), Settings::DeviceTier::HandheldLow);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Android_AynOdin2), Settings::DeviceTier::HandheldLow);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Android_AynOdin3), Settings::DeviceTier::HandheldLow);

    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::SteamDeck), Settings::DeviceTier::Handheld);

    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::SteamMachine), Settings::DeviceTier::CompactDesktop);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::DesktopLow), Settings::DeviceTier::CompactDesktop);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::AppleSilicon_M1), Settings::DeviceTier::CompactDesktop);

    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::AppleSilicon), Settings::DeviceTier::Desktop);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::AppleSilicon_M2), Settings::DeviceTier::Desktop);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::AppleSilicon_M4), Settings::DeviceTier::Desktop);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::AppleSilicon_M5), Settings::DeviceTier::Desktop);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::DesktopMid), Settings::DeviceTier::Desktop);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::DesktopHigh), Settings::DeviceTier::Desktop);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Desktop_NvidiaRtx3060), Settings::DeviceTier::Desktop);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Desktop_NvidiaRtx5090), Settings::DeviceTier::Desktop);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Desktop_AmdRx6600), Settings::DeviceTier::Desktop);
    EXPECT_EQ(DeviceTierForTargetPlatform(TargetPlatform::Desktop_AmdRx7900Xtx), Settings::DeviceTier::Desktop);

    EXPECT_EQ(PerformancePreferenceForUpscaling(TargetUpscaling::Native),
              Settings::PerformancePreference::Auto);
    EXPECT_EQ(PerformancePreferenceForUpscaling(TargetUpscaling::UltraQuality),
              Settings::PerformancePreference::Quality);
    EXPECT_EQ(PerformancePreferenceForUpscaling(TargetUpscaling::Quality),
              Settings::PerformancePreference::Quality);
    EXPECT_EQ(PerformancePreferenceForUpscaling(TargetUpscaling::Balanced),
              Settings::PerformancePreference::Balanced);
    EXPECT_EQ(PerformancePreferenceForUpscaling(TargetUpscaling::Performance),
              Settings::PerformancePreference::Performance);
}

TEST_F(PerformanceBudgetUiTests, DeviceTierPreviewResolvesProfileAndInvokesApplyAndRestore)
{
    int applyCount = 0;
    int restoreCount = 0;
    Settings::DeviceTier lastTier = Settings::DeviceTier::Desktop;
    Settings::PerformancePreference lastPref = Settings::PerformancePreference::Auto;
    Settings::DeviceTierProfile lastProfile{};

    PerformanceBudgetHostServices services;
    services.ApplyDevicePreview = [&applyCount, &lastProfile, &lastTier, &lastPref](
                                      const Settings::DeviceTierProfile& profile,
                                      Settings::DeviceTier tier,
                                      Settings::PerformancePreference pref) {
        ++applyCount;
        lastProfile = profile;
        lastTier = tier;
        lastPref = pref;
    };
    services.RestoreDevicePreview = [&restoreCount]() { ++restoreCount; };

    PerformanceBudgetState& state = PerformanceBudgetState::Get();
    state.SetHostServices(std::move(services));

    state.SetPlatform(TargetPlatform::None);
    EXPECT_FALSE(state.GetActiveDeviceTierProfile().has_value());
    EXPECT_FALSE(state.GetPreviewDeviceLook());

    state.SetPlatform(TargetPlatform::SteamDeck);
    state.CommitTargetFps(45);
    state.SetUpscaling(TargetUpscaling::Balanced);
    const std::optional<Settings::DeviceTierProfile> deckProfile = state.GetActiveDeviceTierProfile();
    ASSERT_TRUE(deckProfile.has_value());
    EXPECT_FLOAT_EQ(deckProfile->TargetFps, 45.0f);
    EXPECT_EQ(deckProfile->Quality.RenderScaleMode, Engine::Renderer::DynamicResolutionMode::Fixed);
    EXPECT_NEAR(deckProfile->Quality.RenderScale, 0.59f, 0.01f);
    EXPECT_EQ(applyCount, 0);
    EXPECT_EQ(restoreCount, 0);

    state.SetPreviewDeviceLook(true);
    EXPECT_TRUE(state.GetPreviewDeviceLook());
    EXPECT_EQ(applyCount, 1);
    EXPECT_EQ(lastTier, Settings::DeviceTier::Handheld);
    EXPECT_EQ(lastPref, Settings::PerformancePreference::Balanced);
    EXPECT_FLOAT_EQ(lastProfile.TargetFps, 45.0f);

    state.SetPlatform(TargetPlatform::SteamMachine);
    EXPECT_EQ(applyCount, 2);
    EXPECT_EQ(lastTier, Settings::DeviceTier::CompactDesktop);

    state.SetUpscaling(TargetUpscaling::Performance);
    EXPECT_EQ(applyCount, 3);
    EXPECT_EQ(lastPref, Settings::PerformancePreference::Performance);
    EXPECT_NEAR(lastProfile.Quality.RenderScale, 0.50f, 0.01f);

    state.PreviewTargetFps(90);
    EXPECT_EQ(applyCount, 4);
    EXPECT_FLOAT_EQ(lastProfile.TargetFps, 90.0f);

    state.CommitTargetFps(120);
    EXPECT_EQ(applyCount, 5);
    EXPECT_FLOAT_EQ(lastProfile.TargetFps, 120.0f);

    state.SetPlatform(TargetPlatform::None);
    EXPECT_EQ(restoreCount, 1);

    state.SetPlatform(TargetPlatform::IOS);
    EXPECT_EQ(applyCount, 6);
    EXPECT_EQ(lastTier, Settings::DeviceTier::Mobile);

    state.SetPreviewDeviceLook(false);
    EXPECT_EQ(restoreCount, 2);
    EXPECT_FALSE(state.GetPreviewDeviceLook());

    state.SetUpscaling(TargetUpscaling::Quality);
    EXPECT_EQ(applyCount, 6);
    EXPECT_EQ(restoreCount, 2);
}

TEST_F(PerformanceBudgetUiTests, ToolbarPreviewButtonAndPanelDeviceTierSectionStaySynced)
{
    int applyCount = 0;
    int restoreCount = 0;
    PerformanceBudgetHostServices services;
    services.ApplyDevicePreview = [&applyCount](const Settings::DeviceTierProfile&,
                                                Settings::DeviceTier,
                                                Settings::PerformancePreference) { ++applyCount; };
    services.RestoreDevicePreview = [&restoreCount]() { ++restoreCount; };

    PerformanceBudgetState& state = PerformanceBudgetState::Get();
    state.SetHostServices(std::move(services));
    state.SetPlatform(TargetPlatform::None);
    state.SetPlatform(TargetPlatform::SteamDeck);
    state.CommitTargetFps(60);

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};
    auto widgetOwned = std::make_unique<ScenePerformanceBudgetWidget>();
    ScenePerformanceBudgetWidget* widget = widgetOwned.get();
    auto panelOwned = std::make_unique<PerformanceBudgetPanel>();
    PerformanceBudgetPanel* panel = panelOwned.get();

    auto rootOwned = std::make_unique<UIElement>();
    rootOwned->AddChild(std::move(widgetOwned));
    rootOwned->AddChild(std::move(panelOwned));
    manager.SetRoot(std::move(rootOwned));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 480.0f, 700.0f);
    panel->OnPostLayout();

    Toggle* previewToggle = nullptr;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        manager.GetDispatcher()->Drain();
        previewToggle = dynamic_cast<Toggle*>(panel->FindById("PerfBudgetPreviewToggle"_sid));
        if (previewToggle)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    ASSERT_NE(previewToggle, nullptr) << "PerformanceBudgetPanel device tier section did not bind";
    auto* previewBtn = dynamic_cast<Button*>(widget->FindById("PerfBudgetPreviewBtn"_sid));
    auto* deviceCard = panel->FindById("PerfBudgetDeviceProfileCard"_sid);
    auto* tierSummary = dynamic_cast<Label*>(panel->FindById("PerfBudgetDeviceTierSummary"_sid));
    auto* rtSummary = dynamic_cast<Label*>(panel->FindById("PerfBudgetDeviceRtSummary"_sid));
    auto* fogOceanSummary = dynamic_cast<Label*>(panel->FindById("PerfBudgetDeviceFogOceanSummary"_sid));
    auto* grassAssetSummary = dynamic_cast<Label*>(panel->FindById("PerfBudgetDeviceGrassAssetSummary"_sid));
    ASSERT_NE(previewBtn, nullptr);
    ASSERT_NE(deviceCard, nullptr);
    ASSERT_NE(tierSummary, nullptr);
    ASSERT_NE(rtSummary, nullptr);
    ASSERT_NE(fogOceanSummary, nullptr);
    ASSERT_NE(grassAssetSummary, nullptr);

    EXPECT_FALSE(previewBtn->HasClass("hidden"));
    EXPECT_FALSE(previewBtn->HasClass("active"));
    EXPECT_FALSE(previewToggle->IsChecked());
    EXPECT_FALSE(deviceCard->HasClass("hidden"));
    EXPECT_NE(tierSummary->GetText().find("Handheld"), std::string::npos);
    EXPECT_NE(tierSummary->GetText().find("60 FPS"), std::string::npos);
    EXPECT_NE(rtSummary->GetText().find("RT:"), std::string::npos);
    EXPECT_NE(fogOceanSummary->GetText().find("Fog:"), std::string::npos);
    EXPECT_NE(fogOceanSummary->GetText().find("Ocean:"), std::string::npos);
    EXPECT_NE(grassAssetSummary->GetText().find("Grass:"), std::string::npos);
    EXPECT_NE(grassAssetSummary->GetText().find("Textures:"), std::string::npos);
    EXPECT_NE(previewBtn->GetTooltip().find("handheld"), std::string::npos);

    previewBtn->TriggerClick();
    EXPECT_TRUE(state.GetPreviewDeviceLook());
    EXPECT_TRUE(previewBtn->HasClass("active"));
    EXPECT_TRUE(previewToggle->IsChecked());
    EXPECT_EQ(applyCount, 1);

    previewToggle->SetChecked(false);
    EXPECT_FALSE(state.GetPreviewDeviceLook());
    EXPECT_FALSE(previewBtn->HasClass("active"));
    EXPECT_FALSE(previewToggle->IsChecked());
    EXPECT_EQ(restoreCount, 1);

    state.SetPlatform(TargetPlatform::None);
    EXPECT_TRUE(previewBtn->HasClass("hidden"));
    EXPECT_TRUE(deviceCard->HasClass("hidden"));
}

TEST_F(PerformanceBudgetUiTests, SwitchingPlatformPrewarmsShadersAndDisplaysCompilationWarning)
{
    std::vector<std::uint32_t> prewarmedSamples;
    ShaderWarmupStatus warmup{true, 12u, 30u, 18u};
    PerformanceBudgetHostServices services;
    services.PrewarmPreviewShaders = [&prewarmedSamples](std::uint32_t samples) {
        prewarmedSamples.push_back(samples);
    };
    services.QueryShaderWarmupStatus = [&warmup]() { return warmup; };

    PerformanceBudgetState& state = PerformanceBudgetState::Get();
    state.SetHostServices(std::move(services));
    state.SetPlatform(TargetPlatform::None);
    state.SetPlatform(TargetPlatform::SteamDeck);
    ASSERT_FALSE(prewarmedSamples.empty());
    EXPECT_EQ(prewarmedSamples.back(), 1u);
    EXPECT_TRUE(state.GetShaderWarmupStatus().Compiling);
    EXPECT_EQ(state.GetShaderWarmupStatus().Remaining, 18u);

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};
    auto widgetOwned = std::make_unique<ScenePerformanceBudgetWidget>();
    ScenePerformanceBudgetWidget* widget = widgetOwned.get();
    auto panelOwned = std::make_unique<PerformanceBudgetPanel>();
    PerformanceBudgetPanel* panel = panelOwned.get();

    auto rootOwned = std::make_unique<UIElement>();
    rootOwned->AddChild(std::move(widgetOwned));
    rootOwned->AddChild(std::move(panelOwned));
    manager.SetRoot(std::move(rootOwned));
    UILayoutAccess::SetLastLayoutRect(*panel, 0.0f, 0.0f, 480.0f, 700.0f);
    panel->OnPostLayout();

    Label* panelWarn = nullptr;
    Label* postRainSummary = nullptr;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        manager.GetDispatcher()->Drain();
        panelWarn = dynamic_cast<Label*>(panel->FindById("PerfBudgetDeviceShaderWarning"_sid));
        postRainSummary = dynamic_cast<Label*>(panel->FindById("PerfBudgetDevicePostRainSummary"_sid));
        if (panelWarn && postRainSummary)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    auto* toolbarWarn = dynamic_cast<Label*>(widget->FindById("PerfBudgetShaderWarnLabel"_sid));
    ASSERT_NE(toolbarWarn, nullptr);
    ASSERT_NE(panelWarn, nullptr);
    ASSERT_NE(postRainSummary, nullptr);

    EXPECT_FALSE(toolbarWarn->HasClass("hidden"));
    EXPECT_NE(toolbarWarn->GetText().find("18"), std::string::npos);
    EXPECT_FALSE(panelWarn->HasClass("hidden"));
    EXPECT_NE(panelWarn->GetText().find("12/30"), std::string::npos);
    EXPECT_NE(postRainSummary->GetText().find("Rain:"), std::string::npos);

    // Draining shader compilation hides both warnings cleanly.
    warmup = {false, 30u, 30u, 0u};
    state.RefreshFromEngine();
    manager.GetDispatcher()->Drain();
    EXPECT_FALSE(state.GetShaderWarmupStatus().Compiling);
    EXPECT_TRUE(toolbarWarn->HasClass("hidden"));
    EXPECT_TRUE(panelWarn->HasClass("hidden"));
}

TEST(PerformanceBudgetCssTests, ToolbarButtonsAndShaderPillShareUniformHeight)
{
    const std::filesystem::path cssPath =
        std::filesystem::path(GE_EDITOR_SOURCE_DIR) /
        "Assets/UI/controls/PerformanceBudget/ScenePerformanceBudgetWidget.css";
    std::ifstream file(cssPath);
    ASSERT_TRUE(file.is_open()) << "Missing CSS file: " << cssPath;
    std::ostringstream buffer;
    buffer << file.rdbuf();

    Stylesheet sheet;
    ASSERT_TRUE(UIParsing::CSSParser::ParseStylesFromString(buffer.str(), sheet));
    const std::vector<const Stylesheet*> sheets{&sheet};

    const auto resolve = [&](const char* className) {
        UIElement el;
        el.AddClass(className);
        return UIParsing::CSSParser::ComputeStyleFor(
            el, sheets, UIParsing::ElementState{}, static_cast<const ResolvedStyle*>(nullptr));
    };

    for (const char* className : {"perf-budget-preview-btn", "perf-budget-shader-warn",
                                  "perf-budget-warning-btn", "perf-budget-open-panel-btn"})
    {
        const ResolvedStyle style = resolve(className);
        EXPECT_EQ(style.Layout.Height.Unit, StyleLength::UnitType::Px) << className;
        EXPECT_FLOAT_EQ(style.Layout.Height.Value, 24.0f) << className;
        EXPECT_EQ(style.Layout.MinHeight.Unit, StyleLength::UnitType::Px) << className;
        EXPECT_FLOAT_EQ(style.Layout.MinHeight.Value, 24.0f) << className;
    }

    const ResolvedStyle sliderStyle = resolve("perf-budget-fps-slider");
    EXPECT_EQ(sliderStyle.Layout.Height.Unit, StyleLength::UnitType::Px);
    EXPECT_FLOAT_EQ(sliderStyle.Layout.Height.Value, 24.0f);
}

TEST(PerformanceBudgetModelTests, EditorOverheadPassFilterParsesBracketedNamedViewTagsAndEditorAuxPasses)
{
    EXPECT_TRUE(IsPassForTargetWorldView("RenderEntities[Scene View#2]", 2u, false));
    EXPECT_FALSE(IsPassForTargetWorldView("RenderEntities[Probe.12884901981#3].Slice128", 2u, false));
    EXPECT_TRUE(IsPassForTargetWorldView("ShadowMinMaxPyramid.Level0[View#2]", 2u, false));
    EXPECT_FALSE(IsPassForTargetWorldView("ShadowMinMaxPyramid.Level0[View#4]", 2u, false));
    EXPECT_FALSE(IsPassForTargetWorldView("PointShadow[View#4.Face0]", 2u, false));
    EXPECT_TRUE(IsPassForTargetWorldView("PointShadow[View#2.Face0]", 2u, false));
    EXPECT_TRUE(IsEditorOverheadRenderPass("VideoPlayer Upload"));
    EXPECT_TRUE(IsEditorOverheadRenderPass("GraphPreview.Atlas"));
}

TEST(PerformanceBudgetModelTests, EmptySceneOnFastMetalHostStaysWithinSteamDeckBudgetDespiteEncoderFloorsAndSmallViewport)
{
    PerformanceBudgetSample emptyScene;
    emptyScene.RenderPasses = 24u;
    emptyScene.RenderBarriers = 64u;
    emptyScene.VramTotalBytes = EstimatePlayerRenderTargetVramBytes(emptyScene);
    emptyScene.LiveGpu.HasValidTimings = true;
    emptyScene.LiveGpu.HasHostHardwareProfile = true;
    emptyScene.LiveGpu.HostArchitecture = GpuArchitectureClass::AppleTbdr;
    emptyScene.LiveGpu.HostRelativeGpuThroughput = EstimateHostRelativeGpuThroughput("Apple M5 Ultra");
    emptyScene.LiveGpu.HostBucketThroughputs = EstimateHostGpuThroughputs("Apple M5 Ultra");
    emptyScene.LiveGpu.HostViewportWidth = 640u;
    emptyScene.LiveGpu.HostViewportHeight = 400u;
    emptyScene.LiveGpu.IsEncoderSpan = true;
    emptyScene.LiveGpu.IsDebugBuild = true;
    emptyScene.LiveGpu.GeometryMs = 0.8f;
    emptyScene.LiveGpu.GeometryPassCount = 4u;
    emptyScene.LiveGpu.ShadowsLightingMs = 1.4f;
    emptyScene.LiveGpu.ShadowsLightingPassCount = 10u;
    emptyScene.LiveGpu.DrawPassesMs = 1.2f;
    emptyScene.LiveGpu.DrawPassesPassCount = 12u;
    emptyScene.LiveGpu.PostReflectionsMs = 1.0f;
    emptyScene.LiveGpu.PostReflectionsPassCount = 6u;
    emptyScene.LiveGpu.TotalGpuMs = 4.4f;

    const PerformanceBudgetReport deck60 =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 60, emptyScene);
    EXPECT_FALSE(deck60.IsOverBudget)
        << "Empty scene over budget on Steam Deck 60 FPS: " << deck60.EstimatedFrameMs << " ms";
    EXPECT_LT(deck60.EstimatedFrameMs, 6.0f);
    EXPECT_GE(deck60.LikelihoodPercent, 90.0f);
    EXPECT_EQ(deck60.OverallSeverity, BudgetSeverity::Good);

    const PerformanceBudgetReport deck120 =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 120, emptyScene);
    EXPECT_FALSE(deck120.IsOverBudget)
        << "Empty scene over budget on Steam Deck 120 FPS: " << deck120.EstimatedFrameMs << " ms";

    for (int id = 1; id <= static_cast<int>(TargetPlatform::Desktop_AmdRx7900Xtx); ++id)
    {
        const auto platform = static_cast<TargetPlatform>(id);
        const PlatformProfile* profile = FindPlatformProfile(platform);
        ASSERT_NE(profile, nullptr);
        const PerformanceBudgetReport report = EvaluatePerformanceBudget(platform, 60, emptyScene);
        EXPECT_FALSE(report.IsOverBudget)
            << "Empty scene over budget on " << profile->DisplayName << ": "
            << report.EstimatedFrameMs << " ms vs " << report.BudgetMs << " ms";
    }

    PerformanceBudgetSample heavyScene = MakeHeavySceneSample();
    heavyScene.LiveGpu = emptyScene.LiveGpu;
    heavyScene.LiveGpu.GeometryMs = 3.5f;
    heavyScene.LiveGpu.ShadowsLightingMs = 2.5f;
    heavyScene.LiveGpu.DrawPassesMs = 1.8f;
    heavyScene.LiveGpu.PostReflectionsMs = 1.6f;
    heavyScene.LiveGpu.TotalGpuMs = 9.4f;
    const PerformanceBudgetReport heavyDeck60 =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 60, heavyScene);
    EXPECT_TRUE(heavyDeck60.IsOverBudget);
}

TEST_F(PerformanceBudgetUiTests, RollingMedianRejectsSingleFrameLiveGpuSpikeAndSkipsShaderWarmupFrames)
{
    float liveMs = 0.8f;
    ShaderWarmupStatus warmup{false, 10u, 10u, 0u};

    PerformanceBudgetHostServices services;
    services.QueryShaderWarmupStatus = [&warmup]() { return warmup; };
    services.ReadLiveGpuPassTimings = [&liveMs](BudgetScope, LiveGpuPassTimings& outTimings) {
        outTimings = {};
        outTimings.HasValidTimings = true;
        outTimings.HasHostHardwareProfile = true;
        outTimings.HostArchitecture = GpuArchitectureClass::DesktopImmediate;
        outTimings.HostRelativeGpuThroughput = 1.0f;
        outTimings.HostBucketThroughputs = {1.0f, 1.0f, 1.0f, 1.0f};
        outTimings.HostViewportWidth = 1280u;
        outTimings.HostViewportHeight = 800u;
        outTimings.DrawPassesMs = liveMs;
        outTimings.TotalGpuMs = liveMs;
    };

    PerformanceBudgetState& state = PerformanceBudgetState::Get();
    state.SetHostServices(std::move(services));
    state.SetPlatform(TargetPlatform::None);
    state.SetPlatform(TargetPlatform::SteamDeck);
    state.CommitTargetFps(60);

    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    ASSERT_NE(world, nullptr);
    ECS::Entity mesh = world->Create();
    mesh.Set(Components::MeshRenderer{});
    world->ProcessCommands();

    // Seed three steady light frames, then inject a single 40 ms spike.
    liveMs = 0.8f;
    state.RefreshFromEngine();
    state.RefreshFromEngine();
    state.RefreshFromEngine();
    const float steadyWithMeshMs = state.GetReport().EstimatedFrameMs;
    const float steadyWithMeshLikelihood = state.GetReport().LikelihoodPercent;

    liveMs = 40.0f;
    state.RefreshFromEngine();
    EXPECT_NEAR(state.GetReport().EstimatedFrameMs, steadyWithMeshMs, 1.0f);
    EXPECT_GE(state.GetReport().LikelihoodPercent, steadyWithMeshLikelihood - 5.0f);
    EXPECT_GE(state.GetReport().LikelihoodPercent, 50.0f);

    // Compilation-stalled frames during shader warmup must be ignored.
    warmup = {true, 2u, 10u, 8u};
    liveMs = 60.0f;
    state.RefreshFromEngine();
    EXPECT_NEAR(state.GetReport().EstimatedFrameMs, steadyWithMeshMs, 1.0f);
    EXPECT_GE(state.GetReport().LikelihoodPercent, 50.0f);
}

TEST_F(PerformanceBudgetUiTests, SwitchingPlatformResetsResolutionOverrideAndToolbarShowsActiveOverrideTag)
{
    PerformanceBudgetState& state = PerformanceBudgetState::Get();
    state.SetPlatform(TargetPlatform::SteamMachine);
    state.SetResolution(TargetResolution::P2160);
    ASSERT_EQ(state.GetResolution(), TargetResolution::P2160);

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    UIManager manager{nullptr, &assets};
    auto widgetOwned = std::make_unique<ScenePerformanceBudgetWidget>();
    ScenePerformanceBudgetWidget* widget = widgetOwned.get();
    manager.SetRoot(std::move(widgetOwned));

    auto* likelihoodLabel = dynamic_cast<Label*>(widget->FindById("PerfBudgetLikelihoodLabel"_sid));
    ASSERT_NE(likelihoodLabel, nullptr);
    EXPECT_NE(likelihoodLabel->GetText().find("4K"), std::string::npos);

    // Switching platform must reset stale resolution override back to Native.
    state.SetPlatform(TargetPlatform::SteamDeck);
    EXPECT_EQ(state.GetResolution(), TargetResolution::Native);
    EXPECT_EQ(state.GetReport().EffectiveResolution, TargetResolution::P800);
    EXPECT_EQ(state.GetReport().ResolutionWidth, 1280u);
    EXPECT_EQ(state.GetReport().ResolutionHeight, 800u);
    EXPECT_EQ(likelihoodLabel->GetText().find("4K"), std::string::npos);

    // Explicit per-platform override on Steam Deck displays short resolution tag.
    state.SetResolution(TargetResolution::P1080);
    EXPECT_NE(likelihoodLabel->GetText().find("1080p"), std::string::npos);
}

TEST(PerformanceBudgetModelTests, EmptySceneWithDefaultLightingAndSkeletonPassesFitsSteamDeck60And120Fps)
{
    PerformanceBudgetSample emptyStarter;
    emptyStarter.EntityCount = 4u;
    emptyStarter.ActiveLightCount = 1u;
    emptyStarter.ShadowCastingLightCount = 1u;
    emptyStarter.DirectionalShadowCascades = 4u;
    emptyStarter.PostProcessVolumeCount = 1u;
    emptyStarter.RenderPasses = 42u;
    emptyStarter.RenderBarriers = 104u;
    emptyStarter.VramTotalBytes = EstimatePlayerRenderTargetVramBytes(emptyStarter);

    const PerformanceBudgetReport deck60 =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 60, emptyStarter);
    EXPECT_FALSE(deck60.IsOverBudget) << "est=" << deck60.EstimatedFrameMs << " ms";
    EXPECT_GE(deck60.LikelihoodPercent, 90.0f);
    EXPECT_EQ(deck60.OverallSeverity, BudgetSeverity::Good);

    const PerformanceBudgetReport deck120 =
        EvaluatePerformanceBudget(TargetPlatform::SteamDeck, 120, emptyStarter);
    EXPECT_FALSE(deck120.IsOverBudget) << "est=" << deck120.EstimatedFrameMs << " ms";
    EXPECT_GE(deck120.LikelihoodPercent, 90.0f);
    EXPECT_EQ(deck120.OverallSeverity, BudgetSeverity::Good);

    EXPECT_TRUE(IsEditorOverheadRenderPass("UI Overlay"));
    EXPECT_TRUE(IsEditorOverheadRenderPass("FinalSRGBEncode"));
    EXPECT_TRUE(IsEditorOverheadRenderPass("scene_main.Finalized"));
}

} // namespace GameEngine::Editor
