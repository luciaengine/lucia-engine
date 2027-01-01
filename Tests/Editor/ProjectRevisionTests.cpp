#include "Projects/Creator/ProjectRevisionStore.h"
#include "../TestTempDir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace GameEngine::Editor
{
namespace
{
using nlohmann::json;
namespace fs = std::filesystem;

class ProjectRevisions : public testing::Test
{
protected:
    TestUtils::ScopedTempDir Temp{TestUtils::MakeUniqueTempDirectory("CreatorVersions")};
    const fs::path Root = Temp.Path() / "Project";
    std::string Error;

    void SetUp() override
    {
        fs::create_directories(Root / "Assets" / "Scripts");
        fs::create_directories(Root / ".Editor");
        fs::create_directories(Root / ".Cache");
        std::ofstream(Root / "Assets/Scripts/Beacon.cs") << "first";
        std::ofstream(Root / "Assets/Intro.mp4", std::ios::binary) << std::string(5000000, 'V');
        std::ofstream(Root / ".Editor/ProjectSettings.json") << "{}";
        std::ofstream(Root / "AssetDatabase.assetdb") << "identity";
        std::ofstream(Root / "game.config") << "{}";
        std::ofstream(Root / ".Cache/thumbnail") << "generated";
        std::ofstream(Root / ".env") << "local";
    }

    json Run(std::string_view method, const json& request)
    {
        return RunProjectRevision(Root, method, request, Error);
    }
};

TEST_F(ProjectRevisions, RestoresTheSavedGameAsANewProjectAndReusesUnchangedMedia)
{
    const auto first = Run("creator_create_revision", {{"label", "First play"}});
    ASSERT_TRUE(Error.empty()) << Error;
    EXPECT_EQ(first["fileCount"], 5);
    std::ofstream(Root / "Assets/Scripts/Beacon.cs") << "second";
    const auto next = Run("creator_create_revision", {{"label", "New rule"}});
    ASSERT_TRUE(Error.empty()) << Error;
    EXPECT_EQ(next["newBytes"], 6);
    EXPECT_NE(next["revisionId"], first["revisionId"]);
    const auto list = Run("creator_list_revisions", json::object());
    ASSERT_TRUE(Error.empty()) << Error;
    EXPECT_EQ(list["revisions"].size(), 2u);
    const auto diff = Run("creator_compare_revisions", {{"from", first["revisionId"]}, {"to", next["revisionId"]}});
    ASSERT_TRUE(Error.empty()) << Error;
    EXPECT_EQ(diff["changed"], json::array({"Assets/Scripts/Beacon.cs"}));
    const auto restored = Run("creator_restore_revision", {{"revisionId", first["revisionId"]}, {"name", "Preview"}});
    ASSERT_TRUE(Error.empty()) << Error;
    const auto path = Temp.Path() / "Preview";
    EXPECT_EQ(restored["fileCount"], 5);
    EXPECT_TRUE(fs::exists(path / ".Editor/ProjectSettings.json"));
    EXPECT_FALSE(fs::exists(path / ".env"));
    EXPECT_FALSE(fs::exists(path / ".Cache"));
    EXPECT_FALSE(fs::exists(path / ".lucia"));
    EXPECT_EQ(fs::file_size(path / "Assets/Intro.mp4"), 5000000u);
    std::string value;
    std::ifstream(path / "AssetDatabase.assetdb") >> value;
    EXPECT_EQ(value, "identity");
    std::ifstream(path / "Assets/Scripts/Beacon.cs") >> value;
    EXPECT_EQ(value, "first");
    std::ifstream(Root / "Assets/Scripts/Beacon.cs") >> value;
    EXPECT_EQ(value, "second");
    Run("creator_restore_revision", {{"revisionId", next["revisionId"]}, {"name", "Preview"}});
    EXPECT_FALSE(Error.empty());
    EXPECT_EQ(fs::file_size(path / "Assets/Scripts/Beacon.cs"), 5u);
}

TEST_F(ProjectRevisions, RefusesDamagedContentAndEscapingNamesWithoutPublishingAPartialGame)
{
    const auto first = Run("creator_create_revision", {{"label", "Before damage"}});
    ASSERT_TRUE(Error.empty()) << Error;
    Run("creator_restore_revision", {{"revisionId", first["revisionId"]}, {"name", "../Escape"}});
    EXPECT_FALSE(Error.empty());
    Run("creator_restore_revision", {{"revisionId", "../x"}, {"name", "Preview"}});
    EXPECT_FALSE(Error.empty());
    const auto chunks = Root / ".lucia/creator-session/revisions/chunks";
    ASSERT_FALSE(fs::is_empty(chunks));
    std::ofstream(fs::directory_iterator(chunks)->path()) << "damaged";
    Run("creator_restore_revision", {{"revisionId", first["revisionId"]}, {"name", "Preview"}});
    EXPECT_FALSE(Error.empty());
    EXPECT_FALSE(fs::exists(Temp.Path() / "Preview"));
    Run("creator_create_revision", {{"label", "Retry"}});
    EXPECT_FALSE(Error.empty());
}

TEST_F(ProjectRevisions, RefusesSymlinksInAssetsAndInTheRevisionStore)
{
    std::error_code ec;
    fs::create_symlink(Root / ".env", Root / "Assets/External", ec);
    if (ec)
        GTEST_SKIP() << "The test volume cannot create a symlink: " << ec.message();
    Run("creator_create_revision", {{"label", "Unsafe input"}});
    EXPECT_FALSE(Error.empty());
    fs::remove(Root / "Assets/External");
    const auto folder = Root / ".lucia/creator-session/revisions";
    fs::create_directories(folder.parent_path());
    if (fs::exists(folder))
        fs::rename(folder, folder.parent_path() / "original");
    fs::create_directory_symlink(Root / ".Cache", folder);
    Run("creator_create_revision", {{"label", "Unsafe storage"}});
    EXPECT_FALSE(Error.empty());
    EXPECT_FALSE(fs::exists(Root / ".Cache/chunks"));
}
} // namespace
} // namespace GameEngine::Editor
