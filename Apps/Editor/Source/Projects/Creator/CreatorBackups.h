#pragma once

#include "Assets/FileWatchingService.h"
#include "JobSystem/JobChannel.h"
#include "Projects/Creator/ProjectBackupStore.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>

namespace GameEngine::Editor
{
/// Each editor project has independent settings on this device. The coordinator
/// survives closing Studio so an opted-in backup can finish in any layout.
class CreatorBackups final : public IProjectBackups
{
public:
    explicit CreatorBackups(std::function<std::string()> unsaved) : m_Unsaved(std::move(unsaved)) {}
    const BackupView& View() const override { return m_View; }
    void Refresh() override;
    void CloseView() override { m_Visible = false; }
    void SaveNow() override;
    std::string Configure(std::string destination, bool automatic) override;
    void Update();

private:
    using Clock = std::chrono::steady_clock;

    void Bind(const std::filesystem::path& project);
    void Watch();
    void Start(bool save);
    void Finish();
    void Changed();

    std::function<std::string()> m_Unsaved;
    BackupView m_View;
    std::filesystem::path m_Project;
    std::unique_ptr<JobSystem::JobChannel> m_Jobs;
    JobSystem::TaskHandle m_Active;
    std::shared_ptr<std::atomic<uint64_t>> m_Generation;
    std::optional<FileWatchSubscription> m_Watch;
    uint64_t m_Observed = 0;
    uint64_t m_AtStart = 0;
    bool m_Visible = false;
    bool m_Refresh = false;
    bool m_AutoPending = false;
    Clock::time_point m_Next;
    Clock::time_point m_Verify;
};
} // namespace GameEngine::Editor
