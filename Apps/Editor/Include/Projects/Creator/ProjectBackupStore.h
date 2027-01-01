#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::Editor
{
struct ProjectBackupStatus
{
    std::string Revision, Commit, Error;
    std::vector<std::string> Added, Changed, Removed;
    bool RemoteVerified = false;
    bool Saved = false;

    size_t Pending() const { return Added.size() + Changed.size() + Removed.size(); }
    bool Matches() const { return !Revision.empty() && Error.empty() && !Pending(); }
    bool Synced() const { return Matches() && RemoteVerified; }
};


struct BackupView
{
    ProjectBackupStatus Files;
    std::string Destination;
    std::string Unsaved;
    bool Automatic = false;
    bool Busy = false;
    bool Saving = false;
    bool Checked = false;
    uint64_t Version = 0;

    bool Current() const { return Checked && !Busy && Unsaved.empty() && Files.Matches(); }
    bool Synced() const { return Current() && Files.Synced(); }
};

class IProjectBackups
{
public:
    virtual ~IProjectBackups() = default;
    virtual const BackupView& View() const = 0;
    virtual void Refresh() = 0;
    virtual void CloseView() = 0;
    virtual void SaveNow() = 0;
    virtual std::string Configure(std::string destination, bool automatic) = 0;
};
/// An empty destination selects local-only history.
bool IsBackupDestination(const std::string& value, const std::filesystem::path& project);

/// On a worker, check or back up saved game files. The archive is private to
/// this user and project. A destination is supplied only by the editor's UI.
ProjectBackupStatus RunProjectBackup(const std::filesystem::path& project, const std::filesystem::path& archive,
                                     const std::string& destination, bool save);
} // namespace GameEngine::Editor
