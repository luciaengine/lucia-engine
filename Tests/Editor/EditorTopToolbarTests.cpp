// The top toolbar Play button's tooltip states when editor audio is muted,
// on startup from saved preferences and whenever the audio state toggles.

#include "UI/Controls/EditorTopToolbar.h"

#include "Audio/AudioSystem.h"
#include "Core/Engine.h"
#include "Editor/Settings/AudioEnabledSettings.h"
#include "EditorPanelIds.h"
#include "Platform/Process.h"
#include "PlayMode/PlayButtonMenu.h"
#include "UI/Controls/Button.h"
#include "UI/Parsers/XMLParser.h"
#include "UI/Registration/ElementRegistration.h"
#include "StagedTestPaths.h"

#include <fstream>
#include <iterator>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

namespace
{

using GameEngine::Button;
using GameEngine::ContextMenuManipulator;
using GameEngine::EditorTopToolbar;
using GameEngine::EngineCore;
using GameEngine::UIElement;
namespace Audio = GameEngine::Audio;
namespace Editor = GameEngine::Editor;
namespace EditorPanelIds = GameEngine::EditorPanelIds;
namespace Platform = GameEngine::Platform;

constexpr const char* kPlayEnabledTooltip = "Play. Right-click for options.";
constexpr const char* kPlayMutedTooltip = "Play. Audio muted. Right-click for options.";
constexpr const char* kAudioEnabledLabel = "Audio Enabled";

void SetUserDataRoot(const std::string& root)
{
#ifdef _WIN32
    _putenv_s("GE_EDITOR_USER_DATA_ROOT", root.c_str());
#else
    if (root.empty())
        unsetenv("GE_EDITOR_USER_DATA_ROOT");
    else
        setenv("GE_EDITOR_USER_DATA_ROOT", root.c_str(), 1);
#endif
}

class EditorTopToolbarTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        if (const char* previous = std::getenv("GE_EDITOR_USER_DATA_ROOT"))
            m_PreviousRoot = previous;
        m_UserDataRoot = std::filesystem::temp_directory_path() /
                         ("EditorTopToolbarTests_user_data_" +
                          std::to_string(Platform::GetCurrentProcessId()));
        std::filesystem::remove_all(m_UserDataRoot);
        std::filesystem::create_directories(m_UserDataRoot);
        SetUserDataRoot(m_UserDataRoot.string());

        if (Audio::AudioSystem* audio = EngineCore::GetInstance().GetAudioSystem())
        {
            m_HadAudioSystem = true;
            m_PreviousMuted = audio->IsMasterMuted();
            audio->SetMasterMuted(false);
        }
    }

    void TearDown() override
    {
        if (m_HadAudioSystem)
        {
            if (Audio::AudioSystem* audio = EngineCore::GetInstance().GetAudioSystem())
                audio->SetMasterMuted(m_PreviousMuted);
        }
        SetUserDataRoot(m_PreviousRoot);
        std::error_code ignored;
        std::filesystem::remove_all(m_UserDataRoot, ignored);
    }

    static Button* AddPlayButton(UIElement& root)
    {
        auto playButton = std::make_unique<Button>();
        playButton->SetId(EditorPanelIds::TopToolbarCenter4);
        Button* rawButton = playButton.get();
        root.AddChild(std::move(playButton));
        return rawButton;
    }

    std::filesystem::path m_UserDataRoot;
    std::string m_PreviousRoot;
    bool m_HadAudioSystem = false;
    bool m_PreviousMuted = false;
};

