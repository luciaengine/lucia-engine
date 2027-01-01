#include "Projects/Creator/CreatorBackups.h"

#include "Core/Engine.h"
#include "Editor/EditorPaths.h"
#include "Editor/Registries/DebugRequestGateRegistry.h"
#include "Editor/Settings/SettingsStore.h"
#include "Projects/Creator/ProjectRevisionStore.h"

namespace GameEngine::Editor
{
namespace
{
constexpr auto kAutomatic = "studio.backups.automatic";
constexpr auto kDestination = "studio.backups.destination";
constexpr std::chrono::seconds kSettle{3};
#ifdef __EMSCRIPTEN__
// OPFS has no file watcher, so external editor writes are discovered by rescanning.
constexpr std::chrono::seconds kRecheck{15};
#else
constexpr std::chrono::seconds kRecheck{90};
#endif
} // namespace

void CreatorBackups::Bind(const std::filesystem::path& project)
{
    m_Watch.reset();
    m_Generation.reset();
    m_Observed = 0;
    m_Active = {};
    m_Project = project;
    const auto version = m_View.Version;
    m_View = {};
    m_View.Version = version + 1;
    m_Refresh = m_AutoPending = false;
    if (m_Project.empty())
        return;
    auto prefs = OpenUserProjectSettings(m_Project);
    if (prefs.Load())
    {
        prefs.TryGetString(kDestination, m_View.Destination);
        prefs.TryGetBool(kAutomatic, m_View.Automatic);
    }
    if (m_Visible || m_View.Automatic)
    {
        Watch();
        Changed();
    }
}

void CreatorBackups::Watch()
{
    if (m_Generation || m_Project.empty())
        return;
    m_Generation = std::make_shared<std::atomic<uint64_t>>(0);
    // The watcher callback never touches UI, project objects or the coordinator.
    // A project switch replaces this counter and retires its subscription.
#if !defined(__EMSCRIPTEN__)
    m_Watch.emplace(FileWatchingService::GetInstance().Subscribe(FilePattern(m_Project),
        [generation = m_Generation, root = m_Project](const FileChangeEvent& event) {
            if (ProjectBackupPath(event.Path.lexically_relative(root)) ||
                (!event.OldPath.empty() && ProjectBackupPath(event.OldPath.lexically_relative(root))))
                ++*generation;
        }));
#endif
}

void CreatorBackups::Changed()
{
    m_View.Checked = false;
    ++m_View.Version;
    m_Next = Clock::now() + kSettle;
    m_Refresh = true;
    m_AutoPending = m_View.Automatic;
}

void CreatorBackups::Refresh()
{
    m_Visible = true;
    if (m_Project.empty())
        return;
    Watch();
    if (!m_View.Busy)
        Start(false);
}

void CreatorBackups::SaveNow()
{
    if (m_Project.empty() || m_View.Busy || !m_View.Unsaved.empty() ||
        (!m_View.Destination.empty() && DebugInputScope::Active()))
        return;
    Watch();
    Start(true);
}

std::string CreatorBackups::Configure(std::string destination, bool automatic)
{
    if (m_View.Busy)
        return "Wait for the current backup check.";
    if (m_Project.empty())
        return "Open a project first.";
    if (DebugInputScope::Active() && (!destination.empty() || automatic))
        return "Choose the destination and automatic backups yourself in Studio.";
    if (!IsBackupDestination(destination, m_Project))
        return "Choose a Git HTTPS address without credentials or a Git folder outside the game.";
    auto prefs = OpenUserProjectSettings(m_Project);
    if (!prefs.Load())
        return "Cannot read the backup preferences.";
    prefs.SetString(kDestination, destination);
    prefs.SetBool(kAutomatic, automatic);
    if (!prefs.Save())
        return "Cannot save the backup preferences.";
    m_View.Destination = std::move(destination);
    m_View.Automatic = automatic;
    m_View.Files = {};
    Watch();
    Changed();
    Start(false);
    return {};
}

void CreatorBackups::Start(bool save)
{
    if (!m_Jobs)
        m_Jobs = std::make_unique<JobSystem::JobChannel>(
            EngineCore::GetInstance().GetJobSystem(), JobSystem::JobChannelDesc{"Studio backups", 1});
    m_View.Checked = false;
    m_View.Busy = true;
    m_View.Saving = save;
    ++m_View.Version;
    m_AtStart = m_Observed = m_Generation->load();
    m_Refresh = false;
    if (save)
        m_AutoPending = false;
    const auto archive = GetEditorProjectPaths(m_Project).userProjectSettingsFile.parent_path() / "StudioBackups";
    m_Active = m_Jobs->Submit([project = m_Project, archive, destination = m_View.Destination, save] {
        return RunProjectBackup(project, archive, destination, save);
    });
}

void CreatorBackups::Finish()
{
    if (!m_Active.IsValid() || !m_Active.TryGetResult(m_View.Files))
        m_View.Files.Error = "The backup check was interrupted.";
    m_Active = {};
    m_View.Busy = m_View.Saving = false;
    m_View.Checked = m_Generation->load() == m_AtStart;
    ++m_View.Version;
    m_Verify = Clock::now() + kRecheck;
    if (m_View.Checked && m_View.Automatic && m_View.Files.Error.empty() &&
        (!m_View.Files.Matches() || (!m_View.Destination.empty() && !m_View.Files.Synced())))
    {
        m_AutoPending = true;
        m_Next = Clock::now() + kSettle;
    }
}

void CreatorBackups::Update()
{
    const auto& project = EngineCore::GetInstance().GetWorkspaceRoot();
    if (project != m_Project)
        Bind(project);
    if (!m_Generation)
        return;
    if (!m_Visible && !m_View.Automatic && !m_View.Busy)
    {
        m_Watch.reset();
        m_Generation.reset();
        m_View.Checked = false;
        m_AutoPending = m_Refresh = false;
        return;
    }
    const auto generation = m_Generation->load();
    if (generation != m_Observed)
    {
        m_Observed = generation;
        Changed();
    }
    const auto unsaved = m_Unsaved();
    if (unsaved != m_View.Unsaved)
    {
        m_View.Unsaved = unsaved;
        Changed();
    }
    if (m_View.Busy)
    {
        if (!m_Active.IsValid() || m_Active.IsDone())
            Finish();
        return;
    }
    const auto now = Clock::now();
    if (m_AutoPending && now >= m_Next && m_View.Unsaved.empty())
        Start(true);
    else if ((m_Refresh && now >= m_Next) || (!m_Refresh && now >= m_Verify))
        Start(false);
}
} // namespace GameEngine::Editor
