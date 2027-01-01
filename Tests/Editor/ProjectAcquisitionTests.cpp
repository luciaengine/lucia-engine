// A project acquisition is a job of its "Project acquisition" channel: a clone, a
// download or a template copy holds no compute worker.

#include <gtest/gtest.h>

#include "JobSystem/WorkStealingThreadPool.h"
#include "Projects/ProjectAcquisition.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <string>
#include <thread>

namespace fs = std::filesystem;
using GameEngine::Editor::ProjectAcquireRequest;
using GameEngine::Editor::ProjectAcquireState;
using GameEngine::Editor::ProjectAcquireStatus;
using GameEngine::Editor::ProjectAcquisition;
using GameEngine::Editor::ProjectSourceType;

namespace
{

void SetUserDataRoot(const char* value)
{
#ifdef _WIN32
    _putenv_s("GE_EDITOR_USER_DATA_ROOT", value ? value : "");
#else
    if (value)
        setenv("GE_EDITOR_USER_DATA_ROOT", value, 1);
    else
        unsetenv("GE_EDITOR_USER_DATA_ROOT");
#endif
}

} // namespace

// With the pool's only compute worker held, a template copy still completes.
TEST(ProjectAcquisition, AnAcquisitionHoldsNoComputeWorker)
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("ge_acquisition_" + std::to_string(stamp));
    fs::create_directories(root / "user");
    fs::create_directories(root / "templates" / "empty" / "Assets");
    {
        std::ofstream file(root / "templates" / "empty" / "Assets" / "readme.txt");
        file << "template";
    }
    SetUserDataRoot((root / "user").string().c_str());

    // Declared before the pool: the job can still be inside set_value() after the wait returns.
    std::promise<void> workerHeld;
    JobSystem::WorkStealingThreadPool pool(1);
    std::promise<void> release;
    JobSystem::TaskHandle held = pool.Submit([&workerHeld, released = release.get_future().share()]() {
        workerHeld.set_value();
        released.wait();
    });
    workerHeld.get_future().wait();

    ProjectAcquireStatus status;
    {
        ProjectAcquisition acquisition(pool);
        ProjectAcquireRequest request;
        request.Entry.Id = "empty";
        request.Entry.Name = "Empty";
        request.Entry.Source.Type = ProjectSourceType::Local;
        request.Entry.Source.Path = "empty";
        request.CatalogRoot = root / "templates";
        request.Destination = root / "projects" / "Acquired";
        request.DisplayName = "Acquired";
        ASSERT_TRUE(acquisition.Start(request));

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (acquisition.Poll(status) && status.State != ProjectAcquireState::Running)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        release.set_value();
        held.Wait();
    }
    EXPECT_EQ(status.State, ProjectAcquireState::Succeeded)
        << "the acquisition waited for the held compute worker (" << status.Error << ")";
    EXPECT_TRUE(fs::exists(root / "projects" / "Acquired" / "Assets" / "readme.txt"));

    SetUserDataRoot(nullptr);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(ProjectAcquisition, RefusesToOverwriteOrNestInsideExistingProject)
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("ge_acquisition_safety_" + std::to_string(stamp));
    fs::create_directories(root / "user");
    fs::create_directories(root / "templates" / "empty" / "Assets");
    {
        std::ofstream file(root / "templates" / "empty" / "Assets" / "readme.txt");
        file << "template";
    }

    const fs::path existing = root / "projects" / "ExistingGame";
    fs::create_directories(existing / "Assets");
    const fs::path sentinel = existing / "Assets" / "keep.txt";
    {
        std::ofstream(sentinel) << "precious";
        std::ofstream(existing / "game.config") << "{}";
    }
    SetUserDataRoot((root / "user").string().c_str());

    JobSystem::WorkStealingThreadPool pool(1);
    auto runAcquire = [&](const fs::path& dest) {
        ProjectAcquireStatus status;
        ProjectAcquisition acquisition(pool);
        ProjectAcquireRequest request;
        request.Entry.Id = "empty";
        request.Entry.Name = "Empty";
        request.Entry.Source.Type = ProjectSourceType::Local;
        request.Entry.Source.Path = "empty";
        request.CatalogRoot = root / "templates";
        request.Destination = dest;
        request.DisplayName = dest.filename().string();
        EXPECT_TRUE(acquisition.Start(request));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (acquisition.Poll(status) && status.State != ProjectAcquireState::Running)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return status;
    };

    // 1. Refuse overwriting an existing project.
    const ProjectAcquireStatus overwriteStatus = runAcquire(existing);
    EXPECT_EQ(overwriteStatus.State, ProjectAcquireState::Failed);
    EXPECT_TRUE(fs::exists(sentinel));
    {
        std::ifstream in(sentinel);
        std::string content;
        std::getline(in, content);
        EXPECT_EQ(content, "precious");
    }

    // 2. Refuse creating a project nested inside an existing project.
    const fs::path nested = existing / "Assets" / "NestedProject";
    const ProjectAcquireStatus nestedStatus = runAcquire(nested);
    EXPECT_EQ(nestedStatus.State, ProjectAcquireState::Failed);
    EXPECT_FALSE(fs::exists(nested));

    SetUserDataRoot(nullptr);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(ProjectAcquisition, AnUnattendedRequestCannotAdoptAnEmptyFolderThatAppearedAfterValidation)
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::temp_directory_path() / ("creator_acquire_" + std::to_string(stamp));
    fs::create_directories(root / "claimed");
    fs::create_directories(root / "user");
    SetUserDataRoot((root / "user").string().c_str());
    JobSystem::WorkStealingThreadPool pool(1);
    ProjectAcquisition acquisition(pool);
    ProjectAcquireRequest request;
    request.DisplayName = "Created";
    request.RequireNewDestination = true;
    request.Destination = root / "claimed";
    ASSERT_TRUE(acquisition.Start(request));
    ProjectAcquireStatus status;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (acquisition.Poll(status) && status.State != ProjectAcquireState::Running)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_EQ(status.State, ProjectAcquireState::Failed);
    EXPECT_TRUE(fs::is_empty(request.Destination));
    SetUserDataRoot(nullptr);
    std::error_code ec;
    fs::remove_all(root, ec);
}
