// ProjectPickerModal recent-project selection: the most recent card defaults to selected on Show
// and refresh (never the New/Open action cards), Enter/NumPadEnter opens the selected card,
// Left/Right arrows move selection except while the search field is focused, and an empty filtered
// list selects nothing safely.

#include <gtest/gtest.h>

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "Editor/Settings/SettingsStore.h"
#include "Input/KeyCodes.h"
#include "Panels/ProjectPicker/ProjectPickerModal.h"
#include "ScopedEditorUserDataRoot.h"
#include "StagedTestPaths.h"
#include "TestTempDir.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/SearchFieldWithFilter.h"
#include "UI/Controls/TextField.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"
#include "UI/UiDispatcher.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace GameEngine
{
namespace
{

namespace fs = std::filesystem;

constexpr int kKeyActionPress = 1;

fs::path Canonical(const fs::path& path)
{
    std::error_code ec;
    const fs::path canonical = fs::weakly_canonical(path, ec);
    return ec ? path.lexically_normal() : canonical.lexically_normal();
}

class ProjectPickerModalTests : public ::testing::Test
{
  protected:
    static void SetUpTestSuite()
    {
        EngineCore& engine = EngineCore::GetInstance();
        if (!engine.IsInitialized())
        {
            ApplicationConfig config{};
            config.AssetDirectory = ".";
            config.WorkspaceDirectory = ".";
            config.EnableEditor = true;
            ASSERT_TRUE(engine.Initialize(config));
        }

        AssetManager& assets = engine.GetAssetManager();
        const fs::path stagedAssets = TestPaths::ExecutableDirectory() / "Assets";
        AssetSourceDesc source{};
        source.Alias = std::string(kAssetSourceAliasEditor);
        source.Root = stagedAssets;
        ASSERT_TRUE(assets.RegisterSource(source)) << "the editor source alias was already mounted";
        assets.WaitForStartupScan(kAssetSourceAliasEditor);
        const GUID layoutGuid = assets.ResolveAssetGuid(
            fs::path("UI") / "controls" / "ProjectPicker" / "ProjectPicker.uxml",
            kAssetSourceAliasEditor);
        ASSERT_FALSE(layoutGuid.IsNull()) << "staged ProjectPicker.uxml was not indexed";
    }

    void SetUp() override
    {
        m_TempRoot = TestUtils::MakeUniqueTempDirectory("project_picker_modal_tests");
        m_UserDataRoot = m_TempRoot / "user";
        fs::create_directories(m_UserDataRoot);

        m_Projects = {
            m_TempRoot / "ProjectAlpha",
            m_TempRoot / "ProjectBeta",
            m_TempRoot / "ProjectGamma",
        };
        for (const fs::path& project : m_Projects)
            fs::create_directories(project);

        m_ScopedUserData = std::make_unique<ScopedEditorUserDataRoot>(m_UserDataRoot);
        WriteRecentProjects(m_Projects);

        m_Ui = std::make_unique<UIManager>(nullptr, &EngineCore::GetInstance().GetAssetManager());
        auto root = std::make_unique<UIElement>();
        auto modal = std::make_unique<ProjectPickerModal>();
        m_Modal = modal.get();
        m_Modal->SetOnFolderSelected([this](const fs::path& path) { m_OpenedProjects.push_back(Canonical(path)); });
        root->AddChild(std::move(modal));
        m_Ui->SetRoot(std::move(root));

        m_Modal->Show();
        PumpUi();
    }

    void TearDown() override
    {
        m_Modal = nullptr;
        m_Ui.reset();
        m_ScopedUserData.reset();
        std::error_code ec;
        fs::remove_all(m_TempRoot, ec);
    }

    static void WriteRecentProjects(const std::vector<fs::path>& projects)
    {
        Editor::SettingsStore prefs = Editor::OpenEditorPreferences();
        std::string err;
        (void)prefs.Load(&err);

        nlohmann::json recentArray = nlohmann::json::array();
        int64_t timestamp = 1700000300;
        for (const fs::path& project : projects)
        {
            recentArray.push_back({{"path", project.string()}, {"lastOpened", timestamp}});
            timestamp -= 60;
        }
        prefs.SetJson("recentProjects", recentArray);
        ASSERT_TRUE(prefs.Save(&err)) << err;
    }

    void PumpUi()
    {
        for (int pass = 0; pass < 4; ++pass)
        {
            if (m_Ui->GetDispatcher() && m_Ui->GetDispatcher()->PendingCount() > 0)
                m_Ui->GetDispatcher()->Drain();
            if (m_Modal)
                m_Modal->Update();
            if (!m_Ui->GetDispatcher() || m_Ui->GetDispatcher()->PendingCount() == 0)
                break;
        }
    }

    UIElement* FindCard(const char* id) const { return m_Modal->FindById(HashStringId(id)); }

    void ExpectSelectedIndex(int expectedIndex) const
    {
        UIElement* newCard = FindCard("recent-project-card-new");
        UIElement* openCard = FindCard("recent-project-card-open");
        ASSERT_NE(newCard, nullptr);
        ASSERT_NE(openCard, nullptr);
        EXPECT_FALSE(newCard->HasClass("selected"));
        EXPECT_FALSE(openCard->HasClass("selected"));

        for (size_t index = 0; index < m_Projects.size(); ++index)
        {
            const std::string id = "recent-project-card-" + std::to_string(index);
            UIElement* card = FindCard(id.c_str());
            ASSERT_NE(card, nullptr) << id;
            EXPECT_EQ(card->HasClass("selected"), static_cast<int>(index) == expectedIndex) << id;
        }
    }

    fs::path m_TempRoot;
    fs::path m_UserDataRoot;
    std::vector<fs::path> m_Projects;
    std::vector<fs::path> m_OpenedProjects;
    std::unique_ptr<ScopedEditorUserDataRoot> m_ScopedUserData;
    std::unique_ptr<UIManager> m_Ui;
    ProjectPickerModal* m_Modal = nullptr;
};

TEST_F(ProjectPickerModalTests, DefaultsSelectionToMostRecentCardAndExcludesActionCards)
{
    ExpectSelectedIndex(0);

    // Calling RefreshRecentProjectsList() again preserves the selected index safely.
    m_Modal->RefreshRecentProjectsList();
    ExpectSelectedIndex(0);
}

TEST_F(ProjectPickerModalTests, EnterOpensDefaultSelectedMostRecentProject)
{
    ASSERT_TRUE(m_OpenedProjects.empty());
    ASSERT_FALSE(m_Modal->GetId().empty());
    ASSERT_EQ(m_Ui->GetFocusedElementId(), m_Modal->GetId());
    EXPECT_TRUE(m_Ui->OnKey(Input::kKeyCode_Enter, kKeyActionPress, 0));
    PumpUi();

    ASSERT_EQ(m_OpenedProjects.size(), 1u);
    EXPECT_EQ(m_OpenedProjects[0], Canonical(m_Projects[0]));
}

TEST_F(ProjectPickerModalTests, ArrowsMoveSelectionAndClampAndNumPadEnterOpensSelected)
{
    ExpectSelectedIndex(0);

    // Left clamps at 0.
    m_Ui->OnKey(Input::kKeyCode_Left, kKeyActionPress, 0);
    ExpectSelectedIndex(0);

    // Right moves across cards and clamps at the last card.
    m_Ui->OnKey(Input::kKeyCode_Right, kKeyActionPress, 0);
    ExpectSelectedIndex(1);
    m_Ui->OnKey(Input::kKeyCode_Right, kKeyActionPress, 0);
    ExpectSelectedIndex(2);
    m_Ui->OnKey(Input::kKeyCode_Right, kKeyActionPress, 0);
    ExpectSelectedIndex(2);

    // Left moves back to index 1.
    m_Ui->OnKey(Input::kKeyCode_Left, kKeyActionPress, 0);
    ExpectSelectedIndex(1);

    // NumPadEnter opens the newly selected project.
    m_Ui->OnKey(Input::kKeyCode_NumPadEnter, kKeyActionPress, 0);
    PumpUi();
    ASSERT_EQ(m_OpenedProjects.size(), 1u);
    EXPECT_EQ(m_OpenedProjects[0], Canonical(m_Projects[1]));

    // Re-showing the picker resets selection back to the most recent card (index 0).
    m_Modal->Show();
    PumpUi();
    ExpectSelectedIndex(0);
}

TEST_F(ProjectPickerModalTests, ArrowsDoNotMoveSelectionWhileSearchFieldIsFocused)
{
    UIElement* searchField = FindCard("project-picker-search-field");
    ASSERT_NE(searchField, nullptr);
    m_Ui->FocusElement(searchField);
    ASSERT_EQ(m_Ui->GetFocusedElementId(), searchField->GetId());

    m_Ui->OnKey(Input::kKeyCode_Right, kKeyActionPress, 0);
    ExpectSelectedIndex(0);
}

TEST_F(ProjectPickerModalTests, EmptyFilteredListSelectsNothingAndDoesNotCrash)
{
    auto* search = dynamic_cast<SearchFieldWithFilter*>(FindCard("project-search"));
    ASSERT_NE(search, nullptr);
    TextField* field = search->GetField();
    ASSERT_NE(field, nullptr);
    ASSERT_TRUE(field->OnChar('z'));
    ASSERT_TRUE(field->OnChar('z'));
    ASSERT_TRUE(field->OnChar('z'));
    PumpUi();

    UIElement* newCard = FindCard("recent-project-card-new");
    UIElement* openCard = FindCard("recent-project-card-open");
    ASSERT_NE(newCard, nullptr);
    ASSERT_NE(openCard, nullptr);
    EXPECT_FALSE(newCard->HasClass("selected"));
    EXPECT_FALSE(openCard->HasClass("selected"));
    EXPECT_EQ(FindCard("recent-project-card-0"), nullptr);

    m_Ui->OnKey(Input::kKeyCode_Left, kKeyActionPress, 0);
    m_Ui->OnKey(Input::kKeyCode_Right, kKeyActionPress, 0);
    m_Ui->OnKey(Input::kKeyCode_Enter, kKeyActionPress, 0);
    PumpUi();
    EXPECT_TRUE(m_OpenedProjects.empty());

    // Clearing the filter restores card 0 as the selected default.
    ASSERT_NE(search->GetClearButton(), nullptr);
    search->GetClearButton()->TriggerClick();
    PumpUi();
    ExpectSelectedIndex(0);
}

} // namespace
} // namespace GameEngine
