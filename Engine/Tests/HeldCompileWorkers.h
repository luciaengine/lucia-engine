#pragma once

#include "Core/Engine.h"
#include "ImportGate.h"
#include "JobSystem/WorkStealingThreadPool.h"

#include <memory>

namespace GameEngine::Testing
{

// Occupies every worker of the engine's pool until Release, so a task submitted meanwhile stays queued.
class HeldCompileWorkers
{
  public:
    HeldCompileWorkers()
    {
        JobSystem::WorkStealingThreadPool& pool = EngineCore::GetInstance().GetJobSystem();
        m_Workers = static_cast<int>(pool.GetWorkerCount());
        for (int worker = 0; worker < m_Workers; ++worker)
            pool.EnqueueWork([gate = m_Gate] { gate->Hold(); });
    }
    ~HeldCompileWorkers() { Release(); }
    HeldCompileWorkers(const HeldCompileWorkers&) = delete;
    HeldCompileWorkers& operator=(const HeldCompileWorkers&) = delete;

    bool AllHeld() const { return m_Gate->WaitForEntered(m_Workers); }
    void Release() { m_Gate->Release(); }

  private:
    std::shared_ptr<ImportGate> m_Gate = std::make_shared<ImportGate>();
    int m_Workers = 0;
};

} // namespace GameEngine::Testing
