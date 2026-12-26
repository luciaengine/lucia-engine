#include "SceneView/Moss/MossBakeQueue.h"

#include "Core/Engine.h"
#include "JobSystem/TaskHandle.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <deque>
#include <memory>
#include <thread>
#include <unordered_set>
#include <utility>

namespace GameEngine::Editor
{
namespace
{
struct Bake
{
    std::uint64_t World{};
    std::uint64_t Receiver{};
    bool Started = false;
    JobSystem::TaskHandle Worker;
    std::function<std::function<void()>()> Work;
    std::function<void()> Publish;
};

// Accessed on the editor thread. Strokes on distinct receivers bake concurrently;
// strokes on the same receiver (or receiver == 0) publish in submission order.
std::deque<std::shared_ptr<Bake>> s_Bakes;

size_t MaxConcurrentBakes()
{
    const unsigned hw = std::thread::hardware_concurrency();
    return static_cast<size_t>(std::clamp(hw / 2u, 2u, 4u));
}

void Start(const std::shared_ptr<Bake>& job)
{
    job->Started = true;
    job->Worker = EngineCore::GetInstance().GetJobSystem().Submit(
        [job, work = std::exchange(job->Work, {})]
        {
            try
            {
                job->Publish = work();
            }
            catch (const std::exception& e)
            {
                Logger::Log::Warning("Moss surface bake: {}", e.what());
            }
        },
        JobSystem::JobPriority::Normal);
}

void PumpEligibleBakes(std::uint64_t worldFilter)
{
    size_t running = 0u;
    std::unordered_set<std::uint64_t> activeKeys;
    for (const auto& job : s_Bakes)
    {
        if (job->Started && !job->Worker.IsDone())
        {
            ++running;
            activeKeys.insert((job->World << 1u) ^ job->Receiver);
        }
    }
    const size_t cap = MaxConcurrentBakes();
    for (const auto& job : s_Bakes)
    {
        if (running >= cap)
            break;
        if (job->Started || !job->Work)
            continue;
        if (worldFilter && job->World != worldFilter)
            continue;
        // Serialize only strokes sharing the same world+receiver (and legacy receiver==0).
        const bool blockedByPriorSameReceiver = std::any_of(
            s_Bakes.begin(), s_Bakes.end(),
            [&](const auto& other)
            {
                if (other.get() == job.get())
                    return false;
                if (other->World != job->World)
                    return false;
                if (job->Receiver == 0u || other->Receiver == 0u)
                    return other->Started;
                return other->Receiver == job->Receiver && other->Started;
            });
        const std::uint64_t key = (job->World << 1u) ^ job->Receiver;
        if (blockedByPriorSameReceiver || (job->Receiver != 0u && activeKeys.contains(key)))
            continue;
        Start(job);
        ++running;
        activeKeys.insert(key);
    }
}
} // namespace

bool SettleMossBakes(std::uint64_t world, bool wait)
{
    while (true)
    {
        PumpEligibleBakes(world);

        bool anyPending = false;
        bool publishedAny = false;
        for (auto it = s_Bakes.begin(); it != s_Bakes.end();)
        {
            const auto job = *it;
            if (world && job->World != world)
            {
                ++it;
                continue;
            }
            anyPending = true;
            if (job->Started && (job->Worker.IsDone() || wait))
            {
                job->Worker.Wait();
                it = s_Bakes.erase(it);
                publishedAny = true;
                try
                {
                    if (job->Publish)
                        job->Publish();
                }
                catch (const std::exception& e)
                {
                    Logger::Log::Warning("Moss surface publish: {}", e.what());
                }
                continue;
            }
            ++it;
        }
        if (!anyPending)
            return true;
        if (!wait && !publishedAny)
            return false;
    }
}

void QueueMossBake(std::uint64_t world, std::function<std::function<void()>()> work)
{
    QueueMossBake(world, 0u, std::move(work));
}

void QueueMossBake(std::uint64_t world, std::uint64_t receiverKey, std::function<std::function<void()>()> work)
{
    auto job = std::make_shared<Bake>();
    job->World = world;
    job->Receiver = receiverKey;
    job->Work = std::move(work);
    s_Bakes.push_back(job);
    PumpEligibleBakes(world);
}
} // namespace GameEngine::Editor
