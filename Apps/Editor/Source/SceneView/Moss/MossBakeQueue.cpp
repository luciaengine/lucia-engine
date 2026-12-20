#include "SceneView/Moss/MossBakeQueue.h"

#include "Core/Engine.h"
#include "JobSystem/TaskHandle.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <deque>
#include <memory>
#include <utility>

namespace GameEngine::Editor
{
namespace
{
struct Bake
{
    std::uint64_t World{};
    JobSystem::TaskHandle Worker;
    std::function<std::function<void()>()> Work;
    std::function<void()> Publish;
};

// Accessed on the editor thread. Results publish in stroke order within a world.
std::deque<std::shared_ptr<Bake>> s_Bakes;
void Start(const std::shared_ptr<Bake>& job)
{
    job->Worker = EngineCore::GetInstance().GetJobSystem().Submit([job, work = std::exchange(job->Work, {})]
                                                                  {
        try { job->Publish = work(); }
        catch (const std::exception& e) { Logger::Log::Warning("Moss surface bake: {}", e.what()); } }, JobSystem::JobPriority::Background);
}
} // namespace

bool SettleMossBakes(std::uint64_t world, bool wait)
{
    while (true)
    {
        auto it = std::find_if(s_Bakes.begin(), s_Bakes.end(), [world](const auto& job)
                               { return !world || job->World == world; });
        if (it == s_Bakes.end())
            return true;
        const auto job = *it;
        if (job->Work)
            Start(job);
        if (!wait && !job->Worker.IsDone())
            return false;
        job->Worker.Wait();
        s_Bakes.erase(it);
        try
        {
            if (job->Publish)
                job->Publish();
        }
        catch (const std::exception& e)
        {
            Logger::Log::Warning("Moss surface publish: {}", e.what());
        }
    }
}

void QueueMossBake(std::uint64_t world, std::function<std::function<void()>()> work)
{
    auto job = std::make_shared<Bake>();
    job->World = world;
    job->Work = std::move(work);
    const bool idle = std::none_of(s_Bakes.begin(), s_Bakes.end(), [world](const auto& queued)
                                   { return queued->World == world; });
    s_Bakes.push_back(job);
    if (idle)
        Start(job);
}
} // namespace GameEngine::Editor
