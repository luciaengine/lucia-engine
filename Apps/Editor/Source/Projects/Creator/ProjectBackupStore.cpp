#include "Projects/Creator/ProjectBackupStore.h"

#include "Projects/Creator/ProjectBlobStore.h"
#include "Projects/Creator/ProjectRevisionStore.h"

#include "AssetCore/GUID.h"
#include "FileSystem/ScopedFileLock.h"
#include "Platform/Process.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"
#include "VCSIntegration/VCSCommandExecutor.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <system_error>

namespace GameEngine::Editor
{
namespace
{
namespace fs = std::filesystem;
using nlohmann::json;

bool Inspect(const fs::path& project, ProjectBackupStatus& result)
{
    const auto changes = InspectProjectFiles(project, result.Revision, result.Error);
    if (!result.Error.empty())
        return false;
    changes.at("added").get_to(result.Added);
    changes.at("changed").get_to(result.Changed);
    changes.at("removed").get_to(result.Removed);
    return true;
}

#ifndef __EMSCRIPTEN__
constexpr auto kBranch = "refs/heads/lucia-backup";
constexpr auto kVerified = "refs/lucia/last-verified";
constexpr std::string_view kPrefix = "Lucia project backup ";

bool ObjectName(std::string_view id)
{
    return (id.size() == 40 || id.size() == 64) && id.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

// Accept an explicit location, never a remote helper, credentials, command
// line flag or an implicit remote from a project someone else supplied.
bool Destination(const std::string& value, const fs::path& project, bool allowOffline = false)
{
    if (value.empty())
        return true;
    if (value.size() > 2048 || value.find_first_of("\r\n\t") != std::string::npos || value.find('\0') != std::string::npos)
        return false;
    if (value.starts_with("https://"))
    {
        const auto hostEnd = value.find('/', 8);
        return hostEnd != std::string::npos && hostEnd > 8 && hostEnd + 1 < value.size() &&
            value.find_first_of("@?# \\") == std::string::npos;
    }
    const auto path = PathFromUtf8(value);
    if (!path.is_absolute() || (!fs::is_directory(path) && !(allowOffline && !fs::exists(path))))
        return false;
    const auto relative = fs::weakly_canonical(path).lexically_relative(project);
    return relative.empty() || *relative.begin() == "..";
}

bool CanBackUp(const fs::path& relative)
{
    for (const auto& part : relative)
    {
        const auto name = ToLowerAscii(PathToUtf8(part));
        if (name == ".git" || name == ".svn" || name == ".lucia" || name == ".ssh" ||
            name == ".env" || name.starts_with(".env.") || name == ".netrc" || name == ".npmrc" ||
            name == ".git-credentials" || name.ends_with(".pem") || name.ends_with(".key") ||
            name.ends_with(".pfx") || name.ends_with(".p12") || name.ends_with(".keystore"))
            return false;
    }
    return true;
}

struct Scratch
{
    fs::path Directory;

    ~Scratch()
    {
        std::error_code ec;
        fs::remove_all(Directory, ec);
    }
};

// A cache and history for each destination. No process runs in the project
// repository or uses its index, work tree, filters, branches or remote names.
struct Git
{
    fs::path Program;
    fs::path Root;
    fs::path Repository;
    VCSCommandExecutor::Environment Environment;

    Git(fs::path executable, const fs::path& root) :
        Program(std::move(executable)), Root(root), Repository(root / "history.git"),
        Environment{{"GIT_TERMINAL_PROMPT", "0"}, {"GCM_INTERACTIVE", "never"},
                    {"GIT_INDEX_FILE", PathToUtf8(root / "index")}, {"GIT_CONFIG_COUNT", "0"},
                    {"GIT_AUTHOR_NAME", "Lucia Studio"}, {"GIT_AUTHOR_EMAIL", "studio@lucia.local"},
                    {"GIT_COMMITTER_NAME", "Lucia Studio"}, {"GIT_COMMITTER_EMAIL", "studio@lucia.local"}}
    {
    }

    VCSCommandExecutor::Result Run(std::vector<std::string> arguments, bool init = false) const
    {
        std::vector<std::string> options{
            "-c", "core.hooksPath=" + PathToUtf8(Root / "no-hooks"),
            "-c", "gc.auto=0", "-c", "http.followRedirects=false", "-c", "http.lowSpeedLimit=128",
            "-c", "http.lowSpeedTime=45", "-c", "protocol.allow=never", "-c", "protocol.file.allow=always",
            "-c", "protocol.https.allow=always", "-c", "push.followTags=false", "-c", "push.recurseSubmodules=no"};
        if (!init)
        {
            options.push_back("--git-dir=" + PathToUtf8(Repository));
            options.push_back("--work-tree=" + PathToUtf8(Root));
        }
        options.insert(options.end(), arguments.begin(), arguments.end());
        auto result = VCSCommandExecutor::Execute(Program, Root, options, true, Environment);
        while (!result.output.empty() && (result.output.back() == '\n' || result.output.back() == '\r'))
            result.output.pop_back();
        return result;
    }

    bool Initialize() const
    {
        if (fs::symlink_status(Repository).type() == fs::file_type::not_found &&
            !Run({"init", "--bare", "--template=", "--initial-branch=lucia-backup", PathToUtf8(Repository)}, true).success)
            return false;
        return fs::is_directory(fs::symlink_status(Repository)) && !fs::is_symlink(Root / "index") &&
            Run({"rev-parse", "--git-dir"}).success;
    }

    std::string Current(const char* ref = kBranch) const
    {
        auto head = Run({"rev-parse", "--verify", "--quiet", ref});
        return head.success && ObjectName(head.output) ? head.output : "";
    }

    std::string Revision(const std::string& commit) const
    {
        if (!ObjectName(commit))
            return {};
        const auto subject = Run({"show", "-s", "--format=%s", commit});
        if (!subject.success || !subject.output.starts_with(kPrefix))
            return {};
        auto id = subject.output.substr(kPrefix.size());
        return ProjectBlobs::IsDigest(id) ? id : "";
    }

    // Work in bounded batches to keep command lines portable. Hash only
    // the verified files extracted from this version, including empty files.
    std::string WriteTree(const fs::path& directory, std::string& error) const
    {
        if (!Run({"read-tree", "--empty"}).success)
            return {};
        std::vector<std::string> paths;
        size_t bytes = 0;
        const auto flush = [&] {
            std::vector<std::string> hash{"hash-object", "-w", "--no-filters", "--"};
            for (const auto& path : paths)
                hash.push_back(PathToUtf8(directory.filename() / PathFromUtf8(path)));
            auto objects = Run(std::move(hash));
            if (!objects.success)
                return false;
            std::string_view ids = objects.output;
            std::vector<std::string> stage{"update-index", "--add"};
            for (const auto& path : paths)
            {
                const auto end = ids.find_first_of("\r\n");
                const auto id = ids.substr(0, end);
                if (!ObjectName(id))
                    return false;
                stage.emplace_back("--cacheinfo");
                stage.push_back("100644," + std::string(id) + "," + path);
                ids.remove_prefix(id.size());
                while (!ids.empty() && (ids.front() == '\n' || ids.front() == '\r'))
                    ids.remove_prefix(1);
            }
            paths.clear();
            bytes = 0;
            return ids.empty() && Run(std::move(stage)).success;
        };
        for (const auto& file : fs::recursive_directory_iterator(directory))
        {
            const auto relative = file.path().lexically_relative(directory);
            if (!CanBackUp(relative))
            {
                error = "Move private files outside the authored project folders before backup. Check " + PathToUtf8(relative);
                return {};
            }
            if (fs::is_directory(file.symlink_status()))
                continue;
            if (!fs::is_regular_file(file.symlink_status()))
                return {};
            paths.push_back(PathToUtf8(relative));
            bytes += paths.back().size() + 120;
            if (bytes >= 12000 && !flush())
                return {};
        }
        if (!paths.empty() && !flush())
            return {};
        const auto tree = Run({"write-tree"});
        return tree.success && ObjectName(tree.output) ? tree.output : "";
    }

    std::string Commit(const std::string& tree, const std::string& version, const std::string& previous) const
    {
        std::vector<std::string> command{"commit-tree", tree, "-m", std::string(kPrefix) + version};
        if (!previous.empty())
        {
            command.emplace_back("-p");
            command.push_back(previous);
        }
        const auto commit = Run(std::move(command));
        if (!commit.success || !ObjectName(commit.output) ||
            !Run({"update-ref", kBranch, commit.output, previous}).success)
            return {};
        return commit.output;
    }

    bool Remote(const std::string& destination, std::string& commit) const
    {
        auto result = Run({"ls-remote", "--refs", "--", destination, kBranch});
        commit.clear();
        if (!result.success || result.output.empty())
            return result.success;
        const auto end = result.output.find('\t');
        if (end == std::string::npos || result.output.substr(end + 1) != kBranch)
            return false;
        commit = result.output.substr(0, end);
        return ObjectName(commit);
    }
};
#endif

bool SaveVersion(const fs::path& project, ProjectBackupStatus& result)
{
    const auto version = RunProjectRevision(project, "creator_create_revision",
        {{"label", "Studio backup"}}, result.Error);
    if (!result.Error.empty())
        return false;
    result.Revision = version.at("revisionId");
    result.Saved = true;
    return true;
}

void Run(const fs::path& project, const fs::path& archive, const std::string& destination,
         bool save, ProjectBackupStatus& result)
{
    if (project == project.root_path() || !fs::is_directory(fs::symlink_status(project / "Assets")))
    {
        result.Error = "Open a project before checking backups.";
        return;
    }
#ifdef __EMSCRIPTEN__
    if (!destination.empty())
    {
        result.Error = "Remote Git requires the desktop editor.";
        return;
    }
    const auto marker = archive / "last-saved";
    fs::create_directories(archive);
    if (fs::is_regular_file(marker))
        std::ifstream(marker) >> result.Revision;
    if (!Inspect(project, result) || !save || result.Matches() || !SaveVersion(project, result))
        return;
    std::ofstream out(marker);
    out << result.Revision;
    out.close();
    if (!out)
        result.Error = "Could not update the browser backup index.";
    else
        Inspect(project, result);
#else
    if (!Destination(destination, project, true))
    {
        result.Error = "Choose an HTTPS Git URL without credentials or an existing Git folder outside the game.";
        return;
    }
    // A shell launched from a Git hook can relocate the repository or
    // object database even when commands have a private working directory.
    for (const char* key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_OBJECT_DIRECTORY",
                            "GIT_ALTERNATE_OBJECT_DIRECTORIES", "GIT_NAMESPACE", "GIT_CONFIG_PARAMETERS"})
    {
        if (const auto* value = std::getenv(key); value && *value)
        {
            result.Error = "Start Lucia outside the Git operation to use isolated backups.";
            return;
        }
    }
    const auto program = Platform::FindNativeProgramOnPath("git");
    if (program.empty())
    {
        result.Error = "Install Git to enable version control backups.";
        return;
    }
    const auto directory = archive / ProjectBlobs::Digest(destination);
    if (!fs::exists(directory) && !save)
    {
        Inspect(project, result);
        return;
    }
    fs::create_directories(directory);
    if (fs::canonical(directory) != directory || fs::is_symlink(directory / "backup.lock"))
    {
        result.Error = "Choose a local backup folder without links.";
        return;
    }
    FileSystem::ScopedFileLock lock(directory / "backup.lock", FileSystem::ScopedFileLock::Mode::Exclusive, false);
    Git git(program, directory);
    if (!lock.IsLocked() || !git.Initialize())
    {
        result.Error = "Could not open the private backup repository.";
        return;
    }
    result.Commit = git.Current();
    result.Revision = git.Revision(result.Commit);
    if (!result.Commit.empty() && result.Revision.empty())
    {
        result.Error = "The backup history cannot be verified.";
        return;
    }
    if (!Inspect(project, result))
        return;
    if (save && !result.Matches())
    {
        if (!SaveVersion(project, result))
            return;
        const auto path = directory / GUID::Generate().ToCompactString();
        if (!fs::create_directory(path))
        {
            result.Error = "Could not reserve space for this backup.";
            return;
        }
        Scratch scratch{path};
        if (!ExportProjectRevision(project, result.Revision, path, result.Error))
            return;
        const auto tree = git.WriteTree(path, result.Error);
        if (!result.Error.empty())
            return;
        const auto commit = tree.empty() ? std::string{} : git.Commit(tree, result.Revision, result.Commit);
        if (commit.empty())
        {
            result.Error = "Git could not save the selected version.";
            return;
        }
        result.Commit = commit;
        if (!Inspect(project, result))
            return;
    }
    if (destination.empty())
        return;

    // A local commit is durable even when its upload fails. While offline,
    // compare against the last remote commit we actually saw, not that local tip.
    const auto offline = [&](const char* message) {
        const auto verified = git.Current(kVerified);
        const auto revision = git.Revision(verified);
        if (result.Revision != revision)
        {
            result.Revision = revision;
            if (!Inspect(project, result))
                return;
        }
        result.Error = message;
    };
    std::string remote;
    if (!git.Remote(destination, remote))
        return offline("Remote unavailable. Showing files since the last confirmed backup.");
    if (!result.Commit.empty() && remote != result.Commit && save)
    {
        // Never force. A changed backup branch belongs to the other writer.
        if (!git.Run({"push", "--porcelain", "--", destination,
                      result.Commit + ":" + kBranch}).success)
            return offline("Local version saved. Check remote access or changes on the lucia-backup branch.");
        if (!git.Remote(destination, remote))
            return offline("Upload finished but Git could not verify the remote branch.");
    }
    if (remote != result.Commit || remote.empty())
    {
        const auto revision = git.Revision(remote);
        if (!remote.empty() && revision.empty())
            return offline("The remote backup branch has a separate history.");
        result.Revision = revision;
        Inspect(project, result);
        return;
    }
    if (git.Current(kVerified) != remote && !git.Run({"update-ref", "--no-deref", kVerified, remote}).success)
    {
        result.Error = "Could not record the verified backup.";
        return;
    }
    // A transfer can take long enough for more changes to arrive.
    result.RemoteVerified = Inspect(project, result);
#endif
}
} // namespace

bool IsBackupDestination(const std::string& value, const fs::path& project)
{
#if defined(__EMSCRIPTEN__)
    (void)project;
    return value.empty();
#else
    try
    {
        return Destination(value, fs::canonical(project));
    }
    catch (const fs::filesystem_error&)
    {
        return false;
    }
#endif
}

ProjectBackupStatus RunProjectBackup(const fs::path& project, const fs::path& archive,
                                     const std::string& destination, bool save)
{
    ProjectBackupStatus result;
    try
    {
        Run(fs::canonical(project), fs::absolute(archive).lexically_normal(), destination, save, result);
    }
    catch (const std::exception&)
    {
        result.Error = "The backup could not be verified. Check storage and file access.";
    }
    return result;
}
} // namespace GameEngine::Editor
