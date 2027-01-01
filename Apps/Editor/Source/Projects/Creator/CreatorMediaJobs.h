#pragma once

#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <vector>

namespace JobSystem
{
class JobChannel;
}

namespace GameEngine
{
/// Project work survives the requesting chat turn. The editor pumps remote
/// status checks and publishes results on the main thread.
class CreatorMediaJobs
{
public:
    CreatorMediaJobs();
    ~CreatorMediaJobs();
    nlohmann::json Start(const nlohmann::json& request, bool import);
    nlohmann::json Cancel(const nlohmann::json& request);
    void Update();

private:
    struct Job;
    bool Advance(Job& job);
    bool FinishImport(Job& job);
    std::unique_ptr<JobSystem::JobChannel> m_Channel;
    std::vector<std::unique_ptr<Job>> m_Jobs;
};
} // namespace GameEngine
