#include "Projects/Creator/ProjectBackupStore.h"

#include "../TestTempDir.h"
#include "Platform/Process.h"
#include "Types/PathUtils.h"
#include "VCSIntegration/VCSCommandExecutor.h"

#include <gtest/gtest.h>
#include <fstream>

namespace GameEngine::Editor
{
namespace
{
namespace fs = std::filesystem;
class ProjectBackups : public testing::Test
{
protected:
    TestUtils::ScopedTempDir Temp{TestUtils::MakeUniqueTempDirectory("StudioBackups")};
    const fs::path Project = Temp.Path() / "Working game";
    const fs::path Archive = Temp.Path() / "My editor";
    const fs::path Remote = Temp.Path() / "Other drive.git";
    const fs::path Program = Platform::FindNativeProgramOnPath("git");
    const fs::path Scene = Project / "Assets/One scene.scene";

    VCSCommandExecutor::Result Git(const fs::path& cwd, const std::vector<std::string>& arguments)
    {
        return VCSCommandExecutor::Execute(Program, cwd, arguments);
    }

    void SetUp() override
    {
        if (Program.empty())
            GTEST_SKIP() << "Git is unavailable for the local remote fixture.";
        fs::create_directories(Scene.parent_path());
        fs::create_directories(Project / ".lucia/creator-session");
        std::ofstream(Project / ".lucia/creator-session/session.jsonl") << "private";
        std::ofstream(Project / ".env") << "local data";
        std::ofstream(Project / "game.config") << "{}";
        std::ofstream(Scene) << "calm";
        std::ofstream(Project / "Assets/White, blue & amber.png", std::ios::binary) << std::string(5000000, 'V');
        ASSERT_TRUE(Git(Temp.Path(), {"init", "--bare", "--template=", PathToUtf8(Remote)}).success);
        ASSERT_TRUE(Git(Project, {"init", "--template="}).success);
        ASSERT_TRUE(Git(Project, {"add", "--", "game.config"}).success);
    }

    ProjectBackupStatus Run(bool save, bool remote = true)
    {
        return RunProjectBackup(Project, Archive, remote ? PathToUtf8(Remote) : "", save);
    }
};

TEST_F(ProjectBackups, TheCloudRequiresMatchingContentsAtTheSelectedRemote)
{
    const auto index = Git(Project, {"ls-files", "--stage"}).output;
    const auto before = Run(false);
    EXPECT_FALSE(before.Synced());
    EXPECT_EQ(before.Added.size(), 3u);
    const auto local = Run(true, false);
    ASSERT_TRUE(local.Matches()) << local.Error;
    EXPECT_FALSE(local.Synced());
    EXPECT_FALSE(local.Commit.empty());
    EXPECT_FALSE(Run(false).Synced());
    const auto first = Run(true);
    ASSERT_TRUE(first.Synced()) << first.Error;
    EXPECT_TRUE(Run(false).Synced());
    EXPECT_EQ(Git(Project, {"ls-files", "--stage"}).output, index);
    EXPECT_FALSE(Git(Project, {"rev-parse", "--verify", "HEAD"}).success);
    const auto files = Git(Remote, {"ls-tree", "-r", "--name-only", "refs/heads/lucia-backup"});
    ASSERT_TRUE(files.success);
    EXPECT_EQ(files.output.find(".env"), std::string::npos);
    EXPECT_EQ(files.output.find(".lucia"), std::string::npos);
    EXPECT_NE(files.output.find("White, blue & amber.png"), std::string::npos);
    const auto stamp = fs::last_write_time(Scene);
    std::ofstream(Scene) << "wave";
    fs::last_write_time(Scene, stamp);
    fs::remove(Project / "Assets/White, blue & amber.png");
    std::ofstream(Project / "Assets/Added.js") << "";
    const auto pending = Run(false);
    EXPECT_FALSE(pending.Synced());
    EXPECT_EQ(pending.Changed, (std::vector<std::string>{"Assets/One scene.scene"}));
    EXPECT_EQ(pending.Added, (std::vector<std::string>{"Assets/Added.js"}));
    EXPECT_EQ(pending.Removed, (std::vector<std::string>{"Assets/White, blue & amber.png"}));
    const auto next = Run(true);
    ASSERT_TRUE(next.Synced()) << next.Error;
    EXPECT_NE(next.Commit, first.Commit);
    EXPECT_EQ(Run(true).Commit, next.Commit);
    EXPECT_EQ(Git(Remote, {"show", first.Commit + ":Assets/One scene.scene"}).output, "calm");
    EXPECT_EQ(Git(Remote, {"show", next.Commit + ":Assets/One scene.scene"}).output, "wave");
    EXPECT_TRUE(Git(Remote, {"fsck", "--full"}).success);
    EXPECT_TRUE(Git(Remote, {"update-ref", "refs/heads/lucia-backup", first.Commit}).success);
    EXPECT_FALSE(Run(false).Synced());
    EXPECT_EQ(Git(Project, {"ls-files", "--stage"}).output, index);
}

TEST_F(ProjectBackups, MissingOrConflictingRemoteIsNeverOverwrittenOrShownAsCurrent)
{
    const auto first = Run(true);
    ASSERT_TRUE(first.Synced()) << first.Error;
    fs::rename(Remote, Temp.Path() / "unavailable");
    std::ofstream(Scene) << "next";
    const auto failed = Run(true);
    EXPECT_FALSE(failed.Synced());
    EXPECT_FALSE(failed.Error.empty());
    EXPECT_TRUE(failed.Saved);
    EXPECT_NE(failed.Commit, first.Commit);
    const std::vector<std::string> changes{"Assets/One scene.scene"};
    EXPECT_EQ(failed.Changed, changes);
    EXPECT_EQ(Run(false).Changed, changes);
    EXPECT_EQ(Git(Temp.Path() / "unavailable", {"show", "refs/heads/lucia-backup:Assets/One scene.scene"}).output,
              "calm");
    fs::rename(Temp.Path() / "unavailable", Remote);
    const auto reconnected = Run(false);
    EXPECT_FALSE(reconnected.Synced());
    EXPECT_EQ(reconnected.Changed, changes);
    const auto retried = Run(true);
    ASSERT_TRUE(retried.Synced()) << retried.Error;
    EXPECT_EQ(retried.Commit, failed.Commit);
    std::ofstream(Scene) << "conflict";
    const auto other = RunProjectBackup(Project, Temp.Path() / "Other user", PathToUtf8(Remote), true);
    EXPECT_FALSE(other.Synced());
    EXPECT_FALSE(other.Error.empty());
    EXPECT_EQ(Git(Remote, {"show", "refs/heads/lucia-backup:Assets/One scene.scene"}).output, "next");
}

TEST_F(ProjectBackups, BlocksUnsafeFilesAndDestinationsAndDoesNotClaimSuccess)
{
    for (const auto* url : {"https://secret@example.org/game.git", "--upload-pack=bad", "insecure://not-an-address"})
    {
        const auto status = RunProjectBackup(Project, Archive, url, true);
        EXPECT_FALSE(status.Error.empty());
        EXPECT_FALSE(status.Synced());
    }
    std::ofstream(Project / "Assets/.env.local") << "private";
    const auto blocked = Run(true);
    EXPECT_FALSE(blocked.Synced());
    EXPECT_FALSE(blocked.Error.empty());
    EXPECT_FALSE(Git(Remote, {"rev-parse", "--verify", "refs/heads/lucia-backup"}).success);
}
} // namespace
} // namespace GameEngine::Editor