TEST_F(EditorTopToolbarTest, BudgetFollowsSearchAndOpensItsPanelOnce)
{
    std::ifstream in(GameEngine::TestPaths::ExecutableDirectory() / "Assets/UI/controls/EditorTopToolbar.uxml");
    ASSERT_TRUE(in);
    const std::string xml{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    GameEngine::UIRegistration::RegisterBuiltInControls();
    std::unique_ptr<UIElement> root;
    ASSERT_TRUE(GameEngine::UIParsing::XMLParser::ParseLayoutFromString(xml, root));

    EditorTopToolbar toolbar;
    EditorTopToolbar::Callbacks callbacks;
    callbacks.getPanelMenuEntries = [] {
        return std::vector<EditorTopToolbar::PanelMenuEntry>{
            {"Assistant", "Assistant", {}, {}, true, {}},
            {"PerformanceBudget", "Performance Budget", {}, "dock-performance-budget-icon", false, {}}};
    };
    std::vector<std::string> opened;
    callbacks.onPanelMenuEntryClicked = [&](const std::string& id) { opened.push_back(id); };
    toolbar.WireControls(root.get(), nullptr, callbacks);
    toolbar.SyncPanelButtons(root.get());
    toolbar.SyncPanelButtons(root.get());
    auto* search = root->FindById(GameEngine::HashStringId("TopToolbarUniversalSearch"));
    ASSERT_NE(search, nullptr);
    std::vector<std::string> ids;
    for (const auto& child : search->GetParent()->GetChildren())
        ids.push_back(child->GetId());
    EXPECT_EQ(ids, (std::vector<std::string>{
        "TopToolbarLeft1", "TopToolbarLeft2", "TopToolbarPackages", "TopToolbarLeft3",
        "TopToolbarTodos", "TopToolbarBookmarks", "TopToolbarBuild", "TopToolbarSettings",
        "TopToolbarLog", "TopToolbarMixer", "TopToolbarRight1", "TopToolbarHelp",
        "TopToolbarPanel.Assistant", "TopToolbarPanel.LucAiCanvas", "TopToolbarUniversalSearch",
        "TopToolbarPanel.PerformanceBudget"}));

    auto* budget = dynamic_cast<Button*>(root->FindById(GameEngine::HashStringId("TopToolbarPanel.PerformanceBudget")));
    ASSERT_NE(budget, nullptr);
    EXPECT_FALSE(budget->HasClass("hidden"));
    EXPECT_TRUE(budget->HasClass("dock-performance-budget-icon"));
    budget->TriggerClick();
    EXPECT_EQ(opened, (std::vector<std::string>{"PerformanceBudget"}));
}

TEST_F(EditorTopToolbarTest, AiBoardOpensOnceFromTheLeftToolbar)
{
    std::ifstream in(GameEngine::TestPaths::ExecutableDirectory() / "Assets/UI/controls/EditorTopToolbar.uxml");
    ASSERT_TRUE(in);
    const std::string xml{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    GameEngine::UIRegistration::RegisterBuiltInControls();
    std::unique_ptr<UIElement> root;
    ASSERT_TRUE(GameEngine::UIParsing::XMLParser::ParseLayoutFromString(xml, root));

    EditorTopToolbar toolbar;
    EditorTopToolbar::Callbacks callbacks;
    callbacks.getPanelMenuEntries = [] {
        return std::vector<EditorTopToolbar::PanelMenuEntry>{{"LucAiCanvas", "AI Board", {}, "ai-board-icon", false, {}}};
    };
    std::vector<std::string> opened;
    callbacks.onPanelMenuEntryClicked = [&](const std::string& id) { opened.push_back(id); };
    toolbar.WireControls(root.get(), nullptr, callbacks);
    toolbar.SyncPanelButtons(root.get());
    toolbar.SyncPanelButtons(root.get());

    auto* board = dynamic_cast<Button*>(root->FindById(GameEngine::HashStringId("TopToolbarPanel.LucAiCanvas")));
    ASSERT_NE(board, nullptr);
    ASSERT_NE(board->GetParent(), nullptr);
    EXPECT_TRUE(board->GetParent()->HasClass("toolbar-icons-left"));
    EXPECT_EQ(board->GetTooltip(), "AI Board");
    EXPECT_TRUE(board->HasClass("ai-board-icon"));
    EXPECT_FALSE(board->HasClass("hidden"));
    board->TriggerClick();
    EXPECT_EQ(opened, (std::vector<std::string>{"LucAiCanvas"}));
}

TEST_F(EditorTopToolbarTest, AiAssistantSitsLeftAndSearchRightOfAiBoardByDefault)
{
    std::ifstream in(GameEngine::TestPaths::ExecutableDirectory() / "Assets/UI/controls/EditorTopToolbar.uxml");
    ASSERT_TRUE(in);
    const std::string xml{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    GameEngine::UIRegistration::RegisterBuiltInControls();
    std::unique_ptr<UIElement> root;
    ASSERT_TRUE(GameEngine::UIParsing::XMLParser::ParseLayoutFromString(xml, root));

    EditorTopToolbar toolbar;
    EditorTopToolbar::Callbacks callbacks;
    callbacks.getPanelMenuEntries = [] {
        return std::vector<EditorTopToolbar::PanelMenuEntry>{
            {"AIAssistant", "AI Assistant", {}, {}, true, {}},
            {"LucAiCanvas", "AI Board", {}, "ai-board-icon", false, {}},
            {"Humanoid", "Humanoid", {}, {}, true, {}},
            {"PerformanceBudget", "Performance Budget", {}, "dock-performance-budget-icon", false, {}}};
    };
    callbacks.onPanelMenuEntryClicked = [](const std::string&) {};
    toolbar.WireControls(root.get(), nullptr, callbacks);
    toolbar.SyncPanelButtons(root.get());
    toolbar.SyncPanelButtons(root.get());

    auto* board = root->FindById(GameEngine::HashStringId("TopToolbarPanel.LucAiCanvas"));
    ASSERT_NE(board, nullptr);
    std::vector<std::string> ids;
    for (const auto& child : board->GetParent()->GetChildren())
        ids.push_back(child->GetId());
    EXPECT_EQ(ids, (std::vector<std::string>{
        "TopToolbarLeft1", "TopToolbarLeft2", "TopToolbarPackages", "TopToolbarLeft3",
        "TopToolbarTodos", "TopToolbarBookmarks", "TopToolbarBuild", "TopToolbarSettings",
        "TopToolbarLog", "TopToolbarMixer", "TopToolbarRight1", "TopToolbarHelp",
        "TopToolbarPanel.Humanoid", "TopToolbarPanel.AIAssistant", "TopToolbarPanel.LucAiCanvas",
        "TopToolbarUniversalSearch", "TopToolbarPanel.PerformanceBudget"}));
}

TEST_F(EditorTopToolbarTest, PlayButtonTooltipMatchesAudioMuteState)
{
    UIElement root;
    Button* playButton = AddPlayButton(root);

    EditorTopToolbar toolbar;
    toolbar.WireControls(&root, nullptr, {});
    ASSERT_EQ(toolbar.GetPlayButton(), playButton);
    EXPECT_EQ(playButton->GetTooltip(), kPlayEnabledTooltip);

    toolbar.SetAudioEnabled(false);
    EXPECT_EQ(playButton->GetTooltip(), kPlayMutedTooltip);

    toolbar.SetAudioEnabled(true);
    EXPECT_EQ(playButton->GetTooltip(), kPlayEnabledTooltip);
}

TEST_F(EditorTopToolbarTest, WireControlsAppliesSavedMutedAudioToPlayButtonTooltip)
{
    Editor::AudioEnabledSettings::Set(nullptr, false);

    UIElement root;
    Button* playButton = AddPlayButton(root);

    EditorTopToolbar toolbar;
    toolbar.WireControls(&root, nullptr, {});
    ASSERT_EQ(toolbar.GetPlayButton(), playButton);
    EXPECT_EQ(playButton->GetTooltip(), kPlayMutedTooltip);
}

TEST_F(EditorTopToolbarTest, PlayMenuAudioToggleUpdatesToolbarTooltip)
{
    UIElement root;
    Button* playButton = AddPlayButton(root);

    EditorTopToolbar toolbar;
    toolbar.WireControls(&root, nullptr, {});
    ASSERT_EQ(toolbar.GetPlayButton(), playButton);

    Audio::AudioSystem* audio = EngineCore::GetInstance().GetAudioSystem();
    const std::vector<ContextMenuManipulator::Item> items = Editor::PlayButtonMenuItems(
        audio, [&toolbar](bool enabled) { toolbar.SetAudioEnabled(enabled); });

    ASSERT_EQ(items.size(), 12u);
    const auto audioIt = std::ranges::find_if(
        items, [](const ContextMenuManipulator::Item& item) { return item.Path == kAudioEnabledLabel; });
    ASSERT_NE(audioIt, items.end());
    ASSERT_TRUE(audioIt->State);
    ASSERT_TRUE(audioIt->OnActivate);
    EXPECT_TRUE(audioIt->State().Checked);
    EXPECT_EQ(playButton->GetTooltip(), kPlayEnabledTooltip);

    audioIt->OnActivate();
    EXPECT_FALSE(audioIt->State().Checked);
    EXPECT_EQ(playButton->GetTooltip(), kPlayMutedTooltip);

    audioIt->OnActivate();
    EXPECT_TRUE(audioIt->State().Checked);
    EXPECT_EQ(playButton->GetTooltip(), kPlayEnabledTooltip);
}

} // namespace
