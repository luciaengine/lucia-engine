// Find it (CliSessionProvider::FindCandidates) over search folders that each test builds in a
// temp folder of its own, with copies of FakeAgentCli as the programs found: no test reads the
// real PATH or the user's folders, and none starts a program it did not put there.

#include "Providers/BackendDetection.h"
#include "Providers/CancelToken.h"
#include "Providers/ClaudeSessionProvider.h"
#include "Providers/SetupStatus.h"
#include "ScopedEnvironmentVariable.h"

#include "Platform/Shell.h"
#include "Types/PathUtils.h"

#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace GameEngine
{
namespace
{
#if defined(_WIN32)
constexpr const char* kExecutableSuffix = ".exe";
#else
constexpr const char* kExecutableSuffix = "";
#endif

std::filesystem::path FakeCli()
{
    return Platform::GetExecutablePath().parent_path() / (std::string("FakeAgentCli") + kExecutableSuffix);
}

// The path as a candidate names it: UTF-8, with this platform's separators.
std::string Shown(std::filesystem::path path)
{
    return PathToUtf8(path.make_preferred());
}

// A home folder and program folders under a temp folder, removed at the end. Its programs are
// copies of FakeAgentCli, each with the mode it runs in written beside it.
class FakeSearch
{
public:
    explicit FakeSearch(const char* name) : m_Temp(TestUtils::MakeUniqueTempDirectory(name))
    {
        Inputs.Home = m_Temp.Path() / "home";
        Inputs.SystemFolders = false;
    }

    // Copies FakeAgentCli to `folder` (under the root) as `program`; `mode` is its FAKE_AGENT_CLI_MODE.
    std::filesystem::path Install(const std::filesystem::path& folder, const char* program, const char* mode = "")
    {
        const std::filesystem::path target = Folder(folder) / (std::string(program) + kExecutableSuffix);
        std::filesystem::create_directories(target.parent_path());
        std::filesystem::copy_file(FakeCli(), target, std::filesystem::copy_options::overwrite_existing);
        if (*mode != '\0')
            std::ofstream(target.parent_path() / "fake-agent-cli.mode", std::ios::binary) << mode;
        return target;
    }

    std::filesystem::path Folder(const std::filesystem::path& relative) const { return m_Temp.Path() / relative; }

    BackendDetection::Inputs Inputs;

private:
    TestUtils::ScopedTempDir m_Temp;
};
} // namespace

TEST(ProgramCandidatesTests, TheCandidatesThatFitComeFirstAndAnOldOneNamesTheUpdate)
{
    FakeSearch search("FindItOrder");
    const std::filesystem::path old = search.Install("tools", "claude", "version 2.1.100");
    const std::filesystem::path current = search.Install("home/.local/bin", "claude");
    search.Inputs.Path = PathToUtf8(search.Folder("tools"));
    const ClaudeSessionProvider provider("claude", {});

    const std::vector<ProgramCandidate> candidates = provider.FindCandidates(search.Inputs, CancelToken{});

    ASSERT_EQ(candidates.size(), 2u);
    EXPECT_EQ(candidates[0].Path, Shown(current));
    EXPECT_TRUE(candidates[0].Usable) << candidates[0].Reason;
    EXPECT_EQ(candidates[0].Version, "2.1.290 (Claude Code)");
    EXPECT_EQ(candidates[0].Reason, "");
    EXPECT_EQ(candidates[1].Path, Shown(old));
    EXPECT_FALSE(candidates[1].Usable);
    EXPECT_EQ(candidates[1].Version, "2.1.100 (Claude Code)");
    EXPECT_EQ(candidates[1].Reason,
              "Older than 2.1.259. Run \"claude update\" in a terminal, then click Find it again.");
}

// An empty file, as a download that failed can leave, is refused with the program to use. Windows
// does not start it; a POSIX shell runs it as an empty script that prints nothing.
TEST(ProgramCandidatesTests, AnEmptyFileIsRefusedWithTheProgramToUse)
{
    FakeSearch search("FindItEmpty");
    const std::filesystem::path file = search.Folder("tools") / (std::string("claude") + kExecutableSuffix);
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary).flush();
    std::filesystem::permissions(file, std::filesystem::perms::owner_all);
    search.Inputs.Path = PathToUtf8(search.Folder("tools"));
    const ClaudeSessionProvider provider("claude", {});

    const std::vector<ProgramCandidate> candidates = provider.FindCandidates(search.Inputs, CancelToken{});

    ASSERT_EQ(candidates.size(), 1u);
    EXPECT_EQ(candidates[0].Path, Shown(file));
    EXPECT_FALSE(candidates[0].Usable);
    EXPECT_EQ(candidates[0].Version, "");
#if defined(_WIN32)
    EXPECT_EQ(candidates[0].Reason, "Could not start this program. Use Claude Code's claude.exe instead.");
#else
    EXPECT_EQ(candidates[0].Reason, "Printed nothing for \"claude --version\": this is not Claude Code. Use Claude Code's "
                                    "claude program instead.");
#endif
}

// A program in a folder the Claude desktop app installs to is that app: listed refused, never started.
TEST(ProgramCandidatesTests, TheClaudeDesktopAppIsRefusedWithoutStartingIt)
{
    FakeSearch search("FindItDesktopApp");
    const std::filesystem::path marker = search.Folder("started.txt");
    const ScopedEnvironmentVariable startMarker("FAKE_AGENT_CLI_MARKER", PathToUtf8(marker).c_str());
    const std::filesystem::path app = search.Install("AnthropicClaude/app-1.0", "claude");
    search.Inputs.Path = PathToUtf8(app.parent_path());
    const ClaudeSessionProvider provider("claude", {});

    const std::vector<ProgramCandidate> candidates = provider.FindCandidates(search.Inputs, CancelToken{});

    ASSERT_EQ(candidates.size(), 1u);
    EXPECT_EQ(candidates[0].Path, Shown(app));
    EXPECT_FALSE(candidates[0].Usable);
    EXPECT_EQ(candidates[0].Version, "");
    EXPECT_TRUE(candidates[0].Reason.starts_with("The Claude desktop app is a different program")) << candidates[0].Reason;
    EXPECT_FALSE(std::filesystem::exists(marker)) << "Find it started the desktop app";
}
} // namespace GameEngine
